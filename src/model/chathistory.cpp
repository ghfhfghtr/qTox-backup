/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "chathistory.h"
#include "voicemessagerecall.h"
#include "src/persistence/messageattachmentcleanup.h"

#include "chatclear.h"

#include "src/core/chatid.h"
#include "src/net/friendcontrolprotocol.h"
#include "src/core/icoreidhandler.h"
#include "src/model/chat.h"
#include "src/model/conference.h"
#include "src/model/systemmessage.h"
#include "src/persistence/messageeditmanager.h"
#include "src/persistence/settings.h"
#include "src/widget/form/chatform.h"

#include <QElapsedTimer>

namespace {
/**
 * @brief Determines if the given idx needs to be loaded from history
 * @param[in] idx index to check
 * @param[in] sessionChatLog SessionChatLog containing currently loaded items
 * @return True if load is needed
 */
bool needsLoadFromHistory(ChatLogIdx idx, const SessionChatLog& sessionChatLog)
{
    return idx < sessionChatLog.getFirstIdx();
}

/**
 * @brief Finds the first item in sessionChatLog that contains a message
 * @param[in] sessionChatLog
 * @return index of first message
 */
ChatLogIdx findFirstMessage(const SessionChatLog& sessionChatLog)
{
    auto it = sessionChatLog.getFirstIdx();
    while (it < sessionChatLog.getNextIdx()) {
        if (sessionChatLog.at(it).getContentType() == ChatLogItem::ContentType::message) {
            return it;
        }
        it++;
    }
    return ChatLogIdx(-1);
}

/**
 * @brief Handles presence of action prefix in content
 * @param[in/out] content
 * @return True if was an action
 */
bool handleActionPrefix(QString& content)
{
    // Unfortunately due to legacy reasons we have to continue
    // inserting and parsing for ACTION_PREFIX in our messages even
    // though we have the ability to something more intelligent now
    // that we aren't owned by chat form logic
    auto isAction = content.startsWith(ChatForm::ACTION_PREFIX, Qt::CaseInsensitive);
    if (isAction) {
        content.remove(0, ChatForm::ACTION_PREFIX.size());
    }

    return isAction;
}
} // namespace

ChatHistory::ChatHistory(Chat& chat_, History* history_, const ICoreIdHandler& coreIdHandler_,
                         const Settings& settings_, IMessageDispatcher& messageDispatcher,
                         FriendList& friendList, ConferenceList& conferenceList)
    : chat(chat_)
    , history(history_)
    , settings(settings_)
    , coreIdHandler(coreIdHandler_)
    , sessionChatLog(getInitialChatLogIdx(), coreIdHandler_, friendList, conferenceList)
{
    resolveMessageSender(coreIdHandler.getSelfPublicKey());
    connect(&messageDispatcher, &IMessageDispatcher::messageComplete, this,
            &ChatHistory::onMessageComplete);
    connect(&messageDispatcher, &IMessageDispatcher::messageReceived, this,
            &ChatHistory::onMessageReceived);
    connect(&messageDispatcher, &IMessageDispatcher::messageBroken, this,
            &ChatHistory::onMessageBroken);

    if (canUseHistory()) {
        // Defer messageSent callback until we finish firing off all our unsent messages.
        // If it was connected all our unsent messages would be re-added ot history again
        dispatchUnsentMessages(messageDispatcher);
    }

    // Now that we've fired off our unsent messages we can connect the message
    connect(&messageDispatcher, &IMessageDispatcher::messageSent, this, &ChatHistory::onMessageSent);

    // NOTE: this has to be done _after_ sending all sent messages since initial
    // state of the message has to be marked according to our dispatch state
    constexpr auto defaultNumMessagesToLoad = 100;
    auto firstChatLogIdx = sessionChatLog.getFirstIdx().get() < defaultNumMessagesToLoad
                               ? ChatLogIdx(0)
                               : sessionChatLog.getFirstIdx() - defaultNumMessagesToLoad;

    if (canUseHistory()) {
        loadHistoryIntoSessionChatLog(firstChatLogIdx);
    }

    // We don't manage any of the item updates ourselves, we just forward along
    // the underlying sessionChatLog's updates
    connect(&sessionChatLog, &IChatLog::itemUpdated, this, &IChatLog::itemUpdated);
    connect(&sessionChatLog, &IChatLog::itemRemoved, this, &IChatLog::itemRemoved); // 阅后即焚：转发移除信号
    // 分页加载：转发淘汰信号，UI 同步移除对应渲染行
    connect(&sessionChatLog, &IChatLog::itemsEvicted, this, &IChatLog::itemsEvicted);

    if (history != nullptr) {
        // 阅后即焚：文件插入数据库后，按其 fileId 回填 ChatLogIdx → RowId 映射
        connect(history, &History::fileInserted, this,
                [this](RowId dbId, QByteArray fileId) {
            auto idxIt = pendingFileIdxByFileId.find(fileId);
            if (idxIt == pendingFileIdxByFileId.end())
                return;
            chatLogIdxToRowId.insert(idxIt.value(), dbId);
            pendingFileIdxByFileId.erase(idxIt);
        });
    }
}

