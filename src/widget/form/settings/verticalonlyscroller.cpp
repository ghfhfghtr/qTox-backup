/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2015-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "verticalonlyscroller.h"

#include <QResizeEvent>
#ifdef Q_OS_ANDROID
#include <QScroller>
#endif
#include <QScrollBar>
#include <QShowEvent>
#include <QLayout>
#include <QTabBar>
#include <QToolButton>
#include <QScopedValueRollback>
#include "src/widget/style.h"

namespace {
// 清零外层右留白后，内容会紧贴滚动条，这里补回等量留白，避免卡片/输入框贴边
constexpr int ContentPadding = 12;

class EqualSettingsTabBar final : public QTabBar
{
public:
    explicit EqualSettingsTabBar(QWidget* parent) : QTabBar(parent)
    {
        setExpanding(true);
        setUsesScrollButtons(true);
        setElideMode(Qt::ElideNone);
        // 兜底处理左右滚动按钮：若 Qt 原生 scrollTabs 未能滚动标签（如极窄窗口或样式干扰），
        // 自动切换相邻标签并触发 makeVisible，确保点击左右按钮始终有响应。
        for (auto* btn : findChildren<QToolButton*>(QString(), Qt::FindDirectChildrenOnly)) {
            btn->installEventFilter(this);
            connect(btn, &QToolButton::clicked, this, [this, btn]() {
                if (count() <= 1) return;
                if (tabRect(0).left() == beforeScrollX_) {
                    const bool goPrev = (btn->arrowType() == Qt::LeftArrow || btn->arrowType() == Qt::UpArrow);
                    const int delta = goPrev ? -1 : 1;
                    setCurrentIndex(qBound(0, currentIndex() + delta, count() - 1));
                }
            });
        }
    }
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() == QEvent::MouseButtonPress && qobject_cast<QToolButton*>(watched)) {
            beforeScrollX_ = count() > 0 ? tabRect(0).left() : 0;
        }
        return QTabBar::eventFilter(watched, event);
    }
    QSize tabSizeHint(int index) const override
    {
        QSize hint = QTabBar::tabSizeHint(index);
        for (int i = 0; i < count(); ++i)
            hint.setWidth(qMax(hint.width(), QTabBar::tabSizeHint(i).width()));
        const int minimum = minimumTabSizeHint(index).width();
        const int maxWidth = qMax(minimum, hint.width());
        if (count() > 0) hint.setWidth(qBound(minimum, width() / count(), maxWidth));
        return hint;
    }
    QSize minimumTabSizeHint(int index) const override
    {
        QSize hint = QTabBar::tabSizeHint(index);
        // 先收掉横向留白，文字和图标仍完整；达到此下限后才启用左右切换。
        const int icon = tabIcon(index).isNull() ? 0 : iconSize().width() + 6;
        hint.setWidth(fontMetrics().horizontalAdvance(tabText(index)) + icon
                      + qRound(12 * Style::uiScaleFactor()));
        return hint;
    }
protected:
    void resizeEvent(QResizeEvent* event) override
    {
        QTabBar::resizeEvent(event);
    }
private:
    int beforeScrollX_ = 0;
};
}

VerticalOnlyScroller::VerticalOnlyScroller(QWidget* parent)
    : QScrollArea(parent)
{
    setFrameShape(QFrame::NoFrame);
#ifdef Q_OS_ANDROID
    QScroller::grabGesture(viewport(), QScroller::TouchGesture);
#endif
    // 通常仅纵向滚动；大字号超过可用宽度时允许横向查看，不能裁掉控件。
    setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    // 为滚动条固定预留位置，切换长短页面时卡片边界不跳动。
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    setViewportMargins(0, 0, 0, 0);
    setContentsMargins(0, 0, 0, 0);

    // 滚动条要贴住页面右边缘。滚动条位于本控件矩形内侧，而本控件被父布局的
    // rightMargin 整体向内缩进（.ui 里多为 6/12），于是滚动条与右边缘之间
    // 始终留有空白。这里把父布局的右留白清零，滚动条即可贴边；
    // 内容留白改由内容布局自己承担，避免影响父布局其它方向的间距。
    if (auto* lay = qobject_cast<QLayout*>(parentWidget() ? parentWidget()->layout() : nullptr)) {
        const QMargins m = lay->contentsMargins();
        if (m.right() != 0) {
            lay->setContentsMargins(0, m.top(), 0, m.bottom());
        }
    }
}

