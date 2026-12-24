/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "remotecontrolmanager.h"

#include "src/core/core.h"
#include "src/core/coreav.h"
#include "src/persistence/settings.h"

#include <QClipboard>
#include <QCryptographicHash>
#include <QDebug>
#include <QGuiApplication>
#include <QRandomGenerator>
#include <QScreen>

using namespace RemoteControl;

RemoteControlManager::RemoteControlManager(Settings& settings, Core* core, CoreAV* coreAv,
                                           QObject* parent)
    : QObject(parent)
    , settings_(settings)
    , core_(core)
    , coreAv_(coreAv)
    , inputBackend_(RemoteInputBackend::create())
{
    if (core_) {
        connect(core_, &Core::friendRemoteControlPacket,
                this, &RemoteControlManager::handleIncomingPacket);
    }

    // 鼠标移动前缘立即发送 + 12ms（约 83Hz）合并节流，跟手流畅且维持极低带宽
    moveFlushTimer_.setInterval(12);
    moveFlushTimer_.setSingleShot(true);
    connect(&moveFlushTimer_, &QTimer::timeout, this, &RemoteControlManager::flushPendingMoves);

    // 3 秒保活心跳，10 秒未收到控制端消息自动退出被控并释放全部按住按键
    heartbeatTimer_.setInterval(3000);
    connect(&heartbeatTimer_, &QTimer::timeout, this, &RemoteControlManager::sendHeartbeats);

    watchdogTimer_.setInterval(2000);
    connect(&watchdogTimer_, &QTimer::timeout, this, &RemoteControlManager::checkWatchdogs);

    if (QClipboard* clipboard = QGuiApplication::clipboard()) {
        connect(clipboard, &QClipboard::dataChanged, this, &RemoteControlManager::onLocalClipboardChanged);
    }

    connect(&settings_, &Settings::remoteControlEnabledChanged, this, [this](bool enabled) {
        const auto ids = peers_.keys();
        for (uint32_t friendId : ids) {
            auto it = peers_.find(friendId);
            if (it == peers_.end()) {
                continue;
            }
            if (!enabled && it->pub.beingControlled) {
                endControlledSession(friendId, *it, StopReason::Disabled, true);
            }
            broadcastCapabilities(friendId);
            emit peerStatusChanged(friendId);
        }
    });
    auto rebroadcastActive = [this]() {
        const auto ids = peers_.keys();
        for (uint32_t friendId : ids) {
            if (peers_.value(friendId).callActive) {
                broadcastCapabilities(friendId);
                emit peerStatusChanged(friendId);
            }
        }
    };
    connect(&settings_, &Settings::remoteControlAuthModeChanged, this, rebroadcastActive);
    connect(&settings_, &Settings::remoteControlAllowClipboardChanged, this, rebroadcastActive);
    connect(&settings_, &Settings::remoteControlBlockDangerousHotkeysChanged, this, rebroadcastActive);
}

RemoteControlManager::~RemoteControlManager()
{
    const auto ids = peers_.keys();
    for (uint32_t friendId : ids) {
        onCallEnded(friendId);
    }
}

void RemoteControlManager::setPacketSender(PacketSender sender)
{
    customSender_ = std::move(sender);
}

void RemoteControlManager::setInputBackend(std::unique_ptr<RemoteInputBackend> backend)
{
    if (backend) {
        inputBackend_ = std::move(backend);
    }
}

RemoteInputCapabilities RemoteControlManager::localInputCapabilities() const
{
    return inputBackend_ ? inputBackend_->capabilities() : RemoteInputCapabilities{};
}

RemoteControlManager::PeerStatus RemoteControlManager::statusForFriend(uint32_t friendId) const
{
    return peers_.value(friendId).pub;
}

bool RemoteControlManager::canRequestControl(uint32_t friendId) const
{
    const PeerStatus st = statusForFriend(friendId);
    // 只要对端已在“设置 → 音视频”开启远程控制且具备输入注入能力，即可发起控制；
    // 被控端同意后若当前未切屏，界面层会自动切换为低带宽桌面共享。
    return st.capabilitiesKnown && st.remoteCaps.enabled && st.remoteCaps.canReceiveInput;
}