const ChatLogItem& ChatHistory::at(ChatLogIdx idx) const
{
    if (removedIndexes.contains(idx.get())) return sessionChatLog.at(idx);
    if (canUseHistory()) {
        ensureIdxInSessionChatLog(idx);
    }

    return sessionChatLog.at(idx);
}

QString ChatHistory::chatIdStr() const
{
    return chat.getPersistentId().toString().left(8);
}

QString ChatHistory::chatNameStr() const
{
    return chat.getDisplayedName();
}

/**
 * @brief 向前(往更早方向)搜索：内存里找不到就翻页装回历史继续搜
 *
 * @note 分页加载后内存里只有当前窗口，向前搜索必须能自动装回更早的历史，
 *       否则搜不到窗口以外的消息。
 *       翻页上限 kSearchMaxPages：目标不存在时不会把整段历史全拉进内存。
 *       找到即停，装回的行仍留在窗口里（回收交给 PagedHistoryLoader 判断）。
 */
SearchResult ChatHistory::searchForward(SearchPos startIdx, const QString& phrase,
                                        const ParameterSearch& parameter) const
{
    constexpr size_t kSearchMaxPages = 20;
    constexpr size_t kSearchPageSize = 100;

    auto pos = startIdx;
    for (size_t page = 0;; ++page) {
        if (pos.logIdx >= getNextIdx() && page == 0) {
            // 起点就在末尾之外，没有可搜的
            SearchResult res;
            res.found = false;
            return res;
        }

        SearchResult res = sessionChatLog.searchForward(pos, phrase, parameter);
        if (res.found) {
            return res;
        }

        if (!canUseHistory() || page >= kSearchMaxPages) {
            return res;
        }

        /* 装回更早一批。注意从当前窗口起点往前退，不从 pos 退 ——
         * pos 可能已推进到窗口中段，从它退会漏掉 [窗口起点, pos) 这段。 */
        const ChatLogIdx windowStart = sessionChatLog.getFirstIdx();
        if (windowStart.get() == 0) {
            return res;  // 已到最早，无更早历史
        }

        const size_t want = std::min(kSearchPageSize, windowStart.get());
        const ChatLogIdx target(windowStart.get() - want);
        loadHistoryIntoSessionChatLog(target);

        const ChatLogIdx newStart = sessionChatLog.getFirstIdx();
        if (newStart.get() >= windowStart.get()) {
            // 窗口起点没有前移，装载异常，停止避免死循环
            qWarning() << "[Search] 装回历史后窗口起点未前移, 中止向前搜索"
                       << windowStart.get() << "->" << newStart.get();
            return res;
        }

        pos.logIdx = newStart;
        pos.numMatches = 0;
    }
}

/**
 * @brief 向后(往更早方向)搜索：内存里找不到就查历史库定位再装回
 *
 * @note 与 searchForward 不同，这里不逐页试，而是先问历史库
 *       「这句短语最早出现在哪一天」(getDateWhereFindPhrase)，
 *       再把那一天之前的消息装回来搜。命中即停，
 *       避免为了找一句短语把整段历史拉进内存。
 *
 * @note 分页加载后内存里只有当前窗口，这段回填逻辑正是「搜索能覆盖整段历史」
 *       的关键：装回来的行随后会被分页维护回收，不会长期占内存。
 */
