/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2015-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "profile.h"
#include "settings.h"
#include "messageattachmentcleanup.h"
#include "src/model/voicemessagerecall.h"

#include "db/rawdatabase.h"
#include "db/upgrades/dbupgrader.h"
#include "src/core/chatid.h"
#include "src/core/toxpk.h"

#include <QDebug>
#include <QFile>
#include <QMetaObject>
#include <QPointer>

#include <cassert>
#include <limits>
#include <tox/tox.h>
#include <utility>

namespace {
MessageState getMessageState(bool isPending, bool isBroken)
{
    assert(!(isPending && isBroken));
    MessageState messageState;

    if (isPending) {
        messageState = MessageState::pending;
    } else if (isBroken) {
        messageState = MessageState::broken;
    } else {
        messageState = MessageState::complete;
    }
    return messageState;
}

void addAuthorIdSubQuery(QString& queryString, QVector<QByteArray>& boundParams, const ToxPk& authorPk)
{
    boundParams.append(authorPk.getByteArray());
    queryString += "(SELECT id FROM authors WHERE public_key = ?)";
}

void addChatIdSubQuery(QString& queryString, QVector<QByteArray>& boundParams, const ChatId& chatId)
{
    boundParams.append(chatId.getByteArray());
    queryString += "(SELECT id FROM chats WHERE uuid = ?)";
}

RawDatabase::Query generateEnsurePkInChats(const ChatId& id)
{
    return RawDatabase::Query{
        QStringLiteral( //
            "INSERT OR IGNORE INTO chats (uuid) "
            "VALUES (?)"),
        {id.getByteArray()},
    };
}

RawDatabase::Query generateEnsurePkInAuthors(const ToxPk& pk)
{
    return RawDatabase::Query{
        QStringLiteral( //
            "INSERT OR IGNORE INTO authors (public_key) "
            "VALUES (?)"),
        {pk.getByteArray()},
    };
}

RawDatabase::Query generateUpdateAlias(const ToxPk& pk, const QString& dispName)
{
    QVector<QByteArray> boundParams;
    QString queryString = QStringLiteral( //
        "INSERT OR IGNORE INTO aliases (owner, display_name) VALUES (");
    addAuthorIdSubQuery(queryString, boundParams, pk);
    queryString += ", ?);";
    boundParams += dispName.toUtf8();
    return RawDatabase::Query{queryString, boundParams};
}

RawDatabase::Query generateHistoryTableInsertion(char type, const QDateTime& time, const ChatId& chatId)
{
    QVector<QByteArray> boundParams;
    QString queryString = //
        QStringLiteral(   //
            "INSERT INTO history (message_type, timestamp, chat_id) "
            "VALUES ('%1', %2, ")
            .arg(type)
            .arg(time.toMSecsSinceEpoch());
    addChatIdSubQuery(queryString, boundParams, chatId);
    queryString += ");";
    return RawDatabase::Query{queryString, boundParams};
}

/**
 * @brief Generate query to insert new message in database
 * @param ChatId Chat ID to save.
 * @param message Message to save.
 * @param sender Sender to save.
 * @param time Time of message sending.
 * @param isDelivered True if message was already delivered.
 * @param dispName Name, which should be displayed.
 * @param insertIdCallback Function, called after query execution.
 */
std::vector<RawDatabase::Query>
generateNewTextMessageQueries(const ChatId& chatId, const QString& message, const ToxPk& sender,
                              const QDateTime& time, bool isDelivered, QString dispName,
                              const QString& replyToId, const QString& replyContent,
                              const QString& replySenderName,
                              std::function<void(RowId)> insertIdCallback)
{
    std::vector<RawDatabase::Query> queries;

    queries.emplace_back(generateEnsurePkInChats(chatId));
    queries.emplace_back(generateEnsurePkInAuthors(sender));
    queries.emplace_back(generateUpdateAlias(sender, dispName));
    queries.emplace_back(generateHistoryTableInsertion('T', time, chatId));

    QVector<QByteArray> boundParams;
    QString queryString = QStringLiteral( //
        "INSERT INTO text_messages (id, message_type, sender_alias, message, "
        "reply_to_id, reply_content, reply_sender_name) "
        "VALUES ( "
        "    last_insert_rowid(), "
        "    'T', "
        "    (SELECT id FROM aliases WHERE owner=");
    addAuthorIdSubQuery(queryString, boundParams, sender);
    queryString += " and display_name=?";
    boundParams += dispName.toUtf8();
    queryString += "), ?";
    boundParams += message.toUtf8();
    queryString += ", ?";
    boundParams += replyToId.toUtf8();
    queryString += ", ?";
    boundParams += replyContent.toUtf8();
    queryString += ", ?";
    boundParams += replySenderName.toUtf8();
    queryString += ");";
    queries.emplace_back(queryString, boundParams, insertIdCallback);

    if (!isDelivered) {
        queries.emplace_back(QStringLiteral( //
            "INSERT INTO faux_offline_pending (id) VALUES ("
            "    last_insert_rowid()"
            ");"));
    }

    return queries;
}

std::vector<RawDatabase::Query> generateNewSystemMessageQueries(const ChatId& chatId,
                                                                const SystemMessage& systemMessage,
                                                                const std::function<void(RowId)>& insertIdCallback)
{
    std::vector<RawDatabase::Query> queries;

    queries.emplace_back(generateEnsurePkInChats(chatId));
    queries.emplace_back(generateHistoryTableInsertion('S', systemMessage.timestamp, chatId));

    QVector<QByteArray> blobs;
    std::transform(systemMessage.args.begin(), systemMessage.args.end(), std::back_inserter(blobs),
                   [](const QString& s) { return s.toUtf8(); });

    queries.emplace_back( //
        QStringLiteral(   //
            "INSERT INTO system_messages (id, message_type, "
            "system_message_type, arg1, arg2, arg3, arg4)"
            "VALUES (last_insert_rowid(), 'S', %1, ?, ?, ?, ?)")
            .arg(static_cast<int>(systemMessage.messageType)),
        blobs, insertIdCallback);

    return queries;
}
} // namespace

/**
 * @class History
 * @brief Interacts with the profile database to save the chat history.
 *
 * @var QHash<QString, int64_t> History::peers
 * @brief Maps friend public keys to unique IDs by index.
 * Caches mappings to speed up message saving.
 */

FileDbInsertionData::FileDbInsertionData()
{
    static const int id = qRegisterMetaType<FileDbInsertionData>();
    (void)id;
}

/**
 * @brief Prepares the database to work with the history.
 * @param db This database will be prepared for use with the history.
 */