void RemoteControlManager::setFriendPublicKey(uint32_t friendId, const ToxPk& pk)
{
    peers_[friendId].friendPk = pk;
}

void RemoteControlManager::onCallStarted(uint32_t friendId, bool videoCall, bool isCaller)
{
    InternalState& st = peers_[friendId];
    st.callActive = true;
    st.isVideoCall = videoCall;
    st.isCallInitiator = isCaller;
    st.autoRequestedThisCall = false;
    qInfo() << "[RemoteControl] onCallStarted friend=" << friendId << "video=" << videoCall
            << "isCaller=" << isCaller << "localEnabled=" << settings_.getRemoteControlEnabled()
            << "localSharing=" << st.pub.localScreenSharing;
    broadcastCapabilities(friendId);
    QTimer::singleShot(1200, this, [this, friendId]() {
        auto it = peers_.find(friendId);
        if (it != peers_.end() && it->callActive && !it->pub.capabilitiesKnown) {
            qInfo() << "[RemoteControl] retrying capability broadcast friend=" << friendId;
            broadcastCapabilities(friendId);
        }
    });
    emit peerStatusChanged(friendId);
}

void RemoteControlManager::onCallEnded(uint32_t friendId)
{
    auto it = peers_.find(friendId);
    if (it == peers_.end()) {
        return;
    }
    if (it->pub.beingControlled) {
        endControlledSession(friendId, *it, StopReason::CallEnded, false);
    }
    if (it->pub.controlling || it->pub.awaitingAuth) {
        endControllerSession(friendId, *it, StopReason::CallEnded, false);
    }
    it->callActive = false;
    it->isVideoCall = false;
    it->isCallInitiator = false;
    it->autoRequestedThisCall = false;
    it->pub.localScreenSharing = false;
    it->pub.capabilitiesKnown = false;
    if (coreAv_) {
        coreAv_->setCallScreenSharing(friendId, false);
    }
    emit peerStatusChanged(friendId);
}

void RemoteControlManager::setLocalScreenSharing(uint32_t friendId, bool sharing,
                                                 const QRect& captureRegion)
{
    InternalState& st = peers_[friendId];
    st.pub.localScreenSharing = sharing;
    st.pub.localCaptureRegion = captureRegion;
    if (coreAv_) {
        coreAv_->setCallScreenSharing(friendId, sharing);
    }
    if (!sharing && st.pub.beingControlled) {
        endControlledSession(friendId, st, StopReason::ScreenShareStopped, true);
    }
    broadcastCapabilities(friendId);
    emit peerStatusChanged(friendId);
}

QRect RemoteControlManager::effectiveLocalScreenRect(const QRect& captureRegion) const
{
    return inputBackend_ ? inputBackend_->screenGeometry(captureRegion) : captureRegion;
}

void RemoteControlManager::broadcastCapabilities(uint32_t friendId)
{
    const InternalState& st = peers_.value(friendId);
    Capabilities cap;
    cap.enabled = settings_.getRemoteControlEnabled();
    cap.sharingScreen = st.pub.localScreenSharing;
    cap.authMode = static_cast<AuthMode>(settings_.getRemoteControlAuthMode());
    cap.allowClipboard = settings_.getRemoteControlAllowClipboard();
    cap.blockDangerousHotkeys = settings_.getRemoteControlBlockDangerousHotkeys();
    cap.canReceiveInput = inputBackend_ ? inputBackend_->capabilities().supportsInjection : false;
    cap.canSendControl = true;
    cap.screenRect = effectiveLocalScreenRect(st.pub.localCaptureRegion);
    if (const QScreen* primary = QGuiApplication::primaryScreen()) {
        cap.scalePercent = static_cast<quint16>(qBound(50, qRound(primary->devicePixelRatio() * 100.0), 400));
    }
    transmit(friendId, encodeCapability(cap));
}

