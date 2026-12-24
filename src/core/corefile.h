/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2015-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */


#pragma once

#include "toxfile.h"

#include "src/core/group/groupsynctransport.h"
#include "src/core/toxpk.h"
#include "src/model/status.h"

#include <QHash>
#include <QMap>
#include <QMutex>
#include <QObject>
#include <QSet>
#include <QString>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <tox/tox.h> // Tox_File_Control

struct Tox;
class Core;
class ConferenceId;
class CoreFile;

using CoreFilePtr = std::unique_ptr<CoreFile>;

class CoreFile : public QObject
{
    Q_OBJECT
    friend class TestFileTransferWidget;
    friend class TestCoreFile;

public:
    void handleAvatarOffer(uint32_t friendId, uint32_t fileId, bool accept, uint64_t filesize);
    static CoreFilePtr makeCoreFile(Core* core, Tox* tox, QRecursiveMutex& coreLoopLock);

    void sendFile(uint32_t friendId, QString filename, QString filePath, long long filesize);
    void sendSharedFile(uint32_t friendId, uint32_t requestId, QString filename, QString filePath,
                        long long filesize, bool isUpload = false);
    void registerSharedDownloadRoute(uint32_t friendId, uint32_t requestId, QString fileName,
                                     qint64 fileSize, QString savePath);
    void registerSharedUploadRoute(uint32_t friendId, uint32_t requestId, QString fileName,
                                   qint64 fileSize, QString savePath, QString expectedParentPath);
    void unregisterSharedDownloadRoute(uint32_t friendId, uint32_t requestId);
    bool sendAvatarFile(uint32_t friendId, const QByteArray& data);

    /**
     * @brief 更换底层 Tox 实例（代理等设置变更后重建底层实例时使用）
     * @param newTox 新的 Tox 实例
     * @note 会把文件传输相关回调重新注册到新实例上
     */
    void setTox(Tox* newTox);

    /* 群聊文件传输 */
    static bool isConferenceFileSizeAllowed(long long filesize);
    void sendConferenceFile(uint32_t conferenceId, QString filename, QString filePath,
                            long long filesize);
    void cancelConferenceFileSend(uint32_t conferenceId, uint32_t fileId);
    void cancelConferenceFileRecv(uint32_t conferenceId, uint32_t fileId);
    /* 由 Core 转发进来的群聊自定义数据 */
    void onConferenceCustomData(uint32_t conferenceId, uint32_t peerId, const uint8_t* data,
                                size_t length);
    void pauseResumeFile(uint32_t friendId, uint32_t fileId);
    void resumeFileSend(uint32_t friendId, uint32_t fileId);
    void resumeBrokenFiles(uint32_t friendId);
    bool tryAutoResumeRecv(uint32_t friendId, uint32_t newFileId, const QString& fileName,
                           uint64_t fileSize);
    void cancelFileSend(uint32_t friendId, uint32_t fileId);

    void cancelFileRecv(uint32_t friendId, uint32_t fileId);
    void cancelFileTransfer(const ToxFile& file);
    void rejectFileRecvRequest(uint32_t friendId, uint32_t fileId);
    void acceptFileRecvRequest(uint32_t friendId, uint32_t fileId, QString path);

    unsigned corefileIterationInterval();

signals:
    void fileSendStarted(ToxFile file);
    void fileReceiveRequested(ToxFile file);
    void fileTransferAccepted(ToxFile file);
    void fileTransferCancelled(ToxFile file);
    void fileTransferFinished(ToxFile file);
    void fileTransferPaused(ToxFile file);
    void fileTransferInfo(ToxFile file);
    void fileTransferRemotePausedUnpaused(ToxFile file, bool paused);
    void fileTransferBrokenUnbroken(ToxFile file, bool broken);
    void fileNameChanged(const ToxPk& friendPk);
    void fileSendFailed(uint32_t friendId, const QString& fname);

