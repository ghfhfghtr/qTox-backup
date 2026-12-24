/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>

namespace UpdateArtifact {
inline QString hashFile(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return hash.addData(&file) ? QString::fromLatin1(hash.result().toHex()) : QString();
}

inline QString expectedProgramType(const QString& platform)
{
    if (platform == QStringLiteral("windows") || platform == QStringLiteral("windows-portable")) {
        return QStringLiteral("windows-program");
    }
    if (platform == QStringLiteral("windows-x86") || platform == QStringLiteral("windows-x86-portable")) {
        return QStringLiteral("windows-x86-program");
    }
    if (platform == QStringLiteral("linux-deb")) {
        return QStringLiteral("linux-deb-program");
    }
    return {};
}

// 下载前与退出前共用同一兼容性规则；依赖不符时只能等待完整安装包。
inline bool compatibleProgramForPlatform(const QJsonObject& artifact, const QString& platform,
                                         const QString& runtimeDirectory, const QString& installedHash)
{
    const QString expectedType = expectedProgramType(platform);
    if (expectedType.isEmpty() || artifact["artifactType"].toString() != expectedType
        || artifact["installMode"].toString() != QStringLiteral("replace")) return false;
    bool knownBase = false;
    for (const auto& value : artifact["baseExeHashes"].toArray())
        knownBase |= !installedHash.isEmpty() && value.toString() == installedHash;
    const auto files = artifact["runtimeFiles"].toObject();
    if (!knownBase || files.isEmpty() || files.size() > 4096) return false;
    const QString root = QDir(runtimeDirectory).canonicalPath();
    if (root.isEmpty()) return false;
#ifdef Q_OS_WIN
    constexpr Qt::CaseSensitivity pathCs = Qt::CaseInsensitive;
#else
    constexpr Qt::CaseSensitivity pathCs = Qt::CaseSensitive;
#endif
    const bool isLinuxDeb = (platform == QStringLiteral("linux-deb"));
    bool hasCore = false, hasPlatform = false;
    for (auto it = files.begin(); it != files.end(); ++it) {
        const QString name = it.key();
        const QString digest = it.value().toString();
        if (name.isEmpty() || QDir::isAbsolutePath(name) || name.contains(QLatin1Char('\\'))
            || name.contains(QLatin1Char(':')) || name.split(QLatin1Char('/')).contains(QStringLiteral(".."))
            || QDir::cleanPath(name) != name
            || !QRegularExpression(QStringLiteral("^[a-f0-9]{64}$")).match(digest).hasMatch()) return false;
        const QFileInfo path(QDir(root).filePath(name));
        const QString canonical = path.canonicalFilePath();
        if (!canonical.startsWith(root + QLatin1Char('/'), pathCs)
            || !path.isFile() || hashFile(canonical) != digest) return false;
        if (isLinuxDeb) {
            hasCore |= name.startsWith(QStringLiteral("lib/libtoxcore.so"));
            hasPlatform |= name == QStringLiteral("plugins/platforms/libqxcb.so");
        } else {
            hasCore |= name.compare(QStringLiteral("libtoxcore.dll"), Qt::CaseInsensitive) == 0;
            hasPlatform |= name.compare(QStringLiteral("platforms/qwindows.dll"), Qt::CaseInsensitive) == 0;
        }
    }
    return hasCore && hasPlatform;
}

inline bool compatibleProgram(const QJsonObject& artifact, const QString& appDirectory,
                              const QString& installedHash)
{
    return compatibleProgramForPlatform(artifact, QStringLiteral("windows"), appDirectory, installedHash);
}
}
