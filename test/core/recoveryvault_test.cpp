/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/persistence/recoveryvault.h"
#include <QtTest/QtTest>
#include <QTemporaryDir>
#include <QFile>

class TestRecoveryVault : public QObject
{
    Q_OBJECT
private slots:
    void recoveryAndPasswordChange()
    {
        const QString oldPassword = QString::fromUtf8("旧密码 Example 123");
        const QString newPassword = QString::fromUtf8("新密码 Example 456");
        const auto created = RecoveryVault::create(oldPassword);
        QVERIFY(created.has_value());
        QCOMPARE(created->code.size(), 43);
        const auto original = RecoveryVault::recover(created->record, created->code);
        QVERIFY(original.has_value());
        QCOMPARE(*original, oldPassword);
        QString wrongCode = created->code;
        wrongCode[0] = wrongCode[0] == QLatin1Char('A') ? QLatin1Char('B') : QLatin1Char('A');
        QVERIFY(!RecoveryVault::recover(created->record, wrongCode));
        QVERIFY(!RecoveryVault::recover("{}", created->code));
        QVERIFY(!RecoveryVault::changePassword(created->record, QStringLiteral("wrong"), newPassword));
        const auto pending = RecoveryVault::preparePasswordChange(created->record, oldPassword, newPassword);
        QVERIFY(pending.has_value());
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const auto path = temporary.filePath(QStringLiteral("profile.recovery"));
        QVERIFY(RecoveryVault::saveRecord(path, created->record));
        const auto loaded = RecoveryVault::loadRecord(path);
        QVERIFY(loaded.has_value());
        QCOMPARE(*loaded, created->record);
        QVERIFY(!RecoveryVault::saveRecord(path, "{}"));
        QCOMPARE(*RecoveryVault::loadRecord(path), created->record);
        QVERIFY(RecoveryVault::saveRecord(path, *pending));
        const auto pendingOnDisk = RecoveryVault::loadRecord(path);
        QVERIFY(pendingOnDisk.has_value());
        QCOMPARE(RecoveryVault::recoverCandidates(*pendingOnDisk, created->code),
                 (QStringList{oldPassword, newPassword}));
        QCOMPARE(RecoveryVault::recoverCandidates(*pending, created->code),
                 (QStringList{oldPassword, newPassword}));
        QVERIFY(RecoveryVault::recoverCandidates(*pending, wrongCode).isEmpty());
        QVERIFY(!RecoveryVault::preparePasswordChange(created->record, QStringLiteral("wrong"), newPassword));
        const auto changed = RecoveryVault::changePassword(created->record, oldPassword, newPassword);
        QVERIFY(changed.has_value());
        const auto recovered = RecoveryVault::recover(*changed, created->code);
        QVERIFY(recovered.has_value());
        QCOMPARE(*recovered, newPassword);
        QVERIFY(!RecoveryVault::changePassword(*changed, oldPassword, newPassword));
        QVERIFY(!RecoveryVault::create(QString()));
    }
};
QTEST_GUILESS_MAIN(TestRecoveryVault)
#include "recoveryvault_test.moc"
