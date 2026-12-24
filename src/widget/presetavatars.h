/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QVector>
#include <QString>

namespace PresetAvatars
{
// 12 个内置预设头像（已注册到 res.qrc）
inline QVector<QString> paths()
{
    return {
        QStringLiteral(":/img/avatars/preset_ocean.svg"),
        QStringLiteral(":/img/avatars/preset_sunset.svg"),
        QStringLiteral(":/img/avatars/preset_forest.svg"),
        QStringLiteral(":/img/avatars/preset_fire.svg"),
        QStringLiteral(":/img/avatars/preset_night.svg"),
        QStringLiteral(":/img/avatars/preset_candy.svg"),
        QStringLiteral(":/img/avatars/preset_rose.svg"),
        QStringLiteral(":/img/avatars/preset_aurora.svg"),
        QStringLiteral(":/img/avatars/preset_cat.svg"),
        QStringLiteral(":/img/avatars/preset_music.svg"),
        QStringLiteral(":/img/avatars/preset_diamond.svg"),
        QStringLiteral(":/img/avatars/preset_space.svg"),
    };
}
} // namespace PresetAvatars
