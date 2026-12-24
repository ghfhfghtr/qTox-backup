/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "src/core/core.h"
#include "src/core/toxoptions.h"
#include "src/core/toxruntime.h"
#include "src/model/conferenceinvite.h"
#include "src/net/friendcontrolprotocol.h"

#include "mock/mockbootstraplistgenerator.h"
#include "mock/mockcoresettings.h"
#include "src/core/icoresettings.h"
#include "src/model/ibootstraplistgenerator.h"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QDir>
#include "src/persistence/groupinfomanager.h"
#include <QtGlobal>
#include <QtTest/QtTest>

#include <memory>
#include <atomic>
#include <algorithm>
Q_DECLARE_METATYPE(ConferenceInvite)
Q_DECLARE_METATYPE(ConferenceId)
Q_DECLARE_METATYPE(QList<DhtServer>)
Q_DECLARE_METATYPE(ToxPk)
Q_DECLARE_METATYPE(uint32_t)
Q_DECLARE_METATYPE(Status::Status)

class TestCore : public QObject
{
    Q_OBJECT
public:
    TestCore()
    {
        qRegisterMetaType<ToxPk>("ToxPk");
        qRegisterMetaType<uint32_t>("uint32_t");
        qRegisterMetaType<Status::Status>("Status::Status");
    }

private slots:
    void cleanup() { GroupInfoManager::init(QString()); }
    void toxavRequiresThreadSafeCore();
    void runtime_supports_control_messages();
    void startup_with_invalid_socks5_proxy();
    void startup_with_invalid_http_proxy();
    void bootstrap();
    void make_friends();
    void friend_control_messages();
    void change_name();
    void change_status_message();
    void change_status();
    void reload_tox_instance();
    void repeated_group_join_and_two_way_messages();
    void repeated_group_join_and_two_way_messages_data();
    void unfinished_group_invite_survives_restart();
    void group_name_password_and_persistence();

private:
    /* Test Variables */
    MockSettings settings;
    ToxCorePtr alice;
    ToxCorePtr bob;
    MockBootstrapListGenerator alicesNodes{};
    MockBootstrapListGenerator bobsNodes{};
};

namespace {
const int bootstrap_timeout = 20000;
const int connected_message_wait = 5000;

void bootstrapToxes(Core& alice, MockBootstrapListGenerator& alicesNodes, Core& bob,
                    MockBootstrapListGenerator& bobsNodes)
{
    alicesNodes.setBootstrapNodes(MockBootstrapListGenerator::makeListFromSelf(bob));
    bobsNodes.setBootstrapNodes(MockBootstrapListGenerator::makeListFromSelf(alice));

    const QSignalSpy spyAlice(&alice, &Core::connected);
    const QSignalSpy spyBob(&bob, &Core::connected);

    alice.start();
    bob.start();

    QTRY_VERIFY_WITH_TIMEOUT(spyAlice.count() == 1 && spyBob.count() == 1, bootstrap_timeout);
}
} // namespace

void TestCore::runtime_supports_control_messages()
{
    ToxRuntime::logLibrary();
    QVERIFY2(ToxRuntime::supportsCustomMessages(),
             "核心库未完整支持控制消息，请先补齐并重建 toxcore，禁止带错误库打包");
}

void TestCore::startup_with_invalid_socks5_proxy()
{
    settings.setProxyAddr("Test::haha:::nope");
    settings.setProxyPort(9985);
    settings.setProxyType(MockSettings::ProxyType::ptSOCKS5);

    auto [core, err] = Core::makeToxCore({}, settings, alicesNodes);

    QVERIFY(!core);
    QCOMPARE(err, Core::ToxCoreErrors::BAD_PROXY);
}

void TestCore::startup_with_invalid_http_proxy()
{
    settings.setProxyAddr("Test::haha:::nope");
    settings.setProxyPort(9985);
    settings.setProxyType(MockSettings::ProxyType::ptHTTP);

    auto [core, err] = Core::makeToxCore({}, settings, alicesNodes);

    QVERIFY(!core);
    QCOMPARE(err, Core::ToxCoreErrors::BAD_PROXY);
}

void TestCore::bootstrap()
{
    // No proxy
    settings.setProxyAddr("");
    settings.setProxyPort(0);
    settings.setProxyType(MockSettings::ProxyType::ptNone);

    auto [aliceCore, aliceErr] = Core::makeToxCore({}, settings, alicesNodes);
    auto [bobCore, bobErr] = Core::makeToxCore({}, settings, bobsNodes);
    QVERIFY(aliceCore != nullptr);
    QVERIFY(bobCore != nullptr);

    alice = std::move(aliceCore);
    bob = std::move(bobCore);

    bootstrapToxes(*alice, alicesNodes, *bob, bobsNodes);
}

