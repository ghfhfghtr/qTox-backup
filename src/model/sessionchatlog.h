/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "ichatlog.h"
#include "imessagedispatcher.h"

#include <QList>
#include <QObject>
#include <QSet>

struct SessionChatLogMetadata;
class ICoreIdHandler;
class FriendList;
class ConferenceList;

class SessionChatLog : public IChatLog
{
    Q_OBJECT
public:
    SessionChatLog(const ICoreIdHandler& coreIdHandler_, FriendList& friendList,
                   ConferenceList& conferenceList);
    SessionChatLog(ChatLogIdx initialIdx, const ICoreIdHandler& coreIdHandler_,
                   FriendList& friendList, ConferenceList& conferenceList);

    ~SessionChatLog() override;
    const ChatLogItem& at(ChatLogIdx idx) const override;
    SearchResult searchForward(SearchPos startPos, const QString& phrase,
                               const ParameterSearch& parameter) const override;
    SearchResult searchBackward(SearchPos startPos, const QString& phrase,
                                const ParameterSearch& parameter) const override;
    ChatLogIdx getFirstIdx() const override;
    ChatLogIdx getNextIdx() const override;
    std::vector<DateChatLogIdxPair> getDateIdxs(const QDate& startDate, size_t maxDates) const override;
    void addSystemMessage(const SystemMessage& message) override;

    void removeMessage(ChatLogIdx idx) override; // 阅后即焚：从内存日志中移除消息
    size_t evictBefore(ChatLogIdx beforeIdx) override; // 分页加载：卸载窗口前的消息，DB 数据保留

    /* 【根治·清空后消息复活】彻底清空内存消息。
     *
     * 为什么不能靠 evictBefore 代替：
     *   evictBefore 遇到"正在传输的文件"或"待回执的已发消息"会主动保留
     *   一小段窗口（否则 UI 丢失进度、收不到回执），清空时就会留残余，
     *   界面照样显示旧消息。
     *
     * 语义差异（与 evictBefore 严格区分）：
     *   evictBefore —— 只清内存，数据库必须保留（向上滚动要能重新加载）
     *   clearAll    —— 用户主动"清空消息"，数据库已按 chat_id 整会话删除，
     *                  所以这里连同传输状态与待回执映射一起清是安全的。
     */
    void clearAll();
    // 保护其他已打开会话的附件，以及当前会话仍在使用的传输源文件。
    QSet<QString> attachmentPathsToPreserve() const;

    /* 【根治·清空后消息复活】彻底清空内存消息。
     *
     * 为什么不能靠 evictBefore 代替：
     *   evictBefore 遇到"正在传输的文件"或"待回执的已发消息"会主动保留
     *   一小段窗口（否则 UI 丢失进度、收不到回执），清空时就会留残余，
     *   界面照样显示旧消息。
     *
     * 语义差异（与 evictBefore 严格区分）：
     *   evictBefore —— 只清内存，数据库必须保留（向上滚动要能重新加载）
     *   clearAll    —— 用户主动"清空消息"，数据库已按 chat_id 整会话删除，
     *                  所以这里连同传输状态与待回执映射一起清是安全的。
     */
    
      // 【长文合并】刻意不在此合并分段：存储层索引必须与数据库行一一对应且连续，
      // 合并会制造索引空洞并导致崩溃。合并只在展示层做，判据见 MessageMergeJudge。
      void insertCompleteMessageAtIdx(ChatLogIdx idx, const ToxPk& sender,
                                      QString senderName, const ChatLogMessage& message);
    void insertIncompleteMessageAtIdx(ChatLogIdx idx, const ToxPk& sender, QString senderName,
                                      const ChatLogMessage& message, DispatchedMessageId dispatchId);
    void insertBrokenMessageAtIdx(ChatLogIdx idx, const ToxPk& sender, QString senderName,
                                  const ChatLogMessage& message);
    void insertFileAtIdx(ChatLogIdx idx, const ToxPk& sender, QString senderName,
                         const ChatLogFile& file);
    void insertSystemMessageAtIdx(ChatLogIdx idx, SystemMessage message);

    /* 【修复】会话是否已跟踪该传输（fileNum 或 resumeFileId 任一命中，
     * 含重启后从历史加载的同 file_id 条目）。
     * 供历史层写插库前查重：同一逻辑传输只允许产生一条历史记录。 */
    bool hasTrackedFileTransfer(const ToxFile& file) const;

public slots:
    void onMessageReceived(const ToxPk& sender, const Message& message);
    void onMessageSent(DispatchedMessageId id, const Message& message);
    void onMessageComplete(DispatchedMessageId id);
    void onMessageBroken(DispatchedMessageId id, BrokenMessageReason reason);

    void onFileUpdated(const ToxPk& sender, const ToxFile& file);
    void onFileTransferRemotePausedUnpaused(const ToxPk& sender, const ToxFile& file, bool paused);
    void onFileTransferBrokenUnbroken(const ToxPk& sender, const ToxFile& file, bool broken);


private:
    QString resolveSenderNameFromSender(const ToxPk& sender);


private:
    const ICoreIdHandler& coreIdHandler;

    ChatLogIdx nextIdx = ChatLogIdx(0);

    /* 构造时传入的起始下标。clearAll 需要用它把 nextIdx 归位 ——
     * 不能直接写 0：ChatHistory 的窗口是从 initialChatLogIdx 铺起的，
     * 归到 0 会与历史加载的坐标体系冲突。 */
    ChatLogIdx initialIdx = ChatLogIdx(0);

    std::map<ChatLogIdx, ChatLogItem> items;

    struct CurrentFileTransfer
    {
        ChatLogIdx idx;
        ToxFile file;
    };

    /**
     * Short list of active file transfers in given log. This is to make it
     * so we don't have to search through all files that have ever been transferred
     * in order to find our existing transfers
     */
    std::vector<CurrentFileTransfer> currentFileTransfers;

    /**
     * Maps DispatchedMessageIds back to ChatLogIdxs. Messages are removed when the message
     * is marked as completed
     */
    QMap<DispatchedMessageId, ChatLogIdx> outgoingMessages;
    FriendList& friendList;
    ConferenceList& conferenceList;
};
