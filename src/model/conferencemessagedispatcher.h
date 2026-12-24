/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once
#include <QQueue>

#include "src/core/icoreconferencemessagesender.h"
#include "src/core/icoreidhandler.h"
#include "src/model/conference.h"
#include "src/model/imessagedispatcher.h"
#include "src/model/message.h"

#include <QObject>
#include <QString>

class IConferenceSettings;

class ConferenceMessageDispatcher : public IMessageDispatcher
{
    Q_OBJECT
public:
    ConferenceMessageDispatcher(Conference& g_, MessageProcessor processor, ICoreIdHandler& idHandler,
                                ICoreConferenceMessageSender& messageSender,
                                const IConferenceSettings& conferenceSettings);

    std::pair<DispatchedMessageId, DispatchedMessageId> sendMessage(bool isAction,
                                                                    const QString& content,
                                                                    const QString& replyToId = {},
                                                                    const QString& replyContent = {},
                                                                    const QString& replySenderName =
                                                                        {}) override;

    void onMessageReceived(const ToxPk& sender, bool isAction, const QString& content,
                           const QString& replyToId = {},
                           const QString& replyContent = {},
                           const QString& replySenderName = {},
                           const QString& messageId = {},
                           const QDateTime& originalTimestamp = {});

private:
    Conference& conference;
    MessageProcessor processor;
    ICoreIdHandler& idHandler;
    ICoreConferenceMessageSender& messageSender;
    const IConferenceSettings& conferenceSettings;
    DispatchedMessageId nextMessageId{0};
    // 【自定义修复】近期收到的 NGC 稳定消息 ID 去重：掉线重连/多端中继下，
    // 同一条群消息可能被多次投递，按稳定 messageId 只放行一次，杜绝"上一条重播"。
    QSet<QString> recentMessageIds;
    QQueue<QString> recentMessageOrder;

};
