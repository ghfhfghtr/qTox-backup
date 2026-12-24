/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <QGuiApplication>
#include <QPoint>
#include <QRect>
#include <QScreen>
#include <QString>
#include <QtGlobal>

#include <cstdint>
#include <memory>

struct RemoteInputCapabilities {
    bool supportsInjection = false;
    bool requiresUserGuidance = false;
    QString backendName;
    QString guidance;
};

// 跨平台远端键鼠输入注入抽象基类
class RemoteInputBackend
{
public:
    virtual ~RemoteInputBackend() = default;

    static std::unique_ptr<RemoteInputBackend> create();

    virtual RemoteInputCapabilities capabilities() const = 0;

    // 计算当前共享捕获区域对应的桌面坐标范围（多屏与单屏统一归一化基准）
    virtual QRect screenGeometry(const QRect& captureRegion) const
    {
        if (captureRegion.isValid() && captureRegion.width() > 0 && captureRegion.height() > 0) {
            return captureRegion;
        }
        if (const QScreen* primary = QGuiApplication::primaryScreen()) {
            return primary->geometry();
        }
        return QRect(0, 0, 1920, 1080);
    }

    static QPoint normalizedToPixel(uint16_t normX, uint16_t normY, const QRect& rect)
    {
        const QRect safe = (rect.isValid() && rect.width() > 0 && rect.height() > 0)
            ? rect
            : QRect(0, 0, 1920, 1080);
        const qint64 x = safe.x() + (static_cast<qint64>(normX) * qMax(1, safe.width() - 1)) / 65535;
        const qint64 y = safe.y() + (static_cast<qint64>(normY) * qMax(1, safe.height() - 1)) / 65535;
        return QPoint(static_cast<int>(x), static_cast<int>(y));
    }

    virtual bool injectMouseMove(uint16_t normX, uint16_t normY, const QRect& screenRect) = 0;
    virtual bool injectMouseButton(uint16_t normX, uint16_t normY, const QRect& screenRect,
                                   uint8_t button, bool pressed) = 0;
    virtual bool injectMouseWheel(uint16_t normX, uint16_t normY, const QRect& screenRect,
                                  int16_t deltaX, int16_t deltaY) = 0;
    virtual bool injectKey(uint32_t qtKey, uint16_t modifiers, bool pressed, bool autoRepeat,
                           const QString& text) = 0;
    virtual void releaseAllModifiers() = 0;
};
