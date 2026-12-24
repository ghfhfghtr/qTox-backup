/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#ifdef Q_OS_ANDROID
#include <QApplication>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QInputMethod>
#include <QJniObject>
#include <QTimer>
#include <QWidget>

// Let Android finish hiding the keyboard before starting another activity.
// Starting the picker during an input-context callback can deadlock Qt's
// Android surface restoration.
namespace MobileDocumentLocation {
inline void open(const QString& address)
{
    if (auto* focus = QApplication::focusWidget()) focus->clearFocus();
    if (auto* input = QGuiApplication::inputMethod()) input->hide();
    QTimer::singleShot(350, QCoreApplication::instance(), [address] {
        QNativeInterface::QAndroidApplication::runOnAndroidMainThread([address] {
            const QJniObject context{QNativeInterface::QAndroidApplication::context()};
            if (!context.isValid()) return;
            const QJniObject value = QJniObject::fromString(address);
            QJniObject::callStaticMethod<void>("io/github/qtox/android/MobilePlatform", "openDocumentFolder",
                "(Landroid/content/Context;Ljava/lang/String;)V", context.object(), value.object<jstring>());
        });
    });
}
}
#endif
