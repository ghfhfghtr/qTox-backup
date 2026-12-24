/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "mobilepaintedbutton.h"
#include <QPainter>
#include <QPainterPath>
class MobileAccountButton final:public MobilePaintedButton {
public:
 explicit MobileAccountButton(QWidget* parent=nullptr):MobilePaintedButton(parent){setFixedSize(44,44);setFocusPolicy(Qt::NoFocus);setProperty("qtoxMobileSurface",true);setProperty("qtoxManagedGeometryStyle",true);setAccessibleName(tr("个人中心"));}
 QPixmap avatar;QColor statusColor,background;
protected:
 void paintEvent(QPaintEvent*)override{
  QPainter p(this);p.setRenderHint(QPainter::Antialiasing);p.setRenderHint(QPainter::SmoothPixmapTransform);
  if(property("statusOnly").toBool()){p.setPen(Qt::NoPen);p.setBrush(statusColor);p.drawEllipse(QPointF(18,22),7,7);p.setPen(QPen(palette().color(QPalette::Text),1.8));p.drawLine(QPointF(31,20),QPointF(35,24));p.drawLine(QPointF(35,24),QPointF(39,20));return;}
  const QRectF box(4,4,36,36);QPainterPath clip;clip.addEllipse(box);p.save();p.setClipPath(clip);
  if(!avatar.isNull()){QSize size=avatar.size();size.scale(box.size().toSize(),Qt::KeepAspectRatioByExpanding);QRectF target(QPointF(box.center().x()-size.width()/2.,box.center().y()-size.height()/2.),size);p.drawPixmap(target,avatar,QRectF(avatar.rect()));}
  p.restore();p.setPen(QPen(background,2));p.setBrush(statusColor);p.drawEllipse(QPointF(35,35),5,5);
 }
};
