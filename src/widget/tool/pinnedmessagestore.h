/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <QDateTime>
#include <QDir>
#include <QList>
#include <QSettings>
#include <QString>

// 保存置顶消息定位信息及摘要（文件名或消息正文），用于跨端同步与多条跳转。
class PinnedMessageStore
{
public:
    struct Entry {
        QString fingerprint;
        QString sender;
        qint64 timeMs = 0;
        QString preview;
        bool valid() const { return !fingerprint.isEmpty() && !sender.isEmpty(); }
        bool operator==(const Entry& other) const
        {
            return fingerprint == other.fingerprint && sender == other.sender
                && (timeMs == 0 || other.timeMs == 0 || timeMs == other.timeMs);
        }
    };

    PinnedMessageStore(const QString& directory, const QString& account, const QString& chat)
        : path(QDir(directory).filePath(QStringLiteral("pinned-messages.ini")))
        , key(account + QLatin1Char('/') + chat)
    {}

    QList<Entry> loadAll() const
    {
        QSettings settings(path, QSettings::IniFormat);
        settings.beginGroup(key);
        QList<Entry> result;
        if (settings.contains(QStringLiteral("count"))) {
            const int count = qMax(0, settings.value(QStringLiteral("count")).toInt());
            for (int i = 0; i < count; ++i) {
                const QString prefix = QString::number(i) + QLatin1Char('/');
                Entry e{settings.value(prefix + QStringLiteral("fingerprint")).toString(),
                        settings.value(prefix + QStringLiteral("sender")).toString(),
                        settings.value(prefix + QStringLiteral("timeMs")).toLongLong(),
                        settings.value(prefix + QStringLiteral("preview")).toString()};
                if (e.valid() && !result.contains(e)) {
                    result.append(e);
                }
            }
        } else {
            // 兼容旧版单条置顶存储格式
            Entry legacy{settings.value(QStringLiteral("fingerprint")).toString(),
                         settings.value(QStringLiteral("sender")).toString(),
                         settings.value(QStringLiteral("timeMs")).toLongLong(),
                         QString()};
            if (legacy.valid()) {
                result.append(legacy);
            }
        }
        settings.endGroup();
        return result;
    }

    bool saveAll(const QList<Entry>& entries) const
    {
        QSettings settings(path, QSettings::IniFormat);
        settings.remove(key);
        if (!entries.isEmpty()) {
            settings.beginGroup(key);
            settings.setValue(QStringLiteral("count"), entries.size());
            for (int i = 0; i < entries.size(); ++i) {
                const QString prefix = QString::number(i) + QLatin1Char('/');
                settings.setValue(prefix + QStringLiteral("fingerprint"), entries[i].fingerprint);
                settings.setValue(prefix + QStringLiteral("sender"), entries[i].sender);
                settings.setValue(prefix + QStringLiteral("timeMs"), entries[i].timeMs);
                if (!entries[i].preview.isEmpty()) {
                    settings.setValue(prefix + QStringLiteral("preview"), entries[i].preview);
                }
            }
            settings.endGroup();
        }
        settings.sync();
        return settings.status() == QSettings::NoError;
    }

    bool add(const Entry& entry) const
    {
        if (!entry.valid()) return false;
        QList<Entry> entries = loadAll();
        if (!entries.contains(entry)) {
            entries.append(entry);
        }
        return saveAll(entries);
    }

    bool remove(const Entry& entry) const
    {
        QList<Entry> entries = loadAll();
        if (entries.removeAll(entry) == 0) return true;
        return saveAll(entries);
    }

    bool removeByFingerprint(const QString& fingerprint) const
    {
        if (fingerprint.isEmpty()) return true;
        QList<Entry> entries = loadAll();
        const int before = entries.size();
        entries.erase(std::remove_if(entries.begin(), entries.end(),
                                     [&](const Entry& e) { return e.fingerprint == fingerprint; }),
                      entries.end());
        if (entries.size() == before) return true;
        return saveAll(entries);
    }

    bool clearAll() const
    {
        QSettings settings(path, QSettings::IniFormat);
        settings.remove(key);
        settings.sync();
        return settings.status() == QSettings::NoError;
    }

private:
    QString path;
    QString key;
};
