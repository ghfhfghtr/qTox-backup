/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <QGraphicsSceneMouseEvent>
#include <QGraphicsView>

#include "../chatlinecontent.h"

class Style;

class ThreeDotsButton : public ChatLineContent
{
    Q_OBJECT
public:
    explicit ThreeDotsButton(Style& style, bool quickActions = false);
    QRectF boundingRect() const override;
    void paint(QPainter* painter, const QStyleOptionGraphicsItem* option,
               QWidget* widget) override;
    void setWidth(float width) override;
    qreal getAscent() const override;
    static constexpr qreal BUTTON_WIDTH = 46.0;
    static constexpr qreal QUICK_ACTION_WIDTH = 64.0;
    static constexpr qreal BUTTON_HEIGHT = 56.0;
    static constexpr int ACTION_BUTTON_COL = 3;

protected:
    void mousePressEvent(QGraphicsSceneMouseEvent* event) override;
    void hoverEnterEvent(QGraphicsSceneHoverEvent* event) override;
    void hoverMoveEvent(QGraphicsSceneHoverEvent* event) override;
    void hoverLeaveEvent(QGraphicsSceneHoverEvent* event) override;

private:
    Style& style;
    bool hovered = false;
    bool quickActions = false;
    qreal hoverX = 0;
};
