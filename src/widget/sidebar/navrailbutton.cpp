/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "navrailbutton.h"
#include "countbadge.h"
#include "src/widget/style.h"
#include <QEnterEvent>
#include <QResizeEvent>
#include <QSvgRenderer>
#include <QPainter>

struct NavRailButton::Priv
{
    QString id;
    CountBadge* badge = nullptr;
    QIcon normal;
    QIcon hover;
    QColor indicatorColor;
    bool update = false;
};
NavRailButton::NavRailButton(QWidget* parent) : QPushButton(parent), d(std::make_unique<Priv>())
{
    setFlat(true);
    setCheckable(true);
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::PointingHandCursor);
    setProperty("qtoxManagedGeometryStyle", true);
    d->badge = new CountBadge(this);
    applyScale();
}
NavRailButton::~NavRailButton() = default;
void NavRailButton::setActionId(const QString& id)
{
    d->id = id;
    setObjectName(QStringLiteral("navRailButton_") + id);
    applyScale();
}
QString NavRailButton::actionId() const { return d->id; }
void NavRailButton::setBadgeCount(int count) { d->badge->setCount(count); }
void NavRailButton::setUpdateAvailable(bool available)
{
    d->update = available;
    applyScale();
    updateIcon();
}
bool NavRailButton::isUpdateAvailable() const { return d->update; }
void NavRailButton::setIndicatorColor(const QColor& color)
{
    d->indicatorColor = color;
    applyScale();
    update();
}
void NavRailButton::paintEvent(QPaintEvent* event)
{
    QPushButton::paintEvent(event);
    if (!isChecked() || !d->indicatorColor.isValid()) return;
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const qreal scale = Style::uiScaleFactor();
    const qreal thickness = qMax(qreal(1), Style::selectionIndicatorWidth() * 0.65);
    QPen pen(d->indicatorColor, thickness, Qt::SolidLine, Qt::RoundCap);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);
    const qreal inset = thickness / 2 + scale;
    painter.drawEllipse(QRectF(inset, inset, width() - 2 * inset, height() - 2 * inset));
}
void NavRailButton::applyScale()
{
    const qreal scale = Style::uiScaleFactor();
    const bool toggle = d->id == QLatin1String("toggle");
    const int side = qRound((toggle ? 36 : 40) * scale);
    setFixedSize(side, side);
    QString surface = QStringLiteral("QPushButton, QPushButton:hover, QPushButton:pressed, QPushButton:checked { border-radius: %1px; }").arg(side / 2);
    if (d->indicatorColor.isValid()) {
        const QColor selected = d->indicatorColor;
        surface += QStringLiteral("QPushButton:checked { background-color: rgba(%1,%2,%3,75); }")
                       .arg(selected.red()).arg(selected.green()).arg(selected.blue());
    }
    setStyleSheet(surface);
    const int iconSide = qRound((toggle ? 18 : 20) * scale);
    setIconSize(QSize(iconSide, iconSide));
    d->badge->reposition();
}
QIcon NavRailButton::normalIcon() const { return d->normal; }
QIcon NavRailButton::hoverIcon() const { return d->hover; }
void NavRailButton::setNormalIcon(const QIcon& icon) {
    const auto image=icon.pixmap(iconSize()*devicePixelRatioF());
    if(!image.isNull()){QPixmap copy=image;copy.setDevicePixelRatio(devicePixelRatioF());d->normal=QIcon(copy);}
    updateIcon();
}
void NavRailButton::setHoverIcon(const QIcon& icon) {
    const auto image=icon.pixmap(iconSize()*devicePixelRatioF());
    if(!image.isNull()){QPixmap copy=image;copy.setDevicePixelRatio(devicePixelRatioF());d->hover=QIcon(copy);}
    updateIcon();
}
bool NavRailButton::setIconSource(const QString& path,bool hovered)
{
    QSvgRenderer renderer(path);
    if(!renderer.isValid())return false;
    const qreal dpr=devicePixelRatioF();
    QPixmap image(qRound(iconSize().width()*dpr),qRound(iconSize().height()*dpr));
    image.setDevicePixelRatio(dpr);image.fill(Qt::transparent);
    QPainter painter(&image);painter.setRenderHint(QPainter::Antialiasing);
    renderer.render(&painter,QRectF(QPointF(0,0),QSizeF(iconSize())));
    painter.end();
    if(hovered)setHoverIcon(QIcon(image));else setNormalIcon(QIcon(image));
    return true;
}
void NavRailButton::updateIcon()
{
    QIcon icon = underMouse() && isEnabled() && !d->hover.isNull() ? d->hover : d->normal;
    if (d->update && !icon.isNull()) {
        QPixmap image = icon.pixmap(iconSize() * devicePixelRatioF());
        image.setDevicePixelRatio(devicePixelRatioF());
        QPainter painter(&image);
        painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
        painter.fillRect(image.rect(), QColor(QStringLiteral("#d53443")));
        painter.end();
        icon = QIcon(image);
    }
    if (this->icon().cacheKey() != icon.cacheKey()) setIcon(icon);
}
void NavRailButton::enterEvent(QEnterEvent* event) { QPushButton::enterEvent(event); updateIcon(); }
void NavRailButton::leaveEvent(QEvent* event) { QPushButton::leaveEvent(event); updateIcon(); }
void NavRailButton::resizeEvent(QResizeEvent* event)
{
    QPushButton::resizeEvent(event);
}
void NavRailButton::changeEvent(QEvent* event)
{
    QPushButton::changeEvent(event);
    if (event->type() == QEvent::EnabledChange) updateIcon();
}
