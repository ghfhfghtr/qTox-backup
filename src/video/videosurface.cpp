/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "videosurface.h"

#include "src/friendlist.h"
#include "src/video/videoframe.h"
#include "src/widget/friendwidget.h"
#include "src/widget/style.h"

#include <QDebug>
#include <QEvent>
#include <QFocusEvent>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTouchEvent>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <utility>

namespace {
float getSizeRatio(const QSize size)
{
    return size.width() / static_cast<float>(size.height());
}
} // namespace

/**
 * @var std::atomic_bool VideoSurface::frameLock
 * @brief Fast lock for lastFrame.
 */
VideoSurface::VideoSurface(QPixmap avatar_, QWidget* parent, bool expanding_)
    : QWidget{parent}
    , source{nullptr}
    , frameLock{false}
    , hasSubscribed{0}
    , avatar{std::move(avatar_)}
    , ratio{1.0f}
    , expanding{expanding_}
{
    touchLongPressTimer.setSingleShot(true);
    touchLongPressTimer.setInterval(520);
    connect(&touchLongPressTimer, &QTimer::timeout, this, [this] {
        if (!remoteInputEnabled || !touchActive || touchMoved || touchTwoFingerActive) {
            return;
        }
        uint16_t nx = 0;
        uint16_t ny = 0;
        if (mapPointToNormalized(touchStartPos, nx, ny, true)) {
            touchLongPressTriggered = true;
            emit remoteMouseButton(nx, ny, 2, true);
            emit remoteMouseButton(nx, ny, 2, false);
        }
    });
    recalculateBounds();
}

VideoSurface::VideoSurface(const QPixmap& avatar_, VideoSource* source_, QWidget* parent)
    : VideoSurface(avatar_, parent)
{
    setSource(source_);
}

VideoSurface::~VideoSurface()
{
    if (previewAutoFit) setPreviewAutoFit(false);
    unsubscribe();
}

void VideoSurface::setPreviewAutoFit(bool enabled)
{
    auto* host = parentWidget();
    if (!host || previewAutoFit == enabled) return;
    previewAutoFit = enabled;
    if (enabled) {
        previousMinimumHeight = host->minimumHeight();
        previousMaximumHeight = host->maximumHeight();
        host->installEventFilter(this);
        if (!lastFrame) ratio = 16.0f / 9.0f;
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        fitPreviewHeight();
    } else {
        host->removeEventFilter(this);
        host->setMinimumHeight(previousMinimumHeight);
        host->setMaximumHeight(previousMaximumHeight);
    }
    recalculateBounds();
}

void VideoSurface::fitPreviewHeight()
{
    if (!previewAutoFit || !parentWidget() || ratio <= 0) return;
    auto* host = parentWidget();
    const int height = qMax(1, qRound(host->contentsRect().width() / ratio));
    if (host->minimumHeight() != height || host->maximumHeight() != height)
        host->setFixedHeight(height);
}

bool VideoSurface::eventFilter(QObject* object, QEvent* event)
{
    if (object == parentWidget() && (event->type() == QEvent::Resize || event->type() == QEvent::Show))
        fitPreviewHeight();
    return QWidget::eventFilter(object, event);
}

bool VideoSurface::isExpanding() const
{
    return expanding;
}

void VideoSurface::setFitEntireFrame(bool enabled)
{
    if (fitEntireFrame == enabled) {
        return;
    }
    fitEntireFrame = enabled;
    lock();
    if (lastFrame) {
        const QSize sz = lastFrame->getSourceDimensions().size();
        if (sz.width() > 0 && sz.height() > 0) {
            ratio = getSizeRatio(sz);
        }
    }
    unlock();
    recalculateBounds();
    emit boundaryChanged();
}

bool VideoSurface::isFitEntireFrame() const
{
    return fitEntireFrame;
}

