/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "updatecache.h"
#include "updateversion.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>

QString UpdateCache::directory()
{
    const QString base = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    return base.isEmpty() ? QString() : QDir(base).filePath(QStringLiteral("updates"));
}

void UpdateCache::cleanupInstalled(const QString& path, const QString& installedVersion, const QString& installedBuild)
{
    const auto installed = tagToVersion(installedVersion);
    if (!installed || !QFileInfo(path).isAbsolute() || !QFileInfo(path).isDir() || QFileInfo(path).isSymLink()) return;
    const QDir dir(path);
    static const QRegularExpression owned(QStringLiteral(
        "^qtox-update-(v?[0-9]{4}\\.[0-9]{2})(?:-b([0-9]{10,14}))?\\.(?:exe|deb|appimage|bin|patch|apk)"
        "(?:\\.part(?:\\.json)?)?$"), QRegularExpression::CaseInsensitiveOption);
    int removed = 0;
    for (const auto& file : dir.entryInfoList(QDir::Files | QDir::NoSymLinks)) {
        const auto match = owned.match(file.fileName());
        if (!match.hasMatch()) continue;
        const auto version = tagToVersion(match.captured(1));
        // 新版安装失败仍在旧程序中运行时，必须保留新版断点和安装包。
        if (!version || *installed < *version) continue;
        if (*installed == *version && !match.captured(2).isEmpty()
            && (installedBuild.isEmpty() || match.captured(2).toULongLong() > installedBuild.toULongLong())) continue;
        if (QFile::remove(file.absoluteFilePath())) ++removed;
    }
    if (removed) qInfo() << "[UpdateCache] 已清理安装成功版本的缓存文件数=" << removed;
}

void UpdateCache::cleanupTemporaryHelpers()
{
#ifdef Q_OS_WIN
    const QString temporary = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
    if (temporary.isEmpty()) return;
    const QDir dir(temporary);
    static const QRegularExpression owned(QStringLiteral("^qtox-updater-[0-9]+\\.exe$"));
    for (const auto& file : dir.entryInfoList({QStringLiteral("qtox-updater-*.exe")},
                                             QDir::Files | QDir::NoSymLinks)) {
        // 避开刚复制、尚未拉起的助手；正在运行的 Windows 可执行文件也不会被删除。
        if (owned.match(file.fileName()).hasMatch()
            && file.lastModified().secsTo(QDateTime::currentDateTime()) > 30)
            QFile::remove(file.absoluteFilePath());
    }
#endif
}
