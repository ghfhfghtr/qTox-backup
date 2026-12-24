/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "src/core/toxpk.h"
#include <QHash>
#include <QList>

// 多人输入状态只保存在内存；稳定排序、去重和过期规则共用一处。
class TypingState
{
public:
    explicit TypingState(qint64 lifetimeMs) : lifetime(lifetimeMs) {}
    bool update(const ToxPk& peer, bool active, qint64 now)
    {
        if (peer.isEmpty()) return false;
        if (!active) return remove(peer);
        if (expires.contains(peer)) {
            expires[peer] = now + lifetime;
            return false;
        }
        if (expires.size() >= 256) return false;
        expires.insert(peer, now + lifetime);
        order.append(peer);
        return true;
    }
    bool remove(const ToxPk& peer)
    {
        if (!expires.remove(peer)) return false;
        order.removeAll(peer);
        return true;
    }
    bool expire(qint64 now)
    {
        bool changed = false;
        const auto current = order;
        for (const auto& peer : current)
            if (expires.value(peer) <= now) changed = remove(peer) || changed;
        return changed;
    }
    void clear() { expires.clear(); order.clear(); }
    const QList<ToxPk>& participants() const { return order; }
private:
    qint64 lifetime;
    QHash<ToxPk, qint64> expires;
    QList<ToxPk> order;
};
