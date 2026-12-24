/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "replybutton.h"

#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QPainter>

ReplyButton::ReplyButton()
{
    setAcceptHoverEvents(true);
    setCursor(Qt::PointingHandCursor);
    setToolTip(tr("回复此消息"));
}

QRectF ReplyButton::boundingRect() const
{
    return QRectF(0, 0, BUTTON_WIDTH, BUTTON_HEIGHT);
}

void ReplyButton::paint(QPainter* painter, const QStyleOptionGraphicsItem* option,
                        QWidget* widget)
{
    std::ignore = option;
    std::ignore = widget;
    painter->setRenderHint(QPainter::TextAntialiasing);
    QColor color = hovered ? QColor(180, 180, 180) : QColor(120, 120, 120);
    painter->setPen(color);
    QFont font = painter->font();
    font.setPixelSize(24);
    painter->setFont(font);
    painter->drawText(boundingRect(), Qt::AlignCenter, QStringLiteral("\u21A9"));
}

void ReplyButton::setWidth(float width)
{
    std::ignore = width;
}

qreal ReplyButton::getAscent() const
{
    return 0.0;
}

void ReplyButton::mousePressEvent(QGraphicsSceneMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        QGraphicsScene* s = scene();
        if (s) {
            QList<QGraphicsView*> views = s->views();
            if (!views.isEmpty()) {
                QGraphicsView* view = views.first();
                QPoint viewPos = view->mapFromScene(event->scenePos());
                QPoint globalPos = view->mapToGlobal(viewPos);
                auto contextEvent = QContextMenuEvent(
                    QContextMenuEvent::Mouse, viewPos, globalPos, Qt::NoModifier);
                QCoreApplication::sendEvent(view, &contextEvent);
            }
        }
        event->accept();
        return;
    }
    ChatLineContent::mousePressEvent(event);
}

void ReplyButton::hoverEnterEvent(QGraphicsSceneHoverEvent* event)
{
    hovered = true;
    update();
    ChatLineContent::hoverEnterEvent(event);
}

void ReplyButton::hoverLeaveEvent(QGraphicsSceneHoverEvent* event)
{
    hovered = false;
    update();
    ChatLineContent::hoverLeaveEvent(event);
}
