/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/widget/tool/notificationpolicy.h"
#include <QTest>

class TestNotificationPolicy : public QObject
{
    Q_OBJECT
private slots:
    void categoriesDoNotReadHiddenChats();
    void messagesRespectMasterSwitch();
    void callsRingWithMessageNotificationsDisabled();
    void incomingCallSwitchOnlyControlsRingtone();
    void activeAndMutedChatsDoNotInterrupt();
    void messageIconStopsWhenUnreadDisappears();
    void messageIconRespectsAttentionAndNotificationSwitch();
};

void TestNotificationPolicy::categoriesDoNotReadHiddenChats()
{
    for (bool group : {false, true}) {
        for (bool same : {false, true}) {
            for (bool visible : {false, true}) {
                QCOMPARE(NotificationPolicy::conversationVisible(same, visible, group, false, false), same && visible);
                QCOMPARE(NotificationPolicy::conversationVisible(same, visible, group, true, false), same && visible && !group);
                QCOMPARE(NotificationPolicy::conversationVisible(same, visible, group, false, true), same && visible && group);
            }
        }
    }
    QVERIFY(NotificationPolicy::needsAttention(NotificationPolicy::conversationVisible(true, true, true, true, false), false));
    QVERIFY(NotificationPolicy::needsAttention(NotificationPolicy::conversationVisible(true, true, false, false, true), false));
}

void TestNotificationPolicy::messagesRespectMasterSwitch()
{
    QVERIFY(NotificationPolicy::shouldPlaySound(true, true, IAudioSink::Sound::NewMessage));
    QVERIFY(!NotificationPolicy::shouldPlaySound(true, false, IAudioSink::Sound::NewMessage));
    QVERIFY(!NotificationPolicy::shouldPlaySound(false, true, IAudioSink::Sound::NewMessage));
}

void TestNotificationPolicy::callsRingWithMessageNotificationsDisabled()
{
    for (const auto sound : {IAudioSink::Sound::IncomingCall, IAudioSink::Sound::OutgoingCall,
                             IAudioSink::Sound::CallEnd, IAudioSink::Sound::Test}) {
        QVERIFY(NotificationPolicy::shouldPlaySound(true, false, sound));
        QVERIFY(NotificationPolicy::shouldPlaySound(true, true, sound));
        // 显式关闭音频输出时，仍须尊重音频设备设置。
        QVERIFY(!NotificationPolicy::shouldPlaySound(false, true, sound));
    }
}

void TestNotificationPolicy::activeAndMutedChatsDoNotInterrupt()
{
    QVERIFY(!NotificationPolicy::needsAttention(true, false));
    QVERIFY(NotificationPolicy::needsAttention(true, true));
    QVERIFY(NotificationPolicy::needsAttention(false, false));
    QVERIFY(!NotificationPolicy::shouldNotify(true, true, true));
    QVERIFY(!NotificationPolicy::shouldNotify(false, false, true));
    QVERIFY(!NotificationPolicy::shouldNotify(true, false, false));
    QVERIFY(NotificationPolicy::shouldNotify(true, false, true));
}

void TestNotificationPolicy::incomingCallSwitchOnlyControlsRingtone()
{
    QVERIFY(!NotificationPolicy::shouldPlaySound(true, true, IAudioSink::Sound::IncomingCall, false));
    QVERIFY(NotificationPolicy::shouldPlaySound(true, false, IAudioSink::Sound::IncomingCall, true));
    QVERIFY(NotificationPolicy::shouldPlaySound(true, true, IAudioSink::Sound::NewMessage, false));
    QVERIFY(!NotificationPolicy::shouldPlaySound(true, false, IAudioSink::Sound::NewMessage, true));
    for (const auto sound : {IAudioSink::Sound::OutgoingCall, IAudioSink::Sound::CallEnd, IAudioSink::Sound::Test})
        QVERIFY(NotificationPolicy::shouldPlaySound(true, false, sound, false));
}

void TestNotificationPolicy::messageIconStopsWhenUnreadDisappears()
{
    NotificationPolicy::MessageIconState icon;
    for (int i = 0; i < 20; ++i) QVERIFY(!icon.tick());
    icon.synchronize(true, false, true);
    QVERIFY(!icon.tick()); // 后台没有未读，普通事件不能触发闪动。
    icon.synchronize(true, true, true);
    QVERIFY(icon.active());
    QVERIFY(icon.tick());
    QVERIFY(icon.highlighted());
    QVERIFY(icon.synchronize(true, false, true)); // 已读立刻恢复常规图标。
    QVERIFY(!icon.active());
    QVERIFY(!icon.highlighted());
    for (int i = 0; i < 20; ++i) QVERIFY(!icon.tick());
    icon.synchronize(true, true, true); // 后续新消息仍能重新闪动。
    QVERIFY(icon.tick());
    icon.tick(); // 常规图标相位结束提醒也必须停止。
    icon.synchronize(true, false, true);
    QVERIFY(!icon.tick());
}

void TestNotificationPolicy::messageIconRespectsAttentionAndNotificationSwitch()
{
    NotificationPolicy::MessageIconState icon;
    for (bool enabled : {false, true})
        for (bool unread : {false, true})
            for (bool inactive : {false, true}) {
                icon.synchronize(enabled, unread, inactive);
                QCOMPARE(icon.active(), enabled && unread && inactive);
                QCOMPARE(icon.tick(), enabled && unread && inactive);
                if (!icon.active()) QVERIFY(!icon.highlighted());
            }
    icon.reset();
    QVERIFY(!icon.highlighted());
    QVERIFY(!icon.tick());
}

QTEST_GUILESS_MAIN(TestNotificationPolicy)
#include "notificationpolicy_test.moc"
