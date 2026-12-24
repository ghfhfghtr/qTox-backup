/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "autothemeswitcher.h"

#include "src/persistence/settings.h"
#include "src/widget/style.h"

#include <QGuiApplication>
#include <QPalette>
#include <QStyleHints>
#include <QtGlobal>

namespace {

constexpr int POLL_INTERVAL_MS = 30 * 1000;

} // namespace

AutoThemeSwitcher::AutoThemeSwitcher(Settings& settings_, Style& style_, QObject* parent)
    : QObject(parent)
    , settings(settings_)
    , style(style_)
    , timer(this)
{
    timer.setInterval(POLL_INTERVAL_MS);
    connect(&timer, &QTimer::timeout, this, &AutoThemeSwitcher::checkTheme);
    connect(&settings, &Settings::autoThemeSettingsChanged, this, &AutoThemeSwitcher::checkTheme);
    // 【性能修复】构造时不立即 checkTheme()，也不立即启动轮询定时器：
    // 启动阶段 Widget::init() 末尾已调用 doReloadTheme() 应用当前主题，
    // 若这里立即 checkTheme() 会再触发一次 applyTheme()（耗时~1秒），
    // 加上 settings.setThemeColor 保存设置触发 autoThemeSettingsChanged 信号
    // 再连锁触发一次 applyTheme()，启动阶段白白多出2~3秒阻塞。
    // 改为延迟60秒后首次轮询，让启动期 UI 先流畅运行。
    QTimer::singleShot(60 * 1000, this, [this]() {
        checkTheme();
        timer.start();
    });
}

void AutoThemeSwitcher::checkTheme()
{
    if (!settings.getAutoThemeEnabled()) {
        initialized = false;
        return;
    }

    const Style::MainTheme target = desiredTheme();
    const bool targetDark = target == Style::MainTheme::Dark;
    if (initialized && lastWasDark == targetDark) {
        return;
    }

    const int index = Style::defaultThemeColor(target);
    // 【性能修复】如果当前主题色已经是目标值，只需更新 lastWasDark 标记，
    // 不调 applyTheme()，避免每30秒轮询触发全量样式重建（每次~1秒阻塞UI线程）。
    if (settings.getThemeColor() == index) {
        lastWasDark = targetDark;
        initialized = true;
        return;
    }

    // 【修复】先标记已初始化，再触发 setThemeColor：
    // settings.setThemeColor() 会发射 autoThemeSettingsChanged 信号，
    // 该信号连回 checkTheme()，若此时 initialized 仍为 false 则会重入再执行一遍 applyTheme，
    // 导致启动后连续2~3次全量样式重建（每次~1秒），造成严重卡顿。
    lastWasDark = targetDark;
    initialized = true;
    settings.setThemeColor(index);
    style.setThemeColor(settings.getThemeColor(), index);
    style.applyTheme();
}

Style::MainTheme AutoThemeSwitcher::desiredTheme() const
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    if (settings.getAutoThemeFollowSystem()) {
        return QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark
                   ? Style::MainTheme::Dark
                   : Style::MainTheme::Light;
    }
#else
    // Qt < 6.5 无 colorScheme API，用调色板亮度近似判断系统深浅色
    if (settings.getAutoThemeFollowSystem()) {
        const QPalette pal = QGuiApplication::palette();
        const bool dark = pal.color(QPalette::Window).lightness() < 128;
        return dark ? Style::MainTheme::Dark : Style::MainTheme::Light;
    }
#endif

    QTime darkStart;
    QTime darkEnd;
    if (!parseTime(settings.getAutoThemeDarkStart(), darkStart)
        || !parseTime(settings.getAutoThemeDarkEnd(), darkEnd) || darkStart == darkEnd) {
        return Style::MainTheme::Light;
    }

    const QTime now = QTime::currentTime();
    if (darkStart < darkEnd) {
        // 当天内：darkStart <= now < darkEnd 为深色
        return (now >= darkStart && now < darkEnd) ? Style::MainTheme::Dark
                                                   : Style::MainTheme::Light;
    }
    // 跨零点：now >= darkStart 或 now < darkEnd 为深色
    return (now >= darkStart || now < darkEnd) ? Style::MainTheme::Dark : Style::MainTheme::Light;
}

bool AutoThemeSwitcher::parseTime(const QString& text, QTime& out)
{
    const QTime t = QTime::fromString(text, QStringLiteral("HH:mm"));
    if (!t.isValid()) {
        return false;
    }
    out = t;
    return true;
}
