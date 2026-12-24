/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2017-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "src/platform/x11_display.h" // IWYU pragma: keep, associated

#ifdef QTOX_PLATFORM_EXT
#include <QtCore/qsystemdetection.h>

#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
#include <QMutex>
#include <QGuiApplication>
#include <QWidget>

#include <X11/Xlib.h>

namespace Platform {

struct X11DisplayPrivate
{
    Display* display;
    QMutex mutex;

    X11DisplayPrivate()
        : display(XOpenDisplay(nullptr))
    {
    }
    ~X11DisplayPrivate()
    {
        if (display != nullptr) {
            XCloseDisplay(display);
        }
    }
    static X11DisplayPrivate& getSingleInstance()
    {
        // object created on-demand
        static X11DisplayPrivate singleInstance;
        return singleInstance;
    }
};

Display* X11Display::lock()
{
    X11DisplayPrivate& singleInstance = X11DisplayPrivate::getSingleInstance();
    singleInstance.mutex.lock();
    return singleInstance.display;
}

void X11Display::unlock()
{
    X11DisplayPrivate::getSingleInstance().mutex.unlock();
}

#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
namespace {
constexpr unsigned long decorationsHint = 1UL << 1;
constexpr unsigned long titleMenuAndButtons = (1UL << 3) | (1UL << 4) | (1UL << 5) | (1UL << 6);
}

void X11Display::requestTitleOnlyDecorations(QWidget* window)
{
    if (!window || QGuiApplication::platformName() != QStringLiteral("xcb")) return;
    // Motif 提示由窗口管理器处理；保留标题、菜单和最小化/最大化按钮。
    unsigned long hints[] = {decorationsHint, 0, titleMenuAndButtons, 0, 0};
    const auto id = static_cast<Window>(window->winId());
    Display* display = lock();
    if (display) {
        const Atom property = XInternAtom(display, "_MOTIF_WM_HINTS", False);
        XChangeProperty(display, id, property, property, 32, PropModeReplace,
                        reinterpret_cast<unsigned char*>(hints), 5);
        XFlush(display);
    }
    unlock();
}

bool X11Display::hasTitleOnlyDecorations(QWidget* window)
{
    if (!window || QGuiApplication::platformName() != QStringLiteral("xcb")) return false;
    const auto id = static_cast<Window>(window->winId());
    Display* display = lock();
    bool matches = false;
    if (display) {
        const Atom property = XInternAtom(display, "_MOTIF_WM_HINTS", False);
        Atom type = None;
        int format = 0;
        unsigned long count = 0, remaining = 0;
        unsigned char* value = nullptr;
        const int status = XGetWindowProperty(display, id, property, 0, 5, False, property,
                                              &type, &format, &count, &remaining, &value);
        if (status == Success && type == property && format == 32 && count == 5 && value) {
            const auto* hints = reinterpret_cast<const unsigned long*>(value);
            matches = hints[0] == decorationsHint && hints[2] == titleMenuAndButtons;
        }
        if (value) XFree(value);
    }
    unlock();
    return matches;
}
#endif
} // namespace Platform
#endif
#endif
