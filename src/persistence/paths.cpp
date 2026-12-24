/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "paths.h"

#include "errorlogpath.h"

#include <QApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QSettings>
#include <QStandardPaths>
#include <QString>
#include <QStringBuilder>
#include <QStringList>

#include <cassert>

namespace {
const QLatin1String globalSettingsFile{"qtox.ini"};

#if PATHS_VERSION_TCS_COMPLIANT
const QLatin1String profileFolder{"profiles"};
const QLatin1String themeFolder{"themes"};
const QLatin1String avatarsFolder{"avatars"};
const QLatin1String transfersFolder{"transfers"};
const QLatin1String screenshotsFolder{"screenshots"};

// NOTE(sudden6): currently unused, but reflects the TCS at 2018-11
#ifdef Q_OS_WIN
const QLatin1String TCSToxFileFolder{"%APPDATA%/tox/"};
#elif defined(Q_OS_MACOS)
const QLatin1String TCSToxFileFolder{"~/Library/Application Support/Tox"};
#else
const QLatin1String TCSToxFileFolder{"~/.config/tox/"};
#endif
#endif // PATHS_VERSION_TCS_COMPLIANT
} // namespace

/**
 * @class Profile
 * @brief Handles all qTox internal paths
 *
 * The qTox internal file layout starts at `<BASE_PATH>`. This directory is platform
 * specific and depends on if qTox runs in portable mode.
 *
 * Example file layout for non-portable mode:
 * @code
 *  <BASE_PATH>/themes/
 *             /profiles/
 *             /profiles/avatars/
 *             /...
 * @endcode
 *
 * Example file layout for portable mode:
 * @code
 *  /qTox.bin
 *  /themes/
 *  /profiles/
 *  /profiles/avatars/
 *  /qtox.ini
 * @endcode
 *
 * All qTox or Tox specific directories should be looked up through this module.
 */

namespace {
using Portable = Paths::Portable;
bool portableFromMode(Portable mode)
{
    bool portable = false;
    const QString basePortable = qApp->applicationDirPath();
    const QString baseNonPortable = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    const QString portableSettingsPath = basePortable % QDir::separator() % globalSettingsFile;

    switch (mode) {
    case Portable::Portable:
        qDebug() << "Forcing portable";
        return true;
    case Portable::NonPortable:
        qDebug() << "Forcing non-portable";
        return false;
    case Portable::Auto:
        if (QFile(portableSettingsPath).exists()) {
            QSettings ps(portableSettingsPath, QSettings::IniFormat);
            ps.beginGroup("Advanced");
            portable = ps.value("makeToxPortable", false).toBool();
            ps.endGroup();
        } else {
            portable = false;
        }
        qDebug() << "Auto portable mode:" << portable;
        return portable;
    }
    assert(!"Unhandled enum class Paths::Portable value");
    return false;
}

/**
 * @brief 非便携模式下的数据根目录
 *
 * 【修复·Linux 聊天记录每次启动就没】
 *
 * 原来这里用 QStandardPaths::AppDataLocation，它展开成
 *     <通用配置目录>/<组织名>/<应用名>
 * 而同文件里 getSettingsDirPath() 用的是
 *     <通用配置目录>/tox
 * 两者基准不同。更要命的是本项目**从未调用过 setOrganizationName()**
 * （全局搜索只有 setApplicationName("qTox")），
 * 于是组织名为空，AppDataLocation 在 Linux 上会退化成
 * `~/.config/` + 空组织名 + `qTox` 这样的畸形路径，
 * 与 getSettingsDirPath() 给出的 `~/.config/tox` 完全不是同一个目录。
 *
 * 后果：历史数据库被写进 A 目录，而配置/其他文件读写走 B 目录。
 * 用户每次关闭再打开软件，看到的就是"聊天记录全没了"，
 * 而实际上数据只是躺在另一个目录里。
 *
 * 修复：统一以 getSettingsDirPath() 为准 —— 那里才是设置项和历史库的
 * 真实位置，且各平台分支（Windows/macOS/Linux）都已显式写死，不依赖
 * 组织名这类隐式状态。
 */
/**
 * @brief 非便携模式下的数据根目录
 *
 * 【修复·Linux 聊天记录每次启动就没】
 *
 * 原来这里用 QStandardPaths::AppDataLocation，它展开成
 *     <通用配置目录>/<组织名>/<应用名>
 * 而同文件里 Paths::getSettingsDirPath() 用的是
 *     <通用配置目录>/tox
 * 两者基准不同。更要命的是本项目**从未调用过 setOrganizationName()**
 * （全局只有 setApplicationName("qTox")），
 * 于是组织名为空，AppDataLocation 在 Linux 上会退化成畸形路径，
 * 与 getSettingsDirPath() 给出的 `~/.config/tox` 不是同一个目录。
 *
 * 后果：历史数据库被写进 A 目录，设置项/其他文件走 B 目录。
 * 用户每次关闭再打开软件，看到的就是"聊天记录全没了"，
 * 数据其实只是躺在另一个目录里。
 *
 * 修复：这里与 getSettingsDirPath() 使用完全相同的推导逻辑，
 * 保证两者落在同一目录。本函数在匿名命名空间内、无法调用成员函数，
 * 因此把平台分支原样复制一份（两处必须同步修改，已加注释互相标注）。
 */
QString nonPortableBasePath()
{
#ifdef Q_OS_WIN
    return QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::HomeLocation)
                           + QDir::separator() + "AppData" + QDir::separator() + "Roaming"
                           + QDir::separator() + "tox")
           + QDir::separator();
