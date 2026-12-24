/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/core/callqualitycontroller.h"
#include "src/core/remotecontrolmanager.h"
#include "src/core/toxpk.h"
#include "src/net/remotecontrolprotocol.h"
#include "src/persistence/paths.h"
#include "src/persistence/settings.h"
#include "src/platform/remotecontrol/remoteinputbackend.h"
#include "src/video/videosurface.h"
#include "src/widget/tool/imessageboxmanager.h"

#include <QElapsedTimer>
#include <QFocusEvent>
#include <QInputMethodEvent>
#include <QPixmap>
#include <QPointer>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <memory>
#include <vector>

namespace {

class MockMessageBoxManager final : public IMessageBoxManager
{
public:
    void showInfo(const QString&, const QString&) override {}
    void showWarning(const QString&, const QString&) override {}
    void showError(const QString&, const QString&) override {}
    bool askQuestion(const QString&, const QString&, bool, bool, bool) override { return true; }
    bool askQuestion(const QString&, const QString&, const QString&, const QString&, bool,
                     bool) override
    {
        return true;
    }
    void confirmExecutableOpen(const QFileInfo&) override {}
};

class MockInputBackend final : public RemoteInputBackend
{
public:
    struct RecordedKey {
        uint32_t qtKey = 0;
        uint16_t modifiers = 0;
        bool pressed = false;
        QString text;
    };

    RemoteInputCapabilities capabilities() const override
    {
        return RemoteInputCapabilities{true, false, QStringLiteral("MockBackend"), QString()};
    }

    QRect screenGeometry(const QRect& captureRegion) const override
    {
        return captureRegion.isValid() ? captureRegion : QRect(0, 0, 1920, 1080);
    }

    bool injectMouseMove(uint16_t normX, uint16_t normY, const QRect& screenRect) override
    {
        moves.append(normalizedToPixel(normX, normY, screenRect));
        return true;
    }

    bool injectMouseButton(uint16_t normX, uint16_t normY, const QRect& screenRect, uint8_t button,
                           bool pressed) override
    {
        buttons.append(QStringLiteral("%1:%2:%3:%4")
                           .arg(button)
                           .arg(pressed ? 1 : 0)
                           .arg(normalizedToPixel(normX, normY, screenRect).x())
                           .arg(normalizedToPixel(normX, normY, screenRect).y()));
        return true;
    }

    bool injectMouseWheel(uint16_t, uint16_t, const QRect&, int16_t deltaX, int16_t deltaY) override
    {
        wheelYTotal += deltaY;
        wheelXTotal += deltaX;
        return true;
    }

    bool injectKey(uint32_t qtKey, uint16_t modifiers, bool pressed, bool, const QString& text) override
    {
        keys.append(RecordedKey{qtKey, modifiers, pressed, text});
        return true;
    }

    void releaseAllModifiers() override { ++releaseAllCalls; }

    QList<QPoint> moves;
    QStringList buttons;
    int wheelXTotal = 0;
    int wheelYTotal = 0;
    QList<RecordedKey> keys;
    int releaseAllCalls = 0;
};

} // namespace

class TestRemoteControl : public QObject
{
    Q_OBJECT
private slots:
    void protocolRoundTripAndValidation();
    void callQualityScreenShareCompression();
    void videoSurfaceFitEntireAndNormalizedMapping();
    void managerLoopbackDefaultOffAndAuthModes();
    void callerAutoRequestsControlWithoutPreScreenShare();
    void longClipboardChunkingAndImeInput();
};

