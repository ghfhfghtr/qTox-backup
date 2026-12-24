/*
 * menumetrics.cpp - 菜单尺寸与自适应实现
 *
 * 菜单使用全局界面倍率，系统高分屏换算交给 Qt。
 *
 * 每一项都设了下限：即便在高 DPI 下算出很小的值，也不会退化成难以点击的细条；
 * 反过来 100% 的普通屏也不会被莫名放大。
 */
#include "menumetrics.h"
#include "src/widget/style.h"

#include <QApplication>
#include <algorithm>
#include <QFontMetrics>
#include <QAction>
#include <QMenu>
#include <QScreen>
#include <QPainter>
#include <QPainterPath>
#include <QImage>
#include <QFontMetricsF>
#include <QtMath>
#include <QPaintEvent>
#include <QWidgetAction>
#include "src/widget/tool/popupwindowshape.h"
#include <QProxyStyle>
#include <QStyleFactory>
#include <QStyleOptionMenuItem>

namespace MenuMetrics {

namespace {

/* 基准逻辑 DPI：96 对应 100% 缩放 */
constexpr qreal kBaseDpi = 96.0;

/* 各尺寸在 100% 缩放下的基准值 */
constexpr int kBaseFontPx = 13;
constexpr int kBaseItemPx = 24;
constexpr int kBaseIconPx = 16;
constexpr int kBasePaddingPx = 6;

/* 换算后允许的最小值，防止高 DPI 下算出过小的点击区 */
constexpr int kMinItemPx = 22;
constexpr int kMinIconPx = 14;

int scaled(int base, qreal factor, int minimum = 0)
{
    const int v = qRound(base * factor);
    return minimum > 0 && v < minimum ? minimum : v;
}

// 小数像素宽度必须向上取整，避免 Linux 字体在放大后被误判为放不下。
int textWidth(const QFont& font, const QString& text)
{
    return qCeil(QFontMetricsF(font).horizontalAdvance(text));
}

void paintThemedIcon(QPainter* painter, const QIcon& icon, const QRect& rect,
                     QIcon::Mode mode, const QColor& color)
{
    const qreal dpr = painter->device()->devicePixelRatioF();
    const QPixmap source = icon.pixmap(rect.size(), dpr, mode, QIcon::Off);
    if (source.isNull()) {
        return;
    }

    // 只对黑白灰单色图标换色；彩色状态圆点（绿/黄/红）与多色图标必须保留原色。
    const QImage image = icon.pixmap(rect.size(), dpr, QIcon::Normal, QIcon::Off)
                             .toImage().convertToFormat(QImage::Format_ARGB32);
    QColor first;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor pixel = image.pixelColor(x, y);
            if (pixel.alpha() < 32) continue;
            const int spread = qMax(pixel.red(), qMax(pixel.green(), pixel.blue()))
                             - qMin(pixel.red(), qMin(pixel.green(), pixel.blue()));
            if (spread > 24) {
                painter->drawPixmap(rect, source);
                return;
            }
            if (!first.isValid()) first = pixel;
            if (qAbs(pixel.red() - first.red()) > 12
                || qAbs(pixel.green() - first.green()) > 12
                || qAbs(pixel.blue() - first.blue()) > 12) {
                painter->drawPixmap(rect, source);
                return;
            }
        }
    }

    QPixmap tinted(source.size());
    tinted.setDevicePixelRatio(source.devicePixelRatio());
    tinted.fill(Qt::transparent);
    {
        QPainter iconPainter(&tinted);
        iconPainter.drawPixmap(0, 0, source);
        iconPainter.setCompositionMode(QPainter::CompositionMode_SourceIn);
        iconPainter.fillRect(tinted.rect(), color);
    }
    painter->drawPixmap(rect, tinted);
}

