/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <QByteArray>
#include <QDataStream>
#include <QRect>
#include <QString>

#include <cstdint>
#include <optional>

namespace RemoteControl {

// Tox 点对点无损自定义包首字节：0xBC 已被群身份绑定(QTGP1)占用，远程控制使用 0xBD 独立隔离；
// 老版本客户端收到未知自定义包头会直接丢弃，不会在聊天框输出乱码，也不会影响既有功能。
inline constexpr uint8_t kPacketLeadByte = 0xBD;
inline constexpr char kMagicHeader[] = "QTRC1";
inline constexpr int kMagicHeaderSize = 5;
// tox_friend_send_lossless_packet 最大单包上限为 TOX_MAX_CUSTOM_PACKET_SIZE (1372 字节)，剪贴板上限留足包头余量
inline constexpr int kMaxClipboardBytes = 1200;
inline constexpr int kMaxClipboardChunkPayload = 1100;
inline constexpr int kMaxClipboardChunks = 64;
inline constexpr int kMaxLongClipboardBytes = 65536;
inline constexpr int kMaxPasscodeBytes = 128;

enum class AuthMode : int {
    PromptEachTime = 0,     // 每次弹窗确认（默认最安全）
    TrustedFriendsAuto = 1, // 信任好友名单免确认，其余弹窗确认
    Passcode = 2,           // 协助口令校验
};

enum class PacketType : uint8_t {
    Capability = 0x01,
    ControlRequest = 0x02,
    ControlAuth = 0x03,
    ControlStop = 0x04,
    MouseMove = 0x05,
    MouseButton = 0x06,
    MouseWheel = 0x07,
    KeyEvent = 0x08,
    ClipboardText = 0x09,
    Heartbeat = 0x0A,
    ClipboardChunk = 0x0B,
};

enum class StopReason : uint8_t {
    UserStopped = 0,
    Rejected = 1,
    Disabled = 2,
    WrongPasscode = 3,
    ScreenShareStopped = 4,
    HeartbeatTimeout = 5,
    PlatformUnsupported = 6,
    CallEnded = 7,
};

struct Capabilities {
    bool enabled = false;
    bool sharingScreen = false;
    AuthMode authMode = AuthMode::PromptEachTime;
    bool allowClipboard = true;
    bool blockDangerousHotkeys = true;
    bool canReceiveInput = true;
    bool canSendControl = true;
    QRect screenRect;
    quint16 scalePercent = 100;
};

struct ControlRequest {
    uint32_t requestId = 0;
    QString passcode;
    bool viewOnly = false;
};

struct ControlAuth {
    uint32_t requestId = 0;
    uint32_t sessionToken = 0;
    bool accepted = false;
    bool allowClipboard = true;
    bool blockDangerousHotkeys = true;
    StopReason reason = StopReason::UserStopped;
    QRect screenRect;
};

struct ControlStop {
    uint32_t sessionToken = 0;
    StopReason reason = StopReason::UserStopped;
};

struct MouseMove {
    uint32_t sessionToken = 0;
    uint16_t normX = 0;
    uint16_t normY = 0;
};

struct MouseButton {
    uint32_t sessionToken = 0;
    uint16_t normX = 0;
    uint16_t normY = 0;
    uint8_t button = 1; // 1=左键 2=右键 3=中键 4=后退 5=前进
    bool pressed = false;
};

struct MouseWheel {
    uint32_t sessionToken = 0;
    uint16_t normX = 0;
    uint16_t normY = 0;
    int16_t deltaX = 0;
    int16_t deltaY = 0;
};

struct KeyEvent {
    uint32_t sessionToken = 0;
    uint32_t qtKey = 0;
    uint16_t modifiers = 0;
    bool pressed = false;
    bool autoRepeat = false;
    QString text;
};

struct ClipboardText {
    uint32_t sessionToken = 0;
    QString text;
};

struct ClipboardChunk {
    uint32_t sessionToken = 0;
    uint32_t transferId = 0;
    uint16_t totalChunks = 0;
    uint16_t chunkIndex = 0;
    QByteArray payload;
};

struct Heartbeat {
    uint32_t sessionToken = 0;
    uint32_t sequence = 0;
};

bool isRemoteControlPacket(const QByteArray& raw);
std::optional<PacketType> parsePacketType(const QByteArray& raw);

QByteArray encodeCapability(const Capabilities& cap);
std::optional<Capabilities> decodeCapability(const QByteArray& raw);

QByteArray encodeControlRequest(const ControlRequest& req);
std::optional<ControlRequest> decodeControlRequest(const QByteArray& raw);

QByteArray encodeControlAuth(const ControlAuth& auth);
std::optional<ControlAuth> decodeControlAuth(const QByteArray& raw);

QByteArray encodeControlStop(const ControlStop& stop);
std::optional<ControlStop> decodeControlStop(const QByteArray& raw);

QByteArray encodeMouseMove(const MouseMove& ev);
std::optional<MouseMove> decodeMouseMove(const QByteArray& raw);

QByteArray encodeMouseButton(const MouseButton& ev);
std::optional<MouseButton> decodeMouseButton(const QByteArray& raw);

QByteArray encodeMouseWheel(const MouseWheel& ev);
std::optional<MouseWheel> decodeMouseWheel(const QByteArray& raw);

QByteArray encodeKeyEvent(const KeyEvent& ev);
std::optional<KeyEvent> decodeKeyEvent(const QByteArray& raw);

QByteArray encodeClipboardText(const ClipboardText& ev);
std::optional<ClipboardText> decodeClipboardText(const QByteArray& raw);

QByteArray encodeClipboardChunk(const ClipboardChunk& ev);
std::optional<ClipboardChunk> decodeClipboardChunk(const QByteArray& raw);

QByteArray encodeHeartbeat(const Heartbeat& hb);
std::optional<Heartbeat> decodeHeartbeat(const QByteArray& raw);

// 统一校验安全快捷键拦截规则（屏蔽关机/睡眠/锁屏/Ctrl+Alt+Del 等高危组合）
bool isDangerousHotkey(uint32_t qtKey, uint16_t modifiers);
bool constantTimeEqual(const QString& a, const QString& b);
QString stopReasonText(StopReason reason);

} // namespace RemoteControl
