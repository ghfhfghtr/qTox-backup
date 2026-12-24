/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 * Copyright © 2014-2019 by The qTox Project Contributors
 */

#include "chatmanager.h"
#include "src/persistence/errorlogpath.h"

#include "src/conferencelist.h"
#include "src/core/core.h"
#include "src/core/coreav.h"
#include "src/friendlist.h"
#include "src/model/chathistory.h"
#include "src/model/chatroom/conferenceroom.h"
#include "src/model/chatroom/friendchatroom.h"
#include "src/model/conference.h"
#include "src/model/friend.h"
#include "src/persistence/profile.h"
#include "src/persistence/history.h"

#include <QDebug>
#include "src/persistence/settings.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QPointer>

#include <cassert>

ChatManager::ChatManager(Profile& profile_, Settings& settings_, FriendList& friendList_,
                         ConferenceList& conferenceList_, IDialogsManager* dialogsManager_,
                         QObject* parent)
    : QObject(parent)
    , profile(profile_)
    , settings(settings_)
    , friendList(friendList_)
    , conferenceList(conferenceList_)
    , dialogsManager(dialogsManager_)
    , sharedMessageProcessorParams(
          std::make_unique<MessageProcessor::SharedParams>(Core::getMaxMessageSize()))
{
}

void ChatManager::connectToCore(Core& core_)
{
    core = &core_;

    sharedMessageProcessorParams->setPublicKey(core->getSelfPublicKey().toString());

    connect(core, &Core::friendAdded, this, &ChatManager::onFriendAdded);
    connect(core, &Core::friendStatusChanged, this, &ChatManager::onFriendStatusChanged);
    connect(core, &Core::friendConnectionTypeChanged, this,
            &ChatManager::onFriendConnectionTypeChanged);
    connect(core, &Core::friendStatusMessageChanged, this, &ChatManager::onFriendStatusMessageChanged);
    connect(core, &Core::friendUsernameChanged, this, &ChatManager::onFriendUsernameChanged);
    connect(core, &Core::friendMessageReceived, this, &ChatManager::onFriendMessageReceived);
    connect(core, &Core::receiptReceived, this, &ChatManager::onReceiptReceived);
    connect(core, &Core::conferenceMessageReceived, this, &ChatManager::onConferenceMessageReceived);
    connect(core, &Core::emptyConferenceCreated, this, &ChatManager::onEmptyConferenceCreated);
    connect(core, &Core::conferenceJoined, this, &ChatManager::onConferenceJoined);
    connect(core, &Core::conferenceJoinStarted, this, &ChatManager::onConferenceJoined);
    connect(core, &Core::conferencePeerlistChanged, this, &ChatManager::onConferencePeerlistChanged);
    connect(core, &Core::conferencePeerRemoved, this, &ChatManager::onConferencePeerRemoved);
    connect(core, &Core::conferencePeerNameChanged, this, &ChatManager::onConferencePeerNameChanged);
    connect(core, &Core::conferenceTitleChanged, this, &ChatManager::onConferenceTitleChanged);

    // 【自定义修复】定期刷新所有群成员列表，防止 toxcore 回调遗漏导致退群成员残留在详情页
    peerRefreshTimer = new QTimer(this);
    connect(peerRefreshTimer, &QTimer::timeout, this, &ChatManager::refreshAllConferencePeerLists);
    peerRefreshTimer->start(5000); // 5 秒一次：NGC 无连接状态回调，靠轮询尽快对齐在线/离线
}

FriendMessageDispatcher* ChatManager::getFriendDispatcher(const ToxPk& friendPk) const
{
    auto it = friendMessageDispatchers.find(friendPk);
    if (it == friendMessageDispatchers.end()) {
        return nullptr;
    }
    return it->get();
}

ChatHistory* ChatManager::getFriendChatLog(const ToxPk& friendPk) const
{
    auto it = friendChatLogs.find(friendPk);
    if (it == friendChatLogs.end()) {
        return nullptr;
    }
    return it->get();
}

std::shared_ptr<FriendChatroom> ChatManager::getFriendChatroom(const ToxPk& friendPk) const
{
    auto it = friendChatRooms.find(friendPk);
    if (it == friendChatRooms.end()) {
        return nullptr;
    }
    return *it;
}