History::History(std::shared_ptr<RawDatabase> db_, Settings& settings_,
                 IMessageBoxManager& messageBoxManager)
    : db(std::move(db_))
    , settings(settings_)
{
    if (!isValid()) {
        qWarning() << "Database not open, init failed";
        return;
    }

    // foreign key support is not enabled by default, so needs to be enabled on every connection
    // support was added in sqlite 3.6.19, which is qTox's minimum supported version
    db->execNow("PRAGMA foreign_keys = ON;");

    const auto upgradeSucceeded = DbUpgrader::dbSchemaUpgrade(db, messageBoxManager);

    // dbSchemaUpgrade may have put us in an invalid state
    if (!upgradeSucceeded) {
        // An open database may still have an incompatible schema. Do not write
        // or run history cleanup against it until the migration succeeds.
        qWarning() << "History database schema upgrade failed; preserving database without writes";
        db.reset();
        return;
    }

    connect(this, &History::fileInserted, this, &History::onFileInserted);

    // 后台异步写库事务失败时投递回当前对象线程并发出信号，避免在数据库线程直接弹窗导致死锁。
    const QPointer<History> safeHistory(this);
    db->setAsyncWriteErrorCallback(
        [safeHistory](const QString& stage, int primaryCode, int extendedCode, const QString& reason) {
            if (!safeHistory) {
                return;
            }
            QMetaObject::invokeMethod(
                safeHistory,
                [safeHistory, stage, primaryCode, extendedCode, reason]() {
                    if (!safeHistory) {
                        return;
                    }
                    qWarning().nospace() << "[HistoryDiag] stage=async_write outcome=failed"
                        << " sql_stage=" << stage << " sqlite_primary=" << primaryCode
                        << " sqlite_extended=" << extendedCode << " reason=" << reason;
                    emit safeHistory->historyWriteFailed(stage, primaryCode, extendedCode, reason);
                },
                Qt::QueuedConnection);
        });

    db->execNow("CREATE TABLE IF NOT EXISTS conf_self_keys ("
                "host TEXT NOT NULL, account TEXT NOT NULL, peer BLOB NOT NULL,"
                "PRIMARY KEY (host, account, peer));");
    db->execNow(RawDatabase::Query{
        QStringLiteral("SELECT host, account, peer FROM conf_self_keys"),
        [this](const QVector<QVariant>& row) {
            if (row.size() == 3 && row[2].toByteArray().size() == ToxPk::size)
                conferenceSelfKeys[row[0].toString() + ':' + row[1].toString()]
                    .insert(ToxPk(row[2].toByteArray()));
        }});

    // 【自定义修复】群消息持久判重表：重启后仍有效，杜绝"登录/重连后上一条被再投递"
    db->execNow("CREATE TABLE IF NOT EXISTS conf_msg_seen ("
                "host TEXT NOT NULL,"
                "sender TEXT NOT NULL,"
                "body_hash TEXT NOT NULL,"
                "seen_ts INTEGER NOT NULL,"
                "PRIMARY KEY (host, sender, body_hash));");
    // 【自定义修复】历史回传持久防抖表：同一"末条时间戳"只广播一次历史，重启后依然生效
    db->execNow("CREATE TABLE IF NOT EXISTS conf_history_replied ("
                "host TEXT NOT NULL,"
                "last_ts INTEGER NOT NULL,"
                "replied_at INTEGER NOT NULL,"
                "PRIMARY KEY (host, last_ts));");
}

void History::sync()
{
    if (isValid()) {
        db->sync();
    }
}

ToxPk History::resolveConferenceMessageSender(const ChatId& chatId, const ToxPk& sender,
                                              const ToxPk& account,
                                              const ToxPk& currentSelfKey)
{
    if (account.isEmpty() || chatId.isEmpty()) return sender;
    const QString key = chatId.toString() + ':' + account.toString();
    auto& aliases = conferenceSelfKeys[key];
    if (!currentSelfKey.isEmpty() && !aliases.contains(currentSelfKey)) {
        aliases.insert(currentSelfKey);
        if (isValid() && !db->execNow(RawDatabase::Query{
                QStringLiteral("INSERT OR IGNORE INTO conf_self_keys VALUES (?1, ?2, ?3)"),
                QVector<QByteArray>{chatId.toString().toUtf8(), account.toString().toUtf8(),
                                    currentSelfKey.getByteArray()}})) {
            aliases.remove(currentSelfKey); // 保存失败时保留重试机会，当前身份仍能立即识别。
            qWarning() << "[GroupHistory] 保存本机群内身份失败";
        }
    }
    return !sender.isEmpty() && (sender == currentSelfKey || aliases.contains(sender))
        ? account : sender;
}

History::~History()
{
    if (!isValid()) {
        return;
    }

    // We could have execLater requests pending with a lambda attached,
    // so clear the pending transactions first
    db->sync();
    db->setAsyncWriteErrorCallback({});
}

/**
 * @brief Checks if the database was opened successfully
 * @return True if database if opened, false otherwise.
 */
bool History::isValid()
{
    return db && db->isOpen();
}

/**
 * @brief Checks if a chat has history
 * @param chatId
 * @return True if it does, false otherwise.
 */
bool History::historyExists(const ChatId& chatId)
{
    if (historyAccessBlocked()) {
        return false;
    }

    return !getMessagesForChat(chatId, 0, 1).empty();
}

/**
 * @brief Erases all the chat history from the database.
 */
void History::eraseHistory()
{
    if (!isValid()) {
        return;
    }

    db->execNow( //
        "DELETE FROM faux_offline_pending;"
        "DELETE FROM broken_messages;"
        "DELETE FROM text_messages;"
        "DELETE FROM file_transfers;"
        "DELETE FROM system_messages;"
        "DELETE FROM history;"
        "DELETE FROM chats;"
        "DELETE FROM aliases;"
        "DELETE FROM authors;"
        "VACUUM;");
}

/**
 * @brief Erases the chat history of one chat.
 * @param chatId Chat ID to erase.
 */
void History::removeChatHistory(const ChatId& chatId)
{
    if (!isValid()) {
        return;
    }

    std::vector<RawDatabase::Query> queries;
    QVector<QByteArray> boundParams;
    QString queryString = QStringLiteral( //
        "DELETE FROM faux_offline_pending "
        "WHERE faux_offline_pending.id IN ( "
        "    SELECT faux_offline_pending.id FROM faux_offline_pending "
        "    LEFT JOIN history ON faux_offline_pending.id = history.id "
        "    WHERE chat_id=");
    addChatIdSubQuery(queryString, boundParams, chatId);
    queryString += QStringLiteral(")");
    queries.emplace_back(queryString, boundParams);
    boundParams.clear();

    queryString = QStringLiteral( //
        "DELETE FROM broken_messages "
        "WHERE broken_messages.id IN ( "
        "    SELECT broken_messages.id FROM broken_messages "
        "    LEFT JOIN history ON broken_messages.id = history.id "
        "    WHERE chat_id=");
    addChatIdSubQuery(queryString, boundParams, chatId);
    queryString += QStringLiteral(")");
    queries.emplace_back(queryString, boundParams);
    boundParams.clear();

    queryString = QStringLiteral( //
        "DELETE FROM text_messages "
        "WHERE id IN ("
        "   SELECT id from history "
        "   WHERE message_type = 'T' AND chat_id=");
    addChatIdSubQuery(queryString, boundParams, chatId);
    queryString += QStringLiteral(")");
    queries.emplace_back(queryString, boundParams);
    boundParams.clear();

    queryString = QStringLiteral( //
        "DELETE FROM file_transfers "
        "WHERE id IN ( "
        "    SELECT id from history "
        "    WHERE message_type = 'F' AND chat_id=");
    addChatIdSubQuery(queryString, boundParams, chatId);
    queryString += QStringLiteral(")");
    queries.emplace_back(queryString, boundParams);
    boundParams.clear();

    queryString = QStringLiteral( //
        "DELETE FROM system_messages "
        "WHERE id IN ( "
        "   SELECT id from history "
        "   WHERE message_type = 'S' AND chat_id=");
    addChatIdSubQuery(queryString, boundParams, chatId);
    queryString += QStringLiteral(")");
    queries.emplace_back(queryString, boundParams);
    boundParams.clear();

    queryString = QStringLiteral("DELETE FROM history WHERE chat_id=");
    addChatIdSubQuery(queryString, boundParams, chatId);
    queries.emplace_back(queryString, boundParams);
    boundParams.clear();

    queryString = QStringLiteral("DELETE FROM chats WHERE id=");
    addChatIdSubQuery(queryString, boundParams, chatId);
    queries.emplace_back(queryString, boundParams);
    boundParams.clear();

    queries.emplace_back(QStringLiteral( //
        "DELETE FROM aliases WHERE id NOT IN ( "
        "   SELECT DISTINCT sender_alias FROM text_messages "
        "   UNION "
        "   SELECT DISTINCT sender_alias FROM file_transfers)"));

    queries.emplace_back(QStringLiteral( //
        "DELETE FROM authors WHERE id NOT IN ( "
        "   SELECT DISTINCT owner FROM aliases)"));

    if (!db->execNow(std::move(queries))) {
        qWarning() << "Failed to remove friend's history";
    } else {
        db->execNow(RawDatabase::Query{QStringLiteral("VACUUM")});
    }
}

