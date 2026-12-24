/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QString>
#include <QStringList>

// 【自定义修改】把"文件名是否为常见图片格式"的判断从 filetransferwidget.cpp
// 的文件级 static 函数抽成可复用的内联函数，便于在别处调用并编写单元测试。
namespace qtox {

inline bool isImageFile(const QString& fileName)
{
    static const QStringList imgExts = {
        QStringLiteral("png"),  QStringLiteral("jpg"), QStringLiteral("jpeg"),
        QStringLiteral("gif"),  QStringLiteral("bmp"), QStringLiteral("webp"),
        QStringLiteral("svg"),
        QStringLiteral("ico"), QStringLiteral("tiff"), QStringLiteral("tif"),
    };
    for (const auto& ext : imgExts) {
        if (fileName.endsWith(QStringLiteral(".") + ext, Qt::CaseInsensitive)) {
            return true;
        }
    }
    return false;
}

} // namespace qtox
