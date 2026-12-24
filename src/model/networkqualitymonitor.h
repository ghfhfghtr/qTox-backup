/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#pragma once

#include <QHash>
#include <QObject>
#include <QPair>
#include <QVector>

#include "src/core/toxpk.h"

class Friend;
class QTimer;

/* 【自定义·公用组件】网络质量监测器：
 * 全应用只维护一个 3 秒评估定时器，按好友聚合"连接方式 + 连接稳定性"，
 * 评估出 0~4 格信号强度与"是否在波动"。侧栏信号格显示与发文件前弹窗提醒
 * 都读这里的结果，同一功能只保留这一份实现，避免各处再写自己的判断。
 *
 * 评估模型（诚实取舍）：tox 没有可用的往返延迟接口，而"已读回执"要等对方
 * 打开聊天窗才回、根本测不出网络延迟，所以不用延迟，改用两组可靠信号综合估算：
 *   - 离线 / 被屏蔽            → 0 格（灰）
 *   - 60 秒内连接翻转 ≥2 次     → 1 格（红）+ 波动（格子跳动，提示网络不稳）
 *   - UDP 直连在线             → 4 格（绿，好）
 *   - TCP 中继在线             → 2 格（黄，中继意味着直连失败、网络一般）
 *   - 在线但连接方式回调尚未到达 → 3 格（黄绿，兜底不误报）
 *
 * 订阅方式：条目创建时 watch(Friend*)，条目销毁时 unwatch(该指针)。
 * 评估结果一变就发 qualityChanged(pk, bars, fluctuating)；qualityFor(pk) 供发送前即时查询。 */
class NetworkQualityMonitor : public QObject
{
    Q_OBJECT
public:
    static NetworkQualityMonitor& instance();  // 全局唯一实例

    void watch(Friend* frnd);            // 订阅某好友（侧栏条目创建时调）
    void unwatch(const Friend* frnd);    // 退订（条目销毁时调；只比对指针值，不解引用对象）
    QPair<int, bool> qualityFor(const ToxPk& pk) const;  // 即时查询：{格数, 是否波动}

signals:
    // 某好友评估结果变化：bars=0~4 信号格数，fluctuating=是否波动中（格子跳动）
    void qualityChanged(const ToxPk& pk, int bars, bool fluctuating);

private:
    NetworkQualityMonitor();
    ~NetworkQualityMonitor() override;
    NetworkQualityMonitor(const NetworkQualityMonitor&) = delete;
    NetworkQualityMonitor& operator=(const NetworkQualityMonitor&) = delete;

    void evaluateAll();                            // 定时器入口：逐个评估订阅中的好友
    QPair<int, bool> evaluateOne(Friend* frnd) const;  // 单好友评估（纯查询）
    void pruneFlips(const ToxPk& pk);              // 清掉 60 秒窗口外的历史翻转记录

    struct WatchEntry {
        Friend* frnd = nullptr;   // 裸指针：生命周期由 FriendList 管，有双保险清理（见 cpp）
        QVector<qint64> flips;    // 近期连接翻转时间戳（毫秒），判定波动用
        int lastBars = -1;        // 上次评估格数（-1=尚未评估）
        bool lastFluct = false;   // 上次是否波动
    };

    QHash<ToxPk, WatchEntry> entries;  // 订阅中的好友
    QTimer* tickTimer = nullptr;       // 共用评估定时器（3 秒）
};
