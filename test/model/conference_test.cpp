/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/model/conference.h"
#include "src/model/typingstate.h"
#include "src/widget/sidebar/countbadge.h"
#include "src/friendlist.h"
#include "mock/mockconferencequery.h"
#include "mock/mockcoreidhandler.h"
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QDir>
#include "src/persistence/groupinfomanager.h"
#include <QTest>
#include <algorithm>
#include <memory>

namespace {
ToxPk key(char value) { return ToxPk(QByteArray(ToxPk::size, value)); }
class Identity : public MockCoreIdHandler {
public:
    ToxPk getSelfPublicKey() const override { return key(1); }
};
class Query : public MockConferenceQuery {
public:
    QVector<std::tuple<ToxPk, QString, bool>> peers;
    QMap<ToxPk, ToxPk> identities;
    ToxPk resolveGroupMemberIdentity(const ToxPk& peer) const override
    { return identities.value(peer, peer); }
    QVector<std::tuple<ToxPk, QString, bool>> getConferencePeerPkNameAndOnline(int) const override
    { return peers; }
};
}

class TestConference : public QObject
{
    Q_OBJECT
private slots:
    void placeholderDoesNotReplaceKnownGroupName();
    void typingParticipantsKeepSharedStateUntilAllStop();
    void cleanup() { GroupInfoManager::init(QString()); }
    void rosterPersistsOfflineMembersAndConfirmedDepartures();
    void historicalNamesDoNotCreateMembers();
    void offlineNameUpdatesKeepKnownIdentity();
    void replaceMemberWithSameNameAndCount();
    void unreadCountsRemainIndependentOfAttentionFlag();
    void repeatedLeaveAndRejoin();
    void deduplicateVerifiedIdentityOnly();
    void destructionDuringMemberSignals();
};

void TestConference::placeholderDoesNotReplaceKnownGroupName()
{
    QTemporaryDir directory;
    GroupInfoManager::init(directory.path() + QDir::separator());
    Identity identity;
    Query query;
    FriendList friends;
    const ConferenceId group(QByteArray(32, 10));
    GroupInfoManager::getInstance().recordConference(group, QStringLiteral("Real group"));
    Conference conference(0, group, QStringLiteral("Real group"), "me", query, identity, friends);
    conference.setTitle(QString(), QStringLiteral("New group"));
    QCOMPARE(conference.getName(), QStringLiteral("Real group"));
    conference.setTitle(QString(), QStringLiteral("Renamed group"));
    QCOMPARE(conference.getName(), QStringLiteral("Renamed group"));
}

void TestConference::typingParticipantsKeepSharedStateUntilAllStop()
{
    Identity identity;
    Query query;
    FriendList friends;
    Conference conference(0, ConferenceId(QByteArray(32, 9)), "test", "me", query, identity, friends);
    TypingState participants(1000);
    QSignalSpy changed(&conference, &Conference::typingChanged);
    auto publish = [&] { conference.setTyping(!participants.participants().isEmpty()); };
    QVERIFY(!conference.isTyping());
    participants.update(key(2), true, 0);
    publish();
    QVERIFY(conference.isTyping());
    QCOMPARE(changed.count(), 1);
    participants.update(key(3), true, 600);
    publish();
    QCOMPARE(changed.count(), 1);
    participants.remove(key(2));
    publish();
    QVERIFY(conference.isTyping());
    participants.expire(1601);
    publish();
    QVERIFY(!conference.isTyping());
    QCOMPARE(changed.count(), 2);
    participants.update(key(2), true, 1700);
    publish();
    QVERIFY(conference.isTyping());
    participants.clear();
    publish();
    QVERIFY(!conference.isTyping());
    QCOMPARE(changed.count(), 4);
}

