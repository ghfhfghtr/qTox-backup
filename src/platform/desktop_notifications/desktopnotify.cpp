/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#include "desktopnotify.h"

#include "desktopnotifybackend.h"

#include "src/chatlog/textformatter.h"
#include "src/persistence/inotificationsettings.h"
#include "src/persistence/errorlogpath.h"

#include <QApplication>
#include <QDebug>
#include <QPointer>
#include <QSystemTrayIcon>
#include <QTimer>

struct DesktopNotify::Private
{
    INotificationSettings& settings;
    QSystemTrayIcon* icon;
    DesktopNotifyBackend* dbus;
    QPointer<QObject> lastTarget = nullptr;  // 聊天关闭后不保留悬空指针。
    QSystemTrayIcon* notificationIcon = nullptr;
    QTimer* notificationTimer = nullptr;
};

DesktopNotify::DesktopNotify(INotificationSettings& settings, QObject* parent)
    : QObject(parent)
    , d{std::make_unique<Private>(Private{
          settings,
          nullptr,
          new DesktopNotifyBackend(this),
      })}
{
    connect(d->dbus, &DesktopNotifyBackend::messageClicked, this,
            &DesktopNotify::onBackendMessageClicked);
}

DesktopNotify::~DesktopNotify() = default;

void DesktopNotify::setIcon(QSystemTrayIcon* icon)
{
    d->icon = icon;
    // 【点击通知打开聊天】托盘图标是在 setIcon 时才注入的，构造时还是空，
    // 原来连接放在构造函数里等于从未建立 —— 托盘气泡点击因此一直没有反应。
    if (d->icon != nullptr) {
        connect(d->icon, &QSystemTrayIcon::messageClicked, this,
                &DesktopNotify::onBackendMessageClicked, Qt::UniqueConnection);
    }
}

void DesktopNotify::onBackendMessageClicked()
{
    // 点击通知：既通知上层"打开对应聊天"，也照旧触发"通知已激活"的清理。
    emit notificationClicked(d->lastTarget);
    emit notificationClosed();
}

void DesktopNotify::notifyMessage(const NotificationData& notificationData)
{
    if (!(d->settings.getNotify() && d->settings.getDesktopNotify())) {
        qtoxDiagnosticEvent(QStringLiteral("桌面通知"), QStringLiteral("跳过"),
                            QStringLiteral("消息通知开关已关闭"));
        return;
    }

    const QString message = d->settings.getHidePostNullSuffix()
                                ? TextFormatter::processPostNullSuffix(notificationData.message, false)
                                : notificationData.message;

    // Try system-backends first.
    if (d->settings.getNotifySystemBackend()) {
        if (d->dbus->showMessage(notificationData.title, message, notificationData.category,
                                 notificationData.pixmap)) {
            d->lastTarget = notificationData.target;
            return;
        }
    }

    if (!QSystemTrayIcon::supportsMessages()) {
        qWarning() << "System does not support notifications";
        return;
    }

    QSystemTrayIcon* deliveryIcon = d->icon;
#ifdef Q_OS_WIN
    // Windows 气泡需要已注册且可见的托盘图标。关闭常驻托盘或托盘尚未创建时，
    // 使用短时通知图标，不改变用户的常驻托盘设置。
    if (deliveryIcon == nullptr || !deliveryIcon->isVisible()) {
        if (!d->notificationIcon) {
            d->notificationIcon = new QSystemTrayIcon(this);
            d->notificationIcon->setIcon(QApplication::windowIcon());
            if (d->notificationIcon->icon().isNull())
                d->notificationIcon->setIcon(QIcon(QStringLiteral(":/img/icons/qtox.svg")));
            connect(d->notificationIcon, &QSystemTrayIcon::messageClicked,
                    this, &DesktopNotify::onBackendMessageClicked);
            d->notificationTimer = new QTimer(this);
            d->notificationTimer->setSingleShot(true);
            connect(d->notificationTimer, &QTimer::timeout, d->notificationIcon,
                    &QSystemTrayIcon::hide);
        }
        deliveryIcon = d->notificationIcon;
        deliveryIcon->show();
        d->notificationTimer->start(15000);
    }
#endif
    if (deliveryIcon == nullptr) {
        qWarning() << "System tray not yet initialised";
        return;
    }

    // Fallback to QSystemTrayIcon.
    d->lastTarget = notificationData.target;
    const QString safeMessage = d->dbus->supportsBodyMarkup() ? message.toHtmlEscaped() : message;
    if (notificationData.pixmap.isNull())
        deliveryIcon->showMessage(notificationData.title, safeMessage, QSystemTrayIcon::Information);
    else
        deliveryIcon->showMessage(notificationData.title, safeMessage, notificationData.pixmap);
    qtoxDiagnosticEvent(QStringLiteral("桌面通知"), QStringLiteral("已提交系统"),
                        QStringLiteral("托盘已注册=%1，使用通知专用图标=%2")
                            .arg(deliveryIcon->isVisible()).arg(deliveryIcon == d->notificationIcon));
}
