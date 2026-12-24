/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "signalbarswidget.h"
#include "src/widget/style.h"

#include <QPainter>
#include <QPaintEvent>
#include <QTimer>

#include <tuple>  // std::ignore（显式包含，不依赖 Qt 头的传递包含）

namespace {
constexpr int kBars = 4;                 // 总格数
constexpr int kBarWidth = 3;             // 单格宽
constexpr int kBarGap = 2;               // 格间距
constexpr int kMaxBarHeight = 13;        // 最高格（第 4 格）
constexpr int kMinBarHeight = 5;         // 最矮格（第 1 格）
constexpr int kSidePad = 1;              // 左右留白
constexpr int kBottomPad = 1;            // 底部留白
constexpr int kBlinkIntervalMs = 500;    // 波动跳动周期
}  // namespace

SignalBarsWidget::SignalBarsWidget(QWidget* parent)
    : QWidget(parent)
{
    applyUiScale();
    setAttribute(Qt::WA_TransparentForMouseEvents);  // 不挡条目的点击与右键

    // 波动跳动定时器：只在 fluctuating 为真时启动
    blinkTimer = new QTimer(this);
    connect(blinkTimer, &QTimer::timeout, this, [this]() {
        blinkPhase = !blinkPhase;
        update();
    });
}

SignalBarsWidget::~SignalBarsWidget() = default;

void SignalBarsWidget::applyUiScale()
{
    const qreal scale = Style::uiScaleFactor();
    setFixedSize(qRound((kBars * kBarWidth + (kBars - 1) * kBarGap + kSidePad * 2) * scale),
                 qRound((kMaxBarHeight + kBottomPad + 1) * scale));
}

void SignalBarsWidget::setBars(int bars_, bool fluctuating_)
{
    bars = qBound(0, bars_, kBars);
    fluctuating = fluctuating_;

    if (fluctuating && !blinkTimer->isActive()) {
        blinkPhase = true;
        blinkTimer->start(kBlinkIntervalMs);
    } else if (!fluctuating && blinkTimer->isActive()) {
        blinkTimer->stop();
        blinkPhase = false;
    }

    update();
}

void SignalBarsWidget::paintEvent(QPaintEvent* event)
{
    std::ignore = event;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.scale(Style::uiScaleFactor(), Style::uiScaleFactor());

    // 档位主色（点亮格统一着该档颜色）：4 格绿、2~3 格黄、1 格红；0 格不点亮
    QColor litColor;
    if (bars >= 4) {
        litColor = QColor(QStringLiteral("#2FBF59"));
    } else if (bars >= 2) {
        litColor = QColor(QStringLiteral("#E8B339"));
    } else if (bars == 1) {
        litColor = QColor(QStringLiteral("#E5484D"));
    }

    // 波动暗相：整体压暗形成跳动效果
    const int alpha = (fluctuating && !blinkPhase) ? 90 : 255;

    const int baseY = kMaxBarHeight + 1;
    int x = kSidePad;
    for (int i = 0; i < kBars; ++i) {
        const int h = kMinBarHeight + (kMaxBarHeight - kMinBarHeight) * i / (kBars - 1);
        const QRect r(x, baseY - h, kBarWidth, h);
        QColor c = (i < bars) ? litColor : QColor(QStringLiteral("#4E4E4E"));  // 未点亮为深灰底槽
        c.setAlpha(alpha);
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawRoundedRect(r, 1, 1);
        x += kBarWidth + kBarGap;
    }
}
