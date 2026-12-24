/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "conference.h"
#include "src/persistence/errorlogpath.h"

#include "src/core/chatid.h"
#include "src/core/conferenceid.h"
#include "src/core/toxpk.h"
#include "src/friendlist.h"
#include "src/persistence/groupinfomanager.h"

#include <QDateTime>
#include <QDebug>
#include <QPointer>

#include <cassert>
#include <utility>

namespace {
const int MAX_CONFERENCE_TITLE_LENGTH = 128;

} // namespace

bool Conference::isTyping() const
{
    return remoteTyping;
}

void Conference::setTyping(bool active)
{
    if (remoteTyping == active) return;
    remoteTyping = active;
    emit typingChanged(active);
}

Conference::Conference(int conferenceId_, const ConferenceId persistentConferenceId, QString name,
                       QString selfName_, ICoreConferenceQuery& conferenceQuery_,
                       ICoreIdHandler& idHandler_, FriendList& friendList_)
    : conferenceQuery(conferenceQuery_)
    , idHandler(idHandler_)
    , selfName{std::move(selfName_)}
    , title{std::move(name)}
    , toxConferenceNum(conferenceId_)
    , conferenceId{persistentConferenceId}
    , friendList{friendList_}
{
    // in conferences, we only notify on messages containing your name <-- dumb
    // sound notifications should be on all messages, but system popup notification
    // on naming is appropriate
    hasNewMessages = false;
    userWasMentioned = false;
    // 【自定义修复】优先应用本地持久化的用户自定义群名，避免重启后回退为"新建群聊"默认名。
    // 之后收到 toxcore 群名回调时(setTitle)会再次校正为权威群名。
    const QString recordedName = GroupInfoManager::getInstance().getRecordedConferenceName(conferenceId);
    if (!recordedName.isEmpty() && title != recordedName) {
        title = recordedName;
    }
    // 【自定义修改】不再默认把本机用户设为管理员。
    // 群主身份由创建者(onEmptyConferenceCreated 中 setAdmin)确立，
    // 普通成员入群后默认仅为普通成员，角色由群主广播的快照更新。
    // 【自定义修复】重启后从本地持久化恢复管理员身份，避免群主重启后管理员丢失
    const QStringList savedAdmins =
        GroupInfoManager::getInstance().getAdminList(conferenceId);
    for (const QString& pkStr : savedAdmins) {
        const ToxPk pk{pkStr};
        if (!pk.isEmpty()) {
            adminPks.insert(pk);
        }
    }
    regeneratePeerList();
}

void Conference::setName(const QString& newTitle)
{
    // 更改群组标题（会广播给所有群成员，通过 tox_conference_set_title）
    const QString shortTitle = newTitle.left(MAX_CONFERENCE_TITLE_LENGTH);
    if (!shortTitle.isEmpty() && title != shortTitle) {
        title = shortTitle;
        // 群名变更时清除本地别名，确保全体成员统一显示新群名
        setAlias(QString());
        // 【自定义修复】用户改名时持久化群名到本地，重启后仍保留用户自定义名字
        GroupInfoManager::getInstance().recordConference(conferenceId, title);
        emit displayedNameChanged(getDisplayedName());
        emit titleChangedByUser(title);
        emit titleChanged(selfName, title);
    }
}

void Conference::setAlias(const QString& alias)
{
    // 设置本地别名，仅自己可见，不发送网络
    if (m_alias == alias) {
        return;
    }
    m_alias = alias;
    emit displayedNameChanged(getDisplayedName());
    emit aliasChanged(conferenceId, alias); // 通知 Widget 持久化保存
}

