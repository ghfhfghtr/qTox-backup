/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "conferencemessagedispatcher.h"
#include "src/persistence/errorlogpath.h"

#include "src/persistence/iconferencesettings.h"

#include <QtCore>

ConferenceMessageDispatcher::ConferenceMessageDispatcher(Conference& g_, MessageProcessor processor_,
                                                         ICoreIdHandler& idHandler_,
                                                         ICoreConferenceMessageSender& messageSender_,
                                                         const IConferenceSettings& conferenceSettings_)
    : conference(g_)
    , processor(processor_)
    , idHandler(idHandler_)
    , messageSender(messageSender_)
    , conferenceSettings(conferenceSettings_)
{
    processor.enableMentions();
}

std::pair<DispatchedMessageId, DispatchedMessageId>
ConferenceMessageDispatcher::sendMessage(bool isAction, const QString& content,
                                         const QString& replyToId, const QString& replyContent,
                                         const QString& replySenderName)
{
    const auto firstMessageId = nextMessageId;

    // 【自定义】长文本折叠：不拆分，整条存入ChatLog
    auto messageId = nextMessageId++;

    Message message;
    message.isAction = isAction;
    message.content = content;
    message.timestamp = QDateTime::currentDateTime();
    message.replyToId = replyToId;
    message.replyContent = replyContent;
    message.replySenderName = replySenderName;

    /* 【修复·自己发的消息别人收不到】
     *
     * 原实现用"群成员数 > 1"当作"可以发送"的闸门。这个判断修正过多次仍然不可靠：
     * 成员表一旦和 toxcore 内部状态不同步（重新入群后旧成员成了幽灵、新成员尚未确认，
     * 本地能看到的成员数就会缩到只剩自己），闸门直接判假，消息既不发给任何人、
     * 也不进离线补发队列 —— 界面上却已经显示成"自己发出去了"，
     * 于是出现"我这边看着发出去了，对方一条也收不到"。
     *
     * 发送与否属于协议层的事，界面层不该代它做决定：这里一律交给协议层，
     * 由 toxcore 决定投递给谁；"一个成员都不在线"时的本地缓存由核心层统一处理。
     */
    const auto splitMsgs = processor.processOutgoingMessage(isAction, content);
    qDebug().nospace() << "[GrpLog] SEND_DISPATCH grp=" << conference.getId()
                       << " parts=" << splitMsgs.size()
                       << " realPeers=" << conference.getRealPeersCount()
                       << " members=" << conference.getPeersCount();
    for (auto& part : splitMsgs) {
        if (part.isAction) {
            messageSender.sendConferenceAction(conference.getId(), part.content);
        } else {
            messageSender.sendConferenceMessage(conference.getId(), part.content);
        }
    }

    emit messageSent(messageId, message);
    emit messageComplete(messageId);

    return std::make_pair(firstMessageId, messageId);
}

/**
 * @brief Processes and dispatches received message from toxcore
 * @param[in] sender
 * @param[in] isAction True if is action
 * @param[in] content Message content
 */
void ConferenceMessageDispatcher::onMessageReceived(const ToxPk& sender, bool isAction,
                                                     const QString& content,
                                                     const QString& replyToId,
                                                     const QString& replyContent,
                                                     const QString& replySenderName,
                                                     const QString& messageId,
                                                     const QDateTime& originalTimestamp)
{
    QtoxDiagnosticScope diagnostic("群消息分发", conference.getId(), this);
    const bool isSelf = sender == idHandler.getSelfPublicKey();

    qtoxDiagnosticTrace("[GroupDiagnostic]", "分发检查 自己消息=%d 字符数=%lld",
                        isSelf, static_cast<long long>(content.size()));
    if (isSelf) {
        diagnostic.stage("过滤自己的回声消息");
        return;
    }

    diagnostic.stage("检查屏蔽与重复消息");
    if (conferenceSettings.getBlockList().contains(sender.toString())) {
        qDebug().nospace() << "[GrpLog] MSG_FILTERED reason=blocked"
                           << " pk=" << sender.toString().left(16)
                           << " grp=" << conference.getPersistentId().toString().left(16);
        qDebug() << "onConferenceMessageReceived: Filtered:" << sender.toString();
        return;
    }

    // 协议编号按发送者判重；历史回放由历史层去重，不以内容猜测重复消息。
    if (!messageId.isEmpty()) {
        // NGC 消息编号属于发送者，不同成员可以拥有相同编号。
        const QString key = sender.toString() + QLatin1Char(':') + messageId;
        if (recentMessageIds.contains(key)) {
            qDebug().nospace() << "[GrpLog] MSG_FILTERED reason=dupMsgId"
                               << " pk=" << sender.toString().left(16)
                               << " msgId=" << messageId;
            return;
        }
        recentMessageIds.insert(key);
        recentMessageOrder.enqueue(key);
        if (recentMessageOrder.size() > 800)
            recentMessageIds.remove(recentMessageOrder.dequeue());
    }

    diagnostic.stage("处理消息内容及排版元数据");
    Message msg = processor.processIncomingCoreMessage(isAction, content);
    if (originalTimestamp.isValid()) msg.timestamp = originalTimestamp;
    // 【自定义修复】把群聊引用回复的元数据挂到正文本体上，显示为正文上方引用卡片
    msg.replyToId = replyToId;
    msg.replyContent = replyContent;
    msg.replySenderName = replySenderName;
    // 【跨端ID修复】不设置 msg.messageId（留空），让 getItemMessageId 回退到
    // computeMessageId（SHA256 = sender_pk + content），与发送端一致，确保编辑/撤回跨端匹配。
    // messageId 参数仅用于去重（recentMessageIds），不写入消息本体。
    diagnostic.stage("通知历史、消息区和桌面通知");
    emit messageReceived(sender, std::move(msg));
}
