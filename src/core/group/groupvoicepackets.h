/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <QByteArray>
#include <QMetaType>
#include <optional>

namespace Group {
// Versioned NGC control/audio envelope. Audio payload stays below toxcore's
// custom-packet limit and unknown clients safely ignore this opcode.
struct VoicePacket final
{
    enum class Type : unsigned char { Invite = 1, Join = 2, Leave = 3, Audio = 4, End = 5 };
    static constexpr unsigned char Opcode = 0x34;
    static constexpr int HeaderSize = 13;
    static constexpr int MaxAudioBytes = 1200;
    Type type{};
    quint32 callId{};
    quint16 sequence{};
    QByteArray payload;

    static QByteArray encode(Type type, quint32 callId, quint16 sequence, const QByteArray& payload)
    {
        if (payload.size() > MaxAudioBytes) return {};
        QByteArray out("\x34QGVA\x01", 6);
        out.append(char(type));
        for (int shift = 24; shift >= 0; shift -= 8) out.append(char((callId >> shift) & 0xff));
        out.append(char((sequence >> 8) & 0xff));
        out.append(char(sequence & 0xff));
        out += payload;
        return out;
    }
    static std::optional<VoicePacket> decode(const QByteArray& packet)
    {
        if (packet.size() < HeaderSize || packet.size() > HeaderSize + MaxAudioBytes
            || packet.left(6) != QByteArray("\x34QGVA\x01", 6)) return {};
        const auto rawType = static_cast<unsigned char>(packet[6]);
        if (rawType < 1 || rawType > 5) return {};
        quint32 callId = 0;
        for (int i = 0; i < 4; ++i) callId = (callId << 8) | static_cast<unsigned char>(packet[7 + i]);
        const quint16 sequence = (quint16(static_cast<unsigned char>(packet[11])) << 8)
                                 | static_cast<unsigned char>(packet[12]);
        return VoicePacket{static_cast<Type>(rawType), callId, sequence, packet.mid(13)};
    }
};
}
Q_DECLARE_METATYPE(Group::VoicePacket)
