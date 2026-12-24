/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QPushButton>
#include <QMouseEvent>
#include <QElapsedTimer>
#include <functional>
class MobileHoldButton final : public QPushButton {
public:
 explicit MobileHoldButton(QWidget* parent=nullptr):QPushButton(tr("按住说话"),parent){setMinimumHeight(44);setMinimumWidth(0);setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Expanding);setFocusPolicy(Qt::NoFocus);setProperty("qtoxMobileSurface",true);}
 std::function<void()> begin;std::function<void(bool)> finish;
 bool holding()const{return held;}
 void cancel(){if(!held)return;held=false;setDown(false);setText(tr("按住说话"));if(finish)finish(false);}
protected:
 void mousePressEvent(QMouseEvent* e)override{if(e->button()!=Qt::LeftButton)return;held=true;cancelled=false;origin=e->position();timer.start();setDown(true);setText(tr("松开发送，上滑取消"));if(begin)begin();e->accept();}
 void mouseMoveEvent(QMouseEvent* e)override{if(!held)return;cancelled=e->position().y()<origin.y()-50;setText(cancelled?tr("松开取消"):tr("松开发送，上滑取消"));e->accept();}
 void mouseReleaseEvent(QMouseEvent* e)override{if(!held)return;const bool send=!cancelled&&timer.elapsed()>=400&&e->position().y()>=origin.y()-50;held=false;setDown(false);setText(tr("按住说话"));if(finish)finish(send);e->accept();}
 void hideEvent(QHideEvent* e)override{cancel();QPushButton::hideEvent(e);}
private:
 bool held=false,cancelled=false;QPointF origin;QElapsedTimer timer;
};