/**
 * @brief 自动清理：删除 timestamp（毫秒时间戳）之前的全部消息/文件记录。
 * @param timestamp 时间戳（毫秒），早于该时刻的记录将被删除
 * @note 收到的文件（direction=RECEIVING）在删除记录的同时，若本地文件仍存在则一并从磁盘删除
 */
void History::removeMessagesOlderThan(qint64 timestamp)
{
    if (!isValid()) {
        return;
    }

    // Historical databases can contain second-based timestamps while current
    // writes use milliseconds. Comparing every row with a millisecond cutoff
    // makes every legacy message look ancient and wipes the full history.
    constexpr qint64 millisecondsTimestampFloor = 100000000000LL;
    if (timestamp <= millisecondsTimestampFloor) {
        qWarning() << "Refusing automatic cleanup with unsafe cutoff" << timestamp;
        return;
    }
    const qint64 secondsCutoff = timestamp / 1000;
    // RawDatabase binds QByteArray values as BLOBs. SQLite orders an INTEGER below a BLOB,
    // so a `timestamp < ?` predicate would match current messages as well. These values were
    // range-checked above and are internal integers, therefore insert them as numeric literals.
    const QString oldMessagePredicate = QStringLiteral(
        "((timestamp >= %1 AND timestamp < %2) OR "
        "(timestamp > 0 AND timestamp < %1 AND timestamp < %3))")
        .arg(millisecondsTimestampFloor)
        .arg(timestamp)
        .arg(secondsCutoff);

    // 先收集旧「收到文件」的本地路径（direction=1 即 RECEIVING），删除记录后清理磁盘文件
    std::vector<QString> filesToDelete;
    if (!db->execNow(RawDatabase::Query{
            QStringLiteral("SELECT file_path FROM file_transfers "
                           "WHERE direction = 1 AND id IN (SELECT id FROM history WHERE %1)")
                .arg(oldMessagePredicate),
            {}, [&](const QVector<QVariant>& row) {
                if (!row.isEmpty()) {
                    const QString path = QString::fromUtf8(row[0].toByteArray());
                    if (!path.isEmpty())
                        filesToDelete.push_back(path);
                }
            }})) {
        qWarning() << "Failed to collect old received files";
    }

    std::vector<RawDatabase::Query> queries;
    const auto makeDeleteQuery = [&](const QString& table) {
        queries.emplace_back(
            QStringLiteral("DELETE FROM %1 WHERE id IN (SELECT id FROM history WHERE %2)")
                .arg(table, oldMessagePredicate));
    };
    makeDeleteQuery(QStringLiteral("faux_offline_pending"));
    makeDeleteQuery(QStringLiteral("broken_messages"));
    makeDeleteQuery(QStringLiteral("text_messages"));
    makeDeleteQuery(QStringLiteral("file_transfers"));
    makeDeleteQuery(QStringLiteral("system_messages"));
    queries.emplace_back(QStringLiteral("DELETE FROM history WHERE %1").arg(oldMessagePredicate));

    queries.emplace_back(QStringLiteral(
        "DELETE FROM aliases WHERE id NOT IN ( "
        "   SELECT DISTINCT sender_alias FROM text_messages "
        "   UNION "
        "   SELECT DISTINCT sender_alias FROM file_transfers)"));
    queries.emplace_back(QStringLiteral(
        "DELETE FROM authors WHERE id NOT IN ( "
        "   SELECT DISTINCT owner FROM aliases)"));

    if (!db->execNow(std::move(queries))) {
        qWarning() << "Failed to remove old messages";
        return;
    }
    db->execNow(RawDatabase::Query{QStringLiteral("VACUUM")});

    for (const QString& path : filesToDelete) {
        if (!QFile::remove(path)) {
            qWarning() << "Failed to remove old received file:" << path;
        }
    }
}

/**
 * @brief 阅后即焚：按 RowId 精确删除若干条消息/文件记录（跨所有明细表）。
 * @param ids 要删除的 history 行 RowId 集合
 * @note 收到的文件（direction=RECEIVING）在删除记录的同时，若本地文件仍存在则一并从磁盘删除
 */
/* 【根治·清空后消息复活】按 chat_id 整会话清空消息，但保留 chats 行本身。
 *
 * 为什么不用既有接口：
 *   removeMessagesByRowIds —— 只能删"已知 RowId"的记录，而分页加载只把窗口内的
 *       消息映射成 RowId，窗口外的历史没有对应项，删不干净。
 *   deleteChat 里的 SQL      —— 连带 DELETE FROM chats，会让会话本身消失，
 *       远超"清空消息"的语义。
 *
 * 关联表的关联列是 id（不是 message_id），见 deleteChat 的既有写法；
 * 且必须把 params 传给 execNow，否则 SQL 里的 ? 无处绑定、直接 prepare 失败。
 *
 * 删除顺序：关联表先删（它们用子查询定位 history.id），history 最后删。
 * 返回实际删除的 history 记录数。
 */
int History::removeAllMessagesByChatId(const ChatId& chatId, const QStringList& memoryFiles,
                                      const QSet<QString>& preservedFiles)
{
    if (!isValid())
        return -1;

    QString clause;
    QVector<QByteArray> params;
    addChatIdSubQuery(clause, params, chatId);
    const QString target = QStringLiteral("id IN (SELECT id FROM history WHERE chat_id=") + clause + ')';
    QStringList candidates = memoryFiles;
    // 两个方向都收集：发送的截图、粘贴图片和语音同样保存在软件默认目录。
    const auto pick = QStringLiteral("SELECT file_path FROM file_transfers WHERE ") + target;
    if (!db->execNow(RawDatabase::Query{pick, params, [&](const QVector<QVariant>& row) {
            if (!row.isEmpty())
                candidates.append(QString::fromUtf8(row[0].toByteArray()));
        }}))
        return -1;

    // 先保护其他会话引用的实际文件；即使记录中有不同路径写法，也按真实路径核对。
    QSet<QString> protectedFiles = preservedFiles;
    const auto other = QStringLiteral("SELECT file_path FROM file_transfers WHERE NOT (") + target + ')';
    if (!db->execNow(RawDatabase::Query{other, params, [&](const QVector<QVariant>& row) {
            if (!row.isEmpty()) {
                const auto path = MessageAttachmentCleanup::normalizedPath(QString::fromUtf8(row[0].toByteArray()));
                if (!path.isEmpty())
                    protectedFiles.insert(path);
            }
        }}))
        return -1;

    int removed = 0;
    if (!db->execNow(RawDatabase::Query{QStringLiteral("SELECT COUNT(*) FROM history WHERE chat_id=") + clause,
            params, [&](const QVector<QVariant>& row) {
                if (!row.isEmpty())
                    removed = row[0].toInt();
            }}))
        return -1;

    std::vector<RawDatabase::Query> queries;
    for (const auto& table : {"faux_offline_pending", "broken_messages", "text_messages", "file_transfers", "system_messages"})
        queries.emplace_back(QStringLiteral("DELETE FROM %1 WHERE ").arg(QString::fromLatin1(table)) + target, params);
    queries.emplace_back(QStringLiteral("DELETE FROM history WHERE chat_id=") + clause, params);
    if (!db->execNow(std::move(queries))) {
        qWarning() << "清空会话失败，未删除任何附件";
        return -1;
    }

    MessageAttachmentCleanup::removeFiles(candidates, MessageAttachmentCleanup::defaultRoots(settings),
        MessageAttachmentCleanup::customDirectories(settings, chatId), protectedFiles);
    return removed;
}

