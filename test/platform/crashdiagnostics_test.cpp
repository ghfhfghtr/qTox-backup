/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <QTest>
#include <QFile>
#include <QTemporaryDir>
#include "src/platform/crashdiagnostics.h"

class TestCrashDiagnostics : public QObject
{
    Q_OBJECT
private slots:
    void retainsRecentOperations();
    void snapshotWhileWriterLockHeld();
    void nativeDumpUsesConfiguredDailyLog();
};

void TestCrashDiagnostics::retainsRecentOperations()
{
    CrashDiag::RingBuffer buffer;
    for (int i = 0; i < 400; ++i) {
        const auto message = QByteArray("operation-") + QByteArray::number(i) + ":end";
        buffer.push(message.constData(), "source.cpp", i);
    }
    QByteArray output;
    buffer.dump([&](const char* bytes, size_t size) { output.append(bytes, qsizetype(size)); });
    QCOMPARE(output.count("operation-"), 256);
    QVERIFY(!output.contains("operation-143:end"));
    QVERIFY(output.contains("operation-144:end"));
    QVERIFY(output.contains("operation-399:end"));
    QVERIFY(output.indexOf("operation-144:end") < output.indexOf("operation-399:end"));
}

void TestCrashDiagnostics::snapshotWhileWriterLockHeld()
{
    CrashDiag::RingBuffer buffer;
    buffer.push("before-crash", "source.cpp", 7);
    const std::lock_guard<std::mutex> lock(buffer.mtx);
    QByteArray output;
    buffer.dump([&](const char* bytes, size_t size) { output.append(bytes, qsizetype(size)); });
    QVERIFY(output.contains("before-crash"));
}

void TestCrashDiagnostics::nativeDumpUsesConfiguredDailyLog()
{
#ifdef Q_OS_WIN
    QSKIP("Windows 使用现有异常处理入口，原生信号写入仅用于 POSIX");
#else
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath("qtox-2026-10-31.log");
    const auto nativePath = QFile::encodeName(path);
    CrashDiag::RingBuffer buffer;
    buffer.setOutputPath(nativePath.constData());
    buffer.push("notification-avatar-before", "source.cpp", 9);
    {
        const std::lock_guard<std::mutex> lock(buffer.mtx);
        buffer.dumpForSignal(11, 1, reinterpret_cast<const void*>(std::uintptr_t(0x38)));
    }
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const auto output = file.readAll();
    QVERIFY(output.contains("signal=11 code=1 address=0x38"));
    QVERIFY(output.contains("notification-avatar-before"));
#endif
}

QTEST_GUILESS_MAIN(TestCrashDiagnostics)
#include "crashdiagnostics_test.moc"
