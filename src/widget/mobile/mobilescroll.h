/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QAbstractScrollArea>
#include <QAbstractItemView>
#include <QScrollArea>
#include <QScroller>
#include <QScrollerProperties>
#include <QLayout>
#include <QEasingCurve>
#include <QPushButton>
namespace MobileScroll {
inline void placeFloatingButton(QWidget* owner, QWidget* viewport, QPushButton* button, int margin)
{
    if (!owner || !viewport || !button) return;
    const QRect viewRect(viewport->mapTo(owner, QPoint()), viewport->size());
    const QRect available = owner->rect().intersected(viewRect);
    const int x = qBound(available.left(), available.right() - button->width() - margin + 1,
                         qMax(available.left(), available.right() - button->width() + 1));
    const int y = qBound(available.top(), available.bottom() - button->height() - margin + 1,
                         qMax(available.top(), available.bottom() - button->height() + 1));
    button->move(x, y);
}
inline void configure(QScroller* scroller, bool allowVerticalOvershoot = false)
{
    auto properties = scroller->scrollerProperties();
    properties.setScrollMetric(QScrollerProperties::ScrollingCurve, QEasingCurve(QEasingCurve::OutCubic));
    properties.setScrollMetric(QScrollerProperties::DecelerationFactor, 0.045);
    properties.setScrollMetric(QScrollerProperties::HorizontalOvershootPolicy, QScrollerProperties::OvershootAlwaysOff);
    properties.setScrollMetric(QScrollerProperties::VerticalOvershootPolicy,
                               allowVerticalOvershoot ? QScrollerProperties::OvershootAlwaysOn : QScrollerProperties::OvershootAlwaysOff);
    scroller->setScrollerProperties(properties);
}
inline void adapt(QObject* object)
{
    auto* area=qobject_cast<QAbstractScrollArea*>(object);
    if (!area || area->property("mobileTouchScrollReady").toBool()) return;
    area->setProperty("mobileTouchScrollReady",true);
    // Touch scrolling must not add a gutter when the keyboard reduces viewport height.
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    area->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    QScroller::grabGesture(area->viewport(),QScroller::TouchGesture);
    configure(QScroller::scroller(area->viewport()));
    if (auto* list=qobject_cast<QAbstractItemView*>(area))
        list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    if (auto* scroll=qobject_cast<QScrollArea*>(area)) {
        scroll->setWidgetResizable(true);
        if (auto* content=scroll->widget())
            if (auto* layout=content->layout()) layout->setSizeConstraint(QLayout::SetMinimumSize);
    }
}
}