void RemoteControlManager::requestControl(uint32_t friendId, const QString& passcode, bool viewOnly)
{
    InternalState& st = peers_[friendId];
    if (st.pub.capabilitiesKnown && (!st.pub.remoteCaps.enabled || !st.pub.remoteCaps.canReceiveInput)) {
        const QString msg = !st.pub.remoteCaps.enabled
            ? tr("对方尚未在「设置 → 音视频」开启远程控制")
            : stopReasonText(StopReason::PlatformUnsupported);
        qInfo() << "[RemoteControl] requestControl blocked friend=" << friendId << "reason=" << msg;
        emit controlNotice(friendId, msg);
        return;
    }
    uint32_t reqId = QRandomGenerator::global()->generate();
    if (reqId == 0) {
        reqId = 1;
    }
    st.pub.pendingRequestId = reqId;
    st.pub.awaitingAuth = true;
    st.pub.viewOnly = viewOnly;
    ControlRequest req{reqId, passcode, viewOnly};
    const bool sent = transmit(friendId, encodeControlRequest(req));
    qInfo() << "[RemoteControl] sent ControlRequest friend=" << friendId << "reqId=" << reqId
            << "viewOnly=" << viewOnly << "sent=" << sent;
    emit peerStatusChanged(friendId);
}

void RemoteControlManager::setViewOnly(uint32_t friendId, bool viewOnly)
{
    auto it = peers_.find(friendId);
    if (it == peers_.end() || it->pub.viewOnly == viewOnly) {
        return;
    }
    it->pub.viewOnly = viewOnly;
    emit peerStatusChanged(friendId);
}

void RemoteControlManager::stopControl(uint32_t friendId, StopReason reason)
{
    auto it = peers_.find(friendId);
    if (it == peers_.end()) {
        return;
    }
    if (it->pub.beingControlled) {
        endControlledSession(friendId, *it, reason, true);
    }
    if (it->pub.controlling || it->pub.awaitingAuth) {
        endControllerSession(friendId, *it, reason, true);
    }
    emit peerStatusChanged(friendId);
}

void RemoteControlManager::respondToControlRequest(uint32_t friendId, uint32_t requestId,
                                                   bool accept, StopReason rejectReason)
{
    auto it = peers_.find(friendId);
    if (it == peers_.end() || it->inboundPendingReqId == 0 || it->inboundPendingReqId != requestId) {
        return;
    }
    it->inboundPendingReqId = 0;

    if (!accept || !settings_.getRemoteControlEnabled()) {
        ControlAuth deny;
        deny.requestId = requestId;
        deny.accepted = false;
        deny.reason = !settings_.getRemoteControlEnabled() ? StopReason::Disabled : rejectReason;
        transmit(friendId, encodeControlAuth(deny));
        qInfo() << "[RemoteControl] respondToControlRequest denied friend=" << friendId
                << "reqId=" << requestId << "reason=" << static_cast<int>(deny.reason);
        emit peerStatusChanged(friendId);
        return;
    }

    if (!inputBackend_ || !inputBackend_->capabilities().supportsInjection) {
        ControlAuth deny;
        deny.requestId = requestId;
        deny.accepted = false;
        deny.reason = StopReason::PlatformUnsupported;
        transmit(friendId, encodeControlAuth(deny));
        emit controlNotice(friendId, inputBackend_ ? inputBackend_->capabilities().guidance
                                                   : stopReasonText(StopReason::PlatformUnsupported));
        emit peerStatusChanged(friendId);
        return;
    }

    uint32_t token = QRandomGenerator::global()->generate();
    if (token == 0) {
        token = 1;
    }
    it->pub.beingControlled = true;
    it->pub.controlledToken = token;
    it->pub.clipboardAllowed = settings_.getRemoteControlAllowClipboard();
    it->pub.blockDangerousHotkeys = settings_.getRemoteControlBlockDangerousHotkeys();
    it->lastHeartbeatSeen.restart();
    if (!watchdogTimer_.isActive()) {
        watchdogTimer_.start();
    }

    ControlAuth ok;
    ok.requestId = requestId;
    ok.sessionToken = token;
    ok.accepted = true;
    ok.allowClipboard = it->pub.clipboardAllowed;
    ok.blockDangerousHotkeys = it->pub.blockDangerousHotkeys;
    ok.screenRect = effectiveLocalScreenRect(it->pub.localCaptureRegion);
    transmit(friendId, encodeControlAuth(ok));
    emit controlledStateChanged(friendId, true);
    emit peerStatusChanged(friendId);
}

