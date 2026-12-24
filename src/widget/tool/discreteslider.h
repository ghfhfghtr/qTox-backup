/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <QPainter>
#include "src/widget/style.h"
#include <QSlider>
#include <QStyle>
#include <QStyleOptionSlider>
#include <QStringList>
#include <QtMath>
#include <utility>

// 离散档位滑杆：刻度与标签使用实际滑块行程，同样适用于其他分档设置。
class DiscreteSlider final : public QSlider
{
public:
    explicit DiscreteSlider(QWidget* parent = nullptr) : QSlider(Qt::Horizontal, parent)
    {
        setSingleStep(1);
        setPageStep(1);
        setTracking(true);
    }

    void setTickLabels(QStringList labels)
    {
        tickLabels = std::move(labels);
        updateGeometry();
        update();
    }

    QSize sizeHint() const override
    {
        return QSlider::sizeHint().expandedTo(QSize(220, 2 * QFontMetrics(Style::getFont(Style::Font::Medium)).height() + qRound(40 * Style::uiScaleFactor())));
    }

protected:
    void paintEvent(QPaintEvent* event) override
    {
        QSlider::paintEvent(event);
        if (orientation() != Qt::Horizontal || maximum() <= minimum()) return;
        QStyleOptionSlider option;
        initStyleOption(&option);
        const QRect groove = style()->subControlRect(QStyle::CC_Slider, &option,
                                                     QStyle::SC_SliderGroove, this);
        const QRect handle = style()->subControlRect(QStyle::CC_Slider, &option,
                                                     QStyle::SC_SliderHandle, this);
        const int span = qMax(0, groove.width() - handle.width());
        const int start = groove.left() + handle.width() / 2;
        QPainter painter(this);
        painter.setFont(Style::getFont(Style::Font::Medium));
        const qreal factor=Style::uiScaleFactor();
        painter.setPen(palette().color(isEnabled() ? QPalette::Active : QPalette::Disabled,
                                       QPalette::WindowText));
        const int y = groove.center().y() + qRound(13 * factor);
        // 空间不足时均匀减少文字，刻度始终逐档显示，当前比例另由设置页完整显示。
        int widest = 1;
        for (const QString& label : tickLabels)
            widest = qMax(widest, QFontMetrics(Style::getFont(Style::Font::Medium)).horizontalAdvance(label) + qRound(6 * factor));
        const int stride = qMax(1, qCeil(qreal(widest) * (maximum() - minimum())
                                        / qMax(1, span)));
        for (int value = minimum(); value <= maximum(); ++value) {
            const int x = start + QStyle::sliderPositionFromValue(minimum(), maximum(), value,
                                                                 span, option.upsideDown);
            painter.drawLine(x, y, x, y + qRound(4 * factor));
            const int index = value - minimum();
            const int last = maximum() - minimum();
            if (index >= tickLabels.size()) continue;
            if (index != 0 && index != last
                && (index % stride != 0 || last - index < stride)) continue;
            const QString& label = tickLabels[index];
            const int w = QFontMetrics(Style::getFont(Style::Font::Medium)).horizontalAdvance(label);
            const int left = qBound(0, x - w / 2, qMax(0, width() - w));
            painter.drawText(QRect(left, y + qRound(5 * factor), w, QFontMetrics(Style::getFont(Style::Font::Medium)).height()),
                             Qt::AlignHCenter | Qt::AlignTop, label);
        }
    }

private:
    QStringList tickLabels;
};
