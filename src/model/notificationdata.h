/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2020 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QPixmap>
#include <QString>

class QObject;

struct NotificationData
{
    QString title;
    QString message;
    QString category;
    QPixmap pixmap;

    // 【点击通知打开聊天】点击该条桌面通知时应打开的聊天对象
    // （好友/群聊对应的聊天列表控件；为空表示只提示、不可跳转）。
    QObject* target = nullptr;
};
