/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

#include <cstdint>
#include <optional>

namespace SharedFile {

// Tox 点对点无损自定义包首字节：0xBC 群身份(QTGP1)，0xBD 远程控制(QTRC1)，0xBE 共享文件柜(QTSF1)
inline constexpr uint8_t kPacketLeadByte = 0xBE;
inline constexpr char kMagicHeader[] = "QTSF1";
inline constexpr int kMagicHeaderSize = 5;
inline constexpr int kMaxCustomPacketBytes = 1350;
inline constexpr int kMaxDirEntriesPerPage = 18;
inline constexpr int kMaxSharedRoots = 16;

enum class PacketType : uint8_t {
    Capability = 0x01,
    ListDirReq = 0x02,
    ListDirResp = 0x03,
    DownloadReq = 0x04,
    DownloadAck = 0x05,
    ShareRevoked = 0x06,
    UploadReq = 0x07,
    UploadAck = 0x08,
};

struct ShareRootSummary {
    QString shareId;
    QString alias;
    bool isDir = true;
    bool requiresPasscode = false;
};

struct Capabilities {
    bool enabled = false;
    bool allowUploads = false;
    QList<ShareRootSummary> roots;
};

struct ListDirReq {
    uint32_t requestId = 0;
    QString shareId;
    QString relPath;
    uint16_t pageIndex = 0;
    QString passcode;
};

struct DirEntry {
    QString name;
    bool isDir = false;
    qint64 size = 0;
    qint64 mtimeSec = 0;
};

struct ListDirResp {
    uint32_t requestId = 0;
    bool accepted = false;
    QString errorReason;
    uint16_t totalPages = 1;
    uint16_t pageIndex = 0;
    QList<DirEntry> entries;
};

struct DownloadReq {
    uint32_t requestId = 0;
    QString shareId;
    QString relPath;
    QString passcode;
};

struct DownloadAck {
    uint32_t requestId = 0;
    bool accepted = false;
    QString fileName;
    qint64 fileSize = 0;
    QString errorReason;
};

struct UploadReq {
    uint32_t requestId = 0;
    qint64 fileSize = 0;
    QString shareId;
    QString targetRelPath;
    QString fileName;
    QString passcode;
};

struct UploadAck {
    uint32_t requestId = 0;
    bool accepted = false;
    qint64 fileSize = 0;
    QString fileName;
    QString transferName;
    QString errorReason;
};

struct ShareRevoked {
    QString reason;
};

bool isSharedFilePacket(const QByteArray& raw);
std::optional<PacketType> parsePacketType(const QByteArray& raw);

QByteArray encodeCapability(const Capabilities& cap);
std::optional<Capabilities> decodeCapability(const QByteArray& raw);

QByteArray encodeListDirReq(const ListDirReq& req);
std::optional<ListDirReq> decodeListDirReq(const QByteArray& raw);

QByteArray encodeListDirResp(const ListDirResp& resp);
std::optional<ListDirResp> decodeListDirResp(const QByteArray& raw);

QByteArray encodeDownloadReq(const DownloadReq& req);
std::optional<DownloadReq> decodeDownloadReq(const QByteArray& raw);

QByteArray encodeDownloadAck(const DownloadAck& ack);
std::optional<DownloadAck> decodeDownloadAck(const QByteArray& raw);

QByteArray encodeUploadReq(const UploadReq& req);
std::optional<UploadReq> decodeUploadReq(const QByteArray& raw);

QByteArray encodeUploadAck(const UploadAck& ack);
std::optional<UploadAck> decodeUploadAck(const QByteArray& raw);

QByteArray encodeShareRevoked(const ShareRevoked& rev);
std::optional<ShareRevoked> decodeShareRevoked(const QByteArray& raw);

// 路径安全沙箱：把 (rootPath, relPath) 严格限制在 rootPath 内部，杜绝 ../ 与符号链接逃逸，
// 并自动过滤系统保护目录与 qTox 自身账号配置/密钥文件。
QString resolveSafePath(const QString& rootPath, const QString& relPath, const QString& appDataDir = QString());
bool isSensitiveOrSystemEntry(const QString& entryName, const QString& fullPath, const QString& appDataDir = QString());
bool constantTimeEqual(const QString& a, const QString& b);

} // namespace SharedFile
