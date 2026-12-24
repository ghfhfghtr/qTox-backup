/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#pragma once

#include <QWidget>

class QPaintEvent;
class QTimer;

/* 【自定义·公用组件】侧栏信号强度格：
 * 好友条目右端的手机信号条样式组件，4 根递增高度的竖条。
 * 配色按档位一眼可读：4 格绿（好）、2~3 格黄（一般）、1 格红（差）、0 格全灰（离线）。
 * 波动状态下格子按 500ms 节奏跳动明暗，提示网络不稳。
 * 显示内容由 NetworkQualityMonitor 的评估结果驱动（FriendWidget 转接灌入）。 */
class SignalBarsWidget : public QWidget
{
    Q_OBJECT
public:
    explicit SignalBarsWidget(QWidget* parent = nullptr);
    ~SignalBarsWidget() override;

    // 设置当前信号格数（0~4）与是否波动；波动时自动启动跳动定时器
    void setBars(int bars, bool fluctuating);
    void applyUiScale();

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    int bars = 4;              // 当前格数（初始按"良好"显示，首次评估立即刷新）
    bool fluctuating = false;  // 是否波动中
    bool blinkPhase = false;   // 波动跳动相位：true=亮 false=暗
    QTimer* blinkTimer = nullptr;  // 波动跳动定时器（仅波动时运行）
};
