/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "src/core/toxfilepause.h"
#include "src/core/toxfileprogress.h"

#include "src/core/toxpk.h"

#include <QCryptographicHash>
#include <QMap>
#include <QSet>
#include <QString>

#include <memory>

class QFile;
class QTimer;

struct ToxFile
{
    // 注意：不要修改枚举值，这些值直接存入数据库，修改顺序会破坏数据库状态
    enum FileStatus
    {
        INITIALIZING = 0,  /* 初始化中 */
        PAUSED = 1,        /* 已暂停 */
        TRANSMITTING = 2,  /* 传输中 */
        BROKEN = 3,        /* 连接中断 */
        CANCELED = 4,      /* 已取消 */
        FINISHED = 5,      /* 已完成 */
    };

    // 注意：不要修改枚举值，这些值直接存入数据库（可以新增字段，因为数据库存的是 int）
    enum FileDirection : bool
    {
        SENDING = false,   /* 发送中 */
        RECEIVING = true,  /* 接收中 */
    };

    ToxFile();
    ToxFile(uint32_t fileNum_, uint32_t friendId_, QString fileName_, QString filePath_,
            uint64_t filesize, FileDirection direction);
    /* 构造函数：群聊文件传输（conferenceId 为 Tox 群编号） */
    ToxFile(uint32_t conferenceId_, QString fileName_, QString filePath_,
            uint64_t filesize, FileDirection direction);

    bool operator==(const ToxFile& other) const;
    bool operator!=(const ToxFile& other) const;

    void setFilePath(QString path);
    bool open(bool write, bool newFile = false);
    bool isChatFile() const;
    bool canResume() const;

    uint8_t fileKind;              /* 文件类型（普通数据/头像等） */
    uint32_t fileNum;              /* 文件编号（toxcore 分配） */
    uint32_t friendId;             /* 好友编号 */
    uint32_t sharedRequestId = 0;  /* 共享文件柜内部请求 ID（非 0 时不进聊天气泡） */
    bool sharedUpload = false;
    bool sharedUploadSender = false;
    uint32_t conferenceId = 0;     /* 当 isConference=true 时，存群编号 */
    bool     isConference = false; /* 是否为群聊文件传输 */
    ToxPk    conferenceSenderPk;   /* 【自定义修改】群聊文件发送方公钥（用于聊天记录归属） */
    QString  conferencePersistentIdHex; /* 【自定义修改】群聊文件的群持久 ID（接收端断点续传匹配） */
    QString fileName;              /* 文件名 */
    QString filePath;              /* 本地完整路径 */
    std::shared_ptr<QFile> file;   /* 文件句柄 */
    FileStatus status;             /* 当前传输状态 */
    FileDirection direction;       /* 传输方向 */
    QByteArray avatarData;         /* 头像数据 */
    QByteArray resumeFileId;       /* 续传标识符 */
    QByteArray conferenceRecvBuffer; /* 群聊文件接收缓冲（未打开文件时缓存数据） */
    bool conferenceCompleteReceived = false; /* 群聊文件 COMPLETE 是否已到达（用户接受前秒传完成的场景） */
    uint32_t conferenceSenderPeerId = UINT32_MAX; /* 发送方群内 peerId（用于定向发送私包回执） */
    bool conferenceUsePrivateAck = false; /* 发送方是否支持群私包定向 ACK */
    uint64_t conferenceContiguousBytes = 0; /* 连续已收字节水位（无空洞） */
    QSet<uint32_t> conferenceReceivedSeqs; /* 已接收的分片序号集合 */
    QMap<uint32_t, QByteArray> conferencePendingChunks; /* 文件尚未打开时按序暂存的分片 */
    qint64 conferenceLastProgressEmitMs = 0; /* 上次向 UI 发送进度刷新时间戳（用于节流重绘） */
    std::shared_ptr<QCryptographicHash> hashGenerator =
        std::make_shared<QCryptographicHash>(QCryptographicHash::Sha256);
    ToxFilePause pauseStatus;      /* 暂停状态（本地/远程） */
    ToxFileProgress progress;      /* 传输进度 */
};
