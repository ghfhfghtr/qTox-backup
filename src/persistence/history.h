/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2015-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "src/core/toxfile.h"
#include "src/core/toxpk.h"
#include "src/model/brokenmessagereason.h"
#include "src/model/systemmessage.h"
#include "src/persistence/db/rawdatabase.h"
#include "src/widget/searchtypes.h"

#include <QDateTime>
#include <QHash>
#include <QPointer>
#include <QSet>
#include <QStringList>
#include <QVector>

#include <cassert>
#include <cstdint>
#include <tox/toxencryptsave.h>
#include <utility>

class Profile;
class HistoryKeeper;
class Settings;
class ChatId;
class IMessageBoxManager;

enum class HistMessageContentType
{
    message,
    file,
    system,
};

class HistMessageContent
{
public:
    explicit HistMessageContent(QString message)
        : data(std::make_shared<QString>(std::move(message)))
        , type(HistMessageContentType::message)
    {
    }

    explicit HistMessageContent(ToxFile file)
        : data(std::make_shared<ToxFile>(std::move(file)))
        , type(HistMessageContentType::file)
    {
    }

    explicit HistMessageContent(SystemMessage systemMessage)
        : data(std::make_shared<SystemMessage>(std::move(systemMessage)))
        , type(HistMessageContentType::system)
    {
    }

    HistMessageContentType getType() const
    {
        return type;
    }

    QString& asMessage()
    {
        assert(type == HistMessageContentType::message);
        return *static_cast<QString*>(data.get());
    }

    ToxFile& asFile()
    {
        assert(type == HistMessageContentType::file);
        return *static_cast<ToxFile*>(data.get());
    }

    SystemMessage& asSystemMessage()
    {
        assert(type == HistMessageContentType::system);
        return *static_cast<SystemMessage*>(data.get());
    }

    const QString& asMessage() const
    {
        assert(type == HistMessageContentType::message);
        return *static_cast<QString*>(data.get());
    }

    const ToxFile& asFile() const
    {
        assert(type == HistMessageContentType::file);
        return *static_cast<ToxFile*>(data.get());
    }

    const SystemMessage& asSystemMessage() const
    {
        assert(type == HistMessageContentType::system);
        return *static_cast<SystemMessage*>(data.get());
    }

private:
    // Not really shared but shared_ptr has support for shared_ptr<void>
    std::shared_ptr<void> data;
    HistMessageContentType type;
};

struct FileDbInsertionData
{
    FileDbInsertionData();

    RowId historyId;
    QByteArray fileId;
    QString fileName;
    QString filePath;
    int64_t size;
    int direction;
};
Q_DECLARE_METATYPE(FileDbInsertionData)

enum class MessageState
{
    complete,
    pending,
    broken,
    recalled
};

class History : public QObject, public std::enable_shared_from_this<History>
{
    Q_OBJECT
public:
    struct HistMessage
    {
        HistMessage(RowId id_, MessageState state_, QDateTime timestamp_,
                    std::unique_ptr<ChatId> chat_, QString dispName_, ToxPk sender_, QString message,
                    QString replyToId_ = {}, QString replyContent_ = {},
                    QString replySenderName_ = {})
            : chat{std::move(chat_)}
            , sender{std::move(sender_)}
            , dispName{std::move(dispName_)}
            , timestamp{std::move(timestamp_)}
            , id{id_}
            , state{state_}
            , content(std::move(message))
            , replyToId(std::move(replyToId_))
            , replyContent(std::move(replyContent_))
            , replySenderName(std::move(replySenderName_))
        {
        }

        HistMessage(RowId id_, MessageState state_, QDateTime timestamp_,
                    std::unique_ptr<ChatId> chat_, QString dispName_, ToxPk sender_, ToxFile file)
            : chat{std::move(chat_)}
            , sender{std::move(sender_)}
            , dispName{std::move(dispName_)}
            , timestamp{std::move(timestamp_)}
            , id{id_}
            , state{state_}
            , content(std::move(file))
        {
        }

