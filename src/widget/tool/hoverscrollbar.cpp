/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "hoverscrollbar.h"
#include "src/widget/style.h"
#include <QAbstractScrollArea>
#include <QCursor>
#include <QEvent>
#include <QGraphicsOpacityEffect>
#include <QScrollBar>

void HoverScrollBar::apply(QAbstractScrollArea* area)
{
    if (area && !area->findChild<QObject*>(QStringLiteral("hoverScrollBar"), Qt::FindDirectChildrenOnly))
        new HoverScrollBar(area);
}

HoverScrollBar::HoverScrollBar(QAbstractScrollArea* target)
    : QObject(target), area(target), bar(target->verticalScrollBar())
{
    setObjectName(QStringLiteral("hoverScrollBar"));
    opacity = new QGraphicsOpacityEffect(bar);
    opacity->setOpacity(0);
    bar->setGraphicsEffect(opacity);
    area->installEventFilter(this);
    area->viewport()->installEventFilter(this);
    bar->installEventFilter(this);
    pointerTimer.setInterval(100);
    hideTimer.setSingleShot(true);
    hideTimer.setInterval(1000);
    connect(&pointerTimer, &QTimer::timeout, this, &HoverScrollBar::checkPointer);
    connect(&hideTimer, &QTimer::timeout, this, &HoverScrollBar::hideIfIdle);
    connect(bar, &QScrollBar::sliderPressed, this, &HoverScrollBar::reveal);
    connect(bar, &QScrollBar::sliderReleased, this, [this] { hideTimer.start(); });
    if (area->isVisible()) pointerTimer.start();
}

void HoverScrollBar::reveal()
{
    if (!bar || !opacity || bar->maximum() <= bar->minimum()) return;
    if (opacity->opacity() != 1) opacity->setOpacity(1);
    hideTimer.start();
}

void HoverScrollBar::checkPointer()
{
    if (!area || !bar || !opacity) return;
    const QPoint point = area->mapFromGlobal(QCursor::pos());
    const int edge = bar->width() + qRound(8 * Style::uiScaleFactor());
    const bool near = area->rect().contains(point)
        && (area->layoutDirection() == Qt::RightToLeft ? point.x() < edge
                                                    : point.x() >= area->width() - edge);
    if (near || bar->isSliderDown()) reveal();
    else if (pointerNear) hideTimer.start();
    pointerNear = near;
}

void HoverScrollBar::hideIfIdle()
{
    if (!bar || !opacity) return;
    if (pointerNear || bar->isSliderDown()) return;
    if (opacity->opacity() != 0) opacity->setOpacity(0);
}

bool HoverScrollBar::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == area && event->type() == QEvent::Show) pointerTimer.start();
    if (watched == area && event->type() == QEvent::Hide) {
        pointerTimer.stop();
        hideTimer.stop();
        pointerNear = false;
        if (opacity) opacity->setOpacity(0);
    }
    if (event->type() == QEvent::Wheel || (watched == bar && event->type() == QEvent::MouseButtonPress))
        reveal();
    return QObject::eventFilter(watched, event);
}
