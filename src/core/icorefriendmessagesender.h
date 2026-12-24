/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "receiptnum.h"

#include <QString>

#include <cstdint>

class ICoreFriendMessageSender
{
public:
    ICoreFriendMessageSender() = default;
    virtual ~ICoreFriendMessageSender();
    ICoreFriendMessageSender(const ICoreFriendMessageSender&) = default;
    ICoreFriendMessageSender& operator=(const ICoreFriendMessageSender&) = default;
    ICoreFriendMessageSender(ICoreFriendMessageSender&&) = default;
    ICoreFriendMessageSender& operator=(ICoreFriendMessageSender&&) = default;
    virtual bool sendAction(uint32_t friendId, const QString& action, ReceiptNum& receipt) = 0;
    virtual bool sendMessage(uint32_t friendId, const QString& message, ReceiptNum& receipt) = 0;
    virtual void sendFriendReply(uint32_t friendId, const QString& replyToId,
                                 const QString& replyContent) = 0;
    /* 好友上线后，补发离线期间缓存的自定义帧（撤回/编辑/引用回复）。
     * 必须先于普通消息重发调用，保证"先回复帧、后正文本体"的顺序。 */
    virtual void flushQueuedCustomFrames(uint32_t friendId) = 0;
};
