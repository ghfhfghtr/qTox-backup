#include "src/persistence/errorlogpath.h"
/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include <exception>
#include "sessionchatlog.h"
#include "voicemessagerecall.h"

#include "src/conferencelist.h"
#include "src/friendlist.h"
#include "src/model/conference.h"
#include "src/model/friend.h"
#include "src/model/messagemergejudge.h"
#include "src/net/friendcontrolprotocol.h"
#include "src/persistence/messageeditmanager.h"
#include "src/persistence/messageattachmentcleanup.h"

#include <QCryptographicHash>
#include <QDebug>
#include <QtGlobal>

namespace {

QSet<const SessionChatLog*>& liveSessionLogs()
{
    static auto* logs = new QSet<const SessionChatLog*>;
    return *logs;
}

constexpr QDate invalidDate;

static const char* lastItemContentTypeName(ChatLogItem::ContentType t)
{
    switch (t) {
    case ChatLogItem::ContentType::message:
        return "message";
    case ChatLogItem::ContentType::fileTransfer:
        return "fileTransfer";
    case ChatLogItem::ContentType::systemMessage:
        return "system";
    }
    return "unknown";
}

// 【自定义】计算消息ID（SHA256 前 8 字节 hex），与 GenericChatForm::computeMessageId 一致，
// 用于匹配编辑/撤回记录。
QString computeMsgId(const ToxPk& sender, const QString& content)
{
    const QString raw = sender.toString() + content;
    return QString::fromLatin1(
        QCryptographicHash::hash(raw.toUtf8(), QCryptographicHash::Sha256).toHex().left(16));
}

/**
 * This function allows us to compare between a Message and QDateTime.
 */
QDate toDate(const std::pair<const ChatLogIdx, ChatLogItem>& item)
{
    return item.second.getContentType() == ChatLogItem::ContentType::message
               ? item.second.getContentAsMessage().message.timestamp.date()
               : invalidDate;
}

/**
 * @brief The search types all can be represented as some regular expression. This function
 *   takes the input phrase and filter and generates the appropriate regular expression
 * @return Regular expression which finds the input
 */
QRegularExpression getRegexpForPhrase(const QString& phrase, FilterSearch filter)
{
    constexpr auto regexFlags = QRegularExpression::UseUnicodePropertiesOption;
    constexpr auto caseInsensitiveFlags = QRegularExpression::CaseInsensitiveOption;

    switch (filter) {
    case FilterSearch::Register:
        return QRegularExpression(QRegularExpression::escape(phrase), regexFlags);
    case FilterSearch::WordsOnly:
        return QRegularExpression(SearchExtraFunctions::generateFilterWordsOnly(phrase),
                                  caseInsensitiveFlags);
    case FilterSearch::RegisterAndWordsOnly:
        return QRegularExpression(SearchExtraFunctions::generateFilterWordsOnly(phrase), regexFlags);
    case FilterSearch::RegisterAndRegular:
        return QRegularExpression(phrase, regexFlags);
    case FilterSearch::Regular:
        return QRegularExpression(phrase, caseInsensitiveFlags);
    default:
        return QRegularExpression(QRegularExpression::escape(phrase), caseInsensitiveFlags);
    }
}

/**
 * @return True if the given status indicates no future updates will come in
 */
bool toxFileIsComplete(ToxFile::FileStatus status)
{
    switch (status) {
    case ToxFile::INITIALIZING:
    case ToxFile::PAUSED:
    case ToxFile::TRANSMITTING:
        return false;
    case ToxFile::CANCELED:
    case ToxFile::FINISHED:
    default:
        return true;
    case ToxFile::BROKEN:
        return false; // BROKEN 可能被断点续传恢复，保留条目
    }
}

std::map<ChatLogIdx, ChatLogItem>::const_iterator
firstItemAfterDate(QDate date, const std::map<ChatLogIdx, ChatLogItem>& items)
{
    return std::lower_bound(items.begin(), items.end(), date.startOfDay(),
                            [](const std::pair<const ChatLogIdx, ChatLogItem>& a,
                               const QDateTime& b) { return toDate(a) < b.date(); });
}

QString resolveToxPk(FriendList& friendList, ConferenceList& conferenceList, const ToxPk& pk)
{
    Friend* f = friendList.findFriend(pk);
    if (f != nullptr) {
        return f->getDisplayedName();
    }

    for (Conference* it : conferenceList.getAllConferences()) {
        QString res = it->resolveToxPk(pk);
        if (!res.isEmpty()) {
            return res;
        }
    }

    return pk.toString();
}
} // namespace