void Conference::setTitle(const QString& author, const QString& newTitle)
{
    // 接收远程群成员更改的标题（来自 toxcore 回调）
    qDebug().nospace() << "[SetTitle] conf=" << conferenceId.toString().left(8)
                       << " author=" << author << " newTitle=" << newTitle
                       << " curTitle=" << title << " alias=" << m_alias;
    const QString shortTitle = newTitle.left(MAX_CONFERENCE_TITLE_LENGTH);
    if (shortTitle.isEmpty() || title == shortTitle) {
        qDebug().nospace() << "[SetTitle] skipped conf=" << conferenceId.toString().left(8)
                           << " empty=" << shortTitle.isEmpty() << " same=" << (title == shortTitle);
        return;
    }

    // 【自定义修复】判断是否为 toxcore 默认名/占位名
    const auto isDefaultTitle = [](const QString& value) {
        return value.startsWith(QStringLiteral("新建群聊")) ||
               value.startsWith(QStringLiteral("Conference #")) ||
               value.startsWith(QStringLiteral("群聊 ")) ||
               value.startsWith(QStringLiteral("New group"));
    };
    const bool isNewTitleDefault = isDefaultTitle(shortTitle);

    // 查本地已保存的群名
    const QString savedName =
        GroupInfoManager::getInstance().getRecordedConferenceName(conferenceId);

    if (isNewTitleDefault) {
        // 同步尚未完成时可能先收到占位名；保留已知的真实群名。
        qDebug().nospace() << "[SetTitle] DEFAULT_NAME conf=" << conferenceId.toString().left(8)
                           << " ignored=" << shortTitle << " saved=" << savedName;
        if (!title.isEmpty() && !isDefaultTitle(title)) {
            return;
        } else if (!savedName.isEmpty() && !isDefaultTitle(savedName)) {
            title = savedName;
        } else {
            title = shortTitle;
        }
    } else if (!savedName.isEmpty() && savedName != shortTitle) {
        // 远端广播来的是有效非默认名：更新内存 + 写入 GroupInfoManager
        title = shortTitle;
        GroupInfoManager::getInstance().recordConference(conferenceId, title);
    } else if (savedName.isEmpty()) {
        // 本地无记录，远端来了有效名：写入 GroupInfoManager
        title = shortTitle;
        GroupInfoManager::getInstance().recordConference(conferenceId, title);
    } else {
        // savedName == shortTitle，一致，只更新内存
        title = shortTitle;
    }

    setAlias(QString());
    emit displayedNameChanged(getDisplayedName());
    emit titleChanged(author, title);
}

QString Conference::getName() const
{
    return title;
}

QString Conference::getDisplayedName() const
{
    // 优先使用本地别名，无别名则显示群组标题
    if (!m_alias.isEmpty()) {
        return m_alias;
    }
    return getName();
}

QString Conference::getDisplayedName(const ToxPk& contact) const
{
    return resolveToxPk(contact);
}

