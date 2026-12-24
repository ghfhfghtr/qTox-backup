/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "friendmessagedispatcher.h"

#include "src/model/status.h"
#include "src/persistence/errorlogpath.h"

#include <QDateTime>
#include <QTimer>

FriendMessageDispatcher::FriendMessageDispatcher(Friend& f_, MessageProcessor processor_,
                                                 ICoreFriendMessageSender& messageSender_)
    : f(f_)
    , messageSender(messageSender_)
    , processor(processor_)
{
    connect(&f, &Friend::onlineOfflineChanged, this,
            &FriendMessageDispatcher::onFriendOnlineOfflineChanged);
}

/**
 * @see IMessageDispatcher::sendMessage
 */
std::pair<DispatchedMessageId, DispatchedMessageId>
FriendMessageDispatcher::sendMessage(bool isAction, const QString& content,
                                     const QString& replyToId, const QString& replyContent,
                                     const QString& replySenderName)
{
    // 【诊断】发送 dispatch：打印内容与时间，与 [SentLog] 对照，确认引用回复是否走进发送链路
    qtoxDiagnosticEvent("单聊", "消息进入发送调度", QStringLiteral("好友=%1 字符数=%2 引用消息=%3")
        .arg(f.getId()).arg(content.size()).arg(!replyToId.isEmpty()), 2000);
    const auto firstId = nextMessageId;
    // 【自定义】长文本折叠：不拆分消息，整条存入ChatLog，由sendCoreProcessedMessage在发送时拆分
    auto messageId = nextMessageId++;
    auto onOfflineMsgComplete = getCompletionFn(messageId);

    Message message;
    message.isAction = isAction;
    message.content = content;
    message.timestamp = QDateTime::currentDateTime();
    message.replyToId = replyToId;
    message.replyContent = replyContent;
    message.replySenderName = replySenderName;

    sendProcessedMessage(message, onOfflineMsgComplete);
    emit messageSent(messageId, message);
    return std::make_pair(firstId, messageId);
}

/**
 * @brief Handles received message from toxcore
 * @param[in] isAction True if action message
 * @param[in] content Unprocessed toxcore message
 */
void FriendMessageDispatcher::onMessageReceived(bool isAction, const QString& content,
                                                 const QString& replyToId,
                                                 const QString& replyContent,
                                                 const QString& replySenderName)
{
    Message msg = processor.processIncomingCoreMessage(isAction, content);
    msg.replyToId = replyToId;
    msg.replyContent = replyContent;
    msg.replySenderName = replySenderName;
    const QString msgId = msg.messageId;
    // 【诊断】接收 dispatch：打印 reply 元数据，确认接收侧是否配对成功
    qtoxDiagnosticEvent("单聊", "消息完成接收处理", QStringLiteral("好友=%1 字符数=%2 引用消息=%3")
        .arg(f.getId()).arg(content.size()).arg(!replyToId.isEmpty()), 2000);
    emit messageReceived(f.getPublicKey(), std::move(msg));
}

/**
 * @brief Handles received receipt from toxcore
 * @param[in] receipt receipt id
 */
void FriendMessageDispatcher::onReceiptReceived(ReceiptNum receipt)
{
    offlineMsgEngine.onReceiptReceived(receipt);
}

/**
 * @brief Handles status change for friend
 * @note Parameters just to fit slot api
 */
void FriendMessageDispatcher::onFriendOnlineOfflineChanged(const ToxPk& friendPk, bool isOnline)
{
    std::ignore = friendPk;
    if (isOnline) {
        // 好友上线：先补发离线期间缓存的撤回/编辑/回复引用帧，
        // 保证"先回复帧、后正文本体"的顺序，再重发普通消息
        messageSender.flushQueuedCustomFrames(f.getId());
        auto unsentMessages = offlineMsgEngine.removeAllMessages();
        // 【优化】逐条发送，每条间隔50ms，避免离线消息风暴导致toxcore发送队列溢出
        for (int i = 0; i < static_cast<int>(unsentMessages.size()); ++i) {
            auto& msg = unsentMessages[i];
            if (i == 0) {
                sendCoreProcessedMessage(msg.message, msg.callback);
            } else {
                QTimer::singleShot(i * 50, this, [this, m = std::move(msg)]() mutable {
                    sendCoreProcessedMessage(m.message, m.callback);
                });
            }
        }
    }
}

/**
 * @brief Clears all currently outgoing messages
 */
void FriendMessageDispatcher::clearOutgoingMessages()
{
    offlineMsgEngine.removeAllMessages();
}


void FriendMessageDispatcher::sendProcessedMessage(const Message& message,
                                                   OfflineMsgEngine::CompletionFn onOfflineMsgComplete)
{
    if (!Status::isOnline(f.getStatus())) {
        // 好友离线：存入离线队列，等上线后自动重发
        offlineMsgEngine.addUnsentMessage(message, onOfflineMsgComplete);
        return;
    }

    sendCoreProcessedMessage(message, onOfflineMsgComplete);
}


void FriendMessageDispatcher::sendCoreProcessedMessage(const Message& message,
                                                       OfflineMsgEngine::CompletionFn onOfflineMsgComplete)
{
    auto receipt = ReceiptNum();

    const uint32_t friendId = f.getId();

    auto sendFn = message.isAction ? std::mem_fn(&ICoreFriendMessageSender::sendAction)
                                   : std::mem_fn(&ICoreFriendMessageSender::sendMessage);

    // 【自定义】长文本折叠：在Core发送层按协议限制拆分，但ChatLog侧是整条消息
    auto splitMsgs = processor.processOutgoingMessage(message.isAction, message.content);
    // 空回调：中间拆分部分不需要触发 messageComplete
    const OfflineMsgEngine::CompletionFn noopCb = [](bool) {};
    for (int idx = 0; idx < splitMsgs.size(); ++idx) {
        auto& part = splitMsgs[idx];
        if (idx == 0) {
            part.replyToId = message.replyToId;
            part.replyContent = message.replyContent;
            part.replySenderName = message.replySenderName;
        }
        const bool isLastPart = (idx == splitMsgs.size() - 1);
        auto callback = isLastPart ? onOfflineMsgComplete : noopCb;

        if (!part.replyToId.isEmpty()) {
            messageSender.sendFriendReply(friendId, part.replyToId, part.replyContent);
        }

        const auto messageSent = sendFn(messageSender, friendId, part.content, receipt);

        if (messageSent) {
            offlineMsgEngine.addSentCoreMessage(receipt, part, callback);
        } else {
            qWarning() << "消息发送失败, 已放入离线队列等待重试. 好友:" << friendId
                       << " 消息长度:" << part.content.size();
            offlineMsgEngine.addUnsentMessage(part, callback);
        }
    }
}

OfflineMsgEngine::CompletionFn FriendMessageDispatcher::getCompletionFn(DispatchedMessageId messageId)
{
    return [this, messageId](bool success) {
        if (success) {
            emit messageComplete(messageId);
        } else {
            // For now we know the only reason we can fail after giving to the
            // offline message engine is due to a reduced extension set
            emit messageBroken(messageId, BrokenMessageReason::unsupportedExtensions);
        }
    };
}
