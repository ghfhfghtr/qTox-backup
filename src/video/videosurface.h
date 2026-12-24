/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "src/video/videosource.h"

#include <QElapsedTimer>
#include <QPointF>
#include <QTimer>
#include <QWidget>

#include <atomic>
#include <cstdint>
#include <memory>

class VideoSurface : public QWidget
{
    Q_OBJECT

public:
    explicit VideoSurface(QPixmap avatar_, QWidget* parent = nullptr, bool expanding_ = false);
    VideoSurface(const QPixmap& avatar_, VideoSource* source_, QWidget* parent = nullptr);
    ~VideoSurface() override;

    bool isExpanding() const;
    void setFitEntireFrame(bool enabled);
    bool isFitEntireFrame() const;
    void setRemoteInputEnabled(bool enabled);
    bool isRemoteInputEnabled() const;
    bool mapPointToNormalized(const QPointF& widgetPos, uint16_t& normX, uint16_t& normY,
                              bool clampToBounds = false) const;
    void setPreviewAutoFit(bool enabled);
    void setSource(VideoSource* src);
    QRect getBoundingRect() const;
    float getRatio() const;
    void setAvatar(const QPixmap& pixmap);
    QPixmap getAvatar() const;

signals:
    void ratioChanged();
    void boundaryChanged();
    void remoteMouseMoved(uint16_t normX, uint16_t normY);
    void remoteMouseButton(uint16_t normX, uint16_t normY, uint8_t button, bool pressed);
    void remoteMouseWheel(uint16_t normX, uint16_t normY, int16_t deltaX, int16_t deltaY);
    void remoteKeyEvent(uint32_t qtKey, uint16_t modifiers, bool pressed, bool autoRepeat,
                        const QString& text);
    void remoteFocusLost();

protected:
    void subscribe();
    void unsubscribe();

    void paintEvent(QPaintEvent* event) final;
    void resizeEvent(QResizeEvent* event) final;
    bool eventFilter(QObject* object, QEvent* event) override;
    bool event(QEvent* event) override;
    void showEvent(QShowEvent* event) final;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
    void inputMethodEvent(QInputMethodEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;

private slots:
    void onNewFrameAvailable(const std::shared_ptr<VideoFrame>& newFrame);
    void onSourceStopped();

private:
    void recalculateBounds();
    void fitPreviewHeight();
    void lock();
    void unlock();

    QRect boundingRect;
    VideoSource* source;
    std::shared_ptr<VideoFrame> lastFrame;
    std::atomic_bool frameLock;
    uint8_t hasSubscribed;
    QPixmap avatar;
    QPixmap cachedScaledAvatar;
    qint64 cachedAvatarCacheKey = 0;
    QSize cachedAvatarTargetSize;
    qreal cachedAvatarDpr = 0.0;
    float ratio;
    bool expanding;
    bool fitEntireFrame = false;
    bool remoteInputEnabled = false;
    bool previewAutoFit = false;
    int previousMinimumHeight = 0;
    int previousMaximumHeight = QWIDGETSIZE_MAX;

    QTimer touchLongPressTimer;
    QPointF touchStartPos;
    QPointF touchLastTwoFingerCenter;
    bool touchActive = false;
    bool touchMoved = false;
    bool touchLongPressTriggered = false;
    bool touchTwoFingerActive = false;
    QElapsedTimer touchTapTimer;
};