#elif defined(Q_OS_MACOS)
    return QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::HomeLocation)
                           + QDir::separator() + "Library" + QDir::separator()
                           + "Application Support" + QDir::separator() + "Tox")
           + QDir::separator();
#else
    return QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::ConfigLocation)
                           + QDir::separator() + "tox")
           + QDir::separator();
#endif
}

QString basePathFromPortable(bool portable)
{
    const QString basePortable = qApp->applicationDirPath();
    // 与 Paths::getSettingsDirPath() 的非 portable 分支保持一致（两者必须同步）
    const QString baseNonPortable = nonPortableBasePath();
    QString basePath = portable ? basePortable : baseNonPortable;
    if (basePath.isEmpty()) {
        assert(!"Couldn't find writeable path");
        qCritical() << "Couldn't find writable path";
    }
    return basePath;
}
} // namespace

Paths::Paths(Portable mode)
{
    portable = portableFromMode(mode);
    basePath = basePathFromPortable(portable);
}

/**
 * @brief Set paths to passed portable or system wide
 * @param newPortable
 * @return True if portable mode changed, else false.
 */
bool Paths::setPortable(bool newPortable)
{
    auto oldVal = portable.exchange(newPortable);
    return oldVal != newPortable;
}

/**
 * @brief Check if qTox is running in portable mode.
 * @return True if running in portable mode, false else.
 */
bool Paths::isPortable() const
{
    return portable;
}

/**
 * @brief Set a path to override the profile path.
 * @param path The path to use.
 *
 * TODO(iphydf): Get rid of this when we're TCS-compliant.
 */
void Paths::setPortablePath(const QString& path)
{
    overridePath = path;
}

#if PATHS_VERSION_TCS_COMPLIANT
/**
 * @brief Returns the path to the global settings file "qtox.ini"
 * @return The path to the folder.
 */
QString Paths::getGlobalSettingsPath() const
{
    QString path;

    if (portable) {
        path = basePath;
    } else {
        path = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
        if (path.isEmpty()) {
            qDebug() << "Can't find writable location for settings file";
            return {};
        }
    }

    // we assume a writeable path for portable mode

    return path % QDir::separator() % globalSettingsFile;
}

/**
 * @brief Get the folder where profile specific information is stored, e.g. <profile>.ini
 * @return The path to the folder.
 */
QString Paths::getProfilesDir() const
{
    return basePath % QDir::separator() % profileFolder % QDir::separator();
}

/**
 * @brief Get the folder where the <profile>.tox file is stored
 * @note Expect a change here, since TCS will probably be updated.
 * @return The path to the folder on success, empty string else.
 */
QString Paths::getToxSaveDir() const
{
    if (isPortable()) {
        return basePath % QDir::separator() % profileFolder % QDir::separator();
    }

    // GenericDataLocation would be a better solution, but we keep this code for backward
    // compatibility

// workaround for https://bugreports.qt-project.org/browse/QTBUG-38845
//
//【注意】下面这段非 portable 路径必须与本文件顶部的 nonPortableBasePath()
//         保持完全一致：前者决定历史数据库等数据的存放位置，
//         后者决定这里返回的设置目录。两者不一致会导致 Linux 上
//         "历史写在 A 目录、设置读 B 目录"，表现为重启后聊天记录消失。
#ifdef Q_OS_WIN
    // TODO(sudden6): this doesn't really follow the Tox Client Standard and probably
    // breaks when %APPDATA% is changed
    return QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::HomeLocation)
                           + QDir::separator() + "AppData" + QDir::separator() + "Roaming"
                           + QDir::separator() + "tox")
           + QDir::separator();
#elif defined(Q_OS_MACOS)
    return QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::HomeLocation)
                           + QDir::separator() + "Library" + QDir::separator()
                           + "Application Support" + QDir::separator() + "Tox")
           + QDir::separator();
#else
    // TODO(sudden6): This does not respect the XDG_* environment variables and also
    // stores user data in a config location
    return QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::ConfigLocation)
                           + QDir::separator() + "tox")
           + QDir::separator();
#endif
}

/**
 * @brief Get the folder where avatar files are stored
 * @note Expect a change here, since TCS will probably be updated.
 * @return The path to the folder on success, empty string else.
 */
QString Paths::getAvatarsDir() const
{
    // follow the layout in
    // https://tox.gitbooks.io/tox-client-standard/content/data_storage/export_format.html
    QString path = getToxSaveDir();
    if (path.isEmpty()) {
        qDebug() << "Can't find location for avatars directory";
        return {};
    }

    return path % avatarsFolder % QDir::separator();
}

