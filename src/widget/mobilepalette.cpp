/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#include "mobilepalette.h"

#include "style.h"

namespace MobilePalette {

namespace {

// qTox green family. Kept deliberately hue-stable across light & dark so the
// app has exactly one accent colour, per project decision.
const QColor kAccent(76, 175, 110);          // #4CAF6E
const QColor kAccentPressed(54, 150, 90);    // darkened green

} // namespace

Mode currentMode(const Style& style)
{
    // Judge by the dominant background colour of the active theme.
    const QColor bg = style.getColor(Style::ColorPalette::ThemeMedium);
    return Style::isLightColor(bg) ? Mode::Light : Mode::Dark;
}

QColor accent()
{
    return kAccent;
}

QColor accentPressed()
{
    return kAccentPressed;
}

QColor windowBackground(Mode mode)
{
    return mode == Mode::Dark ? QColor(24, 25, 28) : QColor(247, 248, 250);
}

QColor surface(Mode mode)
{
    return mode == Mode::Dark ? QColor(33, 35, 39) : QColor(255, 255, 255);
}

QColor surfaceElevated(Mode mode)
{
    return mode == Mode::Dark ? QColor(46, 48, 53) : QColor(240, 241, 244);
}

QColor primaryText(Mode mode)
{
    return mode == Mode::Dark ? QColor(232, 234, 237) : QColor(30, 32, 34);
}

QColor secondaryText(Mode mode)
{
    return mode == Mode::Dark ? QColor(158, 161, 166) : QColor(120, 123, 128);
}

QColor border(Mode mode)
{
    return mode == Mode::Dark ? QColor(60, 62, 66) : QColor(224, 226, 229);
}

QColor windowBackground(const Style& style)
{
    return windowBackground(currentMode(style));
}

QColor surface(const Style& style)
{
    return surface(currentMode(style));
}

QColor surfaceElevated(const Style& style)
{
    return surfaceElevated(currentMode(style));
}

QColor primaryText(const Style& style)
{
    return primaryText(currentMode(style));
}

QColor secondaryText(const Style& style)
{
    return secondaryText(currentMode(style));
}

QColor border(const Style& style)
{
    return border(currentMode(style));
}

QString mobileStylesheet(const Style& style, const QString& extra)
{
    const Mode mode = currentMode(style);
    const QColor window = windowBackground(mode);
    const QColor surf = surface(mode);
    const QColor elev = surfaceElevated(mode);
    const QColor text = primaryText(mode);
    const QColor sub = secondaryText(mode);
    const QColor line = border(mode);
    const QColor ac = accent();
    const QColor acPressed = accentPressed();
    const bool light = (mode == Mode::Light);
    const QString scrollHandle = light ? QStringLiteral("#66404040") : QStringLiteral("#4dc8c8c8");
    const QString scrollHover = light ? QStringLiteral("#a0404040") : QStringLiteral("#80c8c8c8");

    const QString base = QStringLiteral(
        "QWidget { background: %1; color: %2; }"
        "QWidget#mobileTopBar, QWidget#mobileBottomNav { background: %3; border: none; }"
        "QWidget#mobileContent { background: %1; }"
        "QLabel { background: transparent; color: %2; }"
        "QLabel#mobileTitle, QLabel#mobilePageTitle { color: %2; font-weight: 600; }"
        "QLabel#mobileSub { color: %4; }"
        "QLineEdit { background: %5; color: %2; border: 1px solid %6;"
        "  border-radius: 10px; padding: 12px 14px; font-size: 15px; }"
        "QLineEdit:focus { border: 2px solid %7; }"
        "QComboBox { background: %5; color: %2; border: 1px solid %6;"
        "  border-radius: 10px; padding: 12px 14px; font-size: 15px; }"
        "QComboBox:focus { border: 2px solid %7; }"
        "QComboBox::drop-down { border: none; width: 40px; }"
        "QCheckBox { color: %2; font-size: 14px; }"
        "QPushButton#mobilePrimary { background: %7; color: #ffffff; border: none;"
        "  border-radius: 24px; font-size: 16px; font-weight: 600; min-height: 48px; }"
        "QPushButton#mobilePrimary:pressed { background: %8; }"
        "QPushButton#mobileTextBtn { background: transparent; color: %7; border: none;"
        "  font-size: 14px; }"
        "QPushButton#mobileTextBtn:pressed { color: %8; }"
        "QPushButton#mobileNav { background: transparent; border: none; color: %4; }"
        "QPushButton#mobileNav:checked { color: %7; }"
        "QListWidget { background: %1; border: none; outline: 0; }"
        "QListWidget::item { background: %1; color: %2; border: none; }"
        "QScrollBar:vertical { background: transparent; width: 4px; margin: 0; }"
        "QScrollBar::handle:vertical { background: %8; border-radius: 2px; min-height: 24px; }"
        "QScrollBar::handle:vertical:hover { background: %9; }"
        "QScrollBar::add-line, QScrollBar::sub-line { height: 0; }"
    ).arg(window.name(),
          text.name(),
          surf.name(),
          sub.name(),
          elev.name(),
          line.name(),
          ac.name(),
          acPressed.name(),
          scrollHandle,
          scrollHover);

    if (extra.isEmpty())
        return base;
    return base + extra;
}

} // namespace MobilePalette
