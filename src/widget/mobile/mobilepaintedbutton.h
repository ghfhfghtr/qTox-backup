/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QPushButton>
#include <QEvent>
class MobilePaintedButton:public QPushButton {
public:
 explicit MobilePaintedButton(QWidget* parent=nullptr):QPushButton(parent){prepare();}
 MobilePaintedButton(const QString& text,QWidget* parent=nullptr):QPushButton(text,parent){prepare();}
protected:
 bool event(QEvent* event)override{const bool result=QPushButton::event(event);if(event->type()==QEvent::StyleChange||event->type()==QEvent::Polish){setAutoFillBackground(false);setAttribute(Qt::WA_StyledBackground,false);}return result;}
private:
 void prepare(){setProperty("qtoxMobileSurface",true);setProperty("qtoxManagedGeometryStyle",true);setAutoFillBackground(false);setAttribute(Qt::WA_StyledBackground,false);}
};
