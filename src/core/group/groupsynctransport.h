/* SPDX-License-Identifier: GPL-3.0-or-later */

#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QPair>
#include <QString>

#include <cstddef>
#include <cstdint>

struct Tox;
class ToxFile;

namespace Group {

/**
 * @brief 群组自定义通道与同步传输的公用组件
 *
 * 统一承载群文件传输、群离线历史恢复等共享底层能力，避免在业务层重复编写
 * 自定义包收发、字节序编解码、滑动窗口进度推进及历史防回流规则。
 */
class SyncTransport
{
public:
    /// 群组广播发送无损自定义包（不阻塞事件循环）
    static bool sendBroadcast(Tox* tox, uint32_t conferenceId, const uint8_t* data, size_t length);

    /// 向群内指定成员私发无损自定义包
    static bool sendToPeer(Tox* tox, uint32_t conferenceId, uint32_t peerId,
                           const uint8_t* data, size_t length);

    /// 优先使用群内私包投递；若不启用或投递失败则自动回退群广播
    static bool sendPreferPrivate(Tox* tox, uint32_t conferenceId, uint32_t peerId,
                                  bool preferPrivate, const uint8_t* data, size_t length);

    /// 公用大端序读写工具
    static void appendUint32BE(QByteArray& out, uint32_t value);
    static void appendUint64BE(QByteArray& out, uint64_t value);
    static uint32_t readUint32BE(const uint8_t* data);
    static uint64_t readUint64BE(const uint8_t* data);

    /// 公用群控制报文构造（文件传输与历史恢复共用）
    static QByteArray buildFileControlPacket(uint8_t opcode, uint32_t fileId);
    static QByteArray buildFileDonePacket(uint8_t opcode, uint32_t fileId, bool success);
    static QByteArray buildFileAcceptPacket(uint8_t opcode, uint32_t fileId, uint64_t recvOffset,
                                            bool supportFriendRoute = false);
    static QByteArray buildFileChunkPacket(uint8_t opcode, uint32_t fileId, uint32_t chunkSeq,
                                           const uint8_t* data, size_t length);
    static QByteArray buildHistoryQueryPacket(uint8_t opcode, uint64_t lastTimestamp,
                                              bool supportPrivateReply);
    static QByteArray buildHistoryEndPacket(uint8_t opcode, uint32_t totalCount);
};

/// 群文件发送端滑动窗口内的单个在途分片
struct FileInFlightChunk
{
    QByteArray packet;
    uint64_t offset = 0;
    uint32_t seq = 0;
    uint32_t byteSize = 0;
    qint64 lastSentMs = 0;
    int retryCount = 0;
};

/// 已完成群文件的墓碑记录（用于完成回执丢失后对重传请求补发确认）
struct CompletedFileTombstone
{
    uint32_t senderPeerId = 0;
    bool usePrivateAck = false;
    qint64 completedAtMs = 0;
    QString fileName;
    uint64_t fileSize = 0;
};

/**
 * @brief 群文件滑动窗口与连续接收进度公用工具
 */
class FileWindow
{
public:
    static constexpr size_t ChunkDataMaxBytes = 1000;
    static constexpr int WindowSize = 24;
    static constexpr int MinCongestionWindow = 2;
    static constexpr int BasePollMs = 20;
    static constexpr int MaxPollMs = 200;
    static constexpr int AckStride = 4;
    static constexpr qint64 TombstoneTtlMs = 300000;
    static constexpr qint64 PeerRecoveryCooldownMs = 500;

    /// 根据群内总人数自适应滑动窗口大小，避免数十人大群并发压垮中继带宽
    static int adaptiveWindowSize(uint32_t totalPeers);

    /// 拥塞退避（发包失败或触发分片重传时）：窗口减半、拉长轮询间隔
    static int nextWindowOnCongestion(int currentWindow);
    static int nextPollMsOnCongestion(int currentPollMs);

    /// 拥塞恢复（连续收到正常分片 ACK 时）：窗口线性加 1、逐步恢复轮询间隔
    static int nextWindowOnAck(int currentWindow, uint32_t totalPeers);
    static int nextPollMsOnAck(int currentPollMs);

    /// 接收端判断是否需要回传分片确认（兼顾首两片快速识别、乱序补发及大群降频）
    static bool shouldSendChunkAck(uint32_t chunkSeq, bool outOfOrder, bool isDuplicate,
                                   uint64_t contiguousBytes, uint64_t totalSize,
                                   bool usePrivateAck);

    /// 依据已确认的连续分片序号推进连续字节边界并刷新进度条
    static void advanceContiguousBytes(ToxFile& file, size_t maxChunkData = ChunkDataMaxBytes);

    /// 清理超过存活期的已完成文件墓碑记录
    static void pruneCompletedTombstones(QHash<uint64_t, CompletedFileTombstone>& tombstones,
                                         qint64 nowMs);
};

/**
 * @brief 群离线历史恢复的共用法则（防回流与防抖策略）
 */
class HistorySync
{
public:
    static constexpr qint64 ReplyThrottleMs = 600000;
    static constexpr qint64 LookbackWindowSecs = 7200;
    static constexpr uint64_t ClockSkewToleranceSecs = 30;

    /// 生成历史回传防抖键（私包按目标成员隔离，广播按全群统一防抖）
    static QPair<QPair<uint32_t, uint32_t>, uint64_t> buildReplyRateKey(
        uint32_t conferenceId, uint32_t peerId, bool usePrivateReply, uint64_t lastTimestamp);

    /// 计算允许补发的历史截止时间（不回溯超过 2 小时）
    static QDateTime computeHistoryCutoff(uint64_t lastTimestamp, const QDateTime& now);

    /// 判断收到的历史消息时间戳是否满足本地最低时间锚点
    static bool shouldAcceptRecoveredTimestamp(uint64_t queryTimestamp, uint64_t msgTimestamp);
};

} // namespace Group