SearchResult ChatHistory::searchBackward(SearchPos startIdx, const QString& phrase,
                                         const ParameterSearch& parameter) const
{
    auto res = sessionChatLog.searchBackward(startIdx, phrase, parameter);

    if (res.found || !canUseHistory()) {
        return res;
    }

    auto earliestMessage = findFirstMessage(sessionChatLog);

    auto earliestMessageDate =
        (earliestMessage == ChatLogIdx(-1))
            ? QDateTime::currentDateTime()
            : sessionChatLog.at(earliestMessage).getContentAsMessage().message.timestamp;

    // Roundabout way of getting the first idx but I don't want to have to
    // deal with re-implementing so we'll just piece what we want together...
    //
    // If the double disk access is real bad we can optimize this by adding
    // another function to history
    auto dateWherePhraseFound =
        history->getDateWhereFindPhrase(chat.getPersistentId(), earliestMessageDate, phrase, parameter);

    auto loadIdx =
        history->getNumMessagesForChatBeforeDate(chat.getPersistentId(), dateWherePhraseFound);
    loadHistoryIntoSessionChatLog(ChatLogIdx(loadIdx));

    // Reset search pos to the message we just loaded to avoid a double search
    startIdx.logIdx = ChatLogIdx(loadIdx);
    startIdx.numMatches = 0;
    return sessionChatLog.searchBackward(startIdx, phrase, parameter);
}

ChatLogIdx ChatHistory::getFirstIdx() const
{
    if (canUseHistory()) {
        return ChatLogIdx(0);
    }
    return sessionChatLog.getFirstIdx();
}

ChatLogIdx ChatHistory::getNextIdx() const
{
    return sessionChatLog.getNextIdx();
}

std::vector<IChatLog::DateChatLogIdxPair> ChatHistory::getDateIdxs(const QDate& startDate,
                                                                   size_t maxDates) const
{
    if (canUseHistory()) {
        auto counts = history->getNumMessagesForChatBeforeDateBoundaries(chat.getPersistentId(),
                                                                         startDate, maxDates);

        std::vector<IChatLog::DateChatLogIdxPair> ret;
        std::transform(counts.begin(), counts.end(), std::back_inserter(ret),
                       [&](const History::DateIdx& historyDateIdx) {
                           DateChatLogIdxPair pair;
                           pair.date = historyDateIdx.date;
                           pair.idx.get() = historyDateIdx.numMessagesIn;
                           return pair;
                       });

        // Do not re-search in the session chat log. If we have history the query to the history should have been sufficient
        return ret;
    }
    return sessionChatLog.getDateIdxs(startDate, maxDates);
}

void ChatHistory::addSystemMessage(const SystemMessage& message)
{
    // 阅后即焚：系统消息插入 sessionChatLog 前，其索引 = 当前 nextIdx
    auto sysIdx = sessionChatLog.getNextIdx();

    // 【自定义】录音提示（开始/完成/失败/取消）仅当前会话可见，不入历史库
    const bool isVoiceRecordHint =
        message.messageType == SystemMessageType::voiceRecordStarted
        || message.messageType == SystemMessageType::voiceRecordFinished
        || message.messageType == SystemMessageType::voiceRecordFailed
        || message.messageType == SystemMessageType::voiceRecordCancelled;

    if (canUseHistory() && !isVoiceRecordHint) {
        auto onInsertion = [this, sysIdx](RowId historyId) {
            recordChatLogIdxRowId(sysIdx, historyId);
        };
        history->addNewSystemMessage(chat.getPersistentId(), message, onInsertion);
    }

    sessionChatLog.addSystemMessage(message);
}


ToxPk ChatHistory::resolveMessageSender(const ToxPk& sender) const
{
    const auto* conference = qobject_cast<const Conference*>(&chat);
    if (!conference) return sender;
    const auto self = coreIdHandler.getSelfPublicKey();
    const auto groupSelf = conference->getSelfGroupPk();
    if (history)
        return history->resolveConferenceMessageSender(chat.getPersistentId(), sender, self, groupSelf);
    return !sender.isEmpty() && sender == groupSelf ? self : sender;
}