        HistMessage(RowId id_, QDateTime timestamp_, std::unique_ptr<ChatId> chat_,
                    SystemMessage systemMessage)
            : chat{std::move(chat_)}
            , timestamp{std::move(timestamp_)}
            , id{id_}
            , state(MessageState::complete)
            , content(std::move(systemMessage))
        {
        }

        HistMessage(const History::HistMessage& other)
            : chat{other.chat->clone()}
            , sender{other.sender}
            , dispName{other.dispName}
            , timestamp{other.timestamp}
            , id{other.id}
            , state{other.state}
            , content{other.content}
            , replyToId{other.replyToId}
            , replyContent{other.replyContent}
            , replySenderName{other.replySenderName}
        {
        }

        HistMessage& operator=(const HistMessage& other)
        {
            chat = other.chat->clone();
            sender = other.sender;
            dispName = other.dispName;
            timestamp = other.timestamp;
            id = other.id;
            state = other.state;
            content = other.content;
            replyToId = other.replyToId;
            replyContent = other.replyContent;
            replySenderName = other.replySenderName;
            return *this;
        }

        std::unique_ptr<ChatId> chat;
        ToxPk sender;
        QString dispName;
        QDateTime timestamp;
        RowId id;
        MessageState state;
        HistMessageContent content;
        QString replyToId;
        QString replyContent;
        QString replySenderName;
    };

    struct DateIdx
    {
        QDate date;
        size_t numMessagesIn;
    };

public:
    History(std::shared_ptr<RawDatabase> db, Settings& settings, IMessageBoxManager& messageBoxManager);
    ~History() override;

    bool isValid();

    bool historyExists(const ChatId& chatId);

    void eraseHistory();
    void removeChatHistory(const ChatId& chatId);
    /** @brief 自动清理：删除 timestamp（毫秒时间戳）之前的全部消息/文件记录；收到文件同时从磁盘删除 */
    void removeMessagesOlderThan(qint64 timestamp);
    /** @brief 阅后即焚：按 RowId 精确删除指定聊天中的若干条消息/文件记录；收到文件同时从磁盘删除 */
    void removeMessagesByRowIds(const QSet<RowId>& ids);
    void removeVoiceMessage(const ChatId& chatId, const ToxPk& sender, const QString& messageId);
    bool isAttachmentReferenced(const QString& path);

    /* 【根治·清空后消息复活】删除某个会话的全部消息记录，但保留会话本身。
     *
     * 为什么不复用 removeMessagesByRowIds：
     *   它只能删"已知 RowId"的记录，而分页加载只把窗口内的消息映射成 RowId，
     *   窗口外的历史消息在 map 里根本没有对应项 —— 于是删不干净，
     *   对方下一条消息触发历史同步时，旧记录被重新拉回界面。
     *
     * 为什么不复用 deleteChat 里的 SQL：
     *   那条语句连带 DELETE FROM chats，属于"删除会话"，会让聊天记录从列表消失，
     *   远超"清空消息"的语义。
     *
     * 顺带清理收到的文件（与 removeMessagesByRowIds 保持一致的行为）。
     * 返回实际删除的记录数。 */
    // 附件仅限默认专用目录；失败返回 -1，数据库未成功提交时不删除附件。
    int removeAllMessagesByChatId(const ChatId& chatId, const QStringList& memoryFiles = {},
                                  const QSet<QString>& preservedFiles = {});
    void addNewMessage(const ChatId& chatId, const QString& message, const ToxPk& sender,
                       const QDateTime& time, bool isDelivered, QString dispName,
                       const QString& replyToId = {}, const QString& replyContent = {},
                       const QString& replySenderName = {},
                       const std::function<void(RowId)>& insertIdCallback = {});

    void addNewFileMessage(const ChatId& chatId, const QByteArray& fileId, const QString& fileName,
                           const QString& filePath, int64_t size, const ToxPk& sender,
                           const QDateTime& time, const QString& dispName);

    void addNewSystemMessage(const ChatId& chatId, const SystemMessage& systemMessage,
                             const std::function<void(RowId)>& insertIdCallback = {});

