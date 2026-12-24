/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "mobilepaintedbutton.h"
#include <QPainter>
#include <QPaintEvent>

// 手机主要操作共用胶囊绘制，半径始终由实际高度决定。
class MobileCapsuleButton final : public MobilePaintedButton
{
public:
    using MobilePaintedButton::MobilePaintedButton;
    void setColors(const QColor& background, const QColor& foreground)
    { fill = background; ink = foreground; update(); }
protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        QColor background = isDown() ? fill.darker(112) : fill;
        QColor foreground = ink;
        if (!isEnabled()) { background.setAlpha(110); foreground.setAlpha(160); }
        painter.setPen(Qt::NoPen);
        painter.setBrush(background);
        const QRectF bounds = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        painter.drawRoundedRect(bounds, bounds.height()/2, bounds.height()/2);
        painter.setPen(foreground);
        painter.setFont(font());
        painter.drawText(rect(), Qt::AlignCenter, text());
    }
private:
    QColor fill, ink;
};
