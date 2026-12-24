/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "remotecontrolprotocol.h"

#include <QCoreApplication>
#include <QIODevice>
#include <Qt>

#include <cstring>

namespace RemoteControl {
namespace {
constexpr int kHeaderBytes = 1 + kMagicHeaderSize + 1; // lead(1) + magic(5) + type(1)

QByteArray beginFrame(PacketType type)
{
    QByteArray out;
    out.reserve(64);
    out.append(static_cast<char>(kPacketLeadByte));
    out.append(kMagicHeader, kMagicHeaderSize);
    out.append(static_cast<char>(static_cast<uint8_t>(type)));
    return out;
}

bool readHeader(const QByteArray& raw, PacketType expectedType, QDataStream& stream)
{
    if (!isRemoteControlPacket(raw)) {
        return false;
    }
    const auto actual = static_cast<PacketType>(static_cast<uint8_t>(raw.at(kHeaderBytes - 1)));
    if (actual != expectedType) {
        return false;
    }
    stream.setVersion(QDataStream::Qt_6_0);
    stream.setByteOrder(QDataStream::BigEndian);
    stream.device()->seek(kHeaderBytes);
    return true;
}

template <typename Fn>
QByteArray buildPacket(PacketType type, Fn&& writer)
{
    QByteArray frame = beginFrame(type);
    QDataStream out(&frame, QIODevice::WriteOnly | QIODevice::Append);
    out.setVersion(QDataStream::Qt_6_0);
    out.setByteOrder(QDataStream::BigEndian);
    writer(out);
    return frame;
}

bool validRect(const QRect& r)
{
    return r.width() >= 0 && r.height() >= 0 && r.width() <= 32768 && r.height() <= 32768
        && r.x() >= -32768 && r.x() <= 32768 && r.y() >= -32768 && r.y() <= 32768;
}
} // namespace

bool isRemoteControlPacket(const QByteArray& raw)
{
    if (raw.size() < kHeaderBytes) {
        return false;
    }
    if (static_cast<uint8_t>(raw.at(0)) != kPacketLeadByte) {
        return false;
    }
    return std::memcmp(raw.constData() + 1, kMagicHeader, kMagicHeaderSize) == 0;
}

std::optional<PacketType> parsePacketType(const QByteArray& raw)
{
    if (!isRemoteControlPacket(raw)) {
        return std::nullopt;
    }
    const uint8_t value = static_cast<uint8_t>(raw.at(kHeaderBytes - 1));
    if (value < static_cast<uint8_t>(PacketType::Capability)
        || value > static_cast<uint8_t>(PacketType::ClipboardChunk)) {
        return std::nullopt;
    }
    return static_cast<PacketType>(value);
}

QByteArray encodeCapability(const Capabilities& cap)
{
    return buildPacket(PacketType::Capability, [&](QDataStream& out) {
        const uint8_t flags = (cap.enabled ? 0x01 : 0)
            | (cap.sharingScreen ? 0x02 : 0)
            | (cap.allowClipboard ? 0x04 : 0)
            | (cap.blockDangerousHotkeys ? 0x08 : 0)
            | (cap.canReceiveInput ? 0x10 : 0)
            | (cap.canSendControl ? 0x20 : 0);
        out << flags
            << static_cast<uint8_t>(qBound(0, static_cast<int>(cap.authMode), 2))
            << qint32(cap.screenRect.x()) << qint32(cap.screenRect.y())
            << qint32(cap.screenRect.width()) << qint32(cap.screenRect.height())
            << quint16(qBound<quint16>(50, cap.scalePercent, 400));
    });
}

std::optional<Capabilities> decodeCapability(const QByteArray& raw)
{
    QByteArray copy = raw;
    QDataStream in(&copy, QIODevice::ReadOnly);
    if (!readHeader(copy, PacketType::Capability, in)) {
        return std::nullopt;
    }
    uint8_t flags = 0;
    uint8_t mode = 0;
    qint32 x = 0, y = 0, w = 0, h = 0;
    quint16 scale = 100;
    in >> flags >> mode >> x >> y >> w >> h >> scale;
    if (in.status() != QDataStream::Ok || mode > 2) {
        return std::nullopt;
    }
    const QRect rect(x, y, w, h);
    if (!validRect(rect)) {
        return std::nullopt;
    }
    Capabilities out;
    out.enabled = (flags & 0x01) != 0;
    out.sharingScreen = (flags & 0x02) != 0;
    out.allowClipboard = (flags & 0x04) != 0;
    out.blockDangerousHotkeys = (flags & 0x08) != 0;
    out.canReceiveInput = (flags & 0x10) != 0;
    out.canSendControl = (flags & 0x20) != 0;
    out.authMode = static_cast<AuthMode>(mode);
    out.screenRect = rect;
    out.scalePercent = qBound<quint16>(50, scale, 400);
    return out;
}

QByteArray encodeControlRequest(const ControlRequest& req)
{
    const QByteArray pass = req.passcode.toUtf8().left(kMaxPasscodeBytes);
    return buildPacket(PacketType::ControlRequest, [&](QDataStream& out) {
        out << quint32(req.requestId)
            << static_cast<uint8_t>(req.viewOnly ? 1 : 0)
            << quint16(pass.size());
        if (!pass.isEmpty()) {
            out.writeRawData(pass.constData(), pass.size());
        }
    });
}

std::optional<ControlRequest> decodeControlRequest(const QByteArray& raw)
{
    QByteArray copy = raw;
    QDataStream in(&copy, QIODevice::ReadOnly);
    if (!readHeader(copy, PacketType::ControlRequest, in)) {
        return std::nullopt;
    }
    quint32 reqId = 0;
    uint8_t viewOnly = 0;
    quint16 passLen = 0;
    in >> reqId >> viewOnly >> passLen;
    if (in.status() != QDataStream::Ok || passLen > kMaxPasscodeBytes
        || in.device()->bytesAvailable() < passLen) {
        return std::nullopt;
    }
    QByteArray passBytes(passLen, Qt::Uninitialized);
    if (passLen > 0 && in.readRawData(passBytes.data(), passLen) != passLen) {
        return std::nullopt;
    }
    ControlRequest out;
    out.requestId = reqId;
    out.viewOnly = (viewOnly != 0);
    out.passcode = QString::fromUtf8(passBytes);
    return out;
}

QByteArray encodeControlAuth(const ControlAuth& auth)
{
    return buildPacket(PacketType::ControlAuth, [&](QDataStream& out) {
        const uint8_t flags = (auth.accepted ? 0x01 : 0)
            | (auth.allowClipboard ? 0x02 : 0)
            | (auth.blockDangerousHotkeys ? 0x04 : 0);
        out << quint32(auth.requestId)
            << quint32(auth.sessionToken)
            << flags
            << static_cast<uint8_t>(auth.reason)
            << qint32(auth.screenRect.x()) << qint32(auth.screenRect.y())
            << qint32(auth.screenRect.width()) << qint32(auth.screenRect.height());
    });
}

std::optional<ControlAuth> decodeControlAuth(const QByteArray& raw)
{
    QByteArray copy = raw;
    QDataStream in(&copy, QIODevice::ReadOnly);
    if (!readHeader(copy, PacketType::ControlAuth, in)) {
        return std::nullopt;
    }
    quint32 reqId = 0, token = 0;
    uint8_t flags = 0, reason = 0;
    qint32 x = 0, y = 0, w = 0, h = 0;
    in >> reqId >> token >> flags >> reason >> x >> y >> w >> h;
    if (in.status() != QDataStream::Ok
        || reason > static_cast<uint8_t>(StopReason::CallEnded)) {
        return std::nullopt;
    }
    const QRect rect(x, y, w, h);
    if (!validRect(rect)) {
        return std::nullopt;
    }
    ControlAuth out;
    out.requestId = reqId;
    out.sessionToken = token;
    out.accepted = (flags & 0x01) != 0;
    out.allowClipboard = (flags & 0x02) != 0;
    out.blockDangerousHotkeys = (flags & 0x04) != 0;
    out.reason = static_cast<StopReason>(reason);
    out.screenRect = rect;
    return out;
}

QByteArray encodeControlStop(const ControlStop& stop)
{
    return buildPacket(PacketType::ControlStop, [&](QDataStream& out) {
        out << quint32(stop.sessionToken) << static_cast<uint8_t>(stop.reason);
    });
}

std::optional<ControlStop> decodeControlStop(const QByteArray& raw)
{
    QByteArray copy = raw;
    QDataStream in(&copy, QIODevice::ReadOnly);
    if (!readHeader(copy, PacketType::ControlStop, in)) {
        return std::nullopt;
    }
    quint32 token = 0;
    uint8_t reason = 0;
    in >> token >> reason;
    if (in.status() != QDataStream::Ok || reason > static_cast<uint8_t>(StopReason::CallEnded)) {
        return std::nullopt;
    }
    return ControlStop{token, static_cast<StopReason>(reason)};
}

QByteArray encodeMouseMove(const MouseMove& ev)
{
    return buildPacket(PacketType::MouseMove, [&](QDataStream& out) {
        out << quint32(ev.sessionToken) << quint16(ev.normX) << quint16(ev.normY);
    });
}

std::optional<MouseMove> decodeMouseMove(const QByteArray& raw)
{
    QByteArray copy = raw;
    QDataStream in(&copy, QIODevice::ReadOnly);
    if (!readHeader(copy, PacketType::MouseMove, in)) {
        return std::nullopt;
    }
    quint32 token = 0;
    quint16 nx = 0, ny = 0;
    in >> token >> nx >> ny;
    if (in.status() != QDataStream::Ok) {
        return std::nullopt;
    }
    return MouseMove{token, nx, ny};
}

QByteArray encodeMouseButton(const MouseButton& ev)
{
    return buildPacket(PacketType::MouseButton, [&](QDataStream& out) {
        out << quint32(ev.sessionToken) << quint16(ev.normX) << quint16(ev.normY)
            << quint8(ev.button) << static_cast<uint8_t>(ev.pressed ? 1 : 0);
    });
}

std::optional<MouseButton> decodeMouseButton(const QByteArray& raw)
{
    QByteArray copy = raw;
    QDataStream in(&copy, QIODevice::ReadOnly);
    if (!readHeader(copy, PacketType::MouseButton, in)) {
        return std::nullopt;
    }
    quint32 token = 0;
    quint16 nx = 0, ny = 0;
    quint8 btn = 0, pressed = 0;
    in >> token >> nx >> ny >> btn >> pressed;
    if (in.status() != QDataStream::Ok || btn < 1 || btn > 5) {
        return std::nullopt;
    }
    return MouseButton{token, nx, ny, btn, pressed != 0};
}

QByteArray encodeMouseWheel(const MouseWheel& ev)
{
    return buildPacket(PacketType::MouseWheel, [&](QDataStream& out) {
        out << quint32(ev.sessionToken) << quint16(ev.normX) << quint16(ev.normY)
            << qint16(ev.deltaX) << qint16(ev.deltaY);
    });
}

std::optional<MouseWheel> decodeMouseWheel(const QByteArray& raw)
{
    QByteArray copy = raw;
    QDataStream in(&copy, QIODevice::ReadOnly);
    if (!readHeader(copy, PacketType::MouseWheel, in)) {
        return std::nullopt;
    }
    quint32 token = 0;
    quint16 nx = 0, ny = 0;
    qint16 dx = 0, dy = 0;
    in >> token >> nx >> ny >> dx >> dy;
    if (in.status() != QDataStream::Ok) {
        return std::nullopt;
    }
    return MouseWheel{token, nx, ny, dx, dy};
}

QByteArray encodeKeyEvent(const KeyEvent& ev)
{
    const QByteArray utf8 = ev.text.toUtf8().left(64);
    return buildPacket(PacketType::KeyEvent, [&](QDataStream& out) {
        const uint8_t flags = (ev.pressed ? 0x01 : 0) | (ev.autoRepeat ? 0x02 : 0);
        out << quint32(ev.sessionToken) << quint32(ev.qtKey) << quint16(ev.modifiers)
            << flags << quint8(utf8.size());
        if (!utf8.isEmpty()) {
            out.writeRawData(utf8.constData(), utf8.size());
        }
    });
}

std::optional<KeyEvent> decodeKeyEvent(const QByteArray& raw)
{
    QByteArray copy = raw;
    QDataStream in(&copy, QIODevice::ReadOnly);
    if (!readHeader(copy, PacketType::KeyEvent, in)) {
        return std::nullopt;
    }
    quint32 token = 0, key = 0;
    quint16 mods = 0;
    uint8_t flags = 0, len = 0;
    in >> token >> key >> mods >> flags >> len;
    if (in.status() != QDataStream::Ok || len > 64 || in.device()->bytesAvailable() < len) {
        return std::nullopt;
    }
    QByteArray utf8(len, Qt::Uninitialized);
    if (len > 0 && in.readRawData(utf8.data(), len) != len) {
        return std::nullopt;
    }
    return KeyEvent{token, key, mods, (flags & 0x01) != 0, (flags & 0x02) != 0, QString::fromUtf8(utf8)};
}

QByteArray encodeClipboardText(const ClipboardText& ev)
{
    const QByteArray utf8 = ev.text.toUtf8().left(kMaxClipboardBytes);
    return buildPacket(PacketType::ClipboardText, [&](QDataStream& out) {
        out << quint32(ev.sessionToken) << quint32(utf8.size());
        if (!utf8.isEmpty()) {
            out.writeRawData(utf8.constData(), utf8.size());
        }
    });
}

std::optional<ClipboardText> decodeClipboardText(const QByteArray& raw)
{
    QByteArray copy = raw;
    QDataStream in(&copy, QIODevice::ReadOnly);
    if (!readHeader(copy, PacketType::ClipboardText, in)) {
        return std::nullopt;
    }
    quint32 token = 0, len = 0;
    in >> token >> len;
    if (in.status() != QDataStream::Ok || len > static_cast<quint32>(kMaxClipboardBytes)
        || in.device()->bytesAvailable() < len) {
        return std::nullopt;
    }
    QByteArray utf8(static_cast<int>(len), Qt::Uninitialized);
    if (len > 0 && in.readRawData(utf8.data(), static_cast<int>(len)) != static_cast<int>(len)) {
        return std::nullopt;
    }
    return ClipboardText{token, QString::fromUtf8(utf8)};
}

QByteArray encodeClipboardChunk(const ClipboardChunk& ev)
{
    const QByteArray chunk = ev.payload.left(kMaxClipboardChunkPayload);
    return buildPacket(PacketType::ClipboardChunk, [&](QDataStream& out) {
        out << quint32(ev.sessionToken) << quint32(ev.transferId)
            << quint16(ev.totalChunks) << quint16(ev.chunkIndex)
            << quint32(chunk.size());
        if (!chunk.isEmpty()) {
            out.writeRawData(chunk.constData(), chunk.size());
        }
    });
}

std::optional<ClipboardChunk> decodeClipboardChunk(const QByteArray& raw)
{
    QByteArray copy = raw;
    QDataStream in(&copy, QIODevice::ReadOnly);
    if (!readHeader(copy, PacketType::ClipboardChunk, in)) {
        return std::nullopt;
    }
    quint32 token = 0, transferId = 0, len = 0;
    quint16 totalChunks = 0, chunkIndex = 0;
    in >> token >> transferId >> totalChunks >> chunkIndex >> len;
    if (in.status() != QDataStream::Ok
        || totalChunks == 0 || totalChunks > static_cast<quint16>(kMaxClipboardChunks)
        || chunkIndex >= totalChunks
        || len > static_cast<quint32>(kMaxClipboardChunkPayload)
        || in.device()->bytesAvailable() < len) {
        return std::nullopt;
    }
    QByteArray payload(static_cast<int>(len), Qt::Uninitialized);
    if (len > 0 && in.readRawData(payload.data(), static_cast<int>(len)) != static_cast<int>(len)) {
        return std::nullopt;
    }
    return ClipboardChunk{token, transferId, totalChunks, chunkIndex, payload};
}

QByteArray encodeHeartbeat(const Heartbeat& hb)
{
    return buildPacket(PacketType::Heartbeat, [&](QDataStream& out) {
        out << quint32(hb.sessionToken) << quint32(hb.sequence);
    });
}

std::optional<Heartbeat> decodeHeartbeat(const QByteArray& raw)
{
    QByteArray copy = raw;
    QDataStream in(&copy, QIODevice::ReadOnly);
    if (!readHeader(copy, PacketType::Heartbeat, in)) {
        return std::nullopt;
    }
    quint32 token = 0, seq = 0;
    in >> token >> seq;
    if (in.status() != QDataStream::Ok) {
        return std::nullopt;
    }
    return Heartbeat{token, seq};
}

bool isDangerousHotkey(uint32_t qtKey, uint16_t modifiers)
{
    // 统一位掩码约定（见 videosurface.cpp / netcamview.cpp）：
    // 0x01 = Shift, 0x02 = Ctrl, 0x04 = Alt, 0x08 = Meta/Win
    const bool hasCtrl = (modifiers & 0x02) != 0;
    const bool hasAlt = (modifiers & 0x04) != 0;
    const bool hasMeta = (modifiers & 0x08) != 0;

    // 拦截 Ctrl+Alt+Del、Win+L 锁屏以及电源/休眠/注销键
    if (hasCtrl && hasAlt && (qtKey == Qt::Key_Delete || qtKey == Qt::Key_Backspace)) {
        return true;
    }
    if (hasMeta && qtKey == Qt::Key_L) {
        return true;
    }
    switch (qtKey) {
    case Qt::Key_PowerOff:
    case Qt::Key_PowerDown:
    case Qt::Key_Sleep:
    case Qt::Key_Suspend:
    case Qt::Key_Hibernate:
    case Qt::Key_LogOff:
    case Qt::Key_ScreenSaver:
        return true;
    default:
        return false;
    }
}

bool constantTimeEqual(const QString& a, const QString& b)
{
    const QByteArray ba = a.toUtf8();
    const QByteArray bb = b.toUtf8();
    const int maxLen = qMax(ba.size(), bb.size());
    unsigned int diff = static_cast<unsigned int>(ba.size() ^ bb.size());
    for (int i = 0; i < maxLen; ++i) {
        const unsigned char ca = i < ba.size() ? static_cast<unsigned char>(ba.at(i)) : 0;
        const unsigned char cb = i < bb.size() ? static_cast<unsigned char>(bb.at(i)) : 0;
        diff |= (ca ^ cb);
    }
    return diff == 0;
}

QString stopReasonText(StopReason reason)
{
    switch (reason) {
    case StopReason::UserStopped:
        return QCoreApplication::translate("RemoteControl", "远程控制已停止");
    case StopReason::Rejected:
        return QCoreApplication::translate("RemoteControl", "对方拒绝了远程控制请求");
    case StopReason::Disabled:
        return QCoreApplication::translate("RemoteControl", "对方未在“设置 → 音视频”中开启远程控制");
    case StopReason::WrongPasscode:
        return QCoreApplication::translate("RemoteControl", "协助口令不正确，已拒绝控制");
    case StopReason::ScreenShareStopped:
        return QCoreApplication::translate("RemoteControl", "对方已停止屏幕共享，远程控制随之结束");
    case StopReason::HeartbeatTimeout:
        return QCoreApplication::translate("RemoteControl", "控制心跳超时，已自动释放按键并停止控制");
    case StopReason::PlatformUnsupported:
        return QCoreApplication::translate("RemoteControl", "对方当前系统环境暂不支持接收远程输入");
    case StopReason::CallEnded:
        return QCoreApplication::translate("RemoteControl", "通话已结束，远程控制已断开");
    }
    return QCoreApplication::translate("RemoteControl", "远程控制已结束");
}

} // namespace RemoteControl
