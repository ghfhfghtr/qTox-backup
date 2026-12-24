/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QWidget>

class Style;

class GenericForm : public QWidget
{
    Q_OBJECT
public:
    GenericForm(QPixmap icon, Style& style, QWidget* parent = nullptr);
    ~GenericForm() override = default;

    virtual QString getFormName() = 0;
    QPixmap getFormIcon();

public slots:
    virtual void reloadTheme() {}

protected:
    bool eventFilter(QObject* o, QEvent* e) final;
    void eventsInit();

protected:
    // 给本 form 下所有 QSpinBox/QDoubleSpinBox 套主题化样式
    // （背景/边框跟随主题，三角箭头按主题调整对比度，任何主题下都清晰可见）
    void applySpinBoxTheming(Style& style);

protected:
    QPixmap formIcon;
    Style& themeStyle;
};