void TestConference::rosterPersistsOfflineMembersAndConfirmedDepartures()
{
    QTemporaryDir directory, other;
    const QString path = directory.path() + QDir::separator();
    GroupInfoManager::init(path);
    auto& info = GroupInfoManager::getInstance();
    const ConferenceId group(QByteArray(32, 7)), otherGroup(QByteArray(32, 8));
    const QString account = key(1).toString(), outsider = key(9).toString();
    const QString first = key(2).toString(), second = key(3).toString(), owner = key(8).toString();
    info.rememberMemberRoster(account, group, {{first, QStringLiteral("小明")}});
    info.rememberMemberRoster(account, group, {}); // 暂时没有协议快照，成员仍须保留。
    info.rememberMemberRoster(account, group, {{first, QString()}});
    QCOMPARE(info.getMemberRoster(account, group).value(first), QStringLiteral("小明"));
    QVERIFY(info.getMemberRoster(outsider, group).isEmpty());
    QVERIFY(info.getMemberRoster(account, otherGroup).isEmpty());
    info.confirmMemberIdentity(account, group, first, owner);
    info.confirmMemberJoined(account, group, second, QStringLiteral("小明"));
    QCOMPARE(info.confirmMemberIdentity(account, group, second, owner), QStringList{first});
    QVERIFY(!info.getMemberRoster(account, group).contains(first));
    QVERIFY(info.getDepartedMembers(account, group).contains(first));
    info.rememberMemberRoster(account, group, {{first, QStringLiteral("旧条目")}});
    QVERIFY(!info.getMemberRoster(account, group).contains(first));
    GroupInfoManager::init(other.path() + QDir::separator());
    GroupInfoManager::init(path); // 模拟重新登录读取磁盘。
    QCOMPARE(info.getMemberRoster(account, group).size(), 1);
    QVERIFY(info.getMemberRoster(account, group).contains(second));
    QVERIFY(info.getDepartedMembers(account, group).contains(first));
    info.confirmMemberLeft(account, group, second);
    QVERIFY(info.getMemberRoster(account, group).isEmpty());
    info.rememberMemberRoster(account, group, {{second, QStringLiteral("滞后快照")}});
    QVERIFY(info.getMemberRoster(account, group).isEmpty());
    info.confirmMemberJoined(account, group, second, QStringLiteral("新名字"));
    QCOMPARE(info.getMemberRoster(account, group).value(second), QStringLiteral("新名字"));
    QVERIFY(!info.getDepartedMembers(account, group).contains(second));
    info.clearMemberRoster(account, group);
    GroupInfoManager::init(other.path() + QDir::separator());
    GroupInfoManager::init(path);
    QVERIFY(info.getMemberRoster(account, group).isEmpty());
    QVERIFY(info.getDepartedMembers(account, group).isEmpty());
}

void TestConference::historicalNamesDoNotCreateMembers()
{
    QTemporaryDir directory, other;
    const QString path = directory.path() + QDir::separator();
    GroupInfoManager::init(path);
    auto& info = GroupInfoManager::getInstance();
    const ConferenceId group(QByteArray(32, 7));
    const auto account = key(1).toString(), old = key(2).toString();
    const auto current = key(3).toString(), owner = key(8).toString();
    const auto offline = key(4).toString();
    info.rememberMemberRoster(account, group, {{old, "old"}, {key(5).toString(), ""}});
    QVERIFY(info.getRetainedMemberRoster(account, group).isEmpty());
    info.confirmMemberJoined(account, group, current, "before rename");
    info.confirmMemberIdentity(account, group, current, owner);
    info.confirmMemberJoined(account, group, offline, "offline member");
    info.rememberMemberRoster(account, group, {{current, "after rename"}});
    QCOMPARE(info.getRetainedMemberRoster(account, group).size(), 2);
    QCOMPARE(info.getRetainedMemberRoster(account, group).value(current), QString("after rename"));
    GroupInfoManager::init(other.path() + QDir::separator());
    GroupInfoManager::init(path);
    QCOMPARE(info.getMemberIdentity(account, current), owner);
    QCOMPARE(info.getRetainedMemberRoster(account, group).size(), 2);
    const auto next = key(6).toString();
    info.confirmMemberJoined(account, group, next, "after rename");
    QCOMPARE(info.confirmMemberIdentity(account, group, next, owner), QStringList{current});
    QVERIFY(!info.getRetainedMemberRoster(account, group).contains(current));
    info.rememberMemberRoster(account, group, {{current, "late stale name"}});
    QVERIFY(!info.getRetainedMemberRoster(account, group).contains(current));
    info.confirmMemberLeft(account, group, next);
    QVERIFY(!info.getRetainedMemberRoster(account, group).contains(next));
    QVERIFY(info.getRetainedMemberRoster(account, group).contains(offline));
    info.confirmMemberJoined(account, group, next, "rejoined");
    QCOMPARE(info.getRetainedMemberRoster(account, group).size(), 2);
    QVERIFY(info.getMemberIdentity(key(9).toString(), next).isEmpty());
}