SessionChatLog::SessionChatLog(const ICoreIdHandler& coreIdHandler_, FriendList& friendList_,
                               ConferenceList& conferenceList_)
    : coreIdHandler(coreIdHandler_)
    , friendList{friendList_}
    , conferenceList{conferenceList_}
{
    liveSessionLogs().insert(this);
}

/**
 * @brief Alternate constructor that allows for an initial index to be set
 */
SessionChatLog::SessionChatLog(ChatLogIdx initialIdx, const ICoreIdHandler& coreIdHandler_,
                               FriendList& friendList_, ConferenceList& conferenceList_)
    : coreIdHandler(coreIdHandler_)
    , nextIdx(initialIdx)
    , friendList{friendList_}
    , conferenceList{conferenceList_}
{
    liveSessionLogs().insert(this);
}

SessionChatLog::~SessionChatLog()
{
    liveSessionLogs().remove(this);
}

QSet<QString> SessionChatLog::attachmentPathsToPreserve() const
{
    QSet<QString> paths;
    for (const auto* log : liveSessionLogs()) {
        for (const auto& entry : log->items) {
            if (entry.second.getContentType() != ChatLogItem::ContentType::fileTransfer)
                continue;
            const auto& file = entry.second.getContentAsFile().file;
            if (log == this && (file.status == ToxFile::FINISHED || file.status == ToxFile::CANCELED))
                continue;
            const auto path = MessageAttachmentCleanup::normalizedPath(file.filePath);
            if (!path.isEmpty())
                paths.insert(path);
        }
    }
    return paths;
}

QString SessionChatLog::resolveSenderNameFromSender(const ToxPk& sender)
{
    const bool isSelf = sender == coreIdHandler.getSelfPublicKey();
    const QString myNickName =
        coreIdHandler.getUsername().isEmpty() ? sender.toString() : coreIdHandler.getUsername();

    return isSelf ? myNickName : resolveToxPk(friendList, conferenceList, sender);
}

/* ==========================================================================
 * 占位项：未加载消息的安全兜底
 *
 * 背景：历史消息改为分页按需加载后，idx 区间会出现空洞（可见窗口只有
 * [loadedFirstIdx, nextIdx)，其余消息在 SQLite 里、尚未载入内存）。
 * 原实现在 idx 不存在时直接 std::terminate() —— 无异常、无日志、直接杀进程，
 * 分页后遍历到未加载 idx 必然踩中。
 *
 * 改为返回函数内静态占位项：调用方拿到的内容类型是 invalid，
 * 各处现有的 getContentType() == message 判断会自然跳过它，
 * 不需要给 12+ 处调用点逐个加判空。
 * ========================================================================== */
namespace {
/* 未加载消息的静态占位。
 *
 * 【崩溃根治】原来写成 `static const ChatLogItem placeholder{};` —— 函数内 static
 * 会在首次使用时把析构函数注册进 atexit，进程收尾时被销毁。而调用方拿到的
 * 只是一份 const 引用，完全不知道这份对象何时失效：会话清理/退出流程里
 * 仍会经 at() 取到占位项并继续使用，此时访问的是已析构对象，
 * 虚函数调用进 QtWidgets 触发 0xc0000005。
 * 带调试信息的构建给出的崩溃调用方正是本行。
 *
 * 改为故意泄漏的单例：只在首次使用时构造，进程退出不析构。
 * 占位项本身是只读的空对象，不析构不占可回收内存之外的任何代价，
 * 换来的是引用在任何阶段都保持有效。
 *
 * C++11 起局部静态初始化是线程安全的，多线程并发取用无需额外加锁。 */
const ChatLogItem& unloadedItemPlaceholder()
{
    static const ChatLogItem* const placeholder = new ChatLogItem{};
    return *placeholder;
}
} // namespace

const ChatLogItem& SessionChatLog::at(ChatLogIdx idx) const
{
    auto item = items.find(idx);
    if (item == items.end()) {
        /* 分页加载下这是正常情况：idx 落在当前窗口之外、消息仍在数据库里。
         * 限流告警，避免刷屏（遍历未加载区间时会成百上千次命中）。 */
        static thread_local int warnBudget = 5;
        if (warnBudget > 0) {
            --warnBudget;
            qWarning() << "SessionChatLog::at: idx" << idx.get()
                       << "不在当前加载窗口 [" << getFirstIdx().get() << "," << getNextIdx().get()
                       << ") 内，返回占位项";
        }
        return unloadedItemPlaceholder();
    }

    return item->second;
}