    /* 共享文件柜静默传输信号（不进入聊天消息流） */
    void sharedFileTransferInfo(ToxFile file);
    void sharedFileTransferFinished(ToxFile file);
    void sharedFileTransferCancelled(ToxFile file);
    void sharedFileSendFailed(uint32_t friendId, uint32_t requestId, const QString& fname,
                              bool isUpload);

    /* 群聊文件传输信号 */
    void conferenceFileReceiveRequested(ToxFile file);
    void conferenceFileTransferFinished(ToxFile file);
    void conferenceFileTransferCancelled(ToxFile file);
    void conferenceFileTransferInfo(ToxFile file);
    void conferenceFileSendFailed(uint32_t conferenceId, const QString& fname);
    void conferenceFileSizeLimitExceeded(uint32_t conferenceId, const QString& fname,
                                         qint64 filesize);

    /* 群聊消息撤回/回复/反应信号 */
    /* 好友消息撤回信号（text-encoded） */
    void friendMessageRecalled(uint32_t friendId, const QString& messageId);
    /* 群聊消息撤回信号 */
    void conferenceMessageRecalled(uint32_t conferenceId, uint32_t peerId, const QString& messageId);

    /* 群聊引用回复信号 */
    void conferenceMessageReply(uint32_t conferenceId, uint32_t peerId, const QString& messageId,
                                const QString& replyToId, const QString& replyContent);

    /* 群聊消息反应信号 */
    void conferenceMessageReacted(uint32_t conferenceId, uint32_t peerId, const QString& messageId,
                                  const QString& reaction);

    /* 群聊消息编辑信号 */
    void conferenceMessageEdited(uint32_t conferenceId, uint32_t peerId, const QString& messageId,
                                 const QString& newContent);

    /* 群聊消息置顶信号 */
    void conferenceMessagePinned(uint32_t conferenceId, uint32_t peerId, const QString& messageId,
                                 const QString& preview);
    void conferenceMessageUnpinned(uint32_t conferenceId, uint32_t peerId,
                                   const QString& messageId);

    /* === 管理员系统信号 === */
    /** @brief 有成员被设为/取消管理员 */
    void conferenceAdminSet(uint32_t conferenceId, uint32_t peerId, const ToxPk& targetPk,
                            bool isAdmin);
    /** @brief 有成员被踢出群组 */
    void conferencePeerKicked(uint32_t conferenceId, uint32_t peerId, const ToxPk& targetPk);
    /** @brief 收到新成员的管理员列表同步请求（仅群主应回应） */
    /** @brief 收到群头像同步（完整 PNG 数据），上层据此刷新头像 */
    void conferenceAvatarSynced(uint32_t conferenceId, const QByteArray& pngData);
    /** @brief 收到群简介同步（空文本表示仅请求，由管理员回应） */
    void conferenceDescriptionSynced(uint32_t conferenceId, const QString& text);

    /* === 离线消息恢复信号 === */
    /** @brief 收到历史查询请求，需回复 lastTimestamp 之后的历史消息 */
    void conferenceHistoryQuery(uint32_t conferenceId, uint32_t peerId, uint64_t lastTimestamp,
                                bool usePrivateReply = false);
    /** @brief 收到单条历史消息 */
    void conferenceHistoryMessage(uint32_t conferenceId, uint32_t peerId,
                                  const ToxPk& senderPk, uint64_t timestamp,
                                  const QString& content, bool isAction);
    /** @brief 历史同步结束 */
    void conferenceHistoryEnd(uint32_t conferenceId, uint32_t peerId, uint32_t totalCount);

private:
    CoreFile(Tox* core_, QRecursiveMutex& coreLoopLock_);

    ToxFile* findFile(uint32_t friendId, uint32_t fileId);
    void addFile(uint32_t friendId, uint32_t fileId, const ToxFile& file);
    void removeFile(uint32_t friendId, uint32_t fileId);