void VideoSurface::setRemoteInputEnabled(bool enabled)
{
    if (remoteInputEnabled == enabled) {
        return;
    }
    remoteInputEnabled = enabled;
    setMouseTracking(enabled);
    setAttribute(Qt::WA_AcceptTouchEvents, enabled);
    setAttribute(Qt::WA_InputMethodEnabled, enabled);
    setFocusPolicy(enabled ? Qt::StrongFocus : Qt::NoFocus);
    // 远程操控保持标准本地箭头光标，避免十字线干扰点击直觉
    setCursor(Qt::ArrowCursor);
    recalculateBounds();
    update();
    if (!enabled) {
        touchLongPressTimer.stop();
        touchActive = false;
        touchTwoFingerActive = false;
    } else {
        setFocus(Qt::MouseFocusReason);
    }
}

bool VideoSurface::isRemoteInputEnabled() const
{
    return remoteInputEnabled;
}

bool VideoSurface::mapPointToNormalized(const QPointF& widgetPos, uint16_t& normX,
                                          uint16_t& normY, bool clampToBounds) const
{
    if (boundingRect.isEmpty()) {
        return false;
    }
    const QRectF bounds(boundingRect);
    if (!clampToBounds && !bounds.contains(widgetPos)) {
        return false;
    }
    const qreal clampedX = std::clamp(widgetPos.x(), bounds.left(), bounds.right());
    const qreal clampedY = std::clamp(widgetPos.y(), bounds.top(), bounds.bottom());
    const qreal relX = (bounds.width() > 1.0) ? (clampedX - bounds.left()) / bounds.width() : 0.0;
    const qreal relY = (bounds.height() > 1.0) ? (clampedY - bounds.top()) / bounds.height() : 0.0;
    normX = static_cast<uint16_t>(std::clamp(qRound(relX * 65535.0), 0, 65535));
    normY = static_cast<uint16_t>(std::clamp(qRound(relY * 65535.0), 0, 65535));
    return true;
}

/**
 * @brief Update source.
 * @note nullptr is a valid option.
 * @param src source to set.
 *
 * Unsubscribe from old source and subscribe to new.
 */
void VideoSurface::setSource(VideoSource* src)
{
    if (source == src)
        return;

    unsubscribe();
    source = src;
    subscribe();
}

QRect VideoSurface::getBoundingRect() const
{
    QRect bRect = boundingRect;
    bRect.setBottomRight(QPoint(boundingRect.bottom() + 1, boundingRect.right() + 1));
    return boundingRect;
}

float VideoSurface::getRatio() const
{
    return ratio;
}

void VideoSurface::setAvatar(const QPixmap& pixmap)
{
    avatar = pixmap;
    cachedScaledAvatar = QPixmap();
    cachedAvatarCacheKey = 0;
    update();
}

QPixmap VideoSurface::getAvatar() const
{
    return avatar;
}

void VideoSurface::subscribe()
{
    if ((source != nullptr) && hasSubscribed++ == 0) {
        source->subscribe();
        connect(source, &VideoSource::frameAvailable, this, &VideoSurface::onNewFrameAvailable);
        connect(source, &VideoSource::sourceStopped, this, &VideoSurface::onSourceStopped);
    }
}

void VideoSurface::unsubscribe()
{
    if ((source == nullptr) || hasSubscribed == 0)
        return;

    if (--hasSubscribed != 0)
        return;

    lock();
    lastFrame.reset();
    unlock();

    ratio = previewAutoFit ? 16.0f / 9.0f : 1.0f;
    recalculateBounds();
    emit ratioChanged();
    emit boundaryChanged();

    disconnect(source, &VideoSource::frameAvailable, this, &VideoSurface::onNewFrameAvailable);
    disconnect(source, &VideoSource::sourceStopped, this, &VideoSurface::onSourceStopped);
    source->unsubscribe();
}

