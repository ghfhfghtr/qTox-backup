/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#ifdef QTOX_PLATFORM_EXT

namespace Platform {

/** @brief 开启/关闭截屏保护：把主窗口从屏幕捕获（截图/录屏）中排除。
 *
 * Windows 10 2004+ 使用 SetWindowDisplayAffinity(WDA_EXCLUDEFROMCAPTURE) 实现，
 * 生效期间窗口在他人截图/录屏中显示为空白。
 *
 * @param nativeWindowHandle 平台原生窗口句柄（Windows 下为 HWND）。
 * @param excluded true = 开启截屏保护；false = 关闭。
 * @return true 表示调用成功。
 */
bool setWindowExcludedFromCapture(void* nativeWindowHandle, bool excluded);

} // namespace Platform

#endif // QTOX_PLATFORM_EXT
