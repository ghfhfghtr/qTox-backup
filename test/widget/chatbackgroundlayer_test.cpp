/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/widget/tool/chatbackgroundlayer.h"
#include <QTest>
#include <QSplitter>
#include <QVBoxLayout>
#include <QImage>

class TestChatBackgroundLayer : public QObject
{
    Q_OBJECT
private slots:
    void backgroundFillsHandleAndMarginsWithoutAddingPanels();
    void switchingClearingAndDestroyingRemoveOldGutter();
};

void TestChatBackgroundLayer::backgroundFillsHandleAndMarginsWithoutAddingPanels()
{
    QSplitter splitter;
    splitter.setHandleWidth(6);
    splitter.setChildrenCollapsible(false);
    splitter.resize(640, 400);
    splitter.addWidget(new QWidget);
    auto* pane = new QWidget;
    pane->setMinimumWidth(200);
    splitter.addWidget(pane);
    auto* layout = new QVBoxLayout(pane);
    layout->setContentsMargins(4, 0, 0, 0);
    auto* header = new QWidget(pane);
    header->setFixedHeight(40);
    auto* chat = new QWidget(pane);
    layout->addWidget(header);
    layout->addWidget(chat, 1);
    splitter.setSizes({200, 440});
    ChatBackgroundLayer background(chat);
    const QColor color(23, 137, 201);
    QPixmap image(120, 80);
    image.fill(color);
    background.setPixmap(image);
    splitter.show();
    QCoreApplication::processEvents();
    auto* gap = splitter.handle(1);
    QVERIFY(gap);
    QCOMPARE(splitter.count(), 2);
    QCOMPARE(splitter.handleWidth(), 6);
    const auto canvas = background.globalCanvasRect();
    QCOMPARE(canvas.left(), gap->mapToGlobal(QPoint()).x());
    const int y = splitter.mapFromGlobal(chat->mapToGlobal(QPoint(0, 20))).y();
    const QImage rendered = splitter.grab().toImage();
    const qreal ratio = rendered.devicePixelRatio();
    const auto sample = [&](int x) { return rendered.pixelColor(qRound(x * ratio), qRound(y * ratio)); };
    QCOMPARE(sample(gap->x() + gap->width() / 2), color);
    QCOMPARE(sample(pane->x() + 1), color); // 容器 4 像素左边距也必须覆盖。
    QCOMPARE(sample(splitter.mapFromGlobal(chat->mapToGlobal(QPoint(2, 0))).x()), color);
    splitter.resize(740, 480);
    QCoreApplication::processEvents();
    QCOMPARE(splitter.count(), 2);
    QCOMPARE(background.globalCanvasRect().right(), chat->mapToGlobal(QPoint(chat->width() - 1, 0)).x());
}

void TestChatBackgroundLayer::switchingClearingAndDestroyingRemoveOldGutter()
{
    QSplitter splitter;
    splitter.addWidget(new QWidget);
    auto* pane = new QWidget;
    splitter.addWidget(pane);
    auto* layout = new QVBoxLayout(pane);
    auto* chat = new QWidget(pane);
    layout->addWidget(chat);
    auto* background = new ChatBackgroundLayer(chat);
    QPixmap image(32, 32);
    image.fill(Qt::blue);
    background->setPixmap(image);
    splitter.resize(500, 300);
    splitter.show();
    QCoreApplication::processEvents();
    auto* gap = splitter.handle(1);
    auto* surface = gap->findChild<QWidget*>(QStringLiteral("chatBackgroundGutter"));
    QVERIFY(surface);
    QVERIFY(surface->isVisible());
    QVERIFY(surface->testAttribute(Qt::WA_TransparentForMouseEvents));
    chat->hide();
    QVERIFY(!surface->isVisible());
    chat->show();
    QCoreApplication::processEvents();
    QVERIFY(surface->isVisible());
    background->setPixmap({});
    QVERIFY(!surface->isVisible());
    background->setPixmap(image);
    QVERIFY(surface->isVisible());
    delete chat;
    QVERIFY(!gap->findChild<QWidget*>(QStringLiteral("chatBackgroundGutter")));
    QCOMPARE(splitter.count(), 2);
}

QTEST_MAIN(TestChatBackgroundLayer)
#include "chatbackgroundlayer_test.moc"
