/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QApplication>
#include <QDialog>
#include <QFontMetrics>
#include <QLayout>
#include <QPushButton>
#include <QScreen>

namespace MobileDialogButtons {
inline void adapt(QObject* object)
{
    auto* button = qobject_cast<QPushButton*>(object);
    if (!button || button->property("qtoxPopupCloseButton").toBool()
        || button->objectName() == QLatin1String("qtoxPopupClose")) return;
    // Small icon buttons keep their deliberately compact geometry.
    if (button->maximumWidth() <= 32 && button->maximumHeight() <= 32) return;
    auto* dialog = qobject_cast<QDialog*>(button->window());
    if (!dialog || button->property("qtoxMobileSurface").toBool()) return;
    const int height = qBound(36, QFontMetrics(button->font()).height() + 14, 48);
    const int screenWidth = dialog->screen() ? dialog->screen()->availableGeometry().width() : 320;
    const int maximum = qMax(76, qMin(160, (screenWidth - 48) / 2));
    const int minimum = qMin(maximum, qMax(72, QFontMetrics(button->font()).horizontalAdvance(button->text()) + 24));
    button->setProperty("qtoxManagedGeometryStyle", true);
    if (!button->property("qtoxMobilePopupCapsule").toBool()) {
        button->setProperty("qtoxMobilePopupCapsule", true);
        button->setStyleSheet(button->styleSheet() + QStringLiteral("QPushButton, QPushButton:enabled, QPushButton:disabled { min-height: %1px; max-height: %1px; padding: 0px 8px; border-radius: %2px; }").arg(height).arg(height / 2));
    }
    button->setMinimumWidth(minimum); button->setMaximumWidth(maximum);
    button->setFixedHeight(height);
    button->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
}
// Reserve space before the dialog is first laid out; styling on Show is too late.
inline QWidget* wrapRow(QLayout* row)
{
    auto* container = new QWidget;
    container->setProperty("qtoxManagedGeometryStyle", true);
    container->setLayout(row);
    container->setMinimumHeight(56);
    return container;
}
inline void prepare(QDialog* dialog)
{
    if (!dialog) return;
    for (auto* button : dialog->findChildren<QPushButton*>()) adapt(button);
    for (auto* layout : dialog->findChildren<QLayout*>()) layout->invalidate();
    if (dialog->layout()) dialog->layout()->activate();
}
}
