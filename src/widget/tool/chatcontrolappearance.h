/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "src/widget/style.h"
#include <QAbstractButton>
#include <QPushButton>
#include <QEvent>
#include <QPainter>
#include <QPainterPath>

// 单聊、群聊和附件菜单共用图标尺寸入口；配色仍统一交给 Style。
namespace ChatControlAppearance {
enum class OutlineIcon { Search, Audio, Video };

inline void paintOutlineGlyph(QPainter& painter, const QRectF& target, OutlineIcon kind, const QColor& color)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.translate(target.topLeft());
    painter.scale(target.width()/24.0,target.height()/24.0);
    QColor opaqueColor = color; opaqueColor.setAlpha(255);
    painter.setPen(QPen(opaqueColor,1.7,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    QPainterPath path;
    if(kind==OutlineIcon::Search) {
        path.addEllipse(QPointF(10,10),6.5,6.5);
        path.moveTo(15,15);path.lineTo(21,21);
    } else if(kind==OutlineIcon::Video) {
        path.addRoundedRect(QRectF(2,6,13,12),2,2);
        path.moveTo(15,10);path.lineTo(21,7);path.lineTo(21,17);path.lineTo(15,14);
    } else {
        path.moveTo(21,16.5);path.lineTo(21,20);
        path.cubicTo(21,21,20,21.5,19,21);
        path.cubicTo(10,20,4,14,2.5,5);
        path.cubicTo(2,3,3,2.5,4,2.5);path.lineTo(7,2.5);
        path.cubicTo(8,2.5,8.5,3,8.5,4);
        path.lineTo(9.2,7);path.cubicTo(9.5,8,9,8.5,8.5,9);
        path.lineTo(7.5,10);path.cubicTo(9,13,11,15,14,16.5);
        path.lineTo(15.5,15);path.cubicTo(16,14.5,16.5,14.5,17.5,15);
        path.lineTo(20,15.5);path.cubicTo(20.5,15.5,21,16,21,16.5);
        path.closeSubpath();
    }
    painter.drawPath(path);
    painter.restore();
}

// 头部图标按最终尺寸直接画矢量，避免默认按钮图层和位图二次缩放。
class OutlineButton final : public QPushButton
{
public:
    explicit OutlineButton(QWidget* parent = nullptr) : QPushButton(parent)
    {
        setProperty("qtoxSingleOutlinePaint", true);
        setProperty("qtoxManagedGeometryStyle", true);
        setAutoDefault(false);
        setAutoFillBackground(false);
        setAttribute(Qt::WA_StyledBackground, false);
    }
protected:
    bool event(QEvent* event) override
    {
        const bool handled = QPushButton::event(event);
        if (event->type() == QEvent::StyleChange || event->type() == QEvent::Polish) {
            setAutoFillBackground(false);
            setAttribute(Qt::WA_StyledBackground, false);
        }
        if (event->type() == QEvent::Enter || event->type() == QEvent::Leave
            || event->type() == QEvent::FocusIn || event->type() == QEvent::FocusOut) update();
        return handled;
    }
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        // 悬停和键盘焦点只显示淡色圆底，不额外描边或叠加发光图层。
        if (isEnabled() && (underMouse() || hasFocus() || isDown())) {
            QColor fill = property("qtoxOutlineColor").value<QColor>();
            fill.setAlpha(isDown() ? 26 : 14);
            painter.setPen(Qt::NoPen); painter.setBrush(fill);
            const qreal side = qMin(width(), height());
            painter.drawEllipse(QRectF((width()-side)/2, (height()-side)/2, side, side));
        }
        const QSize size = iconSize().boundedTo(this->size());
        const QRect target(QPoint((width()-size.width())/2, (height()-size.height())/2), size);
        paintOutlineGlyph(painter, target, static_cast<OutlineIcon>(property("qtoxOutlineKind").toInt()),
                          property("qtoxOutlineColor").value<QColor>());
    }
};

// 聊天头部共用空心图标：统一画布、线宽、圆角端点和高分屏采样。
inline void applyOutline(QAbstractButton* button, OutlineIcon kind, const QColor& color)
{
    const int buttonSide = qRound(34 * Style::uiScaleFactor());
    button->setFixedSize(buttonSide, buttonSide);
    const int side = qRound(22 * Style::uiScaleFactor());
    const qreal dpr = button->devicePixelRatioF();
    QPixmap image(qRound(side*dpr), qRound(side*dpr));
    image.setDevicePixelRatio(dpr); image.fill(Qt::transparent);
    QPainter painter(&image);
    paintOutlineGlyph(painter, QRectF(0,0,side,side), kind, color);
    painter.end();
    QIcon icon;icon.addPixmap(image,QIcon::Normal);icon.addPixmap(image,QIcon::Disabled);
    QColor opaqueColor = color; opaqueColor.setAlpha(255);
    button->setProperty("qtoxOutlineKind", static_cast<int>(kind));
    button->setProperty("qtoxOutlineColor", opaqueColor);
    button->setIcon(icon);button->setIconSize(QSize(side,side));
    button->setProperty("qtoxScaleBaseIcon",QSize(22,22));
}

inline void applyIcon(QAbstractButton* button, Style& style, const Settings& settings,
                      const QString& filename, int logicalSide = 26, int buttonSide = 36)
{
    button->setIcon(QIcon(style.getImagePath(QStringLiteral("chatForm/") + filename, settings)));
#ifdef Q_OS_ANDROID
    const QSize base(28,28);
#else
    const QSize base(logicalSide, logicalSide);
#endif
    button->setProperty("qtoxScaleBaseIcon", base);
    const int side = qRound(base.width() * Style::uiScaleFactor());
    button->setIconSize(QSize(side, side));
#ifdef Q_OS_ANDROID
    button->setFixedSize(44,44);
#else
    button->setFixedSize(qRound(buttonSide * Style::uiScaleFactor()), qRound(buttonSide * Style::uiScaleFactor()));
#endif
    button->setProperty("qtoxManagedGeometryStyle", true);
    button->setProperty("qtoxRoundNativeHover", true);
    style.ensureButtonShape(button);
}
}