void TestCore::make_friends()
{
    // Make a friend request from alice to bob
    const QLatin1String friendMsg{"Test Invite Message"};

    QSignalSpy spyBobFriendMsg(bob.get(), &Core::friendRequestReceived);
    QSignalSpy spyAliceFriendMsg(alice.get(), &Core::requestSent);
    alice->requestFriendship(bob->getSelfId(), friendMsg);

    // Wait for friend message to be received
    QTRY_VERIFY_WITH_TIMEOUT(spyBobFriendMsg.count() == 1 && spyAliceFriendMsg.count() == 1,
                             connected_message_wait);

    // Check for expected signal content
    QVERIFY(qvariant_cast<ToxPk>(spyBobFriendMsg[0][0]) == alice->getSelfPublicKey());
    QVERIFY(spyBobFriendMsg[0][1].toString() == friendMsg);

    QVERIFY(qvariant_cast<ToxPk>(spyAliceFriendMsg[0][0]) == bob->getSelfPublicKey());
    QVERIFY(spyAliceFriendMsg[0][1].toString() == friendMsg);

    // Let Bob accept the friend request from Alice
    bob->acceptFriendRequest(alice->getSelfPublicKey());

    // Wait until both see each other
    QSignalSpy spyAliceFriendOnline(alice.get(), &Core::friendStatusChanged);
    QSignalSpy spyBobFriendOnline(bob.get(), &Core::friendStatusChanged);

    QTRY_VERIFY_WITH_TIMEOUT(spyAliceFriendOnline.count() >= 1 && spyBobFriendOnline.count() >= 1,
                             connected_message_wait);

    // Check for expected signal content
    QVERIFY(spyAliceFriendOnline[0][0].toInt() == static_cast<int>(Status::Status::Online));
    QVERIFY(spyBobFriendOnline[0][0].toInt() == static_cast<int>(Status::Status::Online));
}

void TestCore::friend_control_messages()
{
    const auto aliceFriends = alice->getFriendList();
    const auto bobFriends = bob->getFriendList();
    QCOMPARE(aliceFriends.size(), 1);
    QCOMPARE(bobFriends.size(), 1);
    const uint32_t toBob = aliceFriends.front();
    const uint32_t toAlice = bobFriends.front();
    const QString id = QStringLiteral("927dee34cfca74dc");
    constexpr auto customType = static_cast<Tox_Message_Type>(2);
    QSignalSpy text(bob.get(), &Core::friendMessageReceived);
    QSignalSpy read(bob.get(), &Core::friendMessageRead);
    QSignalSpy recall(bob.get(), &Core::friendMessageRecalled);
    QSignalSpy edit(bob.get(), &Core::friendMessageEdited);
    QSignalSpy react(bob.get(), &Core::friendMessageReacted);
    QSignalSpy aliceRead(alice.get(), &Core::friendMessageRead);
    ReceiptNum receipt;

    // 双向实际通信（0xAC + "QTC1" 无损包）：控制帧不能触发正文信号，中文和表情必须原样保留。
    alice->sendFriendReadReceipt(toBob, id);
    bob->sendFriendReadReceipt(toAlice, id);
    alice->sendFriendRecall(toBob, id);
    alice->sendFriendEdit(toBob, id, QStringLiteral("修改后的中文"));
    alice->sendFriendReaction(toBob, id, QString::fromUtf8("👍"));
    alice->sendFriendReaction(toBob, id, QString());
    alice->sendFriendReply(toBob, {}, id, QStringLiteral("引用内容1"), {});
    alice->sendFriendReply(toBob, {}, id, QStringLiteral("引用内容2"), {});
    QVERIFY(alice->sendMessage(toBob, QStringLiteral("普通聊天正文"), receipt));
    QTRY_COMPARE_WITH_TIMEOUT(read.count(), 1, connected_message_wait);
    QTRY_COMPARE_WITH_TIMEOUT(aliceRead.count(), 1, connected_message_wait);
    QTRY_COMPARE_WITH_TIMEOUT(recall.count(), 1, connected_message_wait);
    QTRY_COMPARE_WITH_TIMEOUT(edit.count(), 1, connected_message_wait);
    QTRY_COMPARE_WITH_TIMEOUT(react.count(), 2, connected_message_wait);
    QTRY_COMPARE_WITH_TIMEOUT(text.count(), 1, connected_message_wait);
    QCOMPARE(read[0][1].toString(), id);
    QCOMPARE(edit[0][2].toString(), QStringLiteral("修改后的中文"));
    QCOMPARE(react[0][2].toString(), QString::fromUtf8("👍"));
    QCOMPARE(react[1][2].toString(), QString());
    QCOMPARE(text[0][1].toString(), QStringLiteral("普通聊天正文"));
    QVERIFY(QMetaObject::invokeMethod(bob.get(), [&] {
        const auto reply1 = bob->takePendingReply(toAlice);
        const auto reply2 = bob->takePendingReply(toAlice);
        QCOMPARE(reply1.first, id);
        QCOMPARE(reply1.second, QStringLiteral("引用内容1"));
        QCOMPARE(reply2.first, id);
        QCOMPARE(reply2.second, QStringLiteral("引用内容2"));
    }, Qt::BlockingQueuedConnection));

    // 接收端兼容老版本控制帧（type=0 与 type=2）；动作消息不被误判。
    const QString legacy = QChar(5) + id;
    QVERIFY(alice->sendMessage(toBob, legacy, receipt));
    QTRY_COMPARE_WITH_TIMEOUT(read.count(), 2, connected_message_wait);
    int expectedReadCount = 2;
    if (ToxRuntime::supportsCustomMessages()) {
        QVERIFY(QMetaObject::invokeMethod(alice.get(), [&] {
            QVERIFY(alice->sendMessageWithType(toBob, legacy, customType, receipt));
            QVERIFY(alice->sendMessageWithType(toBob, QStringLiteral("bad"), customType, receipt));
            QVERIFY(alice->sendMessageWithType(toBob, QChar(5) + QString(16, QChar('z')),
                                              customType, receipt));
        }, Qt::BlockingQueuedConnection));
        ++expectedReadCount;
        QTRY_COMPARE_WITH_TIMEOUT(read.count(), expectedReadCount, connected_message_wait);
    }
    QVERIFY(alice->sendAction(toBob, legacy, receipt));
    QVERIFY(alice->sendMessage(toBob, QStringLiteral("结束标记"), receipt));
    QTRY_COMPARE_WITH_TIMEOUT(text.count(), 3, connected_message_wait);
    QCOMPARE(read.count(), expectedReadCount);
    QVERIFY(text[1][2].toBool());

    // 验证发送端全部走官方无损包 0xAC ("QTC1")，不再向聊天文本通道发 type=2 或 type=0 控制帧。
    static std::atomic<int> losslessControls{0};
    static std::atomic<int> legacyControls{0};
    static std::atomic<int> legacyTexts{0};
    losslessControls = 0;
    legacyControls = 0;
    legacyTexts = 0;
    QVERIFY(QMetaObject::invokeMethod(bob.get(), [&] {
        tox_callback_friend_lossless_packet(bob->getTox(),
            [](Tox*, uint32_t, const uint8_t* data, size_t length, void*) {
                if (data && length >= size_t(FriendControlProtocol::kHeaderSize)
                    && static_cast<uint8_t>(data[0]) == FriendControlProtocol::kPacketId
                    && QByteArrayView(reinterpret_cast<const char*>(data), qsizetype(length))
                           .sliced(1, FriendControlProtocol::kMagicLength)
                           == QByteArrayView(FriendControlProtocol::kMagic,
                                             FriendControlProtocol::kMagicLength)) {
                    ++losslessControls;
                }
            });
        tox_callback_friend_message(bob->getTox(),
            [](Tox*, uint32_t, Tox_Message_Type type, const uint8_t*, size_t, void*) {
                if (static_cast<int>(type) == 2) ++legacyControls;
                else ++legacyTexts;
            });
    }, Qt::BlockingQueuedConnection));
    for (int i = 0; i < 6; ++i) alice->sendFriendReadReceipt(toBob, id);
    QTRY_COMPARE_WITH_TIMEOUT(losslessControls.load(), 6, connected_message_wait);
    QCOMPARE(legacyControls.load(), 0);
    QCOMPARE(legacyTexts.load(), 0);
    // 恢复 Core 原回调，避免影响后续同实例群聊测试。
    QVERIFY(QMetaObject::invokeMethod(bob.get(), [&] {
        tox_callback_friend_lossless_packet(bob->getTox(), Core::onFriendLosslessPacket);
        tox_callback_friend_message(bob->getTox(), Core::onFriendMessage);
    }, Qt::BlockingQueuedConnection));
}