void History::removeMessagesByRowIds(const QSet<RowId>& ids)
{
    if (!isValid() || ids.isEmpty()) {
        return;
    }

    QStringList idList;
    for (const RowId& id : ids) {
        idList.append(QString::number(id.get()));
    }
    const QString idClause = QStringLiteral("id IN (%1)").arg(idList.join(QStringLiteral(",")));

    // 收集这些记录中「收到文件」的本地路径（direction=1 即 RECEIVING），删除记录后清理磁盘文件
    QStringList filesToDelete, customDirectories;
    const QString pickReceivedFiles = QStringLiteral(
        "SELECT f.file_path, c.uuid FROM file_transfers f JOIN history h ON h.id=f.id "
        "JOIN chats c ON c.id=h.chat_id "
        "WHERE (f.direction = 1 OR lower(f.file_name) LIKE '%.opus') AND f.") + idClause;
    if (!db->execNow(RawDatabase::Query{pickReceivedFiles, [&](const QVector<QVariant>& row) {
                        if (!row.isEmpty()) {
                            const QString path = QString::fromUtf8(row[0].toByteArray());
                            if (!path.isEmpty()) filesToDelete.append(path);
                            if (row[1].toByteArray().size() == ToxPk::size)
                                customDirectories.append(MessageAttachmentCleanup::customDirectories(
                                    settings, ToxPk(row[1].toByteArray())));
                        }
                    }})) {
        qWarning() << "Failed to collect received files for disappearing messages";
    }

    std::vector<RawDatabase::Query> queries;
    const auto makeDeleteQuery = [&](const QString& table) {
        queries.emplace_back(QStringLiteral("DELETE FROM %1 WHERE %2").arg(table, idClause));
    };
    makeDeleteQuery(QStringLiteral("faux_offline_pending"));
    makeDeleteQuery(QStringLiteral("broken_messages"));
    makeDeleteQuery(QStringLiteral("text_messages"));
    makeDeleteQuery(QStringLiteral("file_transfers"));
    makeDeleteQuery(QStringLiteral("system_messages"));
    queries.emplace_back(QStringLiteral("DELETE FROM history WHERE %1").arg(idClause));

    queries.emplace_back(QStringLiteral(
        "DELETE FROM aliases WHERE id NOT IN ( "
        "   SELECT DISTINCT sender_alias FROM text_messages "
        "   UNION "
        "   SELECT DISTINCT sender_alias FROM file_transfers)"));
    queries.emplace_back(QStringLiteral(
        "DELETE FROM authors WHERE id NOT IN ( "
        "   SELECT DISTINCT owner FROM aliases)"));

    if (db->execNow(std::move(queries))) {
        // Preserve any attachment still referenced by another message.
        QSet<QString> protectedFiles;
        db->execNow(RawDatabase::Query{QStringLiteral("SELECT file_path FROM file_transfers"),
            [&](const QVector<QVariant>& row) {
                protectedFiles.insert(MessageAttachmentCleanup::normalizedPath(
                    QString::fromUtf8(row[0].toByteArray())));
            }});
        QStringList voices, others;
        for (const auto& path : filesToDelete)
            (path.endsWith(QStringLiteral(".opus"), Qt::CaseInsensitive) ? voices : others).append(path);
        MessageAttachmentCleanup::removeFiles(others,
            MessageAttachmentCleanup::defaultRoots(settings), customDirectories, protectedFiles);
        MessageAttachmentCleanup::removeFiles(voices,
            MessageAttachmentCleanup::voiceRoots(settings), customDirectories, protectedFiles);
    }
}

void History::removeVoiceMessage(const ChatId& chatId, const ToxPk& sender, const QString& messageId)
{
    if (!isValid() || sender.isEmpty()) return;
    QSet<RowId> ids;
    db->execNow(RawDatabase::Query{QStringLiteral(
        "SELECT f.id, f.file_restart_id, f.file_name FROM file_transfers f "
        "JOIN history h ON h.id=f.id JOIN chats c ON c.id=h.chat_id "
        "JOIN aliases a ON a.id=f.sender_alias JOIN authors p ON p.id=a.owner "
        "WHERE c.uuid=? AND p.public_key=? AND lower(f.file_name) LIKE '%.opus'"),
        {chatId.getByteArray(), sender.getByteArray()}, [&](const QVector<QVariant>& row) {
            ToxFile file;
            file.resumeFileId = row[1].toByteArray();
            file.fileName = QString::fromUtf8(row[2].toByteArray());
            if (VoiceMessageRecall::id(file) == messageId) ids.insert(RowId{row[0].toLongLong()});
        }});
    removeMessagesByRowIds(ids);
}

bool History::isAttachmentReferenced(const QString& path)
{
    if (!isValid()) return true;
    const auto normalized = MessageAttachmentCleanup::normalizedPath(path);
    bool referenced = false;
    const bool ok = db->execNow(RawDatabase::Query{QStringLiteral("SELECT file_path FROM file_transfers"),
        [&](const QVector<QVariant>& row) {
            if (MessageAttachmentCleanup::normalizedPath(QString::fromUtf8(row[0].toByteArray())) == normalized)
                referenced = true;
        }});
    return !ok || referenced;
}

void History::onFileInserted(RowId dbId, QByteArray fileId)
{
    auto& fileInfo = fileInfos[fileId];
    if (fileInfo.finished) {
        db->execLater(
            generateFileFinished(dbId, fileInfo.success, fileInfo.filePath, fileInfo.fileHash));
        fileInfos.remove(fileId);
    } else {
        fileInfo.finished = false;
        fileInfo.fileId = dbId;
    }
}

std::vector<RawDatabase::Query>
History::generateNewFileTransferQueries(const ChatId& chatId, const ToxPk& sender,
                                        const QDateTime& time, const QString& dispName,
                                        const FileDbInsertionData& insertionData)
{
    std::vector<RawDatabase::Query> queries;

    queries.emplace_back(generateEnsurePkInChats(chatId));
    queries.emplace_back(generateEnsurePkInAuthors(sender));
    queries.emplace_back(generateUpdateAlias(sender, dispName));
    queries.emplace_back(generateHistoryTableInsertion('F', time, chatId));

    const std::weak_ptr<History> weakThis = shared_from_this();
    auto fileId = insertionData.fileId;

    QString queryString;
    queryString += QStringLiteral( //
        "INSERT INTO file_transfers "
        "    (id, message_type, sender_alias, "
        "    file_restart_id, file_name, file_path, "
        "    file_hash, file_size, direction, file_state) "
        "VALUES ( "
        "    last_insert_rowid(), "
        "    'F', "
        "    (SELECT id FROM aliases WHERE owner=");
    QVector<QByteArray> boundParams;
    addAuthorIdSubQuery(queryString, boundParams, sender);
    queryString += " AND display_name=?";
    boundParams += dispName.toUtf8();
    queryString += "), ?";
    boundParams += insertionData.fileId;
    queryString += ", ?";
    boundParams += insertionData.fileName.toUtf8();
    queryString += ", ?";
    boundParams += insertionData.filePath.toUtf8();
    queryString += ", ?";
    boundParams += QByteArray();
    queryString += QStringLiteral(", %1, %2, %3);")
                       .arg(insertionData.size)
                       .arg(insertionData.direction)
                       .arg(ToxFile::CANCELED);
    queries.emplace_back(queryString, boundParams, [weakThis, fileId](RowId id) {
        auto pThis = weakThis.lock();
        if (pThis)
            emit pThis->fileInserted(id, fileId);
    });
    return queries;
}

RawDatabase::Query History::generateFileFinished(RowId id, bool success, const QString& filePath,
                                                 const QByteArray& fileHash)
{
    auto file_state = success ? ToxFile::FINISHED : ToxFile::CANCELED;
    if (filePath.length() != 0) {
        return RawDatabase::Query{
            QStringLiteral( //
                "UPDATE file_transfers "
                "SET file_state = %1, file_path = ?, file_hash = ?"
                "WHERE id = %2")
                .arg(file_state)
                .arg(id.get()),
            QVector<QByteArray>{filePath.toUtf8(), fileHash},
        };
    }
    return RawDatabase::Query{
        QStringLiteral( //
            "UPDATE file_transfers "
            "SET file_state = %1 "
            "WHERE id = %2")
            .arg(file_state)
            .arg(id.get()),
    };
}

