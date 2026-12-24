/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "remoteinputbackend.h"

#ifdef Q_OS_MACOS

#include <ApplicationServices/ApplicationServices.h>

namespace {
class MacRemoteInputBackend final : public RemoteInputBackend
{
public:
    RemoteInputCapabilities capabilities() const override
    {
        const bool trusted = AXIsProcessTrusted();
        return {trusted, !trusted, QStringLiteral("macOS CoreGraphics"),
                trusted ? QStringLiteral("已授予辅助功能权限，可接收远程控制。")
                        : QStringLiteral("请在“系统设置 → 隐私与安全性 → 辅助功能”中允许 qTox 控制电脑。")};
    }

    bool injectMouseMove(uint16_t normX, uint16_t normY, const QRect& screenRect) override
    {
        const QPoint pt = normalizedToPixel(normX, normY, screenGeometry(screenRect));
        CGEventRef ev = CGEventCreateMouseEvent(nullptr, kCGEventMouseMoved,
                                                CGPointMake(pt.x(), pt.y()), kCGMouseButtonLeft);
        if (!ev) return false;
        CGEventPost(kCGHIDEventTap, ev);
        CFRelease(ev);
        return true;
    }

    bool injectMouseButton(uint16_t normX, uint16_t normY, const QRect& screenRect,
                           uint8_t button, bool pressed) override
    {
        const QPoint pt = normalizedToPixel(normX, normY, screenGeometry(screenRect));
        CGEventType type = kCGEventNull;
        CGMouseButton cgBtn = kCGMouseButtonLeft;
        if (button == 1) {
            type = pressed ? kCGEventLeftMouseDown : kCGEventLeftMouseUp;
            cgBtn = kCGMouseButtonLeft;
        } else if (button == 2) {
            type = pressed ? kCGEventRightMouseDown : kCGEventRightMouseUp;
            cgBtn = kCGMouseButtonRight;
        } else {
            type = pressed ? kCGEventOtherMouseDown : kCGEventOtherMouseUp;
            cgBtn = kCGMouseButtonCenter;
        }
        CGEventRef ev = CGEventCreateMouseEvent(nullptr, type, CGPointMake(pt.x(), pt.y()), cgBtn);
        if (!ev) return false;
        CGEventPost(kCGHIDEventTap, ev);
        CFRelease(ev);
        return true;
    }

    bool injectMouseWheel(uint16_t normX, uint16_t normY, const QRect& screenRect,
                          int16_t deltaX, int16_t deltaY) override
    {
        injectMouseMove(normX, normY, screenRect);
        CGEventRef ev = CGEventCreateScrollWheelEvent(nullptr, kCGScrollEventUnitPixel, 2,
                                                      deltaY / 10, deltaX / 10);
        if (!ev) return false;
        CGEventPost(kCGHIDEventTap, ev);
        CFRelease(ev);
        return true;
    }

    bool injectKey(uint32_t qtKey, uint16_t modifiers, bool pressed, bool autoRepeat,
                   const QString& text) override
    {
        Q_UNUSED(qtKey)
        Q_UNUSED(modifiers)
        Q_UNUSED(autoRepeat)
        if (text.isEmpty()) return false;
        CGEventRef ev = CGEventCreateKeyboardEvent(nullptr, 0, pressed);
        if (!ev) return false;
        const QString single = text.left(4);
        CGEventKeyboardSetUnicodeString(ev, single.size(),
                                        reinterpret_cast<const UniChar*>(single.utf16()));
        CGEventPost(kCGHIDEventTap, ev);
        CFRelease(ev);
        return true;
    }

    void releaseAllModifiers() override {}
};
} // namespace

std::unique_ptr<RemoteInputBackend> RemoteInputBackend::create()
{
    return std::make_unique<MacRemoteInputBackend>();
}

#endif
