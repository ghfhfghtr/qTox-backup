/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "src/widget/style.h"

#include <QObject>
#include <QTimer>
#include <QTime>

class Settings;

/**
 * @brief 深色/浅色主题自动切换器。
 *
 * 跟随系统配色（QStyleHints::colorScheme）或按自定义时段（HH:mm）切换主题。
 * 定期轮询并在设置变更时立即重新评估。
 */
class AutoThemeSwitcher : public QObject
{
    Q_OBJECT
public:
    AutoThemeSwitcher(Settings& settings, Style& style, QObject* parent = nullptr);

private slots:
    void checkTheme();

private:
    Style::MainTheme desiredTheme() const;
    static bool parseTime(const QString& text, QTime& out);

    Settings& settings;
    Style& style;
    QTimer timer;
    bool lastWasDark = false;
    bool initialized = false;
};
