/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <QPainter>
#include <QPushButton>
#include <QSvgRenderer>

// Paint vectors into the widget painter, including any graphics-view transform.
class SvgIconButton : public QPushButton
{
public:
    explicit SvgIconButton(QWidget* parent = nullptr) : QPushButton(parent) {}

    void setSvgIcon(const QString& path)
    {
        if (path == iconPath) return;
        iconPath = path;
        renderer.load(path);
        update();
    }

protected:
    void paintEvent(QPaintEvent* event) override
    {
        QPushButton::paintEvent(event);
        if (!renderer.isValid()) return;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QSize size = iconSize();
        const QRectF bounds((width() - size.width()) / 2.0, (height() - size.height()) / 2.0,
                            size.width(), size.height());
        renderer.render(&painter, bounds);
    }

private:
    QString iconPath;
    QSvgRenderer renderer;
};
