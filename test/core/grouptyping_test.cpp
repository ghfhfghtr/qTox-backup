/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/core/group/grouptyping.h"
#include "src/model/typingstate.h"
#include <QTest>

class TestGroupTyping : public QObject
{
    Q_OBJECT
private slots:
    void controlPacketsAreStrictlyValidated();
    void simultaneousMembersExpireIndependently();
    void leaveAndRejoinDoNotDuplicateMembers();
};

void TestGroupTyping::controlPacketsAreStrictlyValidated()
{
    for (bool active : {false, true}) {
        const auto packet = Group::TypingPackets::encode(active);
        const auto decoded = Group::TypingPackets::decode(packet);
        QVERIFY(decoded.has_value());
        QCOMPARE(*decoded, active);
        QVERIFY(!Group::TypingPackets::decode(packet.left(6)).has_value());
        QVERIFY(!Group::TypingPackets::decode(packet + 'x').has_value());
        auto malformed = packet;
        malformed[6] = char(2);
        QVERIFY(!Group::TypingPackets::decode(malformed).has_value());
        malformed = packet;
        malformed[5] = char(2); // 未知版本不能当成文字或已知状态解释。
        QVERIFY(!Group::TypingPackets::decode(malformed).has_value());
    }
    QVERIFY(!Group::TypingPackets::decode(QByteArrayLiteral("hello")).has_value());
    QVERIFY(!Group::TypingPackets::decode({}).has_value());
}

void TestGroupTyping::simultaneousMembersExpireIndependently()
{
    TypingState state(Group::TypingPackets::ExpireMs);
    const ToxPk a(QByteArray(32, 'a'));
    const ToxPk b(QByteArray(32, 'b'));
    QVERIFY(state.update(a, true, 0));
    QVERIFY(state.update(b, true, 100));
    QCOMPARE(state.participants(), QList<ToxPk>({a, b}));
    QVERIFY(!state.update(a, true, 5000)); // 续期不改变头像排列。
    QVERIFY(state.expire(10200));
    QCOMPARE(state.participants(), QList<ToxPk>({a}));
    QVERIFY(state.expire(15000));
    QVERIFY(state.participants().isEmpty());
}

void TestGroupTyping::leaveAndRejoinDoNotDuplicateMembers()
{
    TypingState state(Group::TypingPackets::ExpireMs);
    const ToxPk a(QByteArray(32, 'a'));
    QVERIFY(state.update(a, true, 0));
    QVERIFY(!state.update(a, true, 100));
    QVERIFY(state.remove(a));
    QVERIFY(state.participants().isEmpty());
    QVERIFY(state.update(a, true, 200));
    QCOMPARE(state.participants().size(), 1);
    QVERIFY(state.update(a, false, 300));
    QVERIFY(state.participants().isEmpty());
    QVERIFY(!state.update(ToxPk(), true, 400));
    state.update(a, true, 500);
    state.clear(); // 重连或销毁会话时不保留旧状态。
    QVERIFY(state.participants().isEmpty());
}

QTEST_GUILESS_MAIN(TestGroupTyping)
#include "grouptyping_test.moc"
