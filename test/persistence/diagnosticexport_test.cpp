/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/persistence/errorlogpath.h"
#include <QTest>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QThread>
#include <QTemporaryDir>
#include <QtEndian>
#include <atomic>
#include <thread>
#include <vector>

namespace {
bool writeFile(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.flush();
}

// 独立按 ZIP 文件头和逐位 CRC 核对，不依赖系统安装 zip/unzip 命令。
QMap<QString, QByteArray> checkedEntries(const QString& path, bool* valid)
{
    *valid = false;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    const QByteArray zip = file.readAll();
    const auto u16 = [&](qsizetype at) {
        return qFromLittleEndian<quint16>(reinterpret_cast<const uchar*>(zip.constData() + at));
    };
    const auto u32 = [&](qsizetype at) {
        return qFromLittleEndian<quint32>(reinterpret_cast<const uchar*>(zip.constData() + at));
    };
    QMap<QString, QByteArray> entries;
    qsizetype position = 0;
    while (position + 30 <= zip.size() && u32(position) == 0x04034b50) {
        const auto size = u32(position + 18);
        const auto nameLength = u16(position + 26);
        const qsizetype dataStart = position + 30 + nameLength + u16(position + 28);
        if (u16(position + 8) != 0 || u32(position + 22) != size
            || dataStart + size > zip.size()) return {};
        const auto name = QString::fromUtf8(zip.mid(position + 30, nameLength));
        const auto data = zip.mid(dataStart, size);
        quint32 crc = 0xffffffffu;
        for (char byte : data) {
            crc ^= static_cast<quint8>(byte);
            for (int bit = 0; bit < 8; ++bit)
                crc = (crc & 1) ? (crc >> 1) ^ 0xedb88320u : crc >> 1;
        }
        if (~crc != u32(position + 14) || entries.contains(name)) return {};
        entries.insert(name, data);
        position = dataStart + size;
    }
    const qsizetype end = zip.size() - 22;
    if (end < 0 || position + 4 > zip.size() || u32(position) != 0x02014b50
        || u32(end) != 0x06054b50 || u16(end + 10) != entries.size()
        || u32(end + 16) != position) return {};
    *valid = true;
    return entries;
}
}

class TestDiagnosticExport : public QObject
{
    Q_OBJECT
private slots:
    void includesCrashAndPendingTraceInUnicodeDesktop();
    void remainsValidWhileOriginalLogIsGrowing();
    void reportsUnwritableDestination();
    void flowEventsPersistWithoutDebugAndMergeRepetitions();
};

void TestDiagnosticExport::includesCrashAndPendingTraceInUnicodeDesktop()
{
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString logs = QDir(temporary.path()).filePath("error_log");
    const QString desktop = QDir(temporary.path()).filePath(QStringLiteral("用户/桌面"));
    QVERIFY(QDir().mkpath(logs + "/updater-fallback"));
    qtoxConfigureDailyLog(logs);
    const QString daily = "qtox-" + QDate::currentDate().toString("yyyy-MM-dd") + ".log";
    QVERIFY(writeFile(QDir(logs).filePath(daily), "[CrashNative] signal=11 address=0x38\n"));
    QVERIFY(writeFile(logs + "/updater-fallback/install.log", "installer diagnostic"));
    QVERIFY(writeFile(temporary.path() + "/settings.ini", "private configuration"));
    qtoxDiagnosticTrace("[GroupDiagnostic]", "pending-trace-export-marker");
    QString error;
    const QString archive = qtoxExportDiagnosticLogs(logs, desktop, &error);
    QVERIFY2(!archive.isEmpty(), qPrintable(error));
    QCOMPARE(QFileInfo(archive).absolutePath(), desktop);
    bool valid = false;
    const auto entries = checkedEntries(archive, &valid);
    QVERIFY(valid);
    const auto content = entries.value("error_log/" + daily);
    QVERIFY(content.contains("signal=11 address=0x38"));
    QVERIFY(content.contains("pending-trace-export-marker"));
    QCOMPARE(entries.value("error_log/updater-fallback/install.log"), QByteArray("installer diagnostic"));
    QVERIFY(!entries.contains("settings.ini"));
    QVERIFY(!content.contains("private configuration"));
    QVERIFY(QFileInfo::exists(temporary.path() + "/settings.ini"));
    const QString second = qtoxExportDiagnosticLogs(logs, desktop, &error);
    QVERIFY2(!second.isEmpty(), qPrintable(error));
    QVERIFY(second != archive);
    QVERIFY(QFileInfo::exists(archive));
}

