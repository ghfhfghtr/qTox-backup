/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2015-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "notificationicon.h"

#include "src/widget/style.h"

#include <QGraphicsScene>
#include <QPainter>
#include <QTimer>
#include <QtMath>

NotificationIcon::NotificationIcon(Settings& settings, Style& style_, QSize Size, bool centered_)
    : size(Size)
    , style(style_)
    , centered(centered_)
{
    Q_UNUSED(settings)

    // Timer for the animation, if the Widget is not redrawn, no paint events will
    // arrive and the timer will not be restarted, so this stops automatically
    updateTimer.setInterval(1000 / framerate);
    updateTimer.setSingleShot(true);

    connect(&updateTimer, &QTimer::timeout, this, &NotificationIcon::advanceAnimation);
}

QRectF NotificationIcon::boundingRect() const
{
    return centered ? QRectF(QPointF(-size.width() / 2.0, -size.height() / 2.0), size)
                    : QRectF(QPointF(0, 0), size);
}

void NotificationIcon::paint(QPainter* painter, const QStyleOptionGraphicsItem* option, QWidget* widget)
{
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(Qt::NoPen);
    const QColor base = style.getColor(Style::ColorPalette::MainText);
    const qreal radius = size.width() / 12.0;
    const QPointF center = boundingRect().center();
    for (int i = 0; i < 3; ++i) {
        QColor dot = base;
        const qreal wave = 0.5 + 0.5 * qSin((alpha - i * 0.2) * 6.283185307179586);
        dot.setAlphaF(base.alphaF() * (0.35 + 0.65 * wave));
        painter->setBrush(dot);
        painter->drawEllipse(center + QPointF((i - 1) * size.width() / 3.0, 0), radius, radius);
    }
    painter->restore();

    if (!updateTimer.isActive()) {
        updateTimer.start();
    }

    std::ignore = option;
    std::ignore = widget;
}

void NotificationIcon::setWidth(float width)
{
    std::ignore = width;
}

qreal NotificationIcon::getAscent() const
{
    return 3.0;
}

void NotificationIcon::advanceAnimation()
{
    alpha += 0.025;
    if (alpha >= 1.0) alpha -= 1.0;
    if ((scene() != nullptr) && isVisible()) {
        // 动画只更新省略号自身，不失效整个场景。
        update();
    }
}