ConferenceMessageDispatcher* ChatManager::getConferenceDispatcher(const ConferenceId& id) const
{
    auto it = conferenceMessageDispatchers.find(id);
    if (it == conferenceMessageDispatchers.end()) {
        return nullptr;
    }
    return it->get();
}

IChatLog* ChatManager::getConferenceChatLog(const ConferenceId& id) const
{
    auto it = conferenceLogs.find(id);
    if (it == conferenceLogs.end()) {
        return nullptr;
    }
    return it->get();
}

// 【自定义修改】群聊 ChatLog 实际为 ChatHistory（见 addConference），downcast 以调用 onFileUpdated
ChatHistory* ChatManager::getConferenceChatHistory(const ConferenceId& id) const
{
    auto it = conferenceLogs.find(id);
    if (it == conferenceLogs.end()) {
        return nullptr;
    }
    return dynamic_cast<ChatHistory*>(it->get());
}

std::shared_ptr<ConferenceRoom> ChatManager::getConferenceRoom(const ConferenceId& id) const
{
    auto it = conferenceRooms.find(id);
    if (it == conferenceRooms.end()) {
        return nullptr;
    }
    return *it;
}

MessageProcessor::SharedParams& ChatManager::getSharedMessageProcessorParams()
{
    return *sharedMessageProcessorParams;
}

void ChatManager::removeFriend(const ToxPk& friendPk)
{
    Friend* f = friendList.findFriend(friendPk);
    if (f == nullptr) {
        return;
    }

    core->removeFriend(f->getId());

    // Aliases aren't supported for non-friend peers in conferences, revert to basic username.
    for (Conference* c : conferenceList.getAllConferences()) {
        if (c->getPeerList().contains(friendPk)) {
            c->updateUsername(friendPk, f->getUserName());
        }
    }

    friendMessageDispatchers.remove(friendPk);
    friendChatLogs.remove(friendPk);
    friendChatRooms.remove(friendPk);
}

void ChatManager::removeConference(const ConferenceId& conferenceId)
{
    QtoxDiagnosticScope diagnostic("移除群会话", -1, this);
    Conference* c = conferenceList.findConference(conferenceId);
    if (c == nullptr) {
        return;
    }

    core->removeConference(c->getId());

    diagnostic.stage("释放消息分发器");
    conferenceMessageDispatchers.remove(conferenceId);
    diagnostic.stage("释放聊天历史模型");
    conferenceLogs.remove(conferenceId);
    diagnostic.stage("释放群会话房间");
    conferenceRooms.remove(conferenceId);
}

void ChatManager::removeFriendModel(const ToxPk& friendPk)
{
    friendMessageDispatchers.remove(friendPk);
    friendChatLogs.remove(friendPk);
    friendChatRooms.remove(friendPk);
}

void ChatManager::removeConferenceModel(const ConferenceId& conferenceId)
{
    QtoxDiagnosticScope diagnostic("释放群消息模型", -1, this);
    diagnostic.stage("释放消息分发器");
    conferenceMessageDispatchers.remove(conferenceId);
    diagnostic.stage("释放聊天历史模型");
    conferenceLogs.remove(conferenceId);
    diagnostic.stage("释放群会话房间");
    conferenceRooms.remove(conferenceId);
}

void ChatManager::onFriendAdded(uint32_t friendId, const ToxPk& friendPk)
{
    assert(core != nullptr);
    settings.updateFriendAddress(friendPk.toString());

    Friend* newFriend = friendList.addFriend(friendId, friendPk, settings);
    auto chatroom =
        std::make_shared<FriendChatroom>(newFriend, dialogsManager, *core, settings, conferenceList);
    auto friendMessageDispatcher =
        std::make_shared<FriendMessageDispatcher>(*newFriend,
                                                  MessageProcessor(*sharedMessageProcessorParams),
                                                  *core);

    auto* history = profile.getHistory();
    auto chatHistory =
        std::make_shared<ChatHistory>(*newFriend, history, *core, settings,
                                      *friendMessageDispatcher, friendList, conferenceList);

    friendMessageDispatchers[friendPk] = friendMessageDispatcher;
    friendChatLogs[friendPk] = chatHistory;
    friendChatRooms[friendPk] = chatroom;

    emit friendAdded(newFriend, chatroom, friendMessageDispatcher, chatHistory);
}

