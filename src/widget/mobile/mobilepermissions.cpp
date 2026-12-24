/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "mobilepermissions.h"
#include "mobilecombopopup.h"
#include <QDebug>
#include <QCoreApplication>
#include <QPermissions>
#include <QMessageBox>
#include <QVariant>
#include <QWidget>
#include <QTimer>
#include <QJniObject>
#include <QPushButton>
namespace MobilePermissions {
bool ensure(QObject* context,bool microphone,bool camera,std::function<void()> retry)
{
    QPermission permission=QMicrophonePermission{};
    QString message=QObject::tr("请在系统设置中允许麦克风权限后重试。");
    if(!microphone || qApp->checkPermission(permission)==Qt::PermissionStatus::Granted){
        if(!camera || qApp->checkPermission(QCameraPermission{})==Qt::PermissionStatus::Granted)return true;
        permission=QCameraPermission{};message=QObject::tr("请在系统设置中允许摄像头权限后重试。");
    }
    if(context->property("qtoxMobilePermissionPending").toBool())return false;
    context->setProperty("qtoxMobilePermissionPending",true);
    QTimer::singleShot(0,context,[context,permission,retry=std::move(retry),message]{
    qApp->requestPermission(permission,context,[context,retry,message](const QPermission& result){
        context->setProperty("qtoxMobilePermissionPending",false);
        if(result.status()==Qt::PermissionStatus::Granted)retry();
        else QTimer::singleShot(0,context,[context,message]{
            qWarning()<<"[MobilePermission] denied"<<message;
            auto* anchor=qobject_cast<QWidget*>(context);if(!anchor)return;
            MobileComboPopup::openActions(anchor,{QObject::tr("打开权限设置"),QObject::tr("取消")},[](int row){if(row!=0)return;
                QNativeInterface::QAndroidApplication::runOnAndroidMainThread([]{const QJniObject activity{QNativeInterface::QAndroidApplication::context()};QJniObject::callStaticMethod<void>("io/github/qtox/android/MobilePlatform","openAppSettings","(Landroid/content/Context;)V",activity.object());});
            });
        });
    });
    });
    return false;
}
}
