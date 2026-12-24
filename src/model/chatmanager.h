/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 * Copyright © 2014-2019 by The qTox Project Contributors
 */

#pragma once

#include "src/core/conferenceid.h"
#include "src/core/receiptnum.h"
#include "src/core/toxpk.h"
#include "src/model/conferencemessagedispatcher.h"
#include "src/model/friendmessagedispatcher.h"
#include "src/model/message.h"

#include <QMap>
#include <QObject>
#include <QTimer>

#include <memory>

class ChatHistory;
class Conference;
class ConferenceList;
class ConferenceRoom;
class Core;
class Friend;
class FriendChatroom;
class FriendList;
class IChatLog;
class IDialogsManager;
class Profile;
class Settings;

class ChatManager : public QObject
{
    Q_OBJECT

public:
    ChatManager(Profile& profile, Settings& settings, FriendList& friendList,
                ConferenceList& conferenceList, IDialogsManager* dialogsManager,
                QObject* parent = nullptr);

    void connectToCore(Core& core);

    FriendMessageDispatcher* getFriendDispatcher(const ToxPk& friendPk) const;
    ChatHistory* getFriendChatLog(const ToxPk& friendPk) const;
    std::shared_ptr<FriendChatroom> getFriendChatroom(const ToxPk& friendPk) const;
    ConferenceMessageDispatcher* getConferenceDispatcher(const ConferenceId& id) const;
    IChatLog* getConferenceChatLog(const ConferenceId& id) const;
    // 【自定义修改】群聊 ChatLog 的具体类型（用于插入文件传输条目）
    ChatHistory* getConferenceChatHistory(const ConferenceId& id) const;
    std::shared_ptr<ConferenceRoom> getConferenceRoom(const ConferenceId& id) const;

    MessageProcessor::SharedParams& getSharedMessageProcessorParams();

    void removeFriend(const ToxPk& friendPk);
    void removeConference(const ConferenceId& conferenceId);
    void removeFriendModel(const ToxPk& friendPk);
    void removeConferenceModel(const ConferenceId& conferenceId);

signals:
    void friendAdded(Friend* f, std::shared_ptr<FriendChatroom> chatroom,
                     std::shared_ptr<FriendMessageDispatcher> dispatcher,
                     std::shared_ptr<ChatHistory> chatLog);
    void friendRemoved(const ToxPk& friendPk);
    void conferenceAdded(Conference* c, std::shared_ptr<ConferenceRoom> chatroom,
                         std::shared_ptr<ConferenceMessageDispatcher> dispatcher,
                         std::shared_ptr<IChatLog> chatLog);
    void conferenceRemoved(const ConferenceId& conferenceId);
    void conferenceNeedsName(const ConferenceId& conferenceId);
    // 【自定义】自己离线后重连回群（Conference 已存在）时发出，用于触发离线消息补发
    void conferenceRejoined(const ConferenceId& conferenceId);

private slots:
    void onFriendAdded(uint32_t friendId, const ToxPk& friendPk);
    void onFriendStatusChanged(uint32_t friendId, Status::Status status);
    void onFriendStatusMessageChanged(uint32_t friendId, const QString& message);
    void onFriendUsernameChanged(uint32_t friendId, const QString& username);
    // 【自定义】连接方式（直连/中继）转存到 Friend，供建立侧栏信号格
    void onFriendConnectionTypeChanged(uint32_t friendId, int connectionType);

    void onFriendMessageReceived(uint32_t friendId, const QString& message, bool isAction);
    void onReceiptReceived(uint32_t friendId, ReceiptNum receipt);
    void onConferenceMessageReceived(uint32_t conferenceNum, uint32_t peerNum,
                                     const QString& message, bool isAction,
                                     const QString& messageId, const ToxPk& author);

    void onEmptyConferenceCreated(uint32_t conferenceNum, const ConferenceId& id, const QString& title);
    void onConferenceJoined(uint32_t conferenceNum, const ConferenceId& id,
                            const QString& conferenceName = QString());
    void onConferencePeerlistChanged(uint32_t conferenceNum);
    // 【自定义·退出原因透传】成员真退出（退群/被踢）时立即从名单移除
    void onConferencePeerRemoved(uint32_t conferenceNum, const ToxPk& peerPk, const QString& name);
    void onConferencePeerNameChanged(uint32_t conferenceNum, const ToxPk& peerPk,
                                     const QString& newName);
    void onConferenceTitleChanged(uint32_t conferenceNum, const QString& author, const QString& title);
    // 【自定义修复】定期刷新所有群成员列表，防止 toxcore 回调遗漏导致退群成员残留在详情页
    void refreshAllConferencePeerLists();

private:
    Conference* createConference(uint32_t conferenceNum, const ConferenceId& conferenceId,
                                 const QString& joinName = QString());

    Profile& profile;
    Core* core = nullptr;
    Settings& settings;
    FriendList& friendList;
    ConferenceList& conferenceList;
    IDialogsManager* dialogsManager;

    std::unique_ptr<MessageProcessor::SharedParams> sharedMessageProcessorParams;

    QMap<ToxPk, std::shared_ptr<FriendMessageDispatcher>> friendMessageDispatchers;
    QMap<ToxPk, std::shared_ptr<ChatHistory>> friendChatLogs;
    QMap<ToxPk, std::shared_ptr<FriendChatroom>> friendChatRooms;

    QMap<ConferenceId, std::shared_ptr<ConferenceMessageDispatcher>> conferenceMessageDispatchers;
    QMap<ConferenceId, std::shared_ptr<IChatLog>> conferenceLogs;
    QMap<ConferenceId, std::shared_ptr<ConferenceRoom>> conferenceRooms;

    // 【自定义修复】定期刷新群成员列表定时器（30秒一次）
    QTimer* peerRefreshTimer = nullptr;
    bool peerRefreshInProgress = false;
};