    /* 群聊文件查找 */
    ToxFile* findConferenceFile(uint32_t conferenceId, uint32_t fileId, bool warnIfMissing = true);
    void addConferenceFile(uint32_t conferenceId, uint32_t fileId, const ToxFile& file);
    void removeConferenceFile(uint32_t conferenceId, uint32_t fileId);

    /* 群聊自定义数据协议处理 */
    void handleConferenceFileAnnounce(uint32_t conferenceId, uint32_t peerId,
                                       const uint8_t* data, size_t length);
    void handleConferenceFileChunk(uint32_t conferenceId, uint32_t peerId,
                                    const uint8_t* data, size_t length);
    void handleConferenceFileComplete(uint32_t conferenceId, uint32_t peerId,
                                       const uint8_t* data, size_t length);
    void handleConferenceFileCancel(uint32_t conferenceId, uint32_t peerId,
                                     const uint8_t* data, size_t length);
    /* 群聊消息撤回处理 */
    void handleConferenceMessageRecall(uint32_t conferenceId, uint32_t peerId,
                                       const uint8_t* data, size_t length);
    /* 群聊引用回复处理 */
    void handleConferenceMessageReply(uint32_t conferenceId, uint32_t peerId,
                                      const uint8_t* data, size_t length);
    /* 群聊消息反应处理 */
    void handleConferenceMessageReact(uint32_t conferenceId, uint32_t peerId,
                                       const uint8_t* data, size_t length);
    /* 群聊消息编辑处理 */
    void handleConferenceMessageEdit(uint32_t conferenceId, uint32_t peerId,
                                     const uint8_t* data, size_t length);
    /* 群聊消息置顶处理 */
    void handleConferenceMessagePin(uint32_t conferenceId, uint32_t peerId,
                                    const uint8_t* data, size_t length);
    void handleConferenceMessageUnpin(uint32_t conferenceId, uint32_t peerId,
                                      const uint8_t* data, size_t length);
    /* === 管理员协议处理 === */
    void handleConferenceAdminSet(uint32_t conferenceId, uint32_t peerId,
                                    const uint8_t* data, size_t length);
    /** @brief 处理踢出成员指令 */
    void handleConferenceKickPeer(uint32_t conferenceId, uint32_t peerId,
                                   const uint8_t* data, size_t length);
    /** @brief 处理管理员列表同步请求（新成员入群后发起） */
    /** @brief 处理群头像分片同步 */
    void handleConferenceAvatarSync(uint32_t conferenceId, uint32_t peerId,
                                    const uint8_t* data, size_t length);
    /** @brief 处理群简介同步（空 payload = 请求，非空 = 广播内容） */
    void handleConferenceDescription(uint32_t conferenceId, uint32_t peerId,
                                     const uint8_t* data, size_t length);
    /* === 离线消息恢复协议处理 === */
    void handleHistoryQuery(uint32_t conferenceId, uint32_t peerId,
                             const uint8_t* data, size_t length);
    void handleHistoryMessage(uint32_t conferenceId, uint32_t peerId,
                               const uint8_t* data, size_t length);
    void handleHistoryEnd(uint32_t conferenceId, uint32_t peerId,
                           const uint8_t* data, size_t length);

public:
    /* 用户接受群聊文件接收 */
    void acceptConferenceFileRecvRequest(uint32_t conferenceId, uint32_t fileId, QString path);

    void savePendingTransfers();
    void loadPendingTransfers();
    static QString pendingTransfersPath();
    QString activePendingTransfersPath() const;
    static constexpr uint64_t getFriendKey(uint32_t friendId, uint32_t fileId)
    {
        return (static_cast<std::uint64_t>(friendId) << 32) + fileId;
    }
    /* 群聊文件 key：(conferenceId << 32) | fileId，最高位留空以免和好友 key 冲突，使用高位标志 */
    static constexpr uint64_t CONFERENCE_FILE_FLAG = 0x8000000000000000ULL;
    static constexpr uint64_t getConferenceKey(uint32_t conferenceId, uint32_t fileId)
    {
        return CONFERENCE_FILE_FLAG | ((static_cast<std::uint64_t>(conferenceId) << 32) | fileId);
    }

