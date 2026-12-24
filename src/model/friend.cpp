/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */


#include "friend.h"

#include "src/model/networkqualitymonitor.h"
#include "src/model/status.h"
#include "src/persistence/profile.h"
#include "src/widget/form/chatform.h"

#include <QDebug>

#include <utility>

Friend::Friend(uint32_t friendId_, ToxPk friendPk_, QString userAlias_, QString userName_)
    : userName{std::move(userName_)}
    , userAlias{std::move(userAlias_)}
    , friendPk{std::move(friendPk_)}
    , friendId{friendId_}
    , hasNewEvents{false}
    , friendStatus{Status::Status::Offline}
{
    if (userName.isEmpty()) {
        userName = friendPk.toString();
    }
}

Friend::~Friend()
{
    // 【自定义】兜底退订：正常路径是好友条目析构时先退订，这里防条目缺失的边界情况
    NetworkQualityMonitor::instance().unwatch(this);
}

/**
 * @brief Friend::setName sets a new username for the friend
 * @param _name new username, sets the public key if _name is empty
 */
void Friend::setName(const QString& _name)
{
    QString name = _name;
    if (name.isEmpty()) {
        name = friendPk.toString();
    }

    // save old displayed name to be able to compare for changes
    const auto oldDisplayed = getDisplayedName();
    if (userName == userAlias) {
        userAlias.clear(); // Because userAlias was set on name change before (issue #5013)
                           // we clear alias if equal to old name so that name change is visible.
                           // TODO: We should not modify alias on setName.
    }
    if (userName != name) {
        userName = name;
        emit nameChanged(friendPk, name);
    }

    const auto newDisplayed = getDisplayedName();
    if (oldDisplayed != newDisplayed) {
        emit displayedNameChanged(newDisplayed);
    }
}

/**
 * @brief Friend::setAlias sets the alias for the friend
 * @param alias new alias, removes it if set to an empty string
 */
void Friend::setAlias(const QString& alias)
{
    if (userAlias == alias) {
        return;
    }
    emit aliasChanged(friendPk, alias);

    // save old displayed name to be able to compare for changes
    const auto oldDisplayed = getDisplayedName();
    userAlias = alias;

    const auto newDisplayed = getDisplayedName();
    if (oldDisplayed != newDisplayed) {
        emit displayedNameChanged(newDisplayed);
    }
}

void Friend::setStatusMessage(const QString& message)
{
    if (statusMessage != message) {
        statusMessage = message;
        emit statusMessageChanged(friendPk, message);
    }
}

QString Friend::getStatusMessage() const
{
    return statusMessage;
}

/**
 * @brief Friend::getDisplayedName Gets the name that should be displayed for a user
 * @return a QString containing either alias, username or public key
 * @note This function and corresponding signal should be preferred over getting
 *       the name or alias directly.
 */
QString Friend::getDisplayedName() const
{
    if (userAlias.isEmpty()) {
        return userName;
    }

    return userAlias;
}

QString Friend::getDisplayedName(const ToxPk& contact) const
{
    // Message sender metadata can temporarily lag behind the contact list after a refresh.
    // This is a one-to-one chat, so its own stable identity remains authoritative.
    // Release builds already returned this chat's name; debug builds must do the same.
    if (contact != friendPk) {
        qWarning() << "[Friend] Ignoring stale contact while resolving one-to-one chat display name";
    }

    return getDisplayedName();
}

bool Friend::hasAlias() const
{
    return !userAlias.isEmpty();
}

QString Friend::getUserName() const
{
    return userName;
}

const ToxPk& Friend::getPublicKey() const
{
    return friendPk;
}

uint32_t Friend::getId() const
{
    return friendId;
}

const ChatId& Friend::getPersistentId() const
{
    return friendPk;
}

void Friend::setEventFlag(bool flag)
{
    hasNewEvents = flag;
    emit eventFlagChanged(flag);
}

bool Friend::getEventFlag() const
{
    return hasNewEvents;
}

int Friend::getUnreadMessages() const
{
    return unreadMessages;
}

void Friend::addUnreadMessage()
{
    ++unreadMessages;
    emit unreadMessagesChanged(unreadMessages);
}

void Friend::resetUnreadMessages()
{
    if (unreadMessages != 0) {
        unreadMessages = 0;
        emit unreadMessagesChanged(0);
    }
}

void Friend::setStatus(Status::Status s)
{
    if (!Status::isOnline(s)) setTyping(false);
    const bool wasOnline = Status::isOnline(getStatus());
    if (friendStatus == s) {
        return;
    }

    friendStatus = s;
    const bool nowOnline = Status::isOnline(getStatus());

    emit statusChanged(friendPk, friendStatus);
    if (wasOnline && !nowOnline) {
        emit onlineOfflineChanged(friendPk, false);
    } else if (!wasOnline && nowOnline) {
        emit onlineOfflineChanged(friendPk, true);
    }
}

Status::Status Friend::getStatus() const
{
    return friendStatus;
}

void Friend::setTyping(bool typing)
{
    if (remoteTyping == typing) return;
    remoteTyping = typing;
    emit typingChanged(typing);
}

void Friend::setConnectionType(int type)
{
    if (connectionType == type) {
        return;
    }

    connectionType = type;
    emit connectionTypeChanged(connectionType);
}

int Friend::getConnectionType() const
{
    return connectionType;
}