void ChatManager::onFriendStatusChanged(uint32_t friendId, Status::Status status)
{
    const auto& friendPk = friendList.id2Key(friendId);
    Friend* f = friendList.findFriend(friendPk);
    if (f == nullptr) {
        return;
    }

    f->setStatus(status);
}

void ChatManager::onFriendConnectionTypeChanged(uint32_t friendId, int connectionType)
{
    const auto& friendPk = friendList.id2Key(friendId);
    Friend* f = friendList.findFriend(friendPk);
    if (f == nullptr) {
        return;
    }

    f->setConnectionType(connectionType);
}

void ChatManager::onFriendStatusMessageChanged(uint32_t friendId, const QString& message)
{
    const auto& friendPk = friendList.id2Key(friendId);
    Friend* f = friendList.findFriend(friendPk);
    if (f == nullptr) {
        return;
    }

    QString str = message;
    str.replace('\n', ' ').remove('\r').remove(QChar('\0'));
    f->setStatusMessage(str);
}

void ChatManager::onFriendUsernameChanged(uint32_t friendId, const QString& username)
{
    const auto& friendPk = friendList.id2Key(friendId);
    Friend* f = friendList.findFriend(friendPk);
    if (f == nullptr) {
        return;
    }

    QString str = username;
    str.replace('\n', ' ').remove('\r').remove(QChar('\0'));
    f->setName(str);

    // 【自定义修复】好友用户名同步后，刷新所有群内该成员的显示名。
    // 否则群详情页/@弹窗会一直缓存旧的 ID 号（peerDisplayNames 只在 peer join/exit 时重建）。
    for (Conference* c : conferenceList.getAllConferences()) {
        if (c->getPeerList().contains(friendPk)) {
            c->updateUsername(friendPk, f->getUserName());
        }
    }
}

void ChatManager::onFriendMessageReceived(uint32_t friendId, const QString& message, bool isAction)
{
    const auto& friendKey = friendList.id2Key(friendId);
    Friend* f = friendList.findFriend(friendKey);
    if (f == nullptr) {
        qtoxDiagnosticEvent("单聊", "忽略无对应会话的消息", QStringLiteral("好友=%1 字符数=%2")
            .arg(friendId).arg(message.size()), 2000, true);
        return;
    }

    f->setTyping(false);
    auto [replyToId, replyContent] = core->takePendingReply(friendId);
    friendMessageDispatchers[f->getPublicKey()]->onMessageReceived(
        isAction, message, replyToId, replyContent, QString());
}

void ChatManager::onReceiptReceived(uint32_t friendId, ReceiptNum receipt)
{
    const auto& friendKey = friendList.id2Key(friendId);
    Friend* f = friendList.findFriend(friendKey);
    if (f == nullptr) {
        return;
    }

    friendMessageDispatchers[f->getPublicKey()]->onReceiptReceived(receipt);
}

