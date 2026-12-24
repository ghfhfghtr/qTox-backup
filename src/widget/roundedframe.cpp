#include "roundedframe.h"
#include "src/widget/style.h"
#include "src/widget/tool/glassmaterial.h"

#include <QPainter>
#include <QPaintEvent>
#include <QPen>

RoundedFrame::RoundedFrame(QWidget* parent)
    : QFrame(parent)
{
    setProperty("qtoxSingleOutlinePaint", true);
}

void RoundedFrame::setColors(const QColor& background, const QColor& border, int radius, int borderWidth)
{
    m_background = background;
    m_border = border;
    m_radius = radius;
    m_borderWidth = borderWidth;
    update();
}

bool RoundedFrame::usesGlassMaterial() const
{
    return m_background == Style::crystalGlassThemeColors().surface
        && m_border == Style::crystalGlassThemeColors().border;
}

void RoundedFrame::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    if (usesGlassMaterial()) {
        GlassMaterial::paint(painter, rect(), m_radius, GlassMaterial::Role::Card, Style::crystalGlassThemeColors());
        return;
    }
    const qreal w = m_borderWidth;
    const QRectF area = QRectF(rect()).adjusted(w / 2.0, w / 2.0, -w / 2.0, -w / 2.0);
    const bool reference = m_background == Style::darkThemeColors().surface
        && m_border == Style::darkThemeColors().border;
    painter.setPen(w > 0 ? QPen(reference ? Style::darkOutlinePaintBrush(area) : QBrush(m_border), w)
                        : QPen(Qt::NoPen));
    painter.setBrush(m_background);
    const qreal radius = qMax(0.0, m_radius - w / 2.0);
    painter.drawRoundedRect(area, radius, radius);
}
