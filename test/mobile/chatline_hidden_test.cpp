/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/chatlog/chatline.h"
#include "src/chatlog/chatlinecontent.h"
#include <QtTest>
#include <QGraphicsScene>

class TestContent final : public ChatLineContent {
public:
    void setWidth(float value) override { width = value; }
    QRectF boundingRect() const override { return QRectF(0, 0, width, 32); }
    void paint(QPainter*, const QStyleOptionGraphicsItem*, QWidget*) override {}
private:
    qreal width = 1;
};

class TestLine final : public ChatLine {
public:
    TestLine() { addColumn(new TestContent, ColumnFormat(1.0, ColumnFormat::VariableSize)); }
};

class HiddenLineTest final : public QObject {
    Q_OBJECT
private slots:
    void hiddenLineTakesNoSpaceAndCanReturn() {
        QGraphicsScene scene;
        TestLine line;
        line.addToScene(&scene);
        line.layout(200, QPointF(0, 10));
        QCOMPARE(line.sceneBoundingRect().height(), qreal(32));
        line.setVisible(false);
        QVERIFY(line.isExplicitlyHidden());
        line.layout(200, QPointF(0, 90));
        QCOMPARE(line.sceneBoundingRect().height(), qreal(0));
        QCOMPARE(line.sceneBoundingRect().top(), qreal(90));
        line.setVisible(true);
        QVERIFY(!line.isExplicitlyHidden());
        line.layout(200, QPointF(0, 90));
        QCOMPARE(line.sceneBoundingRect().height(), qreal(32));
    }
};
QTEST_MAIN(HiddenLineTest)
#include "chatline_hidden_test.moc"
