/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QCoreApplication>
#include <QJniObject>
#include <QColor>
namespace MobileSystemBars {
inline void apply(const QColor& background){
 const QRgb value=background.rgba();const bool light=background.lightnessF()>.55;
 QNativeInterface::QAndroidApplication::runOnAndroidMainThread([value,light]{
  const QJniObject context{QNativeInterface::QAndroidApplication::context()};
  QJniObject::callStaticMethod<void>("io/github/qtox/android/MobilePlatform","applySystemBars","(Landroid/content/Context;IZ)V",context.object(),static_cast<jint>(value),static_cast<jboolean>(light));
 });
}
}
