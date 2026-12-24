/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#ifndef TOGGLESWITCH_H
#define TOGGLESWITCH_H

#include <QCheckBox>
#include <QVariantAnimation>

/**
 * @brief iOS 风格的滑动开关。
 *
 * 继承 QCheckBox，因此 setChecked/isChecked 以及
 * toggled/stateChanged 信号等行为与普通复选框完全一致，
 * 仅外观改为"圆角轨道 + 圆形滑块"的开关。
 * 开关绘制在控件右侧，文字靠左，整行可点。
 */
class ToggleSwitch : public QCheckBox
{
    Q_OBJECT

public:
    explicit ToggleSwitch(QWidget* parent = nullptr);
    explicit ToggleSwitch(const QString& text, QWidget* parent = nullptr);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

    // 自绘详情卡片显式传入主题，避免开关继承到与卡片不一致的系统调色板。
    void setThemeColors(const QColor& background, const QColor& text, const QColor& accent);

protected:
    void paintEvent(QPaintEvent* event) override;
    void showEvent(QShowEvent* event) override;
    bool hitButton(const QPoint& pos) const override;

private:
    void init();
    QVariantAnimation knobAnim;
    int knobOffset = 0; // 0 = 关闭位置；最大值 = 打开位置
    QColor themeAccent;
};

#endif // TOGGLESWITCH_H