void TestCore::change_name()
{
    // Change the name of Alice to "Alice"
    const QLatin1String aliceName{"Alice"};

    const QSignalSpy aliceSaveRequest(alice.get(), &Core::saveRequest);
    QSignalSpy aliceUsernameChanged(alice.get(), &Core::usernameSet);
    QSignalSpy bobUsernameChangeReceived(bob.get(), &Core::friendUsernameChanged);

    alice->setUsername(aliceName);

    QTRY_VERIFY_WITH_TIMEOUT(aliceSaveRequest.count() == 1, bootstrap_timeout);
    QTRY_VERIFY_WITH_TIMEOUT(aliceUsernameChanged.count() == 1
                                 && aliceUsernameChanged[0][0].toString() == aliceName,
                             bootstrap_timeout);

    QTRY_VERIFY_WITH_TIMEOUT(bobUsernameChangeReceived.count() == 1
                                 && bobUsernameChangeReceived[0][1].toString() == aliceName,
                             bootstrap_timeout);

    // Setting the username again to the same value should NOT trigger any signals
    alice->setUsername(aliceName);

    // Need to sleep here, because we're testing that these don't increase based on
    // Alice re-setting her username, so QTRY_VERIFY_WITH_TIMEOUT would return immediately.
    QTest::qSleep(connected_message_wait);
    QVERIFY(aliceSaveRequest.count() == 1);
    QVERIFY(aliceUsernameChanged.count() == 1);
    QVERIFY(bobUsernameChangeReceived.count() == 1);
}

void TestCore::change_status_message()
{
    // Change the status message of Alice
    const QLatin1String aliceStatusMsg{"Testing a lot"};

    const QSignalSpy aliceSaveRequest(alice.get(), &Core::saveRequest);
    QSignalSpy aliceStatusMsgChanged(alice.get(), &Core::statusMessageSet);
    QSignalSpy bobStatusMsgChangeReceived(bob.get(), &Core::friendStatusMessageChanged);

    alice->setStatusMessage(aliceStatusMsg);

    QTRY_VERIFY_WITH_TIMEOUT(aliceSaveRequest.count() == 1, connected_message_wait);
    QTRY_VERIFY_WITH_TIMEOUT(aliceStatusMsgChanged.count() == 1
                                 && aliceStatusMsgChanged[0][0].toString() == aliceStatusMsg,
                             connected_message_wait);

    QTRY_VERIFY_WITH_TIMEOUT(bobStatusMsgChangeReceived.count() == 1
                                 && bobStatusMsgChangeReceived[0][1].toString() == aliceStatusMsg,
                             connected_message_wait);

    // Setting the status message again to the same value should NOT trigger any signals
    alice->setStatusMessage(aliceStatusMsg);

    // Need to sleep here, because we're testing that these don't increase based on
    // Alice re-setting her status message, so QTRY_VERIFY_WITH_TIMEOUT would return immediately.
    QTest::qSleep(connected_message_wait);
    QVERIFY(aliceSaveRequest.count() == 1);
    QVERIFY(aliceStatusMsgChanged.count() == 1);
    QVERIFY(bobStatusMsgChangeReceived.count() == 1);
}