// 菜单项共用布局：文字居中，图标/勾选/快捷键/子菜单箭头各有独立位置。
class BalancedMenuStyle final : public QProxyStyle
{
public:
    BalancedMenuStyle() : QProxyStyle(QStyleFactory::create(QStringLiteral("Fusion"))) {}
    int styleHint(StyleHint hint, const QStyleOption* option, const QWidget* widget,
                  QStyleHintReturn* data) const override
    {
        if (hint == SH_Menu_Scrollable) return 1;
        return QProxyStyle::styleHint(hint, option, widget, data);
    }
    QSize sizeFromContents(ContentsType type, const QStyleOption* option,
                           const QSize& size, const QWidget* widget) const override
    {
        const auto* item = qstyleoption_cast<const QStyleOptionMenuItem*>(option);
        if (type != CT_MenuItem || !item)
            return QProxyStyle::sizeFromContents(type, option, size, widget);
        if (item->menuItemType == QStyleOptionMenuItem::Separator)
            return QSize(1, qRound(9 * scaleFactor()));
        const int left = leftReserve(*item);
        const int right = rightReserve(*item);
        const int width = textWidth(item->font, item->text.section(QLatin1Char('\t'), 0, 0)) + qMax(1,qRound(scaleFactor()))
                        + left + right + 2 * horizontalPadding();
        return QSize(width,
                     qMax(itemHeight(), QFontMetrics(item->font).height() + 2 * padding()));
    }
    void drawControl(ControlElement element, const QStyleOption* option, QPainter* painter,
                     const QWidget* widget) const override
    {
        const auto* item = qstyleoption_cast<const QStyleOptionMenuItem*>(option);
        if (element != CE_MenuItem || !item) {
            QProxyStyle::drawControl(element, option, painter, widget);
            return;
        }
        if (item->menuItemType == QStyleOptionMenuItem::Separator) {
            painter->save();
            painter->setPen(item->palette.color(QPalette::Mid));
            painter->drawLine(item->rect.left() + horizontalPadding(), item->rect.center().y(),
                              item->rect.right() - horizontalPadding(), item->rect.center().y());
            painter->restore();
            return;
        }
        if (item->menuItemType != QStyleOptionMenuItem::Normal
            && item->menuItemType != QStyleOptionMenuItem::SubMenu
            && item->menuItemType != QStyleOptionMenuItem::DefaultItem) {
            QProxyStyle::drawControl(element, option, painter, widget);
            return;
        }
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        const bool enabled = item->state.testFlag(State_Enabled);
        const bool selected = enabled && item->state.testFlag(State_Selected);
        if (selected) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(item->palette.brush(QPalette::Highlight));
            painter->drawRoundedRect(item->rect.adjusted(1, 1, -1, -1),
                                     5 * scaleFactor(), 5 * scaleFactor());
        }
        const auto group = enabled ? QPalette::Active : QPalette::Disabled;
        const QColor ink = item->palette.color(group, selected ? QPalette::HighlightedText : QPalette::WindowText);
        const QRect content = item->rect.adjusted(horizontalPadding(), 0, -horizontalPadding(), 0);
        const int side = iconSize();
        const int gap = qRound(5 * scaleFactor());
        int left = content.left();
        auto visual = [&](const QRect& logical) { return visualRect(item->direction, item->rect, logical); };
        if (item->menuHasCheckableItems) {
            if (item->checked) {
                const QRect check = visual(QRect(left, content.center().y() - side / 2, side, side));
                QPainterPath mark;
                mark.moveTo(check.left() + side * .18, check.center().y());
                mark.lineTo(check.left() + side * .40, check.center().y() + side * .22);
                mark.lineTo(check.left() + side * .84, check.center().y() - side * .28);
                painter->setPen(QPen(ink, qMax(qreal(1.5), 1.8 * scaleFactor()),
                                     Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                painter->drawPath(mark);
            }
            // 勾选与图标共用一列，不再重复占位。
        }
        if (!item->icon.isNull() && !item->checked) {
            const QIcon::Mode iconMode = selected ? QIcon::Selected
                                                   : enabled ? QIcon::Normal : QIcon::Disabled;
            paintThemedIcon(painter, item->icon,
                            visual(QRect(left, content.center().y() - side / 2, side, side)),
                            iconMode, ink);
        }
        const int leftSpace = leftReserve(*item), rightSpace = rightReserve(*item);
        QFont font = item->font;
        if (item->menuItemType == QStyleOptionMenuItem::DefaultItem) font.setBold(true);
        painter->setFont(font);
        painter->setPen(ink);
        const QRect label = content.adjusted(leftSpace, 0, -rightSpace, 0);
        const QString title = QFontMetrics(font).elidedText(item->text.section(QLatin1Char('\t'), 0, 0),
                                                         Qt::ElideRight, label.width());
        painter->drawText(label, Qt::AlignLeading | Qt::AlignVCenter | Qt::TextShowMnemonic, title);
        int right = content.right();
        if (item->menuItemType == QStyleOptionMenuItem::SubMenu) {
            QStyleOption arrow;
            const int arrowSide = qRound(9 * scaleFactor());
            arrow.rect = visual(QRect(right - arrowSide + 1, content.center().y() - arrowSide / 2, arrowSide, arrowSide));
            arrow.state = item->state;
            arrow.palette = item->palette;
            arrow.palette.setColor(QPalette::ButtonText, ink);
            QProxyStyle::drawPrimitive(item->direction == Qt::RightToLeft ? PE_IndicatorArrowLeft : PE_IndicatorArrowRight,
                                       &arrow, painter, widget);
            right -= arrowSide + gap;
        }
        const QString shortcut = item->text.section(QLatin1Char('\t'), 1);
        if (!shortcut.isEmpty()) {
            const int width = textWidth(font,shortcut);
            painter->drawText(visual(QRect(right - width + 1, content.top(), width, content.height())),
                              Qt::AlignCenter, shortcut);
        }
        painter->restore();
    }
protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        auto* menu = qobject_cast<QMenu*>(watched);
        if (menu && (event->type() == QEvent::ActionAdded || event->type() == QEvent::ActionChanged
                     || event->type() == QEvent::ActionRemoved))
            menu->setProperty("qtoxMenuThemeGeneration", QVariant());
        if (!menu || event->type() != QEvent::Paint)
            return QProxyStyle::eventFilter(watched, event);
        // 绘制也走共用入口，避免父窗口的 QMenu::item 样式再次把文字推回左边。
        QPainter painter(menu);
        painter.setClipRegion(static_cast<QPaintEvent*>(event)->region());
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(menu->palette().color(QPalette::Mid), 1));
        painter.setBrush(menu->palette().brush(QPalette::Window));
        painter.drawRoundedRect(QRectF(menu->rect()).adjusted(.5, .5, -.5, -.5),
                                 PopupWindowShape::radius(), PopupWindowShape::radius());
        bool checkable = false;
        int icons = 0, shortcuts = 0;
        for (auto* action : menu->actions()) {
            if (!action->isVisible() || action->isSeparator()) continue;
            checkable = checkable || action->isCheckable();
            if (!action->icon().isNull()) icons = iconSize();
            shortcuts = qMax(shortcuts, textWidth(menu->font(),
                action->shortcut().isEmpty() ? action->text().section(QLatin1Char('\t'), 1)
                                            : action->shortcut().toString(QKeySequence::NativeText)));
        }
        for (auto* action : menu->actions()) {
            if (!action->isVisible() || qobject_cast<QWidgetAction*>(action)) continue;
            QStyleOptionMenuItem item;
            item.initFrom(menu);
            item.font = action->font().resolve(menu->font());
            // QAction 默认字体可能是创建时的应用字号，优先使用菜单的实时字号。
            if (!action->font().resolveMask()) item.font = menu->font();
            item.rect = menu->actionGeometry(action);
            if (item.rect.isEmpty()) continue;
            // 原生平台可能保留了较宽的快捷键测量缓存；绘制列始终按实际窗口宽度排版。
            const int frame=qRound(4*scaleFactor())+1;
            item.rect.setLeft(frame);
            item.rect.setRight(menu->width()-frame-1);
            item.palette = menu->palette();
            item.menuHasCheckableItems = checkable;
            item.maxIconWidth = icons;
            item.reservedShortcutWidth = shortcuts;
            item.icon = action->icon();
            item.checked = action->isChecked();
            item.text = action->text();
            if (!action->shortcut().isEmpty())
                item.text += QLatin1Char('\t') + action->shortcut().toString(QKeySequence::NativeText);
            item.menuItemType = action->isSeparator() ? QStyleOptionMenuItem::Separator
                : action->menu() ? QStyleOptionMenuItem::SubMenu
                : action == menu->defaultAction() ? QStyleOptionMenuItem::DefaultItem
                : QStyleOptionMenuItem::Normal;
            item.state.setFlag(State_Enabled, action->isEnabled());
            item.state.setFlag(State_Selected, action == menu->activeAction());
            drawControl(CE_MenuItem, &item, &painter, menu);
        }
        const int inset = qRound(4 * scaleFactor()) + 1;
        bool above = false, below = false;
        for (auto* action : menu->actions()) {
            if (!action->isVisible()) continue;
            const QRect area = menu->actionGeometry(action);
            // Qt 自动折叠的首尾/连续分隔线没有几何区域，不是滚动出屏的项目。
            if (area.isEmpty()) continue;
            above = above || area.bottom() < 0;
            below = below || area.top() >= menu->height();
        }
        for (bool up : {true, false}) {
            if ((up && !above) || (!up && !below)) continue;
            const int height = qRound(16 * scaleFactor());
            const QRect strip(inset, up ? inset : menu->height() - inset - height,
                              menu->width() - 2 * inset, height);
            painter.fillRect(strip, menu->palette().brush(QPalette::Window));
            QStyleOption arrow;
            arrow.rect = QRect(strip.center().x() - height / 4, strip.top() + height / 4, height / 2, height / 2);
            arrow.palette = menu->palette();
            arrow.state = State_Enabled;
            QProxyStyle::drawPrimitive(up ? PE_IndicatorArrowUp : PE_IndicatorArrowDown, &arrow, &painter, menu);
        }
        return true;
    }
