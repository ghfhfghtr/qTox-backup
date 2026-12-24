/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "src/core/toxpk.h"
#include "src/net/remotecontrolprotocol.h"
#include "src/platform/remotecontrol/remoteinputbackend.h"

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QTimer>

#include <functional>
#include <memory>

class Core;
class CoreAV;
class Settings;

// 远程控制核心会话管理器：负责能力协商、授权状态机、键鼠节流合并、剪贴板防回环与超时防卡键保护
class RemoteControlManager final : public QObject
{
    Q_OBJECT
public:
    using PacketSender = std::function<bool(uint32_t friendId, const QByteArray& packet)>;

    struct PeerStatus {
        bool capabilitiesKnown = false;
        RemoteControl::Capabilities remoteCaps;
        bool localScreenSharing = false;
        QRect localCaptureRegion;
        bool controlling = false;   // 本端正在操控对方
        bool viewOnly = false;      // 仅查看，不向对方发送输入
        bool beingControlled = false; // 本端正被对方操控
        uint32_t controllerToken = 0;
        uint32_t controlledToken = 0;
        uint32_t pendingRequestId = 0;
        bool awaitingAuth = false;
        bool clipboardAllowed = true;
        bool blockDangerousHotkeys = true;
    };

    RemoteControlManager(Settings& settings, Core* core = nullptr, CoreAV* coreAv = nullptr,
                         QObject* parent = nullptr);
    ~RemoteControlManager() override;

    // 仅供单元测试注入回环发包或模拟注入器
    void setPacketSender(PacketSender sender);
    void setInputBackend(std::unique_ptr<RemoteInputBackend> backend);
    RemoteInputCapabilities localInputCapabilities() const;

    PeerStatus statusForFriend(uint32_t friendId) const;
    bool canRequestControl(uint32_t friendId) const;

    void setFriendPublicKey(uint32_t friendId, const ToxPk& pk);
    void setLocalScreenSharing(uint32_t friendId, bool sharing, const QRect& captureRegion = QRect());
    void broadcastCapabilities(uint32_t friendId);
    void onCallStarted(uint32_t friendId, bool videoCall = true, bool isCaller = false);
    void onCallEnded(uint32_t friendId);

    // 控制端操作
    void requestControl(uint32_t friendId, const QString& passcode = QString(), bool viewOnly = false);
    void setViewOnly(uint32_t friendId, bool viewOnly);
    void stopControl(uint32_t friendId,
                     RemoteControl::StopReason reason = RemoteControl::StopReason::UserStopped);
    void queueMouseMove(uint32_t friendId, uint16_t normX, uint16_t normY);
    void sendMouseButton(uint32_t friendId, uint16_t normX, uint16_t normY, uint8_t button, bool pressed);
    void sendMouseWheel(uint32_t friendId, uint16_t normX, uint16_t normY, int16_t deltaX, int16_t deltaY);
    void sendKeyEvent(uint32_t friendId, uint32_t qtKey, uint16_t modifiers, bool pressed,
                      bool autoRepeat, const QString& text);
    void releaseControllerModifiers(uint32_t friendId);
    void sendClipboardNow(uint32_t friendId, const QString& text);

    // 被控端审批响应
    void respondToControlRequest(uint32_t friendId, uint32_t requestId, bool accept,
                                 RemoteControl::StopReason rejectReason = RemoteControl::StopReason::Rejected);

public slots:
    void handleIncomingPacket(uint32_t friendId, const QByteArray& packet);

signals:
    void peerStatusChanged(uint32_t friendId);
    void controlPromptRequested(uint32_t friendId, uint32_t requestId, bool viewOnly);
    void passcodeControlPromptNeeded(uint32_t friendId);
    void controlNotice(uint32_t friendId, const QString& message);
    void controlledStateChanged(uint32_t friendId, bool active);
    void testClipboardReceived(uint32_t friendId, const QString& text);

private slots:
    void flushPendingMoves();
    void sendHeartbeats();
    void checkWatchdogs();
    void onLocalClipboardChanged();

private:
    struct InternalState {
        PeerStatus pub;
        ToxPk friendPk;
        bool callActive = false;
        bool isVideoCall = false;
        bool isCallInitiator = false;
        bool autoRequestedThisCall = false;
        uint32_t inboundPendingReqId = 0;
        bool pendingReqViewOnly = false;
        bool hasPendingMove = false;
        uint16_t pendingMoveX = 0;
        uint16_t pendingMoveY = 0;
        QElapsedTimer lastMoveSent;
        uint32_t heartbeatSeq = 0;
        QElapsedTimer lastHeartbeatSeen;
        uint32_t clipboardTransferSeq = 0;
        uint32_t rxClipboardTransferId = 0;
        uint16_t rxClipboardTotal = 0;
        uint16_t rxClipboardReceived = 0;
        QVector<QByteArray> rxClipboardChunks;
    };

    bool transmit(uint32_t friendId, const QByteArray& packet) const;
    void endControlledSession(uint32_t friendId, InternalState& st,
                              RemoteControl::StopReason reason, bool notifyPeer);
    void endControllerSession(uint32_t friendId, InternalState& st,
                              RemoteControl::StopReason reason, bool notifyPeer);
    QRect effectiveLocalScreenRect(const QRect& captureRegion) const;

    Settings& settings_;
    QPointer<Core> core_;
    QPointer<CoreAV> coreAv_;
    PacketSender customSender_;
    std::unique_ptr<RemoteInputBackend> inputBackend_;
    QHash<uint32_t, InternalState> peers_;
    QTimer moveFlushTimer_;
    QTimer heartbeatTimer_;
    QTimer watchdogTimer_;
    QByteArray lastClipboardSha256_;
    bool applyingRemoteClipboard_ = false;
};
