/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "chatbackgroundlayer.h"
#include <QEvent>
#include <QPainter>
#include <QSplitter>
#include <QTimer>
#include <QWidget>

class ChatBackgroundSurface final : public QWidget
{
public:
    ChatBackgroundSurface(ChatBackgroundLayer& layer_, QWidget* parent)
        : QWidget(parent), layer(layer_)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
    }
protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        layer.paint(this, &painter);
    }
private:
    ChatBackgroundLayer& layer;
};

ChatBackgroundLayer::ChatBackgroundLayer(QWidget* owner_)
    : QObject(owner_), owner(owner_)
{
    body = new ChatBackgroundSurface(*this, owner_);
    body->setObjectName(QStringLiteral("chatBackgroundBody"));
    watch(owner_);
    sync();
}

ChatBackgroundLayer::~ChatBackgroundLayer()
{
    for (const auto& widget : watched) if (widget) widget->removeEventFilter(this);
    delete gutter.data();
    delete margin.data();
    delete body.data();
}

void ChatBackgroundLayer::watch(QWidget* widget)
{
    if (!widget) return;
    for (const auto& existing : watched) if (existing == widget) return;
    watched.append(widget);
    widget->installEventFilter(this);
}

void ChatBackgroundLayer::setPixmap(const QPixmap& value)
{
    pixmap = value;
    sync();
}

QRect ChatBackgroundLayer::globalCanvasRect() const
{
    if (!owner) return {};
    QRect canvas(owner->mapToGlobal(QPoint()), owner->size());
    if (handle) {
        const QRect gap(handle->mapToGlobal(QPoint()), handle->size());
        if (gap.left() <= canvas.left() && gap.right() >= canvas.left() - 64)
            canvas.setLeft(gap.left());
    }
    return canvas;
}

void ChatBackgroundLayer::sync()
{
    if (!owner || !body) return;
    QWidget* nextHandle = nullptr;
    QWidget* branch = owner;
    for (QWidget* parent = owner->parentWidget(); parent; branch = parent, parent = parent->parentWidget()) {
        watch(parent);
        auto* splitter = qobject_cast<QSplitter*>(parent);
        if (splitter && splitter->orientation() == Qt::Horizontal) {
            const int index = splitter->indexOf(branch);
            if (index > 0) nextHandle = splitter->handle(index);
            break;
        }
    }
    if (handle != nextHandle) {
        delete gutter.data();
        handle = nextHandle;
        if (handle) {
            // 挂在把手内部，不挂在 splitter 上；鼠标事件穿透给原把手。
            gutter = new ChatBackgroundSurface(*this, handle);
            gutter->setObjectName(QStringLiteral("chatBackgroundGutter"));
            watch(handle);
        }
    }
    QWidget* nextMarginHost = owner->parentWidget();
    if (qobject_cast<QSplitter*>(nextMarginHost)) nextMarginHost = nullptr;
    if (marginHost != nextMarginHost) {
        delete margin.data();
        marginHost = nextMarginHost;
        if (marginHost) {
            margin = new ChatBackgroundSurface(*this, marginHost);
            margin->setObjectName(QStringLiteral("chatBackgroundMargins"));
        }
    }
    body->setGeometry(owner->rect());
    body->lower();
    const bool visible = owner->isVisible() && !pixmap.isNull();
    body->setVisible(visible);
    body->update();
    if (auto* surface = margin.data(); surface && marginHost) {
        surface->setGeometry(marginHost->rect());
        surface->lower();
        surface->setVisible(visible);
        surface->update();
    }
    if (auto* surface = gutter.data(); surface && handle) {
        surface->setGeometry(handle->rect());
        surface->setVisible(visible);
        if (visible) surface->raise();
        surface->update();
    }
}

bool ChatBackgroundLayer::eventFilter(QObject* object, QEvent* event)
{
    if (object == owner && event->type() == QEvent::Show) sync();
    if (object == owner && event->type() == QEvent::Hide) {
        if (gutter) gutter->hide(); // 切换会话后立即撤掉旧群/旧好友的背景条。
        if (margin) margin->hide();
    }
    switch (event->type()) {
    case QEvent::Show:
    case QEvent::Resize:
    case QEvent::Move:
    case QEvent::ParentChange:
    case QEvent::LayoutRequest:
    case QEvent::Hide:
        if (!pending) {
            pending = true;
            QTimer::singleShot(0, this, [this] { pending = false; sync(); });
        }
        break;
    default: break;
    }
    return QObject::eventFilter(object, event);
}

void ChatBackgroundLayer::paint(QWidget* surface, QPainter* painter) const
{
    if (pixmap.isNull() || !owner || !owner->isVisible()) return;
    QRectF canvas(globalCanvasRect());
    canvas.translate(-surface->mapToGlobal(QPoint()));
    if (canvas.isEmpty()) return;
    painter->setClipRect(canvas, Qt::IntersectClip);
    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    // 两个绘制面使用相同画布和 cover 比例，分隔条处不会重新缩放或重启图案。
    const qreal factor = qMax(canvas.width() / pixmap.width(), canvas.height() / pixmap.height());
    QRectF destination(QPointF(), QSizeF(pixmap.size()) * factor);
    destination.moveCenter(canvas.center());
    painter->drawPixmap(destination, pixmap, QRectF(pixmap.rect()));
}