void TestCore::change_status()
{
    const QSignalSpy aliceSaveRequest(alice.get(), &Core::saveRequest);
    QSignalSpy aliceStatusChanged(alice.get(), &Core::statusSet);
    QSignalSpy bobStatusChangeReceived(bob.get(), &Core::friendStatusChanged);

    alice->setStatus(Status::Status::Away);

    QTRY_VERIFY_WITH_TIMEOUT(aliceSaveRequest.count() == 1, connected_message_wait);
    QTRY_VERIFY_WITH_TIMEOUT(aliceStatusChanged.count() == 1
                                 && qvariant_cast<Status::Status>(aliceStatusChanged[0][0])
                                        == Status::Status::Away,
                             connected_message_wait);

    QTRY_VERIFY_WITH_TIMEOUT(bobStatusChangeReceived.count() == 1
                                 && qvariant_cast<Status::Status>(bobStatusChangeReceived[0][1])
                                        == Status::Status::Away,
                             connected_message_wait);

    // Setting the status message again to the same value again triggers all signals
    alice->setStatus(Status::Status::Away);

    // TODO(sudden6): Emitting these again odd and should probably be changed, lets codify it for now though
    QTRY_VERIFY_WITH_TIMEOUT(aliceSaveRequest.count() == 2, connected_message_wait);
    QTRY_VERIFY_WITH_TIMEOUT(aliceStatusChanged.count() == 2
                                 && qvariant_cast<Status::Status>(aliceStatusChanged[1][0])
                                        == Status::Status::Away,
                             connected_message_wait);

    // Need to sleep here, because we're testing that we don't get a new signal for the re-set but
    // unchanged status, so QTRY_VERIFY_WITH_TIMEOUT would return immediately.
    QTest::qSleep(connected_message_wait);
    QVERIFY(bobStatusChangeReceived.count() == 1);
}

/**
 * @brief 换底层实例后身份必须保持不变，好友和群聊才不会丢
 */
void TestCore::reload_tox_instance()
{
    // No proxy
    settings.setProxyAddr("");
    settings.setProxyPort(0);
    settings.setProxyType(MockSettings::ProxyType::ptNone);

    auto [core, err] = Core::makeToxCore({}, settings, alicesNodes);
    QVERIFY(core != nullptr);
    QCOMPARE(err, Core::ToxCoreErrors::OK);

    core->start();

    const ToxPk selfPk = core->getSelfPublicKey();
    Tox* const oldTox = core->getTox();

    const QSignalSpy reloaded(core.get(), &Core::toxReloaded);

    // 重建只能在核心线程执行
    QVERIFY(QMetaObject::invokeMethod(core.get(), &Core::reloadToxInstance,
                                      Qt::BlockingQueuedConnection));

    QTRY_VERIFY_WITH_TIMEOUT(reloaded.count() == 1, connected_message_wait);
    QVERIFY(reloaded[0][0].toBool());

    // 身份（公钥）必须保持不变
    QCOMPARE(core->getSelfPublicKey(), selfPk);
    // 底层实例必须已经换掉
    QVERIFY(core->getTox() != oldTox);

    // 重建后仍能正常发消息，说明新实例是活的
    const QSignalSpy saveRequest(core.get(), &Core::saveRequest);
    core->setStatusMessage(QLatin1String{"reload test"});
    QTRY_VERIFY_WITH_TIMEOUT(saveRequest.count() >= 1, connected_message_wait);
}

void TestCore::unfinished_group_invite_survives_restart()
{
    QTemporaryDir rosterDirectory;
    GroupInfoManager::init(rosterDirectory.path() + QDir::separator());
    qRegisterMetaType<ConferenceInvite>("ConferenceInvite");
    qRegisterMetaType<ConferenceId>("ConferenceId");
    MockSettings localSettings;
    MockBootstrapListGenerator leftNodes, rightNodes;
    auto [left, leftError] = Core::makeToxCore({}, localSettings, leftNodes);
    auto [right, rightError] = Core::makeToxCore({}, localSettings, rightNodes);
    QCOMPARE(leftError, Core::ToxCoreErrors::OK);
    QCOMPARE(rightError, Core::ToxCoreErrors::OK);
    QVERIFY(left && right);
    left->setUsername("invite-left");
    right->setUsername("invite-right");
    bootstrapToxes(*left, leftNodes, *right, rightNodes);
    left->acceptFriendRequest(right->getSelfPublicKey());
    right->acceptFriendRequest(left->getSelfPublicKey());
    QTRY_VERIFY_WITH_TIMEOUT(left->isFriendOnline(0) && right->isFriendOnline(0), 20000);
    int group = -1;
    QVERIFY(QMetaObject::invokeMethod(left.get(), [&] {
        group = left->createConference(Group::Privacy::Private, QString());
    }, Qt::BlockingQueuedConnection));
    QVERIFY(group >= 0);
    QSignalSpy firstInvites(right.get(), &Core::conferenceInviteReceived);
    left->conferenceInviteFriend(0, group);
    QTRY_VERIFY_WITH_TIMEOUT(!firstInvites.isEmpty(), 20000);
    const auto invite = qvariant_cast<ConferenceInvite>(firstInvites.first().at(0));
    QByteArray savedRight;
    QVERIFY(QMetaObject::invokeMethod(right.get(), [&] {
        const auto pending = right->joinConference(invite);
        QVERIFY(pending != UINT32_MAX);
        QVERIFY(!right->isGroupConnected(pending));
        savedRight = right->getToxSaveData();
    }, Qt::BlockingQueuedConnection));
    QVERIFY(!savedRight.isEmpty());
    const QByteArray savedLeft = left->getToxSaveData();
    right.reset();
    left.reset();
    MockBootstrapListGenerator restoredLeftNodes, restoredRightNodes;
    auto [restoredLeft, leftRestoreError] = Core::makeToxCore(savedLeft, localSettings, restoredLeftNodes);
    auto [restoredRight, rightRestoreError] = Core::makeToxCore(savedRight, localSettings, restoredRightNodes);
    QCOMPARE(leftRestoreError, Core::ToxCoreErrors::OK);
    QCOMPARE(rightRestoreError, Core::ToxCoreErrors::OK);
    QVERIFY(restoredLeft && restoredRight);
    bootstrapToxes(*restoredLeft, restoredLeftNodes, *restoredRight, restoredRightNodes);
    QTRY_VERIFY_WITH_TIMEOUT(restoredLeft->isFriendOnline(0) && restoredRight->isFriendOnline(0), 20000);
    QSignalSpy retryInvites(restoredRight.get(), &Core::conferenceInviteReceived);
    restoredLeft->conferenceInviteFriend(0, group);
    QTRY_VERIFY_WITH_TIMEOUT(!retryInvites.isEmpty(), 20000);
    const auto retriedInvite = qvariant_cast<ConferenceInvite>(retryInvites.first().at(0));
    QSignalSpy joined(restoredRight.get(), &Core::conferenceJoined);
    uint32_t joinedGroup = UINT32_MAX;
    QVERIFY(QMetaObject::invokeMethod(restoredRight.get(), [&] {
        joinedGroup = restoredRight->joinConference(retriedInvite);
    }, Qt::BlockingQueuedConnection));
    QVERIFY(joinedGroup != UINT32_MAX);
    QTRY_VERIFY_WITH_TIMEOUT(!joined.isEmpty(), 60000);
    QVERIFY(restoredRight->isGroupConnected(joinedGroup));
}