void TestRemoteControl::protocolRoundTripAndValidation()
{
    using namespace RemoteControl;

    // 非远程控制包（包括 0xBC 群身份绑定包）必须直接拒绝识别
    QByteArray groupPacket;
    groupPacket.append(static_cast<char>(0xBC));
    groupPacket.append("QTGP1\x01");
    QVERIFY(!isRemoteControlPacket(groupPacket));
    QVERIFY(!decodeCapability(groupPacket).has_value());

    Capabilities cap;
    cap.enabled = true;
    cap.sharingScreen = true;
    cap.authMode = AuthMode::Passcode;
    cap.allowClipboard = false;
    cap.blockDangerousHotkeys = true;
    cap.canReceiveInput = true;
    cap.canSendControl = true;
    cap.screenRect = QRect(100, 50, 2560, 1440);
    cap.scalePercent = 150;
    const QByteArray capPkt = encodeCapability(cap);
    QVERIFY(isRemoteControlPacket(capPkt));
    const auto decCap = decodeCapability(capPkt);
    QVERIFY(decCap.has_value());
    QCOMPARE(decCap->enabled, true);
    QCOMPARE(decCap->sharingScreen, true);
    QCOMPARE(decCap->authMode, AuthMode::Passcode);
    QCOMPARE(decCap->allowClipboard, false);
    QCOMPARE(decCap->screenRect, QRect(100, 50, 2560, 1440));
    QCOMPARE(decCap->scalePercent, quint16(150));

    // 截断包校验
    QVERIFY(!decodeCapability(capPkt.left(capPkt.size() - 3)).has_value());

    ControlRequest req{42, QStringLiteral("A7B9K2"), true};
    const auto decReq = decodeControlRequest(encodeControlRequest(req));
    QVERIFY(decReq.has_value());
    QCOMPARE(decReq->requestId, 42u);
    QCOMPARE(decReq->passcode, QStringLiteral("A7B9K2"));
    QCOMPARE(decReq->viewOnly, true);

    ControlAuth auth{42, 0x1234ABCDu, true, true, true, StopReason::UserStopped, QRect(0, 0, 1920, 1080)};
    const auto decAuth = decodeControlAuth(encodeControlAuth(auth));
    QVERIFY(decAuth.has_value());
    QCOMPARE(decAuth->sessionToken, 0x1234ABCDu);
    QCOMPARE(decAuth->accepted, true);
    QCOMPARE(decAuth->screenRect, QRect(0, 0, 1920, 1080));

    MouseWheel wheel{0x1234ABCDu, 32768, 16384, -60, 120};
    const auto decWheel = decodeMouseWheel(encodeMouseWheel(wheel));
    QVERIFY(decWheel.has_value());
    QCOMPARE(decWheel->deltaX, int16_t(-60));
    QCOMPARE(decWheel->deltaY, int16_t(120));

    KeyEvent kev{0x1234ABCDu, uint32_t(Qt::Key_A), 0x02, true, false, QStringLiteral("a")};
    const auto decKey = decodeKeyEvent(encodeKeyEvent(kev));
    QVERIFY(decKey.has_value());
    QCOMPARE(decKey->qtKey, uint32_t(Qt::Key_A));
    QCOMPARE(decKey->modifiers, uint16_t(0x02));
    QCOMPARE(decKey->text, QStringLiteral("a"));

    // 高危快捷键校验
    QVERIFY(isDangerousHotkey(Qt::Key_Delete, 0x02 | 0x04)); // Ctrl+Alt+Del
    QVERIFY(isDangerousHotkey(Qt::Key_L, 0x08));             // Win+L 锁屏
    QVERIFY(isDangerousHotkey(Qt::Key_PowerOff, 0));
    QVERIFY(!isDangerousHotkey(Qt::Key_Tab, 0x04));          // Alt+Tab 应放行
    QVERIFY(!isDangerousHotkey(Qt::Key_C, 0x02));            // Ctrl+C 应放行

    QVERIFY(constantTimeEqual(QStringLiteral("SECRET9"), QStringLiteral("SECRET9")));
    QVERIFY(!constantTimeEqual(QStringLiteral("SECRET9"), QStringLiteral("SECRET8")));
    QVERIFY(!constantTimeEqual(QStringLiteral("SECRET9"), QStringLiteral("SECRET")));
}