void Conference::regeneratePeerList()
{
    QtoxDiagnosticScope diagnostic("重建群成员名单", toxConferenceNum, this);
    if (peerListRebuildInProgress) return;
    peerListRebuildInProgress = true;
    const QPointer<Conference> alive(this);
    diagnostic.stage("查询协议成员快照");
    const auto oldNames = peerDisplayNames;
    const auto oldLive = livePeers;
    const auto oldOffline = offlinePeerNames;
    const auto oldOnline = onlinePeers;
    QMap<ToxPk, QString> nextNames;
    QSet<ToxPk> nextOnline;
    QMap<ToxPk, ToxPk> currentIdentityPeers;
    const auto peerInfos = conferenceQuery.getConferencePeerPkNameAndOnline(toxConferenceNum);
    for (const auto& info : peerInfos) {
        const auto& pk = std::get<0>(info);
        if (pk.isEmpty() || pk.getByteArray() == QByteArray(ToxPk::size, char(0))) continue;
        const ToxPk identity = conferenceQuery.resolveGroupMemberIdentity(pk);
        QString name;
        if (pk == idHandler.getSelfPublicKey()) {
            name = idHandler.getUsername();
        } else {
            name = friendList.decideNickname(identity, std::get<1>(info));
            if (name.isEmpty() || name == pk.toString()) {
                const auto cached = GroupInfoManager::getInstance().getMemberName(pk.toString());
                name = cached != title ? cached : QString();
            }
        }
        if (name.isEmpty()) name = oldNames.value(pk);
        if (name.isEmpty()) name = pk == idHandler.getSelfPublicKey() ? tr("我") : tr("成员");
        const auto previous = currentIdentityPeers.constFind(identity);
        if (previous != currentIdentityPeers.constEnd() && previous.value() != pk) {
            // 新在线会话替代旧离线会话；未验证身份绝不按昵称合并。
            if (nextOnline.contains(previous.value()) || !std::get<2>(info)) continue;
            nextNames.remove(previous.value());
            nextOnline.remove(previous.value());
        }
        currentIdentityPeers.insert(identity, pk);
        nextNames.insert(pk, name);
        if (std::get<2>(info)) nextOnline.insert(pk);
    }

    diagnostic.stage("提交完整成员快照");
    // 必须先提交完整名单，再发信号；信号接收者会立刻读取成员表重建头像。
    peerDisplayNames = nextNames;
    livePeers = nextNames;
    onlinePeers = nextOnline;
    offlinePeerNames.clear();
    for (auto it = nextNames.constBegin(); it != nextNames.constEnd(); ++it) {
        if (!nextOnline.contains(it.key()) && it.key() != idHandler.getSelfPublicKey())
            offlinePeerNames.insert(it.key(), it.value());
    }

    diagnostic.stage("发布成员变更信号");
    for (auto it = nextNames.constBegin(); it != nextNames.constEnd(); ++it) {
        if (it.key() == idHandler.getSelfPublicKey()) continue;
        if (!oldLive.contains(it.key())) {
            emit userJoined(it.key(), it.value());
            if (!alive) { diagnostic.stage("群模型已销毁，停止成员回调"); return; }
        }
        if (!nextOnline.contains(it.key()) && !oldOffline.contains(it.key())) {
            emit peerOffline(it.key(), it.value());
            if (!alive) { diagnostic.stage("群模型已销毁，停止成员回调"); return; }
        } else if (nextOnline.contains(it.key()) && oldOffline.contains(it.key())) {
            emit peerOnline(it.key(), it.value());
            if (!alive) { diagnostic.stage("群模型已销毁，停止成员回调"); return; }
        }
        if (oldNames.contains(it.key()) && oldNames.value(it.key()) != it.value()) {
            emit peerNameChanged(it.key(), oldNames.value(it.key()), it.value());
            if (!alive) { diagnostic.stage("群模型已销毁，停止成员回调"); return; }
        }
    }
    for (auto it = oldLive.constBegin(); it != oldLive.constEnd(); ++it) {
        if (!nextNames.contains(it.key()) && it.key() != idHandler.getSelfPublicKey()) {
            emit userLeft(it.key(), it.value());
            if (!alive) { diagnostic.stage("群模型已销毁，停止成员回调"); return; }
        }
    }
    // 成员换人但人数相同时，也必须让所有详情视图重新核对名单。
    if (oldNames != nextNames || oldOnline != nextOnline) {
        qtoxDiagnosticEvent("群聊", "成员名单变更", QStringLiteral("群=%1 成员=%2->%3 在线=%4 离线=%5")
            .arg(toxConferenceNum).arg(oldNames.size()).arg(nextNames.size())
            .arg(nextOnline.size()).arg(offlinePeerNames.size()), 2000);
        qInfo().nospace() << "[GroupRoster] grp=" << toxConferenceNum
                          << " members=" << oldNames.size() << "->" << nextNames.size()
                          << " online=" << nextOnline.size();
        emit numPeersChanged(nextNames.size());
        if (!alive) { diagnostic.stage("群模型已销毁，停止成员回调"); return; }
    }
    peerListRebuildInProgress = false;
}