    /* 发送自定义数据（分片）辅助方法 */
    bool sendConferenceCustomData(uint32_t conferenceId, const uint8_t* data, size_t length);
    bool sendConferenceCustomDataToPeer(uint32_t conferenceId, uint32_t peerId,
                                        const uint8_t* data, size_t length);

    /* 群聊消息撤回方法 */
    void sendConferenceRecall(uint32_t conferenceId, const QString& messageId);
    /* 群聊引用回复方法 */
    void sendConferenceReply(uint32_t conferenceId, const QString& replyToId,
                             const QString& replyContent, const QString& message);
    /* 群聊消息反应方法 */
    void sendConferenceReaction(uint32_t conferenceId, const QString& messageId,
                                const QString& reaction);
    /* 群聊消息编辑方法 */
    void sendConferenceEdit(uint32_t conferenceId, const QString& messageId,
                            const QString& newContent);
    /* 群聊消息置顶方法 */
    void sendConferencePin(uint32_t conferenceId, const QString& messageId,
                           const QString& preview);
    void sendConferenceUnpin(uint32_t conferenceId, const QString& messageId);

    /* === 管理员系统 === */
    /** @brief 发送设置/取消管理员指令（仅创始人可调用） */
    /** @brief 新成员入群后请求管理员列表快照（群主须回应） */
    /** @brief 踢出成员（管理员/创始人可调用） */
    /** @brief 广播群头像（PNG 数据，自动分片） */
    void sendConferenceAvatar(uint32_t conferenceId, const QByteArray& pngData);
    /** @brief 新成员入群后请求群头像（群主须回应） */
    void sendConferenceAvatarRequest(uint32_t conferenceId);
    /** @brief 广播群简介（UTF-8 文本，管理员编辑后调用） */
    void sendConferenceDescription(uint32_t conferenceId, const QString& text);
    /** @brief 请求管理员回发最新群简介（打开群信息页时调用） */
    void sendConferenceDescriptionRequest(uint32_t conferenceId);

    /* 群简介单包上限（UTF-8 字节），与自定义数据包通道容量保持一致 */
    static constexpr int MAX_CONFERENCE_DESC_BYTES = 1360;

    /* === 离线消息恢复 === */
    /** @brief 发送历史查询请求（附带自己的最后消息时间戳） */
    void sendHistoryQuery(uint32_t conferenceId, uint64_t lastTimestamp = 0);
    /** @brief 发送单条历史消息（响应查询） */
    void sendHistoryMessage(uint32_t conferenceId, const ToxPk& senderPk,
                             uint64_t timestamp, const QString& content, bool isAction,
                             bool usePrivate = false, uint32_t targetPeerId = 0);
    /** @brief 发送历史同步结束标记 */
    void sendHistoryEnd(uint32_t conferenceId, uint32_t totalCount,
                        bool usePrivate = false, uint32_t targetPeerId = 0);

    static void connectCallbacks(Tox& tox);
    static void onFileReceiveCallback(Tox* tox, uint32_t friendId, uint32_t fileId, uint32_t kind,
                                      uint64_t filesize, const uint8_t* fname, size_t fnameLen,
                                      void* vCore);
    static void onFileControlCallback(Tox* tox, uint32_t friendId, uint32_t fileId,
                                      Tox_File_Control control, void* vCore);
    static void onFileDataCallback(Tox* tox, uint32_t friendId, uint32_t fileId, uint64_t pos,
                                   size_t length, void* vCore);
    static void onFileRecvChunkCallback(Tox* tox, uint32_t friendId, uint32_t fileId, uint64_t position,
                                        const uint8_t* data, size_t length, void* vCore);

public:
    static QString getCleanFileName(QString filename);

