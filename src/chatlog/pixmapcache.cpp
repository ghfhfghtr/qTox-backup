/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright ? 2015-2019 by The qTox Project Contributors
 * Copyright ? 2024-2026 The TokTok team.
 */

#include "pixmapcache.h"

#include <QIcon>
#include <QGuiApplication>

QPixmap PixmapCache::get(const QString& filename, QSize size)
{
    if (filename.isEmpty() || size.isEmpty()) return {};
    const QString key = QStringLiteral("%1:%2x%3:%4")
        .arg(filename).arg(size.width()).arg(size.height()).arg(qGuiApp->devicePixelRatio());
    if (const auto* pixmap = cache.object(key)) return *pixmap;

    // QIcon保留原来的SVG、图片格式及高分屏渲染规则，但不长期保存其原图。
    // 旧缓存持有QIcon，索要小图也会让每个图标保留完整解码像素。
    const QPixmap pixmap = QIcon(filename).pixmap(size);
    if (pixmap.isNull()) return pixmap;
    const qint64 bytes = qint64(pixmap.width()) * pixmap.height() * qMax(1, pixmap.depth()) / 8;
    const qint64 cost = qMax(qint64(1), (bytes + 1023) / 1024);
    if (cost <= cache.maxCost())
        cache.insert(key, new QPixmap(pixmap), static_cast<int>(cost));
    return pixmap;
}

/**
 * @brief Returns the singleton instance.
 */
PixmapCache& PixmapCache::getInstance()
{
    static PixmapCache instance;
    return instance;
}
