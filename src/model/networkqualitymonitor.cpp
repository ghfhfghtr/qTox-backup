/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "networkqualitymonitor.h"

#include "friend.h"
#include "status.h"

#include <QDateTime>
#include <QTimer>

namespace {
constexpr int kTickIntervalMs = 3000;     // 评估周期：3 秒一次（够灵敏也不打扰）
constexpr qint64 kFlipWindowMs = 60000;   // 波动判定窗口：最近 60 秒
constexpr int kFlipsForFluctuation = 2;   // 窗口内翻转达到该次数即判定"波动"

// 连接方式取值（对应 Tox_Connection 枚举值，Core 已透出为普通 int）
constexpr int kConnectionNone = 0;  // 未连接
constexpr int kConnectionTcp = 1;   // TCP 中继（直连失败绕路，网络一般）
constexpr int kConnectionUdp = 2;   // UDP 直连（网络良好）
}  // namespace

NetworkQualityMonitor& NetworkQualityMonitor::instance()
{
    static NetworkQualityMonitor monitor;
    return monitor;
}

NetworkQualityMonitor::NetworkQualityMonitor()
    : QObject(nullptr)
{
    // 共用一个评估定时器：订阅为空时 evaluateAll 立即返回，无额外开销
    tickTimer = new QTimer(this);
    connect(tickTimer, &QTimer::timeout, this, &NetworkQualityMonitor::evaluateAll);
    tickTimer->start(kTickIntervalMs);
}

NetworkQualityMonitor::~NetworkQualityMonitor() = default;

void NetworkQualityMonitor::watch(Friend* frnd)
{
    if (frnd == nullptr) {
        return;
    }

    const ToxPk pk = frnd->getPublicKey();
    if (entries.contains(pk)) {
        return;  // 已订阅，防重复
    }

    WatchEntry entry;
    entry.frnd = frnd;
    entries.insert(pk, entry);

    // 连接方式一变（上下线、中继↔直连切换都算"翻转"）就记时间戳，供波动判定；
    // context 为本单例：监测器销毁后自动断开，不会悬垂调用
    connect(frnd, &Friend::connectionTypeChanged, this, [this, pk](int) {
        auto it = entries.find(pk);
        if (it != entries.end()) {
            it->flips.append(QDateTime::currentMSecsSinceEpoch());
            pruneFlips(pk);
        }
    });

    // 订阅当下立刻评估一次，让信号格一进列表就显示正确档位
    const auto quality = evaluateOne(frnd);
    auto it = entries.find(pk);
    it->lastBars = quality.first;
    it->lastFluct = quality.second;
    emit qualityChanged(pk, quality.first, quality.second);
}

void NetworkQualityMonitor::unwatch(const Friend* frnd)
{
    if (frnd == nullptr) {
        return;
    }

    // 只比对指针值、不解引用对象：好友对象万一先于条目销毁也不会踩悬垂内存
    for (auto it = entries.begin(); it != entries.end(); ++it) {
        if (it->frnd == frnd) {
            entries.erase(it);
            return;
        }
    }
}

QPair<int, bool> NetworkQualityMonitor::qualityFor(const ToxPk& pk) const
{
    auto it = entries.constFind(pk);
    if (it == entries.constEnd() || it->lastBars < 0) {
        // 未订阅（理论上侧栏条目必在）：按"网络良好"放行，不误拦发送
        return {4, false};
    }

    return {it->lastBars, it->lastFluct};
}

void NetworkQualityMonitor::evaluateAll()
{
    for (auto it = entries.begin(); it != entries.end(); ++it) {
        WatchEntry& entry = *it;
        if (entry.frnd == nullptr) {
            continue;
        }

        pruneFlips(it.key());
        const auto quality = evaluateOne(entry.frnd);
        if (quality.first != entry.lastBars || quality.second != entry.lastFluct) {
            entry.lastBars = quality.first;
            entry.lastFluct = quality.second;
            emit qualityChanged(it.key(), quality.first, quality.second);
        }
    }
}

QPair<int, bool> NetworkQualityMonitor::evaluateOne(Friend* frnd) const
{
    // 离线 / 被屏蔽 → 0 格（灰）
    if (!Status::isOnline(frnd->getStatus())) {
        return {0, false};
    }

    // 60 秒内连接反复翻转 ≥2 次 → 判定网络波动：1 格（红）+ 跳动提示不稳
    auto it = entries.constFind(frnd->getPublicKey());
    const int flipCount = (it != entries.constEnd()) ? it->flips.size() : 0;
    if (flipCount >= kFlipsForFluctuation) {
        return {1, true};
    }

    // 连接方式定档：直连 4 格绿、中继 2 格黄、回调未到 3 格兜底
    switch (frnd->getConnectionType()) {
    case kConnectionUdp:
        return {4, false};
    case kConnectionTcp:
        return {2, false};
    case kConnectionNone:
    default:
        return {3, false};  // 在线状态已是 Online 却还没收到连接方式回调的短暂空档
    }
}

void NetworkQualityMonitor::pruneFlips(const ToxPk& pk)
{
    auto it = entries.find(pk);
    if (it == entries.end()) {
        return;
    }

    const qint64 cutoff = QDateTime::currentMSecsSinceEpoch() - kFlipWindowMs;
    QVector<qint64>& flips = it->flips;
    // 时间戳按发生顺序追加，过期的都在开头，顺序扫掉即可
    int keep = 0;
    while (keep < flips.size() && flips[keep] < cutoff) {
        ++keep;
    }
    if (keep > 0) {
        flips.remove(0, keep);
    }
}
