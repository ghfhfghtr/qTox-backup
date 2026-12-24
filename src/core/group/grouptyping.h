/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QByteArray>
#include <optional>

namespace Group {
// 独立控制包，不使用聊天文本或好友消息类型，旧客户端会忽略未知操作码。
struct TypingPackets {
    static constexpr unsigned char Opcode = 0x33;
    static constexpr int RefreshMs = 3000;
    static constexpr int IdleMs = 5000;
    static constexpr int ExpireMs = 10000;
    static QByteArray encode(bool active)
    {
        QByteArray packet("\x33QTYP\x01", 6);
        packet.append(active ? char(1) : char(0));
        return packet;
    }
    static std::optional<bool> decode(const QByteArray& packet)
    {
        if (packet.size() != 7 || packet.left(6) != QByteArray("\x33QTYP\x01", 6)
            || (packet[6] != char(0) && packet[6] != char(1))) return {};
        return packet[6] == char(1);
    }
};
}
