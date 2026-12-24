/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QString>
class QWidget;
class Style;

// 按钮与线框共用的渐变、单次悬停流光入口。
class ThemeShimmer
{
public:
    static void apply(QWidget* widget, Style& theme);
    static void refresh(Style& theme);
    static QString gradientBackgrounds(const QString& sheet);
};