void ChatHistory::onFileUpdated(const ToxPk& sender_, const ToxFile& file)
{
    const auto sender = resolveMessageSender(sender_);
    if (VoiceMessageRecall::recalled(sender, file)) {
        if (file.status == ToxFile::FINISHED || file.status == ToxFile::CANCELED
            || file.status == ToxFile::BROKEN) {
            if (file.file) file.file->close();
            if (canUseHistory()) history->removeVoiceMessage(chat.getPersistentId(), sender, VoiceMessageRecall::id(file));
            if (canUseHistory() && history->isAttachmentReferenced(file.filePath)) return;
            MessageAttachmentCleanup::removeFiles({file.filePath},
                MessageAttachmentCleanup::voiceRoots(settings),
                MessageAttachmentCleanup::customDirectories(settings, chat.getPersistentId()));
        }
        return;
    }
    if (canUseHistory()) {
        switch (file.status) {
        case ToxFile::INITIALIZING: {
            if (sessionChatLog.hasTrackedFileTransfer(file)) break;
            pendingFileIdxByFileId.insert(file.resumeFileId, sessionChatLog.getNextIdx().get());
            auto selfPk = coreIdHandler.getSelfPublicKey();
            const QString username(selfPk == sender ? coreIdHandler.getUsername()
                                                    : chat.getDisplayedName(sender));

            // Note: There is some implicit coupling between history and the current
            // chat log. Both rely on generating a new id based on the state of
            // initializing. If this is changed in the session chat log we'll end up
            // with a different order when loading from history
            history->addNewFileMessage(chat.getPersistentId(), file.resumeFileId, file.fileName,
                                       file.filePath, file.progress.getFileSize(), sender,
                                       QDateTime::currentDateTime(), username);
            break;
        }
        case ToxFile::CANCELED:
        case ToxFile::FINISHED:
        case ToxFile::BROKEN: {
            const bool isSuccess = file.status == ToxFile::FINISHED;
            history->setFileFinished(file.resumeFileId, isSuccess, file.filePath,
                                     file.hashGenerator->result());
            break;
        }
        case ToxFile::PAUSED:
        case ToxFile::TRANSMITTING:
        default:
            break;
        }
    }

    sessionChatLog.onFileUpdated(sender, file);
}

void ChatHistory::onFileTransferRemotePausedUnpaused(const ToxPk& sender, const ToxFile& file,
                                                     bool paused)
{
    sessionChatLog.onFileTransferRemotePausedUnpaused(resolveMessageSender(sender), file, paused);
}

void ChatHistory::onFileTransferBrokenUnbroken(const ToxPk& sender, const ToxFile& file, bool broken)
{
    sessionChatLog.onFileTransferBrokenUnbroken(resolveMessageSender(sender), file, broken);
}

void ChatHistory::onMessageReceived(const ToxPk& sender_, const Message& message)
{
    const auto sender = resolveMessageSender(sender_);
    // 阅后即焚：接收消息插入 sessionChatLog 前，其索引 = 当前 nextIdx
    auto recvIdx = sessionChatLog.getNextIdx();

    if (canUseHistory()) {
        const auto& chatId = chat.getPersistentId();
        auto displayName = chat.getDisplayedName(sender);
        auto content = message.content;
        if (message.isAction) {
            content = ChatForm::ACTION_PREFIX + content;
        }

        auto onInsertion = [this, recvIdx](RowId historyId) {
            recordChatLogIdxRowId(recvIdx, historyId);
        };
        history->addNewMessage(chatId, content, sender, message.timestamp, true, displayName,
                               message.replyToId, message.replyContent, message.replySenderName,
                               onInsertion);
    }

    sessionChatLog.onMessageReceived(sender, message);
}

