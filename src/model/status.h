/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include <QPixmap>
#include <QString>

#pragma once

namespace Status {
// Status::Status is weird, but Status is a fitting name for both the namespace and enum class..
enum class Status
{
    Online = 0,
    Away,
    Busy,
    Offline,
    Blocked,
};

QString getIconPath(Status status, bool event = false);
/// 获取任务栏与托盘状态图标路径（支持深色/亮色两套图标切换）
QString getTaskbarIconPath(Status status, bool lightIcon, bool event = false);
QString getTitle(Status status);
QString getAssetSuffix(Status status);
bool isOnline(Status status);
} // namespace Status
