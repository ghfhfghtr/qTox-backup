/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/core/group/groupmemberprofile.h"
#include <QTest>

class TestGroupMemberProfile : public QObject
{
    Q_OBJECT
private slots:
    void reorderedAndDuplicateChunks();
    void corruptedAndOversizedData();
    void removalAndSenderIsolation();
};

void TestGroupMemberProfile::reorderedAndDuplicateChunks()
{
    Group::MemberProfilePackets receiver;
    QByteArray avatar(64000, char(0));
    for (int i = 0; i < avatar.size(); ++i) avatar[i] = char(i % 251);
    const auto packets = Group::MemberProfilePackets::avatarPackets(avatar);
    QVERIFY(packets.size() > 1);
    // 重复分片不能提前完成；倒序接收必须能完整还原。
    QVERIFY(!receiver.receive("peer", packets.last()).has_value());
    QVERIFY(!receiver.receive("peer", packets.last()).has_value());
    std::optional<QByteArray> result;
    for (int i = packets.size() - 2; i >= 0; --i)
        result = receiver.receive("peer", packets.at(i));
    QVERIFY(result.has_value());
    QCOMPARE(*result, avatar);
}

void TestGroupMemberProfile::corruptedAndOversizedData()
{
    Group::MemberProfilePackets receiver;
    auto packet = Group::MemberProfilePackets::avatarPackets("valid").first();
    packet[41] = 'X';
    QVERIFY(!receiver.receive("peer", packet).has_value());
    QVERIFY(Group::MemberProfilePackets::avatarPackets(QByteArray(65537, 'x')).isEmpty());
    QVERIFY(!receiver.receive("peer", QByteArray(40, 'x')).has_value());
    auto oversized = Group::MemberProfilePackets::avatarPackets("valid").first();
    const quint32 size = qToLittleEndian(quint32(65537));
    for (int i = 0; i < 4; ++i) oversized[33 + i] = reinterpret_cast<const char*>(&size)[i];
    QVERIFY(!receiver.receive("peer", oversized).has_value());
}

void TestGroupMemberProfile::removalAndSenderIsolation()
{
    Group::MemberProfilePackets receiver;
    const auto packets = Group::MemberProfilePackets::avatarPackets(QByteArray(1500, 'a'));
    QVERIFY(!receiver.receive("first", packets.first()).has_value());
    QVERIFY(!receiver.receive("second", packets.last()).has_value());
    QVERIFY(receiver.receive("first", packets.last()).has_value());
    const auto empty = Group::MemberProfilePackets::avatarPackets({});
    QCOMPARE(empty.size(), 1);
    const auto removed = receiver.receive("first", empty.first());
    QVERIFY(removed.has_value());
    QVERIFY(removed->isEmpty());
}

QTEST_GUILESS_MAIN(TestGroupMemberProfile)
#include "groupmemberprofile_test.moc"
