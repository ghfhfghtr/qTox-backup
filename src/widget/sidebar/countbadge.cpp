/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "countbadge.h"
#include "src/widget/style.h"
#include <QEvent>
#include <QPointer>
#include <QTimer>
#include <limits>

struct CountBadge::Priv
{
    QPointer<QWidget> host;
    int count = 0;
    bool pending = false;
};
CountBadge::CountBadge(QWidget* parent) : QLabel(parent), d(std::make_unique<Priv>())
{
    setObjectName(QStringLiteral("countBadge"));
    setAlignment(Qt::AlignCenter);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    hide();
    if (parent) attachTo(parent);
}
CountBadge::~CountBadge() = default;
void CountBadge::attachTo(QWidget* host)
{
    if (d->host) d->host->removeEventFilter(this);
    d->host = host;
    if (!host) { hide(); return; }
    setParent(host);
    host->installEventFilter(this);
    setVisible(d->count > 0);
    reposition();
}
void CountBadge::setCount(int count)
{
    d->count = qMax(0, count);
    setText(count > 99 ? QStringLiteral("99+") : QString::number(d->count));
    setVisible(d->count > 0);
    reposition();
}
int CountBadge::count() const { return d->count; }
int CountBadge::totalUnread(const QList<int>& counts)
{
    qint64 total = 0;
    for (const int count : counts) total += qMax(0, count);
    return static_cast<int>(qMin<qint64>(total, std::numeric_limits<int>::max()));
}

void CountBadge::applyTheme(Style& style, const Settings& settings)
{
    setStyleSheet(style.getStylesheet(QStringLiteral("navRail/navRail.qss"), settings));
    ensurePolished();
    reposition();
}
void CountBadge::reposition()
{
    if (!d->host) return;
    const qreal scale = Style::uiScaleFactor();
    const int h = qMax(qRound(16 * scale), fontMetrics().height() + qRound(4 * scale));
    const int w = qMax(h, fontMetrics().horizontalAdvance(text()) + qRound(8 * scale));
    setFixedSize(w, h);
    move(qMax(0, d->host->width() - w - qRound(4 * scale)), qRound(2 * scale));
    raise();
}
void CountBadge::schedulePosition()
{
    if (d->pending) return;
    d->pending = true;
    QTimer::singleShot(0, this, [this] { d->pending = false; reposition(); });
}
bool CountBadge::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == d->host && (event->type() == QEvent::Resize || event->type() == QEvent::Show))
        schedulePosition();
    return QLabel::eventFilter(watched, event);
}
void CountBadge::changeEvent(QEvent* event)
{
    QLabel::changeEvent(event);
    if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange) schedulePosition();
}
