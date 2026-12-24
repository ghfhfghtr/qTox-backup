/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/persistence/messageattachmentcleanup.h"

#include <QTemporaryDir>
#include <QTest>

class TestMessageAttachmentCleanup : public QObject
{
    Q_OBJECT
private slots:
    void preserveConfigurationCustomAndSharedFiles();
    void rejectLinksAndSimilarDirectoryNames();
};

namespace {
bool createFile(const QString& path)
{
    if (!QDir().mkpath(QFileInfo(path).absolutePath()))
        return false;
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write("test") == 4;
}
}

void TestMessageAttachmentCleanup::preserveConfigurationCustomAndSharedFiles()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const auto root = temp.filePath("images");
    const auto image = temp.filePath("images/image.png");
    const auto voice = temp.filePath("images/recording.wav");
    const auto settings = temp.filePath("qtox.ini");
    const auto profile = temp.filePath("account.tox");
    const auto database = temp.filePath("account.db");
    const auto custom = temp.filePath("images/custom/keep.png");
    const auto outside = temp.filePath("custom/keep.zip");
    const auto shared = temp.filePath("images/shared.png");
    const auto unrelated = temp.filePath("images/unrelated.png");
    for (const auto& path : {image, voice, settings, profile, database, custom, outside, shared, unrelated})
        QVERIFY(createFile(path));

    const QSet<QString> protectedFiles{MessageAttachmentCleanup::normalizedPath(shared)};
    QCOMPARE(MessageAttachmentCleanup::removeFiles(
        {image, voice, settings, profile, database, custom, outside, shared, root},
        {root}, {temp.filePath("images/custom")}, protectedFiles), 0);
    QVERIFY(!QFile::exists(image));
    QVERIFY(!QFile::exists(voice));
    for (const auto& path : {settings, profile, database, custom, outside, shared, unrelated})
        QVERIFY2(QFile::exists(path), qPrintable(path));
    QVERIFY(QFileInfo(root).isDir());
}

void TestMessageAttachmentCleanup::rejectLinksAndSimilarDirectoryNames()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const auto root = temp.filePath("images");
    const auto inside = temp.filePath("images/real.png");
    const auto outside = temp.filePath("images-backup/keep.png");
    QVERIFY(createFile(inside));
    QVERIFY(createFile(outside));
    const auto traversal = root + QStringLiteral("/../images-backup/keep.png");
    QCOMPARE(MessageAttachmentCleanup::removeFiles({outside, traversal}, {root}), 0);
    QVERIFY(QFile::exists(outside));
#ifdef Q_OS_UNIX
    const auto link = temp.filePath("images/link.png");
    QVERIFY(QFile::link(outside, link));
    const auto directoryLink = temp.filePath("images/external");
    QVERIFY(QFile::link(temp.filePath("images-backup"), directoryLink));
    const auto linkedRoot = temp.filePath("linked-images");
    QVERIFY(QFile::link(root, linkedRoot));
    QCOMPARE(MessageAttachmentCleanup::removeFiles(
        {link, directoryLink + "/keep.png", linkedRoot + "/real.png"}, {root, linkedRoot}), 0);
    QVERIFY(QFile::exists(outside));
    QVERIFY(QFile::exists(inside));
    // 不将链接目录视作受管理根。
    QCOMPARE(MessageAttachmentCleanup::removeFiles({linkedRoot + "/real.png"}, {linkedRoot}), 0);
    QVERIFY(QFile::exists(inside));
#endif
}

QTEST_GUILESS_MAIN(TestMessageAttachmentCleanup)
#include "messageattachmentcleanup_test.moc"