void VideoSurface::onNewFrameAvailable(const std::shared_ptr<VideoFrame>& newFrame)
{
    QSize newSize;

    lock();
    lastFrame = newFrame;
    newSize = lastFrame->getSourceDimensions().size();
    unlock();

    const float newRatio = getSizeRatio(newSize);

    if (!qFuzzyCompare(newRatio, ratio) && isVisible()) {
        ratio = newRatio;
        recalculateBounds();
        emit ratioChanged();
        emit boundaryChanged();
    }

    update();
}

void VideoSurface::onSourceStopped()
{
    // If the source's stream is on hold, just revert back to the avatar view
    lastFrame.reset();
    update();
}

void VideoSurface::paintEvent(QPaintEvent* event)
{
    std::ignore = event;
    lock();

    QPainter painter(this);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    if (previewAutoFit && !lastFrame) {
        painter.fillRect(rect(), palette().color(QPalette::Base));
        painter.setPen(palette().color(QPalette::Text));
        painter.drawText(rect(), Qt::AlignCenter, tr("等待摄像头画面"));
        unlock();
        return;
    }
    painter.fillRect(painter.viewport(), Qt::black);
    if (lastFrame) {
#ifdef Q_OS_ANDROID
        const QSize originalSize = lastFrame->getSourceDimensions().size();
        const QSize fittedSize = originalSize.scaled(rect().size(), Qt::KeepAspectRatio);
        const QImage frame = lastFrame->toQImage(fittedSize);
#else
        const QSize logicalSize = boundingRect.isEmpty() ? rect().size() : boundingRect.size();
        const QSize targetSize = logicalSize * devicePixelRatioF();
        const QImage frame = lastFrame->toQImage(targetSize);
#endif
        if (frame.isNull())
            lastFrame.reset();
        QRectF sourceRect = frame.rect();
#ifndef Q_OS_ANDROID
        if (expanding && !fitEntireFrame && !remoteInputEnabled && !frame.isNull()
            && !boundingRect.isEmpty()) {
            const qreal targetRatio = qreal(boundingRect.width()) / boundingRect.height();
            const qreal sourceRatio = qreal(frame.width()) / frame.height();
            if (sourceRatio > targetRatio) {
                sourceRect.setWidth(frame.height() * targetRatio);
                sourceRect.moveLeft((frame.width() - sourceRect.width()) / 2);
            } else {
                sourceRect.setHeight(frame.width() / targetRatio);
                sourceRect.moveTop((frame.height() - sourceRect.height()) / 2);
            }
        }
        if (remoteInputEnabled || fitEntireFrame) {
            painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
        }
        painter.drawImage(QRectF(boundingRect), frame, sourceRect, Qt::NoFormatConversion);
#else
        if (!frame.isNull() && !boundingRect.isEmpty()) {
            const QSizeF size = QSizeF(frame.size()).scaled(boundingRect.size(), Qt::KeepAspectRatio);
            const QRectF target(QPointF(boundingRect.center().x() - size.width() / 2,
                                        boundingRect.center().y() - size.height() / 2), size);
            painter.drawImage(target, frame, sourceRect, Qt::NoFormatConversion);
        }
#endif
    } else {
        QPixmap drawnAvatar = avatar;

        if (drawnAvatar.isNull())
            drawnAvatar = Style::scaleSvgImage(":/img/contact_dark.svg", boundingRect.width(),
                                               boundingRect.height());

        if (!drawnAvatar.isNull()) {
            // 避免把 48/64px 小缩略图硬拉满 450px 屏幕造成马赛克，同时按物理像素做 SmoothTransformation 圆形抗锯齿重采样
            const int minBound = qMin(boundingRect.width(), boundingRect.height());
            const int srcMin = qMax(1, qMin(drawnAvatar.width(), drawnAvatar.height()));
            const int maxDisplaySide = qBound(120, qRound(srcMin * 2.5), 260);
            const int side = qMax(1, qMin(qRound(minBound * 0.78), maxDisplaySide));
            const qreal dpr = qMax<qreal>(1.0, devicePixelRatioF());
            const QSize targetLogical(side, side);
            const qint64 key = drawnAvatar.cacheKey();
            if (cachedScaledAvatar.isNull() || cachedAvatarCacheKey != key
                || cachedAvatarTargetSize != targetLogical || !qFuzzyCompare(cachedAvatarDpr, dpr)) {
                const int physSide = qMax(1, qRound(side * dpr));
                const QImage srcImg = drawnAvatar.toImage();
                const int sq = qMin(srcImg.width(), srcImg.height());
                const QImage cropped = srcImg.copy((srcImg.width() - sq) / 2,
                                                   (srcImg.height() - sq) / 2, sq, sq);
                const QImage smooth = cropped.scaled(physSide, physSide, Qt::IgnoreAspectRatio,
                                                     Qt::SmoothTransformation);
                QPixmap circular(physSide, physSide);
                circular.setDevicePixelRatio(dpr);
                circular.fill(Qt::transparent);
                QPainter ap(&circular);
                ap.setRenderHint(QPainter::Antialiasing, true);
                ap.setRenderHint(QPainter::SmoothPixmapTransform, true);
                QPainterPath clip;
                clip.addEllipse(QRectF(0, 0, side, side));
                ap.setClipPath(clip);
                ap.drawImage(QRectF(0, 0, side, side), smooth, QRectF(smooth.rect()));
                ap.setClipping(false);
                ap.setPen(QPen(QColor(255, 255, 255, 38), 1.5));
                ap.drawEllipse(QRectF(1, 1, side - 2, side - 2));
                ap.end();
                cachedScaledAvatar = circular;
                cachedAvatarCacheKey = key;
                cachedAvatarTargetSize = targetLogical;
                cachedAvatarDpr = dpr;
            }
            const QRect avatarRect(boundingRect.left() + (boundingRect.width() - side) / 2,
                                   boundingRect.top() + (boundingRect.height() - side) / 2,
                                   side, side);
            painter.setRenderHint(QPainter::Antialiasing, true);
            painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
            painter.drawPixmap(avatarRect, cachedScaledAvatar);
        }
    }

    unlock();
}

