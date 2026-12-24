/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "src/core/toxpk.h"
#include "src/persistence/settings.h"
#include "src/persistence/paths.h"
#include "src/persistence/filereceivepath.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QStringList>
#include <QDebug>

// 清空会话的附件删除规则：只删除已关联的普通文件，永不遍历或递归删除目录。
namespace MessageAttachmentCleanup {
inline QString normalizedPath(const QString& path)
{
    QString result = QFileInfo(path).canonicalFilePath();
#ifdef Q_OS_WIN
    result = result.toCaseFolded();
#endif
    return QDir::fromNativeSeparators(result);
}

inline bool inside(const QString& path, const QString& directory)
{
    const auto root = normalizedPath(directory);
    return !root.isEmpty() && path.startsWith(root + QLatin1Char('/'));
}

inline QStringList defaultRoots(const Settings& settings)
{
    const auto& paths = settings.getPaths();
    return {QDir(paths.getAppDataDirPath()).filePath(QStringLiteral("images")),
            QDir(paths.getAppDataDirPath()).filePath(QStringLiteral("voice")),
            QDir(paths.getSettingsDirPath()).filePath(QStringLiteral("voice")),
            QDir(paths.getSettingsDirPath()).filePath(QStringLiteral("screenshots"))};
}

inline QStringList customDirectories(const Settings& settings, const ChatId& chatId)
{
    QStringList directories;
    const auto global = settings.getGlobalAutoAcceptDir();
    if (QDir::cleanPath(global) != QDir::cleanPath(QDir::homePath())
        && QDir::cleanPath(global) != QDir::cleanPath(FileReceivePath::defaultDirectory(false)))
        directories.append(global);
    if (const auto* pk = dynamic_cast<const ToxPk*>(&chatId))
        directories.append(settings.getAutoAcceptDir(*pk));
    return directories;
}

inline QStringList voiceRoots(const Settings& settings)
{
    auto roots = defaultRoots(settings);
    roots.append(FileReceivePath::defaultDirectory(false));
    return roots;
}

inline int removeFiles(const QStringList& files, const QStringList& roots,
                       const QStringList& customDirectories = {}, const QSet<QString>& protectedFiles = {})
{
    int failures = 0;
    QSet<QString> visited;
    for (const auto& path : files) {
        const QFileInfo info(path);
        if (!info.exists() || !info.isFile() || info.isSymLink())
            continue;
        const auto resolved = normalizedPath(path);
        if (resolved.isEmpty() || visited.contains(resolved) || protectedFiles.contains(resolved))
            continue;
        QString absoluteFile = QDir::fromNativeSeparators(QDir::cleanPath(info.absoluteFilePath()));
#ifdef Q_OS_WIN
        absoluteFile = absoluteFile.toCaseFolded();
#endif
        // 路径中的任意一级链接都不跟随，即使链接目标恰好仍在附件目录内。
        if (absoluteFile != resolved)
            continue;
        visited.insert(resolved);
        bool managed = false;
        for (const auto& root : roots) {
            // 专用附件目录本身或任何上级为符号链接时，不能越界删除指向外部的文件。
            QString absolute = QDir::fromNativeSeparators(QFileInfo(root).absoluteFilePath());
#ifdef Q_OS_WIN
            absolute = absolute.toCaseFolded();
#endif
            if (normalizedPath(root) == absolute && inside(resolved, root)) {
                managed = true;
                break;
            }
        }
        for (const auto& custom : customDirectories) {
            if (!custom.isEmpty() && inside(resolved, custom))
                managed = false;
        }
        if (managed && !QFile::remove(path)) {
            ++failures;
            qWarning() << "消息已清空，但默认附件删除失败" << path;
        }
    }
    return failures;
}
} // namespace MessageAttachmentCleanup
