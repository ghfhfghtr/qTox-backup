/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "remoteinputbackend.h"

#ifdef Q_OS_ANDROID

#include <QJniObject>

namespace {
class AndroidRemoteInputBackend final : public RemoteInputBackend
{
public:
    RemoteInputCapabilities capabilities() const override
    {
        // 安卓端作为控制端触控电脑桌面可直接使用；若要接收电脑反控手机，需系统开启无障碍服务。
        const bool accessible = QJniObject::callStaticMethod<jboolean>(
            "io/github/qtox/android/MobilePlatform", "isRemoteAccessibilityEnabled", "()Z");
        return {accessible, !accessible, QStringLiteral("Android Accessibility"),
                accessible ? QStringLiteral("Android 无障碍远程控制服务已就绪。")
                           : QStringLiteral("Android 端可触控操作对方电脑；若需被电脑操控手机，请在系统无障碍中开启 qTox 远程协助权限。")};
    }

    bool injectMouseMove(uint16_t, uint16_t, const QRect&) override
    {
        return false;
    }

    bool injectMouseButton(uint16_t normX, uint16_t normY, const QRect& screenRect,
                           uint8_t button, bool pressed) override
    {
        if (button != 1 || pressed) {
            return false;
        }
        const QPoint pt = normalizedToPixel(normX, normY, screenGeometry(screenRect));
        return QJniObject::callStaticMethod<jboolean>(
            "io/github/qtox/android/MobilePlatform", "injectRemoteTap", "(II)Z", pt.x(), pt.y());
    }

    bool injectMouseWheel(uint16_t normX, uint16_t normY, const QRect& screenRect,
                          int16_t deltaX, int16_t deltaY) override
    {
        const QPoint pt = normalizedToPixel(normX, normY, screenGeometry(screenRect));
        return QJniObject::callStaticMethod<jboolean>(
            "io/github/qtox/android/MobilePlatform", "injectRemoteScroll", "(IIII)Z",
            pt.x(), pt.y(), static_cast<jint>(deltaX), static_cast<jint>(deltaY));
    }

    bool injectKey(uint32_t, uint16_t, bool pressed, bool, const QString& text) override
    {
        if (!pressed || text.isEmpty()) {
            return false;
        }
        const QJniObject jText = QJniObject::fromString(text);
        return QJniObject::callStaticMethod<jboolean>(
            "io/github/qtox/android/MobilePlatform", "injectRemoteText",
            "(Ljava/lang/String;)Z", jText.object<jstring>());
    }

    void releaseAllModifiers() override {}
};
} // namespace

std::unique_ptr<RemoteInputBackend> RemoteInputBackend::create()
{
    return std::make_unique<AndroidRemoteInputBackend>();
}

#elif !defined(Q_OS_WIN) && !defined(Q_OS_LINUX) && !defined(Q_OS_MACOS)

std::unique_ptr<RemoteInputBackend> RemoteInputBackend::create()
{
    class NoopBackend final : public RemoteInputBackend {
    public:
        RemoteInputCapabilities capabilities() const override
        {
            return {false, true, QStringLiteral("Unsupported"), QStringLiteral("当前平台暂不支持接收远程输入")};
        }
        bool injectMouseMove(uint16_t, uint16_t, const QRect&) override { return false; }
        bool injectMouseButton(uint16_t, uint16_t, const QRect&, uint8_t, bool) override { return false; }
        bool injectMouseWheel(uint16_t, uint16_t, const QRect&, int16_t, int16_t) override { return false; }
        bool injectKey(uint32_t, uint16_t, bool, bool, const QString&) override { return false; }
        void releaseAllModifiers() override {}
    };
    return std::make_unique<NoopBackend>();
}

#endif
