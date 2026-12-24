/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#ifdef Q_OS_ANDROID
#include <QCoreApplication>
#include <QJniObject>
#include <QFuture>
#include <QVariant>
namespace MobileInstaller {
inline bool canInstall() {
    const QJniObject context{QNativeInterface::QAndroidApplication::context()};
    return QJniObject::callStaticMethod<jboolean>("io/github/qtox/android/MobilePlatform","canInstall","(Landroid/content/Context;)Z",context.object());
}
inline QString start(const QString& path) {
    auto future=QNativeInterface::QAndroidApplication::runOnAndroidMainThread([path]()->QVariant{
        const QJniObject context{QNativeInterface::QAndroidApplication::context()};
        const auto file=QJniObject::fromString(path);
        return QJniObject::callStaticObjectMethod("io/github/qtox/android/MobilePlatform","install","(Landroid/content/Context;Ljava/lang/String;)Ljava/lang/String;",context.object(),file.object()).toString();
    });
    return future.result().toString();
}
inline void cleanup() {
    const QJniObject context{QNativeInterface::QAndroidApplication::context()};
    QJniObject::callStaticMethod<void>("io/github/qtox/android/MobilePlatform","cleanup","(Landroid/content/Context;)V",context.object());
}
}
#endif
