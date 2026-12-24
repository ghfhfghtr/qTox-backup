/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "typingindicator.h"
#include "src/persistence/settings.h"
#include "src/widget/style.h"
#include <QFontInfo>
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QStringList>

TypingIndicator::TypingIndicator(Settings& settings, Style& style_)
    : style(style_), font(settings.getChatMessageFont())
{
    height = qMax(35 * Style::uiScaleFactor(), QFontMetricsF(font).height() + 4);
    timer.setInterval(350);
    connect(&timer, &QTimer::timeout, this, [this] { phase = (phase + 1) % 3; update(); });
}

void TypingIndicator::setParticipants(const QVector<QPair<QPixmap, QString>>& participants)
{
    peers = participants;
    QStringList names;
    for (int i = 0; i < qMin(16, int(peers.size())); ++i) names.append(peers[i].second.toHtmlEscaped());
    setToolTip(tr("%1 正在输入").arg(names.join(QStringLiteral("、"))));
    update();
}

void TypingIndicator::setActive(bool active)
{
    if (active && !timer.isActive()) timer.start();
    else if (!active) timer.stop();
}

QRectF TypingIndicator::boundingRect() const { return {0, 0, width, height}; }
void TypingIndicator::setWidth(float value)
{
    if (qFuzzyCompare(width + 1, qreal(value) + 1)) return;
    prepareGeometryChange();
    width = qMax(qreal(0), qreal(value));
}

void TypingIndicator::paint(QPainter* painter, const QStyleOptionGraphicsItem*, QWidget*)
{
    if (peers.isEmpty()) return;
    const qreal scale = Style::uiScaleFactor();
    const qreal diameter = 35 * scale;
    const qreal step = 24 * scale;
    const QColor text = style.getColor(Style::ColorPalette::MainText);
    const QColor ground = style.getColor(Style::ColorPalette::GroundBase);
    const QString label = peers.size() == 1 ? tr("正在输入") : tr("%1 人正在输入").arg(peers.size());
    const qreal labelWidth = QFontMetricsF(font).horizontalAdvance(label);
    const int shown = qMin(qMin(4, int(peers.size())),
        qMax(1, int((width - labelWidth - 64 * scale) / step)));
    painter->save();
    painter->setClipRect(boundingRect());
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    qreal right = 0;
    const int cells = shown + (peers.size() > shown ? 1 : 0);
    for (int i = 0; i < cells; ++i) {
        const QRectF cell(i * step, (height - diameter) / 2, diameter, diameter);
        painter->setPen(Qt::NoPen);
        if (i < shown) {
            painter->save();
            QPainterPath clip;
            clip.addEllipse(cell);
            painter->setClipPath(clip, Qt::IntersectClip);
            painter->drawPixmap(cell, peers[i].first, QRectF(peers[i].first.rect()));
            painter->restore();
        } else {
            painter->setBrush(ground);
            painter->drawEllipse(cell);
            QFont badge = font;
            badge.setPixelSize(qRound(10 * scale));
            painter->setFont(badge);
            painter->setPen(text);
            painter->drawText(cell, Qt::AlignCenter, QStringLiteral("+%1").arg(peers.size() - shown));
        }
        right = cell.right();
    }
    right += 8 * scale;
    for (int i = 0; i < 3; ++i) {
        QColor dot = text;
        dot.setAlphaF(i == phase ? 1.0 : 0.45);
        painter->setPen(Qt::NoPen);
        painter->setBrush(dot);
        painter->drawEllipse(QPointF(right + (3 + i * 6) * scale, height / 2), 1.7 * scale, 1.7 * scale);
    }
    painter->setFont(font);
    painter->setPen(text);
    const qreal available = qMax(qreal(0), width - right - 24 * scale);
    painter->drawText(QRectF(right + 24 * scale, 0, available, height),
                      Qt::AlignVCenter | Qt::AlignLeft,
                      QFontMetricsF(font).elidedText(label, Qt::ElideRight, available));
    painter->restore();
}
