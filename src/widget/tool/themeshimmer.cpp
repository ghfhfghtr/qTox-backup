/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "themeshimmer.h"
#include "src/widget/style.h"
#include <QAbstractButton>
#include <QApplication>
#include <QAbstractSpinBox>
#include <QComboBox>
#include <QEvent>
#include <QFrame>
#include <QGroupBox>
#include <QHoverEvent>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QPointer>
#include <QToolButton>
#include <QRegularExpression>
#include <QStyle>
#include <QStyleOptionGroupBox>
#include <QVariantAnimation>
#include <QWidget>

namespace {
bool shimmerEnabled(Style& theme)
{
    const QColor background = theme.getColor(Style::ColorPalette::GroundBase);
    return background.isValid() && !Style::isLightColor(background);
}

class ShimmerOverlay final : public QWidget
{
public:
    ShimmerOverlay(QWidget* owner, Style& style)
        : QWidget(owner), theme(style), button(qobject_cast<QAbstractButton*>(owner))
    {
        setObjectName(QStringLiteral("qtoxThemeShimmerOverlay"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        setFocusPolicy(Qt::NoFocus);
        setAutoFillBackground(false);
        setStyleSheet(QStringLiteral("QWidget#qtoxThemeShimmerOverlay { background: transparent; border: none; }"));
        owner->setAttribute(Qt::WA_Hover);
        owner->installEventFilter(this);
        sweep.setParent(this);
        sweep.setObjectName(QStringLiteral("qtoxThemeShimmerAnimation"));
        sweep.setDuration(650);
        sweep.setStartValue(-0.25);
        sweep.setEndValue(1.25);
        sweep.setEasingCurve(QEasingCurve::InOutSine);
        connect(&sweep, &QVariantAnimation::valueChanged, this, [this] { update(); });
        connect(&sweep, &QVariantAnimation::finished, this, [this] { update(); });
        connect(&theme, &Style::themeReload, this, [this] { stop(); update(); });
        setGeometry(owner->rect());
        show();
    }
protected:
    bool eventFilter(QObject*, QEvent* event) override
    {
        auto* owner = parentWidget();
        switch (event->type()) {
        case QEvent::Resize: setGeometry(owner->rect()); break;
        case QEvent::Show: raise(); break;
        case QEvent::Enter:
            if (button) play();
            break;
        case QEvent::HoverEnter:
        case QEvent::HoverMove:
            if (!button) {
                const QPointF point = static_cast<QHoverEvent*>(event)->position();
                const qreal margin = 9 * Style::uiScaleFactor();
                const bool nearEdge = !QRectF(owner->rect()).adjusted(margin, margin, -margin, -margin).contains(point);
                if (nearEdge && !edgeEntered) play();
                edgeEntered = nearEdge;
            }
            break;
        case QEvent::Leave:
        case QEvent::Hide:
        case QEvent::EnabledChange:
            edgeEntered = false;
            stop();
            break;
        default: break;
        }
        return false;
    }
    void paintEvent(QPaintEvent*) override
    {
        if (!shimmerEnabled(theme) || !parentWidget()->isEnabled()) return;
        const qreal scale = Style::uiScaleFactor();
        const qreal inset = qMax(0.75, scale);
        const QRectF box = QRectF(rect()).adjusted(inset, inset, -inset, -inset);
        if (box.isEmpty()) return;
        const qreal radius = button ? box.height() / 2
            : qMin(Style::uiStyleRadius() * scale, box.height() / 2);
        QPainterPath outline;
        outline.addRoundedRect(box, radius, radius);
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        if (auto* group = qobject_cast<QGroupBox*>(parentWidget()); group && !group->title().isEmpty()) {
            QStyleOptionGroupBox option;
            option.initFrom(group);
            option.text = group->title();
            option.textAlignment = group->alignment();
            const QRect title = group->style()->subControlRect(QStyle::CC_GroupBox, &option, QStyle::SC_GroupBoxLabel, group);
            painter.setClipRegion(QRegion(rect()).subtracted(QRegion(title.adjusted(-4, -2, 4, 2))));
        }
        const auto* colors = theme.controlThemeColors();
        const QColor accent = colors ? colors->accent : theme.getColor(Style::ColorPalette::Action);
        // 原有渐变边框保留；普通线框只叠加低强度的同色系层次。
        const bool existingGradient = parentWidget()->styleSheet().contains(QStringLiteral("qlineargradient"), Qt::CaseInsensitive)
            || theme.isDarkTheme();
        if (!button && !existingGradient) {
            QColor first = accent, last = accent;
            first.setAlpha(16); last.setAlpha(55);
            QLinearGradient border(box.topLeft(), box.topRight());
            border.setColorAt(0, first); border.setColorAt(1, last);
            painter.setPen(QPen(QBrush(border), qMax(1.0, scale)));
            painter.setBrush(Qt::NoBrush);
            painter.drawPath(outline);
        }
        if (sweep.state() != QAbstractAnimation::Running) return;
        const qreal center = sweep.currentValue().toReal() * width();
        const qreal band = qMax(28 * scale, width() * 0.24);
        QLinearGradient light(center - band, 0, center + band, 0);
        QColor transparent = accent; transparent.setAlpha(0);
        QColor glow = accent.lighter(140); glow.setAlpha(button ? 45 : 160);
        light.setColorAt(0, transparent); light.setColorAt(.5, glow); light.setColorAt(1, transparent);
        if (button) painter.fillPath(outline, QBrush(light));
        painter.setPen(QPen(QBrush(light), qMax(1.5, 2 * scale)));
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(outline);
    }
private:
    void play()
    {
        if (!shimmerEnabled(theme) || !parentWidget()->isEnabled()
            || sweep.state() == QAbstractAnimation::Running) return;
        raise();
        sweep.start();
    }
    void stop() { sweep.stop(); update(); }
    Style& theme;
    QAbstractButton* button;
    QVariantAnimation sweep;
    bool edgeEntered = false;
};
}

void ThemeShimmer::apply(QWidget* widget, Style& theme)
{
    if (!widget || widget->isWindow() || widget->property("qtoxSingleOutlinePaint").toBool()) return;
    if (!shimmerEnabled(theme)) {
        if (widget->property("qtoxThemeShimmerInstalled").toBool()) {
            delete widget->findChild<QWidget*>(QStringLiteral("qtoxThemeShimmerOverlay"), Qt::FindDirectChildrenOnly);
            widget->setProperty("qtoxThemeShimmerInstalled", false);
        }
        return;
    }
    if (widget->property("qtoxThemeShimmerInstalled").toBool()) return;
    // 可编辑下拉框和数值框只装饰外壳，内部编辑器、箭头不是独立线框。
    for (auto* parent = widget->parentWidget(); parent; parent = parent->parentWidget()) {
        if (qobject_cast<QComboBox*>(parent) || qobject_cast<QAbstractSpinBox*>(parent)) return;
        if (parent->isWindow()) break;
    }
    auto* button = qobject_cast<QAbstractButton*>(widget);
    if (button) {
        if (!qobject_cast<QPushButton*>(button) && !qobject_cast<QToolButton*>(button)) return;
        if (widget->inherits("ToggleSwitch") || widget->objectName() == QStringLiteral("linkBtn")) return;
        if (auto* push = qobject_cast<QPushButton*>(button); push && push->isFlat()) return;
    } else if (!qobject_cast<QGroupBox*>(widget) && !qobject_cast<QLineEdit*>(widget)
               && !qobject_cast<QComboBox*>(widget) && !qobject_cast<QAbstractSpinBox*>(widget)) {
        auto* frame = qobject_cast<QFrame*>(widget);
        const bool card = widget->objectName().contains(QStringLiteral("card"), Qt::CaseInsensitive)
            || widget->objectName() == QStringLiteral("profileHero");
        if (!frame || (frame->frameShape() == QFrame::NoFrame && !card) || frame->frameShape() == QFrame::HLine
            || frame->frameShape() == QFrame::VLine) return;
    }
    widget->setProperty("qtoxThemeShimmerInstalled", true);
    new ShimmerOverlay(widget, theme);
}

void ThemeShimmer::refresh(Style& theme)
{
    const bool enabled = shimmerEnabled(theme);
    const QVariant previous = theme.property("qtoxShimmerDarkMode");
    if (previous.isValid() && previous.toBool() == enabled) return;
    theme.setProperty("qtoxShimmerDarkMode", enabled);
    // 切换主题时统一处理；浅色释放所有覆盖层，深色只为可见控件创建。
    // 删除覆盖层会改变控件树，快照使用弱指针，避免遍历已销毁的子控件。
    QList<QPointer<QWidget>> widgets;
    for (auto* widget : QApplication::allWidgets()) widgets.append(widget);
    for (const auto& widget : widgets) {
        if (widget && (!enabled || widget->isVisible())) apply(widget, theme);
    }
}

QString ThemeShimmer::gradientBackgrounds(const QString& sheet)
{
    if (sheet.contains(QStringLiteral("gradient("), Qt::CaseInsensitive)) return sheet;
    static const QRegularExpression solid(QStringLiteral("background(?:-color)?:\\s*(#[0-9a-fA-F]{6});"));
    QString result;
    qsizetype offset = 0;
    auto matches = solid.globalMatch(sheet);
    while (matches.hasNext()) {
        const auto match = matches.next();
        const QColor color(match.captured(1));
        result += sheet.mid(offset, match.capturedStart() - offset);
        result += QStringLiteral("background: qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 %1,stop:0.5 %2,stop:1 %3);")
            .arg(color.lighter(106).name(), color.name(), color.darker(106).name());
        offset = match.capturedEnd();
    }
    return result + sheet.mid(offset);
}