void ChatHistory::onMessageSent(DispatchedMessageId id, const Message& message)
{
    resolveMessageSender(coreIdHandler.getSelfPublicKey());
    // 阅后即焚：发送消息插入 sessionChatLog 前，其索引 = 当前 nextIdx
    auto sentIdx = sessionChatLog.getNextIdx();

    if (canUseHistory()) {
        auto selfPk = coreIdHandler.getSelfPublicKey();
        const auto& chatId = chat.getPersistentId();

        auto content = message.content;
        if (message.isAction) {
            content = ChatForm::ACTION_PREFIX + content;
        }

        auto username = coreIdHandler.getUsername();

        auto onInsertion = [this, id, sentIdx](RowId historyId) {
            handleDispatchedMessage(id, historyId);
            recordChatLogIdxRowId(sentIdx, historyId);
        };

        history->addNewMessage(chatId, content, selfPk, message.timestamp, false, username,
                               message.replyToId, message.replyContent, message.replySenderName,
                               onInsertion);
    }

    sessionChatLog.onMessageSent(id, message);
}

void ChatHistory::onMessageComplete(DispatchedMessageId id)
{
    if (canUseHistory()) {
        completeMessage(id);
    }

    sessionChatLog.onMessageComplete(id);
}

void ChatHistory::onMessageBroken(DispatchedMessageId id, BrokenMessageReason reason)
{
    if (canUseHistory()) {
        breakMessage(id, reason);
    }

    sessionChatLog.onMessageBroken(id, reason);
}

void ChatHistory::removeMessage(ChatLogIdx idx)
{
    // 阅后即焚：先从数据库彻底删除对应记录（不遗留、不复活），再移除内存中的消息
    if (canUseHistory()) {
        const auto& item = sessionChatLog.at(idx);
        if (item.getContentType() == ChatLogItem::ContentType::fileTransfer
            && VoiceMessageRecall::isVoice(item.getContentAsFile().file)) {
            removedIndexes.insert(idx.get());
            history->removeVoiceMessage(chat.getPersistentId(), item.getSender(),
                VoiceMessageRecall::id(item.getContentAsFile().file));
            pendingFileIdxByFileId.remove(item.getContentAsFile().file.resumeFileId);
        }
        // 【长文合并】合并后的一个气泡可能对应多行分段记录，必须一次性删光，
        // 否则残留的分段会在下次重载时复活成多余气泡。
        const auto key = idx.get();
        const auto range = chatLogIdxToRowId.equal_range(key);
        if (range.first != range.second) {
            removedIndexes.insert(idx.get());
            QSet<RowId> rowIds;
            for (auto it = range.first; it != range.second; ++it) {
                rowIds.insert(it.value());
            }
            history->removeMessagesByRowIds(rowIds);
            // QMultiHash 既不支持 erase(first, last) 区间删除，erase(key) 又与
            // erase(iterator) 重载歧义，故逐个迭代器删除。
            for (auto it = range.first; it != range.second;) {
                it = chatLogIdxToRowId.erase(it);
            }
        }
    }

    // 阅后即焚：委托到 sessionChatLog 移除内存中的消息
    sessionChatLog.removeMessage(idx);
}

size_t ChatHistory::clearAllMessages()
{
    removedIndexes.clear();
    pendingFileIdxByFileId.clear();
    /* 清空会话消息的全部编排都交给 ChatClear 组件：
     * 删库、清内存、复位索引游标三件事必须一起做，拆开写必然漏。
     * 本方法只负责转发，不含任何清空逻辑。 */
    return ChatClear::wipeAllMessages(history, chat.getPersistentId(), sessionChatLog,
                                      chatLogIdxToRowId, settings);
}

void ChatHistory::recordChatLogIdxRowId(ChatLogIdx idx, RowId rowId)
{
    if (rowId.get() > 0) {
        chatLogIdxToRowId.insert(idx.get(), rowId);
    }
}

/* ==========================================================================
 * 组件：内存窗口回收（分页加载的卸载侧）
 *
 * 与 removeMessage 的关键区别 —— 不碰数据库：
 *   removeMessage 阅后即焚，DB 记录也要删；
 *   evictBefore   只清内存，DB 记录必须留着，否则向上滚动时
 *                 loadHistoryIntoSessionChatLog 读不到已淘汰的消息。
 * 因此这里只清 idx→rowId 的内存映射（重新加载时会由
 * loadHistoryIntoSessionChatLog 重建），绝不能调 history->removeMessagesByRowIds。
 * ========================================================================== */
