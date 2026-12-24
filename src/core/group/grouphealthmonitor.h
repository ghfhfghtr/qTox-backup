/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#pragma once

#include <QHash>
#include <QObject>
#include <QSet>

#include <cstdint>

class Core;
class QTimer;

namespace Group {

/**
 * @brief 群连接健康检查
 *
 * 职责单一：**只负责周期性检查群是否还连着，断线则尝试重连**。
 *
 * 【为什么需要它】本项目所用的 toxcore 没有提供"群连接断开"回调
 * （tox_callback_group_connection_status 不存在），因此无法靠事件感知掉线。
 * 而群断开后若不重连，这个群就等于废了：成员表不再更新、消息发不出去，
 * 界面上却看不出任何异常。此前的处理只有"重启时按本地群账重入"，
 * 运行期掉线无人过问。
 *
 * 做法：定时问协议层"这个群还连着吗"，断了就调 tox_group_reconnect 拉回来，
 * 并重放一次成员表刷新与离线历史重取。
 */
class HealthMonitor : public QObject
{
    Q_OBJECT

public:
    /**
     * @brief 构造健康检查器
     *
     * @param core 核心
     * @param intervalMs 检查间隔（毫秒）
     */
    explicit HealthMonitor(Core& core, int intervalMs = 15000);

    /**
     * @brief 开始周期性检查
     */
    void start();

    /**
     * @brief 停止检查
     */
    void stop();

    /**
     * @brief 登记一个需要监控的群
     *
     * @param groupId 群编号
     */
    void watchGroup(uint32_t groupId);

    /**
     * @brief 取消监控某个群（退群/解散后调用）
     *
     * @param groupId 群编号
     */
    void forgetGroup(uint32_t groupId);

    /**
     * @brief 立刻检查一次（用于网络恢复等时机）
     */
    void checkNow();

signals:
    /// 某个群掉线后已自动重连成功，通知会话层重取离线历史
    void conferenceReconnectRequested(uint32_t groupId);

private:
    /// 定时器到点：逐个检查已登记的群
    void onTimeout();

    Core& core_;
    QTimer* timer_ = nullptr;
    QSet<uint32_t> watchedGroups_;
    /// 失败只影响退避间隔，不取消有效群的长期监控。
    QHash<uint32_t, int> reconnectFailures_;
    QHash<uint32_t, qint64> nextRetryAt_;
    QHash<uint32_t, qint64> aloneSince_;
    QSet<uint32_t> recovering_;
};

} // namespace Group