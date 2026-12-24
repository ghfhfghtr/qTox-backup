/* SPDX-License-Identifier: GPL-3.0-or-later */

#include "groupsynctransport.h"

#include "src/core/toxfile.h"
#include "util/toxcoreerrorparser.h"

#include <QDebug>
#include <QtEndian>
#include <QtGlobal>

#include <cstring>
#include <tox/tox.h>

namespace Group {

bool SyncTransport::sendBroadcast(Tox* tox, uint32_t conferenceId, const uint8_t* data,
                                  size_t length)
{
    if (tox == nullptr || data == nullptr || length == 0) {
        return false;
    }
    Tox_Err_Group_Send_Custom_Packet err = TOX_ERR_GROUP_SEND_CUSTOM_PACKET_OK;
    const bool ok = tox_group_send_custom_packet(tox, conferenceId, true, data, length, &err);
    if (ok) {
        return true;
    }
    qWarning().nospace() << "[群广播发送] 群=" << conferenceId
                         << " 操作码=0x"
                         << QByteArray(reinterpret_cast<const char*>(data), 1).toHex()
                         << " 长度=" << length << " 失败码=" << static_cast<int>(err);
    PARSE_ERR(err);
    return false;
}

bool SyncTransport::sendToPeer(Tox* tox, uint32_t conferenceId, uint32_t peerId,
                               const uint8_t* data, size_t length)
{
    if (tox == nullptr || data == nullptr || length == 0) {
        return false;
    }
    Tox_Err_Group_Send_Custom_Private_Packet err = TOX_ERR_GROUP_SEND_CUSTOM_PRIVATE_PACKET_OK;
    const bool ok = tox_group_send_custom_private_packet(tox, conferenceId, peerId, true, data,
                                                         length, &err);
    if (ok) {
        return true;
    }
    qWarning().nospace() << "[群私包发送] 群=" << conferenceId
                         << " 成员=" << peerId
                         << " 操作码=0x"
                         << QByteArray(reinterpret_cast<const char*>(data), 1).toHex()
                         << " 长度=" << length << " 失败码=" << static_cast<int>(err);
    return false;
}

bool SyncTransport::sendPreferPrivate(Tox* tox, uint32_t conferenceId, uint32_t peerId,
                                      bool preferPrivate, const uint8_t* data, size_t length)
{
    if (preferPrivate && sendToPeer(tox, conferenceId, peerId, data, length)) {
        return true;
    }
    return sendBroadcast(tox, conferenceId, data, length);
}

void SyncTransport::appendUint32BE(QByteArray& out, uint32_t value)
{
    out.append(static_cast<char>((value >> 24) & 0xFF));
    out.append(static_cast<char>((value >> 16) & 0xFF));
    out.append(static_cast<char>((value >> 8) & 0xFF));
    out.append(static_cast<char>(value & 0xFF));
}

void SyncTransport::appendUint64BE(QByteArray& out, uint64_t value)
{
    for (int i = 7; i >= 0; --i) {
        out.append(static_cast<char>((value >> (i * 8)) & 0xFF));
    }
}

uint32_t SyncTransport::readUint32BE(const uint8_t* data)
{
    return (static_cast<uint32_t>(data[0]) << 24)
         | (static_cast<uint32_t>(data[1]) << 16)
         | (static_cast<uint32_t>(data[2]) << 8)
         | static_cast<uint32_t>(data[3]);
}

uint64_t SyncTransport::readUint64BE(const uint8_t* data)
{
    uint64_t value = 0;
    for (int i = 0; i < 8; ++i) {
        value = (value << 8) | data[i];
    }
    return value;
}

QByteArray SyncTransport::buildFileControlPacket(uint8_t opcode, uint32_t fileId)
{
    QByteArray pkt;
    pkt.reserve(5);
    pkt.append(static_cast<char>(opcode));
    appendUint32BE(pkt, fileId);
    return pkt;
}

QByteArray SyncTransport::buildFileDonePacket(uint8_t opcode, uint32_t fileId, bool success)
{
    QByteArray pkt;
    pkt.reserve(6);
    pkt.append(static_cast<char>(opcode));
    appendUint32BE(pkt, fileId);
    pkt.append(static_cast<char>(success ? 0x01 : 0x00));
    return pkt;
}

QByteArray SyncTransport::buildFileAcceptPacket(uint8_t opcode, uint32_t fileId, uint64_t recvOffset,
                                               bool supportFriendRoute)
{
    QByteArray pkt;
    pkt.reserve(14);
    pkt.append(static_cast<char>(opcode));
    appendUint32BE(pkt, fileId);
    appendUint64BE(pkt, recvOffset);
    // 末字节 bit0=1 支持群内私包回执与定向补片，bit1=1 支持好友直传分流
    const uint8_t flags = static_cast<uint8_t>(0x01u | (supportFriendRoute ? 0x02u : 0x00u));
    pkt.append(static_cast<char>(flags));
    return pkt;
}

QByteArray SyncTransport::buildFileChunkPacket(uint8_t opcode, uint32_t fileId, uint32_t chunkSeq,
                                               const uint8_t* data, size_t length)
{
    QByteArray pkt;
    pkt.reserve(9 + static_cast<int>(length));
    pkt.append(static_cast<char>(opcode));
    appendUint32BE(pkt, fileId);
    appendUint32BE(pkt, chunkSeq);
    if (data != nullptr && length > 0) {
        pkt.append(reinterpret_cast<const char*>(data), static_cast<int>(length));
    }
    return pkt;
}

QByteArray SyncTransport::buildHistoryQueryPacket(uint8_t opcode, uint64_t lastTimestamp,
                                                  bool supportPrivateReply)
{
    QByteArray pkt;
    pkt.reserve(10);
    pkt.append(static_cast<char>(opcode));
    pkt.append(reinterpret_cast<const char*>(&lastTimestamp), 8);
    pkt.append(static_cast<char>(supportPrivateReply ? 0x01 : 0x00));
    return pkt;
}

QByteArray SyncTransport::buildHistoryEndPacket(uint8_t opcode, uint32_t totalCount)
{
    QByteArray pkt;
    pkt.reserve(5);
    pkt.append(static_cast<char>(opcode));
    const auto count = static_cast<uint32_t>(qToLittleEndian(totalCount));
    pkt.append(reinterpret_cast<const char*>(&count), 4);
    return pkt;
}

int FileWindow::adaptiveWindowSize(uint32_t totalPeers)
{
    if (totalPeers > 25) {
        return 4;
    }
    if (totalPeers > 10) {
        return 8;
    }
    if (totalPeers > 5) {
        return 16;
    }
    return WindowSize;
}

int FileWindow::nextWindowOnCongestion(int currentWindow)
{
    const int base = (currentWindow > 0) ? currentWindow : WindowSize;
    return qMax(MinCongestionWindow, base / 2);
}

int FileWindow::nextPollMsOnCongestion(int currentPollMs)
{
    const int base = qMax(BasePollMs, currentPollMs);
    return qMin(MaxPollMs, base * 2);
}

int FileWindow::nextWindowOnAck(int currentWindow, uint32_t totalPeers)
{
    const int maxWin = adaptiveWindowSize(totalPeers);
    const int base = (currentWindow > 0) ? currentWindow : MinCongestionWindow;
    return qMin(maxWin, qMax(MinCongestionWindow, base) + 1);
}

int FileWindow::nextPollMsOnAck(int currentPollMs)
{
    return qMax(BasePollMs, currentPollMs - 10);
}

bool FileWindow::shouldSendChunkAck(uint32_t chunkSeq, bool outOfOrder, bool isDuplicate,
                                    uint64_t contiguousBytes, uint64_t totalSize,
                                    bool usePrivateAck)
{
    if (!usePrivateAck) {
        return !outOfOrder || contiguousBytes >= totalSize;
    }
    return outOfOrder || isDuplicate || chunkSeq < 2
        || ((chunkSeq % static_cast<uint32_t>(AckStride)) == (static_cast<uint32_t>(AckStride) - 1))
        || (contiguousBytes >= totalSize);
}

void FileWindow::advanceContiguousBytes(ToxFile& file, size_t maxChunkData)
{
    const uint64_t totalSize = file.progress.getFileSize();
    uint32_t nextSeq = static_cast<uint32_t>(file.conferenceContiguousBytes / maxChunkData);
    while (file.conferenceReceivedSeqs.contains(nextSeq)) {
        const uint64_t segStart = static_cast<uint64_t>(nextSeq) * maxChunkData;
        if (segStart >= totalSize) {
            break;
        }
        const uint64_t segLen = qMin<uint64_t>(maxChunkData, totalSize - segStart);
        file.conferenceContiguousBytes = segStart + segLen;
        ++nextSeq;
    }
    file.progress.addSample(qMin(totalSize, file.conferenceContiguousBytes));
}

void FileWindow::pruneCompletedTombstones(QHash<uint64_t, CompletedFileTombstone>& tombstones,
                                          qint64 nowMs)
{
    for (auto it = tombstones.begin(); it != tombstones.end();) {
        if (nowMs - it->completedAtMs > TombstoneTtlMs) {
            it = tombstones.erase(it);
        } else {
            ++it;
        }
    }
}

QPair<QPair<uint32_t, uint32_t>, uint64_t> HistorySync::buildReplyRateKey(
    uint32_t conferenceId, uint32_t peerId, bool usePrivateReply, uint64_t lastTimestamp)
{
    const uint32_t ratePeerKey = usePrivateReply ? peerId : 0xFFFFFFFFu;
    return qMakePair(qMakePair(conferenceId, ratePeerKey), lastTimestamp);
}

QDateTime HistorySync::computeHistoryCutoff(uint64_t lastTimestamp, const QDateTime& now)
{
    QDateTime cutoff;
    if (lastTimestamp > 0) {
        cutoff = QDateTime::fromSecsSinceEpoch(static_cast<qint64>(lastTimestamp));
    }
    const QDateTime windowFloor = now.addSecs(-LookbackWindowSecs);
    if (cutoff.isNull() || cutoff < windowFloor) {
        cutoff = windowFloor;
    }
    return cutoff;
}

bool HistorySync::shouldAcceptRecoveredTimestamp(uint64_t queryTimestamp, uint64_t msgTimestamp)
{
    if (queryTimestamp > ClockSkewToleranceSecs
        && msgTimestamp + ClockSkewToleranceSecs < queryTimestamp) {
        return false;
    }
    return true;
}

} // namespace Group