void VideoSurface::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    recalculateBounds();
    emit boundaryChanged();
}

void VideoSurface::showEvent(QShowEvent* e)
{
    std::ignore = e;
    // emit ratioChanged();
}

void VideoSurface::recalculateBounds()
{
    fitPreviewHeight();
    if (expanding && !fitEntireFrame && !remoteInputEnabled) {
        boundingRect = contentsRect();
    } else {
        QPoint pos;
        QSize size;
        const QSize usableSize = contentsRect().size();
        const float safeRatio = (ratio > 0.05f) ? ratio : 16.0f / 9.0f;
        const int possibleWidth = qRound(usableSize.height() * safeRatio);

        if (possibleWidth > usableSize.width())
            size = QSize(usableSize.width(), qMax(1, qRound(usableSize.width() / safeRatio)));
        else
            size = QSize(qMax(1, possibleWidth), usableSize.height());

        pos.setX(width() / 2 - size.width() / 2);
        pos.setY(height() / 2 - size.height() / 2);
        boundingRect.setRect(pos.x(), pos.y(), size.width(), size.height());
    }

    update();
}

namespace {
uint8_t qtMouseButtonToCode(Qt::MouseButton btn)
{
    switch (btn) {
    case Qt::LeftButton:
        return 1;
    case Qt::RightButton:
        return 2;
    case Qt::MiddleButton:
        return 3;
    case Qt::BackButton:
        return 4;
    case Qt::ForwardButton:
        return 5;
    default:
        return 0;
    }
}

uint16_t qtModifiersToMask(Qt::KeyboardModifiers mods)
{
    uint16_t mask = 0;
    if (mods.testFlag(Qt::ShiftModifier)) {
        mask |= 0x01;
    }
    if (mods.testFlag(Qt::ControlModifier)) {
        mask |= 0x02;
    }
    if (mods.testFlag(Qt::AltModifier)) {
        mask |= 0x04;
    }
    if (mods.testFlag(Qt::MetaModifier)) {
        mask |= 0x08;
    }
    return mask;
}
} // namespace

