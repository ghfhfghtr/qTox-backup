/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/net/updatecache.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

class TestUpdateCache : public QObject
{
    Q_OBJECT
private slots:
    void removesInstalledPackagesAndPreservesFutureDownloads();
    void sameVersionFutureBuildIsNotDeleted();
};

void TestUpdateCache::sameVersionFutureBuildIsNotDeleted()
{
    QTemporaryDir temporary;
    const QString old = temporary.filePath("qtox-update-2611.02-b20261102000001.exe");
    const QString next = temporary.filePath("qtox-update-2611.02-b20261102000002.exe.part");
    for (const auto& path : {old, next}) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("package");
    }
    UpdateCache::cleanupInstalled(temporary.path(), "v2611.02", "20261102000001");
    QVERIFY(!QFile::exists(old));
    QVERIFY(QFile::exists(next));
    UpdateCache::cleanupInstalled(temporary.path(), "v2611.02", "20261102000002");
    QVERIFY(!QFile::exists(next));
}

void TestUpdateCache::removesInstalledPackagesAndPreservesFutureDownloads()
{
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    QDir dir(temporary.path());
    const QStringList remove{
        "qtox-update-2610.30.exe", "qtox-update-v2610.31.deb",
        "qtox-update-2610.31.AppImage", "qtox-update-2610.31.exe.part",
        "qtox-update-2610.31.exe.part.json", "qtox-update-2610.30.patch"};
    const QStringList keep{
        "qtox-update-2611.01.exe", "qtox-update-2611.01.exe.part",
        "qtox-update-2611.01.exe.part.json", "qtox.ini", "personal.tox",
        "my-photo.png", "qtox-update-2610.31.txt", "qtox-update-invalid.exe"};
    for (const auto& name : remove + keep) {
        QFile file(dir.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("test");
    }
    QVERIFY(dir.mkdir("nested"));
    QFile nested(dir.filePath("nested/qtox-update-2610.30.exe"));
    QVERIFY(nested.open(QIODevice::WriteOnly));
    nested.close();
    UpdateCache::cleanupInstalled(temporary.path(), QStringLiteral("v2610.31"));
    for (const auto& name : remove) QVERIFY2(!QFile::exists(dir.filePath(name)), qPrintable(name));
    for (const auto& name : keep) QVERIFY2(QFile::exists(dir.filePath(name)), qPrintable(name));
    QVERIFY(nested.exists());
}

QTEST_MAIN(TestUpdateCache)
#include "updatecache_test.moc"
