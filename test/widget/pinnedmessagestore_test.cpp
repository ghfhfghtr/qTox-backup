/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/widget/tool/pinnedmessagestore.h"
#include <QFile>
#include <QTemporaryDir>
#include <QtTest/QtTest>

class PinnedMessageStoreTest : public QObject {
    Q_OBJECT
private slots:
    void persistsAndIsolatesChats();
};

void PinnedMessageStoreTest::persistsAndIsolatesChats()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    PinnedMessageStore first(directory.path(), QStringLiteral("account1"), QStringLiteral("chat1"));
    PinnedMessageStore second(directory.path(), QStringLiteral("account1"), QStringLiteral("chat2"));
    PinnedMessageStore otherAccount(directory.path(), QStringLiteral("account2"), QStringLiteral("chat1"));
    QVERIFY(first.loadAll().isEmpty());
    const PinnedMessageStore::Entry entry{QStringLiteral("fingerprint"), QStringLiteral("sender"), 123456789};
    QVERIFY(first.add(entry));
    QCOMPARE(first.loadAll().first().fingerprint, entry.fingerprint);
    QCOMPARE(first.loadAll().first().sender, entry.sender);
    QCOMPARE(first.loadAll().first().timeMs, entry.timeMs);
    QVERIFY(second.loadAll().isEmpty());
    QVERIFY(otherAccount.loadAll().isEmpty());
    QFile file(directory.filePath(QStringLiteral("pinned-messages.ini")));
    QVERIFY(file.open(QIODevice::ReadOnly));
    QVERIFY(!file.readAll().contains("private message content"));
    file.close();
    QVERIFY(first.clearAll());
    QVERIFY(first.loadAll().isEmpty());

    const PinnedMessageStore::Entry withPreview{
        QStringLiteral("abcdef0123456789"), QStringLiteral("peerA"), 0, QStringLiteral("report.pdf")};
    QVERIFY(first.add(withPreview));
    const auto loaded = first.loadAll();
    QCOMPARE(loaded.size(), 1);
    QCOMPARE(loaded.first().preview, QStringLiteral("report.pdf"));
    QVERIFY(first.removeByFingerprint(QStringLiteral("abcdef0123456789")));
    QVERIFY(first.loadAll().isEmpty());
}
QTEST_GUILESS_MAIN(PinnedMessageStoreTest)
#include "pinnedmessagestore_test.moc"
