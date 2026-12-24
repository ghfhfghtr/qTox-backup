/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#pragma once

#include <QColor>
#include <QEvent>
#include <QMouseEvent>
#include <QPointF>
#include <QRect>
#include <QtGlobal>
#include <QPainter>
#include <QSlider>
#include <QStyle>
#include <QStyleOptionSlider>

// 圆形手柄水平滑杆。QSS 的 border-radius 在不同平台的 QSlider 子控件几何
// 计算不一致，Windows 上只给 width 会把 handle 拉高，视觉上变成方形。
// 这里完全自绘手柄，并自行处理鼠标命中与拖动，保证视觉圆点、点击位置和
// 拖动锚点三者在所有平台上完全一致。
class RoundHandleSlider final : public QSlider
{
public:
    explicit RoundHandleSlider(QWidget* parent = nullptr) : QSlider(Qt::Horizontal, parent)
    {
        setAttribute(Qt::WA_Hover, true);
        setMouseTracking(true);
    }

    void setRoundSliderColors(const QColor& track, const QColor& active, const QColor& handle,
                              const QColor& hover, const QColor& pressed, const QColor& disabled)
    {
        trackColor = track;
        activeColor = active;
        handleColor = handle;
        hoverColor = hover;
        pressedColor = pressed;
        disabledColor = disabled;
        update();
    }

    void setRoundSliderScale(qreal factor)
    {
        scaleFactor = factor > 0 ? factor : 1.0;
        updateGeometry();
        update();
    }

    QSize sizeHint() const override
    {
        return QSlider::sizeHint().expandedTo(QSize(qRound(180 * scaleFactor), qRound(26 * scaleFactor)));
    }

    QSize minimumSizeHint() const override
    {
        return QSlider::minimumSizeHint().expandedTo(QSize(qRound(80 * scaleFactor), qRound(26 * scaleFactor)));
    }

protected:
    bool event(QEvent* event) override
    {
        switch (event->type()) {
        case QEvent::HoverEnter:
        case QEvent::HoverMove:
        case QEvent::HoverLeave:
        case QEvent::EnabledChange:
            update();
            break;
        default:
            break;
        }
        return QSlider::event(event);
    }

    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() != Qt::LeftButton) {
            QSlider::mousePressEvent(event);
            return;
        }

        const QRect groove = grooveRect();
        const int diameter = handleDiameter();
        const QPointF pos = event->position();
        const int handleX = handleXForValue(sliderPosition());
        const QRectF handle(handleX, groove.center().y() - qreal(diameter) / 2.0,
                            diameter, diameter);

        if (handle.contains(pos)) {
            // 点在圆点上：保留抓握偏移，拖动时圆点不会跳到光标中心。
            dragOffset = pos.x() - (handleX + qreal(diameter) / 2.0);
        } else {
            // 点在槽上：与 QSlider 一致，圆点跳到点击位置后开始拖动。
            const int wantedHandleX = qRound(pos.x() - qreal(diameter) / 2.0);
            setSliderPosition(valueForHandleX(wantedHandleX));
            dragOffset = 0.0;
        }

        setSliderDown(true);
        emit sliderPressed();
        event->accept();
    }

    void mouseMoveEvent(QMouseEvent* event) override
    {
        if (!isSliderDown() || !(event->buttons() & Qt::LeftButton)) {
            QSlider::mouseMoveEvent(event);
            return;
        }

        const int diameter = handleDiameter();
        const int wantedCenter = qRound(event->position().x() - dragOffset);
        const int wantedHandleX = wantedCenter - diameter / 2;
        const int newValue = valueForHandleX(wantedHandleX);
        if (newValue != sliderPosition()) {
            setSliderPosition(newValue);
            emit sliderMoved(newValue);
        }
        event->accept();
    }

    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (event->button() != Qt::LeftButton) {
            QSlider::mouseReleaseEvent(event);
            return;
        }

        if (isSliderDown()) {
            setSliderDown(false);
            dragOffset = 0.0;
            emit sliderReleased();
        }
        event->accept();
    }

    void paintEvent(QPaintEvent* /*event*/) override
    {
        const QRect groove = grooveRect();
        if (groove.width() <= 0 || height() <= 0) return;

        const int diameter = handleDiameter();
        const QStyleOptionSlider option = styleOption();
        const int handleX = handleXForValue(sliderPosition());

        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setPen(Qt::NoPen);

        const bool enabled = isEnabled();
        const qreal radius = groove.height() / 2.0;

        painter.setBrush(enabled ? trackColor : disabledColor);
        painter.drawRoundedRect(groove, radius, radius);

        QRect active = groove;
        if (option.upsideDown)
            active.setLeft(handleX + diameter / 2);
        else
            active.setRight(handleX + diameter / 2);
        if (active.width() > 0) {
            painter.save();
            painter.setClipRect(groove);
            painter.setBrush(enabled ? activeColor : disabledColor);
            painter.drawRoundedRect(active, radius, radius);
            painter.restore();
        }

        const QRectF handle(handleX, groove.center().y() - qreal(diameter) / 2.0,
                            diameter, diameter);
        if (!enabled)
            painter.setBrush(disabledColor);
        else if (isSliderDown())
            painter.setBrush(pressedColor);
        else if (underMouse())
            painter.setBrush(hoverColor);
        else
            painter.setBrush(handleColor);
        painter.drawEllipse(handle);
    }

private:
    int handleDiameter() const
    {
        return qMax(8, qRound(20 * scaleFactor));
    }

    int grooveHeight() const
    {
        return qMax(4, qRound(10 * scaleFactor));
    }

    QRect grooveRect() const
    {
        const int margin = handleDiameter() / 2;
        QRect groove = rect().adjusted(margin, 0, -margin, 0);
        if (height() <= 0) return groove;
        groove.setHeight(qMin(grooveHeight(), height()));
        groove.moveTop((height() - groove.height()) / 2);
        return groove;
    }

    QStyleOptionSlider styleOption() const
    {
        QStyleOptionSlider option;
        initStyleOption(&option);
        return option;
    }

    int span() const
    {
        return qMax(0, grooveRect().width() - handleDiameter());
    }

    int handleXForValue(int value) const
    {
        const QRect groove = grooveRect();
        const QStyleOptionSlider option = styleOption();
        return groove.left()
               + QStyle::sliderPositionFromValue(minimum(), maximum(), value,
                                                 span(), option.upsideDown);
    }

    int valueForHandleX(int handleX) const
    {
        const QRect groove = grooveRect();
        const QStyleOptionSlider option = styleOption();
        const int position = qBound(0, handleX - groove.left(), span());
        return QStyle::sliderValueFromPosition(minimum(), maximum(), position,
                                               span(), option.upsideDown);
    }

    qreal scaleFactor{1.0};
    qreal dragOffset{0.0};
    QColor trackColor{QColor(Qt::gray)};
    QColor activeColor{QColor(Qt::blue)};
    QColor handleColor{QColor(Qt::white)};
    QColor hoverColor{QColor(Qt::white)};
    QColor pressedColor{QColor(Qt::white)};
    QColor disabledColor{QColor(Qt::gray)};
};
