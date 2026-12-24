/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <utility>

#include "src/conferencelist.h"
#include "src/friendlist.h"
#include "src/model/chatlogitem.h"
#include "src/model/systemmessage.h"
#include "src/widget/searchtypes.h"
#include "util/strongtype.h"

using ChatLogIdx =
    NamedType<size_t, struct ChatLogIdxTag, Orderable, UnderlyingAddable, UnitlessSubtractable, Incrementable>;
Q_DECLARE_METATYPE(ChatLogIdx)

struct SearchPos
{
    // Index to the chat log item we want
    ChatLogIdx logIdx;
    // Number of matches we've had. This is always number of matches from the
    // start even if we're searching backwards.
    size_t numMatches{0};

    bool operator==(const SearchPos& other) const
    {
        return tie() == other.tie();
    }

    bool operator!=(const SearchPos& other) const
    {
        return tie() != other.tie();
    }

    bool operator<(const SearchPos& other) const
    {
        return tie() < other.tie();
    }

    std::tuple<ChatLogIdx, size_t> tie() const
    {
        return std::tie(logIdx, numMatches);
    }
};

struct SearchResult
{
    bool found{false};
    SearchPos pos;
    size_t start{0};
    size_t len{0};

    // This is unfortunately needed to shoehorn our API into the highlighting
    // API of above classes. They expect to re-search the same thing we did
    // for some reason
    QRegularExpression exp;
};

class IChatLog : public QObject
{
    Q_OBJECT
public:
    ~IChatLog() override = default;

    /**
     * @brief Returns reference to item at idx
     * @param[in] idx
     * @return Variant type referencing either a ToxFile or Message
     * @note 分页加载后 idx 可能不在内存窗口内（消息仍在数据库）。此时返回一个
     *       内容类型为 invalid 的静态占位项，**不再终止进程**。
     *       调用方应通过 getFirstIdx()/getNextIdx() 判定 idx 是否有效。
     */
    virtual const ChatLogItem& at(ChatLogIdx idx) const = 0;

    /**
     * @brief searches forwards through the chat log until phrase is found according to parameter
     * @param[in] startIdx inclusive start idx
     * @param[in] phrase phrase to find (may be modified by parameter)
     * @param[in] parameter search parameters
     */
    virtual SearchResult searchForward(SearchPos startIdx, const QString& phrase,
                                       const ParameterSearch& parameter) const = 0;

    /**
     * @brief searches backwards through the chat log until phrase is found according to parameter
     * @param[in] startIdx inclusive start idx
     * @param[in] phrase phrase to find (may be modified by parameter)
     * @param[in] parameter search parameters
     */
    virtual SearchResult searchBackward(SearchPos startIdx, const QString& phrase,
                                        const ParameterSearch& parameter) const = 0;

    /**
     * @brief The underlying chat log instance may not want to start at 0
     * @return Current first valid index to call at() with
     */
    virtual ChatLogIdx getFirstIdx() const = 0;

    /**
     * @return current last valid index to call at() with
     */
    virtual ChatLogIdx getNextIdx() const = 0;

    struct DateChatLogIdxPair
    {
        QDate date;
        ChatLogIdx idx;
    };

    /**
     * @brief Gets indexes for each new date starting at startDate
     * @param[in] startDate date to start searching from
     * @param[in] maxDates maximum number of dates to be returned
     */
    virtual std::vector<DateChatLogIdxPair> getDateIdxs(const QDate& startDate,
                                                        size_t maxDates) const = 0;

    /**
     * @brief Inserts a system message at the end of the chat
     * @param[in] message systemMessage to insert
     */
    virtual void addSystemMessage(const SystemMessage& message) = 0;

    /**
     * @brief Removes a message from the chat log (in-memory + UI)
     * @param[in] idx Index of the message to remove
     * @note 阅后即焚功能：从内存日志和UI中移除指定消息
     */
    virtual void removeMessage(ChatLogIdx idx) = 0;

    /**
     * @brief 清空本会话全部消息（数据库 + 内存）
     *
     * 【修复·清空后消息复活】菜单"清空消息"原先只清界面显示，
     * 数据库记录原封不动；对方随后发来一条消息触发历史同步，
     * 已清空的内容就被重新拉回界面，用户以为清空无效。
     *
     * 放到接口上而不是在界面层各自实现，是为了"能清空"这件事
     * 由日志组件统一负责：谁调用都一样，界面层不碰数据库细节。
     *
     * @return 实际清除的消息条数；不支持时返回 0；数据库清空失败返回 size_t 最大值
     */
    virtual size_t clearAllMessages() { return 0; }

    /**
     * @brief 卸载窗口中 idx 之前（含）的消息，仅释放内存，数据仍在数据库
     * @param[in] beforeIdx 该 idx 之前的消息都会被卸载
     * @return 实际卸载的消息数量
     * @note 分页加载的内存回收路径。与 removeMessage() 的区别：
     *       removeMessage 是用户可见的删除（阅后即焚），会同步 DB；
     *       evictBefore 只是把内存还给 DB，随时可重新加载，不得改动 nextIdx。
     */
    virtual size_t evictBefore(ChatLogIdx beforeIdx) = 0;

    /**
     * @brief 该日志是否支持分页加载历史
     * @return true 表示实现了 loadOlderMessages()，UI 可以启用向上滚动加载
     * @note 分页能力属于「具体实现」而非基类契约：只有 ChatHistory 能访问
     *       history 数据库去取更早的消息，SessionChatLog(纯内存) 不能。
     *       原来的 dynamic_cast<ChatHistory*> 探测在测试里走不到分页分支
     *       (测试用 MockChatLog)，导致分页代码完全未被覆盖；改成显式能力查询后，
     *       测试桩可以声明自己有分页能力，从而真正测到这条路径。
     */
    virtual bool supportsPagedHistory() const { return false; }

    /**
     * @brief 把更早的一批历史消息装回内存
     * @param[in] pageSize 要加载的条数上限
     * @return 实际加载的条数；0 表示没有更早的可加载
     * @pre supportsPagedHistory() 为 true
     * @note 与 evictBefore() 成对使用
     */
    virtual size_t loadOlderMessages(size_t pageSize) { Q_UNUSED(pageSize) return 0; }

signals:
    void itemUpdated(ChatLogIdx idx);

    /**
     * @brief Emitted after a message has been removed from the log
     * @param[in] idx Index of the removed message
     * @note 阅后即焚：通知UI层移除对应消息的渲染行
     */
    void itemRemoved(ChatLogIdx idx);

    /**
     * @brief Emitted after messages before @p idx were unloaded from memory
     * @param[in] firstIdx 第一个被卸载的 idx
     * @param[in] count 卸载数量
     * @note 分页加载：通知 UI 层把对应渲染行也一并移除。数据仍在数据库，
     *       向上滚动时可重新加载，与 itemRemoved() 的语义不同。
     */
    void itemsEvicted(ChatLogIdx firstIdx, size_t count);

};

