/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#include "src/core/corefile.h"

#include <QtTest/QtTest>

class TestConferenceFileKey : public QObject
{
    Q_OBJECT
private slots:
    void friendKeyEncoding();
    void conferenceKeyEncoding();
    void conferenceFlagSet();
    void noCollisionBetweenFriendAndConference();
    void distinctIds();
};

void TestConferenceFileKey::friendKeyEncoding()
{
    // 好友 key = (friendId << 32) | fileId
    QCOMPARE(CoreFile::getFriendKey(0, 0), static_cast<uint64_t>(0));
    QCOMPARE(CoreFile::getFriendKey(1, 0), static_cast<uint64_t>(1) << 32);
    QCOMPARE(CoreFile::getFriendKey(0, 5), static_cast<uint64_t>(5));
    QCOMPARE(CoreFile::getFriendKey(3, 7),
             (static_cast<uint64_t>(3) << 32) | 7);
}

void TestConferenceFileKey::conferenceKeyEncoding()
{
    // 群 key = FLAG | (conferenceId << 32) | fileId
    const uint64_t key = CoreFile::getConferenceKey(3, 7);
    const uint64_t expected =
        CoreFile::CONFERENCE_FILE_FLAG | (static_cast<uint64_t>(3) << 32) | 7;
    QCOMPARE(key, expected);
}

void TestConferenceFileKey::conferenceFlagSet()
{
    // 群 key 的最高位标志必须被置位
    const uint64_t key = CoreFile::getConferenceKey(0, 0);
    QVERIFY((key & CoreFile::CONFERENCE_FILE_FLAG) != 0);
    QCOMPARE(CoreFile::CONFERENCE_FILE_FLAG, static_cast<uint64_t>(0x8000000000000000ULL));
}

void TestConferenceFileKey::noCollisionBetweenFriendAndConference()
{
    // 相同的 id/fileId，好友 key 和群 key 必须不同（靠标志位区分）
    for (uint32_t id = 0; id < 4; ++id) {
        for (uint32_t fileId = 0; fileId < 4; ++fileId) {
            QVERIFY(CoreFile::getFriendKey(id, fileId)
                    != CoreFile::getConferenceKey(id, fileId));
        }
    }
    // 好友 key 最高位不应置位（friendId 通常远小于 2^31）
    QVERIFY((CoreFile::getFriendKey(1, 1) & CoreFile::CONFERENCE_FILE_FLAG) == 0);
}

void TestConferenceFileKey::distinctIds()
{
    // 不同 (conferenceId, fileId) 应生成不同的 key
    QVERIFY(CoreFile::getConferenceKey(1, 2) != CoreFile::getConferenceKey(2, 1));
    QVERIFY(CoreFile::getConferenceKey(1, 2) != CoreFile::getConferenceKey(1, 3));
    QVERIFY(CoreFile::getConferenceKey(5, 0) != CoreFile::getConferenceKey(6, 0));
}

QTEST_GUILESS_MAIN(TestConferenceFileKey)
#include "conferencefilekey_test.moc"