void RemoteControlManager::queueMouseMove(uint32_t friendId, uint16_t normX, uint16_t normY)
{
    auto it = peers_.find(friendId);
    if (it == peers_.end() || !it->pub.controlling || it->pub.viewOnly || it->pub.controllerToken == 0) {
        return;
    }
    if (!it->lastMoveSent.isValid() || it->lastMoveSent.elapsed() >= 12) {
        it->hasPendingMove = false;
        it->lastMoveSent.restart();
        transmit(friendId, encodeMouseMove({it->pub.controllerToken, normX, normY}));
        return;
    }
    it->hasPendingMove = true;
    it->pendingMoveX = normX;
    it->pendingMoveY = normY;
    if (!moveFlushTimer_.isActive()) {
        moveFlushTimer_.start();
    }
}

void RemoteControlManager::flushPendingMoves()
{
    for (auto it = peers_.begin(); it != peers_.end(); ++it) {
        if (it->hasPendingMove && it->pub.controlling && !it->pub.viewOnly && it->pub.controllerToken != 0) {
            it->hasPendingMove = false;
            it->lastMoveSent.restart();
            transmit(it.key(), encodeMouseMove({it->pub.controllerToken, it->pendingMoveX, it->pendingMoveY}));
        } else {
            it->hasPendingMove = false;
        }
    }
}

void RemoteControlManager::sendMouseButton(uint32_t friendId, uint16_t normX, uint16_t normY,
                                           uint8_t button, bool pressed)
{
    auto it = peers_.find(friendId);
    if (it == peers_.end() || !it->pub.controlling || it->pub.viewOnly || it->pub.controllerToken == 0) {
        return;
    }
    it->hasPendingMove = false;
    it->lastMoveSent.restart();
    transmit(friendId, encodeMouseButton({it->pub.controllerToken, normX, normY, button, pressed}));
}

void RemoteControlManager::sendMouseWheel(uint32_t friendId, uint16_t normX, uint16_t normY,
                                          int16_t deltaX, int16_t deltaY)
{
    auto it = peers_.find(friendId);
    if (it == peers_.end() || !it->pub.controlling || it->pub.viewOnly || it->pub.controllerToken == 0) {
        return;
    }
    it->hasPendingMove = false;
    transmit(friendId, encodeMouseWheel({it->pub.controllerToken, normX, normY, deltaX, deltaY}));
}

void RemoteControlManager::sendKeyEvent(uint32_t friendId, uint32_t qtKey, uint16_t modifiers,
                                        bool pressed, bool autoRepeat, const QString& text)
{
    auto it = peers_.find(friendId);
    if (it == peers_.end() || !it->pub.controlling || it->pub.viewOnly || it->pub.controllerToken == 0) {
        return;
    }
    if (it->pub.blockDangerousHotkeys && isDangerousHotkey(qtKey, modifiers)) {
        emit controlNotice(friendId, tr("已按安全策略拦截系统高危快捷键"));
        return;
    }
    transmit(friendId, encodeKeyEvent({it->pub.controllerToken, qtKey, modifiers, pressed, autoRepeat, text}));
}

void RemoteControlManager::releaseControllerModifiers(uint32_t friendId)
{
    auto it = peers_.find(friendId);
    if (it == peers_.end() || !it->pub.controlling || it->pub.viewOnly || it->pub.controllerToken == 0) {
        return;
    }
    for (uint32_t modKey : {uint32_t(Qt::Key_Shift), uint32_t(Qt::Key_Control),
                            uint32_t(Qt::Key_Alt), uint32_t(Qt::Key_Meta)}) {
        transmit(friendId, encodeKeyEvent({it->pub.controllerToken, modKey, 0, false, false, QString()}));
    }
}

