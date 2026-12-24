/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2021 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "src/chatlog/chatline.h"
#include "src/model/ichatlog.h"

#include <QDateTime>

#include <functional>
#include <map>
#include <vector>

/**
 * Helper class to keep track of what we're currently rendering and in what order
 * Some constraints that may not be obvious
 *   * Rendered views are not always contiguous. When we clear the chat log
 *   ongoing file transfers are not removed or else we would have no way to stop
 *   them. If history is loaded after this point then we could actually be
 *   inserting elements both before and in the middle of our existing rendered
 *   items
 *   * We need to be able to go from ChatLogIdx to rendered row index. E.g. if
 *   an SQL query is made for search, we need to map the result back to the
 *   displayed row to send it
 *   * We need to be able to map rows back to ChatLogIdx in order to decide where
 *   to insert newly added messages
 *   * Not all rendered lines will have an associated ChatLogIdx, date lines for
 *   example are not clearly at any ChatLogIdx
 *   * Need to track date messages to ensure that if messages are inserted above
 *   the current position the date line is moved appropriately
 *
 * The class is designed to be used like a vector over the currently rendered
 * items, but with some tweaks for ensuring items tied to the current view are
 * moved correctly (selection indexes, removal of associated date lines,
 * mappings of ChatLogIdx -> ChatLine::Ptr, etc.)
 */
class ChatLineStorage
{

    struct IdxInfo
    {
        size_t linePos;
        QDateTime timestamp;
    };
    using Lines_t = std::vector<ChatLine::Ptr>;
    using DateLineMap_t = std::map<ChatLine::Ptr, QDateTime>;
    using IdxInfoMap_t = std::map<ChatLogIdx, IdxInfo>;

public:
    // Types to conform with other containers
    using size_type = Lines_t::size_type;
    using reference = Lines_t::reference;
    using const_reference = Lines_t::const_reference;
    using const_iterator = Lines_t::const_iterator;
    using iterator = Lines_t::iterator;


public:
    iterator insertChatMessage(ChatLogIdx idx, QDateTime timestamp, ChatLine::Ptr line);
    iterator insertDateLine(QDateTime timestamp, ChatLine::Ptr line);

    ChatLogIdx firstIdx() const
    {
        return idxInfoMap.begin()->first;
    }

    ChatLogIdx lastIdx() const
    {
        return idxInfoMap.rbegin()->first;
    }

    bool contains(ChatLogIdx idx) const
    {
        return idxInfoMap.contains(idx);
    }

    bool contains(QDateTime timestamp) const;
    bool contains(ChatLine::Ptr line) const;
    int syncDateLines(const std::function<ChatLine::Ptr(const QDateTime&)>& createDateLine,
                      const std::function<void(const ChatLine::Ptr&)>& onRemoved);

    /**
     * @brief 查看最前面是否为"孤立日期行"
     *
     * 【分页回收后的清理】聊天记录分页加载时会把超出窗口的最旧消息还给数据库，
     * 但位于它们前面的那条日期行不会跟着走，于是留在最前面成了孤行：
     * 它标记的那一天的消息已经不在窗口里，表现为顶部冒出一条与下面消息
     * 对不上的日期，甚至出现两条日期行紧挨着。
     *
     * 判定：最前面是日期行，且它后面紧跟的要么也是日期行、要么根本没有内容 ——
     * 说明它没有引领任何一条消息，就是孤行。
     *
     * @return 孤行指针；最前面不是孤行时返回空
     */
    ChatLine::Ptr frontOrphanedDateLine() const;

    /**
     * @brief 移除最前面的孤立日期行
     *
     * 必须与 frontOrphanedDateLine() 配对使用：先取出指针把它从场景里摘掉
     * （否则会留下一个画在场景上的残影），再调用本函数把它从存储里删掉。
     * 删除后所有消息行的行号会前移一位，调用方随后需要重新排版。
     */
    void popFrontDateLine();

