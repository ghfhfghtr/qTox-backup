/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2015-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */


#include "avatarbroadcaster.h"

#include "src/core/core.h"
#include "src/core/corefile.h"
#include "src/model/status.h"
#include "src/persistence/errorlogpath.h"

#include <QDebug>
#include <QObject>

/**
 * @class AvatarBroadcaster
 *
 * Takes care of broadcasting avatar changes to our friends in a smart way
 * Cache a copy of our current avatar and friends who have received it
 * so we don't spam avatar transfers to a friend who already has it.
 */

AvatarBroadcaster::AvatarBroadcaster(Core& _core)
    : core{_core}
{
    clock.start();
    retryTimer.setInterval(15000);
    connect(&retryTimer, &QTimer::timeout, this, [this] {
        const auto pending = pendingRetries.keys();
        for (auto id : pending)
            if (pendingRetries.value(id).after <= clock.elapsed()) sendAvatarTo(id);
        if (pendingRetries.isEmpty()) retryTimer.stop();
    });
}

/**
 * @brief Set our current avatar.
 * @param data Byte array on avatar.
 */
void AvatarBroadcaster::setAvatar(QByteArray data)
{
    /* 【头像诊断】发送端埋点：确认"我的头像是否被登记、发给谁"。
     * 若此行不出现，说明头像压根没进广播器，后续全链路无从谈起。 */
    qDebug().nospace() << "[AvatarDiag] 广播端: 收到本端头像, 字节数=" << data.size()
                      << (data.isEmpty() ? "(空! 未设置头像或读取失败)" : "");

    if (avatarData == data) {
        qDebug() << "[AvatarDiag] 广播端: 头像未变化, 不重新发送";
        return;
    }

    avatarData = data;
    core.setGroupMemberAvatar(data);
    friendsSentTo.clear();
    pendingRetries.clear();

    const QVector<uint32_t> friends = core.getFriendList();
    qDebug().nospace() << "[AvatarDiag] 广播端: 好友总数=" << friends.size()
                      << ", 开始逐个发送";
    for (const uint32_t friendId : friends) {
        sendAvatarTo(friendId);
    }
}

/**
 * @brief Send our current avatar to this friend, if not already sent
 * @param friendId Id of friend to send avatar.
 */
void AvatarBroadcaster::sendAvatarTo(uint32_t friendId)
{
    if (pendingRetries.contains(friendId) && pendingRetries.value(friendId).after > clock.elapsed()) return;
    if (friendsSentTo.contains(friendId) && friendsSentTo[friendId]) {
        qDebug().nospace() << "[AvatarDiag] 发送端: 好友" << friendId << " 本次会话已发过, 跳过";
        return;
    }

    if (!core.isFriendOnline(friendId)) {
        pendingRetries.remove(friendId);
        qDebug().nospace() << "[AvatarDiag] 发送端: 好友" << friendId
                          << " 当前离线, 无法发送(等其上线后自动补发)";
        return;
    }

    if (avatarData.isEmpty()) {
        qDebug().nospace() << "[AvatarDiag] 发送端: 好友" << friendId
        // 【自定义修改】彻底禁用空头像握手广播，不发送0字节头像包
                            << " 在线, 但本端头像为空, 无从发送";
        return;
    }

    CoreFile* coreFile = core.getCoreFile();
    if (coreFile == nullptr) {
        qWarning().nospace() << "[AvatarDiag] 发送端: CoreFile 为空, 无法发送";
    }
    if (!coreFile || !coreFile->sendAvatarFile(friendId, avatarData)) {
        auto& retry = pendingRetries[friendId];
        retry.attempts = qMin(retry.attempts + 1, 6);
        retry.after = clock.elapsed() + qMin(300000, 15000 * (1 << (retry.attempts - 1)));
        if (!retryTimer.isActive()) retryTimer.start();
        qtoxDiagnosticEvent("头像同步", "头像报价等待重试", QStringLiteral("好友=%1 尝试=%2 等待毫秒=%3")
            .arg(friendId).arg(retry.attempts).arg(retry.after - clock.elapsed()), 5000);
        return;
    }
    friendsSentTo[friendId] = true; // 只有通信库接受报价才登记，不能把发送失败记为已发送。
    pendingRetries.remove(friendId);
    qDebug().nospace() << "[AvatarDiag] 发送端: 已向好友" << friendId
                      << " 发起头像传输, 字节数=" << avatarData.size();
}

/**
 * @brief Setup auto broadcast sending avatar.
 * @param state If true, we automatically broadcast our avatar to friends when they come online.
 */
void AvatarBroadcaster::enableAutoBroadcast(bool state)
{
    disconnect(&core, nullptr, this, nullptr);
    if (state) {
        connect(&core, &Core::friendStatusChanged, this,
                [this](uint32_t friendId, Status::Status status) {
                    if (status == Status::Status::Offline) {
                        friendsSentTo.remove(friendId);
                        pendingRetries.remove(friendId);
                        return;
                    }
                    sendAvatarTo(friendId);
                });
        connect(&core, &Core::friendRemoved, this, [this](uint32_t id) {
            friendsSentTo.remove(id);
            pendingRetries.remove(id);
        });
    } else {
        retryTimer.stop();
        pendingRetries.clear();
    }
}
