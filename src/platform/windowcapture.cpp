/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "windowcapture.h" // IWYU pragma: keep, associated

#ifdef QTOX_PLATFORM_EXT

#include <QtCore/qsystemdetection.h>

#ifdef Q_OS_WIN

#define NOMINMAX
#include <windows.h>

// Windows 10 2004+ 才支持 WDA_EXCLUDEFROMCAPTURE（0x11）
// 低版本 SDK 可能未定义这些常量，统一补全（与系统定义冲突时以系统为准）
#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif
#ifndef WDA_NONE
#define WDA_NONE 0x00000000
#endif

namespace {

inline DWORD qtoxDisplayAffinity(bool excluded)
{
    return excluded ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE;
}

} // namespace

bool Platform::setWindowExcludedFromCapture(void* nativeWindowHandle, bool excluded)
{
    const HWND hwnd = reinterpret_cast<HWND>(nativeWindowHandle);
    const BOOL ok = SetWindowDisplayAffinity(hwnd, qtoxDisplayAffinity(excluded));
    return ok != FALSE;
}

#else // Q_OS_WIN

// 非 Windows 平台暂不支持
bool Platform::setWindowExcludedFromCapture(void* /*nativeWindowHandle*/, bool /*excluded*/)
{
    return false;
}

#endif // Q_OS_WIN

#endif // QTOX_PLATFORM_EXT
