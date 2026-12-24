/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#include "src/widget/annotationgeom.h"

#include <QPoint>
#include <QVector>
#include <QtTest/QtTest>

class TestAnnotationGeom : public QObject
{
    Q_OBJECT
private slots:
    void polyAnchorHit();
    void polyAnchorMiss();
    void polyAnchorNearest();
    void polySegmentHit();
    void polySegmentMiss();
    void polySegmentTooFewPoints();
    void lineSegmentMiddleHit();
    void lineSegmentEndpointExcluded();
    void lineSegmentOutsideExcluded();
    void lineSegmentFarExcluded();
    void lineSegmentDegenerate();
    void convertLine();
    void bezierEndpoints();
    void bezierStraightLine();
    void bezierMidpoint();
    void mirror();
};

void TestAnnotationGeom::polyAnchorHit()
{
    QVector<QPoint> pts{{0, 0}, {100, 0}, {100, 100}};
    // 半径 5 -> 命中范围 2*r = 10（曼哈顿距离）
    QCOMPARE(AnnotationGeom::polyAnchorHitTest(pts, QPoint(103, 2), 5), 1);
}

void TestAnnotationGeom::polyAnchorMiss()
{
    QVector<QPoint> pts{{0, 0}, {100, 0}};
    QCOMPARE(AnnotationGeom::polyAnchorHitTest(pts, QPoint(50, 50), 5), -1);
}

void TestAnnotationGeom::polyAnchorNearest()
{
    // 两个锚点都在范围内时应取更近的
    QVector<QPoint> pts{{0, 0}, {8, 0}};
    QCOMPARE(AnnotationGeom::polyAnchorHitTest(pts, QPoint(6, 0), 5), 1);
    QCOMPARE(AnnotationGeom::polyAnchorHitTest(pts, QPoint(2, 0), 5), 0);
}

void TestAnnotationGeom::polySegmentHit()
{
    QVector<QPoint> pts{{0, 0}, {100, 0}, {100, 100}};
    // 落在第一段（下标 0）中点附近
    QCOMPARE(AnnotationGeom::polySegmentHitTest(pts, QPoint(50, 2), 6.0), 0);
    // 落在第二段（下标 1）附近
    QCOMPARE(AnnotationGeom::polySegmentHitTest(pts, QPoint(98, 50), 6.0), 1);
}

void TestAnnotationGeom::polySegmentMiss()
{
    QVector<QPoint> pts{{0, 0}, {100, 0}};
    QCOMPARE(AnnotationGeom::polySegmentHitTest(pts, QPoint(50, 40), 6.0), -1);
}

void TestAnnotationGeom::polySegmentTooFewPoints()
{
    QVector<QPoint> one{{0, 0}};
    QCOMPARE(AnnotationGeom::polySegmentHitTest(one, QPoint(0, 0), 6.0), -1);
    QVector<QPoint> none;
    QCOMPARE(AnnotationGeom::polySegmentHitTest(none, QPoint(0, 0), 6.0), -1);
}

void TestAnnotationGeom::lineSegmentMiddleHit()
{
    QVERIFY(AnnotationGeom::lineSegmentHit(QPoint(0, 0), QPoint(100, 0), QPoint(50, 2), 6.0, 5));
}

void TestAnnotationGeom::lineSegmentEndpointExcluded()
{
    // 靠近端点不算中段（避免与端点锚点拖动冲突）
    QVERIFY(!AnnotationGeom::lineSegmentHit(QPoint(0, 0), QPoint(100, 0), QPoint(2, 0), 6.0, 5));
    QVERIFY(!AnnotationGeom::lineSegmentHit(QPoint(0, 0), QPoint(100, 0), QPoint(98, 0), 6.0, 5));
}

void TestAnnotationGeom::lineSegmentOutsideExcluded()
{
    // 投影落在线段延长线外
    QVERIFY(!AnnotationGeom::lineSegmentHit(QPoint(0, 0), QPoint(100, 0), QPoint(-10, 0), 6.0, 5));
    QVERIFY(!AnnotationGeom::lineSegmentHit(QPoint(0, 0), QPoint(100, 0), QPoint(150, 0), 6.0, 5));
}

void TestAnnotationGeom::lineSegmentFarExcluded()
{
    // 离线段太远
    QVERIFY(!AnnotationGeom::lineSegmentHit(QPoint(0, 0), QPoint(100, 0), QPoint(50, 40), 6.0, 5));
}

void TestAnnotationGeom::lineSegmentDegenerate()
{
    // 起终点重合的退化线段
    QVERIFY(!AnnotationGeom::lineSegmentHit(QPoint(10, 10), QPoint(10, 10), QPoint(10, 10), 6.0, 5));
}

void TestAnnotationGeom::convertLine()
{
    QVector<QPoint> r = AnnotationGeom::convertLineToPolyline(QPoint(0, 0), QPoint(100, 0),
                                                              QPoint(50, 30));
    QCOMPARE(r.size(), 3);
    QCOMPARE(r[0], QPoint(0, 0));
    QCOMPARE(r[1], QPoint(50, 30));
    QCOMPARE(r[2], QPoint(100, 0));
}

void TestAnnotationGeom::bezierEndpoints()
{
    QPoint p0(0, 0), c0(10, 50), c1(90, 50), p1(100, 0);
    QCOMPARE(AnnotationGeom::cubicBezierPoint(p0, c0, c1, p1, 0.0), p0);
    QCOMPARE(AnnotationGeom::cubicBezierPoint(p0, c0, c1, p1, 1.0), p1);
}

void TestAnnotationGeom::bezierStraightLine()
{
    // 手柄落在锚点上（尖角）时贝塞尔退化为直线，t=0.5 应为中点
    QPoint p0(0, 0), p1(100, 0);
    QPoint mid = AnnotationGeom::cubicBezierPoint(p0, p0, p1, p1, 0.5);
    QCOMPARE(mid, QPoint(50, 0));
}

void TestAnnotationGeom::bezierMidpoint()
{
    // 对称抛物线状曲线，t=0.5 处应在两端点上方
    QPoint p0(0, 0), c0(0, 100), c1(100, 100), p1(100, 0);
    QPoint mid = AnnotationGeom::cubicBezierPoint(p0, c0, c1, p1, 0.5);
    QCOMPARE(mid.x(), 50);
    QVERIFY(mid.y() > 0); // 向下（屏幕坐标 y 向下）鼓出
}

void TestAnnotationGeom::mirror()
{
    QCOMPARE(AnnotationGeom::mirrorHandle(QPoint(50, 50), QPoint(60, 40)), QPoint(40, 60));
    // 手柄=锚点时镜像仍是锚点
    QCOMPARE(AnnotationGeom::mirrorHandle(QPoint(10, 10), QPoint(10, 10)), QPoint(10, 10));
}

QTEST_GUILESS_MAIN(TestAnnotationGeom)
#include "annotationgeom_test.moc"