    iterator find(ChatLogIdx idx);
    iterator find(ChatLine::Ptr line);
    ChatLogIdx getIdx(ChatLine::Ptr line) const;  // 从行反查 ChatLogIdx（仅对带索引的消息行有效）

    /* operator[] 一律委托给带边界检查的 at()。
     *
     * 全仓有十几处用 (*chatLineStorage)[...] 取行，逐个改判空既漏得掉
     * 又会把防护散得到处都是；这里把边界检查收在存储组件内部，
     * 所有取行点自动受保护。越界或索引失步时返回空 Ptr，
     * 由调用方既有的判空分支跳过 —— 以前拿到的是垃圾指针，判空根本挡不住。 */
    ChatLine::Ptr operator[](size_type idx) const
    {
        return at(idx);
    }

    ChatLine::Ptr operator[](ChatLogIdx idx) const
    {
        return at(idx);
    }

    /* 【崩溃根治·统一出口】带边界检查的取行。
     *
     * 复现路径：某好友消息区清屏 -> 再点该好友 -> 必崩，异常码 0xc0000005。
     *
     * 机制：clear() 擦除行时，idxInfoMap 里记录的 linePos 与 lines 实际下标
     * 可能失步（erase 的等价行查找是按 linePos 扫描一个按 idx 有序的 map，
     * 一旦不满足"idx 顺序即下标顺序"就会算错位置）。随后 operator[](ChatLogIdx)
     * 用这个错位下标去取 lines[idx]，**越界读到垃圾 shared_ptr**，
     * .get() 出来就是个野指针，崩在 ChatLine::getContent 入口。
     *
     * 之前各处只判 nullptr，而越界取到的是垃圾值不是空指针，判空挡不住。
     * 因此把边界检查收进存储组件：所有取行走这里，越界一律返回空 Ptr，
     * 由调用方既有的判空分支跳过。这样一个函数管住全部取行点，
     * 不用再逐个调用点加防护。
     */
    ChatLine::Ptr at(size_type idx) const
    {
        if (idx >= lines.size()) {
            return ChatLine::Ptr();
        }
        return lines[idx];
    }

    ChatLine::Ptr at(ChatLogIdx idx) const
    {
        auto it = idxInfoMap.find(idx);
        if (it == idxInfoMap.end()) {
            return ChatLine::Ptr();
        }

        const auto pos = it->second.linePos;
        if (pos < 0 || static_cast<size_type>(pos) >= lines.size()) {
            /* 索引与实际下标失步：宁可当作没有这一行，也不能越界取野指针 */
            return ChatLine::Ptr();
        }
        return lines[static_cast<size_type>(pos)];
    }

    size_type size() const
    {
        return lines.size();
    }

    iterator begin()
    {
        return lines.begin();
    }
    iterator end()
    {
        return lines.end();
    }

    bool empty() const
    {
        return lines.empty();
    }

    bool hasIndexedMessage() const
    {
        return !idxInfoMap.empty();
    }

    void clear()
    {
        idxInfoMap.clear();
        dateMap.clear();
        return lines.clear();
    }

    reference front()
    {
        return lines.front();
    }
    reference back()
    {
        return lines.back();
    }

    void erase(ChatLogIdx idx);
    iterator erase(iterator it);

private:
    iterator equivalentLineIterator(IdxInfoMap_t::iterator it);

    IdxInfoMap_t::iterator equivalentInfoIterator(iterator it);

    IdxInfoMap_t::iterator infoIteratorForIdx(ChatLogIdx idx_);

    iterator adjustItForDate(iterator it, QDateTime timestamp);

    void incrementLinePosAfter(IdxInfoMap_t::iterator it);
    void decrementLinePosAfter(IdxInfoMap_t::iterator it);
    bool shouldRemovePreviousLine(iterator prevIt, iterator it);

    std::vector<ChatLine::Ptr> lines;
    std::map<ChatLine::Ptr, QDateTime> dateMap;
    IdxInfoMap_t idxInfoMap;
};