void TestRemoteControl::callQualityScreenShareCompression()
{
    CallQualityController controller;
    const uint32_t friendId = 7;
    controller.setScreenShareMode(friendId, true);
    QVERIFY(controller.isScreenShareMode(friendId));

    // 带宽逐步爬升但始终收敛在 [160, 950] kbps 紧凑区间，保持文字清晰同时杜绝浪费带宽
    CallQualityController::VideoProfile high;
    for (int i = 0; i < 12; ++i) {
        high = controller.updateVideoBitrate(friendId, 4000);
        QVERIFY(high.bitrate <= CallQualityController::kScreenMaxBitrateKbps);
    }
    QCOMPARE(high.bitrate, CallQualityController::kScreenMaxBitrateKbps);
    QVERIFY(high.maximumFrame.width() >= 1920);
    QVERIFY(high.maximumFrame.height() >= 1080);

    // 多次低推荐码率平滑收敛后不得低于 160 kbps，且保持 960x540 可读清晰度
    CallQualityController::VideoProfile low;
    for (int i = 0; i < 12; ++i) {
        low = controller.updateVideoBitrate(friendId, 50);
    }
    QVERIFY(low.bitrate >= CallQualityController::kScreenMinBitrateKbps);
    QVERIFY(low.maximumFrame.width() >= 960);
    QVERIFY(low.maximumFrame.height() >= 540);

    // 静止画面去重：首帧放行，超过单帧间隔(125ms)但处于静止保活期(<1200ms)内相同签名仍跳过，内容变化立刻放行
    QVERIFY(controller.shouldSendVideoFrame(friendId, 0xAA11223344556677ULL));
    QTest::qWait(145);
    QVERIFY(!controller.shouldSendVideoFrame(friendId, 0xAA11223344556677ULL));
    QVERIFY(controller.shouldSendVideoFrame(friendId, 0xBB11223344556677ULL));

    // 输入交互激励后保持活跃发帧间隔
    controller.notifyInputActivity(friendId);
    const auto boosted = controller.videoProfile(friendId);
    QVERIFY(boosted.frameIntervalMs <= 125);
}

void TestRemoteControl::videoSurfaceFitEntireAndNormalizedMapping()
{
    VideoSurface surface(QPixmap(), nullptr, true);
    surface.resize(1000, 1000);
    surface.setFitEntireFrame(true); // 启用完整画面适应，不裁剪桌面边缘
    QVERIFY(surface.isFitEntireFrame());
    QVERIFY(surface.isExpanding());

    const QRect bounds = surface.getBoundingRect();
    QVERIFY(!bounds.isEmpty());
    QVERIFY(bounds.width() <= 1000 && bounds.height() <= 1000);

    uint16_t nx = 0;
    uint16_t ny = 0;
    QVERIFY(surface.mapPointToNormalized(bounds.center(), nx, ny, false));
    QVERIFY(nx > 30000 && nx < 36000);
    QVERIFY(ny > 30000 && ny < 36000);

    // 越界坐标非拖拽模式返回 false，拖拽钳位模式返回 true 并落入合法区间
    QVERIFY(!surface.mapPointToNormalized(QPointF(-50, -50), nx, ny, false));
    QVERIFY(surface.mapPointToNormalized(QPointF(-50, -50), nx, ny, true));
    QCOMPARE(nx, uint16_t(0));
    QCOMPARE(ny, uint16_t(0));
}

