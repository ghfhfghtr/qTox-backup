/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "mobilepopupsurface.h"
#include "mobilescroll.h"
#include <QGridLayout>
#include <QVBoxLayout>
#include <QPushButton>
#include <QMouseEvent>
#include <QGuiApplication>
#include <QInputMethod>
#include <functional>
#include <QPointer>
#include <QTimer>
class MobileEmojiPicker final:public QWidget {
public:
 static void open(QWidget* anchor,const QPalette& colors,std::function<void(const QString&)> insert){
  if(auto* old=anchor->window()->findChild<QWidget*>(QStringLiteral("mobileComboOverlay"),Qt::FindDirectChildrenOnly)){old->hide();old->deleteLater();}
  auto* view=new MobileEmojiPicker(anchor,colors,std::move(insert));view->show();view->raise();
 }
protected:
 bool eventFilter(QObject* object,QEvent* event)override{
  if(event->type()==QEvent::Move||event->type()==QEvent::Resize||event->type()==QEvent::LayoutRequest){if(!relayoutPending){relayoutPending=true;QTimer::singleShot(0,this,[this]{relayoutPending=false;placePanel();});}}
  return QWidget::eventFilter(object,event);
 }
 void mousePressEvent(QMouseEvent* e)override{if(!panel->geometry().contains(e->position().toPoint())){hide();deleteLater();}e->accept();}
private:
 MobileEmojiPicker(QWidget* anchor,const QPalette& colors,std::function<void(const QString&)> insert):QWidget(anchor->window()){
  setFocusPolicy(Qt::NoFocus);setObjectName(QStringLiteral("mobileComboOverlay"));setProperty("qtoxMobileSurface",true);setAttribute(Qt::WA_NoSystemBackground);setGeometry(parentWidget()->rect());
  anchorWidget=anchor;panel=new MobilePopupSurface(this);panel->themeColors=colors;
  for(QWidget* item=anchor;item;item=item->parentWidget())item->installEventFilter(this);
  connect(QGuiApplication::inputMethod(),&QInputMethod::keyboardRectangleChanged,this,[this]{QTimer::singleShot(0,this,[this]{placePanel();});});
  placePanel();
  auto* outer=new QVBoxLayout(panel);outer->setContentsMargins(8,8,8,8);
  auto* close=new QPushButton(tr("收起"),panel);close->setFocusPolicy(Qt::NoFocus);close->setFixedHeight(36);outer->addWidget(close,0,Qt::AlignRight);connect(close,&QPushButton::clicked,this,[this]{hide();deleteLater();});
  auto* scroll=new QScrollArea(panel);scroll->setFocusPolicy(Qt::NoFocus);scroll->viewport()->setFocusPolicy(Qt::NoFocus);auto* content=new QWidget;auto* grid=new QGridLayout(content);grid->setContentsMargins(0,0,0,0);grid->setSpacing(2);
  const auto emojis=QStringLiteral("😀 😃 😄 😁 😆 😅 😂 🙂 🙃 😉 😊 😍 🥰 😘 😋 😎 🤔 😴 😭 😡 😱 🤗 🙏 👍 👎 👏 💪 👋 👌 ✌️ ❤️ 💔 💕 🎉 🎁 🎂 ☕ 🍺 🌹 🌻 🌞 🌙 ⭐ 🔥 ✅ ❌ 💯 🐱 🐶 🐼 🦊 🍎 🍉 🍓 🍕 🚗 ✈️ 🏠 📞 🎵 📷 💡 🕒 🌈").split(' ');
  int i=0;for(const auto& emoji:emojis){auto* b=new QPushButton(emoji,content);b->setFocusPolicy(Qt::NoFocus);b->setFixedHeight(42);b->setMinimumWidth(0);b->setStyleSheet(QStringLiteral("QPushButton{padding:0;border:0;background:transparent;font-size:25px;min-height:0;color:%1;}").arg(colors.color(QPalette::Text).name()));grid->addWidget(b,i/6,i%6);connect(b,&QPushButton::clicked,this,[insert,emoji]{insert(emoji);});++i;}
  scroll->setWidget(content);scroll->setFrameShape(QFrame::NoFrame);scroll->setStyleSheet(QStringLiteral("QScrollArea,QScrollArea>QWidget>QWidget{background:transparent;border:0;}"));MobileScroll::adapt(scroll);outer->addWidget(scroll,1);
  close->setStyleSheet(QStringLiteral("QPushButton{padding:0 12px;border:0;border-radius:18px;background:%1;color:%2;min-height:0;}").arg(colors.color(QPalette::Base).name(),colors.color(QPalette::Text).name()));
 }
 void placePanel(){
  if(!anchorWidget||!parentWidget())return;
  const auto bounds=parentWidget()->rect();if(geometry()!=bounds)setGeometry(bounds);
  const int height=qMin(280,bounds.height()/2);
  const int bottom=anchorWidget->mapTo(parentWidget(),QPoint()).y();
  const QRect target(6,qMax(0,bottom-height),qMax(0,bounds.width()-12),height);
  if(panel->geometry()!=target)panel->setGeometry(target);
 }
 QPointer<QWidget> anchorWidget;bool relayoutPending=false;
 MobilePopupSurface* panel;
};
