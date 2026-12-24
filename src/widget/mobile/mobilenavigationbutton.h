/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "mobilepaintedbutton.h"
#include <QPainter>
#include <QPainterPath>
class MobileIconButton final : public MobilePaintedButton {
public:
 enum Symbol {Back,Microphone,Keyboard,Search,Close};Symbol symbol=Back;QColor foreground;
 void setVoiceAvailability(bool online, const QColor& accent){foreground=online?accent:QColor(QStringLiteral("#888888"));update();}
 explicit MobileIconButton(QWidget* parent=nullptr):MobilePaintedButton(parent){setFixedSize(44,44);setFocusPolicy(Qt::NoFocus);setProperty("qtoxMobileSurface",true);setProperty("qtoxManagedGeometryStyle",true);setAccessibleName(tr("返回"));}
protected:
 void paintEvent(QPaintEvent*) override {
  QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
  if(isDown()){p.setPen(Qt::NoPen);p.setBrush(palette().color(QPalette::Base));p.drawEllipse(rect().adjusted(2,2,-2,-2));}
  p.setPen(QPen(foreground.isValid()?foreground:palette().color(QPalette::Text),2.2,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));p.setBrush(Qt::NoBrush);p.translate(QRectF(rect()).center());
  if(symbol==Back){QPainterPath path;path.moveTo(4,-8);path.lineTo(-4,0);path.lineTo(4,8);p.drawPath(path);}
  else if(symbol==Microphone){p.drawRoundedRect(QRectF(-3,-10,6,13),3,3);QPainterPath path;path.moveTo(-7,-1);path.cubicTo(-7,9,7,9,7,-1);p.drawPath(path);p.drawLine(QPointF(0,7),QPointF(0,11));p.drawLine(QPointF(-4,11),QPointF(4,11));}
  else if(symbol==Search){p.drawEllipse(QPointF(-2,-2),7,7);p.drawLine(QPointF(3,3),QPointF(10,10));}
  else if(symbol==Close){p.drawLine(QPointF(-7,-7),QPointF(7,7));p.drawLine(QPointF(-7,7),QPointF(7,-7));}
  else {p.drawRoundedRect(QRectF(-11,-7,22,14),2,2);for(int y=-3;y<=1;y+=4)for(int x=-7;x<=7;x+=4)p.drawPoint(QPointF(x,y));p.drawLine(QPointF(-4,4),QPointF(4,4));}
 }
};
using MobileNavigationButton=MobileIconButton;
