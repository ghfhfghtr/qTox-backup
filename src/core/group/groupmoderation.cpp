/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "groupmoderation.h"

#include "src/core/core.h"

#include <QObject>
#include <QString>

#include <limits>

namespace Group {

namespace {

/** 找不到成员编号时的哨兵值 */
constexpr uint32_t kUnknownPeer = std::numeric_limits<uint32_t>::max();

} // namespace

ModerationResult Moderation::verifyRemoteSender(Core& core, uint32_t groupId,
                                                uint32_t senderPeerNumber, Action action)
{
    const Decision decision = Permissions::checkPeerAction(core, groupId, senderPeerNumber, action);
    if (!decision.allowed) {
        return ModerationResult::fail(decision.reason);
    }
    return ModerationResult::ok();
}

ModerationResult Moderation::kickPeer(Core& core, uint32_t groupId, const ToxPk& targetPk)
{
    // 第一步：自己有没有权限
    const Decision own = Permissions::checkOwnAction(core, groupId, Action::KickPeer);
    if (!own.allowed) {
        return ModerationResult::fail(own.reason);
    }

    // 第二步：公钥转群内成员编号
    const uint32_t peerNumber = core.getConferencePeerNumber(groupId, targetPk);
    if (peerNumber == kUnknownPeer) {
        return ModerationResult::fail(QObject::tr("该成员已不在群里"));
    }

    // 第三步：走协议层真正踢人（权限由协议再次校验，并同步给所有成员）
    QString error;
    if (!core.kickGroupPeer(groupId, peerNumber, &error)) {
        return ModerationResult::fail(error);
    }

    /* 协议层注意：tox_group_kick_peer 不会为调用方触发 group_peer_exit 事件，
     * 所以这里主动广播一次成员表刷新，让本地界面立刻把被移出者去掉。
     * 否则要等到下次成员表变化，界面上会一直留着这个已经不在群里的人。 */
    core.emitPeerlistRefresh(groupId);

    return ModerationResult::ok();
}

ModerationResult Moderation::setModerator(Core& core, uint32_t groupId, const ToxPk& targetPk,
                                          bool isAdmin)
{
    const Action action = isAdmin ? Action::GrantModerator : Action::RevokeModerator;

    // 第一步：设置管理员仅限群主
    const Decision own = Permissions::checkOwnAction(core, groupId, action);
    if (!own.allowed) {
        return ModerationResult::fail(own.reason);
    }

    // 第二步：公钥转群内成员编号
    const uint32_t peerNumber = core.getConferencePeerNumber(groupId, targetPk);
    if (peerNumber == kUnknownPeer) {
        return ModerationResult::fail(QObject::tr("该成员已不在群里"));
    }

    // 不能动群主自己的权限
    if (core.getGroupPeerRole(groupId, peerNumber) == TOX_GROUP_ROLE_FOUNDER) {
        return ModerationResult::fail(QObject::tr("不能修改群主的权限"));
    }

    // 第三步：走协议层真正改角色
    const Tox_Group_Role role = isAdmin ? TOX_GROUP_ROLE_MODERATOR : TOX_GROUP_ROLE_USER;
    QString error;
    if (!core.setGroupPeerRole(groupId, peerNumber, role, &error)) {
        return ModerationResult::fail(error);
    }

    // 角色变了，成员表需要重画（界面上的管理员标记依赖角色）
    core.emitPeerlistRefresh(groupId);

    return ModerationResult::ok();
}

} // namespace Group