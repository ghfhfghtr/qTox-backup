/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "remoteinputbackend.h"

#ifdef Q_OS_WIN

#include <QSet>
#include <windows.h>

namespace {

int virtualDesktopNormalizedX(int pixelX)
{
    const int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int vw = qMax(2, GetSystemMetrics(SM_CXVIRTUALSCREEN));
    const qint64 rel = static_cast<qint64>(qBound(0, pixelX - vx, vw - 1));
    return static_cast<int>((rel * 65535LL + ((vw - 1) / 2)) / (vw - 1));
}

int virtualDesktopNormalizedY(int pixelY)
{
    const int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int vh = qMax(2, GetSystemMetrics(SM_CYVIRTUALSCREEN));
    const qint64 rel = static_cast<qint64>(qBound(0, pixelY - vy, vh - 1));
    return static_cast<int>((rel * 65535LL + ((vh - 1) / 2)) / (vh - 1));
}

WORD mapQtKeyToVirtualKey(uint32_t qtKey, bool* isExtended)
{
    if (isExtended) {
        *isExtended = false;
    }
    auto ext = [&](WORD vk) {
        if (isExtended) {
            *isExtended = true;
        }
        return vk;
    };

    if (qtKey >= Qt::Key_A && qtKey <= Qt::Key_Z) {
        return static_cast<WORD>('A' + (qtKey - Qt::Key_A));
    }
    if (qtKey >= Qt::Key_0 && qtKey <= Qt::Key_9) {
        return static_cast<WORD>('0' + (qtKey - Qt::Key_0));
    }
    if (qtKey >= Qt::Key_F1 && qtKey <= Qt::Key_F24) {
        return static_cast<WORD>(VK_F1 + (qtKey - Qt::Key_F1));
    }

    switch (qtKey) {
    case Qt::Key_Escape: return VK_ESCAPE;
    case Qt::Key_Tab:
    case Qt::Key_Backtab: return VK_TAB;
    case Qt::Key_Backspace: return VK_BACK;
    case Qt::Key_Return: return VK_RETURN;
    case Qt::Key_Enter: return ext(VK_RETURN);
    case Qt::Key_Insert: return ext(VK_INSERT);
    case Qt::Key_Delete: return ext(VK_DELETE);
    case Qt::Key_Pause: return VK_PAUSE;
    case Qt::Key_Print: return ext(VK_SNAPSHOT);
    case Qt::Key_Home: return ext(VK_HOME);
    case Qt::Key_End: return ext(VK_END);
    case Qt::Key_Left: return ext(VK_LEFT);
    case Qt::Key_Up: return ext(VK_UP);
    case Qt::Key_Right: return ext(VK_RIGHT);
    case Qt::Key_Down: return ext(VK_DOWN);
    case Qt::Key_PageUp: return ext(VK_PRIOR);
    case Qt::Key_PageDown: return ext(VK_NEXT);
    case Qt::Key_Shift: return VK_SHIFT;
    case Qt::Key_Control: return VK_CONTROL;
    case Qt::Key_Alt: return VK_MENU;
    case Qt::Key_Meta:
    case Qt::Key_Super_L: return ext(VK_LWIN);
    case Qt::Key_Super_R: return ext(VK_RWIN);
    case Qt::Key_CapsLock: return VK_CAPITAL;
    case Qt::Key_NumLock: return ext(VK_NUMLOCK);
    case Qt::Key_ScrollLock: return VK_SCROLL;
    case Qt::Key_Menu: return ext(VK_APPS);
    case Qt::Key_Space: return VK_SPACE;
    case Qt::Key_Minus: return VK_OEM_MINUS;
    case Qt::Key_Equal:
    case Qt::Key_Plus: return VK_OEM_PLUS;
    case Qt::Key_BracketLeft: return VK_OEM_4;
    case Qt::Key_Backslash: return VK_OEM_5;
    case Qt::Key_BracketRight: return VK_OEM_6;
    case Qt::Key_Semicolon: return VK_OEM_1;
    case Qt::Key_Apostrophe: return VK_OEM_7;
    case Qt::Key_Comma: return VK_OEM_COMMA;
    case Qt::Key_Period: return VK_OEM_PERIOD;
    case Qt::Key_Slash: return VK_OEM_2;
    case Qt::Key_QuoteLeft: return VK_OEM_3;
    default: return 0;
    }
}

class WinRemoteInputBackend final : public RemoteInputBackend
{
public:
    ~WinRemoteInputBackend() override
    {
        releaseAllModifiers();
    }

    RemoteInputCapabilities capabilities() const override
    {
        return {true, false, QStringLiteral("Windows SendInput"),
                QStringLiteral("支持桌面全键鼠控制；系统 UAC 管理员提权弹窗与安全桌面受 Windows 安全隔离保护。")};
    }

    QRect screenGeometry(const QRect& captureRegion) const override
    {
        if (captureRegion.isValid() && captureRegion.width() > 0 && captureRegion.height() > 0) {
            return captureRegion;
        }
        // Windows SendInput 使用物理像素虚拟桌面，回退基准须与高 DPI 物理分辨率一致
        const int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
        const int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
        const int vw = qMax(2, GetSystemMetrics(SM_CXVIRTUALSCREEN));
        const int vh = qMax(2, GetSystemMetrics(SM_CYVIRTUALSCREEN));
        return QRect(vx, vy, vw, vh);
    }