private:
    static int horizontalPadding() { return qRound(8 * scaleFactor()); }
    static int leftReserve(const QStyleOptionMenuItem& item)
    {
        const int columns = int(item.menuHasCheckableItems) + int(item.maxIconWidth > 0 || !item.icon.isNull());
        return (columns ? 1 : 0) * (iconSize() + qRound(5 * scaleFactor()));
    }
    static int rightReserve(const QStyleOptionMenuItem& item)
    {
        return item.reservedShortcutWidth
            + (item.reservedShortcutWidth ? qRound(5 * scaleFactor()) : 0)
            + (item.menuItemType == QStyleOptionMenuItem::SubMenu ? qRound(14 * scaleFactor()) : 0);
    }
};

}  // namespace

qreal scaleFactor()
{
    // Qt 已负责系统高分屏换算，菜单与其他控件共用用户选择的界面倍率。
    return Style::uiScaleFactor();
}

int fontPixelSize(int base)
{
    int b = base;
    if (b <= 0) {
        // 取应用当前字体的像素高作为基准，保证与整体界面协调
        const QFont f = QApplication::font();
        b = f.pixelSize() > 0 ? f.pixelSize() : qRound(f.pointSize() * kBaseDpi / 72.0);
        if (b <= 0) {
            b = kBaseFontPx;
        }
    }
    return qMax(11, scaled(b, scaleFactor()));
}

