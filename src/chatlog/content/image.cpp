/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "image.h"

#include <QPainter>
#include <QImage>

#include "../pixmapcache.h"

Image::Image(QSize Size, const QString& filename)
    : size(Size)
{
    pmap = PixmapCache::getInstance().get(filename, size);
}

Image::Image(QSize size_, const QPixmap& pixmap)
    : size(size_)
    , pmap(pixmap)
{
}

QRectF Image::boundingRect() const
{
    if (centered) {
        return {{-size.width() / 2.0, -size.height() / 2.0}, size};
    }
    return {{0.0, 0.0}, size};
}

qreal Image::getAscent() const
{
    return 0.0;
}

void Image::setCentered(bool centered_)
{
    if (centered == centered_) {
        return;
    }
    centered = centered_;
    prepareGeometryChange();
    update();
}

void Image::paint(QPainter* painter, const QStyleOptionGraphicsItem* option, QWidget* widget)
{
    painter->setClipRect(boundingRect());

    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    if (centered) {
        painter->translate(-size.width() / 2.0, -size.height() / 2.0);
    }
    painter->drawPixmap(0, 0, pmap);

    std::ignore = option;
    std::ignore = widget;
}

void Image::setWidth(float width)
{
    std::ignore = width;
}

void Image::setPixmap(const QPixmap& pixmap)
{
    if (pmap.cacheKey() == pixmap.cacheKey() || pmap.toImage() == pixmap.toImage()) {
        return;
    }
    // 图元尺寸固定，换图只重绘自身，不改变场景或触发行排版。
    pmap = pixmap;
    update();
}
