/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/widget/maskablepixmapwidget.h"
#include "src/widget/style.h"

#include <QPainter>
#include <QTest>
#include <QVBoxLayout>

class TestMaskablePixmapWidget : public QObject
{
    Q_OBJECT
private slots:
    void hiddenResizeRebuildsCanvas();
    void rectangularSlotKeepsAvatarSquare();
    void scaledWrapperKeepsAvatarCentered();
};

void TestMaskablePixmapWidget::hiddenResizeRebuildsCanvas()
{
    MaskablePixmapWidget avatar(nullptr, QSize(48, 48), ":/img/avatar_mask.svg");
    QPixmap source(120, 80);
    source.fill(Qt::red);
    avatar.setPixmap(source);
    // 未显示时 Qt 可以推迟 resize 事件，读取与绘制仍必须使用当前尺寸。
    for (const int side : {144, 41, 96, 48}) {
        avatar.setFixedSize(side, side);
        const QPixmap rendered = avatar.getPixmap();
        const qreal dpr = rendered.devicePixelRatio();
        QCOMPARE(rendered.size(), QSize(qRound(side * dpr), qRound(side * dpr)));
        const QImage image = rendered.toImage();
        QCOMPARE(image.pixelColor(image.width() / 2, image.height() / 2), QColor(Qt::red));
        QCOMPARE(image.pixelColor(0, 0).alpha(), 0);
    }
}

void TestMaskablePixmapWidget::rectangularSlotKeepsAvatarSquare()
{
    MaskablePixmapWidget avatar(nullptr, QSize(48, 48), ":/img/avatar_mask.svg");
    QPixmap source(160, 80);
    source.fill(Qt::blue);
    QPainter painter(&source);
    painter.fillRect(QRect(40, 0, 80, 80), Qt::red);
    painter.end();
    avatar.setPixmap(source);
    avatar.setFixedSize(120, 80);
    const QPixmap rendered = avatar.getPixmap();
    const QImage image = rendered.toImage();
    const qreal dpr = rendered.devicePixelRatio();
    // 中心裁剪应去掉两侧蓝边，长方形控件两侧保留透明区，圆形不拉成椭圆。
    QCOMPARE(image.pixelColor(qRound(5 * dpr), qRound(40 * dpr)).alpha(), 0);
    QCOMPARE(image.pixelColor(qRound(115 * dpr), qRound(40 * dpr)).alpha(), 0);
    QCOMPARE(image.pixelColor(qRound(25 * dpr), qRound(40 * dpr)), QColor(Qt::red));
    QCOMPARE(image.pixelColor(qRound(60 * dpr), qRound(40 * dpr)), QColor(Qt::red));
}

void TestMaskablePixmapWidget::scaledWrapperKeepsAvatarCentered()
{
    Style style;
    const int previous = Style::getUiScale();
    QWidget page;
    auto* wrapper = new QWidget(&page);
    wrapper->setFixedSize(94, 94);
    auto* layout = new QVBoxLayout(wrapper);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* avatar = new MaskablePixmapWidget(wrapper, QSize(88, 88));
    layout->addWidget(avatar, 0, Qt::AlignCenter);
    for (const int level : {1, 9, 0, 4, 1}) {
        style.setUiScale(level);
        Style::scaleUiTree(&page);
        layout->invalidate();
        layout->activate();
        QVERIFY(qAbs(avatar->geometry().center().x() - wrapper->rect().center().x()) <= 1);
        QVERIFY(qAbs(avatar->geometry().center().y() - wrapper->rect().center().y()) <= 1);
        QCOMPARE(avatar->width(), avatar->height());
    }
    style.setUiScale(previous);
}

QTEST_MAIN(TestMaskablePixmapWidget)
#include "maskablepixmapwidget_test.moc"
