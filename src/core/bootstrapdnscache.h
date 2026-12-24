/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QHash>
#include <QString>

// Bootstrap DNS results are temporary: a network change or node migration can
// make a formerly valid address stale. The cache is used only on Core's thread.
class BootstrapDnsCache final {
public:
    static constexpr qint64 lifetimeMs = 5 * 60 * 1000;
    QString lookup(const QString& host, qint64 nowMs)
    {
        auto it = entries.find(host);
        if (it == entries.end()) return {};
        if (nowMs < it->savedAt || nowMs - it->savedAt >= lifetimeMs) {
            entries.erase(it);
            return {};
        }
        return it->address;
    }
    void insert(const QString& host, const QString& address, qint64 nowMs)
    {
        entries.insert(host, {address, nowMs});
    }
private:
    struct Entry { QString address; qint64 savedAt; };
    QHash<QString, Entry> entries;
};