int itemHeight()
{
    // 行高至少要容得下一行文字 + 上下留白
    const int line = QFontMetrics(QApplication::font()).height();
    const int byFont = line + scaled(10, scaleFactor());
    return scaled(kBaseItemPx, scaleFactor(), kMinItemPx) > byFont
               ? scaled(kBaseItemPx, scaleFactor(), kMinItemPx)
               : qMax(kMinItemPx, byFont);
}

int iconSize()
{
    return scaled(kBaseIconPx, scaleFactor(), kMinIconPx);
}

int padding()
{
    return scaled(kBasePaddingPx, scaleFactor());
}

void apply(QMenu* menu)
{
    if (menu == nullptr) {
        return;
    }

    if (!menu->findChild<QObject*>(QStringLiteral("qtoxBalancedMenuStyle"), Qt::FindDirectChildrenOnly)) {
        auto* menuStyle = new BalancedMenuStyle;
        menuStyle->setObjectName(QStringLiteral("qtoxBalancedMenuStyle"));
        menuStyle->setParent(menu);
        menu->setStyle(menuStyle);
        menu->installEventFilter(menuStyle);
    }
    QFont f = menu->font();
    f.setPixelSize(fontPixelSize(kBaseFontPx));
    menu->setFont(f);

    // 图标随缩放变大，否则大字号配小图标会很挤
    for (QAction* action : menu->actions()) {
        if (action == nullptr) {
            continue;
        }
        if (action->isSeparator()) {
            continue;
        }
        QFont actionFont = action->font();
        actionFont.setPixelSize(f.pixelSize());
        action->setFont(actionFont);
        // 用样式表保证行高与留白随缩放变化
        action->setProperty("menuRowHeight", itemHeight());
    }

    QStyleOptionMenuItem option;
    option.font = f;
    // Qt 的菜单选项默认会预留勾选列；没有可勾选项时必须显式关闭。
    option.menuHasCheckableItems = false;
    option.maxIconWidth = 0;
    option.reservedShortcutWidth = 0;
    for (auto* action : menu->actions()) {
        if (!action->isVisible() || action->isSeparator()) continue;
        option.menuHasCheckableItems = option.menuHasCheckableItems || action->isCheckable();
        if (!action->icon().isNull()) option.maxIconWidth = iconSize();
        const QString shortcut = action->shortcut().isEmpty()
            ? action->text().section(QLatin1Char('\t'), 1) : action->shortcut().toString(QKeySequence::NativeText);
        option.reservedShortcutWidth = qMax(option.reservedShortcutWidth, textWidth(f,shortcut));
    }
    int width = 0;
    auto* balanced = dynamic_cast<BalancedMenuStyle*>(menu->findChild<QObject*>(
        QStringLiteral("qtoxBalancedMenuStyle"), Qt::FindDirectChildrenOnly));
    for (auto* action : menu->actions()) {
        option.text = action->text();
        option.font = action->font().resolve(f);
        if (action == menu->defaultAction()) option.font.setBold(true);
        option.menuItemType = action->menu() ? QStyleOptionMenuItem::SubMenu : QStyleOptionMenuItem::Normal;
        if (action->isVisible() && !action->isSeparator() && !qobject_cast<QWidgetAction*>(action))
            width = qMax(width, balanced->sizeFromContents(QStyle::CT_MenuItem, &option, {}, menu).width());
    }
    const int available = menu->screen() ? menu->screen()->availableGeometry().width() - 16 : QWIDGETSIZE_MAX;
    const int compactWidth=qBound(1,width+2*qRound(4*scaleFactor())+2,qMax(1,available));
    const auto actions=menu->actions();
    const bool embedded=std::any_of(actions.cbegin(),actions.cend(),[](QAction* action){
        return action->isVisible() && qobject_cast<QWidgetAction*>(action);
    });
    // 标准菜单按实际内容定宽，避免 Qt 再次附加快捷键列及平台默认留白。
    menu->setMaximumWidth(embedded?qMax(40,available):compactWidth);
    menu->setMinimumWidth(compactWidth);

    // 字体、测量和绘制在本组件集中维护，配色由 Style 注入。
}

QString styleSheet(const QMenu*)
{
    return QStringLiteral("QMenu { padding: %1px; }").arg(qRound(4 * scaleFactor()));
}

QString styleSheet()
{
    return styleSheet(nullptr);
}

}  // namespace MenuMetrics