SearchResult SessionChatLog::searchForward(SearchPos startPos, const QString& phrase,
                                           const ParameterSearch& parameter) const
{
    if (startPos.logIdx >= getNextIdx()) {
        SearchResult res;
        res.found = false;
        return res;
    }

    auto currentPos = startPos;

    auto regexp = getRegexpForPhrase(phrase, parameter.filter);

    for (auto it = items.find(currentPos.logIdx); it != items.end(); ++it) {
        const auto& key = it->first;
        const auto& item = it->second;

        if (item.getContentType() != ChatLogItem::ContentType::message) {
            continue;
        }

        const auto& content = item.getContentAsMessage();

        auto match = regexp.globalMatch(content.message.content, 0);

        auto numMatches = 0;
        QRegularExpressionMatch lastMatch;
        while (match.isValid() && numMatches <= static_cast<int>(currentPos.numMatches)
               && match.hasNext()) {
            lastMatch = match.next();
            numMatches++;
        }

        if (numMatches > static_cast<int>(currentPos.numMatches)) {
            SearchResult res;
            res.found = true;
            res.pos.logIdx = key;
            res.pos.numMatches = numMatches;
            res.start = lastMatch.capturedStart();
            res.len = lastMatch.capturedLength();
            return res;
        }

        // After the first iteration we force this to 0 to search the whole
        // message
        currentPos.numMatches = 0;
    }

    // We should have returned from the above loop if we had found anything
    SearchResult ret;
    ret.found = false;
    return ret;
}

SearchResult SessionChatLog::searchBackward(SearchPos startPos, const QString& phrase,
                                            const ParameterSearch& parameter) const
{
    auto currentPos = startPos;
    auto regexp = getRegexpForPhrase(phrase, parameter.filter);
    auto startIt = items.find(currentPos.logIdx);

    // If we don't have it we'll start at the end
    if (startIt == items.end()) {
        if (items.empty()) {
            SearchResult ret;
            ret.found = false;
            return ret;
        }
        startIt = std::prev(items.end());
        startPos.numMatches = 0;
    }

    // Off by 1 due to reverse_iterator api
    auto rStartIt = std::reverse_iterator<decltype(startIt)>(std::next(startIt));
    auto rEnd = std::reverse_iterator<decltype(startIt)>(items.begin());

    for (auto it = rStartIt; it != rEnd; ++it) {
        const auto& key = it->first;
        const auto& item = it->second;

        if (item.getContentType() != ChatLogItem::ContentType::message) {
            continue;
        }

        const auto& content = item.getContentAsMessage();
        auto match = regexp.globalMatch(content.message.content, 0);

        auto numMatchesBeforePos = 0;
        QRegularExpressionMatch lastMatch;
        while (match.isValid() && match.hasNext()) {
            auto currentMatch = match.next();
            if (currentPos.numMatches == 0
                || static_cast<int>(currentPos.numMatches) > numMatchesBeforePos) {
                lastMatch = currentMatch;
                numMatchesBeforePos++;
            }
        }

        if ((numMatchesBeforePos < static_cast<int>(currentPos.numMatches) || currentPos.numMatches == 0)
            && numMatchesBeforePos > 0) {
            SearchResult res;
            res.found = true;
            res.pos.logIdx = key;
            res.pos.numMatches = numMatchesBeforePos;
            res.start = lastMatch.capturedStart();
            res.len = lastMatch.capturedLength();
            return res;
        }

        // After the first iteration we force this to 0 to search the whole
        // message
        currentPos.numMatches = 0;
    }

    // We should have returned from the above loop if we had found anything
    SearchResult ret;
    ret.found = false;
    return ret;
}

ChatLogIdx SessionChatLog::getFirstIdx() const
{
    if (items.empty()) {
        return nextIdx;
    }

    return items.begin()->first;
}

ChatLogIdx SessionChatLog::getNextIdx() const
{
    return nextIdx;
}

std::vector<IChatLog::DateChatLogIdxPair> SessionChatLog::getDateIdxs(const QDate& startDate,
                                                                      size_t maxDates) const
{
    std::vector<DateChatLogIdxPair> ret;
    auto dateIt = startDate;

    while (true) {
        auto it = firstItemAfterDate(dateIt, items);

        if (it == items.end()) {
            break;
        }

        ret.emplace_back(DateChatLogIdxPair{dateIt, it->first});

        dateIt = dateIt.addDays(1);
        if (startDate.daysTo(dateIt) > static_cast<long>(maxDates) && maxDates != 0) {
            break;
        }
    }

    return ret;
}

void SessionChatLog::addSystemMessage(const SystemMessage& message)
{
    auto messageIdx = nextIdx++;

    items.emplace(messageIdx, ChatLogItem(message));

    emit itemUpdated(messageIdx);
}