    bool injectMouseMove(uint16_t normX, uint16_t normY, const QRect& screenRect) override
    {
        const QPoint pt = normalizedToPixel(normX, normY, screenGeometry(screenRect));
        INPUT input{};
        input.type = INPUT_MOUSE;
        input.mi.dx = virtualDesktopNormalizedX(pt.x());
        input.mi.dy = virtualDesktopNormalizedY(pt.y());
        input.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
        return SendInput(1, &input, sizeof(INPUT)) == 1;
    }

    bool injectMouseButton(uint16_t normX, uint16_t normY, const QRect& screenRect,
                           uint8_t button, bool pressed) override
    {
        const QPoint pt = normalizedToPixel(normX, normY, screenGeometry(screenRect));
        INPUT inputs[2]{};
        inputs[0].type = INPUT_MOUSE;
        inputs[0].mi.dx = virtualDesktopNormalizedX(pt.x());
        inputs[0].mi.dy = virtualDesktopNormalizedY(pt.y());
        inputs[0].mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;

        inputs[1].type = INPUT_MOUSE;
        inputs[1].mi.dx = inputs[0].mi.dx;
        inputs[1].mi.dy = inputs[0].mi.dy;
        switch (button) {
        case 1:
            inputs[1].mi.dwFlags = pressed ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
            break;
        case 2:
            inputs[1].mi.dwFlags = pressed ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP;
            break;
        case 3:
            inputs[1].mi.dwFlags = pressed ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP;
            break;
        case 4:
            inputs[1].mi.dwFlags = pressed ? MOUSEEVENTF_XDOWN : MOUSEEVENTF_XUP;
            inputs[1].mi.mouseData = XBUTTON1;
            break;
        case 5:
            inputs[1].mi.dwFlags = pressed ? MOUSEEVENTF_XDOWN : MOUSEEVENTF_XUP;
            inputs[1].mi.mouseData = XBUTTON2;
            break;
        default:
            return false;
        }
        return SendInput(2, inputs, sizeof(INPUT)) == 2;
    }

    bool injectMouseWheel(uint16_t normX, uint16_t normY, const QRect& screenRect,
                          int16_t deltaX, int16_t deltaY) override
    {
        injectMouseMove(normX, normY, screenRect);
        UINT count = 0;
        INPUT inputs[2]{};
        if (deltaY != 0) {
            inputs[count].type = INPUT_MOUSE;
            inputs[count].mi.dwFlags = MOUSEEVENTF_WHEEL;
            inputs[count].mi.mouseData = static_cast<DWORD>(deltaY);
            ++count;
        }
        if (deltaX != 0) {
            inputs[count].type = INPUT_MOUSE;
            inputs[count].mi.dwFlags = MOUSEEVENTF_HWHEEL;
            inputs[count].mi.mouseData = static_cast<DWORD>(deltaX);
            ++count;
        }
        if (count == 0) {
            return true;
        }
        return SendInput(count, inputs, sizeof(INPUT)) == count;
    }

    bool injectKey(uint32_t qtKey, uint16_t modifiers, bool pressed, bool autoRepeat,
                   const QString& text) override
    {
        Q_UNUSED(autoRepeat)
        const bool hasShortcutMod = (modifiers & (0x02 | 0x04 | 0x08)) != 0; // Ctrl / Alt / Meta
        bool extended = false;
        const WORD vk = mapQtKeyToVirtualKey(qtKey, &extended);

        if (vk != 0) {
            INPUT input{};
            input.type = INPUT_KEYBOARD;
            input.ki.wVk = vk;
            input.ki.wScan = static_cast<WORD>(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
            input.ki.dwFlags = (pressed ? 0 : KEYEVENTF_KEYUP) | (extended ? KEYEVENTF_EXTENDEDKEY : 0);
            if (pressed) {
                heldVKeys.insert(vk);
            } else {
                heldVKeys.remove(vk);
            }
            return SendInput(1, &input, sizeof(INPUT)) == 1;
        }

        // 中文/多语言字符直接走 KEYEVENTF_UNICODE，不依赖目标端输入法状态
        if (!hasShortcutMod && pressed && !text.isEmpty()) {
            const std::wstring utf16 = text.toStdWString();
            bool ok = true;
            for (wchar_t ch : utf16) {
                INPUT seq[2]{};
                seq[0].type = INPUT_KEYBOARD;
                seq[0].ki.wScan = static_cast<WORD>(ch);
                seq[0].ki.dwFlags = KEYEVENTF_UNICODE;
                seq[1].type = INPUT_KEYBOARD;
                seq[1].ki.wScan = static_cast<WORD>(ch);
                seq[1].ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
                ok &= (SendInput(2, seq, sizeof(INPUT)) == 2);
            }
            return ok;
        }
        return false;
    }

    void releaseAllModifiers() override
    {
        QList<WORD> toRelease = heldVKeys.values();
        for (WORD standardMod : {WORD(VK_SHIFT), WORD(VK_CONTROL), WORD(VK_MENU), WORD(VK_LWIN), WORD(VK_RWIN)}) {
            if (!toRelease.contains(standardMod)) {
                toRelease.append(standardMod);
            }
        }
        for (WORD vk : toRelease) {
            INPUT input{};
            input.type = INPUT_KEYBOARD;
            input.ki.wVk = vk;
            input.ki.wScan = static_cast<WORD>(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
            input.ki.dwFlags = KEYEVENTF_KEYUP;
            if (vk == VK_LWIN || vk == VK_RWIN) {
                input.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
            }
            SendInput(1, &input, sizeof(INPUT));
        }
        heldVKeys.clear();
    }

private:
    QSet<WORD> heldVKeys;
};
} // namespace

std::unique_ptr<RemoteInputBackend> RemoteInputBackend::create()
{
    return std::make_unique<WinRemoteInputBackend>();
}

#endif
