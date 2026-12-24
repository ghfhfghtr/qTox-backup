/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QWidget>
#include <QEvent>
#include <QGuiApplication>
#include <QInputMethod>
#include <QLayout>
#include <QTimer>
#include <QPointer>
#ifdef Q_OS_ANDROID
#include <QJniObject>
#include <QJniEnvironment>
#include <QCoreApplication>
#endif
class MobileKeyboardAvoidance final : public QObject {
public:
 explicit MobileKeyboardAvoidance(QWidget* surface):QObject(surface),root(surface){
  surface->installEventFilter(this);
#ifdef Q_OS_ANDROID
  surfaces.append(surface);
  static const bool registered=[] {
   const JNINativeMethod method{const_cast<char*>("keyboardInsetChanged"),const_cast<char*>("(I)V"),reinterpret_cast<void*>(&MobileKeyboardAvoidance::keyboardInsetChanged)};
   QJniEnvironment env;return env.registerNativeMethods("io/github/qtox/android/MobilePlatform",&method,1);
  }();
  if(registered)QNativeInterface::QAndroidApplication::runOnAndroidMainThread([]{
   const auto context=QNativeInterface::QAndroidApplication::context();
   QJniObject::callStaticMethod<void>("io/github/qtox/android/MobilePlatform","installKeyboardAvoidance","(Landroid/content/Context;)V",context);
  });
#else
  auto* input=QGuiApplication::inputMethod();
  connect(input,&QInputMethod::keyboardRectangleChanged,this,[this]{schedule();});
  connect(input,&QInputMethod::visibleChanged,this,[this]{schedule();});
#endif
 }
 static int overlap(int bottom,const QRectF& keyboard,bool visible){return visible&&!keyboard.isEmpty()?qMax(0,bottom-qRound(keyboard.top())):0;}
protected:
 bool eventFilter(QObject* o,QEvent* e) override {if(e->type()==QEvent::Resize||e->type()==QEvent::Show)schedule();return QObject::eventFilter(o,e);}
private:
#ifdef Q_OS_ANDROID
 inline static QList<QPointer<QWidget>> surfaces;
 inline static int keyboardPixels=0;
 static void keyboardInsetChanged(JNIEnv*,jclass,jint inset){
  QMetaObject::invokeMethod(QCoreApplication::instance(),[inset]{
   keyboardPixels=qMax(0,int(inset));
   for(auto it=surfaces.begin();it!=surfaces.end();){if(!*it){it=surfaces.erase(it);continue;}apply(*it);++it;}
  },Qt::QueuedConnection);
 }
 static void apply(QWidget* surface){
  if(!surface||!surface->layout())return;
  auto margins=surface->layout()->contentsMargins();
  const int inset=qMin(qMax(0,surface->height()-1),qRound(keyboardPixels/surface->devicePixelRatioF()));
  if(margins.bottom()!=inset){margins.setBottom(inset);surface->layout()->setContentsMargins(margins);}
 }
#endif
 void schedule(){if(pending)return;pending=true;QTimer::singleShot(0,this,[this]{pending=false;
#ifdef Q_OS_ANDROID
  apply(root);
#else
  auto* layout=root->layout();if(!layout)return;auto* input=QGuiApplication::inputMethod();const int bottom=root->mapTo(root->window(),QPoint(0,root->height())).y();
  const int inset=qMin(root->height()/2,overlap(bottom,input->keyboardRectangle(),input->isVisible()));
  auto margins=layout->contentsMargins();if(margins.bottom()!=inset){margins.setBottom(inset);layout->setContentsMargins(margins);}
#endif
 });}
 QWidget* root;bool pending=false;
};