void RemoteControlManager::sendClipboardNow(uint32_t friendId, const QString& text)
{
    auto it = peers_.find(friendId);
    if (it == peers_.end() || (!it->pub.controlling && !it->pub.beingControlled)
        || !it->pub.clipboardAllowed || !settings_.getRemoteControlAllowClipboard()) {
        return;
    }
    const uint32_t token = it->pub.controlling ? it->pub.controllerToken : it->pub.controlledToken;
    if (token == 0 || text.isEmpty()) {
        return;
    }
    lastClipboardSha256_ = QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha256);
    QByteArray utf8 = text.toUtf8();
    if (utf8.size() <= kMaxClipboardBytes) {
        transmit(friendId, encodeClipboardText({token, text}));
        return;
    }
    QString clipped = text;
    while (clipped.toUtf8().size() > kMaxLongClipboardBytes && !clipped.isEmpty()) {
        clipped.chop(qMax(1, clipped.size() / 8));
    }
    utf8 = clipped.toUtf8();
    if (utf8.isEmpty()) {
        return;
    }
    const int total = (utf8.size() + kMaxClipboardChunkPayload - 1) / kMaxClipboardChunkPayload;
    if (total <= 0 || total > kMaxClipboardChunks) {
        return;
    }
    const uint32_t transferId = ++it->clipboardTransferSeq;
    for (int idx = 0; idx < total; ++idx) {
        const QByteArray slice = utf8.mid(idx * kMaxClipboardChunkPayload, kMaxClipboardChunkPayload);
        transmit(friendId, encodeClipboardChunk({token, transferId,
                                                 static_cast<uint16_t>(total),
                                                 static_cast<uint16_t>(idx), slice}));
    }
}

void RemoteControlManager::onLocalClipboardChanged()
{
    if (applyingRemoteClipboard_ || !settings_.getRemoteControlAllowClipboard()) {
        return;
    }
    const QClipboard* clipboard = QGuiApplication::clipboard();
    if (!clipboard) {
        return;
    }
    const QString text = clipboard->text();
    if (text.isEmpty() || text.toUtf8().size() > kMaxClipboardBytes) {
        return;
    }
    const QByteArray digest = QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha256);
    if (digest == lastClipboardSha256_) {
        return;
    }
    lastClipboardSha256_ = digest;
    for (auto it = peers_.begin(); it != peers_.end(); ++it) {
        if ((it->pub.controlling && !it->pub.viewOnly) || it->pub.beingControlled) {
            if (it->pub.clipboardAllowed) {
                sendClipboardNow(it.key(), text);
            }
        }
    }
}

void RemoteControlManager::sendHeartbeats()
{
    bool anyController = false;
    for (auto it = peers_.begin(); it != peers_.end(); ++it) {
        if (it->pub.controlling && it->pub.controllerToken != 0) {
            anyController = true;
            transmit(it.key(), encodeHeartbeat({it->pub.controllerToken, ++it->heartbeatSeq}));
        }
    }
    if (!anyController) {
        heartbeatTimer_.stop();
    }
}

void RemoteControlManager::checkWatchdogs()
{
    bool anyControlled = false;
    const auto ids = peers_.keys();
    for (uint32_t friendId : ids) {
        auto it = peers_.find(friendId);
        if (it == peers_.end() || !it->pub.beingControlled) {
            continue;
        }
        anyControlled = true;
        if (it->lastHeartbeatSeen.isValid() && it->lastHeartbeatSeen.elapsed() > 10000) {
            endControlledSession(friendId, *it, StopReason::HeartbeatTimeout, true);
            emit peerStatusChanged(friendId);
        }
    }
    if (!anyControlled) {
        watchdogTimer_.stop();
    }
}

