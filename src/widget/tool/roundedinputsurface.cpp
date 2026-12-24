/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "roundedinputsurface.h"
#include "src/widget/style.h"
#include <QEvent>
#include <QScopedValueRollback>
#include <QWidget>

RoundedInputSurface::RoundedInputSurface(QWidget* widget) : QObject(widget), target(widget)
{
    setObjectName(QStringLiteral("roundedInputSurface"));
    target->setAttribute(Qt::WA_StyledBackground);
    target->setProperty("qtoxRoundedInputSurface", true);
    target->setProperty("qtoxManagedGeometryStyle", true);
    target->installEventFilter(this);
}

void RoundedInputSurface::apply(QWidget* widget, const QColor& background, const QColor& border)
{
    if (!widget) return;
    auto* surface = dynamic_cast<RoundedInputSurface*>(widget->findChild<QObject*>(
        QStringLiteral("roundedInputSurface"), Qt::FindDirectChildrenOnly));
    if (!surface) surface = new RoundedInputSurface(widget);
    surface->background = background;
    surface->border = border;
    surface->refresh();
}

void RoundedInputSurface::refresh()
{
    if (!target || updating) return;
    const QScopedValueRollback<bool> guard(updating, true);
    const qreal scale = Style::uiScaleFactor();
    const int radius = qMin(qRound(20 * scale), qMin(target->width(), target->height()) / 2);
    const QString sheet = QStringLiteral(
        "QWidget[qtoxRoundedInputSurface=\"true\"] { border: %1px solid %2;"
        " border-radius: %3px; background: %4; }")
        .arg(qMax(1, qRound(scale))).arg(background == Style::darkThemeColors().input ? Style::darkOutlineBrush() : border.name()).arg(qMax(0, radius)).arg(background.name());
    if (target->styleSheet() != sheet) target->setStyleSheet(sheet);
}

bool RoundedInputSurface::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::Resize || event->type() == QEvent::Show
        || event->type() == QEvent::StyleChange) refresh();
    return QObject::eventFilter(watched, event);
}
