/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "chatlinecontent.h"

#include <QGraphicsProxyWidget>

class FileTransferWidget;
class ThreeDotsButton;

class ChatLineContentProxy : public ChatLineContent
{
    Q_OBJECT

public:
    /**
     * @brief Type tag to avoid dynamic_cast of contained QWidget*
     */
    enum ChatLineContentProxyType
    {
        // TODO(iphydf): Why are these the same value?
        GenericType = 0,
        FileTransferWidgetType = 0,
    };

public:
    ChatLineContentProxy(QWidget* widget, int minWidth, float widthInPercent = 1.0f);
    ChatLineContentProxy(FileTransferWidget* widget, int minWidth, float widthInPercent = 1.0f);

    QRectF boundingRect() const override;
    void setWidth(float width) override;
    void paint(QPainter* painter, const QStyleOptionGraphicsItem* option, QWidget* widget) override;
    qreal getAscent() const override;
    void fontChanged(const QFont& font) override;

    QWidget* getWidget() const;
    ChatLineContentProxyType getWidgetType() const;

    // 【自定义】固定尺寸模式：开启后 setWidth 不再改变内部 widget 的宽度
    void setFixedWidthMode(bool fixed);

    // 【自定义】气泡外侧三点菜单按钮（自己=左侧，对方=右侧），垂直居中，与文本气泡一致
    void setBubbleDotsButton(ThreeDotsButton* button, bool onLeft);
    void setBubbleDotsVisible(bool visible);

protected:
    ChatLineContentProxy(QWidget* widget, ChatLineContentProxyType type, int minWidth,
                         float widthInPercent);

private:
    void updateScale();
    qreal availableWidth = 0;
    void positionBubbleDots();
    QGraphicsProxyWidget* proxy;
    float widthPercent;
    int widthMin;
    const ChatLineContentProxyType widgetType;
    bool fixedWidthMode = false;
    ThreeDotsButton* bubbleDotsButton = nullptr;
    bool bubbleDotsOnLeft = false;
};