void ChatManager::onConferenceMessageReceived(uint32_t conferencenumber, uint32_t peernumber,
                                              const QString& message, bool isAction,
                                              const QString& messageId, const ToxPk& author)
{
    QtoxDiagnosticScope diagnostic("处理群消息", conferencenumber, this);
    // 优先用 id2key 映射；若映射失效（如 AV 群编号不一致/被误清），按编号兜底反查
    Conference* c = conferenceList.findConference(conferenceList.id2Key(conferencenumber));
    if (c == nullptr) {
        c = conferenceList.findByNumber(conferencenumber);
    }
    if (c == nullptr) {
        qWarning() << "[GrpLog] MSG_DROPPED conference_not_found grp=" << conferencenumber
                   << " pk=" << author.toString().left(16);
        return;
    }

    const ConferenceId conferenceId = c->getPersistentId();

    /* 【群组修复】作者公钥可能为空（退群再入群后编号错位/成员表刚重建）。
     * 统一走核心的解析入口：直接查询 → 入群快照 → 全量刷新快照，
     * 会话层不再自己写一份枚举。 */
    ToxPk msgAuthor = author;
    if (msgAuthor.isEmpty() && core) {
        msgAuthor = core->getConferencePeerPk(conferencenumber, peernumber);
        qWarning().nospace() << "[GrpLog] CHATMANAGER_RECV resolved empty author grp="
                             << conferencenumber << " peerId=" << peernumber
                             << " pk=" << msgAuthor.toString().left(16);
    }

    qtoxDiagnosticTrace("[GroupDiagnostic]", "会话分发 群=%u 成员=%u 字符数=%lld 作者为空=%d",
                        conferencenumber, peernumber, static_cast<long long>(message.size()),
                        msgAuthor.isEmpty());
    if (msgAuthor.isEmpty()) {
        qWarning() << "[GroupLifecycle] dropping group message without author" << conferencenumber;
        return;
    }
    // 真实收到该成员的群消息就是其群连接活跃的证据，不必等下一轮成员快照。
    if (!c->isPeerOnline(msgAuthor)) {
        const QPointer<Conference> alive(c);
        if (!c->getPeerList().contains(msgAuthor)) c->regeneratePeerList();
        if (!alive) return;
        c->markPeerOnline(msgAuthor);
        if (!alive) return;
    }
    diagnostic.stage("登记历史消息");

    // 【自定义修复】持久判重（重启后仍有效）：实时通道也并入群消息去重表。
    // 实时接收的时间戳取当前时刻；此后任何"内容时间戳 ≤ 此刻"的同内容回放（含历史恢复）都会被拒。
    History* history = profile.getHistory();
    if (history != nullptr) {
        const uint64_t nowSecs = static_cast<uint64_t>(QDateTime::currentMSecsSinceEpoch() / 1000);
        // 实时消息按协议消息编号判重，不能按秒级时间和内容丢弃连续发送的相同文字。
        history->markConferenceMessageSeen(conferenceId, msgAuthor, isAction, message, nowSecs);
    }

    // 【自定义修复】配对群聊引用元数据到正文本体（与好友 takePendingReply 机制一致）
    auto [replyToId, replyContent] = core->takePendingConferenceReply(conferencenumber, peernumber);

    auto it = conferenceMessageDispatchers.find(conferenceId);
    if (it == conferenceMessageDispatchers.end() || !it.value()) {
        qWarning() << "[GrpLog] MSG_DROPPED dispatcher not ready, grp=" << conferencenumber
                   << " conf=" << conferenceId.toString().left(16);
        return;
    }
    const auto dispatcher = it.value(); // 发信号时可能移除群，持有至本次调用完成。
    diagnostic.stage("调用群消息分发器");
    dispatcher->onMessageReceived(msgAuthor, isAction, message,
                                  replyToId, replyContent, QString(),
                                  messageId);
}

void ChatManager::onEmptyConferenceCreated(uint32_t conferenceNum, const ConferenceId& id,
                                           const QString& title)
{
    qDebug().nospace() << "[GrpLog] CHATMANAGER_CREATE grp=" << conferenceNum
                       << " id=" << id.toString().left(16)
                       << " title=" << title;
    Conference* conference = createConference(conferenceNum, id);
    if (conference == nullptr) {
        return;
    }
    // 【自定义修改】本机创建的群：只有创建者（Founder）标记为群主；加入他人群则保持普通成员
    if (core->getGroupSelfRole(conferenceNum) == TOX_GROUP_ROLE_FOUNDER) {
        conference->setAdmin(conference->getSelfPk(), true);
    }
    // 【自定义修复】只有当传入的名字是非默认名时才调用 setTitle，
    // 避免默认名"新建群聊"/"Conference #N"覆盖构造函数已从 GroupInfoManager 恢复的用户自定义名。
    // 默认名由 toxcore 提供不可靠（重启后 topic 可能丢失），不写入 GroupInfoManager。
    const bool isDefaultName =
        title.isEmpty() ||
        title.startsWith(QStringLiteral("新建群聊")) ||
        title.startsWith(QStringLiteral("Conference #")) ||
        title.startsWith(QStringLiteral("群聊 ")) ||
        title.startsWith(QStringLiteral("New group"));
    if (isDefaultName) {
        // 传入的是默认名或空：不调用 setTitle，保留构造函数已从 GroupInfoManager 恢复的名
        qDebug().nospace() << "[GrpLog] SKIP_DEFAULT_TITLE grp=" << conferenceNum
                           << " title=" << title
                           << " kept=" << conference->getName();
    } else {
        // 传入的是有效名：正常设置
        conference->setTitle(QString(), title);
    }
}

