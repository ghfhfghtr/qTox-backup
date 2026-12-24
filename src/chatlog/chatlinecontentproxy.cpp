/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "chatlinecontentproxy.h"

#include "content/filetransferwidget.h"
#include "content/threedotsbutton.h"
#include "src/widget/style.h"

#include <QDebug>
#include <QLayout>
#include <QPainter>
#include <QWidget>

ChatLineContentProxy::ChatLineContentProxy(QWidget* widget, ChatLineContentProxyType type,
                                           int minWidth, float widthInPercent)
    : widthPercent(widthInPercent)
    , widthMin(minWidth)
    , widgetType{type}
{
    proxy = new QGraphicsProxyWidget(this);
    proxy->setWidget(widget);
    updateScale();
}

ChatLineContentProxy::ChatLineContentProxy(QWidget* widget, int minWidth, float widthInPercent)
    : ChatLineContentProxy(widget, GenericType, minWidth, widthInPercent)
{
}

ChatLineContentProxy::ChatLineContentProxy(FileTransferWidget* widget, int minWidth, float widthInPercent)
    : ChatLineContentProxy(widget, FileTransferWidgetType, minWidth, widthInPercent)
{
}

QRectF ChatLineContentProxy::boundingRect() const
{
    QRectF result = proxy->mapRectToParent(proxy->boundingRect());
    result.setHeight(result.height() + 5 * proxy->scale());
    return result;
}

void ChatLineContentProxy::paint(QPainter* painter, const QStyleOptionGraphicsItem* option,
                                 QWidget* widget)
{
    // The proxy is a child item and paints automatically.
    // Explicitly painting here forces it to draw out-of-bounds
    // when ChatLineContentProxy's larger bounding rect intersects the viewport
    // but the proxy's own bounding rect is outside the clip region.
    std::ignore = painter;
    std::ignore = option;
    std::ignore = widget;
}

qreal ChatLineContentProxy::getAscent() const
{
    return 7.0 * proxy->scale();
}

void ChatLineContentProxy::updateScale()
{
    qreal factor = 1;
    if (widgetType == FileTransferWidgetType && proxy->widget()->property("qtoxBubbleScaling").toBool()) {
        factor = Style::uiScaleFactor();
        if (availableWidth > 0 && proxy->widget()->width() > 0)
            factor = qMin(factor, availableWidth / proxy->widget()->width());
    }
    proxy->setScale(factor);
    positionBubbleDots();
}

void ChatLineContentProxy::fontChanged(const QFont&)
{
    prepareGeometryChange();
    updateScale();
}

QWidget* ChatLineContentProxy::getWidget() const
{
    return proxy->widget();
}

void ChatLineContentProxy::setWidth(float width)
{
    prepareGeometryChange();
    availableWidth = width;
    updateScale();
    if (fixedWidthMode) {
        return;
    }
    proxy->widget()->setFixedWidth(qMax(static_cast<int>(width * widthPercent), widthMin));
}

void ChatLineContentProxy::setFixedWidthMode(bool fixed)
{
    fixedWidthMode = fixed;
}

/* 【自定义】气泡外侧三点菜单按钮：作为子项定位在 widget 外缘、垂直居中 */
void ChatLineContentProxy::setBubbleDotsButton(ThreeDotsButton* button, bool onLeft)
{
    bubbleDotsButton = button;
    bubbleDotsOnLeft = onLeft;
    if (bubbleDotsButton != nullptr) {
        bubbleDotsButton->setParentItem(this);
        positionBubbleDots();
    }
}

void ChatLineContentProxy::setBubbleDotsVisible(bool visible)
{
    if (bubbleDotsButton != nullptr) {
        bubbleDotsButton->setVisible(visible);
    }
}

void ChatLineContentProxy::positionBubbleDots()
{
    if (bubbleDotsButton == nullptr) {
        return;
    }
    const QSizeF s = proxy->widget()->size() * proxy->scale();
    bubbleDotsButton->setScale(proxy->scale());
    const qreal gap = 6.0;
    const qreal x = bubbleDotsOnLeft ? -gap - ThreeDotsButton::BUTTON_WIDTH * proxy->scale()
                                     : s.width() + gap;
    const qreal y = (s.height() - ThreeDotsButton::BUTTON_HEIGHT * proxy->scale()) / 2.0;
    bubbleDotsButton->setPos(x, y);
}

ChatLineContentProxy::ChatLineContentProxyType ChatLineContentProxy::getWidgetType() const
{
    return widgetType;
}