void TestConference::offlineNameUpdatesKeepKnownIdentity()
{
    Identity identity;
    Query query;
    FriendList friends;
    query.peers = {{key(1), "me", true}, {key(2), QStringLiteral("小明"), true}};
    Conference conference(0, ConferenceId(QByteArray(32, 9)), "test", "me", query, identity, friends);
    QSignalSpy left(&conference, &Conference::userLeft);
    QSignalSpy offline(&conference, &Conference::peerOffline);
    query.peers = {{key(1), "me", true}, {key(2), QString(), false}};
    conference.regeneratePeerList();
    QCOMPARE(conference.getPeerList().value(key(2)), QStringLiteral("小明"));
    QCOMPARE(offline.count(), 1);
    QCOMPARE(left.count(), 0);
    for (int retry = 0; retry < 20; ++retry) conference.regeneratePeerList();
    QCOMPARE(offline.count(), 1);
    QCOMPARE(conference.getPeerList().size(), 2);
    QSignalSpy online(&conference, &Conference::peerOnline);
    conference.markPeerOnline(key(2));
    QVERIFY(conference.isPeerOnline(key(2)));
    QCOMPARE(online.count(), 1);
    conference.markPeerOnline(key(2));
    QCOMPARE(online.count(), 1);
    query.peers[1] = {key(2), QStringLiteral("小明"), true};
    conference.regeneratePeerList();
    QCOMPARE(conference.getPeerList().size(), 2);
    QCOMPARE(left.count(), 0);
}

void TestConference::replaceMemberWithSameNameAndCount()
{
    Identity identity;
    Query query;
    FriendList friends;
    query.peers = {{key(1), "me", true}, {key(2), "same name", true}};
    Conference conference(0, ConferenceId(QByteArray(ConferenceId::size, char(7))),
                          "test group", "me", query, identity, friends);
    QSignalSpy left(&conference, &Conference::userLeft);
    QSignalSpy joined(&conference, &Conference::userJoined);
    bool signalsObserveNewList = false;
    connect(&conference, &Conference::userLeft, this, [&] {
        signalsObserveNewList = !conference.getPeerList().contains(key(2))
            && conference.getPeerList().contains(key(3));
    });
    query.peers = {{key(1), "me", true}, {key(3), "same name", true}};
    conference.regeneratePeerList();
    QVERIFY(signalsObserveNewList);
    QCOMPARE(left.count(), 1);
    QCOMPARE(joined.count(), 1);
    QCOMPARE(conference.getPeerList().size(), 2);
    query.peers = {{key(1), "me", true}, {key(0), "", true}};
    conference.regeneratePeerList();
    QCOMPARE(conference.getPeerList().size(), 1);
    QVERIFY(!conference.getPeerList().contains(key(2)));
    QVERIFY(!conference.getPeerList().contains(key(3)));
    query.peers = {{key(1), "me", true}, {key(4), "same name", true}};
    conference.regeneratePeerList();
    QCOMPARE(conference.getPeerList().size(), 2);
    QVERIFY(conference.getPeerList().contains(key(4)));
}

