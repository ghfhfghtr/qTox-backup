/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "src/net/updateversion.h"

#include <QtTest/QtTest>

class TestUpdateVersion : public QObject
{
    Q_OBJECT
private slots:
    void testTagToVersion();
    void testIsUpdateAvailable();
    void testIsVersionStable();
    void sameDayBuildsAndLegacyUpgrade();
};

void TestUpdateVersion::sameDayBuildsAndLegacyUpgrade()
{
    const Version current{2611, 2}, legacy{2610, 31};
    QVERIFY(isUpdateAvailable(legacy, current)); // 保留旧客户端的日期版本比较。
    QVERIFY(isBuildUpdateAvailable(current, "20261102000001", current, "20261102000002"));
    QVERIFY(!isBuildUpdateAvailable(current, "20261102000002", current, "20261102000002"));
    QVERIFY(!isBuildUpdateAvailable(current, "20261102000002", current, "20261102000001"));
    QVERIFY(!isBuildUpdateAvailable(current, "20261102000002", current, "invalid"));
    QVERIFY(!isBuildUpdateAvailable(current, "20261102000002", legacy, "20261199999999"));
    QVERIFY(isBuildUpdateAvailable(legacy, {}, current, "20261102000001"));
    const Version today{2611, 17};
    QVERIFY(!isBuildUpdateAvailable(today, "20261119124130", today, "20261116233320"));
    QVERIFY(isBuildUpdateAvailable(today, "20261119124130", today, "20261119124131"));
}

void TestUpdateVersion::testTagToVersion()
{
    QCOMPARE(tagToVersion("v2608.26"), (std::optional<Version>{{2608, 26}}));
    QCOMPARE(tagToVersion("2608.26"), (std::optional<Version>{{2608, 26}}));
    QCOMPARE(tagToVersion("v2608.26-3-gabcdef1"), (std::optional<Version>{{2608, 26}}));

    QCOMPARE(tagToVersion("1.2.3"), std::nullopt);
    QCOMPARE(tagToVersion("v2608"), std::nullopt);
    QCOMPARE(tagToVersion("v2608.26.1"), std::nullopt);
    QCOMPARE(tagToVersion("v1234.56"), std::nullopt);
    QCOMPARE(tagToVersion("v2060.00"), std::nullopt);
    QCOMPARE(tagToVersion("va.b.c"), std::nullopt);
    QCOMPARE(tagToVersion("v2608.26-rc1"), std::nullopt);
}

void TestUpdateVersion::testIsUpdateAvailable()
{
    const Version v1{2608, 16};
    const Version v2{2608, 17};
    const Version v3{2608, 26};
    const Version v4{2609, 1};

    QVERIFY(isUpdateAvailable(v1, v2));
    QVERIFY(isUpdateAvailable(v1, v3));
    QVERIFY(isUpdateAvailable(v1, v4));
    QVERIFY(isUpdateAvailable(v3, v4));

    QVERIFY(!isUpdateAvailable(v2, v1));
    QVERIFY(!isUpdateAvailable(v3, v1));
    QVERIFY(!isUpdateAvailable(v4, v1));

    QVERIFY(!isUpdateAvailable(v3, v3));
}

void TestUpdateVersion::testIsVersionStable()
{
    QVERIFY(isVersionStable("v2608.26"));
    QVERIFY(isVersionStable("2608.26"));
    QVERIFY(isVersionStable("v2608.26-3-gabcdef1"));

    QVERIFY(!isVersionStable("1.2.3"));
    QVERIFY(!isVersionStable("v2608"));
    QVERIFY(!isVersionStable("v2608.26.1"));
    QVERIFY(!isVersionStable("v2608.26-rc1"));
    QVERIFY(!isVersionStable("va.b.c"));
}

QTEST_MAIN(TestUpdateVersion)
#include "updateversion_test.moc"
