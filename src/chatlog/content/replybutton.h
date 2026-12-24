/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <QGraphicsSceneMouseEvent>
#include <QGraphicsView>

#include "../chatlinecontent.h"

class ReplyButton : public ChatLineContent
{
    Q_OBJECT
public:
    ReplyButton();
    QRectF boundingRect() const override;
    void paint(QPainter* painter, const QStyleOptionGraphicsItem* option,
               QWidget* widget) override;
    void setWidth(float width) override;
    qreal getAscent() const override;
    static constexpr qreal BUTTON_WIDTH = 38.0;
    static constexpr qreal BUTTON_HEIGHT = 42.0;
    static constexpr int REPLY_BUTTON_COL = 4;

protected:
    void mousePressEvent(QGraphicsSceneMouseEvent* event) override;
    void hoverEnterEvent(QGraphicsSceneHoverEvent* event) override;
    void hoverLeaveEvent(QGraphicsSceneHoverEvent* event) override;

private:
    bool hovered = false;
};