void TestConference::repeatedLeaveAndRejoin()
{
    Identity identity;
    Query query;
    query.peers = {{key(1), "me", true}};
    FriendList friends;
    Conference conference(0, ConferenceId(QByteArray(32, 8)), "test", "me",
                          query, identity, friends);
    for (int i = 2; i < 102; ++i) {
        const auto member = key(char(i));
        query.peers = {{key(1), "me", true}, {member, "same name", true}};
        conference.regeneratePeerList();
        QCOMPARE(conference.getPeerList().size(), 2);
        QVERIFY(conference.getPeerList().contains(member));
        conference.removePeer(member);
        QCOMPARE(conference.getPeerList().size(), 1);
        QVERIFY(!conference.getOfflinePeerList().contains(member));
        query.peers = {{key(1), "me", true}};
        conference.regeneratePeerList();
        conference.updateUsername(member, "late name");
        QCOMPARE(conference.getPeerList().size(), 1);
    }
}

void TestConference::deduplicateVerifiedIdentityOnly()
{
    Identity identity;
    Query query;
    FriendList friends;
    query.identities.insert(key(2), key(9));
    query.identities.insert(key(3), key(9));
    query.peers = {{key(1), "me", true}, {key(2), "same name", false},
                   {key(3), "same name", true}, {key(4), "same name", true}};
    Conference conference(0, ConferenceId(QByteArray(32, 8)), "test", "me",
                          query, identity, friends);
    QCOMPARE(conference.getPeerList().size(), 3);
    QVERIFY(!conference.getPeerList().contains(key(2)));
    QVERIFY(conference.getPeerList().contains(key(3)));
    QVERIFY(conference.getPeerList().contains(key(4))); // 同名的另一位成员必须保留。
    std::reverse(query.peers.begin(), query.peers.end());
    conference.regeneratePeerList();
    QCOMPARE(conference.getPeerList().size(), 3);
    QVERIFY(!conference.getPeerList().contains(key(2)));
    QVERIFY(conference.getPeerList().contains(key(3)));
}

void TestConference::destructionDuringMemberSignals()
{
    Identity identity;
    Query query;
    FriendList friends;
    query.peers = {{key(1), "me", true}};
    auto conference = std::make_unique<Conference>(0, ConferenceId(QByteArray(32, 8)),
                                                  "test", "me", query, identity, friends);
    connect(conference.get(), &Conference::userJoined, this, [&] { conference.reset(); });
    query.peers.append({key(2), "member", true});
    conference->regeneratePeerList(); // 发信号时立即销毁，返回后不得继续访问模型。
    QVERIFY(!conference);

    conference = std::make_unique<Conference>(0, ConferenceId(QByteArray(32, 8)),
                                              "test", "me", query, identity, friends);
    connect(conference.get(), &Conference::userLeft, this, [&] { conference.reset(); });
    conference->removePeer(key(2));
    QVERIFY(!conference);

    conference = std::make_unique<Conference>(0, ConferenceId(QByteArray(32, 8)),
                                              "test", "me", query, identity, friends);
    connect(conference.get(), &Conference::numPeersChanged, this, [&] { conference.reset(); });
    query.peers.append({key(3), "another member", true});
    conference->regeneratePeerList();
    QVERIFY(!conference);
}

void TestConference::unreadCountsRemainIndependentOfAttentionFlag()
{
    Identity identity;
    Query query;
    FriendList friends;
    Conference first(31,ConferenceId(QByteArray(ConferenceId::size, char(61))),"first","me",query,identity,friends);
    Conference second(32,ConferenceId(QByteArray(ConferenceId::size, char(62))),"second","me",query,identity,friends);
    int badge=0;
    const auto refresh=[&] { badge=CountBadge::totalUnread({first.getUnreadMessages(),second.getUnreadMessages()}); };
    connect(&first,&Conference::unreadMessagesChanged,this,refresh);
    connect(&second,&Conference::unreadMessagesChanged,this,refresh);
    first.setEventFlag(false); second.setEventFlag(false);
    first.addUnreadMessage(); first.addUnreadMessage(); second.addUnreadMessage();
    QCOMPARE(badge,3);
    QVERIFY(!first.getEventFlag());
    first.resetUnreadMessages(); QCOMPARE(badge,1);
    second.resetUnreadMessages(); QCOMPARE(badge,0);
}

QTEST_GUILESS_MAIN(TestConference)
#include "conference_test.moc"
