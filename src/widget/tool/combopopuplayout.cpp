/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "combopopuplayout.h"
#include "combopopupfilter.h"
#include "popupwindowshape.h"
#include "src/widget/style.h"
#include <QAbstractItemView>
#include <QAbstractItemModel>
#include <QComboBox>
#include <QEvent>
#include <QFrame>
#include <QLayout>
#include <QListView>
#include <QProxyStyle>
#include <QScreen>
#include <QScopedValueRollback>
#include <QStyleFactory>
#include <QTimer>
#include <QApplication>
#include <QScrollBar>

namespace {
class ComboListStyle final : public QProxyStyle
{
public:
    ComboListStyle() : QProxyStyle(QStyleFactory::create(QStringLiteral("Fusion"))) {}
    int styleHint(StyleHint hint, const QStyleOption* option = nullptr,
                  const QWidget* widget = nullptr, QStyleHintReturn* result = nullptr) const override
    {
        // 使用标准列表滚动条，避免菜单式上下滚动区额外占出空行。
        if (hint == SH_ComboBox_Popup) return 0;
        return QProxyStyle::styleHint(hint, option, widget, result);
    }
};
}

void ComboPopupLayout::apply(QComboBox* combo, Style& style)
{
    if (combo && !combo->findChild<QObject*>(QStringLiteral("comboPopupLayout"), Qt::FindDirectChildrenOnly))
        new ComboPopupLayout(combo, style);
}

ComboPopupLayout::ComboPopupLayout(QComboBox* target, Style& style)
    : QObject(target), combo(target), theme(style)
{
    setObjectName(QStringLiteral("comboPopupLayout"));
    auto* listStyle = new ComboListStyle;
    listStyle->setParent(target);
    target->setStyle(listStyle);
    target->installEventFilter(this);
    bindView();
#ifndef Q_OS_ANDROID
    refresh();
#endif
    connect(&theme, &Style::themeReload, this, [this] { schedule(); });
}

void ComboPopupLayout::bindView()
{
    if (!combo) return;
    if (view != combo->view()) {
        if (view) view->removeEventFilter(this);
        if (popup) popup->removeEventFilter(this);
        view = combo->view();
        popup = view->window();
        view->setObjectName(QStringLiteral("qtoxComboPopupView"));
        popup->setObjectName(QStringLiteral("qtoxComboPopup"));
        view->setFrameShape(QFrame::NoFrame);
        // 像素范围按实际内容收尾，兼容最后一项行高不同的列表。
        view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        view->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        if (auto* list = qobject_cast<QListView*>(view)) { list->setSpacing(0); list->setUniformItemSizes(false); }
        view->installEventFilter(this);
        popup->installEventFilter(this);
    }
    if (model == view->model()) return;
    if (model) disconnect(model, nullptr, this, nullptr);
    model = view->model();
    if (!model) return;
    auto changed = [this] { schedule(); };
    connect(model, &QAbstractItemModel::modelReset, this, changed);
    connect(model, &QAbstractItemModel::rowsInserted, this, changed);
    connect(model, &QAbstractItemModel::rowsRemoved, this, changed);
    connect(model, &QAbstractItemModel::dataChanged, this, changed);
}

void ComboPopupLayout::schedule()
{
#ifdef Q_OS_ANDROID
    // 隐藏的下拉窗口不参与尺寸刷新；展开时统一完成，避免隐藏布局自激。
    if (!popup || !popup->isVisible()) return;
#endif
    if (pending || updating) return;
    pending = true;
    QTimer::singleShot(0, this, [this] { pending = false; refresh(); });
}

void ComboPopupLayout::refresh()
{
    if (!combo || updating) return;
    bindView();
    if (!view || !popup) return;
    const QScopedValueRollback<bool> guard(updating, true);
    // 弹出的列表是独立窗口，不能依靠所属页面的字体继承。
    Style::setScaledFont(view, Style::getFont(Style::Font::Medium));
    const QString sheet = theme.themeControlStyleSheet(QStringLiteral("comboPopup"));
    if (popup->styleSheet() != sheet) popup->setStyleSheet(sheet);
    if (view->styleSheet() != sheet) view->setStyleSheet(sheet);
    view->ensurePolished();
    view->doItemsLayout();
    const int padding = qMax(2, qRound(4 * Style::uiScaleFactor()));
    if (auto* layout = popup->layout()) layout->setContentsMargins(padding, padding, padding, padding);
    const int budget = combo->screen() ? combo->screen()->availableGeometry().height() - 2 * padding - 12 : 600;
    int height = 0;
    int fittedRows = 0;
    const int count = qMin(combo->count(), qMax(1, combo->maxVisibleItems()));
    for (int i = 0; i < count; ++i) {
        const int hint = view->sizeHintForRow(i);
        const int row = hint > 0 ? hint : view->fontMetrics().height() + 2 * padding;
        if (height && height + row > budget) break;
        height += row;
        ++fittedRows;
    }
    height = qBound(1, height, qMax(1, budget));
    if (view->minimumHeight() != height || view->maximumHeight() != height) view->setFixedHeight(height);
    const auto margins = popup->contentsMargins();
    const int total = height + 2 * padding + margins.top() + margins.bottom();
    popup->setMinimumHeight(0);
    if (popup->layout()) popup->layout()->setSizeConstraint(QLayout::SetNoConstraint);
    if (popup->height() != total) popup->resize(popup->width(), total);
    if (popup->layout()) popup->layout()->activate();
    // 全部项目已容纳时禁止列表还保留上次弹出计算出的空白滚动范围。
    if (fittedRows == combo->count() && height < budget) {
        view->scrollToTop();
        view->verticalScrollBar()->setRange(0, 0);
    }
    if (combo->screen()) {
        const QRect available = combo->screen()->availableGeometry();
        const QRect frame = popup->frameGeometry();
        const int x = qBound(available.left(), frame.left(), qMax(available.left(), available.right() - frame.width() + 1));
        const int y = qBound(available.top(), frame.top(), qMax(available.top(), available.bottom() - frame.height() + 1));
        if (QPoint(x, y) != frame.topLeft()) popup->move(popup->pos() + QPoint(x, y) - frame.topLeft());
    }
    PopupWindowShape::apply(popup, theme);
}

bool ComboPopupLayout::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == combo && event->type() == QEvent::Show) bindView();
#ifdef Q_OS_ANDROID
    // Android 弹出层只在展开时测量，避免 Resize/LayoutRequest 与系统窗口争用。
    if (watched == popup && event->type() == QEvent::Show) refresh();
    return QObject::eventFilter(watched, event);
#endif
    // Show 在原生窗口映射前送达，同步完成布局，避免下一轮事件才缩放造成闪动。
    if ((event->type() == QEvent::Show || (event->type() == QEvent::Resize && watched == popup))
        && (watched == popup || watched == view)) {
        refresh();
        return QObject::eventFilter(watched, event);
    }
    if (event->type() == QEvent::Resize
        || event->type() == QEvent::StyleChange || event->type() == QEvent::LayoutRequest)
        schedule();
    return QObject::eventFilter(watched, event);
}
