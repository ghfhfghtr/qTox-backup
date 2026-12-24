/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "remoteinputbackend.h"

#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)

#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusReply>
#include <QDebug>
#include <QLibrary>
#include <QRandomGenerator>
#include <QSet>
#include <QVariantMap>

namespace {

using XDisplayPtr = void*;
using FnXOpenDisplay = XDisplayPtr (*)(const char*);
using FnXCloseDisplay = int (*)(XDisplayPtr);
using FnXFlush = int (*)(XDisplayPtr);
using FnXDefaultScreen = int (*)(XDisplayPtr);
using FnXDisplayWidth = int (*)(XDisplayPtr, int);
using FnXDisplayHeight = int (*)(XDisplayPtr, int);
using FnXStringToKeysym = unsigned long (*)(const char*);
using FnXKeysymToKeycode = unsigned int (*)(XDisplayPtr, unsigned long);
using FnXTestFakeMotionEvent = int (*)(XDisplayPtr, int, int, int, unsigned long);
using FnXTestFakeButtonEvent = int (*)(XDisplayPtr, unsigned int, int, unsigned long);
using FnXTestFakeKeyEvent = int (*)(XDisplayPtr, unsigned int, int, unsigned long);

const char* mapQtKeyToXKeysymName(uint32_t qtKey)
{
    if (qtKey >= Qt::Key_F1 && qtKey <= Qt::Key_F12) {
        static const char* const fKeys[] = {"F1", "F2", "F3", "F4", "F5", "F6",
                                            "F7", "F8", "F9", "F10", "F11", "F12"};
        return fKeys[qtKey - Qt::Key_F1];
    }
    switch (qtKey) {
    case Qt::Key_Escape: return "Escape";
    case Qt::Key_Tab:
    case Qt::Key_Backtab: return "Tab";
    case Qt::Key_Backspace: return "BackSpace";
    case Qt::Key_Return: return "Return";
    case Qt::Key_Enter: return "KP_Enter";
    case Qt::Key_Insert: return "Insert";
    case Qt::Key_Delete: return "Delete";
    case Qt::Key_Home: return "Home";
    case Qt::Key_End: return "End";
    case Qt::Key_Left: return "Left";
    case Qt::Key_Up: return "Up";
    case Qt::Key_Right: return "Right";
    case Qt::Key_Down: return "Down";
    case Qt::Key_PageUp: return "Page_Up";
    case Qt::Key_PageDown: return "Page_Down";
    case Qt::Key_Shift: return "Shift_L";
    case Qt::Key_Control: return "Control_L";
    case Qt::Key_Alt: return "Alt_L";
    case Qt::Key_Meta:
    case Qt::Key_Super_L: return "Super_L";
    case Qt::Key_Super_R: return "Super_R";
    case Qt::Key_CapsLock: return "Caps_Lock";
    case Qt::Key_Space: return "space";
    case Qt::Key_Minus: return "minus";
    case Qt::Key_Equal: return "equal";
    case Qt::Key_Plus: return "plus";
    case Qt::Key_BracketLeft: return "bracketleft";
    case Qt::Key_Backslash: return "backslash";
    case Qt::Key_BracketRight: return "bracketright";
    case Qt::Key_Semicolon: return "semicolon";
    case Qt::Key_Apostrophe: return "apostrophe";
    case Qt::Key_Comma: return "comma";
    case Qt::Key_Period: return "period";
    case Qt::Key_Slash: return "slash";
    case Qt::Key_QuoteLeft: return "grave";
    default: return nullptr;
    }
}

class LinuxRemoteInputBackend final : public RemoteInputBackend
{
public:
    LinuxRemoteInputBackend()
    {
        const QString sessionType = qEnvironmentVariable("XDG_SESSION_TYPE").toLower();
        const bool waylandEnv = !qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY")
            || sessionType == QStringLiteral("wayland");

        if (tryInitXTest() && !waylandEnv) {
            caps_ = {true, false, QStringLiteral("Linux X11 (XTest)"),
                     QStringLiteral("支持 X11 桌面全键鼠远程操控。")};
            return;
        }

        if (waylandEnv && hasWaylandPortal()) {
            caps_ = {false, true, QStringLiteral("Linux Wayland (xdg-desktop-portal)"),
                     QStringLiteral("当前为 Wayland 桌面，系统要求手动授权远程输入或切换至 X11 (Xorg) 会话后再开启被控。")};
            if (x11Display_ != nullptr) {
                caps_.guidance += QStringLiteral("（检测到 XWayland 仅可控制兼容窗口，无法全局点按桌面任务栏。）");
            }
            return;
        }

        if (x11Display_ != nullptr) {
            caps_ = {true, true, QStringLiteral("Linux X11/XWayland (XTest)"),
                     QStringLiteral("若部分系统桌面区域无法点击，请在登录界面选择 Xorg (X11) 会话。")};
            return;
        }

        caps_ = {false, true, QStringLiteral("Linux Unavailable"),
                 QStringLiteral("未检测到 libXtst.so.6 或 Wayland 远程桌面接口；请安装 libxtst6 并使用 X11 会话。")};
    }