void TestCore::repeated_group_join_and_two_way_messages_data()
{
    QTest::addColumn<bool>("passwordPromptFlow");
    QTest::addColumn<bool>("replacePendingPassword");
    QTest::newRow("direct-join-and-password-change") << false << false;
    QTest::newRow("protected-group-password-prompt-and-rejoin") << true << false;
    QTest::newRow("protected-group-replace-pending-password") << true << true;
}

void TestCore::repeated_group_join_and_two_way_messages()
{
    QTemporaryDir rosterDirectory;
    GroupInfoManager::init(rosterDirectory.path() + QDir::separator());
    QFETCH(bool, passwordPromptFlow);
    QFETCH(bool, replacePendingPassword);
    qRegisterMetaType<ConferenceInvite>("ConferenceInvite");
    qRegisterMetaType<ConferenceId>("ConferenceId");
    MockSettings localSettings;
    MockBootstrapListGenerator leftNodes;
    MockBootstrapListGenerator rightNodes;
    auto [left, leftError] = Core::makeToxCore({}, localSettings, leftNodes);
    auto [right, rightError] = Core::makeToxCore({}, localSettings, rightNodes);
    QCOMPARE(leftError, Core::ToxCoreErrors::OK);
    QCOMPARE(rightError, Core::ToxCoreErrors::OK);
    QVERIFY(left && right);
    left->setUsername("group-left");
    right->setUsername("group-right");
    bootstrapToxes(*left, leftNodes, *right, rightNodes);
    left->acceptFriendRequest(right->getSelfPublicKey());
    right->acceptFriendRequest(left->getSelfPublicKey());
    QTRY_VERIFY_WITH_TIMEOUT(left->isFriendOnline(0) && right->isFriendOnline(0), 20000);
    int leftGroup = -1;
    QVERIFY(QMetaObject::invokeMethod(left.get(), [&] {
        leftGroup = left->createConference(Group::Privacy::Private,
            passwordPromptFlow ? QStringLiteral("initial-password") : QString());
    }, Qt::BlockingQueuedConnection));
    QVERIFY(leftGroup >= 0);
    const QByteArray image = QByteArray::fromBase64(
        "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+a3ioAAAAASUVORK5CYII=");
    left->setGroupMemberAvatar(image);
    QSignalSpy invites(right.get(), &Core::conferenceInviteReceived);
    QSignalSpy joined(right.get(), &Core::conferenceJoined);
    QSignalSpy avatars(right.get(), &Core::conferenceMemberAvatarReceived);
    const auto identity = right->getSelfPublicKey();
    ToxPk priorPeer;
    for (int cycle = 0; cycle < (passwordPromptFlow ? 3 : 2); ++cycle) {
        invites.clear();
        joined.clear();
        if (replacePendingPassword) {
            // 这一组仅发一次原生邀请，禁止自动补发掩盖授权提前被消费的问题。
            bool sent = false;
            QVERIFY(QMetaObject::invokeMethod(left.get(), [&] {
                Tox_Err_Group_Invite_Friend inviteError;
                sent = tox_group_invite_friend(left->getTox(), leftGroup, 0, &inviteError);
            }, Qt::BlockingQueuedConnection));
            QVERIFY(sent);
        } else {
            left->conferenceInviteFriend(0, leftGroup);
        }
        QTRY_VERIFY_WITH_TIMEOUT(!invites.isEmpty(), 20000);
        const auto invite = qvariant_cast<ConferenceInvite>(invites.last().at(0));
        if (passwordPromptFlow && !replacePendingPassword) {
            // 复现界面：先空密码接受，等失败提示，再输入正确密码。
            QSignalSpy failures(right.get(), &Core::conferenceJoinFailed);
            uint32_t rejected = UINT32_MAX;
            QVERIFY(QMetaObject::invokeMethod(right.get(), [&] {
                rejected = right->joinConference(invite);
            }, Qt::BlockingQueuedConnection));
            QVERIFY(rejected != UINT32_MAX);
            QTRY_VERIFY_WITH_TIMEOUT(!failures.isEmpty(), 20000);
            QVERIFY(!right->isGroupConnected(rejected));
            QVERIFY(joined.isEmpty());
            if (cycle == 0) {
                // 模拟用户停在密码弹窗超过自动恢复定时器的 15 秒间隔。
                QTest::qWait(16000);
                QVERIFY(right->getConferenceSelfPublicKey(rejected).isEmpty());
                QVERIFY(joined.isEmpty());
            }
        }
        uint32_t rightGroup = UINT32_MAX;
        uint32_t duplicate = UINT32_MAX;
        bool prematureConnected = true;
        QVERIFY(QMetaObject::invokeMethod(right.get(), [&] {
            const QString password = cycle == 0
                ? (passwordPromptFlow ? QStringLiteral("initial-password") : QString())
                : QStringLiteral("changed-password");
            if (replacePendingPassword) {
                const auto oldAttempt = right->joinConference(invite, "incorrect-password");
                QVERIFY(oldAttempt != UINT32_MAX);
            }
            rightGroup = right->joinConference(invite, password);
            prematureConnected = right->isGroupConnected(rightGroup);
            duplicate = right->joinConference(invite, password);
            // 自动接受重复邀请不能把这次正确密码降级成空密码。
            QCOMPARE(right->joinConference(invite), rightGroup);
        }, Qt::BlockingQueuedConnection));
        QVERIFY(rightGroup != UINT32_MAX);
        QCOMPARE(duplicate, rightGroup);
        QVERIFY(!prematureConnected);
        QTRY_VERIFY_WITH_TIMEOUT(!joined.isEmpty(), 60000);
        QTRY_VERIFY_WITH_TIMEOUT(left->getConferenceNumberPeers(leftGroup) == 2, 60000);
        auto verifiedMember = [&]() {
            for (const auto& peer : left->getConferencePeerPkAndNames(leftGroup)) {
                if (left->resolveGroupMemberIdentity(peer.first) == identity)
                    return peer.first;
            }
            return ToxPk();
        };
        QTRY_VERIFY_WITH_TIMEOUT(!verifiedMember().isEmpty(), 20000);
        const auto currentPeer = verifiedMember();
        const auto groupIdentity = left->getConferencePersistentId(leftGroup);
        const auto snapshot = left->getConferencePeerPkNameAndOnline(leftGroup);
        QVERIFY(std::any_of(snapshot.begin(), snapshot.end(), [&](const auto& peer) {
            return std::get<0>(peer) == currentPeer && std::get<2>(peer);
        }));
        const auto account = left->getSelfPublicKey().toString();
        QVERIFY(GroupInfoManager::getInstance().getMemberRoster(account, groupIdentity).contains(currentPeer.toString()));
        if (cycle == 0) {
            // 历史名称缓存不能增加群人数；真实协议改名必须原位更新。
            const ToxPk phantom(QByteArray(ToxPk::size, char(0x7e)));
            GroupInfoManager::getInstance().rememberMemberRoster(account, groupIdentity,
                {{phantom.toString(), QStringLiteral("旧缓存成员")}});
            QCOMPARE(left->getConferencePeerPkNameAndOnline(leftGroup).size(), 2);
            const QByteArray renamed("renamed-current-member");
            QVERIFY(QMetaObject::invokeMethod(right.get(), [&] {
                Tox_Err_Group_Self_Name_Set nameError;
                QVERIFY(tox_group_self_set_name(right->getTox(), rightGroup,
                    reinterpret_cast<const uint8_t*>(renamed.constData()), renamed.size(), &nameError));
            }, Qt::BlockingQueuedConnection));
            QTRY_VERIFY_WITH_TIMEOUT(left->getConferencePeerPkAndNames(leftGroup).contains(
                {currentPeer, QString::fromUtf8(renamed)}), 20000);
            QCOMPARE(left->getConferencePeerPkNameAndOnline(leftGroup).size(), 2);
            QCOMPARE(GroupInfoManager::getInstance().getMemberRoster(account, groupIdentity)
                .value(currentPeer.toString()), QString::fromUtf8(renamed));
            // 入群后的原生存档必须保留群 ID、群内密钥和密码，恢复无需制造新群。
            const auto saved = right->getToxSaveData();
            MockBootstrapListGenerator restoreNodes;
            auto [restored, restoreError] = Core::makeToxCore(saved, localSettings, restoreNodes);
            QCOMPARE(restoreError, Core::ToxCoreErrors::OK);
            QVERIFY(restored);
            uint32_t restoredGroup = UINT32_MAX;
            const uint32_t restoredCount = tox_group_get_number_groups(restored->getTox());
            std::vector<uint32_t> restoredGroups(restoredCount);
            tox_group_get_group_list(restored->getTox(), restoredGroups.data());
            for (const uint32_t candidate : restoredGroups)
                if (restored->getConferencePersistentId(candidate) == groupIdentity) restoredGroup = candidate;
            QVERIFY(restoredGroup != UINT32_MAX);
            QCOMPARE(restored->getConferenceSelfPublicKey(restoredGroup), right->getConferenceSelfPublicKey(rightGroup));
            const auto recovered = restored->getConferencePeerPkNameAndOnline(restoredGroup);
            QVERIFY(!recovered.isEmpty());
            QVERIFY(std::none_of(recovered.begin(), recovered.end(), [](const auto& peer) { return std::get<2>(peer); }));
        }
        if (cycle > 0) QVERIFY(currentPeer != priorPeer);
        priorPeer = currentPeer;
        QTRY_VERIFY_WITH_TIMEOUT(std::any_of(avatars.cbegin(), avatars.cend(), [&](const auto& row) {
            return row.at(1).toByteArray() == image;
        }), 20000);
        QSignalSpy leftMessages(left.get(), &Core::conferenceMessageReceived);
        QSignalSpy rightMessages(right.get(), &Core::conferenceMessageReceived);
        left->sendConferenceMessage(leftGroup, QStringLiteral("左边发给右边"));
        right->sendConferenceMessage(rightGroup, QStringLiteral("右边发给左边"));
        QTRY_VERIFY_WITH_TIMEOUT(!leftMessages.isEmpty() && !rightMessages.isEmpty(), 20000);
        QCOMPARE(leftMessages.last().at(2).toString(), QStringLiteral("右边发给左边"));
        QCOMPARE(rightMessages.last().at(2).toString(), QStringLiteral("左边发给右边"));
        if (cycle == 0) {
            QSignalSpy memberSaves(right.get(), &Core::saveRequest);
            QString reason;
            QVERIFY2(left->setGroupPassword(leftGroup, "changed-password", &reason), qPrintable(reason));
            QTRY_VERIFY_WITH_TIMEOUT(!memberSaves.isEmpty(), 20000);
            QByteArray syncedPassword(TOX_GROUP_MAX_PASSWORD_SIZE, '\0');
            size_t syncedSize = 0;
            QVERIFY(QMetaObject::invokeMethod(right.get(), [&] {
                Tox_Err_Group_State_Query queryError;
                syncedSize = tox_group_get_password_size(right->getTox(), rightGroup, &queryError);
                tox_group_get_password(right->getTox(), rightGroup,
                    reinterpret_cast<uint8_t*>(syncedPassword.data()), &queryError);
            }, Qt::BlockingQueuedConnection));
            QCOMPARE(syncedPassword.left(int(syncedSize)), QByteArray("changed-password"));
            QVERIFY(!right->setGroupPassword(rightGroup, "not-allowed", &reason));
            QVERIFY(!reason.isEmpty());
        }
        left->sendConferenceMessage(leftGroup, QStringLiteral("连续相同消息"));
        left->sendConferenceMessage(leftGroup, QStringLiteral("连续相同消息"));
        right->sendConferenceMessage(rightGroup, QStringLiteral("连续相同消息"));
        right->sendConferenceMessage(rightGroup, QStringLiteral("连续相同消息"));
        QTRY_COMPARE_WITH_TIMEOUT(leftMessages.count(), 3, 20000);
        QTRY_COMPARE_WITH_TIMEOUT(rightMessages.count(), 3, 20000);
        right->removeConference(rightGroup);
        QTRY_VERIFY_WITH_TIMEOUT(left->getConferenceNumberPeers(leftGroup) == 1, 20000);
        const auto afterLeave = left->getConferencePeerPkNameAndOnline(leftGroup);
        QVERIFY(std::none_of(afterLeave.begin(), afterLeave.end(), [&](const auto& peer) {
            return std::get<0>(peer) == currentPeer;
        }));
        QVERIFY(!GroupInfoManager::getInstance().getMemberRoster(account, groupIdentity).contains(currentPeer.toString()));
        if (replacePendingPassword && cycle == 2) {
            // 真正成功过的邀请仍然只能用一次；退群后不能拿旧邀请绕过重新邀请。
            joined.clear();
            uint32_t replay = UINT32_MAX;
            QVERIFY(QMetaObject::invokeMethod(right.get(), [&] {
                replay = right->joinConference(invite, "changed-password");
            }, Qt::BlockingQueuedConnection));
            QVERIFY(replay != UINT32_MAX);
            QTest::qWait(2000);
            QVERIFY(joined.isEmpty());
            QCOMPARE(left->getConferenceNumberPeers(leftGroup), uint32_t(1));
            QVERIFY(!right->isGroupConnected(replay));
            right->removeConference(replay);
        }
    }
    if (!passwordPromptFlow) {
        uint32_t rightNumber = UINT32_MAX;
        auto joinAgain = [&]() {
            invites.clear(); joined.clear();
            left->conferenceInviteFriend(0, leftGroup);
            QTRY_VERIFY_WITH_TIMEOUT(!invites.isEmpty(), 20000);
            const auto invite = qvariant_cast<ConferenceInvite>(invites.last().at(0));
            uint32_t number = UINT32_MAX;
            QVERIFY(QMetaObject::invokeMethod(right.get(), [&] {
                number = right->joinConference(invite, QStringLiteral("changed-password"));
            }, Qt::BlockingQueuedConnection));
            QVERIFY(number != UINT32_MAX);
            rightNumber = number;
            QTRY_VERIFY_WITH_TIMEOUT(!joined.isEmpty(), 60000);
            QTRY_VERIFY_WITH_TIMEOUT(left->getConferenceNumberPeers(leftGroup) == 2, 60000);
            QTRY_VERIFY_WITH_TIMEOUT(right->getConferenceNumberPeers(number) == 2, 20000);
            QTRY_VERIFY_WITH_TIMEOUT(([&] {
                const auto peers = left->getConferencePeerPkAndNames(leftGroup);
                return std::any_of(peers.cbegin(), peers.cend(), [&](const auto& peer) {
                    return left->resolveGroupMemberIdentity(peer.first) == right->getSelfPublicKey();
                });
            })(), 20000);
        };
        joinAgain();
        QVERIFY(rightNumber != UINT32_MAX);
        QVERIFY(!joined.isEmpty());
        QSignalSpy beforeKick(right.get(), &Core::conferenceMessageReceived);
        left->sendConferenceMessage(leftGroup, QStringLiteral("确认入群通信完成"));
        QTRY_VERIFY_WITH_TIMEOUT(!beforeKick.isEmpty(), 20000);
        QSignalSpy kicked(right.get(), &Core::conferenceRemovedByModerator);
        uint32_t target = UINT32_MAX;
        for (const auto& peer : left->getConferencePeerPkAndNames(leftGroup))
            if (peer.first != left->getSelfPublicKey()) target = left->getConferencePeerNumber(leftGroup, peer.first);
        QVERIFY(target != UINT32_MAX);
        QString reason;
        QVERIFY2(left->kickGroupPeer(leftGroup, target, &reason), qPrintable(reason));
        QTRY_COMPARE_WITH_TIMEOUT(kicked.count(), 1, 20000);
        QTRY_VERIFY_WITH_TIMEOUT(right->getConferencePersistentId(rightNumber).isEmpty(), 20000);
        QTRY_VERIFY_WITH_TIMEOUT(left->getConferenceNumberPeers(leftGroup) == 1, 20000);
        joinAgain(); // 被踢后必须能够重新接受全新的邀请。
        QSignalSpy received(right.get(), &Core::conferenceMessageReceived);
        left->sendConferenceMessage(leftGroup, QStringLiteral("踢出后重新加入仍能聊天"));
        QTRY_VERIFY_WITH_TIMEOUT(!received.isEmpty(), 20000);
        // 群资料同步必须独立于好友通道，模拟双方不再互为单聊好友。
        left->removeFriend(0); right->removeFriend(0);
        QTest::qWait(1200);
        avatars.clear();
        right->requestGroupMemberProfiles(rightNumber);
        QTRY_VERIFY_WITH_TIMEOUT(!avatars.isEmpty(), 20000);
        QVERIFY(std::any_of(avatars.cbegin(), avatars.cend(), [&](const auto& event) {
            return event.at(1).toByteArray() == image;
        }));
        left->setUsername(QStringLiteral("not-a-direct-contact"));
        QTRY_VERIFY_WITH_TIMEOUT(right->getConferencePeerNames(rightNumber)
            .contains(QStringLiteral("not-a-direct-contact")), 20000);
        QCOMPARE(right->getConferencePeerPkNameAndOnline(rightNumber).size(), 2);
    }
    left->removeConference(leftGroup);
}

