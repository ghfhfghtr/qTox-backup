/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "globalhotkey.h" // IWYU pragma: keep, associated

#ifdef QTOX_PLATFORM_EXT

#include <QtCore/qsystemdetection.h>

#ifdef Q_OS_WIN
#define NOMINMAX
#include <windows.h>

#ifndef MOD_NOREPEAT
#define MOD_NOREPEAT 0x4000
#endif

namespace {

// Custom hotkey id, must not clash with ids used by other applications or Qt itself.
constexpr UINT QTOX_GLOBAL_HOTKEY_ID = 0xC451;
// 'Q' virtual key code. The hotkey is Ctrl+Alt+Q.
constexpr UINT QTOX_GLOBAL_HOTKEY_KEY = 0x51;

} // namespace

bool Platform::registerGlobalHotkey(void* nativeWindowHandle)
{
    const HWND hwnd = reinterpret_cast<HWND>(nativeWindowHandle);
    const BOOL ok = RegisterHotKey(hwnd, QTOX_GLOBAL_HOTKEY_ID, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT,
                                   QTOX_GLOBAL_HOTKEY_KEY);
    return ok != FALSE;
}

void Platform::unregisterGlobalHotkey(void* nativeWindowHandle)
{
    UnregisterHotKey(reinterpret_cast<HWND>(nativeWindowHandle), QTOX_GLOBAL_HOTKEY_ID);
}

bool Platform::isGlobalHotkeyEvent(void* nativeMessage)
{
    const auto* msg = static_cast<MSG*>(nativeMessage);
    return msg->message == WM_HOTKEY && msg->wParam == QTOX_GLOBAL_HOTKEY_ID;
}

#else // Q_OS_WIN

bool Platform::registerGlobalHotkey(void* /*nativeWindowHandle*/)
{
    return false;
}

void Platform::unregisterGlobalHotkey(void* /*nativeWindowHandle*/) {}

bool Platform::isGlobalHotkeyEvent(void* /*nativeMessage*/)
{
    return false;
}

#endif // Q_OS_WIN

#endif // QTOX_PLATFORM_EXT
