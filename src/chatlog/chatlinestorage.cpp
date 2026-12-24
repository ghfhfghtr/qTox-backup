/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2020-2021 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "chatlinestorage.h"

#include <QDebug>

ChatLineStorage::iterator ChatLineStorage::insertChatMessage(ChatLogIdx idx, QDateTime timestamp,
                                                             ChatLine::Ptr line)
{
    if (idxInfoMap.contains(idx)) {
        qWarning() << "Index is already rendered, not updating";
        return lines.end();
    }

    auto linePosIncrementIt = infoIteratorForIdx(idx);

    auto insertionPoint = equivalentLineIterator(linePosIncrementIt);
    insertionPoint = adjustItForDate(insertionPoint, timestamp);

    insertionPoint = lines.insert(insertionPoint, line);

    // All indexes after the insertion have to be incremented by one
    incrementLinePosAfter(linePosIncrementIt);

    // Newly inserted index is insertinPoint - start
    IdxInfo info;
    info.linePos = std::distance(lines.begin(), insertionPoint);
    info.timestamp = timestamp;
    idxInfoMap[idx] = info;

    return insertionPoint;
}

ChatLineStorage::iterator ChatLineStorage::insertDateLine(QDateTime timestamp, ChatLine::Ptr line)
{
    // Assume we only need to render one date line per date. I.e. this does
    // not handle the case of
    // * Message inserted Jan 3
    // * Message inserted Jan 4
    // * Message inserted Jan 3
    // In this case the second "Jan 3" message will appear to have been sent
    // on Jan 4
    // As of right now this should not be a problem since all items should
    // be sent/received in order. If we ever implement sender timestamps and
    // the sender screws us by changing their time we may need to revisit this
    auto idxMapIt =
        std::find_if(idxInfoMap.begin(), idxInfoMap.end(), [&](const IdxInfoMap_t::value_type& v) {
            return timestamp <= v.second.timestamp;
        });

    auto insertionPoint = equivalentLineIterator(idxMapIt);
    insertionPoint = adjustItForDate(insertionPoint, timestamp);

    insertionPoint = lines.insert(insertionPoint, line);

    // All indexes after the insertion have to be incremented by one
    incrementLinePosAfter(idxMapIt);

    dateMap[line] = timestamp;

    return insertionPoint;
}

bool ChatLineStorage::contains(QDateTime timestamp) const
{
    auto it = std::find_if(dateMap.begin(), dateMap.end(),
                           [&](DateLineMap_t::value_type v) { return v.second == timestamp; });

    return it != dateMap.end();
}

ChatLine::Ptr ChatLineStorage::frontOrphanedDateLine() const
{
    if (lines.empty()) {
        return nullptr;
    }

    const ChatLine::Ptr& first = lines.front();

    // 最前面必须是一条日期行
    if (!dateMap.contains(first)) {
        return nullptr;
    }

    // 后面紧跟的也是日期行，或压根没有内容 —— 说明这条没有引领任何消息
    if (lines.size() == 1 || dateMap.contains(lines[1])) {
        return first;
    }

    return nullptr;
}

void ChatLineStorage::popFrontDateLine()
{
    if (lines.empty()) {
        return;
    }

    dateMap.erase(lines.front());
    lines.erase(lines.begin());

    // 删的是最前面，所有消息行的行号都要前移一位
    if (!idxInfoMap.empty()) {
        decrementLinePosAfter(idxInfoMap.begin());
    }
}

ChatLineStorage::iterator ChatLineStorage::find(ChatLogIdx idx)
{
    auto infoIt = infoIteratorForIdx(idx);
    if (infoIt == idxInfoMap.end()) {
        return lines.end();
    }

    return lines.begin() + infoIt->second.linePos;
}

ChatLineStorage::iterator ChatLineStorage::find(ChatLine::Ptr line)
{
    return std::find(lines.begin(), lines.end(), line);
}

