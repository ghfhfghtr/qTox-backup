/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "autorun.h" // IWYU pragma: keep, associated

#ifdef QTOX_PLATFORM_EXT
#include <QtCore/qsystemdetection.h>

#ifdef Q_OS_WIN
#include "src/persistence/settings.h"
#include "autoruncommand.h"

#include <QApplication>
#include <QFileInfo>

#include <string>
#include <windows.h>

namespace {
#ifdef UNICODE
/**
 * tstring is either std::wstring or std::string, depending on whether the user
 * is building a Unicode or Multi-Byte version of qTox. This makes the code
 * easier to reuse and compatible with both setups.
 */
using tstring = std::wstring;
inline tstring toTString(QString s)
{
    return s.toStdWString();
}
#else
using tstring = std::string;
inline tstring toTString(QString s)
{
    return s.toStdString();
}
#endif
} // namespace

namespace Platform {
inline tstring currentCommandLine(const Settings& settings)
{
    // DLL由Windows从程序目录加载，Qt插件路径由AppManager显式配置。
    return toTString(windowsAutorunCommand(QApplication::applicationFilePath(), settings.getCurrentProfile()));
}

inline tstring legacyCommandLine(const Settings& settings)
{
    const QString exe = QApplication::applicationFilePath().replace('/', '\\');
    const QFileInfo exeInfo(exe);
    const QString dir = exeInfo.absolutePath();
    return toTString("cmd /c cd /d \"" + dir + "\" && \"" + exe + "\" -p \""
                     + settings.getCurrentProfile() + "\"");
}

inline tstring currentRegistryKeyName(const Settings& settings)
{
    return toTString("qTox - " + settings.getCurrentProfile());
}
} // namespace Platform

bool Platform::setAutorun(const Settings& settings, bool on)
{
    HKEY key = nullptr;
    if (RegOpenKeyEx(HKEY_CURRENT_USER, TEXT("Software\\Microsoft\\Windows\\CurrentVersion\\Run"),
                     0, KEY_SET_VALUE, &key)
        != ERROR_SUCCESS)
        return false;

    bool result = false;
    tstring keyName = currentRegistryKeyName(settings);

    if (on) {
        tstring path = currentCommandLine(settings);
        result = RegSetValueEx(key, keyName.c_str(), 0, REG_SZ,
                               const_cast<PBYTE>(reinterpret_cast<const unsigned char*>(path.c_str())),
                               (path.length() + 1) * sizeof(TCHAR))
                 == ERROR_SUCCESS;
    } else
        result = RegDeleteValue(key, keyName.c_str()) == ERROR_SUCCESS;

    RegCloseKey(key);
    return result;
}

bool Platform::getAutorun(const Settings& settings)
{
    HKEY key = nullptr;
    if (RegOpenKeyEx(HKEY_CURRENT_USER, TEXT("Software\\Microsoft\\Windows\\CurrentVersion\\Run"),
                     0, KEY_QUERY_VALUE, &key)
        != ERROR_SUCCESS)
        return false;

    tstring keyName = currentRegistryKeyName(settings);

    TCHAR path[32768] = {0};
    DWORD length = sizeof(path);
    DWORD type = REG_SZ;
    bool result = false;

    if (RegQueryValueEx(key, keyName.c_str(), nullptr, &type,
                        const_cast<PBYTE>(reinterpret_cast<const unsigned char*>(path)), &length)
            == ERROR_SUCCESS
        && type == REG_SZ)
        result = true;

    RegCloseKey(key);
    // 只迁移本软件按当前程序及档案生成的旧命令，不覆盖用户自定义启动项。
    path[32767] = 0;
    if (result && tstring(path) == legacyCommandLine(settings))
        setAutorun(settings, true);
    return result;
}
#endif
#endif