void TestRemoteControl::managerLoopbackDefaultOffAndAuthModes()
{
    QTemporaryDir dirCtrl;
    QTemporaryDir dirPeer;
    QVERIFY(dirCtrl.isValid());
    QVERIFY(dirPeer.isValid());

    MockMessageBoxManager msgs;
    auto ctrlSettingsPtr = std::make_unique<Settings>(msgs, Paths::Portable::Portable);
    ctrlSettingsPtr->getPaths().setPortablePath(dirCtrl.path());
    auto peerSettingsPtr = std::make_unique<Settings>(msgs, Paths::Portable::Portable);
    peerSettingsPtr->getPaths().setPortablePath(dirPeer.path());
    Settings& ctrlSettings = *ctrlSettingsPtr;
    Settings& peerSettings = *peerSettingsPtr;

    // 默认必须关闭远程控制
    QCOMPARE(peerSettings.getRemoteControlEnabled(), false);

    auto ctrlMgrPtr = std::make_unique<RemoteControlManager>(ctrlSettings);
    auto peerMgrPtr = std::make_unique<RemoteControlManager>(peerSettings);
    RemoteControlManager& ctrlMgr = *ctrlMgrPtr;
    RemoteControlManager& peerMgr = *peerMgrPtr;

    auto backendOwned = std::make_unique<MockInputBackend>();
    MockInputBackend* peerBackend = backendOwned.get();
    peerMgr.setInputBackend(std::move(backendOwned));

    const ToxPk ctrlPk(QByteArray(ToxPk::size, 'c'));
    const ToxPk peerPk(QByteArray(ToxPk::size, 'p'));
    const uint32_t kPeerIdOnCtrl = 1;
    const uint32_t kCtrlIdOnPeer = 2;

    ctrlMgr.setFriendPublicKey(kPeerIdOnCtrl, peerPk);
    peerMgr.setFriendPublicKey(kCtrlIdOnPeer, ctrlPk);

    const QPointer<RemoteControlManager> ctrlPtr(&ctrlMgr);
    const QPointer<RemoteControlManager> peerPtr(&peerMgr);

    ctrlMgr.setPacketSender([peerPtr, kCtrlIdOnPeer](uint32_t, const QByteArray& pkt) {
        QTimer::singleShot(0, peerPtr.data(), [peerPtr, kCtrlIdOnPeer, pkt] {
            if (peerPtr) {
                peerPtr->handleIncomingPacket(kCtrlIdOnPeer, pkt);
            }
        });
        return true;
    });
    peerMgr.setPacketSender([ctrlPtr, kPeerIdOnCtrl](uint32_t, const QByteArray& pkt) {
        QTimer::singleShot(0, ctrlPtr.data(), [ctrlPtr, kPeerIdOnCtrl, pkt] {
            if (ctrlPtr) {
                ctrlPtr->handleIncomingPacket(kPeerIdOnCtrl, pkt);
            }
        });
        return true;
    });

    ctrlMgr.onCallStarted(kPeerIdOnCtrl);
    peerMgr.onCallStarted(kCtrlIdOnPeer);
    peerMgr.setLocalScreenSharing(kCtrlIdOnPeer, true, QRect(0, 0, 1920, 1080));
    QTest::qWait(40);

    // 1. 默认关闭时，请求控制必须被拒绝
    ctrlMgr.requestControl(kPeerIdOnCtrl, QString(), false);
    QTest::qWait(40);
    QCOMPARE(ctrlMgr.statusForFriend(kPeerIdOnCtrl).controlling, false);
    QCOMPARE(peerMgr.statusForFriend(kCtrlIdOnPeer).beingControlled, false);

    // 2. 开启远程控制并设为口令模式：错误口令拒绝，正确口令建立会话
    peerSettings.setRemoteControlEnabled(true);
    peerSettings.setRemoteControlAuthMode(static_cast<int>(RemoteControl::AuthMode::Passcode));
    peerSettings.setRemoteControlPasscode(QStringLiteral("X8K4P2"));
    peerMgr.broadcastCapabilities(kCtrlIdOnPeer);
    QTest::qWait(40);

    ctrlMgr.requestControl(kPeerIdOnCtrl, QStringLiteral("WRONG"), false);
    QTest::qWait(40);
    QCOMPARE(ctrlMgr.statusForFriend(kPeerIdOnCtrl).controlling, false);

    ctrlMgr.requestControl(kPeerIdOnCtrl, QStringLiteral("X8K4P2"), false);
    QTest::qWait(40);
    QCOMPARE(ctrlMgr.statusForFriend(kPeerIdOnCtrl).controlling, true);
    QCOMPARE(peerMgr.statusForFriend(kCtrlIdOnPeer).beingControlled, true);

    // 3. 仅查看模式不得注入任何输入
    ctrlMgr.setViewOnly(kPeerIdOnCtrl, true);
    ctrlMgr.sendMouseButton(kPeerIdOnCtrl, 32768, 32768, 1, true);
    ctrlMgr.sendKeyEvent(kPeerIdOnCtrl, Qt::Key_A, 0, true, false, QStringLiteral("a"));
    QTest::qWait(40);
    QCOMPARE(peerBackend->buttons.size(), 0);
    QCOMPARE(peerBackend->keys.size(), 0);

    // 4. 恢复控制后：正常输入精确注入，高危快捷键（Ctrl+Alt+Del / Win+L）被安全拦截
    ctrlMgr.setViewOnly(kPeerIdOnCtrl, false);
    ctrlMgr.sendMouseButton(kPeerIdOnCtrl, 32768, 32768, 1, true);
    ctrlMgr.sendMouseButton(kPeerIdOnCtrl, 32768, 32768, 1, false);
    ctrlMgr.sendMouseWheel(kPeerIdOnCtrl, 32768, 32768, 0, 120);
    ctrlMgr.sendKeyEvent(kPeerIdOnCtrl, Qt::Key_A, 0, true, false, QStringLiteral("a"));
    ctrlMgr.sendKeyEvent(kPeerIdOnCtrl, Qt::Key_Delete, 0x02 | 0x04, true, false, QString());
    ctrlMgr.sendKeyEvent(kPeerIdOnCtrl, Qt::Key_L, 0x08, true, false, QString());
    QTest::qWait(40);
    QCOMPARE(peerBackend->buttons.size(), 2);
    QCOMPARE(peerBackend->wheelYTotal, 120);
    QCOMPARE(peerBackend->keys.size(), 1);
    QCOMPARE(peerBackend->keys.first().qtKey, uint32_t(Qt::Key_A));

    // 5. 停止控制必须通知对端并释放全部修饰键防止卡键
    ctrlMgr.stopControl(kPeerIdOnCtrl);
    QTest::qWait(40);
    QCOMPARE(ctrlMgr.statusForFriend(kPeerIdOnCtrl).controlling, false);
    QCOMPARE(peerMgr.statusForFriend(kCtrlIdOnPeer).beingControlled, false);
    QVERIFY(peerBackend->releaseAllCalls >= 1);

    // 6. 信任好友免确认模式 vs 未知好友弹窗模式
    peerSettings.setRemoteControlAuthMode(static_cast<int>(RemoteControl::AuthMode::TrustedFriendsAuto));
    peerSettings.setRemoteControlTrusted(ctrlPk, false);
    QSignalSpy promptSpy(&peerMgr, &RemoteControlManager::controlPromptRequested);
    ctrlMgr.requestControl(kPeerIdOnCtrl, QString(), false);
    QTest::qWait(40);
    QCOMPARE(promptSpy.count(), 1);
    const uint32_t reqId = promptSpy.first().at(1).toUInt();
    peerMgr.respondToControlRequest(kCtrlIdOnPeer, reqId, false);
    QTest::qWait(40);
    QCOMPARE(ctrlMgr.statusForFriend(kPeerIdOnCtrl).controlling, false);

    peerSettings.setRemoteControlTrusted(ctrlPk, true);
    ctrlMgr.requestControl(kPeerIdOnCtrl, QString(), false);
    QTest::qWait(40);
    QCOMPARE(ctrlMgr.statusForFriend(kPeerIdOnCtrl).controlling, true);
    QCOMPARE(peerMgr.statusForFriend(kCtrlIdOnPeer).beingControlled, true);

    peerMgr.onCallEnded(kCtrlIdOnPeer);
    QCOMPARE(peerMgr.statusForFriend(kCtrlIdOnPeer).beingControlled, false);
    QTest::qWait(20);
}

