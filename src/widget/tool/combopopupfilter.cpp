/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "combopopupfilter.h"
#ifdef Q_OS_ANDROID
#include "src/widget/mobile/mobilecombopopup.h"
#include <QTimer>
#endif

#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QEvent>
#include <QPointer>
#include <QScreen>
#include <QWidget>

ComboPopupDownFilter::ComboPopupDownFilter(QObject* parent) : QObject(parent)
{
    // 原生展开动画会暂时替换弹窗表面，与自绘圆角和最终布局互相争用。
    QApplication::setEffectEnabled(Qt::UI_AnimateCombo, false);
}

QComboBox* ComboPopupDownFilter::popupOwner(QWidget* popup)
{
    if (popup == nullptr || !popup->isWindow() || popup->windowType() != Qt::Popup) {
        return nullptr;
    }
    auto* combo = qobject_cast<QComboBox*>(popup->parentWidget());
    // 必须是这个下拉框的实际弹窗，不能凭“包含列表”或共享数据模型来猜。
    return combo != nullptr && combo->view()->window() == popup ? combo : nullptr;
}


bool ComboPopupDownFilter::eventFilter(QObject* object, QEvent* event)
{
#ifdef Q_OS_ANDROID
    if(event->type()==QEvent::MouseButtonPress && MobileComboPopup::handlePress(qobject_cast<QWidget*>(object),static_cast<QMouseEvent*>(event))) return true;
#endif
    if (event->type() != QEvent::Show) return false;
    auto* window = qobject_cast<QWidget*>(object);
    auto* owner = popupOwner(window);
    if (owner == nullptr) return false;
#ifdef Q_OS_ANDROID
    // 键盘或辅助功能直接调用 showPopup 时也转到同一页内浮层。
    const QPointer<QComboBox> alive(owner);
    QTimer::singleShot(0,owner,[alive]{if(alive){alive->hidePopup();MobileComboPopup::open(alive);}});
    return false;
#endif
    // 已由共用布局组件管理的弹窗不能再被另一套尺寸规则覆盖。
    if (owner->findChild<QObject*>(QStringLiteral("comboPopupLayout"), Qt::FindDirectChildrenOnly))
        return false;

    const QPointer<QWidget> popup(window);
    const QPointer<QComboBox> combo(owner);
    [popup, combo] {
        // 在显示事件内完成定位，避免弹出后下一帧再移动或缩放。
        if (!popup || !combo || popupOwner(popup.data()) != combo.data()) return;
        for (auto* child : popup->children()) {
            if (QByteArray(child->metaObject()->className()) == QByteArrayLiteral("QComboBoxPrivateScroller")) {
                if (auto* scroller = qobject_cast<QWidget*>(child)) {
                    scroller->setFixedHeight(0);
                    scroller->hide();
                }
            }
        }
#ifdef Q_OS_WIN
        auto* view = combo->view();
        const int rows = view->model() ? qMin(view->model()->rowCount(), 15) : 0;
        const int rowHeight = qMax(1, view->sizeHintForRow(0) > 0 ? view->sizeHintForRow(0) : 24);
        const auto* screen = combo->screen();
        if (screen == nullptr) return;
        const QRect available = screen->availableGeometry();
        const QSize size(qMin(combo->width(), available.width()),
                         qMin(qMax(1, rows) * rowHeight + 6, available.height()));
        const QPoint below = combo->mapToGlobal(QPoint(0, combo->height()));
        QPoint position = below;
        if (position.y() + size.height() > available.bottom() + 1) {
            position.setY(combo->mapToGlobal(QPoint()).y() - size.height());
        }
        position.setX(qBound(available.left(), position.x(), available.right() - size.width() + 1));
        position.setY(qBound(available.top(), position.y(), available.bottom() - size.height() + 1));
        // 统一使用 Qt 逻辑坐标，避免混用 Win32 物理像素及主屏尺寸。
        popup->setGeometry(QRect(position, size));
#endif
    }();
    return false;
}
