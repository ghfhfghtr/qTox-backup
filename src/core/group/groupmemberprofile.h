/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QByteArray>
#include <QCryptographicHash>
#include <QDateTime>
#include <QHash>
#include <QSet>
#include <QString>
#include <QVector>
#include <QtEndian>
#include <optional>

namespace Group {
// 成员头像只允许由该群成员本人发送；分片有大小、数量和存活时间限制。
class MemberProfilePackets {
public:
    static constexpr char Hello = 0x30;
    static constexpr char Avatar = 0x31;
    static constexpr char Request = 0x32;
    static constexpr int MaxBytes = 65536;
    static constexpr int ChunkBytes = 1000;
    static constexpr qint64 HelloIntervalMs = 60000;
    static QVector<QByteArray> avatarPackets(const QByteArray& data)
    {
        QVector<QByteArray> result;
        if (data.size() > MaxBytes) return result;
        const auto hash = QCryptographicHash::hash(data, QCryptographicHash::Sha256);
        for (int offset = 0; offset < data.size() || (offset == 0 && data.isEmpty()); offset += ChunkBytes) {
            QByteArray packet(1, Avatar);
            packet += hash;
            const quint32 total = qToLittleEndian(quint32(data.size()));
            const quint32 start = qToLittleEndian(quint32(offset));
            packet.append(reinterpret_cast<const char*>(&total), 4);
            packet.append(reinterpret_cast<const char*>(&start), 4);
            packet += data.mid(offset, ChunkBytes);
            result.append(packet);
        }
        return result;
    }
    void discard(const QString& sender) { states.remove(sender); }
    std::optional<QByteArray> receive(const QString& sender, const QByteArray& packet)
    {
        if (packet.size() < 41 || packet[0] != Avatar) return {};
        const quint32 total = qFromLittleEndian<quint32>(packet.constData() + 33);
        const quint32 offset = qFromLittleEndian<quint32>(packet.constData() + 37);
        const auto payload = packet.mid(41);
        if (total > MaxBytes || offset > total || offset % ChunkBytes != 0
            || payload.size() != qMin<quint32>(ChunkBytes, total - offset)
            || (total > 0 && payload.isEmpty())) return {};
        const auto now = QDateTime::currentMSecsSinceEpoch();
        for (auto it = states.begin(); it != states.end();) {
            if (now - it->updated > 30000) it = states.erase(it);
            else ++it;
        }
        if (!states.contains(sender) && states.size() >= 64) return {};
        auto& a = states[sender];
        const auto hash = packet.mid(1, 32);
        if (a.hash != hash || a.bytes.size() != total) {
            a = {};
            a.hash = hash;
            a.bytes.resize(total);
        }
        a.updated = now;
        if (!a.offsets.contains(offset)) {
            a.offsets.insert(offset);
            a.received += payload.size();
            for (int i = 0; i < payload.size(); ++i) a.bytes[offset + i] = payload[i];
        }
        if (a.received != total) return {};
        const QByteArray result = a.bytes;
        states.remove(sender);
        if (QCryptographicHash::hash(result, QCryptographicHash::Sha256) != hash) return {};
        return result;
    }
private:
    struct Assembly {
        QByteArray hash;
        QByteArray bytes;
        QSet<quint32> offsets;
        qsizetype received = 0;
        qint64 updated = 0;
    };
    QHash<QString, Assembly> states;
};
}