void Conference::removePeer(const ToxPk& pk)
{
    QtoxDiagnosticScope diagnostic("移除群成员", toxConferenceNum, this);
    if (pk == idHandler.getSelfPublicKey()) {
        // 自己退群走会话销毁路径，不在这里处理
        return;
    }
    const auto it = peerDisplayNames.constFind(pk);
    if (it == peerDisplayNames.constEnd()) {
        return; // 已不在名单（重复通知），忽略
    }
    qDebug().nospace() << "[GrpLog] PEER_QUIT grp=" << toxConferenceNum
                       << " pk=" << pk.toString().left(16)
                       << " name=" << it.value();
    const QString name = it.value();
    // 四份表一并清掉：全集、离线、在线、可枚举快照 —— 随后的名单重建不会把它加回来
    peerDisplayNames.remove(pk);
    offlinePeerNames.remove(pk);
    onlinePeers.remove(pk);
    livePeers.remove(pk);
    offlineMissStreak.remove(pk); // 去抖计数一并清掉
    const QPointer<Conference> alive(this);
    diagnostic.stage("发布成员退出信号");
    emit userLeft(pk, name); // 群资料页/聊天窗名单与头像缓存随此刷新
    if (!alive) { diagnostic.stage("群模型已销毁，停止退出回调"); return; }
    emit numPeersChanged(peerDisplayNames.size()); // 侧栏与头部人数刷新
}

void Conference::updateUsername(ToxPk pk, const QString newName)
{
    const QPointer<Conference> alive(this);
    // 退群后的滞后改名事件不得通过 operator[] 重新造出幽灵成员。
    if (!peerDisplayNames.contains(pk)) {
        regeneratePeerList();
        if (!alive || !peerDisplayNames.contains(pk)) return;
    }
    QString displayName = friendList.decideNickname(conferenceQuery.resolveGroupMemberIdentity(pk), newName);
    // 成员昵称允许与群名相同；只有缺失名字时才回退历史资料。
    if (displayName.isEmpty() || displayName == pk.toString()) {
        const QString cached = GroupInfoManager::getInstance().getMemberName(pk.toString());
        if (!cached.isEmpty()) {
            displayName = cached;
        }
    }
    if (peerDisplayNames[pk] != displayName) {
        // there could be no actual change even if their username changed due to an alias being set
        const auto oldName = peerDisplayNames[pk];
        peerDisplayNames[pk] = displayName;
        emit peerNameChanged(pk, oldName, displayName);
    }
}



uint32_t Conference::getId() const
{
    return toxConferenceNum;
}

const ConferenceId& Conference::getPersistentId() const
{
    return conferenceId;
}

int Conference::getPeersCount() const
{
    return peerDisplayNames.size();
}

int Conference::getRealPeersCount() const
{
    return static_cast<int>(conferenceQuery.getConferenceNumberPeers(toxConferenceNum));
}

/**
 * @brief Gets the PKs and names of all peers
 * @return PKs and names of all peers, including our own PK and name
 */
const QMap<ToxPk, QString>& Conference::getPeerList() const
{
    return peerDisplayNames;
}

const QMap<ToxPk, QString>& Conference::getOfflinePeerList() const
{
    return offlinePeerNames;
}

int Conference::getOnlinePeersCount() const
{
    return onlinePeers.size();
}

int Conference::getOfflinePeersCount() const
{
    return offlinePeerNames.size();
}

bool Conference::isPeerOnline(const ToxPk& pk) const
{
    return onlinePeers.contains(pk);
}

void Conference::markPeerOffline(const ToxPk& pk, const QString& name)
{
    if (pk == idHandler.getSelfPublicKey() || !peerDisplayNames.contains(pk)) {
        return;
    }
    onlinePeers.remove(pk);
    if (!offlinePeerNames.contains(pk)) {
        offlinePeerNames.insert(pk, name);
        emit peerOffline(pk, name);
    }
}

