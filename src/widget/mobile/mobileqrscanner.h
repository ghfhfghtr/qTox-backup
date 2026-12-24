/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "mobilepermissions.h"
#include <QCoreApplication>
#include <QJniObject>
#include <QTimer>
#include <QFutureWatcher>
#include <QVariant>
#include <QMessageBox>
#include <functional>
namespace MobileQrScanner {
inline void start(QObject* owner,std::function<void(const QString&)> accepted);
inline void launch(QObject* owner,std::function<void(const QString&)> accepted){
 if(owner->property("mobileQrPending").toBool())return;
 if(!MobilePermissions::ensure(owner,false,true,[owner,accepted]{start(owner,accepted);}))return;
 owner->setProperty("mobileQrPending",true);
 auto* watcher=new QFutureWatcher<QVariant>(owner);
 QObject::connect(watcher,&QFutureWatcher<QVariant>::finished,owner,[owner,watcher,accepted]{
  const bool started=watcher->result().toBool();watcher->deleteLater();
  if(!started){owner->setProperty("mobileQrPending",false);QMessageBox::warning(nullptr,QStringLiteral("扫一扫"),QStringLiteral("无法打开相机"));return;}
  auto* timer=new QTimer(owner);timer->setInterval(160);
  QObject::connect(timer,&QTimer::timeout,owner,[owner,timer,accepted]{
   const QString result=QJniObject::callStaticObjectMethod("io/github/qtox/android/QrScanActivity","takeResult","()Ljava/lang/String;").toString();
   if(result.isEmpty())return;timer->stop();timer->deleteLater();owner->setProperty("mobileQrPending",false);
   if(result.startsWith(QStringLiteral("ok:")))accepted(result.mid(3));
   else if(result.startsWith(QStringLiteral("error:")))QMessageBox::warning(nullptr,QStringLiteral("扫一扫"),result.mid(6));
  });timer->start();
 });
 watcher->setFuture(QNativeInterface::QAndroidApplication::runOnAndroidMainThread([]()->QVariant{
  const QJniObject context{QNativeInterface::QAndroidApplication::context()};return bool(QJniObject::callStaticMethod<jboolean>("io/github/qtox/android/QrScanActivity","start","(Landroid/content/Context;)Z",context.object()));
 }));
}
inline void start(QObject* owner,std::function<void(const QString&)> accepted){
 QTimer::singleShot(0,owner,[owner,accepted]{launch(owner,accepted);});
}
}