void SessionChatLog::removeMessage(ChatLogIdx idx)
{
    auto it = items.find(idx);
    if (it == items.end())
        return;

    // 清理 outgoingMessages 映射
    for (auto mapIt = outgoingMessages.begin(); mapIt != outgoingMessages.end(); ++mapIt) {
        if (mapIt.value() == idx) {
            outgoingMessages.erase(mapIt);
            break;
        }
    }

    // 清理文件传输跟踪
    currentFileTransfers.erase(
        std::remove_if(currentFileTransfers.begin(), currentFileTransfers.end(),
            [idx](const CurrentFileTransfer& ft) { return ft.idx == idx; }),
        currentFileTransfers.end());

    // 【崩溃修复】先通知视图层摘掉引用, 再销毁数据。
    // 原顺序是 items.erase(it) 先删 ChatLogItem, 然后才 emit itemRemoved。
    // 而 ChatWidget::onItemRemoved -> removeLines() -> layout() 期间,
    // 视口里还活着的 ChatLine 仍持有指向该 item 的引用, 读到的就是已析构对象
    // (实测日志里 delete 录音后立即出现 AVATAR_RENDER sender="" name="" colorSeedLen=0,
    //  随后进程硬崩, 无 Qt 异常输出)。
    // 语义上 emit 在前也更正确: 通知"这条要没了"时它还应该读得到内容。
    emit itemRemoved(idx);
    items.erase(it);
}

/* ==========================================================================
 * 组件：内存窗口回收（分页加载的卸载侧）
 *
 * 与 removeMessage() 的区别 —— 这是本函数存在的理由：
 *   removeMessage  用户可见的删除（阅后即焚），语义上消息不再存在；
 *   evictBefore    只是把内存还给数据库，消息随时可重新加载回来。
 * 因此这里**绝对不能动 nextIdx**：它是"下一条新消息的 idx"，
 * 也就是整个会话的游标，动了会让所有后续消息的索引全错。
 * ========================================================================== */
/* 【根治·清空后消息复活】清空内存消息与相关状态。
 * 数据库已由 ChatHistory::clearAllMessages 按 chat_id 整会话删除，
 * 因此这里可以连同传输状态、待回执映射一并清理。 */
void SessionChatLog::clearAll()
{
    items.clear();
    currentFileTransfers.clear();
    outgoingMessages.clear();

    /* 索引游标必须一并归位 —— 这是最关键的一步。
     *
     * nextIdx 是独立成员，不随 items.clear() 自动重置；
     * 只清 items 的话 getNextIdx() 仍返回旧的 8，
     * 界面照样把旧消息渲染出来，"清空"等于没做。
     *
     * 归 0 而不是归 initialIdx：ChatHistory::getInitialChatLogIdx() 返回的是
     * "数据库里当前的消息条数"，清空数据库后它就是 0。
     * 若归到旧的 initialIdx，内存坐标与数据库坐标就此错位，
     * 后续历史加载/新消息的 idx 全部对不上 —— 那比不清空更糟。
     */
    nextIdx = ChatLogIdx(0);
}

size_t SessionChatLog::evictBefore(ChatLogIdx beforeIdx)
{
    if (items.empty() || beforeIdx <= getFirstIdx()) {
        return 0;
    }

    /* 不能卸载正在传输中的文件：其状态只在内存里(currentFileTransfers)，
     * 卸载后 UI 会失去进度显示，重新加载也拿不回实时状态。 */
    const auto isActiveTransfer = [this](ChatLogIdx idx) {
        return std::any_of(currentFileTransfers.begin(), currentFileTransfers.end(),
                           [idx](const CurrentFileTransfer& ft) { return ft.idx == idx; });
    };

    const ChatLogIdx firstEvicted = beforeIdx;

    /* items 是 std::map(有序)，erase-begin 循环天然按 idx 升序卸载 */
    while (!items.empty()) {
        const auto it = items.begin();
        if (it->first >= beforeIdx) {
            break;
        }
        const ChatLogIdx idx = it->first;
        if (isActiveTransfer(idx)) {
            /* 命中活跃传输：该传输的 idx 更早，把边界前移到它之前，
             * 不再卸载更早的消息（保留一小段窗口）。 */
            beforeIdx = idx;
            break;
        }

        /* 待发送消息(outgoingMessages)里的条目若被卸载，收到回执时
         * find(idx) 会落空导致状态无法更新，同样跳过。
         * 用显式迭代而非 std::any_of：QMap::const_iterator 的 value_type 是
         * QPair<const DispatchedMessageId, ChatLogIdx>，泛型 lambda 在
         * MSVC/mingw 下推导不稳，实测报"no member named 'value'"。 */
        bool pendingSend = false;
        for (auto it = outgoingMessages.cbegin(); it != outgoingMessages.cend(); ++it) {
            if (it.value() == idx) {
                pendingSend = true;
                break;
            }
        }

        if (pendingSend) {
            break;
        }

        items.erase(it);
    }

    const ChatLogIdx newFirst = getFirstIdx();
    if (newFirst <= firstEvicted) {
        return 0;
    }

    const size_t evicted = static_cast<size_t>(newFirst.get() - firstEvicted.get());
    qDebug().nospace() << "[PagedLog] 卸载内存窗口: [" << firstEvicted.get() << ","
                       << newFirst.get() << ") 共" << evicted << "条, 当前窗口 ["
                       << newFirst.get() << "," << nextIdx.get() << ") 保留"
                       << items.size() << "条";

    emit itemsEvicted(firstEvicted, evicted);
    return evicted;
}