size_t ChatHistory::evictBefore(ChatLogIdx beforeIdx)
{
    if (!canUseHistory()) {
        return sessionChatLog.evictBefore(beforeIdx);
    }

    /* 先让 sessionChatLog 卸内存（它可能因活跃传输/待发消息而只卸一部分），
     * 以它实际卸掉的范围为准来清映射。 */
    const size_t windowStartBefore = sessionChatLog.getFirstIdx().get();
    const size_t evicted = sessionChatLog.evictBefore(beforeIdx);
    const size_t windowStartAfter = sessionChatLog.getFirstIdx().get();

    /* evictBefore(b) 的语义是"删掉 idx < b 的消息"，所以被删区间是
     * [windowStartBefore, beforeIdx)。用 beforeIdx 当上界，
     * 若因活跃传输/待发消息只卸了一部分(after > beforeIdx)，则以 after 为准 ——
     * 超出的部分是消息还在、映射必须留着。 */
    if (evicted > 0) {
        const size_t upper = std::min(beforeIdx.get(), windowStartAfter);
        for (size_t idx = windowStartBefore; idx < upper; ++idx) {
            auto range = chatLogIdxToRowId.equal_range(idx);
            for (auto it = range.first; it != range.second;) {
                it = chatLogIdxToRowId.erase(it);
            }
        }
    }

    return evicted;
}

/**
 * @brief Forces the given index and all future indexes to be in the chat log
 * @param[in] idx
 * @note Marked const since this doesn't change _external_ state of the class. We
     still have all the same items at all the same indexes, we've just put them
     in RAM.
 */
void ChatHistory::ensureIdxInSessionChatLog(ChatLogIdx idx) const
{
    if (needsLoadFromHistory(idx, sessionChatLog)) {
        loadHistoryIntoSessionChatLog(idx);
    }
}
/**
 * @brief Unconditionally loads the given index and all future messages that
 * are not in the session chat log into the session chat log
 * @param[in] idx
 * @note Marked const since this doesn't change _external_ state of the class. We
   still have all the same items at all the same indexes, we've just put them
   in RAM.
 * @note no end idx as we always load from start -> latest. In the future we
 * could have a less contiguous history
 */
/**
 * @brief 分页加载：把更早的一批历史消息装回内存窗口
 * @param[in] pageSize 要加载的条数上限
 * @return 实际加载的条数
 *
 * 实现说明：
 *   loadHistoryIntoSessionChatLog(start) 的语义是"把 [start, 当前窗口起点)
 *   这一段装进内存"，正好就是分页加载需要的全部工作 —— 它内部会
 *   调 getMessagesForChat(chatId, start, firstIdx) 按区间取数，
 *   并为每条记录 idx↔rowId 映射。因此这里不重复实现取数逻辑，
 *   只负责算出一个合法的 start。
 *
 *   start 的算法：窗口起点往前推 pageSize 条，不小于 0。
 *   拿不到历史库(canUseHistory() 为 false)或已在最开头时返回 0。
 */
size_t ChatHistory::loadOlderMessages(size_t pageSize)
{
    if (!canUseHistory()) {
        return 0;
    }

    const ChatLogIdx windowStart = sessionChatLog.getFirstIdx();
    const size_t before = windowStart.get();
    if (before == 0) {
        // 已经加载到最开头，数据库里没有更早的了
        return 0;
    }

    const size_t want = std::min(pageSize, before);
    const ChatLogIdx start(before - want);

    const size_t before2 = sessionChatLog.getFirstIdx().get();
    loadHistoryIntoSessionChatLog(start);
    const size_t after = sessionChatLog.getFirstIdx().get();

    const size_t loaded = after >= before2 ? (after - before2) : 0;
    if (loaded > 0) {
        qDebug().nospace() << "[PagedLog] 装回更早历史: [" << start.get() << ","
                           << before2 << ") 共" << loaded << "条, 窗口起点"
                           << before2 << "->" << after;
    }
    return loaded;
}

