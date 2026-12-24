/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "edgehotzone.h"
#include <QApplication>
#include <QCursor>
#include <QPointer>
#include <QTimer>
#include <QWidget>
struct EdgeHotZone::Priv
{
    QPointer<QWidget> window;
    QTimer timer;
    Qt::Edge edge = Qt::LeftEdge;
    int thickness = 6;
    bool armed = true;
    bool inside = false;
    std::function<bool()> guard;
};
EdgeHotZone::EdgeHotZone(QWidget* window, QObject* parent) : QObject(parent), d(std::make_unique<Priv>())
{
    d->window = window;
    d->timer.setInterval(40);
    connect(&d->timer, &QTimer::timeout, this, &EdgeHotZone::poll);
}
EdgeHotZone::~EdgeHotZone() = default;
void EdgeHotZone::setEdge(Qt::Edge edge) { d->edge = edge; }
void EdgeHotZone::setThickness(int pixels) { d->thickness = qMax(1, pixels); }
void EdgeHotZone::setEnabled(bool enabled)
{
    d->inside = true; // 开启时须先离开热区再进入，避免光标未移动却立刻反向展开。
    if (enabled) d->timer.start(); else d->timer.stop();
}
bool EdgeHotZone::isEnabled() const { return d->timer.isActive(); }
void EdgeHotZone::setArmed(bool armed) { d->armed = armed; }
void EdgeHotZone::setGuard(std::function<bool()> guard) { d->guard = std::move(guard); }
void EdgeHotZone::poll()
{
    auto* window = d->window.data();
    if (!window || !window->isVisible() || window->isMinimized() || !window->isActiveWindow()
        || !d->armed || (d->guard && !d->guard()) || QApplication::activePopupWidget()) {
        d->inside = false;
        return;
    }
    const QPoint point = window->mapFromGlobal(QCursor::pos());
    bool hit = window->rect().contains(point);
    switch (d->edge) {
    case Qt::LeftEdge: hit = hit && point.x() < d->thickness; break;
    case Qt::RightEdge: hit = hit && point.x() >= window->width() - d->thickness; break;
    case Qt::TopEdge: hit = hit && point.y() < d->thickness; break;
    case Qt::BottomEdge: hit = hit && point.y() >= window->height() - d->thickness; break;
    }
    if (hit && !d->inside) emit entered();
    d->inside = hit;
}
