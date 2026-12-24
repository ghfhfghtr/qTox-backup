/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#include "mobilepalette.h"

#include "style.h"
#include <QPainter>
#include <QPainterPath>
#include <QtMath>

namespace MobilePalette {

namespace {

// qTox green family. Kept deliberately hue-stable across light & dark so the
// app has exactly one accent colour, per project decision.
const QColor kAccent(52, 126, 96);          // #4CAF6E
const QColor kAccentPressed(54, 150, 90);    // darkened green

} // namespace

Mode currentMode(const Style& style)
{
    // Judge by the dominant background colour of the active theme.
    const QColor bg = style.controlThemeColors() ? style.controlThemeColors()->canvas : (style.isDarkTheme() ? QColor("#18191c") : QColor("#f7f8fa"));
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
    if (const auto* colors=style.controlThemeColors()) return colors->canvas;
    return windowBackground(currentMode(style));
}

QColor surface(const Style& style)
{
    if (const auto* colors=style.controlThemeColors()) return colors->surface;
    return surface(currentMode(style));
}

QColor surfaceElevated(const Style& style)
{
    if (const auto* colors=style.controlThemeColors()) return colors->input;
    return surfaceElevated(currentMode(style));
}

QColor primaryText(const Style& style)
{
    if (const auto* colors=style.controlThemeColors()) return colors->text;
    return primaryText(currentMode(style));
}

QColor secondaryText(const Style& style)
{
    if (const auto* colors=style.controlThemeColors()) return colors->secondary;
    return secondaryText(currentMode(style));
}

QColor border(const Style& style)
{
    if (const auto* colors=style.controlThemeColors()) return colors->border;
    return border(currentMode(style));
}

QColor accent(const Style& style)
{
    if(const auto* colors=style.controlThemeColors())return colors->accent;
    return kAccent;
}
QColor accentPressed(const Style& style)
{
    if(const auto* colors=style.controlThemeColors())return colors->accentPressed;
    return kAccentPressed;
}

QColor navigationSelection(const QPalette& colors)
{
    const QColor base=colors.color(QPalette::Window),accent=colors.color(QPalette::Highlight);
    const int weight=Style::isLightColor(base)?18:42;
    return QColor((base.red()*(100-weight)+accent.red()*weight)/100,
                  (base.green()*(100-weight)+accent.green()*weight)/100,
                  (base.blue()*(100-weight)+accent.blue()*weight)/100);
}

QPalette palette(const Style& style)
{
    QPalette result;
    result.setColor(QPalette::Window,windowBackground(style));result.setColor(QPalette::Base,surfaceElevated(style));
    result.setColor(QPalette::WindowText,primaryText(style));result.setColor(QPalette::Text,primaryText(style));result.setColor(QPalette::ButtonText,primaryText(style));
    result.setColor(QPalette::PlaceholderText,secondaryText(style));result.setColor(QPalette::Mid,border(style));result.setColor(QPalette::Highlight,accent(style));
    result.setColor(QPalette::HighlightedText,Style::isLightColor(accent(style))?QColor("#182028"):QColor("#ffffff"));
    return result;
}
QIcon navigationIcon(const QString& name,const QColor& color)
{
    QPixmap image(96,96);image.setDevicePixelRatio(4);image.fill(Qt::transparent);
    QPainter p(&image);p.setRenderHint(QPainter::Antialiasing);p.setPen(QPen(color,1.8,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));p.setBrush(Qt::NoBrush);
    if(name==QStringLiteral("chat")){p.drawRoundedRect(QRectF(3,4,18,14),4,4);p.drawLine(QPointF(7,18),QPointF(5,21));}
    else if(name==QStringLiteral("friends")){p.drawEllipse(QPointF(9,8),3,3);p.drawArc(QRectF(3,13,12,10),0,180*16);p.drawEllipse(QPointF(17,9),2,2);p.drawArc(QRectF(15,14,7,8),0,150*16);}
    else if(name==QStringLiteral("settings")){p.drawEllipse(QPointF(12,12),6,6);p.drawEllipse(QPointF(12,12),2,2);for(int i=0;i<8;++i){qreal a=i*3.141592653589793/4;p.drawLine(QPointF(12+6*qCos(a),12+6*qSin(a)),QPointF(12+9*qCos(a),12+9*qSin(a)));}}
    else if(name==QStringLiteral("profile")){p.drawEllipse(QPointF(12,8),4,4);p.drawArc(QRectF(4,14,16,12),0,180*16);}
    else if(name==QStringLiteral("back")){QPainterPath path;path.moveTo(15,5);path.lineTo(8,12);path.lineTo(15,19);p.drawPath(path);}
    else if(name==QStringLiteral("add")){p.drawLine(12,4,12,20);p.drawLine(4,12,20,12);}
    else {p.drawLine(4,6,20,6);p.drawLine(4,12,20,12);p.drawLine(4,18,20,18);}
    p.end();return QIcon(image);
}

QString mobileStylesheet(const Style& style, const QString& extra)
{
    const Mode mode = currentMode(style);
    const QColor window = windowBackground(style);
    const QColor surf = surface(style);
    const QColor elev = surfaceElevated(style);
    const QColor text = primaryText(style);
    const QColor sub = secondaryText(style);
    const QColor line = border(style);
    const QColor ac = accent(style);
    const QColor acPressed = accentPressed(style);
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
        "QPushButton { background:%5;color:%2;border:0;border-radius:22px;min-height:44px;padding:0 14px;font-size:16px; }"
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
