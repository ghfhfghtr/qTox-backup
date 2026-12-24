/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "src/widget/style.h"
#include "src/widget/roundedframe.h"
#include <QApplication>
#include <QEvent>
#include <QGroupBox>
#include <QLayout>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QStyleOptionGroupBox>

// 玻璃材质唯一入口：卡片、导航和登录品牌区共用静态绘制，不截屏、不持续刷新。
namespace GlassMaterial {
enum class Role { Card, Navigation };

inline void paint(QPainter& painter, const QRectF& bounds, qreal radius, Role role,
                  const Style::ThemeColors& colors)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    const qreal depth = role == Role::Card ? qMin(radius*.5, bounds.height()/12) : 0;
    const QRectF area = role == Role::Card ? bounds.adjusted(2, 1.5, -2, -depth-2)
                                           : bounds.adjusted(.5, .5, -.5, -.5);
    if (role == Role::Card) {
        painter.setPen(Qt::NoPen);
        for (int pass = 6; pass > 0; --pass) {
            painter.setBrush(QColor(83, 67, 151, 6));
            painter.drawRoundedRect(area.translated(1, depth+pass*.25), radius, radius);
        }
        // 后层向下错开，形成有体积的玻璃侧面，前层仍承载清晰的文字。
        QLinearGradient side(area.topLeft(), area.bottomRight()+QPointF(0,depth));
        side.setColorAt(0, QColor(220,216,249,230));
        side.setColorAt(.7, QColor(167,162,224,200));
        side.setColorAt(1, QColor(139,191,229,215));
        painter.setBrush(side); painter.setPen(QPen(QColor(145,149,204,135), 1));
        painter.drawRoundedRect(area.translated(1,depth), radius, radius);
    }
    QPainterPath clip; clip.addRoundedRect(area, radius, radius);
    painter.save();
    painter.setClipPath(clip, Qt::IntersectClip);
    QLinearGradient body(area.topLeft(), area.bottomRight());
    const bool navigation = role == Role::Navigation;
    body.setColorAt(0, QColor(255, 255, 255, navigation ? 170 : 225));
    body.setColorAt(.38, QColor(235, 238, 255, 208));
    body.setColorAt(.68, QColor(211, 224, 255, navigation ? 200 : 172));
    body.setColorAt(1, QColor(224, 215, 255, 222));
    painter.fillPath(clip, body);
    const qreal span = qMax(area.width(), area.height());
    QRadialGradient ice(QPointF(area.right(), area.bottom()), qMax(qreal(1), span*.9));
    ice.setColorAt(0, QColor(107, 210, 255, navigation ? 95 : 90));
    ice.setColorAt(.65, QColor(158, 170, 255, 24));
    ice.setColorAt(1, QColor(255, 255, 255, 0));
    painter.fillPath(clip, ice);
    QRadialGradient violet(QPointF(area.left()+area.width()*.2, area.bottom()+area.height()*.15), qMax(qreal(1), span*.8));
    violet.setColorAt(0, QColor(143,109,240,112));
    violet.setColorAt(.7, QColor(178,158,255,20));
    violet.setColorAt(1, QColor(255,255,255,0));
    painter.fillPath(clip, violet);
    QLinearGradient reflection(area.topLeft(), area.bottomRight());
    reflection.setColorAt(0, QColor(255,255,255,90));
    reflection.setColorAt(.25, QColor(255,255,255,0));
    reflection.setColorAt(.40, QColor(255,255,255,175));
    reflection.setColorAt(.46, QColor(255,255,255,16));
    reflection.setColorAt(1, QColor(255,255,255,0));
    painter.fillPath(clip, reflection);
    painter.restore();
    QLinearGradient edge(area.topLeft(), area.bottomRight());
    edge.setColorAt(0, QColor(255,255,255,245));
    edge.setColorAt(.45, QColor(204,224,255,225));
    edge.setColorAt(1, colors.border);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(edge, 1));
    painter.drawRoundedRect(area, radius, radius);
    if (radius > 2) {
        painter.setPen(QPen(QColor(255,255,255,125), 1));
        painter.drawRoundedRect(area.adjusted(1,1,-1,-1), qMax(qreal(0),radius-1), qMax(qreal(0),radius-1));
    }
    // 下缘的微弱厚度与上缘反光形成玻璃切面，仍只绘制静态路径。
    if (radius > 2) {
        QLinearGradient bevel(area.bottomLeft(), area.bottomRight());
        bevel.setColorAt(0, QColor(181,161,235,45));
        bevel.setColorAt(.5, QColor(139,153,220,100));
        bevel.setColorAt(1, QColor(114,189,235,70));
        painter.setPen(QPen(bevel, 2.2, Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(QPointF(area.left()+radius, area.bottom()-1), QPointF(area.right()-radius, area.bottom()-1));
    }
    painter.restore();
}

class Layer final : public QWidget {
public:
    Layer(QWidget* host, Style& theme_, Role role_) : QWidget(host), theme(&theme_), role(role_)
    {
        setObjectName(QStringLiteral("qtoxGlassMaterial"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        setAttribute(Qt::WA_StyledBackground, false);
        setFocusPolicy(Qt::NoFocus);
        host->installEventFilter(this);
        setGeometry(host->rect()); lower(); show();
    }
protected:
    bool eventFilter(QObject* object, QEvent* event) override
    {
        if (object == parentWidget() && (event->type() == QEvent::Resize || event->type() == QEvent::Show)) {
            setGeometry(parentWidget()->rect()); lower(); update();
        }
        return QWidget::eventFilter(object, event);
    }
    void paintEvent(QPaintEvent*) override
    {
        if (!theme || !theme->isCrystalGlassTheme()) return;
        QPainter painter(this);
        paint(painter, rect(), role == Role::Card ? 14*Style::uiScaleFactor() : 0,
              role, Style::crystalGlassThemeColors());
        // 分组标题由父控件先画，玻璃层再画；在材质上重绘一次，避免标题被蒙白。
        if (auto* card = qobject_cast<QGroupBox*>(parentWidget()); card && !card->title().isEmpty()) {
            QStyleOptionGroupBox option;
            option.initFrom(card); option.text = card->title();
            option.textAlignment = Qt::AlignLeft | Qt::AlignVCenter;
            option.subControls = QStyle::SC_GroupBoxLabel;
            if (card->isCheckable()) option.subControls |= QStyle::SC_GroupBoxCheckBox;
            const auto title = card->style()->subControlRect(QStyle::CC_GroupBox, &option, QStyle::SC_GroupBoxLabel, card);
            painter.setFont(card->font()); painter.setPen(Style::crystalGlassThemeColors().text);
            painter.drawText(title, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextShowMnemonic, card->title());
            if (card->isCheckable()) {
                QStyleOption check; check.initFrom(card);
                check.rect = card->style()->subControlRect(QStyle::CC_GroupBox, &option, QStyle::SC_GroupBoxCheckBox, card);
                check.state.setFlag(QStyle::State_On, card->isChecked());
                check.state.setFlag(QStyle::State_Off, !card->isChecked());
                card->style()->drawPrimitive(QStyle::PE_IndicatorCheckBox, &check, &painter, card);
            }
        }
    }
private:
    QPointer<Style> theme;
    Role role;
};

// 玻璃侧面属于绘制区域，控件必须留在正面内部；基准边距与全局缩放共用。
class ContentInsets final : public QObject
{
public:
    explicit ContentInsets(QWidget* host) : QObject(host)
    {
        setObjectName(QStringLiteral("qtoxGlassContentInsets"));
        host->installEventFilter(this);
        updateMargins();
    }
    void updateMargins(bool restore = false)
    {
        auto* host = qobject_cast<QWidget*>(parent());
        auto* layout = host ? host->layout() : nullptr;
        if (!layout || updating) return;
        updating = true;
        const char* originalKey = "qtoxGlassOriginalMargins";
        if (!layout->property(originalKey).isValid()) {
            const auto m = layout->contentsMargins();
            const QVariant base = layout->property("qtoxScaleBaseMargins");
            layout->setProperty(originalKey, base.isValid() ? base
                : QVariant(QVariantList{m.left(), m.top(), m.right(), m.bottom()}));
            // 全局缩放把边距和间距一起捕获，不能遗漏间距的基准。
            if (!layout->property("qtoxScaleBaseSpacing").isValid())
                layout->setProperty("qtoxScaleBaseSpacing", layout->spacing());
        }
        auto base = layout->property(originalKey).toList();
        if (base.size() == 4) {
            if (!restore) {
                const int safe[] = {16, 12, 16, 22};
                for (int i = 0; i < 4; ++i) base[i] = qMax(base[i].toInt(), safe[i]);
            }
            layout->setProperty("qtoxScaleBaseMargins", base);
            const qreal scale = Style::uiScaleFactor();
            const QMargins margins(qRound(base[0].toInt()*scale), qRound(base[1].toInt()*scale),
                                   qRound(base[2].toInt()*scale), qRound(base[3].toInt()*scale));
            if (layout->contentsMargins() != margins) {
                layout->setContentsMargins(margins);
                layout->activate();
            }
        }
        if (restore) layout->setProperty(originalKey, QVariant());
        updating = false;
    }
protected:
    bool eventFilter(QObject* object, QEvent* event) override
    {
        if (object == parent() && (event->type() == QEvent::LayoutRequest
            || event->type() == QEvent::Show || event->type() == QEvent::Resize)) updateMargins();
        return QObject::eventFilter(object, event);
    }
private:
    bool updating = false;
};

inline void apply(QWidget* host, Style& theme)
{
    if (!host || host->objectName() == QStringLiteral("qtoxGlassMaterial")) return;
    auto* layer = host->findChild<QWidget*>(QStringLiteral("qtoxGlassMaterial"), Qt::FindDirectChildrenOnly);
    auto* insets = static_cast<ContentInsets*>(host->findChild<QObject*>(
        QStringLiteral("qtoxGlassContentInsets"), Qt::FindDirectChildrenOnly));
    const auto* frame = qobject_cast<RoundedFrame*>(host);
    if (!theme.isCrystalGlassTheme() || (frame && !frame->usesGlassMaterial())) {
        if (insets) { insets->updateMargins(true); delete insets; }
        delete layer; return;
    }
    const QString name = host->objectName();
    const bool navigation = name == QStringLiteral("leftPanel") || name == QStringLiteral("navRail");
    const bool card = qobject_cast<QGroupBox*>(host) || name == QStringLiteral("profileHero")
        || name == QStringLiteral("profileCard") || name == QStringLiteral("profileIdentityCard");
    const bool paintedCard = frame && frame->usesGlassMaterial();
    if (card || paintedCard) {
        if (!insets) insets = new ContentInsets(host);
        else insets->updateMargins();
    }
    // RoundedFrame 已自行绘制材质，只管理内边距，避免重复叠加玻璃层。
    if (paintedCard || (!navigation && !card)) return;
    if (!layer) layer = new Layer(host, theme, navigation ? Role::Navigation : Role::Card);
    layer->update();
}

inline void refresh(Style& theme)
{
    QList<QPointer<QWidget>> snapshot;
    for (auto* widget : QApplication::allWidgets()) snapshot.append(widget);
    for (const auto& widget : snapshot) if (widget) apply(widget, theme);
}

inline QString styleSheet(const QString& scope, const Style::ThemeColors& c, qreal scale)
{
    const bool controls = scope == QStringLiteral("window/general.qss") || scope == QStringLiteral("settings")
        || scope == QStringLiteral("profile") || scope == QStringLiteral("dialog")
        || scope == QStringLiteral("login") || scope == QStringLiteral("loginActions")
        || scope == QStringLiteral("button") || scope == QStringLiteral("primaryButton")
        || scope == QStringLiteral("progress") || scope == QStringLiteral("navRail/navRail.qss");
    if (!controls) return {};
    const QString sheen = QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 rgba(255,255,255,240),stop:0.4 rgba(238,241,255,210),stop:0.52 rgba(225,237,255,180),stop:1 rgba(224,216,255,225))");
    const QString primary = QStringLiteral("qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #7265CD,stop:0.45 #625AC2,stop:0.54 #535EB8,stop:1 #396A9B)");
    QString sheet = QStringLiteral(
        "QMainWindow, QWidget#centralwidget, QWidget#contentWidget, QDialog { background: qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #F4F5FF,stop:0.5 #E9ECFC,stop:1 #DDEBFA); }"
        "QGroupBox, #profileHero, #profileCard, #profileIdentityCard { background: transparent; border: none; border-radius:14px; color: __TEXT__; }"
        "QGroupBox::title { background: transparent; color: __TEXT__; }"
        "QLineEdit, QTextEdit, QPlainTextEdit, QComboBox, QAbstractSpinBox { background: __SHEEN__; color: __TEXT__; border-color: __BORDER__; }"
        "QLineEdit:focus, QComboBox:focus, QAbstractSpinBox:focus { border-color: __ACCENT__; }"
        "QPushButton { background: __SHEEN__; color: __TEXT__; border:1px solid __BORDER__; border-top-color:#ffffff; border-left-color:#eef3ff; border-bottom-color:#9faedb; border-right-color:#a8b0db; }"
        "QPushButton:hover { background: qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #FFFFFF,stop:1 #DBE2FD); border-color:__ACCENT__; }"
        "QPushButton:pressed { background: #D3DEF6; }"
        "QPushButton[qtoxCapsuleAccent=\"true\"], QPushButton#loginButton, QPushButton#createAccountButton { background: __PRIMARY__; color:white; border-color: __ACCENT__; border-top-color:#b9c1f5; border-bottom-color:#424f9c; }"
        "QPushButton:disabled { background: #E4E7F3; color:__SECONDARY__; border-color:__BORDER__; }"
        "QWidget#rightPanel { background: qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #FAFBFF,stop:0.55 #EFF2FF,stop:1 #E2ECFC); }"
        "QProgressBar { background: #EEF1FB; color: __TEXT__; border-color:__BORDER__; }"
        "QProgressBar::chunk, QSlider::sub-page:horizontal { background:__PRIMARY__; }");
    if (scope == QStringLiteral("primaryButton"))
        sheet += QStringLiteral("QPushButton:enabled { background:__PRIMARY__; color:white; border-color:__ACCENT__; }");
    return Style::scaleStyleSheet(sheet.replace(QStringLiteral("__TEXT__"), c.text.name())
        .replace(QStringLiteral("__BORDER__"), c.border.name()).replace(QStringLiteral("__ACCENT__"), c.accent.name())
        .replace(QStringLiteral("__SECONDARY__"), c.secondary.name()).replace(QStringLiteral("__SHEEN__"), sheen)
        .replace(QStringLiteral("__PRIMARY__"), primary), scale);
}
}
