/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QObject>
#include <QPointer>
#include <QTimer>
class QAbstractScrollArea;
class QScrollBar;
class QGraphicsOpacityEffect;

// 仅隐藏滚动条的绘制，不改变视口宽度和滚动范围。
class HoverScrollBar final : public QObject
{
public:
    static void apply(QAbstractScrollArea* area);
protected:
    bool eventFilter(QObject*, QEvent*) override;
private:
    explicit HoverScrollBar(QAbstractScrollArea* area);
    void reveal();
    void checkPointer();
    void hideIfIdle();
    QPointer<QAbstractScrollArea> area;
    QPointer<QScrollBar> bar;
    QPointer<QGraphicsOpacityEffect> opacity;
    QTimer pointerTimer;
    QTimer hideTimer;
    bool pointerNear = false;
};
