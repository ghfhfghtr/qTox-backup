/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#include "toggleswitch.h"

#include "src/widget/style.h"

#include <QPainter>
#include <QPainterPath>
#include <QShowEvent>

namespace {
// 轨道与滑块尺寸
constexpr int trackWidth = 30;
constexpr int trackHeight = 18;
constexpr int trackRadius = 9;
constexpr int knobSize = 14;
constexpr int knobPadding = 2;
constexpr int knobOnOffset = trackWidth - 2 * knobPadding - knobSize; // = 12

} // namespace

ToggleSwitch::ToggleSwitch(QWidget* parent)
    : QCheckBox(parent)
{
    init();
}

ToggleSwitch::ToggleSwitch(const QString& text, QWidget* parent)
    : QCheckBox(text, parent)
{
    init();
}

void ToggleSwitch::init()
{
    setCursor(Qt::PointingHandCursor);
    knobAnim.setDuration(150);
    knobAnim.setEasingCurve(QEasingCurve::OutCubic);
    connect(&knobAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        knobOffset = value.toInt();
        update();
    });
    connect(this, &QCheckBox::toggled, this, [this](bool checked) {
        const int target = checked ? knobOnOffset : 0;
        if (!isVisible()) {
            knobOffset = target;
            return;
        }
        knobAnim.stop();
        knobAnim.setStartValue(knobOffset);
        knobAnim.setEndValue(target);
        knobAnim.start();
    });
    // 初始化时如果已经是 checked，直接同步滑块位置（不走动画）
    if (isChecked()) {
        knobOffset = knobOnOffset;
    }
}

void ToggleSwitch::showEvent(QShowEvent* event)
{
    QCheckBox::showEvent(event);
    // 每次显示时强制同步：不管之前 knobOffset 是什么，都和 isChecked() 对齐
    knobAnim.stop();
    knobOffset = isChecked() ? knobOnOffset : 0;
    update();
}

void ToggleSwitch::setThemeColors(const QColor& background, const QColor& text, const QColor& accent)
{
    themeAccent = accent;
    QPalette colors = palette();
    colors.setColor(QPalette::Window, background);
    colors.setColor(QPalette::WindowText, text);
    colors.setColor(QPalette::Highlight, accent);
    setPalette(colors);
    update();
}

QSize ToggleSwitch::sizeHint() const
{
    const int textWidth = fontMetrics().horizontalAdvance(text());
    const qreal scale = Style::uiScaleFactor();
    return {textWidth + qRound((text().isEmpty() ? trackWidth + 8 : trackWidth + 12) * scale),
            qMax(fontMetrics().height() + qRound(6 * scale), qRound((trackHeight + 4) * scale))};
}

QSize ToggleSwitch::minimumSizeHint() const
{
    const qreal scale = Style::uiScaleFactor();
    const int height = text().isEmpty()
        ? qRound((trackHeight + 4) * scale)
        : qMax(fontMetrics().height() + qRound(6 * scale), qRound((trackHeight + 4) * scale));
    return {qRound((trackWidth + 8) * scale), height};
}

void ToggleSwitch::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event)

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    // 文字：靠左，垂直居中
    const qreal scale = Style::uiScaleFactor();
    const int textWidth = width() - qRound((trackWidth + 12) * scale);
    const QRect textRect(0, 0, qMax(0, textWidth), height());
    QString elided = fontMetrics().elidedText(text(), Qt::ElideRight, textRect.width());
    if (!elided.isEmpty()) {
        const QPalette::ColorGroup group = isEnabled() ? QPalette::Active : QPalette::Disabled;
        painter.setPen(palette().color(group, QPalette::WindowText));
        painter.drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter, elided);
    }

    // 轨道
    painter.save();
    painter.translate(width() - (trackWidth + 4) * scale, (height() - trackHeight * scale) / 2);
    painter.scale(scale, scale);
    const QRectF trackRect(0, 0, trackWidth, trackHeight);

    const auto colors = Style::toggleColors(palette().color(QPalette::Window),
                                           themeAccent.isValid() ? themeAccent : palette().color(QPalette::Highlight), isChecked(), isEnabled());
    painter.setPen(colors.border.alpha() == 0 ? QPen(Qt::NoPen) : QPen(colors.border, 1));
    const QColor accent = themeAccent.isValid() ? themeAccent : palette().color(QPalette::Highlight);
    painter.setBrush(Style::toggleTrackBrush(trackRect, palette().color(QPalette::Window),
                                             accent, isChecked(), isEnabled()));
    painter.drawRoundedRect(trackRect, trackRadius, trackRadius);

    // 滑块：动画运行时用 knobOffset（过渡），否则直接从 isChecked() 算（防错位）
    const int dispOffset = (knobAnim.state() == QAbstractAnimation::Running)
                               ? knobOffset
                               : (isChecked() ? knobOnOffset : 0);
    const int knobX = knobPadding + dispOffset;
    const int knobY = knobPadding;
    painter.setPen(colors.knobBorder.alpha() == 0 ? QPen(Qt::NoPen) : QPen(colors.knobBorder, 1));
    // 滑块统一用白色（iOS 风格）：深绿/深灰轨道上白点清晰，浅绿轨道上也不刺眼，
    // 不再用深色滑块（用户反馈黑色圆点配绿底难看）
    const QColor knobColor = colors.knob;
    painter.setBrush(knobColor);
    painter.drawEllipse(QRectF(knobX, knobY, knobSize, knobSize));
    painter.restore();
}

bool ToggleSwitch::hitButton(const QPoint& pos) const
{
    return rect().contains(pos);
}
