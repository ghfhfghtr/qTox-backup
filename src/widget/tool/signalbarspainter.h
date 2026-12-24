/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QPainter>

namespace SignalBarsPainter {
inline void paint(QPainter& p, int bars, bool dimmed = false) {
    p.setRenderHint(QPainter::Antialiasing, true);
    const QColor lit = bars >= 4 ? QColor(QStringLiteral("#2FBF59"))
        : bars >= 2 ? QColor(QStringLiteral("#E8B339")) : QColor(QStringLiteral("#E5484D"));
    for (int i = 0; i < 4; ++i) {
        const int h = 5 + 8 * i / 3;
        QColor color = i < bars ? lit : QColor(QStringLiteral("#4E4E4E"));
        color.setAlpha(dimmed ? 90 : 255);
        p.setPen(Qt::NoPen); p.setBrush(color);
        p.drawRoundedRect(QRect(1 + 5 * i, 14 - h, 3, h), 1, 1);
    }
}
}
