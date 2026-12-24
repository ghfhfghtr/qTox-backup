/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "grouphealthmonitor.h"

#include "src/core/core.h"

#include <QTimer>
#include <QDateTime>
#include <QMutexLocker>
#include "src/persistence/errorlogpath.h"

namespace Group {

HealthMonitor::HealthMonitor(Core& core, int intervalMs)
    : QObject(&core)
    , core_(core)
{
    timer_ = new QTimer(this);
    timer_->setInterval(intervalMs);
    connect(timer_, &QTimer::timeout, this, &HealthMonitor::onTimeout);
}

void HealthMonitor::start()
{
    if (!timer_->isActive()) {
        timer_->start();
    }
}

void HealthMonitor::stop()
{
    timer_->stop();
}

void HealthMonitor::watchGroup(uint32_t groupId)
{
    watchedGroups_.insert(groupId);
    reconnectFailures_.remove(groupId);
}

void HealthMonitor::forgetGroup(uint32_t groupId)
{
    watchedGroups_.remove(groupId);
    reconnectFailures_.remove(groupId);
    nextRetryAt_.remove(groupId);
    aloneSince_.remove(groupId);
    recovering_.remove(groupId);
}

void HealthMonitor::checkNow()
{
    onTimeout();
}

void HealthMonitor::onTimeout()
{
    const QMutexLocker<QRecursiveMutex> lock{&core_.coreLoopLock};
    if (!core_.tox || !core_.isConnected) return;
    const auto now = QDateTime::currentMSecsSinceEpoch();
    const QSet<uint32_t> groupIds = watchedGroups_;
    for (const uint32_t groupId : groupIds) {
        if (core_.getConferencePersistentId(groupId).isEmpty()) {
            forgetGroup(groupId);
            continue;
        }
        // 正在接受邀请时已有独立握手与超时策略，不能被健康检查打断。
        if (core_.pendingGroupJoins.contains(groupId) || core_.retiringGroupJoins.contains(groupId)) continue;
        const auto peers = core_.getConferencePeerPkNameAndOnline(groupId);
        bool reachable = false;
        for (const auto& peer : peers)
            if (std::get<0>(peer) != core_.getSelfPublicKey() && std::get<2>(peer)) reachable = true;
        if (reachable) {
            // 成员可能在短期同步结束后才真正连通；每轮确认可达都检查暂存队列。
            core_.flushPendingGroupMessagesForSync(groupId);
            reconnectFailures_.remove(groupId);
            nextRetryAt_.remove(groupId);
            aloneSince_.remove(groupId);
            if (recovering_.remove(groupId)) {
                core_.emitPeerlistRefresh(groupId);
                core_.flushPendingGroupMessagesForSync(groupId);
                qtoxDiagnosticEvent("群连接", "确认恢复通信", QStringLiteral("群=%1").arg(groupId), 0);
                emit conferenceReconnectRequested(groupId);
            }
            continue;
        }
        Tox_Err_Group_State_Query stateErr = TOX_ERR_GROUP_STATE_QUERY_OK;
        const Tox_Group_Privacy_State privacy =
            tox_group_get_privacy_state(core_.tox.get(), groupId, &stateErr);
        // 私有群由协议层定时向已保存成员重连；无论当前是否已连上其他成员，强制 tox_group_reconnect
        // 都会清空成员列表、发送退群通知并打断协议层重连，导致反复掉线和需要重新邀请。
        if (stateErr == TOX_ERR_GROUP_STATE_QUERY_OK && privacy == TOX_GROUP_PRIVACY_STATE_PRIVATE) {
            continue;
        }
        if (core_.isGroupConnected(groupId)) {
            if (!aloneSince_.contains(groupId)) aloneSince_.insert(groupId, now);
            if (now - aloneSince_.value(groupId) < 300000) continue;
            Tox_Err_Group_Self_Query error;
            const auto role = tox_group_self_get_role(core_.tox.get(), groupId, &error);
            // 独处的群主保持正常建群状态，不能打断尚未接受的邀请。
            if (error == TOX_ERR_GROUP_SELF_QUERY_OK && role == TOX_GROUP_ROLE_FOUNDER) continue;
        }
        if (now < nextRetryAt_.value(groupId, 0)) continue;
        QString error;
        if (!core_.reconnectGroup(groupId, &error)) {
            const int failures = qMin(20, reconnectFailures_.value(groupId) + 1);
            reconnectFailures_[groupId] = failures;
            nextRetryAt_[groupId] = now + qMin(300000, 15000 * (1 << qMin(4, failures)));
            qtoxDiagnosticEvent("群连接", "重连请求失败", QStringLiteral("群=%1 连续失败=%2 原因=%3")
                .arg(groupId).arg(failures).arg(error), 30000, true);
            continue;
        }
        recovering_.insert(groupId);
        nextRetryAt_[groupId] = now + 120000;
        qtoxDiagnosticEvent("群连接", "已请求重连，等待真实成员", QStringLiteral("群=%1").arg(groupId), 30000);
        core_.emitPeerlistRefresh(groupId);
    }
}

} // namespace Group
