/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#pragma once

#include "forwardtypes.h"

#include "src/model/ichatlog.h"

#include <QString>

class QObject;

namespace Forward {

/**
 * @brief 从聊天记录中提取"待转发条目"
 *
 * 职责单一：**只负责把聊天记录里的消息变成 Entry 快照**，不做界面、不做发送。
 * 提取时机由调用方决定，必须在"用户点击那条消息"的当下立刻提取，
 * 之后即使聊天记录分页装入、历史回收、重排，条目内容也不会变。
 */
class EntryBuilder
{
public:
    /**
     * @brief 提取单条消息
     *
     * @param chatLog 聊天记录
     * @param idx 目标消息索引
     * @param unknownSenderName 发送者名取不到时的兜底文案
     * @return 提取成功返回条目；不是普通消息、已撤回、内容为空时返回空
     */
    [[nodiscard]] static Entry fromChatLog(const IChatLog& chatLog, ChatLogIdx idx,
                                           const QString& unknownSenderName);

    /**
     * @brief 提取选中的多条消息
     *
     * 自动跳过撤回与空内容条目，并按索引去重、保持原有顺序。
     *
     * @param chatLog 聊天记录
     * @param idxs 选中的消息索引列表
     * @param unknownSenderName 发送者名取不到时的兜底文案
     * @param limit 最多提取多少条，防止一次转发过多导致卡顿
     */
    [[nodiscard]] static EntryList fromChatLogSelection(const IChatLog& chatLog,
                                                        const QList<ChatLogIdx>& idxs,
                                                        const QString& unknownSenderName,
                                                        int limit);
};

} // namespace Forward