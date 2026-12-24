/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#include "src/chatlog/content/imagefiletype.h"

#include <QtTest/QtTest>

class TestImageFileType : public QObject
{
    Q_OBJECT
private slots:
    void commonExtensions();
    void caseInsensitive();
    void nonImages();
    void extensionOnlyAtEnd();
    void pathWithDirectories();
    void emptyAndEdgeCases();
};

void TestImageFileType::commonExtensions()
{
    QVERIFY(qtox::isImageFile("photo.png"));
    QVERIFY(qtox::isImageFile("photo.jpg"));
    QVERIFY(qtox::isImageFile("photo.jpeg"));
    QVERIFY(qtox::isImageFile("anim.gif"));
    QVERIFY(qtox::isImageFile("pic.bmp"));
    QVERIFY(qtox::isImageFile("modern.webp"));
    QVERIFY(qtox::isImageFile("vector.svg"));
}

void TestImageFileType::caseInsensitive()
{
    QVERIFY(qtox::isImageFile("PHOTO.PNG"));
    QVERIFY(qtox::isImageFile("Photo.JpG"));
    QVERIFY(qtox::isImageFile("IMG.JPEG"));
}

void TestImageFileType::nonImages()
{
    QVERIFY(!qtox::isImageFile("document.pdf"));
    QVERIFY(!qtox::isImageFile("archive.zip"));
    QVERIFY(!qtox::isImageFile("song.mp3"));
    QVERIFY(!qtox::isImageFile("video.mp4"));
    QVERIFY(!qtox::isImageFile("text.txt"));
    QVERIFY(!qtox::isImageFile("noextension"));
}

void TestImageFileType::extensionOnlyAtEnd()
{
    // "png" 出现在中间但结尾不是图片扩展名，应为 false
    QVERIFY(!qtox::isImageFile("png.txt"));
    QVERIFY(!qtox::isImageFile("my.png.backup"));
    // 结尾确实是图片扩展名的应为 true
    QVERIFY(qtox::isImageFile("my.backup.png"));
}

void TestImageFileType::pathWithDirectories()
{
    QVERIFY(qtox::isImageFile("C:/Users/me/pictures/holiday.jpg"));
    QVERIFY(qtox::isImageFile("/home/me/a.b.c/pic.png"));
    QVERIFY(!qtox::isImageFile("C:/png/readme"));
}

void TestImageFileType::emptyAndEdgeCases()
{
    QVERIFY(!qtox::isImageFile(""));
    QVERIFY(!qtox::isImageFile("."));
    QVERIFY(!qtox::isImageFile("png"));
    // 只有点加扩展名也应识别
    QVERIFY(qtox::isImageFile(".png"));
}

QTEST_GUILESS_MAIN(TestImageFileType)
#include "imagefiletype_test.moc"
