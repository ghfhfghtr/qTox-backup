/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/persistence/db/rawdatabase.h"
#include <QTemporaryDir>
#include <QtTest/QtTest>

class TestDatabaseRekey : public QObject
{
    Q_OBJECT
private slots:
    void repeatedRekeyKeepsMessages()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath(QStringLiteral("messages.db"));
        const QByteArray salt(32, 's');
        {
            auto db = RawDatabase::open(path, QStringLiteral("first password"), salt);
            QVERIFY(db && db->isOpen());
            QVERIFY(db->execNow(QStringLiteral("CREATE TABLE messages(text TEXT)")));
            QVERIFY(db->execNow(QStringLiteral("INSERT INTO messages VALUES('preserved')")));
            QVERIFY(db->setPassword(QStringLiteral("second password")));
            QVERIFY(db->setPassword(QStringLiteral("third password")));
        }
        {
            auto db = RawDatabase::open(path, QStringLiteral("third password"), salt);
            QVERIFY(db && db->isOpen());
            int rows = 0;
            QVERIFY(db->execNow(RawDatabase::Query(QStringLiteral("SELECT text FROM messages"),
                [&rows](const QVector<QVariant>& row) {
                    if (row.size() == 1 && row[0].toString() == QLatin1String("preserved")) ++rows;
                })));
            QCOMPARE(rows, 1);
            QVERIFY(db->setPassword(QString()));
        }
        {
            auto db = RawDatabase::open(path, QString(), salt);
            QVERIFY(db && db->isOpen());
            QVERIFY(db->execNow(QStringLiteral("SELECT text FROM messages WHERE text='preserved'")));
        }
    }
};
QTEST_GUILESS_MAIN(TestDatabaseRekey)
#include "database_rekey_test.moc"