void History::addNewFileMessage(const ChatId& chatId, const QByteArray& fileId,
                                const QString& fileName, const QString& filePath, int64_t size,
                                const ToxPk& sender, const QDateTime& time, const QString& dispName)
{
    if (historyAccessBlocked()) {
        return;
    }

    // This is an incredibly far from an optimal way of implementing this,
    // but given the frequency that people are going to be initiating a file
    // transfer we can probably live with it.

    // Since both inserting an alias for a user and inserting a file transfer
    // will generate new ids, there is no good way to inject both new ids into the
    // history query without refactoring our RawDatabase::Query and processor loops.

    // What we will do instead is chain callbacks to try to get reasonable behavior.
    // We can call the generateNewMessageQueries() fn to insert a message with an empty
    // message in it, and get the id with the callback. Once we have the id we can amend
    // the data to have our newly inserted file_id as well

    ToxFile::FileDirection direction;
    if (sender == chatId) {
        direction = ToxFile::RECEIVING;
    } else {
        direction = ToxFile::SENDING;
    }

    const std::weak_ptr<History> weakThis = shared_from_this();
    FileDbInsertionData insertionData;
    insertionData.fileId = fileId;
    insertionData.fileName = fileName;
    insertionData.filePath = filePath;
    insertionData.size = size;
    insertionData.direction = direction;

    db->execLater(generateNewFileTransferQueries(chatId, sender, time, dispName, insertionData));
}

void History::addNewSystemMessage(const ChatId& chatId, const SystemMessage& systemMessage,
                                  const std::function<void(RowId)>& insertIdCallback)
{
    if (historyAccessBlocked())
        return;

    db->execLater(generateNewSystemMessageQueries(chatId, systemMessage, insertIdCallback));
}

/**
 * @brief Saves a chat message in the database.
 * @param chatId Chat ID to save.
 * @param message Message to save.
 * @param sender Sender to save.
 * @param time Time of message sending.
 * @param isDelivered True if message was already delivered.
 * @param dispName Name, which should be displayed.
 * @param insertIdCallback Function, called after query execution.
 */
void History::addNewMessage(const ChatId& chatId, const QString& message, const ToxPk& sender,
                            const QDateTime& time, bool isDelivered, QString dispName,
                            const QString& replyToId, const QString& replyContent,
                            const QString& replySenderName,
                            const std::function<void(RowId)>& insertIdCallback)
{
    if (historyAccessBlocked()) {
        return;
    }

    db->execLater(generateNewTextMessageQueries(chatId, message, sender, time, isDelivered, dispName,
                                                replyToId, replyContent, replySenderName,
                                                insertIdCallback));
}

void History::setFileFinished(const QByteArray& fileId, bool success, const QString& filePath,
                              const QByteArray& fileHash)
{
    if (historyAccessBlocked()) {
        return;
    }

    auto& fileInfo = fileInfos[fileId];
    if (fileInfo.fileId.get() == -1) {
        fileInfo.finished = true;
        fileInfo.success = success;
        fileInfo.filePath = filePath;
        fileInfo.fileHash = fileHash;
        // 【修复】完成事件先于插入回调到达时，标记必须留在 map 里由 onFileInserted
        // 消费后清理（原实现在此无条件 remove，会丢掉完成状态，行永远停在未完成）
    } else {
        db->execLater(generateFileFinished(fileInfo.fileId, success, filePath, fileHash));
        fileInfos.remove(fileId);
    }
}

size_t History::getNumMessagesForChat(const ChatId& chatId)
{
    if (historyAccessBlocked()) {
        return 0;
    }

    return getNumMessagesForChatBeforeDate(chatId, QDateTime());
}

size_t History::getNumMessagesForChatBeforeDate(const ChatId& chatId, const QDateTime& date)
{
    if (historyAccessBlocked()) {
        return 0;
    }

    QString queryText = QStringLiteral( //
        "SELECT COUNT(history.id) "
        "FROM history "
        "JOIN chats ON chat_id = chats.id "
        "WHERE chats.uuid = ?");

    if (date.isNull()) {
        queryText += ";";
    } else {
        queryText += QString(" AND timestamp < %1;").arg(date.toMSecsSinceEpoch());
    }

    size_t numMessages = 0;
    auto rowCallback = [&numMessages](const QVector<QVariant>& row) {
        numMessages = row[0].toLongLong();
    };

    db->execNow({queryText, {chatId.getByteArray()}, rowCallback});

    return numMessages;
}