void VerticalOnlyScroller::reserveContentRightPadding()
{
    if (auto* outer = parentWidget() ? parentWidget()->layout() : nullptr) {
        const auto margins = outer->contentsMargins();
        if (margins.left() || margins.right())
            outer->setContentsMargins(0, margins.top(), 0, margins.bottom());
    }
    if (auto* lay = qobject_cast<QLayout*>(widget() ? widget()->layout() : nullptr)) {
        const QMargins m = lay->contentsMargins();
        const int padding = qRound(ContentPadding * Style::uiScaleFactor());
        if (m.left() != padding || m.right() != padding)
            lay->setContentsMargins(padding, m.top(), padding, m.bottom());
    }
}

QRect VerticalOnlyScroller::contentColumn(QWidget* relativeTo)
{
    reserveContentRightPadding();
    if (!widget() || !widget()->layout()) return {};
    const auto margins = widget()->layout()->contentsMargins();
    const QPoint origin = viewport()->mapTo(relativeTo, QPoint());
    return QRect(origin.x() + margins.left(), origin.y(),
                 qMax(0, viewport()->width() - margins.left() - margins.right()), viewport()->height());
}

SettingsTabWidget::SettingsTabWidget(QWidget* parent) : QTabWidget(parent)
{
    setTabBar(new EqualSettingsTabBar(this));
    connect(this, &QTabWidget::currentChanged, this, [this] { alignTabs(); });
}

void SettingsTabWidget::alignTabs()
{
    // 手机已用分类选择器替换桌面标签，不能再对隐藏标签反复调整几何。
    if (!tabBar()->isVisible() || aligning || !currentWidget()) return;
    const QScopedValueRollback<bool> guard(aligning, true);
    auto* scroll = currentWidget()->findChild<VerticalOnlyScroller*>();
    if (!scroll) return;
    scroll->viewport()->installEventFilter(this);
    currentWidget()->installEventFilter(this);
    if (currentWidget()->layout()) currentWidget()->layout()->activate();
    const auto column = scroll->contentColumn(this);
    if (column.width() > 0) {
        const QRect geometry(column.left(), tabBar()->y(), column.width(), tabBar()->height());
        if (tabBar()->geometry() != geometry) tabBar()->setGeometry(geometry);
        tabBar()->raise();
    }
}

bool SettingsTabWidget::event(QEvent* event)
{
    const bool handled = QTabWidget::event(event);
    if (event->type() == QEvent::Resize || event->type() == QEvent::Show
        || event->type() == QEvent::LayoutRequest || event->type() == QEvent::StyleChange)
        alignTabs();
    return handled;
}

bool SettingsTabWidget::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::Resize || event->type() == QEvent::Show || event->type() == QEvent::LayoutRequest)
        alignTabs();
    return QTabWidget::eventFilter(watched, event);
}

void VerticalOnlyScroller::resizeEvent(QResizeEvent* event)
{
    QScrollArea::resizeEvent(event);
    reserveContentRightPadding();
    if (widget() != nullptr)
        widget()->setMaximumWidth(QWIDGETSIZE_MAX);
}

void VerticalOnlyScroller::showEvent(QShowEvent* event)
{
    QScrollArea::showEvent(event);
    reserveContentRightPadding();
    if (widget() != nullptr)
        widget()->setMaximumWidth(QWIDGETSIZE_MAX);
}