void ChatHistory::loadHistoryIntoSessionChatLog(ChatLogIdx start) const
{


    if (!needsLoadFromHistory(start, sessionChatLog)) {
        return;
    }

    auto end = sessionChatLog.getFirstIdx();

    // We know that both history and us have a start index of 0 so the type
    // conversion should be safe
    assert(getFirstIdx() == ChatLogIdx(0));
    const auto sqlOffset = [this](ChatLogIdx idx) {
        size_t removed = 0;
        for (const auto value : removedIndexes) if (value < idx.get()) ++removed;
        return idx.get() - removed;
    };
    auto messages = history->getMessagesForChat(chat.getPersistentId(), sqlOffset(start), sqlOffset(end));

    assert(messages.size() == static_cast<int>(sqlOffset(end) - sqlOffset(start)));
    QElapsedTimer histLoadTimer;
    histLoadTimer.start();
    ChatLogIdx nextIdx = start;

    for (const auto& message : messages) {
        const auto sender = resolveMessageSender(message.sender);
        // Note that message.id is _not_ a valid conversion here since it is a
        // global id not a per-chat id like the ChatLogIdx
        while (removedIndexes.contains(nextIdx.get())) ++nextIdx;
        auto currentIdx = nextIdx++;
        switch (message.content.getType()) {
        case HistMessageContentType::file: {
            const auto date = message.timestamp;
            const auto file = message.content.asFile();
            const auto chatLogFile = ChatLogFile{date, file};
            sessionChatLog.insertFileAtIdx(currentIdx, sender, message.dispName, chatLogFile);
            chatLogIdxToRowId.insert(currentIdx.get(), message.id);
            break;
        }
        case HistMessageContentType::message: {
            auto messageContent = message.content.asMessage();

            auto isAction = handleActionPrefix(messageContent);

            // It's okay to skip the message processor here. The processor is
            // meant to convert between boundaries of our internal
            // representation. We already had to go through the processor before
            // we hit IMessageDispatcher's signals which history listens for.
            // Items added to history have already been sent so we know they already
            // reflect what was sent/received.
            auto processedMessage = Message{isAction, messageContent, message.timestamp, {}};
            processedMessage.replyToId = message.replyToId;
            processedMessage.replyContent = message.replyContent;
            processedMessage.replySenderName = message.replySenderName;

            MessageState effectiveState = message.state;
            const QStringList candidateIds = FriendControlProtocol::candidateIds(
                sender.toString(), processedMessage.content, processedMessage.messageId);
            const auto editState = MessageEditManager::getInstance().getAny(candidateIds);
            MessageEditManager::applyToMessage(editState, processedMessage, effectiveState);

            auto dispatchedMessageIt =
                std::find_if(dispatchedMessageRowIdMap.begin(), dispatchedMessageRowIdMap.end(),
                             [&](RowId dispatchedId) { return dispatchedId == message.id; });

            assert((message.state != MessageState::pending
                    && dispatchedMessageIt == dispatchedMessageRowIdMap.end())
                   || (message.state == MessageState::pending
                       && dispatchedMessageIt != dispatchedMessageRowIdMap.end()));

            auto chatLogMessage = ChatLogMessage{effectiveState, processedMessage};
            switch (effectiveState) {
            case MessageState::complete:
            case MessageState::recalled:
                sessionChatLog.insertCompleteMessageAtIdx(currentIdx, sender,
                                                          message.dispName, chatLogMessage);
                // 阅后即焚：记录该历史消息对应的数据库 RowId，便于移除时精确删除。
                // 用 insert 而非 operator[]：QMultiHash 下一个 idx 可对应多个分段行号。
                chatLogIdxToRowId.insert(currentIdx.get(), message.id);
                break;
            case MessageState::pending:
                sessionChatLog.insertIncompleteMessageAtIdx(currentIdx, sender,
                                                            message.dispName, chatLogMessage,
                                                            dispatchedMessageIt.key());
                break;
            case MessageState::broken:
                sessionChatLog.insertBrokenMessageAtIdx(currentIdx, sender,
                                                        message.dispName, chatLogMessage);
                break;
            }
            break;
        }
        case HistMessageContentType::system: {
            const auto& systemMessage = message.content.asSystemMessage();
            sessionChatLog.insertSystemMessageAtIdx(currentIdx, systemMessage);
            break;
        }
        }
    }

    while (nextIdx < end && removedIndexes.contains(nextIdx.get())) ++nextIdx;
    assert(nextIdx == end);
    // 【诊断】历史加载汇总（单条），不再逐条刷盘拖慢 UI 线程
    qDebug().nospace() << "[HistLoadDone] loaded=" << (end.get() - start.get())
                       << " elapsed=" << histLoadTimer.elapsed() << "ms";
}