void TestRemoteControl::callerAutoRequestsControlWithoutPreScreenShare()
{
    QTemporaryDir dirCtrl;
    QTemporaryDir dirPeer;
    QVERIFY(dirCtrl.isValid());
    QVERIFY(dirPeer.isValid());

    MockMessageBoxManager msgs;
    auto ctrlSettingsPtr = std::make_unique<Settings>(msgs, Paths::Portable::Portable);
    ctrlSettingsPtr->getPaths().setPortablePath(dirCtrl.path());
    auto peerSettingsPtr = std::make_unique<Settings>(msgs, Paths::Portable::Portable);
    peerSettingsPtr->getPaths().setPortablePath(dirPeer.path());

    const ToxPk ctrlPk(QByteArray(ToxPk::size, 'x'));
    const ToxPk peerPk(QByteArray(ToxPk::size, 'y'));
    peerSettingsPtr->setRemoteControlEnabled(true);
    peerSettingsPtr->setRemoteControlAuthMode(static_cast<int>(RemoteControl::AuthMode::TrustedFriendsAuto));
    peerSettingsPtr->setRemoteControlTrusted(ctrlPk, true);

    auto ctrlMgrPtr = std::make_unique<RemoteControlManager>(*ctrlSettingsPtr);
    auto peerMgrPtr = std::make_unique<RemoteControlManager>(*peerSettingsPtr);
    auto backendOwned = std::make_unique<MockInputBackend>();
    MockInputBackend* peerBackend = backendOwned.get();
    peerMgrPtr->setInputBackend(std::move(backendOwned));

    const uint32_t kPeerIdOnCtrl = 10;
    const uint32_t kCtrlIdOnPeer = 20;
    ctrlMgrPtr->setFriendPublicKey(kPeerIdOnCtrl, peerPk);
    peerMgrPtr->setFriendPublicKey(kCtrlIdOnPeer, ctrlPk);

    const QPointer<RemoteControlManager> ctrlPtr(ctrlMgrPtr.get());
    const QPointer<RemoteControlManager> peerPtr(peerMgrPtr.get());
    ctrlMgrPtr->setPacketSender([peerPtr, kCtrlIdOnPeer](uint32_t, const QByteArray& pkt) {
        QTimer::singleShot(0, peerPtr.data(), [peerPtr, kCtrlIdOnPeer, pkt] {
            if (peerPtr) {
                peerPtr->handleIncomingPacket(kCtrlIdOnPeer, pkt);
            }
        });
        return true;
    });
    peerMgrPtr->setPacketSender([ctrlPtr, kPeerIdOnCtrl](uint32_t, const QByteArray& pkt) {
        QTimer::singleShot(0, ctrlPtr.data(), [ctrlPtr, kPeerIdOnCtrl, pkt] {
            if (ctrlPtr) {
                ctrlPtr->handleIncomingPacket(kPeerIdOnCtrl, pkt);
            }
        });
        return true;
    });

    // 谁先发起视频通话（isCaller=true），接通后无需对端手动点“共享屏幕”，即可自动请求并进入操控状态
    ctrlMgrPtr->onCallStarted(kPeerIdOnCtrl, true, true);
    peerMgrPtr->onCallStarted(kCtrlIdOnPeer, true, false);
    QTest::qWait(80);

    QCOMPARE(ctrlMgrPtr->statusForFriend(kPeerIdOnCtrl).controlling, true);
    QCOMPARE(peerMgrPtr->statusForFriend(kCtrlIdOnPeer).beingControlled, true);

    ctrlMgrPtr->sendMouseButton(kPeerIdOnCtrl, 32768, 32768, 1, true);
    QTest::qWait(40);
    QCOMPARE(peerBackend->buttons.size(), 1);

    peerMgrPtr->onCallEnded(kCtrlIdOnPeer);
    ctrlMgrPtr->onCallEnded(kPeerIdOnCtrl);
    QTest::qWait(20);
}