void TestDiagnosticExport::remainsValidWhileOriginalLogIsGrowing()
{
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString logs = temporary.path() + "/error_log";
    QVERIFY(QDir().mkpath(logs));
    qtoxConfigureDailyLog(logs);
    const QString growing = logs + "/growing.log";
    QVERIFY(writeFile(growing, QByteArray(128 * 1024, 'a')));
    std::atomic<bool> opened{false};
    std::jthread writer([&](std::stop_token stop) {
        QFile file(growing);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Append)) return;
        opened.store(true);
        while (!stop.stop_requested()) {
            file.write("continuing-log-record\n");
            file.flush();
            QThread::msleep(1);
        }
    });
    QTRY_VERIFY(opened.load());
    QString error;
    const QString archive = qtoxExportDiagnosticLogs(logs, temporary.path() + "/Desktop", &error);
    writer.request_stop();
    writer.join();
    QVERIFY2(!archive.isEmpty(), qPrintable(error));
    bool valid = false;
    const auto entries = checkedEntries(archive, &valid);
    QVERIFY(valid);
    QVERIFY(entries.value("error_log/growing.log").startsWith(QByteArray(128 * 1024, 'a')));
}

void TestDiagnosticExport::reportsUnwritableDestination()
{
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString logs = temporary.path() + "/error_log";
    QVERIFY(QDir().mkpath(logs));
    qtoxConfigureDailyLog(logs);
    const QString blocked = temporary.path() + "/blocked";
    QVERIFY(writeFile(blocked, "keep original file"));
    QString error;
    QVERIFY(qtoxExportDiagnosticLogs(logs, blocked, &error).isEmpty());
    QVERIFY(!error.isEmpty());
    QFile original(blocked);
    QVERIFY(original.open(QIODevice::ReadOnly));
    QCOMPARE(original.readAll(), QByteArray("keep original file"));
}

void TestDiagnosticExport::flowEventsPersistWithoutDebugAndMergeRepetitions()
{
    QTemporaryDir temporary;
    const QString logs = temporary.path() + "/error_log";
    qtoxConfigureDailyLog(logs);
    const QString path = logs + "/qtox-" + QDate::currentDate().toString("yyyy-MM-dd") + ".log";
    qtoxDiagnosticEvent("测试流程", "批量刷新", "阶段=开始\n行内字段=1", 60000);
    std::vector<std::thread> workers;
    for (int thread = 0; thread < 4; ++thread)
        workers.emplace_back([] {
            for (int i = 0; i < 20; ++i)
                qtoxDiagnosticEvent("测试流程", "批量刷新", QStringLiteral("刷新编号=%1").arg(i), 60000);
        });
    for (auto& worker : workers) worker.join();
    QFile daily(path);
    QVERIFY(daily.open(QIODevice::ReadOnly));
    const auto initial = daily.readAll();
    QCOMPARE(initial.count(QStringLiteral("动作=批量刷新").toUtf8()), 1);
    QVERIFY(initial.contains(QStringLiteral("阶段=开始 行内字段=1").toUtf8()));
    daily.close();
    QTest::qWait(10);
    qtoxDiagnosticEvent("测试流程", "批量刷新", "阶段=汇总", 1);
    qtoxDiagnosticEvent("测试流程", "批量刷新", "错误码=7", 60000, true);
    QVERIFY(daily.open(QIODevice::ReadOnly));
    const auto result = daily.readAll();
    QVERIFY(result.contains(QStringLiteral("合并=80").toUtf8()));
    QVERIFY(result.contains(QStringLiteral("错误码=7").toUtf8()));
    daily.close();
    QString error;
    const auto archive = qtoxExportDiagnosticLogs(logs, temporary.path() + "/desktop", &error);
    QVERIFY2(!archive.isEmpty(), qPrintable(error));
    bool valid = false;
    const auto entries = checkedEntries(archive, &valid);
    QVERIFY(valid);
    const auto exported = entries.value("error_log/" + QFileInfo(path).fileName());
    QVERIFY(exported.contains(QStringLiteral("刷新编号=19").toUtf8()));
    QCOMPARE(qtoxDiagnosticToken("same identity"), qtoxDiagnosticToken("same identity"));
    QVERIFY(qtoxDiagnosticToken("same identity") != qtoxDiagnosticToken("other identity"));
    QVERIFY(!qtoxDiagnosticToken("same identity").contains("identity"));
}

QTEST_GUILESS_MAIN(TestDiagnosticExport)
#include "diagnosticexport_test.moc"
