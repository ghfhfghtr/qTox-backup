/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "status.h"

#include <QDebug>
#include <QObject>
#include <QPixmap>
#include <QString>

#include <cassert>

namespace Status {
QString getTitle(Status status)
{
    switch (status) {
    case Status::Online:
        return QObject::tr("在线", "contact status");
    case Status::Away:
        return QObject::tr("离开", "contact status");
    case Status::Busy:
        return QObject::tr("忙碌", "contact status");
    case Status::Offline:
        return QObject::tr("离线", "contact status");
    case Status::Blocked:
        return QObject::tr("已屏蔽", "contact status");
    }

    assert(false);
    return QStringLiteral("");
}

QString getAssetSuffix(Status status)
{
    switch (status) {
    case Status::Online:
        return "online";
    case Status::Away:
        return "away";
    case Status::Busy:
        return "busy";
    case Status::Offline:
        return "offline";
    case Status::Blocked:
        return "blocked";
    }
    assert(false);
    return QStringLiteral("");
}

QString getIconPath(Status status, bool event)
{
    const QString eventSuffix = event ? QStringLiteral("_notification") : QString();
    const QString statusSuffix = getAssetSuffix(status);
    if (status == Status::Blocked) {
        return ":/img/status/" + statusSuffix + ".svg";
    }
    return ":/img/status/" + statusSuffix + eventSuffix + ".svg";
}

QString getTaskbarIconPath(Status status, bool lightIcon, bool event)
{
    // 默认关闭时使用深色（黑色）图标，开启切换开关后使用亮色（白色）图标
    const QString themeFolder = lightIcon ? QStringLiteral("light") : QStringLiteral("dark");
    const QString eventSuffix = event ? QStringLiteral("_event") : QString();
    return QStringLiteral(":/img/taskbar/") + themeFolder + QStringLiteral("/taskbar_")
         + getAssetSuffix(status) + eventSuffix + QStringLiteral(".svg");
}

bool isOnline(Status status)
{
    return status != Status::Offline && status != Status::Blocked;
}
} // namespace Status
