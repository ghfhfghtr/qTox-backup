/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2017-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once
#include <QtCore/qsystemdetection.h>

#ifdef QTOX_PLATFORM_EXT

typedef struct _XDisplay Display;
class QWidget;


namespace Platform::X11Display {
Display* lock();
void unlock();
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
// 请求窗口管理器保留系统标题栏，同时隐藏四周装饰边框。
void requestTitleOnlyDecorations(QWidget* window);
bool hasTitleOnlyDecorations(QWidget* window);
#endif
} // namespace Platform::X11Display


#endif // QTOX_PLATFORM_EXT