    void setFileFinished(const QByteArray& fileId, bool success, const QString& filePath,
                         const QByteArray& fileHash);
    size_t getNumMessagesForChat(const ChatId& chatId);
    size_t getNumMessagesForChatBeforeDate(const ChatId& chatId, const QDateTime& date);
    QList<HistMessage> getMessagesForChat(const ChatId& chatId, size_t firstIdx, size_t lastIdx);
    QList<HistMessage> getUndeliveredMessagesForChat(const ChatId& chatId);
    QDateTime getDateWhereFindPhrase(const ChatId& chatId, const QDateTime& from, QString phrase,
                                     const ParameterSearch& parameter);

    /* ======================================================================
     * 分页加载：全库搜索 —— 按内容检索整段历史，返回命中的 RowId
     *
     * 用途：分页加载后内存里只保留一个窗口，用户搜索却期望"搜整段历史"。
     * 本接口在数据库层直接检索，绕开内存窗口限制。
     *
     * @param chatId 目标会话
     * @param phrase  搜索词
     * @param parameter 过滤条件（sender / 时间范围 / 过滤类型）
     * @param limit 最多返回多少条命中
     * @return 命中的 RowId，按时间升序（调用方凭 chatLogIdxToRowId 换算成 idx）
     *
     * @note 与 getDateWhereFindPhrase() 的区别：后者只找"日期分界"用于滚动条
     *       定位，返回 QDateTime；本接口要返回具体行号供消息区定位。
     * ====================================================================== */
    QList<RowId> searchMessageRowIds(const ChatId& chatId, const QString& phrase,
                                     const ParameterSearch& parameter, size_t limit = 200);
    QList<DateIdx> getNumMessagesForChatBeforeDateBoundaries(const ChatId& chatId,
                                                             const QDate& from, size_t maxNum);

    void markAsDelivered(RowId messageId);
    void markAsBroken(RowId messageId, BrokenMessageReason reason);
    void sync();
    void updateMessageContent(RowId messageId, const QString& newContent);

    // 【自定义修复】群消息持久判重：重启后仍有效，杜绝"登录/重连后上一条被重复投递"
    bool isConferenceMessageSeen(const ChatId& chatId, const ToxPk& sender, bool isAction,
                                 const QString& content, uint64_t contentTs);
    void markConferenceMessageSeen(const ChatId& chatId, const ToxPk& sender, bool isAction,
                                   const QString& content, uint64_t contentTs);

    // 【自定义修复】历史回传持久防抖：同一"末条时间戳"的补发请求只广播一次历史，重启后依然生效
    bool wasConferenceHistoryReplied(const ChatId& chatId, uint64_t lastTs, qint64 withinMs);
    void markConferenceHistoryReplied(const ChatId& chatId, uint64_t lastTs, qint64 atMs);

    // 同时核对身份、文字和原始时间，不能用相同文字猜测消息归属。
    bool hasConferenceMessage(const ChatId& chatId, const ToxPk& sender,
                              const QString& content, uint64_t timestamp);

    // 只接收本机协议接口取得的群内身份；按账号与群隔离，退群后仍保留历史归属。
    ToxPk resolveConferenceMessageSender(const ChatId& chatId, const ToxPk& sender,
                                         const ToxPk& account, const ToxPk& currentSelfKey);

signals:
    void fileInserted(RowId dbId, QByteArray fileId);
    void historyWriteFailed(const QString& stage, int primaryCode, int extendedCode,
                            const QString& reason);

private slots:
    void onFileInserted(RowId dbId, QByteArray fileId);

private:
    std::vector<RawDatabase::Query>
    generateNewFileTransferQueries(const ChatId& chatId, const ToxPk& sender, const QDateTime& time,
                                   const QString& dispName, const FileDbInsertionData& insertionData);
    bool historyAccessBlocked();
    static RawDatabase::Query generateFileFinished(RowId fileId, bool success, const QString& filePath,
                                                   const QByteArray& fileHash);

    std::shared_ptr<RawDatabase> db;


    struct FileInfo
    {
        bool finished = false;
        bool success = false;
        QString filePath;
        QByteArray fileHash;
        RowId fileId{-1};
    };

    // This needs to be a shared pointer to avoid callback lifetime issues
    QHash<QByteArray, FileInfo> fileInfos;
    QHash<QString, QSet<ToxPk>> conferenceSelfKeys;
    Settings& settings;
};