/* 从聊天行反查 ChatLogIdx */
ChatLogIdx ChatLineStorage::getIdx(ChatLine::Ptr line) const
{
    auto it = std::find(lines.begin(), lines.end(), line);
    if (it == lines.end()) {
        return ChatLogIdx();
    }
    const size_t linePos = std::distance(lines.begin(), it);
    for (const auto& pair : idxInfoMap) {
        if (pair.second.linePos == linePos) {
            return pair.first;
        }
    }
    return ChatLogIdx();
}

void ChatLineStorage::erase(ChatLogIdx idx)
{
    auto linePosDecrementIt = infoIteratorForIdx(idx);
    auto lineIt = equivalentLineIterator(linePosDecrementIt);

    erase(lineIt);
}

ChatLineStorage::iterator ChatLineStorage::erase(iterator it)
{
    auto prevIt = it;

    do {
        it = prevIt;

        auto infoIterator = equivalentInfoIterator(it);
        auto dateMapIt = dateMap.find(*it);

        if (dateMapIt != dateMap.end()) {
            dateMap.erase(dateMapIt);
        }

        if (infoIterator != idxInfoMap.end()) {
            infoIterator = idxInfoMap.erase(infoIterator);
            decrementLinePosAfter(infoIterator);
        }

        it = lines.erase(it);

        if (it > lines.begin()) {
            prevIt = std::prev(it);
        } else {
            prevIt = lines.end();
        }
    } while (shouldRemovePreviousLine(prevIt, it));

    return it;
}

ChatLineStorage::iterator ChatLineStorage::equivalentLineIterator(IdxInfoMap_t::iterator it)
{
    if (it == idxInfoMap.end()) {
        return lines.end();
    }

    return std::next(lines.begin(), it->second.linePos);
}

ChatLineStorage::IdxInfoMap_t::iterator ChatLineStorage::equivalentInfoIterator(iterator it)
{
    auto idx = static_cast<size_t>(std::distance(lines.begin(), it));
    auto equivalentIt =
        std::find_if(idxInfoMap.begin(), idxInfoMap.end(),
                     [&](const IdxInfoMap_t::value_type& v) { return v.second.linePos >= idx; });

    return equivalentIt;
}

ChatLineStorage::IdxInfoMap_t::iterator ChatLineStorage::infoIteratorForIdx(ChatLogIdx idx_)
{
    // If lower_bound proves to be expensive for appending we can try
    // special casing when idx > idxToLineMap.rbegin()->first

    // If we find an exact match we return that index, otherwise we return
    // the first item after it. It's up to the caller to check if there's an
    // exact match first
    auto it = std::lower_bound(idxInfoMap.begin(), idxInfoMap.end(), idx_,
                               [](const IdxInfoMap_t::value_type& v, ChatLogIdx idx) {
                                   return v.first < idx;
                               });

    return it;
}

ChatLineStorage::iterator ChatLineStorage::adjustItForDate(iterator it, QDateTime timestamp)
{
    // Continuously move back until either
    // 1. The dateline found is earlier than our timestamp
    // 2. There are no more datelines
    while (it > lines.begin()) {
        auto possibleDateIt = it - 1;
        auto dateIt = dateMap.find(*possibleDateIt);
        if (dateIt == dateMap.end()) {
            break;
        }

        if (dateIt->second > timestamp) {
            it = possibleDateIt;
        } else {
            break;
        }
    }

    return it;
}

void ChatLineStorage::incrementLinePosAfter(IdxInfoMap_t::iterator inputIt)
{
    for (auto it = inputIt; it != idxInfoMap.end(); ++it) {
        it->second.linePos++;
    }
}

void ChatLineStorage::decrementLinePosAfter(IdxInfoMap_t::iterator inputIt)
{
    // All indexes after the insertion have to be incremented by one
    for (auto it = inputIt; it != idxInfoMap.end(); ++it) {
        it->second.linePos--;
    }
}