void TestCore::group_name_password_and_persistence()
{
    MockSettings localSettings;
    MockBootstrapListGenerator nodes;
    auto [core, error] = Core::makeToxCore({}, localSettings, nodes);
    QCOMPARE(error, Core::ToxCoreErrors::OK);
    QVERIFY(core);
    core->setUsername(QStringLiteral("测试群主"));
    const QString name = QStringLiteral("测试群名称");
    const int group = core->createConference(Group::Privacy::Private, "first", 0, name);
    QVERIFY(group >= 0);
    Tox_Err_Group_State_Query stateError;
    QByteArray actualName(TOX_GROUP_MAX_GROUP_NAME_LENGTH, '\0');
    const auto nameSize = tox_group_get_name_size(core->getTox(), group, &stateError);
    QCOMPARE(stateError, TOX_ERR_GROUP_STATE_QUERY_OK);
    QVERIFY(tox_group_get_name(core->getTox(), group,
        reinterpret_cast<uint8_t*>(actualName.data()), &stateError));
    QCOMPARE(QString::fromUtf8(actualName.constData(), int(nameSize)), name);
    const auto ownGroupKey = core->getConferenceSelfPublicKey(group);
    QVERIFY(!ownGroupKey.isEmpty());
    QVERIFY(ownGroupKey != core->getSelfPublicKey());
    QSignalSpy saves(core.get(), &Core::saveRequest);
    QString reason;
    QVERIFY2(core->setGroupPassword(group, QStringLiteral("新密码"), &reason), qPrintable(reason));
    QCOMPARE(saves.count(), 1);
    QByteArray password(TOX_GROUP_MAX_PASSWORD_SIZE, '\0');
    auto size = tox_group_get_password_size(core->getTox(), group, &stateError);
    QVERIFY(tox_group_get_password(core->getTox(), group,
        reinterpret_cast<uint8_t*>(password.data()), &stateError));
    QCOMPARE(QString::fromUtf8(password.constData(), int(size)), QStringLiteral("新密码"));
    const auto data = core->getToxSaveData();
    auto [restored, restoredError] = Core::makeToxCore(data, localSettings, nodes);
    QCOMPARE(restoredError, Core::ToxCoreErrors::OK);
    QVERIFY(restored);
    size = tox_group_get_password_size(restored->getTox(), group, &stateError);
    QVERIFY(tox_group_get_password(restored->getTox(), group,
        reinterpret_cast<uint8_t*>(password.data()), &stateError));
    QCOMPARE(QString::fromUtf8(password.constData(), int(size)), QStringLiteral("新密码"));
    QVERIFY(!core->setGroupPassword(group, QString(33, 'x'), &reason));
    QVERIFY(core->setGroupPassword(group, {}, &reason));
    QCOMPARE(tox_group_get_password_size(core->getTox(), group, &stateError), size_t(0));
    QVERIFY(!core->setGroupPassword(UINT32_MAX, "invalid", &reason));
    QVERIFY(core->createConference(Group::Privacy::Private, {}, 0, QString(49, 'x')) < 0);
    core->removeConference(group);
}

void TestCore::toxavRequiresThreadSafeCore()
{
    auto options = ToxOptions::makeToxOptions(QByteArray(), settings);
    QVERIFY(options != nullptr);
    QVERIFY(tox_options_get_experimental_thread_safety(options->get()));
}

QTEST_GUILESS_MAIN(TestCore)
#include "core_test.moc"