void RemoteControlManager::handleIncomingPacket(uint32_t friendId, const QByteArray& packet)
{
    const auto type = parsePacketType(packet);
    if (!type) {
        return;
    }
    InternalState& st = peers_[friendId];

    switch (*type) {
    case PacketType::Capability: {
        const auto cap = decodeCapability(packet);
        if (!cap) {
            return;
        }
        const bool wasUnknown = !st.pub.capabilitiesKnown;
        st.pub.capabilitiesKnown = true;
        st.pub.remoteCaps = *cap;
        qInfo() << "[RemoteControl] recv Capability friend=" << friendId << "enabled=" << cap->enabled
                << "sharing=" << cap->sharingScreen << "auth=" << static_cast<int>(cap->authMode)
                << "canRecv=" << cap->canReceiveInput << "isCaller=" << st.isCallInitiator;
        if (!cap->enabled && (st.pub.controlling || st.pub.awaitingAuth)) {
            endControllerSession(friendId, st, StopReason::Disabled, false);
        }
        if (wasUnknown && st.callActive) {
            broadcastCapabilities(friendId);
        }
        emit peerStatusChanged(friendId);

        // 谁先发起视频通话，接通后若对端已开启远程控制，则自动由发起方发送远程控制请求
        if (st.callActive && st.isCallInitiator && st.isVideoCall && !st.autoRequestedThisCall
            && !st.pub.controlling && !st.pub.awaitingAuth && !st.pub.beingControlled
            && cap->enabled && cap->canReceiveInput) {
            st.autoRequestedThisCall = true;
            if (cap->authMode == AuthMode::Passcode) {
                emit passcodeControlPromptNeeded(friendId);
            } else {
                requestControl(friendId, QString(), false);
            }
        }
        return;
    }
    case PacketType::ControlRequest: {
        const auto req = decodeControlRequest(packet);
        if (!req) {
            return;
        }
        qInfo() << "[RemoteControl] recv ControlRequest friend=" << friendId << "reqId=" << req->requestId
                << "enabled=" << settings_.getRemoteControlEnabled()
                << "authMode=" << settings_.getRemoteControlAuthMode();
        if (!settings_.getRemoteControlEnabled()) {
            transmit(friendId, encodeControlAuth({req->requestId, 0, false, false, true, StopReason::Disabled, {}}));
            return;
        }
        if (!inputBackend_ || !inputBackend_->capabilities().supportsInjection) {
            transmit(friendId, encodeControlAuth({req->requestId, 0, false, false, true, StopReason::PlatformUnsupported, {}}));
            emit controlNotice(friendId, inputBackend_ ? inputBackend_->capabilities().guidance
                                                       : stopReasonText(StopReason::PlatformUnsupported));
            return;
        }

        const auto mode = static_cast<AuthMode>(settings_.getRemoteControlAuthMode());
        st.inboundPendingReqId = req->requestId;
        st.pendingReqViewOnly = req->viewOnly;

        if (mode == AuthMode::Passcode) {
            const QString configured = settings_.getRemoteControlPasscode();
            if (configured.isEmpty() || !constantTimeEqual(configured, req->passcode)) {
                st.inboundPendingReqId = 0;
                transmit(friendId, encodeControlAuth({req->requestId, 0, false, false, true, StopReason::WrongPasscode, {}}));
                emit controlNotice(friendId, tr("有好友尝试控制您的电脑，但输入的协助口令有误"));
                return;
            }
            respondToControlRequest(friendId, req->requestId, true);
            return;
        }

        if (mode == AuthMode::TrustedFriendsAuto && !st.friendPk.isEmpty()
            && settings_.getRemoteControlTrusted(st.friendPk)) {
            respondToControlRequest(friendId, req->requestId, true);
            return;
        }

        emit controlPromptRequested(friendId, req->requestId, req->viewOnly);
        return;
    }
    case PacketType::ControlAuth: {
        const auto auth = decodeControlAuth(packet);
        if (!auth || !st.pub.awaitingAuth || auth->requestId != st.pub.pendingRequestId) {
            return;
        }
        qInfo() << "[RemoteControl] recv ControlAuth friend=" << friendId << "accepted=" << auth->accepted
                << "reason=" << static_cast<int>(auth->reason);
        st.pub.awaitingAuth = false;
        st.pub.pendingRequestId = 0;
        if (!auth->accepted || auth->sessionToken == 0) {
            emit controlNotice(friendId, stopReasonText(auth->reason));
            emit peerStatusChanged(friendId);
            return;
        }
        st.pub.controlling = true;
        st.pub.controllerToken = auth->sessionToken;
        st.pub.clipboardAllowed = auth->allowClipboard;
        st.pub.blockDangerousHotkeys = auth->blockDangerousHotkeys;
        st.pub.remoteCaps.screenRect = auth->screenRect;
        if (!heartbeatTimer_.isActive()) {
            heartbeatTimer_.start();
        }
        emit controlNotice(friendId, tr("已建立远程控制连接"));
        emit peerStatusChanged(friendId);
        return;
    }
    case PacketType::ControlStop: {
        const auto stop = decodeControlStop(packet);
        if (!stop) {
            return;
        }
        qInfo() << "[RemoteControl] recv ControlStop friend=" << friendId
                << "reason=" << static_cast<int>(stop->reason);
        if (st.pub.beingControlled && stop->sessionToken == st.pub.controlledToken) {
            endControlledSession(friendId, st, stop->reason, false);
        }
        if ((st.pub.controlling || st.pub.awaitingAuth)
            && (stop->sessionToken == 0 || stop->sessionToken == st.pub.controllerToken)) {
            endControllerSession(friendId, st, stop->reason, false);
        }
        emit peerStatusChanged(friendId);
        return;
    }
    case PacketType::MouseMove: {
        const auto ev = decodeMouseMove(packet);
        if (!ev || !st.pub.beingControlled || ev->sessionToken != st.pub.controlledToken
            || !settings_.getRemoteControlEnabled()) {
            return;
        }
        st.lastHeartbeatSeen.restart();
        if (coreAv_) {
            coreAv_->notifyRemoteInputActivity(friendId);
        }
        if (inputBackend_) {
            inputBackend_->injectMouseMove(ev->normX, ev->normY, st.pub.localCaptureRegion);
        }
        return;
    }
    case PacketType::MouseButton: {
        const auto ev = decodeMouseButton(packet);
        if (!ev || !st.pub.beingControlled || ev->sessionToken != st.pub.controlledToken
            || !settings_.getRemoteControlEnabled()) {
            return;
        }
        st.lastHeartbeatSeen.restart();
        if (coreAv_) {
            coreAv_->notifyRemoteInputActivity(friendId);
        }
        if (inputBackend_) {
            inputBackend_->injectMouseButton(ev->normX, ev->normY, st.pub.localCaptureRegion,
                                             ev->button, ev->pressed);
        }
        return;
    }
    case PacketType::MouseWheel: {
        const auto ev = decodeMouseWheel(packet);
        if (!ev || !st.pub.beingControlled || ev->sessionToken != st.pub.controlledToken
            || !settings_.getRemoteControlEnabled()) {
            return;
        }
        st.lastHeartbeatSeen.restart();
        if (coreAv_) {
            coreAv_->notifyRemoteInputActivity(friendId);
        }
        if (inputBackend_) {
            inputBackend_->injectMouseWheel(ev->normX, ev->normY, st.pub.localCaptureRegion,
                                            ev->deltaX, ev->deltaY);
        }
        return;
    }
    case PacketType::KeyEvent: {
        const auto ev = decodeKeyEvent(packet);
        if (!ev || !st.pub.beingControlled || ev->sessionToken != st.pub.controlledToken
            || !settings_.getRemoteControlEnabled()) {
            return;
        }
        st.lastHeartbeatSeen.restart();
        if (settings_.getRemoteControlBlockDangerousHotkeys()
            && isDangerousHotkey(ev->qtKey, ev->modifiers)) {
            return;
        }
        if (coreAv_) {
            coreAv_->notifyRemoteInputActivity(friendId);
        }
        if (inputBackend_) {
            inputBackend_->injectKey(ev->qtKey, ev->modifiers, ev->pressed, ev->autoRepeat, ev->text);
        }
        return;
    }
    case PacketType::ClipboardText: {
        const auto ev = decodeClipboardText(packet);
        if (!ev || !settings_.getRemoteControlAllowClipboard()) {
            return;
        }
        const bool validControlled = st.pub.beingControlled && ev->sessionToken == st.pub.controlledToken;
        const bool validController = st.pub.controlling && ev->sessionToken == st.pub.controllerToken;
        if ((!validControlled && !validController) || !st.pub.clipboardAllowed) {
            return;
        }
        const QByteArray digest = QCryptographicHash::hash(ev->text.toUtf8(), QCryptographicHash::Sha256);
        lastClipboardSha256_ = digest;
        emit testClipboardReceived(friendId, ev->text);
        if (QClipboard* clipboard = QGuiApplication::clipboard()) {
            applyingRemoteClipboard_ = true;
            clipboard->setText(ev->text);
            applyingRemoteClipboard_ = false;
        }
        return;
    }
    case PacketType::ClipboardChunk: {
        const auto ch = decodeClipboardChunk(packet);
        if (!ch || !settings_.getRemoteControlAllowClipboard()) {
            return;
        }
        const bool validControlled = st.pub.beingControlled && ch->sessionToken == st.pub.controlledToken;
        const bool validController = st.pub.controlling && ch->sessionToken == st.pub.controllerToken;
        if ((!validControlled && !validController) || !st.pub.clipboardAllowed) {
            return;
        }
        if (st.rxClipboardTransferId != ch->transferId || st.rxClipboardTotal != ch->totalChunks) {
            st.rxClipboardTransferId = ch->transferId;
            st.rxClipboardTotal = ch->totalChunks;
            st.rxClipboardReceived = 0;
            st.rxClipboardChunks.fill(QByteArray(), ch->totalChunks);
        }
        if (ch->chunkIndex >= st.rxClipboardChunks.size()) {
            return;
        }
        if (st.rxClipboardChunks[ch->chunkIndex].isNull()) {
            ++st.rxClipboardReceived;
        }
        st.rxClipboardChunks[ch->chunkIndex] = ch->payload;
        if (st.rxClipboardReceived < st.rxClipboardTotal) {
            return;
        }
        QByteArray fullUtf8;
        for (const QByteArray& part : st.rxClipboardChunks) {
            fullUtf8.append(part);
            if (fullUtf8.size() > kMaxLongClipboardBytes) {
                st.rxClipboardChunks.clear();
                st.rxClipboardReceived = 0;
                return;
            }
        }
        st.rxClipboardChunks.clear();
        st.rxClipboardReceived = 0;
        const QString fullText = QString::fromUtf8(fullUtf8);
        const QByteArray digest = QCryptographicHash::hash(fullText.toUtf8(), QCryptographicHash::Sha256);
        lastClipboardSha256_ = digest;
        emit testClipboardReceived(friendId, fullText);
        if (QClipboard* clipboard = QGuiApplication::clipboard()) {
            applyingRemoteClipboard_ = true;
            clipboard->setText(fullText);
            applyingRemoteClipboard_ = false;
        }
        return;
    }
    case PacketType::Heartbeat: {
        const auto hb = decodeHeartbeat(packet);
        if (hb && st.pub.beingControlled && hb->sessionToken == st.pub.controlledToken) {
            st.lastHeartbeatSeen.restart();
        }
        return;
    }
    }
}