bool ChatLineStorage::shouldRemovePreviousLine(iterator prevIt, iterator it)
{
    return prevIt != lines.end() &&     // Previous iterator is valid
           dateMap.contains(*prevIt) && // Previous iterator is a date line
           (it == lines.end() ||        // Previous iterator is the last line
            dateMap.contains(*it)       // Adjacent date lines
           );
}

bool ChatLineStorage::contains(ChatLine::Ptr line) const
{
    return std::find(lines.cbegin(), lines.cend(), line) != lines.cend();
}

int ChatLineStorage::syncDateLines(const std::function<ChatLine::Ptr(const QDateTime&)>& createDateLine,
                                   const std::function<void(const ChatLine::Ptr&)>& onRemoved)
{
    int earliestChanged = -1;
    auto markChanged = [&](int pos) {
        if (pos >= 0 && (earliestChanged < 0 || pos < earliestChanged)) {
            earliestChanged = pos;
        }
    };

    // 先建立 linePos -> timestamp 索引，按从上到下顺序核对日期分割线与相邻消息的日期是否一致。
    QDate prevDay;
    size_t i = 0;
    while (i < lines.size()) {
        const ChatLine::Ptr& cur = lines[i];
        auto dateIt = dateMap.find(cur);
        if (dateIt != dateMap.end()) {
            // 找紧随其后的第一条非日期消息，核对它的日期是否正好是该日期行且与前一条不同天。
            QDate nextMsgDay;
            for (size_t j = i + 1; j < lines.size(); ++j) {
                if (dateMap.contains(lines[j])) {
                    break;
                }
                auto infoIt = std::find_if(idxInfoMap.begin(), idxInfoMap.end(),
                                           [&](const IdxInfoMap_t::value_type& v) {
                                               return v.second.linePos == j;
                                           });
                if (infoIt != idxInfoMap.end() && infoIt->second.timestamp.isValid()) {
                    nextMsgDay = infoIt->second.timestamp.date();
                }
                break;
            }
            const QDate headerDay = dateIt->second.date();
            if (!nextMsgDay.isValid() || headerDay != nextMsgDay || headerDay == prevDay) {
                ChatLine::Ptr removed = cur;
                dateMap.erase(dateIt);
                auto decIt = equivalentInfoIterator(lines.begin() + static_cast<ptrdiff_t>(i));
                lines.erase(lines.begin() + static_cast<ptrdiff_t>(i));
                decrementLinePosAfter(decIt);
                markChanged(static_cast<int>(i));
                if (onRemoved) {
                    onRemoved(removed);
                }
                continue;
            }
            ++i;
            continue;
        }

        auto infoIt = std::find_if(idxInfoMap.begin(), idxInfoMap.end(),
                                   [&](const IdxInfoMap_t::value_type& v) {
                                       return v.second.linePos == i;
                                   });
        if (infoIt != idxInfoMap.end() && infoIt->second.timestamp.isValid()) {
            const QDate msgDay = infoIt->second.timestamp.date();
            if (msgDay != prevDay) {
                bool hasHeaderAbove = false;
                if (i > 0) {
                    auto prevDateIt = dateMap.find(lines[i - 1]);
                    hasHeaderAbove = (prevDateIt != dateMap.end() && prevDateIt->second.date() == msgDay);
                }
                if (!hasHeaderAbove && createDateLine) {
                    const QDateTime dayStart = msgDay.startOfDay();
                    ChatLine::Ptr header = createDateLine(dayStart);
                    auto incIt = equivalentInfoIterator(lines.begin() + static_cast<ptrdiff_t>(i));
                    lines.insert(lines.begin() + static_cast<ptrdiff_t>(i), header);
                    incrementLinePosAfter(incIt);
                    dateMap[header] = dayStart;
                    markChanged(static_cast<int>(i));
                    prevDay = msgDay;
                    i += 2;
                    continue;
                }
            }
            prevDay = msgDay;
        }
        ++i;
    }
    return earliestChanged;
}