bool VideoSurface::event(QEvent* ev)
{
    if (remoteInputEnabled) {
        if (ev->type() == QEvent::KeyPress || ev->type() == QEvent::KeyRelease) {
            auto* keyEv = static_cast<QKeyEvent*>(ev);
            if (keyEv->key() == Qt::Key_Tab || keyEv->key() == Qt::Key_Backtab) {
                if (ev->type() == QEvent::KeyPress) {
                    keyPressEvent(keyEv);
                } else {
                    keyReleaseEvent(keyEv);
                }
                return true;
            }
        } else if (ev->type() == QEvent::TouchBegin || ev->type() == QEvent::TouchUpdate
                   || ev->type() == QEvent::TouchEnd) {
            auto* touchEv = static_cast<QTouchEvent*>(ev);
            const auto& points = touchEv->points();
            if (points.size() >= 2) {
                QPointF center;
                for (const auto& pt : points) {
                    center += pt.position();
                }
                center /= static_cast<qreal>(points.size());
                if (ev->type() == QEvent::TouchBegin || !touchTwoFingerActive) {
                    touchTwoFingerActive = true;
                    touchLongPressTimer.stop();
                    touchLastTwoFingerCenter = center;
                } else if (ev->type() == QEvent::TouchUpdate) {
                    const QPointF delta = center - touchLastTwoFingerCenter;
                    touchLastTwoFingerCenter = center;
                    uint16_t nx = 0;
                    uint16_t ny = 0;
                    if (mapPointToNormalized(center, nx, ny, true) && std::abs(delta.y()) >= 1.0) {
                        const int16_t wheelY = static_cast<int16_t>(
                            std::clamp(qRound(delta.y() * 4.0), -480, 480));
                        const int16_t wheelX = static_cast<int16_t>(
                            std::clamp(qRound(delta.x() * 4.0), -480, 480));
                        emit remoteMouseWheel(nx, ny, wheelX, wheelY);
                    }
                }
                if (ev->type() == QEvent::TouchEnd) {
                    touchTwoFingerActive = false;
                    touchActive = false;
                }
                ev->accept();
                return true;
            }
            if (points.size() == 1) {
                const QPointF pos = points.first().position();
                uint16_t nx = 0;
                uint16_t ny = 0;
                if (ev->type() == QEvent::TouchBegin) {
                    touchActive = true;
                    touchMoved = false;
                    touchLongPressTriggered = false;
                    touchTwoFingerActive = false;
                    touchStartPos = pos;
                    touchLongPressTimer.start();
                    if (mapPointToNormalized(pos, nx, ny, true)) {
                        emit remoteMouseMoved(nx, ny);
                    }
                } else if (ev->type() == QEvent::TouchUpdate && touchActive) {
                    if ((pos - touchStartPos).manhattanLength() > 12.0) {
                        touchMoved = true;
                        touchLongPressTimer.stop();
                    }
                    if (mapPointToNormalized(pos, nx, ny, true)) {
                        emit remoteMouseMoved(nx, ny);
                    }
                } else if (ev->type() == QEvent::TouchEnd) {
                    touchLongPressTimer.stop();
                    if (touchActive && !touchMoved && !touchLongPressTriggered && !touchTwoFingerActive
                        && mapPointToNormalized(pos, nx, ny, true)) {
                        emit remoteMouseMoved(nx, ny);
                        emit remoteMouseButton(nx, ny, 1, true);
                        emit remoteMouseButton(nx, ny, 1, false);
                    }
                    touchActive = false;
                }
                ev->accept();
                return true;
            }
        }
    }
    return QWidget::event(ev);
}