    /* 群聊文件状态：发送中的分片序号表 */
    struct ConferenceFileSendState {
        uint64_t bytesSent = 0;
        uint64_t ackedOffset = 0;
        uint32_t chunkSeq = 0;
        /* 【自定义修改】异步分片发送所需的完整上下文 */
        uint32_t conferenceId = 0;
        uint32_t fileId = 0;
        uint64_t confKey = 0;
        ToxFile file;
        bool active = false;
        bool announceSent = false;     /* 【自定义修改】announce 是否已成功发出 */
        bool acceptedByReceiver = false; /* 【自定义修改】是否已收到接收方 ACCEPT，收到才开始发分片 */
        int waitAcceptMs = 0;          /* 【自定义修改】已等待 ACCEPT 的累计毫秒（用于超时提示） */
        bool completeSent = false;     /* 【自定义修改】COMPLETE 是否已发出，进入等待接收方 ACK 阶段 */
        int waitDoneMs = 0;            /* 【自定义修改】已等待接收方 DONE 回执的累计毫秒（用于超时失败） */
        uint32_t packetCounter = 0;    /* 【自定义修改】已发送批次计数，用于传输阶段周期重发 announce */
        QString persistentIdHex;       /* 【自定义修改】群持久 ID（hex），用于重启后匹配群并续传 */
        int transientFailureCount = 0; /* 连续临时传输失败次数 */
        QByteArray pendingChunk;       /* 最近未确认分片（兼容旧端） */
        uint64_t pendingChunkOffset = 0;
        uint32_t pendingChunkSeq = 0;
        uint32_t pendingChunkBytes = 0;
        int waitChunkAckMs = 0;
        bool awaitingChunkAck = false;
        bool chunkAckSupported = false;
        bool eofReached = false;
        qint64 lastProgressAckAtMs = 0;
        qint64 firstDoneAtMs = 0;
        qint64 startedAtMs = 0;
        qint64 lastUiProgressAtMs = 0;
        uint32_t retransmitCount = 0;
        uint64_t scheduleToken = 0;
        QMap<uint32_t, Group::FileInFlightChunk> inFlightChunks;
        QHash<uint32_t, uint64_t> peerAckedOffsets;
        QHash<uint32_t, qint64> peerLastHeardMs;
        QHash<uint32_t, qint64> peerLastRecoveryMs;
        QSet<uint32_t> privateAckPeers;
        QSet<uint32_t> donePeers;
        int congestionWindow = 0;
        int pollIntervalMs = Group::FileWindow::BasePollMs;
        int cleanAckStreak = 0;
        QSet<uint32_t> friendRoutedPeers;
    };
    QHash<uint32_t, ConferenceFileSendState> conferenceSendStates;

private:
    uint32_t allocateConferenceFileId(uint32_t conferenceId);
    /* 【自定义修改】异步发送下一批分片；发完最后一片后发 COMPLETE 并收尾 */
    void sendConferenceFileNextChunks(uint32_t fileId, uint64_t expectedToken = 0);
    bool scheduleConferenceFileRetry(uint32_t fileId, ConferenceFileSendState& state,
                                     const char* phase, int delayMs = 250);
    bool sendConferenceFileChunkAtSeq(ConferenceFileSendState& state, uint32_t seq,
                                      const QByteArray& chunkData, qint64 nowMs);
    /* 【自定义修改】异步发送 announce（首次调度时先发文件公告，再开始发分片） */
    bool sendConferenceFileAnnounce(ConferenceFileSendState& state);
    /* 【自定义修改】处理接收方发来的 ACCEPT：触发对应发送任务开始发分片 */
    void handleConferenceFileAccept(uint32_t conferenceId, uint32_t peerId,
                                    const uint8_t* data, size_t length);
    /* 【自定义修改】处理接收方发来的 DONE 回执：确认收齐后结束发送 */
    void handleConferenceFileDone(uint32_t conferenceId, uint32_t peerId,
                                  const uint8_t* data, size_t length);
    /* 【自定义修改】向发送方回执 DONE */
    void sendConferenceFileDone(uint32_t conferenceId, uint32_t fileId, bool success,
                                uint32_t targetPeerId = 0, bool usePrivateAck = false);
    /* 【自定义修改】群重新可用（重连/重启后）时恢复挂起的发送任务 */
    void onConferenceJoined(uint32_t conferenceNumber, const ConferenceId& persistentId);
    /* 【自定义修改】发送失败/超时时保留条目与状态（BROKEN 挂起），等待群活动恢复续传 */
    void abortConferenceSend(uint32_t fileId);
    /* 【自定义修改】接收方向发送方回执 ACCEPT，携带已收字节数用于续传 */
    void sendConferenceFileAccept(uint32_t conferenceId, uint32_t fileId, uint64_t recvOffset,
                                  uint32_t targetPeerId = 0, bool usePrivateAck = false,
                                  bool supportFriendRoute = false);
    bool tryFindOnlineFriendByPk(const ToxPk& pk, uint32_t& outFriendId) const;
    /* 【自定义修改】节流保存待续传任务（发送/接收进度推进时调用） */
    void scheduleSavePendingTransfers();
    /* 【自定义修改】编辑/撤回/反应等低频指令的延迟补救发送：
     * NGC 在群连接尚未确认(confirmed_peers==0)时会对 custom 包"假成功"静默丢弃，
     * 故在 delayMs 后重新发送一次，覆盖重连/刚进群时的未确认窗口。
     * 在 Obj-C 事件环不持有锁的上下文中调用；接收端对这些指令幂等，重发安全。 */
    void sendConferenceCustomDataDelayed(uint32_t conferenceId, QByteArray packet, int delayMs);

private slots:
    void onConnectionStatusChanged(uint32_t friendId, Status::Status state);

private:
    QHash<uint64_t, ToxFile> fileMap;
    /* 群聊文件存储（和好友文件分离） */
    QHash<uint64_t, ToxFile> conferenceFileMap;
    /* 最近完成的群文件墓碑缓存，用于 DONE 回执丢失时对重传 COMPLETE/CHUNK 再次响应 DONE */
    QHash<uint64_t, Group::CompletedFileTombstone> recentlyCompletedConferenceFiles;
    struct FriendRouteReceive {
        uint32_t conferenceId = 0;
        uint32_t confFileId = 0;
        uint32_t senderPeerId = 0;
        bool usePrivateAck = false;
        ToxPk senderPk;
        QString savePath;
    };
    struct FriendRouteSend {
        uint32_t conferenceId = 0;
        uint32_t confFileId = 0;
        uint32_t peerId = 0;
    };
    /* 群大文件走好友单聊独立通道的路由映射（key 为 32 字节确定性 fileId） */
    QHash<QByteArray, FriendRouteReceive> friendRouteReceives;
    QHash<QByteArray, FriendRouteSend> friendRouteSends;
    /* 自己正在发送的群聊文件 key 集合，用于过滤 loopback */
    QSet<uint64_t> conferenceSendingKeys;
    /* 群头像分片重组缓冲：conferenceId -> 已接收数据 */
    QHash<uint32_t, QByteArray> m_avatarBuffers;
    struct SharedRouteReceive {
        uint32_t friendId = 0;
        uint32_t requestId = 0;
        QString fileName;
        qint64 fileSize = 0;
        QString savePath;
        bool exclusiveCreate = false;
        QString expectedParentPath;
        qint64 expiresAtMs = 0;
    };
    QList<SharedRouteReceive> sharedRouteReceives;
    Tox* tox;
    Core* core = nullptr;
    QRecursiveMutex* coreLoopLock = nullptr;
    uint32_t nextConferenceFileId = 1;  /* 自增文件 ID */
    bool m_pendingSaveScheduled = false; /* 【自定义修改】待续传任务保存是否已排期 */
};
