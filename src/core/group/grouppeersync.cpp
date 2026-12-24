/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "grouppeersync.h"
#include "src/persistence/errorlogpath.h"

#include "src/core/core.h"

#include <QTimer>

namespace Group {

PeerSync::PeerSync(Core& core, uint32_t groupId, int pollIntervalMs, int maxStableRounds,
                   int maxRounds)
    : QObject(&core)
    , core_(core)
    , groupId_(groupId)
    , maxStableRounds_(maxStableRounds > 0 ? maxStableRounds : 1)
    , maxRounds_(maxRounds > 0 ? maxRounds : 1)
{
    timer_ = new QTimer(this);
    timer_->setInterval(pollIntervalMs > 0 ? pollIntervalMs : 500);
    // 同编号开始新一轮入群时，旧轮询器必须停止，不得干预复用后的群槽。
    connect(&core, &Core::conferenceJoinStarted, this,
            [this](uint32_t group, const ConferenceId&, const QString&) {
        if (group != groupId_) return;
        timer_->stop();
        deleteLater();
    });
    connect(&core, &Core::conferenceJoinFailed, this,
            [this](uint32_t group, const QString&) {
        if (group != groupId_) return;
        timer_->stop();
        deleteLater();
    });
    connect(timer_, &QTimer::timeout, this, &PeerSync::onPoll);
}

void PeerSync::start()
{
    timer_->start();
}

void PeerSync::onPoll()
{
    QtoxDiagnosticScope diagnostic("同步入群成员名单", groupId_, this);
    ++rounds_;

    const int peerCount = static_cast<int>(core_.getConferenceNumberPeers(groupId_));
    if (peerCount < 0) {
        qWarning() << "[GroupLifecycle] peer sync stopped: group no longer exists" << groupId_;
        timer_->stop();
        deleteLater();
        return;
    }
    diagnostic.stage("刷新当前协议名单");
    // 每轮都刷一次，界面能尽快跟上；稳定性只用来决定何时收手
    core_.emitPeerlistRefresh(groupId_);

    if (peerCount == lastPeerCount_) {
        ++stableRounds_;
    } else {
        stableRounds_ = 0;
        lastPeerCount_ = peerCount;
    }

    // 数量已连续多轮不变，视为收敛；或轮询次数到上限，兜底收手
    if ((stableRounds_ >= maxStableRounds_ && peerCount > 1
         && core_.isGroupPeerConnectedForSync(groupId_)) || rounds_ >= maxRounds_) {
        timer_->stop();
        qDebug().nospace() << "[GrpLog] 成员表收敛 grp=" << groupId_
                           << " 成员数=" << peerCount << " 轮数=" << rounds_
                           << (stableRounds_ >= maxStableRounds_ ? " (已稳定)" : " (达轮数上限)");

        // 收敛后把暂存消息冲出去（掉线期间攒下的）
        if (core_.isGroupPeerConnectedForSync(groupId_)) {
            core_.flushPendingGroupMessagesForSync(groupId_);
        }

        emit peerListSettled(groupId_);
        deleteLater();
    }
}

} // namespace Group