void SessionChatLog::insertCompleteMessageAtIdx(ChatLogIdx idx, const ToxPk& sender,
                                                QString senderName, const ChatLogMessage& message)
{
    auto item = ChatLogItem(sender, senderName, message);

    assert(message.state == MessageState::complete);

    // 【重要】此处刻意不做长文分段合并。
    // ChatHistory 的整体架构假设「数据库第 N 行 ↔ ChatLogIdx N」严格一一对应
    // （getMessagesForChat 按 idx 区间取行、nextIdx 顺序分配、ChatWidget 按连续区间取项）。
    // 在此合并会跳过当前 idx 的插入、让索引出现空洞，上述假设随即失效，
    // 实测表现为：进入主界面停留数秒后硬崩溃（无 Qt 异常输出）。
    // 合并只能在展示层做（见 ChatWidget 侧规划），不能改动存储层的索引连续性。
    // 判据仍统一由 MessageMergeJudge 提供，避免两处标准漂移。

    // 【输入优化】移除批量历史插入的逐条诊断日志：生产环境下每条消息都写一行 qDebug
    // 会导致切换历史消息多的会话时 I/O 阻塞数百毫秒（曾刷出 2 万行日志）。仅在索引冲突时保留警告。
    const auto existing = items.find(idx);
    if (existing != items.end()) {
        qWarning().nospace() << "[InsLog] idx=" << idx.get()
                             << " CONFLICT: size=" << items.size()
                             << " content=" << message.message.content.left(60);
    }
    items.emplace(idx, std::move(item));
}

void SessionChatLog::insertIncompleteMessageAtIdx(ChatLogIdx idx, const ToxPk& sender,
                                                  QString senderName, const ChatLogMessage& message,
                                                  DispatchedMessageId dispatchId)
{
    auto item = ChatLogItem(sender, senderName, message);

    assert(message.state == MessageState::pending);

    items.emplace(idx, std::move(item));
    outgoingMessages.insert(dispatchId, idx);
}

void SessionChatLog::insertBrokenMessageAtIdx(ChatLogIdx idx, const ToxPk& sender,
                                              QString senderName, const ChatLogMessage& message)
{
    auto item = ChatLogItem(sender, senderName, message);

    assert(message.state == MessageState::broken);

    items.emplace(idx, std::move(item));
}

void SessionChatLog::insertFileAtIdx(ChatLogIdx idx, const ToxPk& sender, QString senderName,
                                     const ChatLogFile& file)
{
    auto item = ChatLogItem(sender, senderName, file);

    items.emplace(idx, std::move(item));
}

void SessionChatLog::insertSystemMessageAtIdx(ChatLogIdx idx, SystemMessage message)
{
    auto item = ChatLogItem(std::move(message));

    items.emplace(idx, std::move(item));
}

/**
 * @brief Inserts message data into the chat log buffer
 * @note Owner of SessionChatLog is in charge of attaching this to the appropriate IMessageDispatcher
 *
 * 注意：长消息在发送端由 MessageProcessor 拆分成多条独立的 tox 消息逐条发出；
 * 接收端自然收到同样多条独立消息。两端都不做"分片合并"，保证每条消息的
 * 内容、时间戳在两端完全一致，从而 computeMsgId 一致，编辑/撤回才能命中远端的条目。
 */
