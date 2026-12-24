/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/model/friend.h"

#include <QSignalSpy>
#include <QTest>

class TestFriend : public QObject
{
    Q_OBJECT
private slots:
    void typingStateIsSharedAndDeduplicated();
    void offlineClearsTypingEvenWhenAlreadyOffline();
};

void TestFriend::typingStateIsSharedAndDeduplicated()
{
    Friend contact(0, ToxPk(QByteArray(ToxPk::size, char(1))));
    contact.setStatusMessage(QStringLiteral("原状态"));
    QSignalSpy changed(&contact, &Friend::typingChanged);
    bool chatTyping = false, sidebarTyping = false;
    connect(&contact, &Friend::typingChanged, this, [&](bool value) { chatTyping = value; });
    connect(&contact, &Friend::typingChanged, this, [&](bool value) { sidebarTyping = value; });
    contact.setTyping(true);
    contact.setTyping(true);
    QVERIFY(contact.isTyping() && chatTyping && sidebarTyping);
    QCOMPARE(changed.count(), 1);
    contact.setStatusMessage(QStringLiteral("输入期间更新的状态"));
    QVERIFY(contact.isTyping());
    contact.setTyping(false);
    QVERIFY(!chatTyping && !sidebarTyping);
    QCOMPARE(changed.count(), 2);
    QCOMPARE(contact.getStatusMessage(), QStringLiteral("输入期间更新的状态"));
}

void TestFriend::offlineClearsTypingEvenWhenAlreadyOffline()
{
    Friend contact(0, ToxPk(QByteArray(ToxPk::size, char(2))));
    contact.setTyping(true);
    contact.setStatus(Status::Status::Offline);
    QVERIFY(!contact.isTyping());
    contact.setStatus(Status::Status::Away);
    contact.setTyping(true);
    contact.setStatus(Status::Status::Offline);
    QVERIFY(!contact.isTyping());
}

QTEST_GUILESS_MAIN(TestFriend)
#include "friend_test.moc"
