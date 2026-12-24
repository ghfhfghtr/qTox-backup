/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "src/net/friendcontrolprotocol.h"

#include <QtTest/QtTest>

class TestFriendControlProtocol : public QObject
{
    Q_OBJECT

private slots:
    void encodeAndDecodeAllOpcodes();
    void rejectMalformedPackets();
    void decodeLegacyFrames();
    void dualFingerprintMatching();
};

void TestFriendControlProtocol::encodeAndDecodeAllOpcodes()
{
    const QString upperId = QStringLiteral("927DEE34CFCA74DC");
    const QString lowerId = upperId.toLower();

    // 0x01 Recall: 固定 22 字节
    const QByteArray recall = FriendControlProtocol::encodeRecall(upperId);
    QCOMPARE(recall.size(), 22);
    QCOMPARE(static_cast<uint8_t>(recall.at(0)), FriendControlProtocol::kPacketId);
    QCOMPARE(recall.mid(1, 4), QByteArray("QTC1"));
    const auto decodedRecall = FriendControlProtocol::decodeLosslessPacket(recall);
    QVERIFY(decodedRecall.has_value());
    QCOMPARE(decodedRecall->opcode, FriendControlProtocol::Opcode::Recall);
    QCOMPARE(decodedRecall->messageId, lowerId);

    // 0x02 Edit: 中文 UTF-8 与超限拦截
    const QByteArray edit = FriendControlProtocol::encodeEdit(lowerId, QStringLiteral("修改后的中文"));
    QVERIFY(edit.size() >= 23);
    QCOMPARE(edit.at(22), FriendControlProtocol::kSeparator);
    const auto decodedEdit = FriendControlProtocol::decodeLosslessPacket(edit);
    QVERIFY(decodedEdit.has_value());
    QCOMPARE(decodedEdit->opcode, FriendControlProtocol::Opcode::Edit);
    QCOMPARE(decodedEdit->messageId, lowerId);
    QCOMPARE(decodedEdit->text, QStringLiteral("修改后的中文"));

    const QString tooLongEdit(FriendControlProtocol::maxTextPayloadBytes() + 1, QLatin1Char('a'));
    QVERIFY(FriendControlProtocol::encodeEdit(lowerId, tooLongEdit).isEmpty());

    // 0x03 Reply: UTF-8 多字节字符边界安全截断，不能产生乱码替换字符
    const QString longReply = QString(600, QChar(0x4E2D)); // 1800 UTF-8 字节
    const QByteArray reply = FriendControlProtocol::encodeReply(lowerId, longReply);
    QVERIFY(!reply.isEmpty());
    QVERIFY(reply.size() <= FriendControlProtocol::kFallbackMaxPacketSize);
    const auto decodedReply = FriendControlProtocol::decodeLosslessPacket(reply);
    QVERIFY(decodedReply.has_value());
    QCOMPARE(decodedReply->opcode, FriendControlProtocol::Opcode::Reply);
    QCOMPARE(decodedReply->messageId, lowerId);
    QVERIFY(!decodedReply->text.contains(QChar::ReplacementCharacter));
    QCOMPARE(decodedReply->text.size(), FriendControlProtocol::maxTextPayloadBytes() / 3);

    // 0x04 Reaction: 非空添加 + 空串清空
    const QByteArray react = FriendControlProtocol::encodeReaction(lowerId, QString::fromUtf8("👍"));
    const auto decodedReact = FriendControlProtocol::decodeLosslessPacket(react);
    QVERIFY(decodedReact.has_value());
    QCOMPARE(decodedReact->opcode, FriendControlProtocol::Opcode::Reaction);
    QCOMPARE(decodedReact->text, QString::fromUtf8("👍"));

    const QByteArray clearReact = FriendControlProtocol::encodeReaction(lowerId, QString());
    QCOMPARE(clearReact.size(), 22);
    const auto decodedClear = FriendControlProtocol::decodeLosslessPacket(clearReact);
    QVERIFY(decodedClear.has_value());
    QCOMPARE(decodedClear->opcode, FriendControlProtocol::Opcode::Reaction);
    QVERIFY(decodedClear->text.isEmpty());

    // 0x05 ReadReceipt: 固定 22 字节
    const QByteArray read = FriendControlProtocol::encodeReadReceipt(upperId);
    QCOMPARE(read.size(), 22);
    const auto decodedRead = FriendControlProtocol::decodeLosslessPacket(read);
    QVERIFY(decodedRead.has_value());
    QCOMPARE(decodedRead->opcode, FriendControlProtocol::Opcode::ReadReceipt);
    QCOMPARE(decodedRead->messageId, lowerId);
}

