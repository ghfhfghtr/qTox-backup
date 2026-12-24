/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2015-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QCache>
#include <QPixmap>

class PixmapCache
{
public:
    QPixmap get(const QString& filename, QSize size);
    static PixmapCache& getInstance();

    PixmapCache(PixmapCache&) = delete;
    PixmapCache& operator=(const PixmapCache&) = delete;

protected:
    PixmapCache() = default;

private:
    // 按实际像素占用计费，最多缓存16MiB，不持有原图解码器。
    QCache<QString, QPixmap> cache{16 * 1024};
};
