/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "forwardentry.h"

#include "src/model/chatlogitem.h"

#include <algorithm>

namespace Forward {

namespace {

/** 时间显示格式：月-日 时:分，够定位且不占地方 */
const QString kTimeFormat = QStringLiteral("MM-dd HH:mm");

/**
 * @brief 判断该索引是否落在已加载窗口内
 *
 * 聊天记录分页加载后，窗口外的索引取到的是占位项，
 * 直接用会拿到空内容。这里先按窗口边界挡掉。
 */
bool isIndexLoaded(const IChatLog& chatLog, ChatLogIdx idx)
{
    if (idx < chatLog.getFirstIdx() || idx >= chatLog.getNextIdx()) {
        return false;
    }
    return true;
}

} // namespace

Entry EntryBuilder::fromChatLog(const IChatLog& chatLog, ChatLogIdx idx,
                                const QString& unknownSenderName)
{
    Entry entry;

    if (!isIndexLoaded(chatLog, idx)) {
        return entry;
    }

    const ChatLogItem& item = chatLog.at(idx);

    // 只转发普通文本消息：文件/图片走的是"转发文件"另一条链路
    if (item.getContentType() != ChatLogItem::ContentType::message) {
        return entry;
    }

    const ChatLogMessage& msg = item.getContentAsMessage();

    // 已撤回的消息不再转发
    if (msg.message.isRecalled) {
        return entry;
    }

    entry.content = msg.message.content;
    if (!entry.isValid()) {
        return entry;
    }

    entry.sender = item.getDisplayName();
    if (entry.sender.isEmpty()) {
        entry.sender = unknownSenderName;
    }

    entry.time = item.getTimestamp().toString(kTimeFormat);

    return entry;
}

EntryList EntryBuilder::fromChatLogSelection(const IChatLog& chatLog, const QList<ChatLogIdx>& idxs,
                                             const QString& unknownSenderName, int limit)
{
    EntryList entries;
    entries.reserve(qMin(idxs.size(), static_cast<qsizetype>(limit)));

    for (const ChatLogIdx& idx : idxs) {
        if (entries.size() >= limit) {
            break;
        }
        Entry entry = fromChatLog(chatLog, idx, unknownSenderName);
        if (!entry.isValid()) {
            continue;
        }
        entries.append(std::move(entry));
    }

    return entries;
}

} // namespace Forward