    ~LinuxRemoteInputBackend() override
    {
        releaseAllModifiers();
        if (x11Display_ && fnXCloseDisplay_) {
            fnXCloseDisplay_(x11Display_);
            x11Display_ = nullptr;
        }
    }

    RemoteInputCapabilities capabilities() const override
    {
        return caps_;
    }

    bool injectMouseMove(uint16_t normX, uint16_t normY, const QRect& screenRect) override
    {
        if (!x11Ready()) {
            return false;
        }
        const QPoint pt = normalizedToPixel(normX, normY, screenGeometry(screenRect));
        const int screen = fnXDefaultScreen_(x11Display_);
        fnXTestFakeMotionEvent_(x11Display_, screen, pt.x(), pt.y(), 0);
        fnXFlush_(x11Display_);
        return true;
    }

    bool injectMouseButton(uint16_t normX, uint16_t normY, const QRect& screenRect,
                           uint8_t button, bool pressed) override
    {
        if (!x11Ready()) {
            return false;
        }
        injectMouseMove(normX, normY, screenRect);
        unsigned int xButton = 1;
        if (button == 1) xButton = 1;
        else if (button == 2) xButton = 3; // Qt 右键对应 X11 Button 3
        else if (button == 3) xButton = 2; // Qt 中键对应 X11 Button 2
        else if (button == 4) xButton = 8;
        else if (button == 5) xButton = 9;
        else return false;

        fnXTestFakeButtonEvent_(x11Display_, xButton, pressed ? 1 : 0, 0);
        fnXFlush_(x11Display_);
        return true;
    }

    bool injectMouseWheel(uint16_t normX, uint16_t normY, const QRect& screenRect,
                          int16_t deltaX, int16_t deltaY) override
    {
        if (!x11Ready()) {
            return false;
        }
        injectMouseMove(normX, normY, screenRect);
        auto pulseButton = [this](unsigned int btn, int steps) {
            for (int i = 0; i < steps; ++i) {
                fnXTestFakeButtonEvent_(x11Display_, btn, 1, 0);
                fnXTestFakeButtonEvent_(x11Display_, btn, 0, 0);
            }
        };
        if (deltaY != 0) {
            const int steps = qBound(1, qAbs(static_cast<int>(deltaY)) / 120, 10);
            pulseButton(deltaY > 0 ? 4 : 5, steps);
        }
        if (deltaX != 0) {
            const int steps = qBound(1, qAbs(static_cast<int>(deltaX)) / 120, 10);
            pulseButton(deltaX > 0 ? 6 : 7, steps);
        }
        fnXFlush_(x11Display_);
        return true;
    }

    bool injectKey(uint32_t qtKey, uint16_t modifiers, bool pressed, bool autoRepeat,
                   const QString& text) override
    {
        Q_UNUSED(modifiers)
        Q_UNUSED(autoRepeat)
        if (!x11Ready()) {
            return false;
        }
        unsigned long keysym = 0;
        if (const char* name = mapQtKeyToXKeysymName(qtKey)) {
            keysym = fnXStringToKeysym_(name);
        } else if (qtKey >= Qt::Key_A && qtKey <= Qt::Key_Z) {
            const char str[2] = {static_cast<char>('a' + (qtKey - Qt::Key_A)), '\0'};
            keysym = fnXStringToKeysym_(str);
        } else if (qtKey >= Qt::Key_0 && qtKey <= Qt::Key_9) {
            const char str[2] = {static_cast<char>('0' + (qtKey - Qt::Key_0)), '\0'};
            keysym = fnXStringToKeysym_(str);
        } else if (!text.isEmpty()) {
            const uint32_t uc = text.at(0).unicode();
            keysym = uc < 0x80 ? uc : (0x01000000UL | uc);
        }
        if (keysym == 0) {
            return false;
        }
        const unsigned int keycode = fnXKeysymToKeycode_(x11Display_, keysym);
        if (keycode == 0) {
            return false;
        }
        fnXTestFakeKeyEvent_(x11Display_, keycode, pressed ? 1 : 0, 0);
        fnXFlush_(x11Display_);
        if (pressed) {
            heldKeycodes_.insert(keycode);
        } else {
            heldKeycodes_.remove(keycode);
        }
        return true;
    }

