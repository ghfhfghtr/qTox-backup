/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QString>
#include <QStringList>

// 【自定义修改】判断文件名是否为常见音视频/PDF 格式，用于选择内嵌预览方式。
namespace qtox {

inline bool isAudioFile(const QString& fileName)
{
    static const QStringList audioExts = {
        QStringLiteral("mp3"), QStringLiteral("wav"), QStringLiteral("ogg"),
        QStringLiteral("oga"), QStringLiteral("flac"), QStringLiteral("m4a"),
        QStringLiteral("aac"), QStringLiteral("opus"), QStringLiteral("wma"),
        QStringLiteral("mid"), QStringLiteral("midi"),
    };
    for (const auto& ext : audioExts) {
        if (fileName.endsWith(QStringLiteral(".") + ext, Qt::CaseInsensitive)) {
            return true;
        }
    }
    return false;
}

inline bool isVideoFile(const QString& fileName)
{
    static const QStringList videoExts = {
        QStringLiteral("mp4"),  QStringLiteral("mkv"), QStringLiteral("avi"),
        QStringLiteral("mov"),  QStringLiteral("webm"), QStringLiteral("m4v"),
        QStringLiteral("wmv"),  QStringLiteral("flv"), QStringLiteral("mpg"),
        QStringLiteral("mpeg"), QStringLiteral("ts"),  QStringLiteral("3gp"),
    };
    for (const auto& ext : videoExts) {
        if (fileName.endsWith(QStringLiteral(".") + ext, Qt::CaseInsensitive)) {
            return true;
        }
    }
    return false;
}

inline bool isPdfFile(const QString& fileName)
{
    return fileName.endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive);
}

} // namespace qtox
