/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "threedotsbutton.h"

#include "../chatwidget.h"
#include "src/widget/style.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QPainter>
#include <QPainterPath>

ThreeDotsButton::ThreeDotsButton(Style& style_, bool quickActions_)
    : style(style_), quickActions(quickActions_)
{
    setAcceptHoverEvents(true);
    setCursor(Qt::PointingHandCursor);
    setToolTip(tr("更多操作"));
    // 【自定义】默认隐藏，仅鼠标悬停该消息行时由 ChatWidget 显示
    setVisible(false);
    connect(&style, &Style::themeReload, this, [this] { update(); });
}

QRectF ThreeDotsButton::boundingRect() const
{
    return QRectF(0, 0, quickActions ? QUICK_ACTION_WIDTH : BUTTON_WIDTH, BUTTON_HEIGHT);
}

void ThreeDotsButton::paint(QPainter* painter, const QStyleOptionGraphicsItem* option,
                             QWidget* widget)
{
    std::ignore = option;
    std::ignore = widget;
    painter->setRenderHint(QPainter::TextAntialiasing);
    const QColor ground = style.getColor(Style::ColorPalette::GroundBase);
    const QColor ink = Style::readableTextColor(ground, style.getColor(Style::ColorPalette::MainText));
    QColor base = ink;
    base.setAlpha(Style::isLightColor(ground) ? 175 : 190);
    const int hoveredSegment = (quickActions && hovered) ? qBound(0, int(hoverX / 32), 1) : -1;
    if (hovered) {
        // 悬停圆底随聊天背景明暗变化，深色主题使用浅色以保持可见。
        QRectF r = boundingRect();
        const qreal centerX = quickActions ? (hoveredSegment * 32 + 16) : r.center().x();
        QRectF circle(centerX - 13, r.center().y() - 13, 26, 26);
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        painter->setBrush(Style::themedHoverOverlay(ground));
        painter->drawEllipse(circle);
    }
    const QColor dotsColor = (!quickActions && hovered) || hoveredSegment == 1 ? ink : base;
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(Qt::NoPen);
    painter->setBrush(dotsColor);
    const QPointF dotsCenter = quickActions ? QPointF(48, BUTTON_HEIGHT / 2) : boundingRect().center();
    for (int i = -1; i <= 1; ++i)
        painter->drawEllipse(dotsCenter + QPointF(0, i * 5.0), 1.8, 1.8);
    if (quickActions) {
        const QColor replyColor = hoveredSegment == 0 ? ink : base;
        QPen replyPen(replyColor, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        painter->setPen(replyPen);
        painter->setBrush(Qt::NoBrush);
        QPainterPath arrow;
        arrow.moveTo(18, BUTTON_HEIGHT / 2 - 6);
        arrow.lineTo(11, BUTTON_HEIGHT / 2);
        arrow.lineTo(18, BUTTON_HEIGHT / 2 + 6);
        arrow.moveTo(12, BUTTON_HEIGHT / 2);
        arrow.cubicTo(23, BUTTON_HEIGHT / 2 - 1, 26, BUTTON_HEIGHT / 2 + 2, 26, BUTTON_HEIGHT / 2 + 6);
        painter->drawPath(arrow);
    }
}

void ThreeDotsButton::setWidth(float width)
{
    std::ignore = width;
}

qreal ThreeDotsButton::getAscent() const
{
    return 0.0;
}

void ThreeDotsButton::mousePressEvent(QGraphicsSceneMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        QGraphicsScene* s = scene();
        if (s) {
            QList<QGraphicsView*> views = s->views();
            if (!views.isEmpty()) {
                QGraphicsView* view = views.first();
                // 【自定义】以按钮中心为锚点，view->mapFromScene 返回的是 viewport 坐标，
                // 先经 viewport->mapTo 转回 view 坐标，receiver 的 mapToGlobal 才正确，
                // 保证下拉菜单在按钮原地弹出
                const QPointF sceneCenter = mapToScene(boundingRect().center());
                const QPoint viewPos = view->mapFromScene(sceneCenter);
                const QPoint viewWidgetPos = view->viewport()->mapTo(view, viewPos);
                // 【自定义】与鼠标右键菜单分开：三点按钮走专用信号，弹精简菜单
                if (auto* chatWidget = qobject_cast<ChatWidget*>(view)) {
                    const qreal x = event->pos().x();
                    if (quickActions && x < 32)
                        emit chatWidget->bubbleQuickActionRequested(viewWidgetPos, 1);
                    else
                        emit chatWidget->dotsMenuRequested(viewWidgetPos);
                } else {
                    emit view->customContextMenuRequested(viewWidgetPos);
                }
            }
        }
        event->accept();
        return;
    }
    ChatLineContent::mousePressEvent(event);
}

void ThreeDotsButton::hoverEnterEvent(QGraphicsSceneHoverEvent* event)
{
    hovered = true;
    hoverX = event->pos().x();
    update();
    ChatLineContent::hoverEnterEvent(event);
}

void ThreeDotsButton::hoverMoveEvent(QGraphicsSceneHoverEvent* event)
{
    hoverX = event->pos().x();
    update();
    ChatLineContent::hoverMoveEvent(event);
}

void ThreeDotsButton::hoverLeaveEvent(QGraphicsSceneHoverEvent* event)
{
    hovered = false;
    update();
    ChatLineContent::hoverLeaveEvent(event);
}