    void releaseAllModifiers() override
    {
        if (!x11Ready()) {
            heldKeycodes_.clear();
            return;
        }
        for (const unsigned int code : std::as_const(heldKeycodes_)) {
            fnXTestFakeKeyEvent_(x11Display_, code, 0, 0);
        }
        for (const char* sym : {"Shift_L", "Control_L", "Alt_L", "Super_L", "Super_R"}) {
            const unsigned long ks = fnXStringToKeysym_(sym);
            const unsigned int kc = ks ? fnXKeysymToKeycode_(x11Display_, ks) : 0;
            if (kc != 0) {
                fnXTestFakeKeyEvent_(x11Display_, kc, 0, 0);
            }
        }
        fnXFlush_(x11Display_);
        heldKeycodes_.clear();
    }

private:
    bool tryInitXTest()
    {
        libX11_.setFileName(QStringLiteral("X11"));
        libX11_.setFileNameAndVersion(QStringLiteral("X11"), 6);
        libXtst_.setFileName(QStringLiteral("Xtst"));
        libXtst_.setFileNameAndVersion(QStringLiteral("Xtst"), 6);
        if (!libX11_.load()) {
            libX11_.setFileName(QStringLiteral("libX11.so.6"));
            libX11_.load();
        }
        if (!libXtst_.load()) {
            libXtst_.setFileName(QStringLiteral("libXtst.so.6"));
            libXtst_.load();
        }
        if (!libX11_.isLoaded() || !libXtst_.isLoaded()) {
            return false;
        }

        fnXOpenDisplay_ = reinterpret_cast<FnXOpenDisplay>(libX11_.resolve("XOpenDisplay"));
        fnXCloseDisplay_ = reinterpret_cast<FnXCloseDisplay>(libX11_.resolve("XCloseDisplay"));
        fnXFlush_ = reinterpret_cast<FnXFlush>(libX11_.resolve("XFlush"));
        fnXDefaultScreen_ = reinterpret_cast<FnXDefaultScreen>(libX11_.resolve("XDefaultScreen"));
        fnXDisplayWidth_ = reinterpret_cast<FnXDisplayWidth>(libX11_.resolve("XDisplayWidth"));
        fnXDisplayHeight_ = reinterpret_cast<FnXDisplayHeight>(libX11_.resolve("XDisplayHeight"));
        fnXStringToKeysym_ = reinterpret_cast<FnXStringToKeysym>(libX11_.resolve("XStringToKeysym"));
        fnXKeysymToKeycode_ = reinterpret_cast<FnXKeysymToKeycode>(libX11_.resolve("XKeysymToKeycode"));
        fnXTestFakeMotionEvent_ =
            reinterpret_cast<FnXTestFakeMotionEvent>(libXtst_.resolve("XTestFakeMotionEvent"));
        fnXTestFakeButtonEvent_ =
            reinterpret_cast<FnXTestFakeButtonEvent>(libXtst_.resolve("XTestFakeButtonEvent"));
        fnXTestFakeKeyEvent_ =
            reinterpret_cast<FnXTestFakeKeyEvent>(libXtst_.resolve("XTestFakeKeyEvent"));

        if (!fnXOpenDisplay_ || !fnXCloseDisplay_ || !fnXFlush_ || !fnXDefaultScreen_
            || !fnXStringToKeysym_ || !fnXKeysymToKeycode_
            || !fnXTestFakeMotionEvent_ || !fnXTestFakeButtonEvent_ || !fnXTestFakeKeyEvent_) {
            return false;
        }
        x11Display_ = fnXOpenDisplay_(nullptr);
        return x11Display_ != nullptr;
    }

    bool hasWaylandPortal() const
    {
        QDBusInterface iface(QStringLiteral("org.freedesktop.portal.Desktop"),
                             QStringLiteral("/org/freedesktop/portal/desktop"),
                             QStringLiteral("org.freedesktop.portal.RemoteDesktop"),
                             QDBusConnection::sessionBus());
        return iface.isValid();
    }

    bool x11Ready() const
    {
        return x11Display_ != nullptr && fnXTestFakeMotionEvent_ != nullptr;
    }

    QLibrary libX11_;
    QLibrary libXtst_;
    XDisplayPtr x11Display_ = nullptr;
    FnXOpenDisplay fnXOpenDisplay_ = nullptr;
    FnXCloseDisplay fnXCloseDisplay_ = nullptr;
    FnXFlush fnXFlush_ = nullptr;
    FnXDefaultScreen fnXDefaultScreen_ = nullptr;
    FnXDisplayWidth fnXDisplayWidth_ = nullptr;
    FnXDisplayHeight fnXDisplayHeight_ = nullptr;
    FnXStringToKeysym fnXStringToKeysym_ = nullptr;
    FnXKeysymToKeycode fnXKeysymToKeycode_ = nullptr;
    FnXTestFakeMotionEvent fnXTestFakeMotionEvent_ = nullptr;
    FnXTestFakeButtonEvent fnXTestFakeButtonEvent_ = nullptr;
    FnXTestFakeKeyEvent fnXTestFakeKeyEvent_ = nullptr;
    QSet<unsigned int> heldKeycodes_;
    RemoteInputCapabilities caps_;
};
} // namespace

std::unique_ptr<RemoteInputBackend> RemoteInputBackend::create()
{
    return std::make_unique<LinuxRemoteInputBackend>();
}

#endif
