/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/persistence/db/historydiagnostics.h"
#include "src/persistence/db/rawdatabase.h"
#include <QTemporaryDir>
#include <QtTest/QtTest>

namespace {
QStringList captured;
void capture(QtMsgType, const QMessageLogContext&, const QString& message) { captured.append(message); }
}

class HistoryDiagnosticsTest : public QObject {
    Q_OBJECT
private slots:
    void reportsFailureWithoutPrivateData();
    void failedTransactionDoesNotReportCommit();
};

void HistoryDiagnosticsTest::reportsFailureWithoutPrivateData()
{
    sqlite3* db = nullptr;
    QCOMPARE(sqlite3_open(":memory:", &db), SQLITE_OK);
    QCOMPARE(sqlite3_exec(db, "CREATE TABLE item(value TEXT UNIQUE); INSERT INTO item VALUES('secret message');", nullptr, nullptr, nullptr), SQLITE_OK);
    const int error = sqlite3_exec(db, "INSERT INTO item VALUES('secret message');", nullptr, nullptr, nullptr);
    QCOMPARE(error, SQLITE_CONSTRAINT);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("private-account.db"));
    captured.clear();
    const auto previous = qInstallMessageHandler(capture);
    HistoryDiagnostics::environment(path, true, true);
    HistoryDiagnostics::sqliteFailure(db, "step", error);
    qInstallMessageHandler(previous);
    sqlite3_close(db);
    QCOMPARE(captured.size(), 2);
    QVERIFY(captured[0].contains(QStringLiteral("stage=open_environment")));
    QVERIFY(captured[1].contains(QStringLiteral("stage=step")));
    QVERIFY(captured[1].contains(QStringLiteral("sqlite_primary=19")));
    QVERIFY(!captured.join(QLatin1Char('\n')).contains(QStringLiteral("secret message")));
    QVERIFY(!captured.join(QLatin1Char('\n')).contains(path));
}

void HistoryDiagnosticsTest::failedTransactionDoesNotReportCommit()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    auto db = RawDatabase::open(directory.filePath(QStringLiteral("history.db")), QString(), QByteArray(32, 's'));
    QVERIFY(db && db->isOpen());
    QVERIFY(db->execNow(QStringLiteral("CREATE TABLE history(value TEXT UNIQUE)")));
    std::vector<RawDatabase::Query> queries;
    queries.emplace_back(QStringLiteral("INSERT INTO history VALUES('private-message')"));
    queries.emplace_back(QStringLiteral("INSERT INTO history VALUES('private-message')"));
    captured.clear();
    const auto previous = qInstallMessageHandler(capture);
    const bool success = db->execNow(std::move(queries));
    qInstallMessageHandler(previous);
    QVERIFY(!success);
    const QString messages = captured.join(QLatin1Char('\n'));
    QVERIFY(messages.contains(QStringLiteral("[HistoryDiag] stage=step")));
    QVERIFY(!messages.contains(QStringLiteral("stage=write_commit outcome=success")));
    QVERIFY(!messages.contains(QStringLiteral("private-message")));
    int count = -1;
    QVERIFY(db->execNow(RawDatabase::Query(QStringLiteral("SELECT COUNT(*) FROM history"),
        [&count](const QVector<QVariant>& row) { count = row[0].toInt(); })));
    QCOMPARE(count, 0);
}
QTEST_GUILESS_MAIN(HistoryDiagnosticsTest)
#include "historydiagnostics_test.moc"
