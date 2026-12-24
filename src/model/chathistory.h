/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "ichatlog.h"

#include "src/model/imessagedispatcher.h"
#include "src/model/sessionchatlog.h"

#include <QSet>

class Chat;
class ICoreIdHandler;
class Settings;
class FriendList;
class ConferenceList;

class ChatHistory : public IChatLog
{
    Q_OBJECT
public:
    ChatHistory(Chat& chat_, History* history_, const ICoreIdHandler& coreIdHandler_,
                const Settings& settings_, IMessageDispatcher& messageDispatcher,
                FriendList& friendList, ConferenceList& conferenceList);
    const ChatLogItem& at(ChatLogIdx idx) const override;
    SearchResult searchForward(SearchPos startIdx, const QString& phrase,
                               const ParameterSearch& parameter) const override;
    SearchResult searchBackward(SearchPos startIdx, const QString& phrase,
                                const ParameterSearch& parameter) const override;
    ChatLogIdx getFirstIdx() const override;
    ChatLogIdx getNextIdx() const override;
    // 【诊断】返回聊天身份，用于渲染日志区分窗口
    QString chatIdStr() const;
    QString chatNameStr() const;
    std::vector<DateChatLogIdxPair> getDateIdxs(const QDate& startDate, size_t maxDates) const override;
    void addSystemMessage(const SystemMessage& message) override;

    void removeMessage(ChatLogIdx idx) override; // 阅后即焚：转发移除请求到 sessionChatLog
    size_t evictBefore(ChatLogIdx beforeIdx) override; // 分页加载：回收内存窗口，同步清 idx↔rowId 映射

    /**
     * @brief 清空本会话的全部历史记录（数据库 + 内存）
     *
     * 【修复·清空后消息复活】菜单里的"清空消息"原先只清内存显示，
     * 数据库里的记录原封不动。对方随后发来一条消息触发历史同步，
     * 那些"已清空"的消息就被重新拉回界面 —— 用户以为清空无效。
     *
     * 这里把数据库记录一并删除，与阅后即焚走同一套 RowId 删除通道，
     * 保证"清空"是真清空，不会复活。
     *
     * @return 实际删除的记录条数
     */
    size_t clearAllMessages() override;

public:
    /* ======================================================================
     * 分页加载能力声明与取数入口
     * ChatHistory 能访问 history 数据库去取更早的消息，因此支持分页；
     * 纯内存的 SessionChatLog 不支持（没有更早的数据源）。
     * ====================================================================== */
    bool supportsPagedHistory() const override { return true; }
    size_t loadOlderMessages(size_t pageSize) override;

private:

public slots:
    // 实时接收、历史回放及历史加载统一使用这一发送者归属入口。
    ToxPk resolveMessageSender(const ToxPk& sender) const;

    void onFileUpdated(const ToxPk& sender, const ToxFile& file);
    void onFileTransferRemotePausedUnpaused(const ToxPk& sender, const ToxFile& file, bool paused);
    void onFileTransferBrokenUnbroken(const ToxPk& sender, const ToxFile& file, bool broken);


private slots:
    void onMessageReceived(const ToxPk& sender, const Message& message);
    void onMessageSent(DispatchedMessageId id, const Message& message);
    void onMessageComplete(DispatchedMessageId id);
    void onMessageBroken(DispatchedMessageId id, BrokenMessageReason reason);

private:
    void ensureIdxInSessionChatLog(ChatLogIdx idx) const;
    void loadHistoryIntoSessionChatLog(ChatLogIdx start) const;
    void dispatchUnsentMessages(IMessageDispatcher& messageDispatcher);
    void handleDispatchedMessage(DispatchedMessageId dispatchId, RowId historyId);
    void completeMessage(DispatchedMessageId id);
    void breakMessage(DispatchedMessageId id, BrokenMessageReason reason);
    bool canUseHistory() const;
    ChatLogIdx getInitialChatLogIdx() const;
    // 阅后即焚：记录 ChatLogIdx → 数据库 RowId 映射
    void recordChatLogIdxRowId(ChatLogIdx idx, RowId rowId);

    Chat& chat;
    History* history;
    const Settings& settings;
    const ICoreIdHandler& coreIdHandler;
    mutable SessionChatLog sessionChatLog;

private:
    // If a message completes before it's inserted into history it will end up
    // in this set
    QSet<DispatchedMessageId> completedMessages;
    // If a message breaks before it's inserted into history it will end up
    // in this set
    QMap<DispatchedMessageId, BrokenMessageReason> brokenMessages;

    // If a message is inserted into history before it gets a completion
    // callback it will end up in this map
    QMap<DispatchedMessageId, RowId> dispatchedMessageRowIdMap;

    // 阅后即焚：ChatLogIdx(per-chat 顺序索引) → 数据库 RowId(history.id)
    // 【长文合并】一个 ChatLogIdx 可能对应多条数据库记录：
    // 超过单条协议上限的长文被切成 N 段存储，界面上按 MessageMergeJudge 合并为一条气泡，
    // 但数据库里仍是 N 行。阅后即焚删除时必须连带删光全部 N 行，否则重启后残段会复活。
    // 故用 QMultiHash（一对多）而非 QHash。
    mutable QMultiHash<quint64, RowId> chatLogIdxToRowId;
    // 阅后即焚：fileId → ChatLogIdx（等待 fileInserted 异步回填 RowId）
    mutable QHash<QByteArray, quint64> pendingFileIdxByFileId;
    // UI indexes stay stable while SQL offsets close up after a physical deletion.
    QSet<quint64> removedIndexes;
};