void VideoSurface::mouseMoveEvent(QMouseEvent* event)
{
    if (remoteInputEnabled && event->source() == Qt::MouseEventNotSynthesized) {
        uint16_t nx = 0;
        uint16_t ny = 0;
        const bool dragging = event->buttons() != Qt::NoButton;
        if (mapPointToNormalized(event->position(), nx, ny, dragging)) {
            emit remoteMouseMoved(nx, ny);
        }
        event->accept();
        return;
    }
    QWidget::mouseMoveEvent(event);
}

void VideoSurface::mousePressEvent(QMouseEvent* event)
{
    if (remoteInputEnabled && event->source() == Qt::MouseEventNotSynthesized) {
        setFocus(Qt::MouseFocusReason);
        uint16_t nx = 0;
        uint16_t ny = 0;
        const uint8_t code = qtMouseButtonToCode(event->button());
        if (code != 0 && mapPointToNormalized(event->position(), nx, ny, false)) {
            emit remoteMouseButton(nx, ny, code, true);
            event->accept();
            return;
        }
    }
    QWidget::mousePressEvent(event);
}

void VideoSurface::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (remoteInputEnabled && event->source() == Qt::MouseEventNotSynthesized) {
        mousePressEvent(event);
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}

void VideoSurface::mouseReleaseEvent(QMouseEvent* event)
{
    if (remoteInputEnabled && event->source() == Qt::MouseEventNotSynthesized) {
        uint16_t nx = 0;
        uint16_t ny = 0;
        const uint8_t code = qtMouseButtonToCode(event->button());
        if (code != 0 && mapPointToNormalized(event->position(), nx, ny, true)) {
            emit remoteMouseButton(nx, ny, code, false);
            event->accept();
            return;
        }
    }
    QWidget::mouseReleaseEvent(event);
}

void VideoSurface::wheelEvent(QWheelEvent* event)
{
    if (remoteInputEnabled) {
        uint16_t nx = 0;
        uint16_t ny = 0;
        if (mapPointToNormalized(event->position(), nx, ny, true)) {
            const QPoint angle = event->angleDelta();
            const int16_t dx = static_cast<int16_t>(std::clamp(angle.x(), -1200, 1200));
            const int16_t dy = static_cast<int16_t>(std::clamp(angle.y(), -1200, 1200));
            if (dx != 0 || dy != 0) {
                emit remoteMouseWheel(nx, ny, dx, dy);
            }
            event->accept();
            return;
        }
    }
    QWidget::wheelEvent(event);
}

void VideoSurface::keyPressEvent(QKeyEvent* event)
{
    if (remoteInputEnabled) {
        emit remoteKeyEvent(static_cast<uint32_t>(event->key()), qtModifiersToMask(event->modifiers()),
                            true, event->isAutoRepeat(), event->text());
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void VideoSurface::keyReleaseEvent(QKeyEvent* event)
{
    if (remoteInputEnabled) {
        emit remoteKeyEvent(static_cast<uint32_t>(event->key()), qtModifiersToMask(event->modifiers()),
                            false, event->isAutoRepeat(), event->text());
        event->accept();
        return;
    }
    QWidget::keyReleaseEvent(event);
}

void VideoSurface::inputMethodEvent(QInputMethodEvent* event)
{
    if (remoteInputEnabled && !event->commitString().isEmpty()) {
        const QString committed = event->commitString();
        emit remoteKeyEvent(0, 0, true, false, committed);
        emit remoteKeyEvent(0, 0, false, false, committed);
        event->accept();
        return;
    }
    QWidget::inputMethodEvent(event);
}

void VideoSurface::focusOutEvent(QFocusEvent* event)
{
    if (remoteInputEnabled) {
        emit remoteFocusLost();
    }
    QWidget::focusOutEvent(event);
}

void VideoSurface::lock()
{
    // Fast lock
    bool expected = false;
    while (!frameLock.compare_exchange_weak(expected, true))
        expected = false;
}

void VideoSurface::unlock()
{
    frameLock = false;
}
