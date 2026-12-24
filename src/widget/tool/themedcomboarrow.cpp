/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "themedcomboarrow.h"
#ifdef Q_OS_ANDROID
#include "src/widget/mobile/mobilecombopopup.h"
#endif
#include "src/widget/style.h"
#include <QComboBox>
#include <QEvent>
#include <QToolButton>
#include <QScopedValueRollback>

void ThemedComboArrow::apply(QComboBox* combo, Style& style)
{
    if (!combo) return;
    auto* component = static_cast<ThemedComboArrow*>(combo->findChild<QObject*>(QStringLiteral("themedComboArrow"), Qt::FindDirectChildrenOnly));
    if (component) component->refresh();
    else new ThemedComboArrow(combo, style);
}

ThemedComboArrow::ThemedComboArrow(QComboBox* target, Style& style)
    : QObject(target), combo(target), button(new QToolButton), theme(style)
{
    setObjectName(QStringLiteral("themedComboArrow"));
    button->setProperty("qtoxManagedGeometryStyle", true);
    button->setParent(target);
    button->setObjectName(QStringLiteral("comboArrowButton"));
    button->setFocusPolicy(Qt::NoFocus);
    button->setAccessibleName(tr("展开列表"));
    button->setCursor(Qt::PointingHandCursor);
#ifdef Q_OS_ANDROID
    connect(button, &QToolButton::clicked, target, [target]{MobileComboPopup::open(target);});
#else
    connect(button, &QToolButton::clicked, target, &QComboBox::showPopup);
#endif
    connect(&theme, &Style::themeReload, this, [this] { refresh(); });
    target->installEventFilter(this);
    refresh();
}

void ThemedComboArrow::refresh()
{
    if (!combo || updating) return;
    const QScopedValueRollback<bool> guard(updating, true);
    const qreal scale = Style::uiScaleFactor();
    const int width = qRound(28 * scale), icon = qRound(16 * scale);
    button->setGeometry(qMax(0, combo->width() - width - 2), 2, width, qMax(0, combo->height() - 4));
    button->setIcon(theme.disclosureIcon(true, icon, button->devicePixelRatioF(), true));
    button->setIconSize(QSize(icon, icon));
    button->setStyleSheet(QStringLiteral("QToolButton, QToolButton:hover, QToolButton:pressed, QToolButton:disabled { background: transparent; border: none; padding: 0; margin: 0; }"));
    button->setEnabled(combo->isEnabled());
    button->show();
    button->raise();
}

bool ThemedComboArrow::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::Resize || event->type() == QEvent::Show
        || event->type() == QEvent::StyleChange || event->type() == QEvent::EnabledChange)
        refresh();
    return QObject::eventFilter(watched, event);
}