void Conference::markPeerOnline(const ToxPk& pk)
{
    if (!peerDisplayNames.contains(pk)) return;
    onlinePeers.insert(pk);
    offlineMissStreak.remove(pk); // 确认上线：清零去抖计数
    if (offlinePeerNames.remove(pk)) {
        emit peerOnline(pk, peerDisplayNames.value(pk));
    }
}

void Conference::setEventFlag(bool f)
{
    hasNewMessages = f;
    emit eventFlagChanged(f);
}

bool Conference::getEventFlag() const
{
    return hasNewMessages;
}

int Conference::getUnreadMessages() const
{
    return unreadMessages;
}

void Conference::addUnreadMessage()
{
    ++unreadMessages;
    emit unreadMessagesChanged(unreadMessages);
}

void Conference::resetUnreadMessages()
{
    if (unreadMessages != 0) {
        unreadMessages = 0;
        emit unreadMessagesChanged(0);
    }
}

void Conference::setMentionedFlag(bool f)
{
    userWasMentioned = f;
}

bool Conference::getMentionedFlag() const
{
    return userWasMentioned;
}

QString Conference::resolveToxPk(const ToxPk& id) const
{
    auto it = peerDisplayNames.find(id);

    if (it != peerDisplayNames.end()) {
        return *it;
    }

    // 在线名单里没有该成员（掉线/未同步）时，回退本地缓存的名字，避免显示公钥 ID。
    // 【根治·成员名显示成群名】缓存名同样拒绝"等于群名"的伪名字。
    const QString cached = GroupInfoManager::getInstance().getMemberName(id.toString());
    if (!cached.isEmpty()) {
        return cached;
    }

    return {};
}

void Conference::setSelfName(const QString& name)
{
    selfName = name;
}

QString Conference::getSelfName() const
{
    return selfName;
}

// === 管理员系统 ===

void Conference::setAdmin(const ToxPk& pk, bool isAdmin)
{
    if (isAdmin) {
        if (adminPks.size() >= MAX_ADMINS) {
            qWarning() << "setAdmin: 管理员数量已达上限" << MAX_ADMINS;
            return;
        }
        adminPks.insert(pk);
    } else {
        adminPks.remove(pk);
    }
    // 【自定义修复】持久化管理员列表，重启后恢复
    GroupInfoManager::getInstance().setAdminList(conferenceId, toAdminPkStrings());
    emit adminListChanged();
}

bool Conference::isAdmin(const ToxPk& pk) const
{
    return adminPks.contains(pk);
}

QSet<ToxPk> Conference::getAdminList() const
{
    return adminPks;
}

bool Conference::canInvite(const ToxPk& pk) const
{
    // 恢复官方默认：群内任何成员均可邀请他人入群
    Q_UNUSED(pk);
    return true;
}

void Conference::applyAdminUpdate(const ToxPk& target, bool isAdmin)
{
    // 【GrpLog】管理员任免会话级打点
    qDebug().nospace() << "[GrpLog] ADMIN_UPDATE grp=" << toxConferenceNum
                       << " pk=" << target.toString().left(16)
                       << " isAdmin=" << isAdmin;
    if (isAdmin) {
        if (adminPks.size() < MAX_ADMINS) {
            adminPks.insert(target);
        }
    } else {
        adminPks.remove(target);
    }
    // 【自定义修复】持久化管理员列表
    GroupInfoManager::getInstance().setAdminList(conferenceId, toAdminPkStrings());
    emit adminListChanged();
}

ToxPk Conference::getSelfPk() const
{
    return idHandler.getSelfPublicKey();
}

ToxPk Conference::getSelfGroupPk() const
{
    return conferenceQuery.getConferenceSelfPublicKey(toxConferenceNum);
}

QStringList Conference::toAdminPkStrings() const
{
    QStringList result;
    for (const ToxPk& pk : adminPks) {
        result << pk.toString();
    }
    return result;
}
