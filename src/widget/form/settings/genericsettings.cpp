/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "genericsettings.h"

#include "src/widget/style.h"
#include "src/widget/tool/combopopuplayout.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QPalette>
#include <QSpinBox>

#include <utility>

/**
 * @class GenericForm
 *
 * This is abstract class used as superclass for all settings forms.
 * It provides correct behaviour of controls for settings forms.
 */

GenericForm::GenericForm(QPixmap icon, Style& style, QWidget* parent)
    : QWidget(parent)
    , formIcon(std::move(icon))
    , themeStyle(style)
{
    style.connectThemeReload(this, [this] { reloadTheme(); });
}

// 设置页仅转发主题规则，三角箭头及其配色由 Style 统一提供。
void GenericForm::applySpinBoxTheming(Style& style)
{
    const QString qss = style.spinBoxArrowStylesheet();
    for (auto* spin : findChildren<QSpinBox*>())
        spin->setStyleSheet(qss);
    for (auto* spin : findChildren<QDoubleSpinBox*>())
        spin->setStyleSheet(qss);
}

QPixmap GenericForm::getFormIcon()
{
    return formIcon;
}

/**
 * @brief Prevent stealing mouse wheel scroll.
 *
 * Scrolling event won't be transmitted to comboboxes or spin boxes.
 * You can scroll through general settings without accidentally changing
 * theme / skin / icons etc.
 * @see GenericForm::eventFilter(QObject *o, QEvent *e) at the bottom of this file for more
 */
void GenericForm::eventsInit()
{
    for (QComboBox* cb : findChildren<QComboBox*>()) {
        ComboPopupLayout::apply(cb, themeStyle);
        cb->installEventFilter(this);
        cb->setFocusPolicy(Qt::StrongFocus);
    }

    for (QSpinBox* sp : findChildren<QSpinBox*>()) {
        sp->installEventFilter(this);
        sp->setFocusPolicy(Qt::WheelFocus);
    }

    for (QDoubleSpinBox* sp : findChildren<QDoubleSpinBox*>()) {
        sp->installEventFilter(this);
        sp->setFocusPolicy(Qt::WheelFocus);
    }

    for (QCheckBox* cb : findChildren<QCheckBox*>()) // this one is to allow scrolling on checkboxes
        cb->installEventFilter(this);
}

/**
 * @brief Ignore scroll on different controls.
 * @param o Object which has been installed for the watched object.
 * @param e Event object.
 * @return True to stop it being handled further, false otherwise.
 */
bool GenericForm::eventFilter(QObject* o, QEvent* e)
{
    if ((e->type() == QEvent::Wheel)
        && ((qobject_cast<QComboBox*>(o) != nullptr) || (qobject_cast<QAbstractSpinBox*>(o) != nullptr)
            || (qobject_cast<QCheckBox*>(o) != nullptr))) {
        e->ignore();
        return true;
    }

    return QWidget::eventFilter(o, e);
}
