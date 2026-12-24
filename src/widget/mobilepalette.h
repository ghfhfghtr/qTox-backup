/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 *
 * Android-only mobile palette helper.
 *
 * This file provides a single source of truth for the colours used by the
 * mobile (Android) UI. Only the Android build compiles this translation unit:
 * see CMakeLists.txt where these sources are appended under an ANDROID-only
 * branch. Desktop builds never see these symbols, so the desktop UI is
 * completely unaffected.
 *
 * The mobile theme is intentionally restricted to:
 *   - a single qTox-green accent colour, and
 *   - a light or a dark scheme (never any other hue).
 * "Light" vs "Dark" is derived from the current palette's background
 * luminance via Style::isLightColor().
 */

#pragma once

#include <QColor>
#include <QString>

class Style;

namespace MobilePalette {

// Which scheme to use.
enum class Mode { Light, Dark };

// Resolve the current mode from the active style's background luminance.
Mode currentMode(const Style& style);

// Strongest green used for buttons / selection / outgoing bubble.
QColor accent();
QColor accentPressed();

// Common scheme colours. All are green-tinted but intentionally stay mostly
// neutral so the UI reads clearly as light or dark.
QColor windowBackground(Mode mode);
QColor surface(Mode mode);          // cards / list rows / top & bottom bars
QColor surfaceElevated(Mode mode);  // input fields / popups
QColor primaryText(Mode mode);
QColor secondaryText(Mode mode);
QColor border(Mode mode);

// Shortcuts bound to the current mode derived from a live Style.
QColor windowBackground(const Style& style);
QColor surface(const Style& style);
QColor surfaceElevated(const Style& style);
QColor primaryText(const Style& style);
QColor secondaryText(const Style& style);
QColor border(const Style& style);

// Whole-window stylesheet for the mobile screens. `extra` is merged on top so
// individual widgets (buttons, inputs...) can import the palette colours.
QString mobileStylesheet(const Style& style, const QString& extra = QString());

} // namespace MobilePalette