void TestRemoteControl::longClipboardChunkingAndImeInput()
{
    using namespace RemoteControl;

    // 1. ClipboardChunk 编解码与边界校验
    ClipboardChunk chunk{99, 7, 3, 1, QByteArray("hello-chunk")};
    const QByteArray rawChunk = encodeClipboardChunk(chunk);
    const auto decoded = decodeClipboardChunk(rawChunk);
    QVERIFY(decoded.has_value());
    QCOMPARE(decoded->sessionToken, 99u);
    QCOMPARE(decoded->transferId, 7u);
    QCOMPARE(decoded->totalChunks, uint16_t(3));
    QCOMPARE(decoded->chunkIndex, uint16_t(1));
    QCOMPARE(decoded->payload, QByteArray("hello-chunk"));
    QVERIFY(!decodeClipboardChunk(encodeClipboardChunk({99, 7, 0, 0, QByteArray("bad")})).has_value());
    QVERIFY(!decodeClipboardChunk(encodeClipboardChunk({99, 7, 2, 2, QByteArray("bad")})).has_value());

    // 2. 长文本剪贴板（> 4 KB 含中文）通过分片完整送达，短文本仍走 0x09 兼容包
    QTemporaryDir dirCtrl;
    QTemporaryDir dirPeer;
    QVERIFY(dirCtrl.isValid());
    QVERIFY(dirPeer.isValid());
    MockMessageBoxManager msgs;
    auto ctrlSettings = std::make_unique<Settings>(msgs, Paths::Portable::Portable);
    ctrlSettings->getPaths().setPortablePath(dirCtrl.path());
    auto peerSettings = std::make_unique<Settings>(msgs, Paths::Portable::Portable);
    peerSettings->getPaths().setPortablePath(dirPeer.path());
    peerSettings->setRemoteControlEnabled(true);
    peerSettings->setRemoteControlAuthMode(static_cast<int>(AuthMode::TrustedFriendsAuto));
    const ToxPk ctrlPk(QByteArray(ToxPk::size, 'x'));
    const ToxPk peerPk(QByteArray(ToxPk::size, 'y'));
    peerSettings->setRemoteControlTrusted(ctrlPk, true);

    auto ctrlMgr = std::make_unique<RemoteControlManager>(*ctrlSettings);
    auto peerMgr = std::make_unique<RemoteControlManager>(*peerSettings);
    peerMgr->setInputBackend(std::make_unique<MockInputBackend>());
    constexpr uint32_t kPeerId = 11;
    constexpr uint32_t kCtrlId = 22;
    ctrlMgr->setFriendPublicKey(kPeerId, peerPk);
    peerMgr->setFriendPublicKey(kCtrlId, ctrlPk);

    QList<PacketType> sentTypes;
    const QPointer<RemoteControlManager> ctrlPtr(ctrlMgr.get());
    const QPointer<RemoteControlManager> peerPtr(peerMgr.get());
    ctrlMgr->setPacketSender([peerPtr, kCtrlId, &sentTypes](uint32_t, const QByteArray& pkt) {
        if (const auto t = parsePacketType(pkt)) {
            sentTypes.append(*t);
        }
        QTimer::singleShot(0, peerPtr.data(), [peerPtr, kCtrlId, pkt] {
            if (peerPtr) {
                peerPtr->handleIncomingPacket(kCtrlId, pkt);
            }
        });
        return true;
    });
    peerMgr->setPacketSender([ctrlPtr, kPeerId](uint32_t, const QByteArray& pkt) {
        QTimer::singleShot(0, ctrlPtr.data(), [ctrlPtr, kPeerId, pkt] {
            if (ctrlPtr) {
                ctrlPtr->handleIncomingPacket(kPeerId, pkt);
            }
        });
        return true;
    });

    ctrlMgr->onCallStarted(kPeerId, true, true);
    peerMgr->onCallStarted(kCtrlId, true, false);
    QTest::qWait(80);
    QCOMPARE(ctrlMgr->statusForFriend(kPeerId).controlling, true);

    QSignalSpy clipSpy(peerMgr.get(), &RemoteControlManager::testClipboardReceived);
    sentTypes.clear();
    ctrlMgr->sendClipboardNow(kPeerId, QStringLiteral("短文本"));
    QTest::qWait(40);
    QCOMPARE(clipSpy.count(), 1);
    QVERIFY(sentTypes.contains(PacketType::ClipboardText));

    QString longText;
    for (int i = 0; i < 400; ++i) {
        longText += QStringLiteral("远程协助长剪贴板测试-%1;").arg(i);
    }
    QVERIFY(longText.toUtf8().size() > 4096);
    sentTypes.clear();
    ctrlMgr->sendClipboardNow(kPeerId, longText);
    QTest::qWait(60);
    QCOMPARE(clipSpy.count(), 2);
    QCOMPARE(clipSpy.at(1).at(1).toString(), longText);
    QVERIFY(sentTypes.contains(PacketType::ClipboardChunk));

    peerMgr->onCallEnded(kCtrlId);
    ctrlMgr->onCallEnded(kPeerId);
    QTest::qWait(20);

    // 3. VideoSurface 中文输入法上屏与失焦释键
    VideoSurface surface(QPixmap(), nullptr, true);
    surface.setRemoteInputEnabled(true);
    QVERIFY(surface.testAttribute(Qt::WA_InputMethodEnabled));
    QSignalSpy keySpy(&surface, &VideoSurface::remoteKeyEvent);
    QSignalSpy focusSpy(&surface, &VideoSurface::remoteFocusLost);
    QInputMethodEvent imeEvent;
    imeEvent.setCommitString(QStringLiteral("你好世界"));
    QCoreApplication::sendEvent(&surface, &imeEvent);
    QCOMPARE(keySpy.count(), 2);
    QCOMPARE(keySpy.at(0).at(4).toString(), QStringLiteral("你好世界"));
    QCOMPARE(keySpy.at(0).at(2).toBool(), true);
    QCOMPARE(keySpy.at(1).at(2).toBool(), false);
    QFocusEvent focusOut(QEvent::FocusOut);
    QCoreApplication::sendEvent(&surface, &focusOut);
    QCOMPARE(focusSpy.count(), 1);
}

QTEST_MAIN(TestRemoteControl)
#include "remotecontrol_test.moc"