QList<History::HistMessage> History::getMessagesForChat(const ChatId& chatId, size_t firstIdx,
                                                        size_t lastIdx)
{
    if (historyAccessBlocked()) {
        return {};
    }

    QList<HistMessage> messages;

    auto rowCallback = [this, &chatId, &messages](const QVector<QVariant>& row) {
        // If the select statement is changed please update these constants
        constexpr auto messageOffset = 5;
        constexpr auto fileOffset = 6;
        constexpr auto senderOffset = 12;
        constexpr auto systemOffset = 14;

        auto it = row.begin();

        const auto id = RowId{(*it++).toLongLong()};
        const auto messageType = (*it++).toString();
        const auto timestamp = QDateTime::fromMSecsSinceEpoch((*it++).toLongLong());
        const auto isPending = !(*it++).isNull();
        const auto isBroken = !(*it++).isNull();
        const auto messageState = getMessageState(isPending, isBroken);

        // Intentionally arrange query so message types are at the end so we don't have to think
        // about the iterator jumping around after handling the different types.
        assert(messageType.size() == 1);
        switch (messageType[0].toLatin1()) {
        case 'T': {
            it = std::next(row.begin(), messageOffset);
            assert(!it->isNull());
            const auto messageContent = (*it++).toString();
            it = std::next(row.begin(), senderOffset);

            /* 【崩溃修复】发送者公钥必须先验长度再建对象。
             *
             * 现场调用栈（来自用户日志，已解析到函数）：
             *     ToxPk::ToxPk(QByteArray)
             *     History::getMessagesForChat(...)
             *     RawDatabaseImpl::compileAndExecute(...)
             *     RawDatabaseImpl::process()
             * 启动加载历史时连续 34 次构造出长度为 0 的公钥，随后程序崩溃。
             *
             * 原因：库中存在发送者公钥为空的记录，这里直接拿去构造 ToxPk，
             * 得到一个"空公钥"对象；后续拿它去查好友、比对、存映射，
             * 走到某处解引用就崩了。
             *
             * 现在先校验长度：不合格就跳过这条记录并告警。
             * 无发送者的消息无法归属任何人，本来也不该显示，
             * 直接丢弃比带一个空公钥往下传安全得多。 */
            const QByteArray senderRaw = (*it++).toByteArray();
            if (senderRaw.size() != ToxPk::size) {
                static thread_local int badSenderBudget = 5;
                if (badSenderBudget > 0) {
                    --badSenderBudget;
                    qDebug() << "[History] 跳过发送者公钥无效的消息: id=" << row[0].toLongLong()
                               << " 长度=" << senderRaw.size() << " 应为" << ToxPk::size;
                }
                break;
            }
            const auto senderKey = ToxPk{senderRaw};
            const auto senderName = QString::fromUtf8((*it++).toByteArray().replace('\0', ""));
            const auto replyToId = QString::fromUtf8(row[19].toByteArray().replace('\0', ""));
            const auto replyContent = QString::fromUtf8(row[20].toByteArray().replace('\0', ""));
            const auto replySenderName = QString::fromUtf8(row[21].toByteArray().replace('\0', ""));
            messages += HistMessage(id, messageState, timestamp, chatId.clone(), senderName,
                                    senderKey, messageContent, replyToId, replyContent,
                                    replySenderName);
            break;
        }
        case 'F': {
            it = std::next(row.begin(), fileOffset);
            assert(!it->isNull());
            const auto fileKind = TOX_FILE_KIND_DATA;
            const auto resumeFileId = (*it++).toByteArray();
            const auto fileName = (*it++).toString();
            const auto filePath = (*it++).toString();
            const auto filesize = (*it++).toLongLong();
            const auto direction = static_cast<ToxFile::FileDirection>((*it++).toLongLong());
            const auto status = static_cast<ToxFile::FileStatus>((*it++).toLongLong());

            ToxFile file(0, 0, fileName, filePath, filesize, direction);
            file.fileKind = fileKind;
            file.resumeFileId = resumeFileId;
            file.status = status;

            // 【修复】未完成的文件行在加载时登记 RowId：应用重启后，续传完成事件
            // 按 resumeFileId 回写时才能找到这一行，避免传输成功后行永远停在未完成状态
            if (!resumeFileId.isEmpty() && status != ToxFile::FINISHED) {
                auto& info = fileInfos[resumeFileId];
                if (info.fileId.get() == -1) {
                    info.fileId = id;
                }
            }

            it = std::next(row.begin(), senderOffset);
            const auto senderKey = ToxPk{(*it++).toByteArray()};
            const auto senderName = QString::fromUtf8((*it++).toByteArray().replace('\0', ""));
            messages +=
                HistMessage(id, messageState, timestamp, chatId.clone(), senderName, senderKey, file);
            break;
        }
        default:
        case 'S':
            it = std::next(row.begin(), systemOffset);
            assert(!it->isNull());
            SystemMessage systemMessage;
            systemMessage.messageType = static_cast<SystemMessageType>((*it++).toLongLong());
            systemMessage.timestamp = timestamp;

            auto argEnd = std::next(it, systemMessage.args.size());
            std::transform(it, argEnd, systemMessage.args.begin(), [](const QVariant& arg) {
                return QString::fromUtf8(arg.toByteArray().replace('\0', ""));
            });
            it = argEnd;

            messages += HistMessage(id, timestamp, chatId.clone(), systemMessage);
            break;
        }
    };

    // Don't forget to update the rowCallback if you change the selected columns!
    QString queryString = QStringLiteral( //
        "SELECT\n"
        "    history.id,\n"
        "    history.message_type,\n"
        "    history.timestamp,\n"
        "    faux_offline_pending.id,\n"
        "    broken_messages.id,\n"
        "    text_messages.message,\n"
        "    file_transfers.file_restart_id,\n"
        "    file_transfers.file_name,\n"
        "    file_transfers.file_path,\n"
        "    file_transfers.file_size,\n"
        "    file_transfers.direction,\n"
        "    file_transfers.file_state,\n"
        "    authors.public_key as sender_key,\n"
        "    aliases.display_name,\n"
        "    system_messages.system_message_type,\n"
        "    system_messages.arg1,\n"
        "    system_messages.arg2,\n"
        "    system_messages.arg3,\n"
        "    system_messages.arg4,\n"
        "    text_messages.reply_to_id,\n"
        "    text_messages.reply_content,\n"
        "    text_messages.reply_sender_name\n"
        "FROM history "
        "LEFT JOIN text_messages ON history.id = text_messages.id "
        "LEFT JOIN file_transfers ON history.id = file_transfers.id "
        "LEFT JOIN system_messages ON system_messages.id == history.id "
        "LEFT JOIN aliases ON text_messages.sender_alias = aliases.id OR "
        "file_transfers.sender_alias = aliases.id "
        "LEFT JOIN authors ON aliases.owner = authors.id "
        "LEFT JOIN faux_offline_pending ON faux_offline_pending.id = history.id "
        "LEFT JOIN broken_messages ON broken_messages.id = history.id "
        "WHERE history.chat_id = ");
    QVector<QByteArray> boundParams;
    addChatIdSubQuery(queryString, boundParams, chatId);
    queryString += QStringLiteral(" LIMIT %1 OFFSET %2;").arg(lastIdx - firstIdx).arg(firstIdx);
    const bool readSucceeded = db->execNow({queryString, boundParams, rowCallback});
    if (!readSucceeded) {
        qWarning() << "[HistoryDiag] stage=read outcome=failed requested=" << (lastIdx - firstIdx)
                   << "returned=" << messages.size();
    } else if (lastIdx > firstIdx && messages.isEmpty()) {
        qInfo() << "[HistoryDiag] stage=read outcome=empty requested=" << (lastIdx - firstIdx);
    }

    return messages;
}

QList<History::HistMessage> History::getUndeliveredMessagesForChat(const ChatId& chatId)
{
    if (historyAccessBlocked()) {
        return {};
    }

    QList<History::HistMessage> ret;
    auto rowCallback = [&chatId, &ret](const QVector<QVariant>& row) {
        auto it = row.begin();
        // dispName and message could have null bytes, QString::fromUtf8
        // truncates on null bytes so we strip them
        auto id = RowId{(*it++).toLongLong()};
        auto timestamp = QDateTime::fromMSecsSinceEpoch((*it++).toLongLong());
        auto isPending = !(*it++).isNull();
        auto isBroken = !(*it++).isNull();
        auto messageContent = (*it++).toString();
        /* 【崩溃修复】同上：先验长度，空公钥一律跳过。 */
        const QByteArray senderRaw = (*it++).toByteArray();
        if (senderRaw.size() != ToxPk::size) {
            qDebug() << "[History] 跳过发送者公钥无效的记录";
            return;
        }
        auto senderKey = ToxPk{senderRaw};
        auto displayName = QString::fromUtf8((*it++).toByteArray().replace('\0', ""));

        const MessageState messageState = getMessageState(isPending, isBroken);

        ret +=
            {id, messageState, timestamp, chatId.clone(), displayName, senderKey, messageContent};
    };

    QString queryString = QStringLiteral( //
        "SELECT\n"
        "    history.id,\n"
        "    history.timestamp,\n"
        "    faux_offline_pending.id,\n"
        "    broken_messages.id,\n"
        "    text_messages.message,\n"
        "    authors.public_key as sender_key,\n"
        "    aliases.display_name\n"
        "FROM history "
        "JOIN text_messages ON history.id = text_messages.id "
        "JOIN aliases ON text_messages.sender_alias = aliases.id "
        "JOIN authors ON aliases.owner = authors.id "
        "JOIN faux_offline_pending ON faux_offline_pending.id = history.id "
        "LEFT JOIN broken_messages ON broken_messages.id = history.id "
        "WHERE history.chat_id = ");
    QVector<QByteArray> boundParams;
    addChatIdSubQuery(queryString, boundParams, chatId);
    queryString += QStringLiteral(" AND history.message_type = 'T';");
    db->execNow({queryString, boundParams, rowCallback});

    return ret;
}

/* === 群消息持久判重（重启后仍有效） === */
// 稳定哈希：键 = (类型,内容)。用 MD5 全量文本哈希，跨进程一致（不依赖 qHash 随机种子）。
static QString conferenceSeenHash(bool isAction, const QString& content)
{
    const QString raw = QStringLiteral("%1%2").arg(
        QString(isAction ? QLatin1String("a") : QLatin1String("n")), content);
    return QString::fromLatin1(
        QCryptographicHash::hash(raw.toUtf8(), QCryptographicHash::Md5).toHex().left(24));
}

bool History::isConferenceMessageSeen(const ChatId& chatId, const ToxPk& sender, bool isAction,
                                      const QString& content, uint64_t contentTs)
{
    if (!isValid()) {
        return false;
    }
    const QString hash = conferenceSeenHash(isAction, content);
    uint64_t seenTs = 0;
    auto cb = [&seenTs](const QVector<QVariant>& row) {
        seenTs = row.isEmpty() ? 0 : row[0].toULongLong();
    };
    db->execNow(RawDatabase::Query{
        QStringLiteral(
            "SELECT seen_ts FROM conf_msg_seen WHERE host=?1 AND sender=?2 AND body_hash=?3"),
        QVector<QByteArray>{chatId.toString().toUtf8(), sender.toString().toUtf8(), hash.toUtf8()},
        cb});
    if (seenTs > 0 && contentTs <= seenTs) {
        return true;  // 已见过更晚/同刻的同内容消息 → 重复投递，丢弃
    }
    return false;
}

