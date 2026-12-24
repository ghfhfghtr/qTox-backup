/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "friendcontrolprotocol.h"

#include <QCryptographicHash>

#include <algorithm>

namespace FriendControlProtocol {

namespace {

bool isAsciiHex(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

QByteArray normalizedAsciiId(const QString& messageId)
{
    const QByteArray raw = messageId.trimmed().toLatin1();
    if (raw.size() != kMessageIdLength || !std::all_of(raw.cbegin(), raw.cend(), isAsciiHex)) {
        return {};
    }
    return raw.toLower();
}

QByteArray truncateUtf8(const QString& text, int maxBytes)
{
    if (maxBytes <= 0) {
        return {};
    }
    const QByteArray utf8 = text.toUtf8();
    if (utf8.size() <= maxBytes) {
        return utf8;
    }
    int cut = maxBytes;
    while (cut > 0 && (static_cast<unsigned char>(utf8.at(cut)) & 0xC0) == 0x80) {
        --cut;
    }
    return utf8.left(cut);
}

QByteArray buildFrame(Opcode opcode, const QString& messageId, const QByteArray& payload,
                      int maxPacketSize)
{
    const QByteArray idBytes = normalizedAsciiId(messageId);
    if (idBytes.isEmpty()) {
        return {};
    }
    const int effectiveMax = maxPacketSize > 0 ? maxPacketSize : kFallbackMaxPacketSize;
    if (kHeaderSize + payload.size() > effectiveMax) {
        return {};
    }

    QByteArray frame;
    frame.reserve(kHeaderSize + payload.size());
    frame.append(static_cast<char>(kPacketId));
    frame.append(kMagic, kMagicLength);
    frame.append(static_cast<char>(opcode));
    frame.append(idBytes);
    frame.append(payload);
    return frame;
}

std::optional<DecodedFrame> decodeBody(uint8_t rawOpcode, QByteArrayView body)
{
    if (rawOpcode < static_cast<uint8_t>(Opcode::Recall)
        || rawOpcode > static_cast<uint8_t>(Opcode::Unpin)) {
        return std::nullopt;
    }
    if (body.size() < kMessageIdLength) {
        return std::nullopt;
    }

    const QByteArrayView idView = body.first(kMessageIdLength);
    if (!std::all_of(idView.cbegin(), idView.cend(), isAsciiHex)) {
        return std::nullopt;
    }

    const Opcode opcode = static_cast<Opcode>(rawOpcode);
    const QByteArrayView payload = body.sliced(kMessageIdLength);
    const QString messageId = QString::fromLatin1(idView.constData(), kMessageIdLength).toLower();

    switch (opcode) {
    case Opcode::Recall:
    case Opcode::ReadReceipt:
    case Opcode::Unpin:
        if (!payload.isEmpty()) {
            return std::nullopt;
        }
        return DecodedFrame{opcode, messageId, {}};

    case Opcode::Edit:
    case Opcode::Reply:
    case Opcode::Pin:
        if (payload.isEmpty() || payload.at(0) != kSeparator) {
            return std::nullopt;
        }
        return DecodedFrame{opcode, messageId,
                            QString::fromUtf8(payload.constData() + 1, payload.size() - 1)};

    case Opcode::Reaction:
        return DecodedFrame{opcode, messageId,
                            QString::fromUtf8(payload.constData(), payload.size())};
    }
    return std::nullopt;
}

QString sha256Hex16(const QString& input)
{
    return QString::fromLatin1(
        QCryptographicHash::hash(input.toUtf8(), QCryptographicHash::Sha256).toHex().left(kMessageIdLength));
}

} // namespace

int maxTextPayloadBytes(int maxPacketSize)
{
    const int effectiveMax = maxPacketSize > 0 ? maxPacketSize : kFallbackMaxPacketSize;
    return qMax(0, effectiveMax - kHeaderSize - 1);
}

bool isValidMessageId(QStringView messageId)
{
    if (messageId.size() != kMessageIdLength) {
        return false;
    }
    for (const QChar ch : messageId) {
        if (ch.unicode() > 0x7F || !isAsciiHex(static_cast<char>(ch.unicode()))) {
            return false;
        }
    }
    return true;
}

QString normalizeMessageId(const QString& messageId)
{
    const QString trimmed = messageId.trimmed();
    return isValidMessageId(trimmed) ? trimmed.toLower() : trimmed;
}

QByteArray encodeRecall(const QString& messageId)
{
    return buildFrame(Opcode::Recall, messageId, {}, kFallbackMaxPacketSize);
}

QByteArray encodeEdit(const QString& messageId, const QString& newContent, int maxPacketSize)
{
    const QByteArray utf8 = newContent.toUtf8();
    if (utf8.size() > maxTextPayloadBytes(maxPacketSize)) {
        return {};
    }
    QByteArray payload;
    payload.reserve(1 + utf8.size());
    payload.append(kSeparator);
    payload.append(utf8);
    return buildFrame(Opcode::Edit, messageId, payload, maxPacketSize);
}

QByteArray encodeReply(const QString& replyToId, const QString& replyContent, int maxPacketSize)
{
    const QByteArray clipped = truncateUtf8(replyContent, maxTextPayloadBytes(maxPacketSize));
    QByteArray payload;
    payload.reserve(1 + clipped.size());
    payload.append(kSeparator);
    payload.append(clipped);
    return buildFrame(Opcode::Reply, replyToId, payload, maxPacketSize);
}

QByteArray encodeReaction(const QString& messageId, const QString& reaction, int maxPacketSize)
{
    const QByteArray utf8 = reaction.toUtf8();
    return buildFrame(Opcode::Reaction, messageId, utf8, maxPacketSize);
}

QByteArray encodeReadReceipt(const QString& messageId)
{
    return buildFrame(Opcode::ReadReceipt, messageId, {}, kFallbackMaxPacketSize);
}

QByteArray encodePin(const QString& messageId, const QString& preview, int maxPacketSize)
{
    const QByteArray clipped = truncateUtf8(preview, maxTextPayloadBytes(maxPacketSize));
    QByteArray payload;
    payload.reserve(1 + clipped.size());
    payload.append(kSeparator);
    payload.append(clipped);
    return buildFrame(Opcode::Pin, messageId, payload, maxPacketSize);
}

QByteArray encodeUnpin(const QString& messageId)
{
    return buildFrame(Opcode::Unpin, messageId, {}, kFallbackMaxPacketSize);
}

bool isLosslessControlPacket(QByteArrayView data)
{
    return data.size() >= kHeaderSize
           && static_cast<uint8_t>(data.at(0)) == kPacketId
           && data.sliced(1, kMagicLength) == QByteArrayView(kMagic, kMagicLength);
}

std::optional<DecodedFrame> decodeLosslessPacket(QByteArrayView data)
{
    if (!isLosslessControlPacket(data)) {
        return std::nullopt;
    }
    return decodeBody(static_cast<uint8_t>(data.at(1 + kMagicLength)),
                      data.sliced(1 + kMagicLength + 1));
}

std::optional<DecodedFrame> decodeLegacyMessageFrame(QByteArrayView data)
{
    if (data.size() < 1 + kMessageIdLength) {
        return std::nullopt;
    }
    return decodeBody(static_cast<uint8_t>(data.at(0)), data.sliced(1));
}

QString contentDigest(const QString& content)
{
    return sha256Hex16(content);
}

QString senderContentDigest(const QString& senderPubKey, const QString& content)
{
    if (senderPubKey.isEmpty()) {
        return contentDigest(content);
    }
    return sha256Hex16(senderPubKey.toUpper() + content);
}

QStringList candidateIds(const QString& senderPubKey, const QString& content,
                         const QString& storedMessageId)
{
    QStringList ids;
    const auto appendUnique = [&ids](const QString& id) {
        if (!id.isEmpty() && !ids.contains(id, Qt::CaseInsensitive)) {
            ids.append(id);
        }
    };
    appendUnique(storedMessageId);
    appendUnique(contentDigest(content));
    if (!senderPubKey.isEmpty()) {
        appendUnique(senderContentDigest(senderPubKey, content));
    }
    return ids;
}

bool matchesMessageId(const QString& targetId, const QString& senderPubKey,
                      const QString& content, const QString& storedMessageId)
{
    if (targetId.isEmpty()) {
        return false;
    }
    if (!storedMessageId.isEmpty() && storedMessageId.compare(targetId, Qt::CaseInsensitive) == 0) {
        return true;
    }
    if (contentDigest(content).compare(targetId, Qt::CaseInsensitive) == 0) {
        return true;
    }
    if (!senderPubKey.isEmpty()
        && senderContentDigest(senderPubKey, content).compare(targetId, Qt::CaseInsensitive) == 0) {
        return true;
    }
    return false;
}

} // namespace FriendControlProtocol