void SessionChatLog::onMessageReceived(const ToxPk& sender, const Message& message)
{
    // 【自定义】持久化编辑/撤回记录：收到消息时检查是否命中已持久化的编辑/撤回指令，
    // 用于离线补发历史消息后也能正确反映最新编辑/撤回状态。
    // 注意：同一发送者、同一内容的消息会得到相同 msgId，因此只有当新消息的
    // 时间戳不晚于被撤回/被编辑目标消息的时间戳时才应用，避免后续"同样内容"
    // 的新消息被误判为已撤回/被错误替换，导致聊天里出现空消息。
    const QStringList candidateIds =
        FriendControlProtocol::candidateIds(sender.toString(), message.content, message.messageId);
    const auto editState = MessageEditManager::getInstance().getAny(candidateIds);
    if (editState.found && editState.remembered && editState.recalled
        && MessageEditManager::matchesTargetTime(message.timestamp, editState)) {
        qDebug().nospace() << "[MsgFilter] drop recalled dup sender=" << sender.toString()
                              << " msgTs=" << message.timestamp.toString(Qt::ISODate)
                              << " tarTs=" << editState.targetTime.toString(Qt::ISODate)
                              << " content=" << message.content.left(80);
            return; // 撤回消息不显示
    } else if (editState.found && editState.remembered && editState.recalled) {
        // 时间戳更晚的同内容新消息：正常显示，视为新的独立消息
        qDebug().nospace() << "[MsgFilter] keep newer same-content sender=" << sender.toString()
                          << " msgTs=" << message.timestamp.toString(Qt::ISODate)
                          << " tarTs=" << editState.targetTime.toString(Qt::ISODate)
                          << " content=" << message.content.left(80);
    }

    // 【修复长文消息被拆成多个气泡】发送方 model/message.cpp 的 processOutgoingMessage()
    // 会调 splitMessage() 把超过 toxcore 单条消息上限(Core::getMaxMessageSize(),
    // 由 tox_max_message_length() - 50 得来)的文本切成多条。接收方因此拿到 N 条独立
    // 消息 -> 日志里 N 项 -> 渲染成 N 个气泡, 与发送方本地回显的单个长气泡对不上。
    // 这里在入日志前把分段并回一条, 合并发生在日志层, 渲染/存储/选中/导出均无需改动。
    //
    // 判据必须是"前一段是否被上限截断", 而不是时间戳:
    //   message.cpp:98 processIncomingCoreMessage() 对每条收到的消息各自调用
    //   QDateTime::currentDateTime() 赋时间戳 —— 时间戳是接收端本地逐条赋的, 不走线传输。
    //   实测(用户日志 13:06) 长文分成 idx=244/245/246 三段到达, 三者时间戳必然不同,
    //   任何基于"时间戳相同"的判据都永远不命中(第一次实现就栽在这里, MsgMerge 计数为 0)。
    //
    // splitMessage 只在超过上限时才截断, 所以"前一段字节数贴近上限"等价于
    // "前一段必然还有后续分段"。这个判据只会漏合并(例如原文靠前的换行导致首段很短),
    // 不会误合并 —— 误合并会把两条真人独立消息粘成一条, 那是不可接受的。
    // 【诊断】无条件打印, 用来一锤定音: 若这行都不出现, 说明实收消息根本没走
    // SessionChatLog::onMessageReceived, 合并代码位置就是错的; 若出现, 直接对照
    // gapMs / lastBytes / 各条件位 就能看出是哪一条判据不成立, 不必再猜。
    if (qtoxDiagLogEnabled()) {
        int dbgLastBytes = -1;
        qint64 dbgGap = -1;
        const char* dbgType = "no-last-item";
        if (!items.empty()) {
            auto it = std::prev(items.end());
            dbgType = lastItemContentTypeName(it->second.getContentType());
            if (it->second.getContentType() == ChatLogItem::ContentType::message) {
                dbgLastBytes = it->second.getContentAsMessage().message.content.toUtf8().size();
                dbgGap = it->second.getTimestamp().msecsTo(message.timestamp);
            }
        }
        qDebug().nospace() << "[MsgMergeDiag] enter sender=" << sender.toString()
                          << " isAction=" << (message.isAction ? 1 : 0)
                          << " self=" << (sender == coreIdHandler.getSelfPublicKey() ? 1 : 0)
                          << " myBytes=" << message.content.toUtf8().size()
                          << " lastType=" << dbgType
                          << " lastSender="
                          << (items.empty() ? QStringLiteral("-")
                                            : std::prev(items.end())->second.getSender().toString())
                          << " lastBytes=" << dbgLastBytes
                          << " gapMs=" << dbgGap;
    }

    if (!message.isAction && !items.empty()) {
        auto lastIt = std::prev(items.end());
        ChatLogItem& lastItem = lastIt->second;
        if (lastItem.getContentType() == ChatLogItem::ContentType::message
            && lastItem.getSender() == sender) {
            ChatLogMessage& lastMsg = lastItem.getContentAsMessage();
            // 判据全部委托给 MessageMergeJudge，勿在本函数内另立标准：
            // 实时接收与历史重载必须共用同一套判据，否则会出现
            // "刚收到已合并、重启后又变回分段" 的两端不一致。
            if (MessageMergeJudge::shouldMerge(lastItem.getSender(),
                                               sender,
                                               lastMsg.message.content,
                                               lastItem.getTimestamp(),
                                               lastMsg.message.isAction,
                                               lastMsg.message.isEdited,
                                               message)) {
                const int lastBytes = lastMsg.message.content.toUtf8().size();
                lastMsg.message.content += message.content;
                qDebug().nospace()
                    << "[MsgMerge]"
                    << MessageMergeJudge::describe(lastItem.getSender(),
                                                   lastItem.getTimestamp().msecsTo(message.timestamp),
                                                   lastBytes,
                                                   lastMsg.message.content.toUtf8().size())
                    << "idx=" << lastIt->first.get();
                emit itemUpdated(lastIt->first);
                return; // 已并入上一条, 不再新增日志项
            }
        }
    }

    auto messageIdx = nextIdx++;

    ChatLogMessage chatLogMessage;
    chatLogMessage.state = MessageState::complete;
    chatLogMessage.message = message;
    // 【自定义】命中编辑/表情回应记录：替换内容、恢复表情并标记已编辑
    MessageEditManager::applyToMessage(editState, chatLogMessage.message, chatLogMessage.state);
    items.emplace(messageIdx, ChatLogItem(sender, resolveSenderNameFromSender(sender), chatLogMessage));

    emit itemUpdated(messageIdx);
}