void History::markConferenceMessageSeen(const ChatId& chatId, const ToxPk& sender, bool isAction,
                                        const QString& content, uint64_t contentTs)
{
    if (!isValid()) {
        return;
    }
    const QString hash = conferenceSeenHash(isAction, content);
    db->execLater(RawDatabase::Query{
        QStringLiteral(
            "INSERT INTO conf_msg_seen (host, sender, body_hash, seen_ts) "
            "VALUES (?1, ?2, ?3, ?4) "
            "ON CONFLICT (host, sender, body_hash) "
            "DO UPDATE SET seen_ts = MAX(seen_ts, excluded.seen_ts);"),
        QVector<QByteArray>{chatId.toString().toUtf8(), sender.toString().toUtf8(), hash.toUtf8(),
                            QString::number(contentTs).toUtf8()}});
}

bool History::wasConferenceHistoryReplied(const ChatId& chatId, uint64_t lastTs, qint64 withinMs)
{
    if (!isValid()) {
        return false;
    }
    qint64 repliedAt = 0;
    auto cb = [&repliedAt](const QVector<QVariant>& row) {
        repliedAt = row.isEmpty() ? 0 : row[0].toLongLong();
    };
    db->execNow(RawDatabase::Query{
        QStringLiteral("SELECT replied_at FROM conf_history_replied WHERE host=?1 AND last_ts=?2"),
        QVector<QByteArray>{chatId.toString().toUtf8(), QString::number(lastTs).toUtf8()}, cb});
    if (repliedAt > 0) {
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        if (nowMs - repliedAt < withinMs) {
            return true;  // 窗口内已广播过该末条历史，不再重复广播
        }
    }
    return false;
}

void History::markConferenceHistoryReplied(const ChatId& chatId, uint64_t lastTs, qint64 atMs)
{
    if (!isValid()) {
        return;
    }
    db->execLater(RawDatabase::Query{
        QStringLiteral("INSERT INTO conf_history_replied (host, last_ts, replied_at) "
                       "VALUES (?1, ?2, ?3) "
                       "ON CONFLICT (host, last_ts) "
                       "DO UPDATE SET replied_at = excluded.replied_at;"),
        QVector<QByteArray>{chatId.toString().toUtf8(), QString::number(lastTs).toUtf8(),
                            QString::number(atMs).toUtf8()}});
}

bool History::hasConferenceMessage(const ChatId& chatId, const ToxPk& sender,
                                    const QString& content, uint64_t timestamp)
{
    if (!isValid() || sender.isEmpty()
        || timestamp >= uint64_t(std::numeric_limits<qint64>::max() / 1000)) return false;
    bool found = false;
    db->execNow(RawDatabase::Query{
        QStringLiteral(
            "SELECT 1 FROM history h "
            "JOIN chats c ON h.chat_id = c.id "
            "JOIN text_messages t ON t.id = h.id "
            "JOIN aliases a ON t.sender_alias = a.id "
            "JOIN authors p ON a.owner = p.id "
            "WHERE c.uuid = ?1 AND t.message = ?2 AND p.public_key = ?3 "
            "AND h.timestamp >= CAST(?4 AS INTEGER) "
            "AND h.timestamp < CAST(?5 AS INTEGER) LIMIT 1"),
        QVector<QByteArray>{chatId.getByteArray(), content.toUtf8(), sender.getByteArray(),
                            QByteArray::number(qulonglong(timestamp) * 1000),
                            QByteArray::number(qulonglong(timestamp + 1) * 1000)},
        [&found](const QVector<QVariant>&) { found = true; }});
    return found;
}

/**
 * @brief Search phrase in chat messages
 * @param chatId Chat ID
 * @param from a date message where need to start a search
 * @param phrase what need to find
 * @param parameter for search
 * @return date of the message where the phrase was found
 */
QDateTime History::getDateWhereFindPhrase(const ChatId& chatId, const QDateTime& from,
                                          QString phrase, const ParameterSearch& parameter)
{
    if (historyAccessBlocked()) {
        return {};
    }

    QDateTime result;
    auto rowCallback = [&result](const QVector<QVariant>& row) {
        result = QDateTime::fromMSecsSinceEpoch(row[0].toLongLong());
    };

    phrase.replace("'", "''");

    QString message;

    switch (parameter.filter) {
    case FilterSearch::Register:
        message = QStringLiteral("text_messages.message LIKE '%%1%'").arg(phrase);
        break;
    case FilterSearch::WordsOnly:
        message = QStringLiteral("text_messages.message REGEXP '%1'")
                      .arg(SearchExtraFunctions::generateFilterWordsOnly(phrase).toLower());
        break;
    case FilterSearch::RegisterAndWordsOnly:
        message = QStringLiteral("REGEXPSENSITIVE(text_messages.message, '%1')")
                      .arg(SearchExtraFunctions::generateFilterWordsOnly(phrase));
        break;
    case FilterSearch::Regular:
        message = QStringLiteral("text_messages.message REGEXP '%1'").arg(phrase);
        break;
    case FilterSearch::RegisterAndRegular:
        message = QStringLiteral("REGEXPSENSITIVE(text_messages.message '%1')").arg(phrase);
        break;
    default:
        message = QStringLiteral("LOWER(text_messages.message) LIKE '%%1%'").arg(phrase.toLower());
        break;
    }

    QDateTime date = from;

    if (!date.isValid()) {
        date = QDateTime::currentDateTime();
    }

    if (parameter.period == PeriodSearch::AfterDate || parameter.period == PeriodSearch::BeforeDate) {

        date = parameter.date.startOfDay();
    }

    QString period;
    switch (parameter.period) {
    case PeriodSearch::WithTheFirst:
        period = QStringLiteral("ORDER BY timestamp ASC LIMIT 1;");
        break;
    case PeriodSearch::AfterDate:
        period = QStringLiteral("AND timestamp > '%1' ORDER BY timestamp ASC LIMIT 1;")
                     .arg(date.toMSecsSinceEpoch());
        break;
    case PeriodSearch::BeforeDate:
        period = QStringLiteral("AND timestamp < '%1' ORDER BY timestamp DESC LIMIT 1;")
                     .arg(date.toMSecsSinceEpoch());
        break;
    default:
        period = QStringLiteral("AND timestamp < '%1' ORDER BY timestamp DESC LIMIT 1;")
                     .arg(date.toMSecsSinceEpoch());
        break;
    }

    db->execNow(RawDatabase::Query( //
        QStringLiteral(             //
            "SELECT timestamp "
            "FROM history "
            "JOIN chats ON chat_id = chats.id "
            "JOIN text_messages ON history.id = text_messages.id "
            "WHERE chats.uuid = ? "
            "AND %1 "
            "%2")
            .arg(message)
            .arg(period),
        {chatId.getByteArray()}, rowCallback));

    return result;
}

/**
 * @brief Gets date boundaries in conversation with friendPk. History doesn't model conversation indexes,
 * but we can count messages between us and friendPk to effectively give us an index. This function
 * returns how many messages have happened between us <-> friendPk each time the date changes
 * @param[in] chatId ChatId of conversation to retrieve
 * @param[in] from Start date to look from
 * @param[in] maxNum Maximum number of date boundaries to retrieve
 * @note This API may seem a little strange, why not use QDate from and QDate to? The intent is to
 * have an API that can be used to get the first item after a date (for search) and to get a list
 * of date changes (for loadHistory). We could write two separate queries but the query is fairly
 * intricate compared to our other ones so reducing duplication of it is preferable.
 */
/**
 * @brief 全库搜索：按内容检索整段历史，返回命中的 RowId
 *
 * 分页加载后内存里只有当前窗口，但用户搜索期望"搜整段历史"，所以在数据库层
 * 直接检索。返回 RowId 而非 ChatLogIdx —— 数据库不存 idx，
 * 调用方需要经 chatLogIdxToRowId 反查（见 ChatHistory）。
 *
 * @note SQL 构造与 getDateWhereFindPhrase() 同源（同一套 FilterSearch 分支），
 *       但额外带上发送者过滤与 offset 分页。
 */
