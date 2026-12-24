/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "mobilescroll.h"
#include <QWidget>
#include <QFormLayout>
#include <QScrollArea>
#include <QScroller>
#include <QLineEdit>
#include <QComboBox>
#include <QAbstractSpinBox>
#include <QPalette>
#include <QFontMetrics>
#include <QEvent>
#include <QPainterPath>
#include <QGraphicsEffect>
#include <QPainter>
#include <QPixmap>
#include <QTimer>
#include <QPointer>
#include <QPushButton>
namespace MobileSettings {
// Clip the native Android surface with antialiased alpha rather than a
// pixel-aligned QWidget mask, which produces visible jagged corners.
class RoundedControlEffect final : public QGraphicsEffect {
public:
    RoundedControlEffect(QWidget* control, int radius) : QGraphicsEffect(control), radius(radius) {}
protected:
    void draw(QPainter* painter) override {
        QPoint offset;
        QPixmap source = sourcePixmap(Qt::LogicalCoordinates, &offset, QGraphicsEffect::NoPad);
        if (source.isNull()) return;
        QPixmap alpha(source.size());
        alpha.setDevicePixelRatio(source.devicePixelRatio());
        alpha.fill(Qt::transparent);
        QPainter mask(&alpha);
        mask.setRenderHint(QPainter::Antialiasing);
        mask.setPen(Qt::NoPen);
        mask.setBrush(Qt::white);
        mask.drawRoundedRect(QRectF(QPointF(0, 0), QSizeF(source.width() / source.devicePixelRatio(), source.height() / source.devicePixelRatio())), radius, radius);
        mask.end();
        QPainter clipped(&source);
        clipped.setCompositionMode(QPainter::CompositionMode_DestinationIn);
        clipped.drawPixmap(0, 0, alpha);
        clipped.end();
        painter->drawPixmap(offset, source);
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        const auto* widget = qobject_cast<QWidget*>(parent());
        const QColor border = widget ? widget->property("qtoxMobileBorderColor").value<QColor>() : QColor();
        painter->setPen(QPen(border.isValid() ? border : QColor("#808080"), 1.0));
        painter->setBrush(Qt::NoBrush);
        const QSizeF logicalSize(source.width() / source.devicePixelRatio(), source.height() / source.devicePixelRatio());
        painter->drawRoundedRect(QRectF(QPointF(offset), logicalSize).adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
        painter->restore();
    }
private:
    int radius;
};
class InputHeightGuard final : public QObject {
public:
    explicit InputHeightGuard(QWidget* control) : QObject(control) { control->installEventFilter(this); }
protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::StyleChange || event->type() == QEvent::Show || event->type() == QEvent::FontChange) {
            QPointer<QWidget> control = qobject_cast<QWidget*>(watched);
            QTimer::singleShot(0, this, [control] {
                if (!control) return;
                const int height = control->property("qtoxMobileInputHeight").toInt();
                if (height > 0 && (control->minimumHeight() != height || control->maximumHeight() != height)) control->setFixedHeight(height);
            });
        }
        return false;
    }
};
inline void ensureRoundedClip(QWidget* control, int radius) {
    if (control->property("qtoxMobileRoundedClip").toBool()) return;
    control->setProperty("qtoxMobileRoundedClip", true);
    control->setGraphicsEffect(new RoundedControlEffect(control, radius));
}
inline void applyInputMetrics(QWidget* page,const QPalette& colors)
{
    const int height=qMax(48,QFontMetrics(page->font()).height()+16);
    const QString frame=QStringLiteral("background:%1;color:%2;border:1px solid transparent;border-radius:12px;padding:0 10px;min-height:0;max-height:10000px;").arg(colors.color(QPalette::Base).name(),colors.color(QPalette::Text).name());
    for(auto* control:page->findChildren<QWidget*>()) {
        auto* line=qobject_cast<QLineEdit*>(control);auto* combo=qobject_cast<QComboBox*>(control);auto* spin=qobject_cast<QAbstractSpinBox*>(control);
        if(!line&&!combo&&!spin)continue;
        if(line && (qobject_cast<QAbstractSpinBox*>(line->parentWidget())||qobject_cast<QComboBox*>(line->parentWidget()))){line->setStyleSheet(QStringLiteral("QLineEdit{border:0;background:transparent;padding:0;min-height:0;}"));continue;}
        control->setProperty("qtoxManagedGeometryStyle",true);control->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
        const QString type=line?QStringLiteral("QLineEdit"):combo?QStringLiteral("QComboBox"):QStringLiteral("QAbstractSpinBox");
        QString sheet=type+QStringLiteral("{")+frame+QStringLiteral("}");
        if(combo){combo->setFrame(false);sheet+=QStringLiteral("QComboBox::drop-down{border:0;background:transparent;width:28px;}");}
        control->setProperty("qtoxMobileBorderColor", colors.color(QPalette::Mid));
        control->setProperty("qtoxMobileInputHeight", height);
        if (!control->property("qtoxMobileHeightGuard").toBool()) {
            control->setProperty("qtoxMobileHeightGuard", true); new InputHeightGuard(control);
        }
        control->setStyleSheet(sheet);control->ensurePolished();control->setFixedHeight(height);ensureRoundedClip(control,12);
    }
}

inline void applyCapsuleButtonMetrics(QPushButton* button)
{
    if (!button) return;
    button->setProperty("qtoxManagedGeometryStyle", true);
    button->setProperty("qtoxMobileInputHeight", 44);
    if (!button->property("qtoxMobileHeightGuard").toBool()) {
        button->setProperty("qtoxMobileHeightGuard", true); new InputHeightGuard(button);
    }
    button->setStyleSheet(button->styleSheet() + QStringLiteral("QPushButton { min-height: 0; max-height: 10000px; border-radius: 22px; padding: 0 10px; }"));
    button->ensurePolished();
    button->setFixedHeight(44);
    button->setMinimumWidth(0);
}

inline void adapt(QWidget* page)
{
    for (const auto* name : {"cbAutorun", "minimizeToTray", "contactListGroup", "showWindow"})
        if (auto* control=page->findChild<QWidget*>(QString::fromLatin1(name))) control->hide();
    for (auto* layout:page->findChildren<QFormLayout*>()) {
        layout->setRowWrapPolicy(QFormLayout::WrapLongRows);
        layout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    }
    for (auto* scroll:page->findChildren<QScrollArea*>()) {
        scroll->setWidgetResizable(true);
        MobileScroll::adapt(scroll);
    }
}
}