/**
 * @brief Inserts message data into the chat log buffer
 * @note Owner of SessionChatLog is in charge of attaching this to the appropriate IMessageDispatcher
 */
void SessionChatLog::onMessageSent(DispatchedMessageId id, const Message& message)
{
    const ToxPk selfPk = coreIdHandler.getSelfPublicKey();

    // 【自定义】持久化编辑/撤回：发送时同样检查（本地编辑后重启，消息重放时匹配）。
    // 时间戳不晚于被撤回目标时才丢弃，避免后续同内容新消息被误拦。
    const QStringList candidateIds =
        FriendControlProtocol::candidateIds(selfPk.toString(), message.content, message.messageId);
    const auto editState = MessageEditManager::getInstance().getAny(candidateIds);
    if (editState.found && editState.remembered && editState.recalled
        && MessageEditManager::matchesTargetTime(message.timestamp, editState)) {
        return;
    }

    auto messageIdx = nextIdx++;

    ChatLogMessage chatLogMessage;
    chatLogMessage.state = MessageState::pending;
    chatLogMessage.message = message;
    MessageEditManager::applyToMessage(editState, chatLogMessage.message, chatLogMessage.state);
    const QString selfName = resolveSenderNameFromSender(selfPk);
    items.emplace(messageIdx, ChatLogItem(selfPk, selfName, chatLogMessage));

    outgoingMessages.insert(id, messageIdx);

    emit itemUpdated(messageIdx);
}

/**
 * @brief Marks the associated message as complete and notifies any listeners
 * @note Owner of SessionChatLog is in charge of attaching this to the appropriate IMessageDispatcher
 */
void SessionChatLog::onMessageComplete(DispatchedMessageId id)
{
    auto chatLogIdxIt = outgoingMessages.find(id);

    if (chatLogIdxIt == outgoingMessages.end()) {
        qWarning() << "Failed to find outgoing message";
        return;
    }

    const auto& chatLogIdx = *chatLogIdxIt;
    auto messageIt = items.find(chatLogIdx);

    if (messageIt == items.end()) {
        qWarning() << "Failed to look up message in chat log";
        return;
    }

    messageIt->second.getContentAsMessage().state = MessageState::complete;

    emit itemUpdated(messageIt->first);
}

void SessionChatLog::onMessageBroken(DispatchedMessageId id, BrokenMessageReason reason)
{
    std::ignore = reason;
    auto chatLogIdxIt = outgoingMessages.find(id);

    if (chatLogIdxIt == outgoingMessages.end()) {
        qWarning() << "Failed to find outgoing message";
        return;
    }

    const auto& chatLogIdx = *chatLogIdxIt;
    auto messageIt = items.find(chatLogIdx);

    if (messageIt == items.end()) {
        qWarning() << "Failed to look up message in chat log";
        return;
    }

    // NOTE: Reason for broken message not currently shown in UI, but it could be
    messageIt->second.getContentAsMessage().state = MessageState::broken;

    emit itemUpdated(messageIt->first);
}

/**
 * @brief Updates file state in the chat log
 * @note The files need to be pre-filtered for the current chat since we do no validation
 * @note This should be attached to any CoreFile signal that fits the signature
 */
