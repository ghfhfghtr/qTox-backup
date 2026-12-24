/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QTimer>
#include <QSize>

#include "../chatlinecontent.h"

class Settings;
class Style;

class NotificationIcon : public ChatLineContent
{
    Q_OBJECT
public:
    NotificationIcon(Settings& settings, Style& style, QSize size, bool centered = true);

    QRectF boundingRect() const override;
    void paint(QPainter* painter, const QStyleOptionGraphicsItem* option, QWidget* widget) override;
    void setWidth(float width) override;
    qreal getAscent() const override;

private slots:
    void advanceAnimation();

private:
    static constexpr int framerate = 30; // 30Hz

    QSize size;
    Style& style;
    bool centered;
    QTimer updateTimer;

    qreal alpha = 0.0;
};