void ChatManager::onConferenceJoined(uint32_t conferenceNum, const ConferenceId& id,
                                     const QString& conferenceName)
{
    // 【自定义修改】加入他人群：默认普通成员，角色由群主广播的快照确立。
    // 传入 join 时 toxcore 的群名，避免受邀端一直显示 "Conference #x"。
    qDebug().nospace() << "[GrpLog] CHATMANAGER_JOINED grp=" << conferenceNum
                       << " id=" << id.toString().left(16)
                       << " name=" << conferenceName;
    createConference(conferenceNum, id, conferenceName);
}

void ChatManager::onConferencePeerlistChanged(uint32_t conferencenumber)
{
    Conference* c = conferenceList.findConference(conferenceList.id2Key(conferencenumber));
    if (c == nullptr) {
        c = conferenceList.findByNumber(conferencenumber);
    }
    if (c == nullptr) {
        // 群编号可能刚被重新绑定/群刚被移除，找不到就忽略，不能断言后解引用
        qWarning() << "[GrpLog] PEERLIST_NO_CONFERENCE grp=" << conferencenumber;
        return;
    }
    c->regeneratePeerList();
}

void ChatManager::onConferencePeerRemoved(uint32_t conferenceNum, const ToxPk& peerPk,
                                          const QString&)
{
    Conference* c = conferenceList.findConference(conferenceList.id2Key(conferenceNum));
    if (c == nullptr) {
        c = conferenceList.findByNumber(conferenceNum);
    }
    if (c == nullptr) {
        // 群可能已同时被移除，此时直接忽略（不能断言导致崩溃）
        return;
    }
    c->removePeer(peerPk);
}

void ChatManager::onConferencePeerNameChanged(uint32_t conferencenumber, const ToxPk& peerPk,
                                              const QString& newName)
{
    const ConferenceId& conferenceId = conferenceList.id2Key(conferencenumber);
    Conference* c = conferenceList.findConference(conferenceId);
    if (c == nullptr) {
        c = conferenceList.findByNumber(conferencenumber);
    }
    if (c == nullptr) {
        qWarning() << "[GrpLog] PEER_RENAME_NO_CONFERENCE grp=" << conferencenumber;
        return;
    }

    const QString setName = friendList.decideNickname(peerPk, newName);
    qDebug().nospace() << "[GrpLog] CHATMANAGER_PEER_RENAME grp=" << conferencenumber
                       << " pk=" << peerPk.toString().left(16)
                       << " name=" << setName;
    c->updateUsername(peerPk, newName);
}

void ChatManager::onConferenceTitleChanged(uint32_t conferencenumber, const QString& author,
                                            const QString& title)
{
    Conference* c = conferenceList.findConference(conferenceList.id2Key(conferencenumber));
    if (c == nullptr) {
        c = conferenceList.findByNumber(conferencenumber);
    }
    if (c == nullptr) {
        qWarning() << "[GrpLog] TITLE_NO_CONFERENCE grp=" << conferencenumber;
        return;
    }
    qDebug().nospace() << "[GrpLog] CHATMANAGER_TITLE_CHANGE grp=" << conferencenumber
                       << " author=" << author
                       << " title=" << title;
    c->setTitle(author, title);
}

