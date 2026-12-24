/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sharedfileprotocol.h"

#include <QDataStream>
#include <QDir>
#include <QFileInfo>
#include <QIODevice>

#include <cstring>

namespace SharedFile {
namespace {

constexpr int kHeaderBytes = 1 + kMagicHeaderSize + 1;

template <typename Writer>
QByteArray buildPacket(PacketType type, Writer&& writer)
{
    QByteArray out;
    out.reserve(128);
    out.append(static_cast<char>(kPacketLeadByte));
    out.append(kMagicHeader, kMagicHeaderSize);
    out.append(static_cast<char>(static_cast<uint8_t>(type)));
    QDataStream stream(&out, QIODevice::WriteOnly | QIODevice::Append);
    stream.setVersion(QDataStream::Qt_6_0);
    writer(stream);
    return out;
}

bool readHeader(QByteArray& copy, PacketType expectedType, QDataStream& stream)
{
    if (!isSharedFilePacket(copy)) {
        return false;
    }
    if (static_cast<uint8_t>(copy.at(kHeaderBytes - 1)) != static_cast<uint8_t>(expectedType)) {
        return false;
    }
    stream.setVersion(QDataStream::Qt_6_0);
    stream.device()->seek(kHeaderBytes);
    return true;
}

void writeUtf8String(QDataStream& out, const QString& text, int maxBytes)
{
    QByteArray utf8 = text.toUtf8();
    if (utf8.size() > maxBytes) {
        utf8.truncate(maxBytes);
    }
    out << quint16(utf8.size());
    if (!utf8.isEmpty()) {
        out.writeRawData(utf8.constData(), utf8.size());
    }
}

bool readUtf8String(QDataStream& in, QString& outText, int maxBytes)
{
    quint16 len = 0;
    in >> len;
    if (in.status() != QDataStream::Ok || len > static_cast<quint16>(maxBytes)
        || in.device()->bytesAvailable() < len) {
        return false;
    }
    QByteArray utf8(len, Qt::Uninitialized);
    if (len > 0 && in.readRawData(utf8.data(), len) != len) {
        return false;
    }
    outText = QString::fromUtf8(utf8);
    return true;
}

} // namespace

bool isSharedFilePacket(const QByteArray& raw)
{
    if (raw.size() < kHeaderBytes || raw.size() > kMaxCustomPacketBytes + 32) {
        return false;
    }
    if (static_cast<uint8_t>(raw.at(0)) != kPacketLeadByte) {
        return false;
    }
    return std::memcmp(raw.constData() + 1, kMagicHeader, kMagicHeaderSize) == 0;
}

std::optional<PacketType> parsePacketType(const QByteArray& raw)
{
    if (!isSharedFilePacket(raw)) {
        return std::nullopt;
    }
    const uint8_t value = static_cast<uint8_t>(raw.at(kHeaderBytes - 1));
    if (value < static_cast<uint8_t>(PacketType::Capability)
        || value > static_cast<uint8_t>(PacketType::UploadAck)) {
        return std::nullopt;
    }
    return static_cast<PacketType>(value);
}

QByteArray encodeCapability(const Capabilities& cap)
{
    return buildPacket(PacketType::Capability, [&](QDataStream& out) {
        const quint8 flags = cap.enabled ? static_cast<quint8>(0x01 | (cap.allowUploads ? 0x02 : 0)) : 0;
        out << flags;
        const int count = qMin(cap.roots.size(), kMaxSharedRoots);
        out << quint8(count);
        for (int i = 0; i < count; ++i) {
            const auto& r = cap.roots.at(i);
            writeUtf8String(out, r.shareId, 48);
            writeUtf8String(out, r.alias, 80);
            const uint8_t flags = (r.isDir ? 0x01 : 0) | (r.requiresPasscode ? 0x02 : 0);
            out << flags;
        }
    });
}

std::optional<Capabilities> decodeCapability(const QByteArray& raw)
{
    QByteArray copy = raw;
    QDataStream in(&copy, QIODevice::ReadOnly);
    if (!readHeader(copy, PacketType::Capability, in)) {
        return std::nullopt;
    }
    quint8 flags = 0, count = 0;
    in >> flags >> count;
    if (in.status() != QDataStream::Ok || count > kMaxSharedRoots) {
        return std::nullopt;
    }
    Capabilities cap;
    cap.enabled = (flags & 0x01) != 0;
    cap.allowUploads = (flags & 0x02) != 0;
    for (quint8 i = 0; i < count; ++i) {
        ShareRootSummary root;
        quint8 flags = 0;
        if (!readUtf8String(in, root.shareId, 48) || !readUtf8String(in, root.alias, 80)) {
            return std::nullopt;
        }
        in >> flags;
        if (in.status() != QDataStream::Ok) {
            return std::nullopt;
        }
        root.isDir = (flags & 0x01) != 0;
        root.requiresPasscode = (flags & 0x02) != 0;
        cap.roots.append(root);
    }
    return cap;
}

QByteArray encodeListDirReq(const ListDirReq& req)
{
    return buildPacket(PacketType::ListDirReq, [&](QDataStream& out) {
        out << quint32(req.requestId) << quint16(req.pageIndex);
        writeUtf8String(out, req.shareId, 48);
        writeUtf8String(out, req.relPath, 512);
        writeUtf8String(out, req.passcode, 128);
    });
}

std::optional<ListDirReq> decodeListDirReq(const QByteArray& raw)
{
    QByteArray copy = raw;
    QDataStream in(&copy, QIODevice::ReadOnly);
    if (!readHeader(copy, PacketType::ListDirReq, in)) {
        return std::nullopt;
    }
    ListDirReq req;
    in >> req.requestId >> req.pageIndex;
    if (in.status() != QDataStream::Ok
        || !readUtf8String(in, req.shareId, 48)
        || !readUtf8String(in, req.relPath, 512)
        || !readUtf8String(in, req.passcode, 128)) {
        return std::nullopt;
    }
    return req;
}

QByteArray encodeListDirResp(const ListDirResp& resp)
{
    return buildPacket(PacketType::ListDirResp, [&](QDataStream& out) {
        out << quint32(resp.requestId)
            << quint8(resp.accepted ? 1 : 0)
            << quint16(resp.totalPages)
            << quint16(resp.pageIndex);
        writeUtf8String(out, resp.errorReason, 160);
        const int count = qMin(resp.entries.size(), kMaxDirEntriesPerPage);
        out << quint16(count);
        for (int i = 0; i < count; ++i) {
            const auto& e = resp.entries.at(i);
            writeUtf8String(out, e.name, 200);
            out << quint8(e.isDir ? 1 : 0) << qint64(e.size) << qint64(e.mtimeSec);
        }
    });
}

std::optional<ListDirResp> decodeListDirResp(const QByteArray& raw)
{
    QByteArray copy = raw;
    QDataStream in(&copy, QIODevice::ReadOnly);
    if (!readHeader(copy, PacketType::ListDirResp, in)) {
        return std::nullopt;
    }
    ListDirResp resp;
    quint8 accepted = 0;
    quint16 count = 0;
    in >> resp.requestId >> accepted >> resp.totalPages >> resp.pageIndex;
    if (in.status() != QDataStream::Ok || !readUtf8String(in, resp.errorReason, 160)) {
        return std::nullopt;
    }
    in >> count;
    if (in.status() != QDataStream::Ok || count > kMaxDirEntriesPerPage) {
        return std::nullopt;
    }
    resp.accepted = (accepted != 0);
    for (quint16 i = 0; i < count; ++i) {
        DirEntry e;
        quint8 isDir = 0;
        if (!readUtf8String(in, e.name, 200)) {
            return std::nullopt;
        }
        in >> isDir >> e.size >> e.mtimeSec;
        if (in.status() != QDataStream::Ok) {
            return std::nullopt;
        }
        e.isDir = (isDir != 0);
        resp.entries.append(e);
    }
    return resp;
}

QByteArray encodeDownloadReq(const DownloadReq& req)
{
    return buildPacket(PacketType::DownloadReq, [&](QDataStream& out) {
        out << quint32(req.requestId);
        writeUtf8String(out, req.shareId, 48);
        writeUtf8String(out, req.relPath, 512);
        writeUtf8String(out, req.passcode, 128);
    });
}

std::optional<DownloadReq> decodeDownloadReq(const QByteArray& raw)
{
    QByteArray copy = raw;
    QDataStream in(&copy, QIODevice::ReadOnly);
    if (!readHeader(copy, PacketType::DownloadReq, in)) {
        return std::nullopt;
    }
    DownloadReq req;
    in >> req.requestId;
    if (in.status() != QDataStream::Ok
        || !readUtf8String(in, req.shareId, 48)
        || !readUtf8String(in, req.relPath, 512)
        || !readUtf8String(in, req.passcode, 128)) {
        return std::nullopt;
    }
    return req;
}

QByteArray encodeDownloadAck(const DownloadAck& ack)
{
    return buildPacket(PacketType::DownloadAck, [&](QDataStream& out) {
        out << quint32(ack.requestId) << quint8(ack.accepted ? 1 : 0) << qint64(ack.fileSize);
        writeUtf8String(out, ack.fileName, 200);
        writeUtf8String(out, ack.errorReason, 160);
    });
}

std::optional<DownloadAck> decodeDownloadAck(const QByteArray& raw)
{
    QByteArray copy = raw;
    QDataStream in(&copy, QIODevice::ReadOnly);
    if (!readHeader(copy, PacketType::DownloadAck, in)) {
        return std::nullopt;
    }
    DownloadAck ack;
    quint8 accepted = 0;
    in >> ack.requestId >> accepted >> ack.fileSize;
    if (in.status() != QDataStream::Ok
        || !readUtf8String(in, ack.fileName, 200)
        || !readUtf8String(in, ack.errorReason, 160)) {
        return std::nullopt;
    }
    ack.accepted = (accepted != 0);
    return ack;
}

QByteArray encodeUploadReq(const UploadReq& req)
{
    return buildPacket(PacketType::UploadReq, [&](QDataStream& out) {
        out << quint32(req.requestId) << qint64(req.fileSize);
        writeUtf8String(out, req.shareId, 48);
        writeUtf8String(out, req.targetRelPath, 512);
        writeUtf8String(out, req.fileName, 200);
        writeUtf8String(out, req.passcode, 128);
    });
}

std::optional<UploadReq> decodeUploadReq(const QByteArray& raw)
{
    QByteArray copy = raw;
    QDataStream in(&copy, QIODevice::ReadOnly);
    if (!readHeader(copy, PacketType::UploadReq, in)) {
        return std::nullopt;
    }
    UploadReq req;
    in >> req.requestId >> req.fileSize;
    if (in.status() != QDataStream::Ok
        || !readUtf8String(in, req.shareId, 48)
        || !readUtf8String(in, req.targetRelPath, 512)
        || !readUtf8String(in, req.fileName, 200)
        || !readUtf8String(in, req.passcode, 128)) {
        return std::nullopt;
    }
    return req;
}

QByteArray encodeUploadAck(const UploadAck& ack)
{
    return buildPacket(PacketType::UploadAck, [&](QDataStream& out) {
        out << quint32(ack.requestId) << quint8(ack.accepted ? 1 : 0) << qint64(ack.fileSize);
        writeUtf8String(out, ack.fileName, 200);
        writeUtf8String(out, ack.transferName, 200);
        writeUtf8String(out, ack.errorReason, 160);
    });
}

std::optional<UploadAck> decodeUploadAck(const QByteArray& raw)
{
    QByteArray copy = raw;
    QDataStream in(&copy, QIODevice::ReadOnly);
    if (!readHeader(copy, PacketType::UploadAck, in)) {
        return std::nullopt;
    }
    UploadAck ack;
    quint8 accepted = 0;
    in >> ack.requestId >> accepted >> ack.fileSize;
    if (in.status() != QDataStream::Ok
        || !readUtf8String(in, ack.fileName, 200)
        || !readUtf8String(in, ack.transferName, 200)
        || !readUtf8String(in, ack.errorReason, 160)) {
        return std::nullopt;
    }
    ack.accepted = accepted != 0;
    return ack;
}

QByteArray encodeShareRevoked(const ShareRevoked& rev)
{
    return buildPacket(PacketType::ShareRevoked, [&](QDataStream& out) {
        writeUtf8String(out, rev.reason, 160);
    });
}

std::optional<ShareRevoked> decodeShareRevoked(const QByteArray& raw)
{
    QByteArray copy = raw;
    QDataStream in(&copy, QIODevice::ReadOnly);
    if (!readHeader(copy, PacketType::ShareRevoked, in)) {
        return std::nullopt;
    }
    ShareRevoked rev;
    if (!readUtf8String(in, rev.reason, 160)) {
        return std::nullopt;
    }
    return rev;
}

bool isSensitiveOrSystemEntry(const QString& entryName, const QString& fullPath, const QString& appDataDir)
{
    const QString lowerName = entryName.toLower();
    if (lowerName == QLatin1String("$recycle.bin")
        || lowerName == QLatin1String("system volume information")
        || lowerName == QLatin1String("pagefile.sys")
        || lowerName == QLatin1String("hiberfil.sys")
        || lowerName == QLatin1String("swapfile.sys")
        || lowerName == QLatin1String("desktop.ini")
        || lowerName == QLatin1String("thumbs.db")
        || lowerName == QLatin1String("qtox.ini")
        || lowerName.endsWith(QLatin1String(".tox"))) {
        return true;
    }
    if (!appDataDir.isEmpty()) {
        const QString canonApp = QDir(appDataDir).canonicalPath();
        const QString canonFull = QFileInfo(fullPath).canonicalFilePath();
        if (!canonApp.isEmpty() && !canonFull.isEmpty()) {
            const QString normApp = canonApp.endsWith(QLatin1Char('/')) ? canonApp : canonApp + QLatin1Char('/');
            if (canonFull.compare(canonApp, Qt::CaseInsensitive) == 0
                || canonFull.startsWith(normApp, Qt::CaseInsensitive)) {
                return true;
            }
        }
    }
    return false;
}

QString resolveSafePath(const QString& rootPath, const QString& relPath, const QString& appDataDir)
{
    if (rootPath.isEmpty()) {
        return QString();
    }
    const QFileInfo rootInfo(rootPath);
    if (!rootInfo.exists()) {
        return QString();
    }
    const QString canonRoot = rootInfo.isDir() ? QDir(rootPath).canonicalPath() : rootInfo.canonicalFilePath();
    if (canonRoot.isEmpty()) {
        return QString();
    }

    QString cleanRel = relPath;
    cleanRel.replace(QLatin1Char('\\'), QLatin1Char('/'));
    if (cleanRel.contains(QChar(0)) || cleanRel.contains(QLatin1Char(':'))) {
        return QString();
    }
    while (cleanRel.startsWith(QLatin1Char('/'))) {
        cleanRel.remove(0, 1);
    }

    if (cleanRel.isEmpty()) {
        if (isSensitiveOrSystemEntry(rootInfo.fileName(), canonRoot, appDataDir)) {
            return QString();
        }
        return canonRoot;
    }

    const QStringList segments = cleanRel.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (const QString& seg : segments) {
        if (seg == QLatin1String(".") || seg == QLatin1String("..")) {
            return QString();
        }
    }

    if (!rootInfo.isDir()) {
        // 共享单个文件时只允许访问自身
        return QString();
    }

    const QString joined = QDir(canonRoot).filePath(segments.join(QLatin1Char('/')));
    const QFileInfo targetInfo(joined);
    if (!targetInfo.exists()) {
        return QString();
    }
    const QString canonTarget = targetInfo.isDir() ? QDir(joined).canonicalPath() : targetInfo.canonicalFilePath();
    if (canonTarget.isEmpty()) {
        return QString();
    }
    const QString rootPrefix = canonRoot.endsWith(QLatin1Char('/')) ? canonRoot : canonRoot + QLatin1Char('/');
    if (canonTarget != canonRoot && !canonTarget.startsWith(rootPrefix, Qt::CaseInsensitive)) {
        return QString();
    }
    if (isSensitiveOrSystemEntry(targetInfo.fileName(), canonTarget, appDataDir)) {
        return QString();
    }
    return canonTarget;
}

bool constantTimeEqual(const QString& a, const QString& b)
{
    const QByteArray ba = a.toUtf8();
    const QByteArray bb = b.toUtf8();
    if (ba.size() != bb.size()) {
        return false;
    }
    uint8_t diff = 0;
    for (int i = 0; i < ba.size(); ++i) {
        diff |= static_cast<uint8_t>(ba.at(i) ^ bb.at(i));
    }
    return diff == 0;
}

} // namespace SharedFile