void SessionChatLog::onFileUpdated(const ToxPk& sender, const ToxFile& file)
{
    if (VoiceMessageRecall::recalled(sender, file)) return;
    // 先按 fileNum 匹配（常规路径）
    auto fileIt =
        std::find_if(currentFileTransfers.begin(), currentFileTransfers.end(),
                     [&](const CurrentFileTransfer& transfer) { return transfer.file == file; });

    // 【修复】二次匹配提前到"新建条目"之前：断点续传/重发可能换了 fileNum，
    // 同一 resumeFileId 必须归属同一条目，否则接收方会重复显示卡死的"传输中"旧条目
    if (fileIt == currentFileTransfers.end() && !file.resumeFileId.isEmpty()) {
        fileIt = std::find_if(
            currentFileTransfers.begin(), currentFileTransfers.end(),
            [&](const CurrentFileTransfer& transfer) {
                return !transfer.file.resumeFileId.isEmpty()
                       && transfer.file.resumeFileId == file.resumeFileId;
            });
    }

    // 暂时禁用从历史 items 复用，避免误把新传输当成旧传输
    // if (fileIt == currentFileTransfers.end() && !file.resumeFileId.isEmpty()) {
    //     for (auto& item : items) {
    //         if (item.second.getContentType() != ChatLogItem::ContentType::fileTransfer) {
    //             continue;
    //         }
    //         auto& storedFile = item.second.getContentAsFile().file;
    //         if (storedFile.resumeFileId != file.resumeFileId
    //             || storedFile.status == ToxFile::FINISHED) {
    //             continue;
    //         }
    //         CurrentFileTransfer adopted{item.first, file};
    //         currentFileTransfers.push_back(adopted);
    //         fileIt = currentFileTransfers.end() - 1;
    //         break;
    //     }
    // }

    qDebug() << "[FT_DEBUG] SessionChatLog::onFileUpdated status=" << file.status << "name=" << file.fileName << "resume=" << file.resumeFileId.toHex().left(8) << "fileNum=" << file.fileNum;
    ChatLogIdx messageIdx;
    if (fileIt == currentFileTransfers.end()) {
        // 对于任何文件传输事件，如果还没跟踪，就创建条目（尤其是发送方）
        CurrentFileTransfer currentTransfer;
        currentTransfer.file = file;
        currentTransfer.idx = nextIdx++;
        currentFileTransfers.push_back(currentTransfer);

        const auto chatLogFile = ChatLogFile{QDateTime::currentDateTime(), file};
        items.emplace(currentTransfer.idx,
                      ChatLogItem(sender, resolveSenderNameFromSender(sender), chatLogFile));
        messageIdx = currentTransfer.idx;
        qDebug() << "[FT_DEBUG] SessionChatLog created new item idx=" << messageIdx.get();
    } else if (fileIt != currentFileTransfers.end()) {
        messageIdx = fileIt->idx;
        fileIt->file = file;
        const auto itemIt = items.find(messageIdx);
        if (itemIt == items.end()) {
            // 【防御】聊天条目已被移除（如历史重载/阅后即焚）但传输仍在跟踪：
            // 直接丢弃本次更新，避免 items.at() 抛异常导致 std::terminate
            qWarning() << "SessionChatLog::onFileUpdated: no chat item for idx" << messageIdx.get()
                       << ", dropping file update";
            if (toxFileIsComplete(file.status)) {
                currentFileTransfers.erase(fileIt);
            }
            return;
        }
        itemIt->second.getContentAsFile().file = file;
    } else {
        return; // 完全匹配不上，丢弃
    }

    if (fileIt != currentFileTransfers.end() && toxFileIsComplete(file.status)) {
        currentFileTransfers.erase(fileIt);
    }

    emit itemUpdated(messageIdx);
}

bool SessionChatLog::hasTrackedFileTransfer(const ToxFile& file) const
{
    // 活跃传输：fileNum 命中，或同 resumeFileId（续传换过 fileNum）
    for (const auto& transfer : currentFileTransfers) {
        if (transfer.file == file) {
            return true;
        }
        if (!file.resumeFileId.isEmpty() && !transfer.file.resumeFileId.isEmpty()
            && transfer.file.resumeFileId == file.resumeFileId) {
            return true;
        }
    }
    return false;
}

void SessionChatLog::onFileTransferRemotePausedUnpaused(const ToxPk& sender, const ToxFile& file,
                                                        bool /*paused*/)
{
    onFileUpdated(sender, file);
}

void SessionChatLog::onFileTransferBrokenUnbroken(const ToxPk& sender, const ToxFile& file,
                                                  bool /*broken*/)
{
    onFileUpdated(sender, file);
}
