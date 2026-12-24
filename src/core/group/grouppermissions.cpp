/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "grouppermissions.h"

#include "src/core/core.h"

#include <QObject>

#include <limits>

namespace Group {

namespace {

/** 找不到成员编号时的哨兵值 */
constexpr uint32_t kUnknownPeer = std::numeric_limits<uint32_t>::max();

/** 操作的中文名，用于拼接拒绝理由 */
QString actionName(Action action)
{
    switch (action) {
    case Action::KickPeer:
        return QObject::tr("移出成员");
    case Action::GrantModerator:
        return QObject::tr("设置管理员");
    case Action::RevokeModerator:
        return QObject::tr("取消管理员");
    case Action::SetPassword:
        return QObject::tr("设置群密码");
    case Action::SetPeerLimit:
        return QObject::tr("设置人数上限");
    case Action::SetTopicLock:
        return QObject::tr("锁定群名");
    }
    return QString();
}

} // namespace

bool Permissions::isFounder(Core& core, uint32_t groupId)
{
    return core.getGroupSelfRole(groupId) == TOX_GROUP_ROLE_FOUNDER;
}

bool Permissions::canModerate(Core& core, uint32_t groupId)
{
    const Tox_Group_Role role = core.getGroupSelfRole(groupId);
    return role == TOX_GROUP_ROLE_FOUNDER || role == TOX_GROUP_ROLE_MODERATOR;
}

bool Permissions::isPeerFounder(Core& core, uint32_t groupId, uint32_t peerNumber)
{
    if (peerNumber == kUnknownPeer) {
        return false;
    }
    return core.getGroupPeerRole(groupId, peerNumber) == TOX_GROUP_ROLE_FOUNDER;
}

Decision Permissions::checkOwnAction(Core& core, uint32_t groupId, Action action)
{
    const Tox_Group_Role selfRole = core.getGroupSelfRole(groupId);

    // 自己不在群里（角色读不到时 toxcore 返回的就是 USER）
    const bool isFounder = selfRole == TOX_GROUP_ROLE_FOUNDER;
    const bool isModerator = selfRole == TOX_GROUP_ROLE_MODERATOR;

    switch (action) {
    case Action::KickPeer:
        if (isFounder || isModerator) {
            return Decision::allow();
        }
        return Decision::deny(QObject::tr("只有群主或管理员可以移出成员"));

    case Action::GrantModerator:
    case Action::RevokeModerator:
    case Action::SetPassword:
    case Action::SetPeerLimit:
    case Action::SetTopicLock:
        if (isFounder) {
            return Decision::allow();
        }
        return Decision::deny(QObject::tr("只有群主可以%1").arg(actionName(action)));
    }

    return Decision::deny(QObject::tr("无法确认当前身份"));
}

Decision Permissions::checkPeerAction(Core& core, uint32_t groupId, uint32_t senderPeerNumber,
                                       Action action)
{
    // 发送者不在群里
    if (senderPeerNumber == kUnknownPeer) {
        return Decision::deny(QObject::tr("发送者不在该群，已拒绝"));
    }

    const Tox_Group_Role role = core.getGroupPeerRole(groupId, senderPeerNumber);

    switch (action) {
    case Action::KickPeer:
        if (role == TOX_GROUP_ROLE_FOUNDER || role == TOX_GROUP_ROLE_MODERATOR) {
            return Decision::allow();
        }
        return Decision::deny(QObject::tr("发送者不是管理员，已拒绝其移出成员的请求"));

    case Action::GrantModerator:
    case Action::RevokeModerator:
        if (role == TOX_GROUP_ROLE_FOUNDER) {
            return Decision::allow();
        }
        return Decision::deny(QObject::tr("发送者不是群主，已拒绝其设置管理员的请求"));

    case Action::SetPassword:
    case Action::SetPeerLimit:
    case Action::SetTopicLock:
        if (role == TOX_GROUP_ROLE_FOUNDER) {
            return Decision::allow();
        }
        return Decision::deny(QObject::tr("发送者不是群主，已拒绝"));
    }

    return Decision::deny(QObject::tr("未知操作，已拒绝"));
}

} // namespace Group