/**
 * @brief Sends any unsent messages in history to the underlying message dispatcher
 * @param[in] messageDispatcher
 */
void ChatHistory::dispatchUnsentMessages(IMessageDispatcher& messageDispatcher)
{
    auto unsentMessages = history->getUndeliveredMessagesForChat(chat.getPersistentId());

    for (auto& message : unsentMessages) {
        // We should only store messages as unsent, if this changes in the
        // future we need to extend this logic
        assert(message.content.getType() == HistMessageContentType::message);

        auto messageContent = message.content.asMessage();
        auto isAction = handleActionPrefix(messageContent);

        // NOTE: timestamp will be generated in messageDispatcher but we haven't
        // hooked up our history callback so it will not be shown in our chat log
        // with the new timestamp. This is intentional as everywhere else we use
        // attempted send time (which is whenever the it was initially inserted
        // into history
        auto dispatchId = messageDispatcher.sendMessage(isAction, messageContent).second;

        handleDispatchedMessage(dispatchId, message.id);

        // We don't add the messages to the underlying chat log since
        // 1. We don't even know the ChatLogIdx of this message
        // 2. We only want to display the latest N messages on boot by default,
        //    even if there are more than N messages that haven't been sent
    }
}

void ChatHistory::handleDispatchedMessage(DispatchedMessageId dispatchId, RowId historyId)
{
    auto completedMessageIt = completedMessages.find(dispatchId);
    auto brokenMessageIt = brokenMessages.find(dispatchId);

    const auto isCompleted = completedMessageIt != completedMessages.end();
    const auto isBroken = brokenMessageIt != brokenMessages.end();
    assert(!(isCompleted && isBroken));

    if (isCompleted) {
        history->markAsDelivered(historyId);
        completedMessages.erase(completedMessageIt);
    } else if (isBroken) {
        history->markAsBroken(historyId, brokenMessageIt.value());
        brokenMessages.erase(brokenMessageIt);
    } else {
        dispatchedMessageRowIdMap.insert(dispatchId, historyId);
    }
}

void ChatHistory::completeMessage(DispatchedMessageId id)
{
    auto dispatchedMessageIt = dispatchedMessageRowIdMap.find(id);

    if (dispatchedMessageIt == dispatchedMessageRowIdMap.end()) {
        completedMessages.insert(id);
    } else {
        history->markAsDelivered(*dispatchedMessageIt);
        dispatchedMessageRowIdMap.erase(dispatchedMessageIt);
    }
}

void ChatHistory::breakMessage(DispatchedMessageId id, BrokenMessageReason reason)
{
    auto dispatchedMessageIt = dispatchedMessageRowIdMap.find(id);

    if (dispatchedMessageIt == dispatchedMessageRowIdMap.end()) {
        brokenMessages.insert(id, reason);
    } else {
        history->markAsBroken(*dispatchedMessageIt, reason);
        dispatchedMessageRowIdMap.erase(dispatchedMessageIt);
    }
}

bool ChatHistory::canUseHistory() const
{
    if (history == nullptr) {
        qWarning() << "History disabled: database did not open (history is null),"
                      " chat messages will NOT be saved to history";
        return false;
    }
    if (!history->isValid()) {
        qWarning() << "History disabled: database schema or connection is invalid,"
                      " chat messages will NOT be saved to history";
        return false;
    }
    if (!settings.getEnableLogging()) {
        qWarning() << "History disabled by settings (keep history is off),"
                      " chat messages will NOT be saved to history";
        return false;
    }
    return true;
}

/**
 * @brief Gets the initial chat log index for a sessionChatLog with 0 items loaded from history.
 * Needed to keep history indexes in sync with chat log indexes
 * @param[in] history
 * @param[in] f
 * @return Initial chat log index
 */
ChatLogIdx ChatHistory::getInitialChatLogIdx() const
{
    if (canUseHistory()) {
        return ChatLogIdx(history->getNumMessagesForChat(chat.getPersistentId()));
    }
    return ChatLogIdx(0);
}