void TestFriendControlProtocol::rejectMalformedPackets()
{
    const QByteArray validRead = FriendControlProtocol::encodeReadReceipt(QStringLiteral("0123456789abcdef"));

    // 过短
    QVERIFY(!FriendControlProtocol::decodeLosslessPacket(validRead.left(21)).has_value());

    // 错误包 ID
    QByteArray wrongId = validRead;
    wrongId[0] = char(0xBC);
    QVERIFY(!FriendControlProtocol::decodeLosslessPacket(wrongId).has_value());

    // 错误魔数
    QByteArray wrongMagic = validRead;
    wrongMagic[1] = 'X';
    QVERIFY(!FriendControlProtocol::decodeLosslessPacket(wrongMagic).has_value());

    // 非法十六进制 ID
    QByteArray badHex = validRead;
    badHex[6] = 'z';
    QVERIFY(!FriendControlProtocol::decodeLosslessPacket(badHex).has_value());

    // 撤回/已读带多余尾部字节
    QByteArray extraTail = validRead;
    extraTail.append('!');
    QVERIFY(!FriendControlProtocol::decodeLosslessPacket(extraTail).has_value());

    // 编辑/回复缺少 0x1F 分隔符
    QByteArray editNoSep = FriendControlProtocol::encodeEdit(QStringLiteral("0123456789abcdef"),
                                                             QStringLiteral("abc"));
    editNoSep[22] = ' ';
    QVERIFY(!FriendControlProtocol::decodeLosslessPacket(editNoSep).has_value());

    // 未知操作码
    QByteArray badOpcode = validRead;
    badOpcode[5] = char(0x06);
    QVERIFY(!FriendControlProtocol::decodeLosslessPacket(badOpcode).has_value());
}

void TestFriendControlProtocol::decodeLegacyFrames()
{
    const QByteArray legacyRead = QByteArray(1, 0x05) + QByteArray("927DEE34CFCA74DC");
    const auto decodedRead = FriendControlProtocol::decodeLegacyMessageFrame(legacyRead);
    QVERIFY(decodedRead.has_value());
    QCOMPARE(decodedRead->opcode, FriendControlProtocol::Opcode::ReadReceipt);
    QCOMPARE(decodedRead->messageId, QStringLiteral("927dee34cfca74dc"));

    const QByteArray legacyEdit = QByteArray(1, 0x02) + QByteArray("927dee34cfca74dc\x1F新内容");
    const auto decodedEdit = FriendControlProtocol::decodeLegacyMessageFrame(legacyEdit);
    QVERIFY(decodedEdit.has_value());
    QCOMPARE(decodedEdit->opcode, FriendControlProtocol::Opcode::Edit);
    QCOMPARE(decodedEdit->text, QStringLiteral("新内容"));

    // 普通正文或缺少 0x1F 分隔符的文本不误判为控制帧
    QVERIFY(!FriendControlProtocol::decodeLegacyMessageFrame(QByteArray("hello world")).has_value());
    const QByteArray editMissingSep = QByteArray(1, 0x02) + QByteArray("927dee34cfca74dcabc");
    QVERIFY(!FriendControlProtocol::decodeLegacyMessageFrame(editMissingSep).has_value());
}

void TestFriendControlProtocol::dualFingerprintMatching()
{
    const QString senderLower = QStringLiteral("c66f43451234567890abcdef1234567890abcdef1234567890abcdef12345678");
    const QString senderUpper = senderLower.toUpper();
    const QString content = QStringLiteral("测试消息内容");

    const QString contentId = FriendControlProtocol::contentDigest(content);
    const QString senderId = FriendControlProtocol::senderContentDigest(senderLower, content);
    QCOMPARE(contentId.size(), 16);
    QCOMPARE(senderId.size(), 16);
    QVERIFY(contentId != senderId);
    QCOMPARE(senderId, FriendControlProtocol::senderContentDigest(senderUpper, content));

    QVERIFY(FriendControlProtocol::matchesMessageId(contentId.toUpper(), senderLower, content));
    QVERIFY(FriendControlProtocol::matchesMessageId(senderId.toUpper(), senderLower, content));
    QVERIFY(FriendControlProtocol::matchesMessageId(QStringLiteral("0000000A"), senderLower, content,
                                                    QStringLiteral("0000000A")));
    QVERIFY(!FriendControlProtocol::matchesMessageId(QStringLiteral("ffffffffffffffff"), senderLower,
                                                     content));

    const QStringList candidates = FriendControlProtocol::candidateIds(senderLower, content);
    QCOMPARE(candidates.size(), 2);
    QVERIFY(candidates.contains(contentId));
    QVERIFY(candidates.contains(senderId));
}

QTEST_GUILESS_MAIN(TestFriendControlProtocol)
#include "friendcontrolprotocol_test.moc"
