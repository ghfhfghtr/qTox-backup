/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QString>
#include <QStringList>
#include <QStringView>

#include <cstdint>
#include <optional>

namespace FriendControlProtocol {

/// Tox 官方无损自定义包 ID：172 (0xAC) 专用于单聊控制帧，188 (0xBC) 保留给群身份绑定。
inline constexpr uint8_t kPacketId = 0xAC;
inline constexpr uint8_t kGroupBindingPacketId = 0xBC;
inline constexpr char kMagic[] = "QTC1";
inline constexpr int kMagicLength = 4;
inline constexpr int kMessageIdLength = 16;
inline constexpr int kHeaderSize = 1 + kMagicLength + 1 + kMessageIdLength;
inline constexpr char kSeparator = '\x1F';
inline constexpr int kFallbackMaxPacketSize = 1373;

enum class Opcode : uint8_t {
    Recall = 0x01,
    Edit = 0x02,
    Reply = 0x03,
    Reaction = 0x04,
    ReadReceipt = 0x05,
    Pin = 0x06,
    Unpin = 0x07,
};

struct DecodedFrame {
    Opcode opcode = Opcode::Recall;
    QString messageId;
    QString text;
};

int maxTextPayloadBytes(int maxPacketSize = kFallbackMaxPacketSize);
bool isValidMessageId(QStringView messageId);
QString normalizeMessageId(const QString& messageId);

QByteArray encodeRecall(const QString& messageId);
QByteArray encodeEdit(const QString& messageId, const QString& newContent,
                      int maxPacketSize = kFallbackMaxPacketSize);
QByteArray encodeReply(const QString& replyToId, const QString& replyContent,
                       int maxPacketSize = kFallbackMaxPacketSize);
QByteArray encodeReaction(const QString& messageId, const QString& reaction,
                          int maxPacketSize = kFallbackMaxPacketSize);
QByteArray encodeReadReceipt(const QString& messageId);
QByteArray encodePin(const QString& messageId, const QString& preview,
                     int maxPacketSize = kFallbackMaxPacketSize);
QByteArray encodeUnpin(const QString& messageId);

bool isLosslessControlPacket(QByteArrayView data);
std::optional<DecodedFrame> decodeLosslessPacket(QByteArrayView data);
std::optional<DecodedFrame> decodeLegacyMessageFrame(QByteArrayView data);

QString contentDigest(const QString& content);
QString senderContentDigest(const QString& senderPubKey, const QString& content);
QStringList candidateIds(const QString& senderPubKey, const QString& content,
                         const QString& storedMessageId = {});
bool matchesMessageId(const QString& targetId, const QString& senderPubKey,
                      const QString& content, const QString& storedMessageId = {});

} // namespace FriendControlProtocol
