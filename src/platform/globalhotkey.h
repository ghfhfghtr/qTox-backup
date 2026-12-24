/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#ifdef QTOX_PLATFORM_EXT

namespace Platform {

/** @brief Register the global hotkey (Ctrl+Alt+Q) bound to the given native window.
 *
 * @param nativeWindowHandle Platform specific native window handle (HWND on Windows).
 * @return true if the hotkey was registered successfully.
 */
bool registerGlobalHotkey(void* nativeWindowHandle);

/** @brief Unregister the global hotkey previously bound to the given native window. */
void unregisterGlobalHotkey(void* nativeWindowHandle);

/** @brief Return true if the given native message is a global hotkey trigger. */
bool isGlobalHotkeyEvent(void* nativeMessage);

} // namespace Platform

#endif // QTOX_PLATFORM_EXT