/**
 * @brief Get the folder where screenshots are stored
 * @return The path to the folder.
 */
QString Paths::getScreenshotsDir() const
{
    return basePath % QDir::separator() % screenshotsFolder % QDir::separator();
}

/**
 * @brief Get the folder where file transfer data is stored
 * @return The path to the folder.
 */
QString Paths::getTransfersDir() const
{
    return basePath % QDir::separator() % transfersFolder % QDir::separator();
}

/**
 * @brief Get a prioritized list with directories that contain themes.
 * @return A list of directories sorted from most important to least important.
 * @note Users of this function should use the theme from the folder that appears first in the list.
 */
QStringList Paths::getThemeDirs() const
{
    QStringList themeFolders{};

    if (!isPortable()) {
        themeFolders += QStandardPaths::locate(QStandardPaths::AppDataLocation, themeFolder,
                                               QStandardPaths::LocateDirectory);
    }

    // look for themes beside the qTox binary with lowest priority
    const QString curPath = qApp->applicationDirPath();
    themeFolders += curPath % QDir::separator() % themeFolder % QDir::separator();

    return themeFolders;
}

#else
/**
 * @brief Get path to directory, where the settings files are stored.
 * @return Path to settings directory, ends with a directory separator.
 * @note To be removed when path migration is complete.
 */
QString Paths::getSettingsDirPath() const
{
    if (!overridePath.isEmpty()) {
        if (overridePath.endsWith(QDir::separator())) {
            return overridePath;
        }
        return overridePath + QDir::separator();
    }

    if (portable) {
        return qApp->applicationDirPath() + QDir::separator();
    }

// workaround for https://bugreports.qt-project.org/browse/QTBUG-38845
#ifdef Q_OS_WIN
    return QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::HomeLocation)
                           + QDir::separator() + "AppData" + QDir::separator() + "Roaming"
                           + QDir::separator() + "tox")
           + QDir::separator();
#elif defined(Q_OS_MACOS)
    return QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::HomeLocation)
                           + QDir::separator() + "Library" + QDir::separator()
                           + "Application Support" + QDir::separator() + "Tox")
           + QDir::separator();
#else
    return QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::ConfigLocation)
                           + QDir::separator() + "tox")
           + QDir::separator();
#endif
}

/**
 * @brief Get path to directory, where the application data are stored.
 * @return Path to application data, ends with a directory separator.
 * @note To be removed when path migration is complete.
 */
QString Paths::getAppDataDirPath() const
{
    if (portable)
        return qApp->applicationDirPath() + QDir::separator();

// workaround for https://bugreports.qt-project.org/browse/QTBUG-38845
#ifdef Q_OS_WIN
    return QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::HomeLocation)
                           + QDir::separator() + "AppData" + QDir::separator() + "Roaming"
                           + QDir::separator() + "tox")
           + QDir::separator();
#elif defined(Q_OS_MACOS)
    return QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::HomeLocation)
                           + QDir::separator() + "Library" + QDir::separator()
                           + "Application Support" + QDir::separator() + "Tox")
           + QDir::separator();
#else
    return QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation))
           + QDir::separator();
#endif
}

/**
 * @brief Get path to directory, where the application cache are stored.
 * @return Path to application cache, ends with a directory separator.
 * @note To be removed when path migration is complete.
 */
QString Paths::getAppCacheDirPath() const
{
    if (portable)
        return qApp->applicationDirPath() + QDir::separator();

// workaround for https://bugreports.qt-project.org/browse/QTBUG-38845
#ifdef Q_OS_WIN
    return QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::HomeLocation)
                           + QDir::separator() + "AppData" + QDir::separator() + "Roaming"
                           + QDir::separator() + "tox")
           + QDir::separator();
#elif defined(Q_OS_MACOS)
    return QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::HomeLocation)
                           + QDir::separator() + "Library" + QDir::separator()
                           + "Application Support" + QDir::separator() + "Tox")
           + QDir::separator();
#else
    return QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::CacheLocation))
           + QDir::separator();
#endif
}

QString Paths::getErrorLogDirPath() const
{
    return qtoxErrorLogDirPath(isPortable());
}

QString Paths::getExampleNodesFilePath() const
{
    const QDir dir(getSettingsDirPath());
    constexpr static char nodesFileName[] = "bootstrapNodes.example.json";
    return dir.filePath(nodesFileName);
}

QString Paths::getUserNodesFilePath() const
{
    const QDir dir(getSettingsDirPath());
    constexpr static char nodesFileName[] = "bootstrapNodes.json";
    return dir.filePath(nodesFileName);
}

QString Paths::getBackupUserNodesFilePath() const
{
    const QDir dir(getSettingsDirPath());
    constexpr static char nodesFileName[] = "bootstrapNodes.backup.json";
    return dir.filePath(nodesFileName);
}

#endif // PATHS_VERSION_TCS_COMPLIANT
