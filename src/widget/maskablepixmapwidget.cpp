/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "maskablepixmapwidget.h"
#include "src/widget/tool/statusdotstyle.h"

#include <QApplication>
#include <QDebug>
#include <QPainter>
#include <QPainterPath>
#include <QStyle>
#include <QResizeEvent>

#include <utility>

#include "src/widget/style.h"

/**
 * @var QPixmap* MaskablePixmapWidget::renderTarget
 * @brief pointer to dynamically call the constructor.
 */

MaskablePixmapWidget::MaskablePixmapWidget(QWidget* parent, QSize size, QString maskName_)
    : QLabel("", parent)
    , renderTarget(nullptr)
    , maskName(std::move(maskName_))
    , clickable(false)
{
    setSize(size);
}

MaskablePixmapWidget::~MaskablePixmapWidget()
{
    delete renderTarget;
}

void MaskablePixmapWidget::setClickable(bool clickable_)
{
    clickable = clickable_;

    if (clickable) {
        setCursor(Qt::PointingHandCursor);
    } else {
        unsetCursor();
    }
}

void MaskablePixmapWidget::setPixmap(const QPixmap& pmap)
{
    if (pmap.isNull()) {
        return;
    }

    unscaled = pmap;
    pixmapDirty = true;
    updatePixmap();
    update();
}

QPixmap MaskablePixmapWidget::getPixmap() const
{
    const_cast<MaskablePixmapWidget*>(this)->updatePixmap();
    return renderTarget ? *renderTarget : QPixmap();
}

void MaskablePixmapWidget::setSize(QSize size)
{
    setFixedSize(size);
    updatePixmap();
    update();
}

void MaskablePixmapWidget::resizeEvent(QResizeEvent* event)
{
    QLabel::resizeEvent(event);
    // 全局缩放通过布局改变控件尺寸时，同步重建画布与遮罩。
    updatePixmap();
    update();
}

void MaskablePixmapWidget::mousePressEvent(QMouseEvent* event)
{
    std::ignore = event;
    if (clickable) {
        emit clicked();
    }
}

void MaskablePixmapWidget::setStatusIndicator(Status::Status status)
{
    setProperty("qtoxAvatarStatus", static_cast<int>(status));
    update();
}

void MaskablePixmapWidget::paintEvent(QPaintEvent* event)
{
    // 隐藏控件可能尚未收到 resize 事件，跨屏后 DPR 也可能变化，绘制前核对缓存。
    updatePixmap();
    // Bypass QLabel::paintEvent so that the stylesheet rendering path
    // (QStyleSheetStyle) cannot distort the already-masked pixmap.
    if (renderTarget && !renderTarget->isNull()) {
        QPainter p(this);
        p.drawPixmap(0, 0, *renderTarget);
    } else {
        QLabel::paintEvent(event);
    }
    const auto status = property("qtoxAvatarStatus");
    if (status.isValid()) {
        // 与侧栏共用状态灯绘制；绘于头像之上，不受头像遮罩裁切。
        const int side = qMin(width(), height());
        const int diameter = qMax(6, qRound(side * 0.25));
        const qreal dpr = devicePixelRatioF();
        QImage dot = StatusDot::render(qRound(diameter * dpr),
            static_cast<Status::Status>(status.toInt()));
        dot.setDevicePixelRatio(dpr);
        QPainter painter(this);
        painter.drawImage(QPointF((width() + side) / 2.0 - diameter,
                                  (height() + side) / 2.0 - diameter), dot);
    }
}

void MaskablePixmapWidget::updatePixmap()
{
    if (unscaled.isNull()) {
        return;
    }
    const qreal dpr = devicePixelRatioF();
    const QSize targetSize(qMax(1, qRound(width() * dpr)),
                           qMax(1, qRound(height() * dpr)));
    if (!pixmapDirty && renderTarget && renderTarget->size() == targetSize
        && renderTarget->devicePixelRatio() == dpr && renderedLogicalSize == size()) return;
    if (!renderTarget || renderTarget->size() != targetSize
        || renderTarget->devicePixelRatio() != dpr) {
        delete renderTarget;
        renderTarget = new QPixmap(targetSize);
        renderTarget->setDevicePixelRatio(dpr);
    }
    renderTarget->fill(Qt::transparent);

    // 实际布局即使暂时给出长方形，也只在正中的正方形内绘制头像和遮罩。
    const qreal side = qMin(width(), height());
    const int physicalSide = qMax(1, qRound(side * dpr));
    const QPointF origin((width() - side) / 2, (height() - side) / 2);
    const QRectF destination(origin, QSizeF(side, side));
    const int sourceSide = qMin(unscaled.width(), unscaled.height());
    const QRect source((unscaled.width() - sourceSide) / 2,
                       (unscaled.height() - sourceSide) / 2, sourceSide, sourceSide);
    const QImage smoothAvatar = unscaled.toImage()
                                    .copy(source)
                                    .scaled(physicalSide, physicalSide, Qt::IgnoreAspectRatio,
                                            Qt::SmoothTransformation);

    QPainter painter(renderTarget);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter.drawImage(destination, smoothAvatar, QRectF(smoothAvatar.rect()));
    const QPixmap sourceMask(maskName);
    if (!sourceMask.isNull()) {
        mask = sourceMask.scaled(physicalSide, physicalSide, Qt::IgnoreAspectRatio,
                                 Qt::SmoothTransformation);
        mask.setDevicePixelRatio(dpr);
        painter.setCompositionMode(QPainter::CompositionMode_DestinationIn);
        painter.drawPixmap(destination, mask, QRectF(mask.rect()));
    }
    painter.end();
    renderedLogicalSize = size();
    pixmapDirty = false;
    // 自绘组件不再调用 QLabel::setPixmap，避免标签尺寸提示反过来干扰头像布局。
}