void RemoteControlManager::endControlledSession(uint32_t friendId, InternalState& st,
                                                StopReason reason, bool notifyPeer)
{
    const uint32_t token = st.pub.controlledToken;
    st.pub.beingControlled = false;
    st.pub.controlledToken = 0;
    st.inboundPendingReqId = 0;
    st.rxClipboardChunks.clear();
    st.rxClipboardReceived = 0;
    if (inputBackend_) {
        inputBackend_->releaseAllModifiers();
    }
    if (notifyPeer && token != 0) {
        transmit(friendId, encodeControlStop({token, reason}));
    }
    emit controlledStateChanged(friendId, false);
    emit controlNotice(friendId, stopReasonText(reason));
}

void RemoteControlManager::endControllerSession(uint32_t friendId, InternalState& st,
                                                StopReason reason, bool notifyPeer)
{
    const uint32_t token = st.pub.controllerToken;
    st.pub.controlling = false;
    st.pub.awaitingAuth = false;
    st.pub.pendingRequestId = 0;
    st.pub.controllerToken = 0;
    st.hasPendingMove = false;
    st.rxClipboardChunks.clear();
    st.rxClipboardReceived = 0;
    if (notifyPeer && token != 0) {
        transmit(friendId, encodeControlStop({token, reason}));
    }
    emit controlNotice(friendId, stopReasonText(reason));
}

bool RemoteControlManager::transmit(uint32_t friendId, const QByteArray& packet) const
{
    if (customSender_) {
        return customSender_(friendId, packet);
    }
    if (core_) {
        return core_->sendRemoteControlPacket(friendId, packet);
    }
    return false;
}
