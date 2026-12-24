/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "src/chatlog/chatlinecontent.h"
#include <QPixmap>
#include <QFont>
#include <QTimer>
#include <QVector>
#include <QPair>

class Settings;
class Style;

// 单聊与群聊共用头像叠放、动画和主题绘制。
class TypingIndicator : public ChatLineContent
{
public:
    TypingIndicator(Settings& settings, Style& style);
    void setParticipants(const QVector<QPair<QPixmap, QString>>& peers);
    void setActive(bool active);
    QRectF boundingRect() const override;
    qreal getAscent() const override { return 0; }
    void setWidth(float width) override;
    void paint(QPainter*, const QStyleOptionGraphicsItem*, QWidget*) override;
private:
    Style& style;
    QFont font;
    QVector<QPair<QPixmap, QString>> peers;
    QTimer timer;
    int phase = 0;
    qreal width = 0;
    qreal height = 0;
};
