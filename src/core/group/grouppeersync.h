/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#pragma once

#include <QObject>

#include <cstdint>

class Core;
class QTimer;

namespace Group {

/**
 * @brief 入群后成员表收敛等待
 *
 * 职责单一：**只做"等成员表稳定"这一件事**。
 *
 * 【为什么需要它】NGC 在入群后会滞后重放 peer 列表，早期的
 * group_peer_join 事件不会为"群里原本就有的成员"补发，
 * 于是刚入群时拿到的成员表是不全的。
 * 原实现靠两个写死的延迟（800ms / 3000ms）各刷一次 —— 那是权宜之计：
 * 网快时白刷一次，网慢时两次都不够，弱网下仍会出现"成员不显示"。
 *
 * 【为什么不能改用事件】本项目所用的 toxcore 并没有 NGC 的
 * peer 列表变化回调（tox_callback_conference_peer_list_changed 是老
 * conference 协议的，对 group 不适用），没有可靠事件可挂。
 *
 * 做法：轮询成员数量，连续若干次不再变化即认为已收敛并停止；
 * 达到上限仍未稳定也停止，避免无限轮询。
 */
class PeerSync : public QObject
{
    Q_OBJECT

public:
    /**
     * @brief 构造等待器
     *
     * @param core 核心
     * @param groupId 群编号
     * @param pollIntervalMs 轮询间隔
     * @param maxStableRounds 连续多少次数量不变就认为收敛
     * @param maxRounds 最多轮询多少轮（兜底，防止一直不收敛）
     */
    explicit PeerSync(Core& core, uint32_t groupId, int pollIntervalMs = 500,
                      int maxStableRounds = 2, int maxRounds = 20);

    /**
     * @brief 开始等待收敛（收敛后自动销毁自身）
     */
    void start();

signals:
    /// 成员表已收敛（无论是因为稳定还是达到轮询上限）
    void peerListSettled(uint32_t groupId);

private:
    /// 每轮轮询：比对成员数量，没变就多记一次稳定
    void onPoll();

    Core& core_;
    uint32_t groupId_;
    int maxStableRounds_;
    int maxRounds_;
    int stableRounds_ = 0;
    int rounds_ = 0;
    int lastPeerCount_ = -1;
    QTimer* timer_ = nullptr;
};

} // namespace Group