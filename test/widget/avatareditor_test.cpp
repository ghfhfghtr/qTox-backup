/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/widget/avatareditor.h"
#include <QImage>
#include <QPixmap>
#include <QtTest/QtTest>

class AvatarEditorTest : public QObject {
    Q_OBJECT
private slots:
    void cropRetainsHighResolution();
};

void AvatarEditorTest::cropRetainsHighResolution()
{
    QPixmap source(800, 800);
    source.fill(Qt::red);
    AvatarEditorDialog editor(nullptr, source, 512);
    const QImage image = editor.getCroppedPixmap().toImage();
    QCOMPARE(image.size(), QSize(512, 512));
    QCOMPARE(image.pixelColor(256, 256), QColor(Qt::red));
    QCOMPARE(image.pixelColor(0, 0).alpha(), 0);
    AvatarEditorDialog groupEditor(nullptr, source);
    QCOMPARE(groupEditor.getCroppedPixmap().size(), QSize(256, 256));
}
QTEST_MAIN(AvatarEditorTest)
#include "avatareditor_test.moc"
