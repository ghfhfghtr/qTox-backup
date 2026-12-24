/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

// 单聊和群聊共用的接收路径：提供默认桌面接收目录解析、自动创建与同名重命名。
namespace FileReceivePath {
// 解析默认全局接收目录：桌面端取“当前用户桌面/tox文件接收”，安卓端沿用应用下载目录；
// 若目录尚不存在则自动创建，创建失败时回退到用户主目录。
inline QString defaultDirectory(bool createIfMissing = true)
{
#ifdef Q_OS_ANDROID
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
        + QStringLiteral("/downloads");
#else
    QString baseDir = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
    if (baseDir.isEmpty()) {
        baseDir = QStandardPaths::locate(QStandardPaths::HomeLocation, QString(),
                                         QStandardPaths::LocateDirectory);
    }
    if (baseDir.isEmpty()) {
        baseDir = QDir::homePath();
    }
    const QString dir = QDir::cleanPath(baseDir + QLatin1Char('/') + QStringLiteral("tox文件接收"));
#endif
    if (createIfMissing && !dir.isEmpty() && !QDir(dir).exists() && !QDir().mkpath(dir)) {
        return QDir::homePath();
    }
    return dir;
}

// 仅当目录为默认全局接收目录且被删空缺失时自动补建；用户自定义目录不越权创建。
inline void ensureDefaultDirectoryExists(const QString& directory)
{
    const QString expectedDefault = defaultDirectory(false);
    if (!expectedDefault.isEmpty()
        && QDir::cleanPath(directory) == QDir::cleanPath(expectedDefault)
        && !QDir(expectedDefault).exists()) {
        QDir().mkpath(expectedDefault);
    }
}

inline QString available(const QString& directory, QString remoteName)
{
    if (directory.isEmpty()) return {};
    remoteName.replace(QLatin1Char('\\'), QLatin1Char('/'));
    const QFileInfo name(remoteName);
    const QString leaf = name.fileName();
    if (leaf.isEmpty() || leaf == QStringLiteral(".") || leaf == QStringLiteral("..")) return {};
    if (!QDir().mkpath(directory)) return {};
    const QDir destination(directory);
    QString result = destination.filePath(leaf);
    const QString suffix = name.completeSuffix();
    for (int number = 1; QFileInfo::exists(result) || QFileInfo(result).isSymLink(); ++number) {
        result = destination.filePath(name.baseName() + QStringLiteral(" (%1)").arg(number)
            + (suffix.isEmpty() ? QString{} : QLatin1Char('.') + suffix));
    }
    return result;
}
}