Conference* ChatManager::createConference(uint32_t conferencenumber, const ConferenceId& conferenceId,
                                          const QString& joinName)
{
    QtoxDiagnosticScope diagnostic("创建或重绑群会话", conferencenumber, this);
    assert(core != nullptr);

    Conference* c = conferenceList.findConference(conferenceId);
    if (c != nullptr) {
        // 【修复·群消息单向可达】重连入群后 toxcore 会分配新的群编号。
        // 此前这里直接返回旧对象，其内部编号仍是掉线前的旧值 —— 而发消息用的
        // 就是它，于是消息全发进了旧群，对方一条也收不到（接收方向因为有
        // findByNumber 兜底反而看不出异常，所以表现为"能收不能发"）。
        if (c->getId() != conferencenumber) {
            qWarning().nospace() << "[GrpLog] Conference already exists, rebinding grp="
                                 << c->getId() << " -> " << conferencenumber;
            conferenceList.rebindNumber(c, conferencenumber);
        } else {
            qWarning() << "Conference already exists";
        }
        // 【自定义】自己掉线后重连回群：通知外层触发离线消息补发（form 可能已存在，
        // 不会重新创建，因此需要显式告知重新同步历史）
        if (!joinName.isEmpty() && joinName != tr("正在加入群聊"))
            c->setTitle(QString(), joinName);
        c->regeneratePeerList();
        emit conferenceRejoined(conferenceId);
        return c;
    }

    // 【自定义修改】优先使用加入时带上的真实群名；无则退回占位名
    const auto conferenceName = !joinName.isEmpty()
        ? joinName
        : QCoreApplication::translate("ChatManager", "Conference #%1").arg(conferencenumber);
    Conference* newConference = conferenceList.addConference(
        *core, conferencenumber, conferenceId, conferenceName, core->getUsername(), friendList);
    assert(newConference);

    auto chatroom = std::make_shared<ConferenceRoom>(newConference, dialogsManager, *core, friendList);
    auto messageDispatcher =
        std::make_shared<ConferenceMessageDispatcher>(*newConference,
                                                      MessageProcessor(*sharedMessageProcessorParams),
                                                      *core, *core, settings);

    auto* history = profile.getHistory();
    auto chatHistory = std::make_shared<ChatHistory>(*newConference, history, *core, settings,
                                                     *messageDispatcher, friendList, conferenceList);

    connect(core, &Core::usernameSet, newConference, &Conference::setSelfName);

    conferenceMessageDispatchers[conferenceId] = messageDispatcher;
    conferenceLogs[conferenceId] = chatHistory;
    conferenceRooms[conferenceId] = chatroom;

    emit conferenceAdded(newConference, chatroom, messageDispatcher, chatHistory);

    return newConference;
}

// 【自定义修复】定期刷新所有群成员列表，防止 toxcore 的 conference_peer_list_changed 回调
// 未触发时退群成员残留在群详情页的成员列表中
void ChatManager::refreshAllConferencePeerLists()
{
    if (core == nullptr) {
        return;
    }
    // 【防卡死】刷新过程会 emit 成员变动信号，信号处理里可能进入嵌套事件循环
    // （例如弹出对话框、绘制历史），此时用户退群会销毁群对象。若外层循环拿着
    // 销毁前的群对象继续跑，就会踩到已释放内存 —— 表现为界面直接卡死、日志
    // 停在某个群的重建打印之后。这里三重防护：
    // 1) 重入保护：同一时间只允许一轮刷新；
    // 2) 不死等核心锁：核心线程忙（长时间迭代、存档序列化）时直接跳过本轮，
    //    成员表只用于显示，跳一轮没有任何副作用，但界面不会再被拖住；
    // 3) 只按群号快照遍历，每一轮重新查找对象，群已被销毁就跳过。
    if (peerRefreshInProgress) {
        return;
    }

    auto& lock = core->getCoreLoopLock();
    if (!lock.tryLock(30)) {
        qWarning().nospace() << "[GrpLog] PEERLIST_SKIP_LOCK 核心线程忙，跳过本轮成员表刷新";
        return;
    }

    peerRefreshInProgress = true;
    lock.unlock();

    QElapsedTimer roundTimer;
    roundTimer.start();

    // 先取一份群标识快照，循环中不再直接持有群对象指针
    QList<ConferenceId> ids;
    {
        const QList<Conference*> snapshot = conferenceList.getAllConferences();
        ids.reserve(snapshot.size());
        for (Conference* c : snapshot) {
            if (c != nullptr) {
                ids.append(c->getPersistentId());
            }
        }
    }

    for (const ConferenceId& id : ids) {
        // 每轮重新查找：中途退群会销毁对象，查不到就安全跳过
        Conference* c = conferenceList.findConference(id);
        if (c == nullptr) {
            continue;
        }
        // 逐群再探一次锁：核心线程在刷新途中变忙就立刻收手，绝不整轮死等
        if (!lock.tryLock(20)) {
            qWarning().nospace() << "[GrpLog] PEERLIST_SKIP_LOCK 刷新中途核心变忙，剩余群留到下轮";
            break;
        }
        lock.unlock();
        c->regeneratePeerList();
    }

    peerRefreshInProgress = false;

    // 单轮耗时过长时留痕，便于和界面卡顿日志对齐
    if (roundTimer.elapsed() > 800) {
        qWarning().nospace() << "[GrpLog] PEERLIST_REFRESH_SLOW 本轮耗时="
                             << roundTimer.elapsed() << "ms 群数=" << ids.size();
    }
}
