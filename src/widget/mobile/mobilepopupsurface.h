/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QWidget>
#include <QPainter>
class MobilePopupSurface : public QWidget {
public:
 using QWidget::QWidget;QPalette themeColors;
protected:
 void paintEvent(QPaintEvent*)override{QPainter p(this);p.setRenderHint(QPainter::Antialiasing);p.setPen(QPen(themeColors.color(QPalette::Mid),1));p.setBrush(themeColors.color(QPalette::Base));p.drawRoundedRect(QRectF(rect()).adjusted(.5,.5,-.5,-.5),14,14);}
};