QList<RowId> History::searchMessageRowIds(const ChatId& chatId, const QString& phrase,
                                          const ParameterSearch& parameter, size_t limit)
{
    QList<RowId> result;
    if (historyAccessBlocked()) {
        return result;
    }

    QString escapedPhrase = phrase;
    escapedPhrase.replace("'", "''");

    /* 与 getDateWhereFindPhrase 同款的过滤条件分支，保持两处搜索行为一致 */
    QString messageCond;
    switch (parameter.filter) {
    case FilterSearch::Register:
        messageCond = QStringLiteral("text_messages.message LIKE '%%1%'").arg(escapedPhrase);
        break;
    case FilterSearch::WordsOnly:
        messageCond = QStringLiteral("text_messages.message REGEXP '%1'")
                          .arg(SearchExtraFunctions::generateFilterWordsOnly(escapedPhrase).toLower());
        break;
    case FilterSearch::RegisterAndWordsOnly:
        messageCond = QStringLiteral("REGEXPSENSITIVE(text_messages.message, '%1')")
                          .arg(SearchExtraFunctions::generateFilterWordsOnly(escapedPhrase));
        break;
    case FilterSearch::Regular:
        messageCond = QStringLiteral("text_messages.message REGEXP '%1'").arg(escapedPhrase);
        break;
    case FilterSearch::RegisterAndRegular:
        messageCond = QStringLiteral("REGEXPSENSITIVE(text_messages.message, '%1')").arg(escapedPhrase);
        break;
    default:
        messageCond = QStringLiteral("LOWER(text_messages.message) LIKE '%%1%'").arg(escapedPhrase.toLower());
        break;
    }

    /* 发送者过滤：parameter.sender 是 ToxPk，0 表示不限 */
    QString senderCond = QStringLiteral("");
    QByteArray senderKey;
    if (!parameter.sender.isEmpty()) {
        senderCond = QStringLiteral("AND authors.public_key = ? ");
        senderKey = parameter.sender.getByteArray();
    }

    /* 时间范围过滤 */
    QString periodCond = QStringLiteral("");
    if (parameter.period == PeriodSearch::AfterDate || parameter.period == PeriodSearch::BeforeDate) {
        const qint64 ts = parameter.date.startOfDay().toMSecsSinceEpoch();
        periodCond = (parameter.period == PeriodSearch::AfterDate)
                         ? QStringLiteral("AND history.timestamp > %1 ").arg(ts)
                         : QStringLiteral("AND history.timestamp < %1 ").arg(ts);
    }

    /* offset：向前翻页搜索时跳过的命中数 */
    const QString offsetCond = QStringLiteral("LIMIT %1 OFFSET %2").arg(limit).arg(parameter.offset);

    QVector<QByteArray> bindParams;
    bindParams.append(chatId.getByteArray());
    if (!senderKey.isEmpty()) {
        bindParams.append(senderKey);
    }

    const auto rowCallback = [&result](const QVector<QVariant> &row) {
        result.append(RowId(row[0].toLongLong()));
    };

    db->execNow({QStringLiteral(
                     "SELECT history.id "
                     "FROM history "
                     "JOIN chats ON history.chat_id = chats.id "
                     "JOIN text_messages ON history.id = text_messages.id "
                     "LEFT JOIN aliases ON text_messages.sender_alias = aliases.id "
                     "LEFT JOIN authors ON aliases.owner = authors.id "
                     "WHERE chats.uuid = ? "
                     "AND %1 "
                     "%2%3"
                     "%4")
                     .arg(messageCond)
                     .arg(senderCond)
                     .arg(periodCond)
                     .arg(offsetCond),
                 bindParams,
                 rowCallback});

    qDebug().nospace() << "[PagedLog] 全库搜索" << chatId.toString()
                       << "命中" << result.size() << "条(limit=" << limit
                       << "offset=" << parameter.offset << ")";
    return result;
}

QList<History::DateIdx> History::getNumMessagesForChatBeforeDateBoundaries(const ChatId& chatId,
                                                                           const QDate& from,
                                                                           size_t maxNum)
{
    if (historyAccessBlocked()) {
        return {};
    }

    QList<DateIdx> dateIdxs;
    auto rowCallback = [&dateIdxs](const QVector<QVariant>& row) {
        DateIdx dateIdx;
        dateIdx.numMessagesIn = row[0].toLongLong();
        dateIdx.date =
            QDateTime::fromMSecsSinceEpoch(row[1].toLongLong() * 24 * 60 * 60 * 1000).date();
        dateIdxs.append(dateIdx);
    };

    // No guarantee that this is the most efficient way to do this...
    // We want to count messages that happened for a friend before a
    // certain date. We do this by re-joining our table a second time
    // but this time with the only filter being that our id is less than
    // the ID of the corresponding row in the table that is grouped by day
    auto countMessagesForFriend = QStringLiteral(
        "SELECT COUNT(*) - 1 "       // Count - 1 corresponds to 0 indexed message id for friend
        "FROM history countHistory " // Import unfiltered table as countHistory
        "JOIN chats ON chat_id = chats.id " // link chat_id to chat.id
        "WHERE chats.uuid = ?"              // filter this conversation
        "AND countHistory.id <= history.id" // and filter that our unfiltered table history id only has elements up to history.id
    );

    auto limitString = ((maxNum) != 0u) ? QString("LIMIT %1").arg(maxNum) : QString("");

    db->execNow(RawDatabase::Query( //
        QStringLiteral(             //
            "SELECT (%1), (timestamp / 1000 / 60 / 60 / 24) AS day "
            "FROM history "
            "JOIN chats ON chat_id = chats.id "
            "WHERE chats.uuid = ? "
            "AND timestamp >= %2 "
            "GROUP by day "
            "%3;")
            .arg(countMessagesForFriend)
            .arg(QDateTime(from.startOfDay()).toMSecsSinceEpoch())
            .arg(limitString),
        {chatId.getByteArray(), chatId.getByteArray()}, rowCallback));

    return dateIdxs;
}

/**
 * @brief Marks a message as delivered.
 * Removing message from the faux-offline pending messages list.
 *
 * @param id Message ID.
 */
void History::markAsDelivered(RowId messageId)
{
    if (historyAccessBlocked()) {
        return;
    }

    db->execLater(QStringLiteral("DELETE FROM faux_offline_pending WHERE id=%1;").arg(messageId.get()));
}

/**
 * @brief Determines if history access should be blocked
 * @return True if history should not be accessed
 */
bool History::historyAccessBlocked()
{
    if (!settings.getEnableLogging()) {
        qDebug() << "Blocked history access while history is disabled";
        return true;
    }

    if (!isValid()) {
        qWarning() << "History write blocked: database is not open (db is null or closed),"
                      " chat messages will NOT be saved to history";
        return true;
    }

    return false;
}

void History::markAsBroken(RowId messageId, BrokenMessageReason reason)
{
    if (!isValid()) {
        return;
    }

    std::vector<RawDatabase::Query> queries;
    queries.emplace_back( //
        QStringLiteral(   //
            "DELETE FROM faux_offline_pending WHERE id=%1;")
            .arg(messageId.get()));
    queries.emplace_back( //
        QStringLiteral(   //
            "INSERT INTO broken_messages (id, reason) "
            "VALUES (%1, %2);")
            .arg(messageId.get())
            .arg(static_cast<int64_t>(reason)));

    db->execLater(std::move(queries));
}

void History::updateMessageContent(RowId messageId, const QString& newContent)
{
    if (!isValid()) {
        return;
    }

    const QByteArray contentBytes = newContent.toUtf8();
    db->execLater(QStringLiteral(
        "UPDATE text_messages SET message='%1' WHERE id=%2;")
        .arg(QString::fromUtf8(contentBytes.toHex()))
        .arg(messageId.get()));
}
