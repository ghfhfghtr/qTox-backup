/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 *
 * 恢复窗口的回归测试：隐藏期间的几何不能污染用户摆放，最大化不能先变普通窗口，
 * 恢复完成后也不能再有延迟落位。此轮仅添加源码，等待用户命令后编译执行。
 */

#include "src/widget/windowgeometrycontroller.h"

#include <QApplication>
#include <QDialog>
#include <QScrollArea>
#include <QScrollBar>
#include <QVBoxLayout>
#include <QPaintEvent>
#include <QResizeEvent>
#include <QScreen>
#include <QTest>
#include <QWidget>
#include <QWindowStateChangeEvent>
#include <QtTest/qtestspontaneevent.h>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {
class RestoreWindow : public QWidget
{
public:
    bool watchPaint = false;
    bool paintedNormal = false;

protected:
    void paintEvent(QPaintEvent* event) override
    {
        if (watchPaint && !isMaximized()) {
            paintedNormal = true;
        }
        QWidget::paintEvent(event);
    }
};

const QRect savedGeometry(120, 140, 1030, 731);

void initialize(RestoreWindow& window, WindowGeometryController& controller)
{
    window.setMinimumSize(800, 500);
    window.setGeometry(savedGeometry);
    controller.onStartup(savedGeometry);
    window.show();
    controller.finishStartupGrace();
    controller.onUserGeometryChanged();
}
} // namespace

class TestWindowGeometryController : public QObject
{
    Q_OBJECT
private slots:
    void startup_layout_keeps_saved_width_and_height();
    void dialog_memory_survives_first_show_and_content_scaling();
    void user_resize_during_startup_replaces_memory();
    void startup_position_is_applied_before_show();
    void startup_drag_cancels_delayed_geometry_restore();
    void startup_resize_from_window_manager_cancels_delayed_restore();
    void startup_timeout_preserves_current_position();
    void shutdown_prevents_restoring_a_destroyed_native_window();
    void deleting_target_stops_pending_restore();
    void tray_restore_uses_saved_geometry();
    void restore_repairs_collapsed_client_size();
    void shared_position_rules_keep_screen_origin();
    void taskbar_restore_keeps_size_and_position();
    void maximized_tray_restore_stays_maximized();
    void restore_does_not_schedule_a_second_move();
    void activation_does_not_start_restore();
    void early_minimize_preserves_startup_geometry();
    void offscreen_coordinates_do_not_replace_user_geometry();
    void repeated_minimize_hide_restore_keeps_geometry();
    void native_hide_freezes_geometry_before_qt_hide();
};

void TestWindowGeometryController::shutdown_prevents_restoring_a_destroyed_native_window()
{
    class DestroyableWindow final : public RestoreWindow {
    public:
        void releaseNativeWindow() { destroy(); }
    };
    DestroyableWindow window;
    WindowGeometryController controller(&window);
    initialize(window, controller);
    const QRect remembered = controller.userGeometry();
    window.hide();
    controller.shutdown();
    controller.shutdown(); // 清理入口允许重复调用。
    window.releaseNativeWindow();
    const WId destroyedHandle = window.internalWinId();
    window.resize(800, 500);
    controller.restoreAndActivate();
    controller.onShow();
    controller.finishStartupGrace();
    WindowGeometryController::traceGeometry(&window, QStringLiteral("销毁后不得创建窗口"));
#ifdef Q_OS_WIN
    MSG message{};
    WINDOWPOS position{};
    message.message = WM_WINDOWPOSCHANGING;
    message.lParam = reinterpret_cast<LPARAM>(&position);
    controller.handleNativeEvent(&message);
#endif
    QCoreApplication::processEvents();
    QVERIFY(controller.isShuttingDown());
    QVERIFY(!controller.canPersistGeometry());
    QVERIFY(!window.isVisible());
    QCOMPARE(window.internalWinId(), destroyedHandle);
    QCOMPARE(controller.userGeometry(), remembered);
}

void TestWindowGeometryController::deleting_target_stops_pending_restore()
{
    auto* window = new RestoreWindow;
    WindowGeometryController controller(window);
    initialize(*window, controller);
    window->hide();
    controller.restoreAndActivate();
    delete window;
    QCoreApplication::processEvents();
    QVERIFY(controller.isShuttingDown());
    QVERIFY(!controller.canPersistGeometry());
    controller.restoreAndActivate();
    controller.onShow();
    QCOMPARE(controller.userRectFromWindow(), QRect());
}

void TestWindowGeometryController::startup_layout_keeps_saved_width_and_height()
{
    RestoreWindow window;
    WindowGeometryController controller(&window);
    window.setMinimumSize(775, 500);
    window.resize(savedGeometry.size());
    controller.onStartup(savedGeometry);
    window.show();
    window.resize(800, 540);
    controller.onUserGeometryChanged();
    controller.finishStartupGrace();
    QCOMPARE(window.size(), savedGeometry.size());
    QCOMPARE(controller.userGeometry(), savedGeometry);
    window.hide();
    window.resize(775, 500);
    controller.onUserGeometryChanged();
    QCOMPARE(controller.userGeometry(), savedGeometry);
}

void TestWindowGeometryController::user_resize_during_startup_replaces_memory()
{
    RestoreWindow window;
    WindowGeometryController controller(&window);
    window.setMinimumSize(775, 500);
    controller.onStartup(savedGeometry);
    window.show();
    controller.onUserResizeBegin();
    window.resize(820, 500);
    controller.onUserResizeEnd();
    const QRect chosen = controller.userRectFromWindow();
    controller.finishStartupGrace();
    QCOMPARE(window.size(), QSize(820, 500));
    QCOMPARE(controller.userGeometry(), chosen);
}

void TestWindowGeometryController::startup_position_is_applied_before_show()
{
    RestoreWindow window;
    WindowGeometryController controller(&window);
    controller.onStartup(savedGeometry);
    QVERIFY(!window.isVisible());
    QCOMPARE(controller.userRectFromWindow(), savedGeometry);
}

void TestWindowGeometryController::startup_drag_cancels_delayed_geometry_restore()
{
    RestoreWindow window;
    WindowGeometryController controller(&window);
    controller.onStartup(savedGeometry);
    window.show();
    // 不调用 Windows 原生拖动入口：验证两个平台都能由窗口移动事件接管。
    window.move(180, 190);
    const QRect chosen = controller.userRectFromWindow();
    QCOMPARE(controller.state(), WindowGeomState::Idle);
    QCOMPARE(controller.userGeometry(), chosen);
    controller.finishStartupGrace(); // 模拟预构建完成后的旧延迟回调。
    controller.restoreAndActivate();
    QCoreApplication::processEvents();
    QCOMPARE(controller.userRectFromWindow(), chosen);
    QCOMPARE(controller.userGeometry(), chosen);
    window.hide();
    controller.restoreAndActivate();
    QTRY_COMPARE(controller.state(), WindowGeomState::Idle);
    QCOMPARE(controller.userRectFromWindow(), chosen);
}

void TestWindowGeometryController::startup_resize_from_window_manager_cancels_delayed_restore()
{
    RestoreWindow window;
    WindowGeometryController controller(&window);
    controller.onStartup(savedGeometry);
    window.show();
    const QSize previous = window.size();
    window.resize(880, 620);
    QResizeEvent resized(window.size(), previous);
    // QTest 的原生事件入口设置 spontaneous，模拟窗口管理器发来的缩放。
    QSpontaneKeyEvent::setSpontaneous(&resized);
    qApp->notify(&window, &resized);
    const QRect chosen = controller.userRectFromWindow();
    QCOMPARE(controller.state(), WindowGeomState::Idle);
    controller.finishStartupGrace();
    QCOMPARE(controller.userRectFromWindow(), chosen);
    QCOMPARE(controller.userGeometry(), chosen);
}

void TestWindowGeometryController::startup_timeout_preserves_current_position()
{
    RestoreWindow window;
    WindowGeometryController controller(&window);
    controller.onStartup(savedGeometry);
    window.show();
    // 隔离“到期动作”本身：模拟窗口管理器独立修正了边框位置。
    window.removeEventFilter(&controller);
    window.move(160, 170);
    const QPoint chosen = window.pos();
    controller.finishStartupGrace();
    QCOMPARE(window.pos(), chosen);
    QCOMPARE(controller.userGeometry().topLeft(), chosen);
}

void TestWindowGeometryController::restore_repairs_collapsed_client_size()
{
    RestoreWindow window;
    WindowGeometryController controller(&window);
    initialize(window, controller);
    const QRect before = controller.userRectFromWindow();
    for (int i = 0; i < 3; ++i) {
        window.showMinimized();
        window.hide();
        window.resize(before.width(), 500);
        controller.restoreAndActivate();
        // 模拟同轮系统还原/布局事件再次把客户区压到最小高度。
        window.resize(before.width(), 500);
        controller.onUserGeometryChanged();
        QCOMPARE(controller.userGeometry(), before);
        QTRY_COMPARE(controller.state(), WindowGeomState::Idle);
        QCOMPARE(window.size(), before.size());
        QCOMPARE(controller.userGeometry(), before);
    }
}

void TestWindowGeometryController::shared_position_rules_keep_screen_origin()
{
    RestoreWindow window;
    const QRect available = QGuiApplication::primaryScreen()->availableGeometry();
    const QRect desired(available.topLeft(), QSize(400, 300));
    QCOMPARE(WindowGeometryController::reachableGeometryFor(&window, desired), desired);
    const QRect offscreen(-32000, -32000, 400, 300);
    const QRect recovered = WindowGeometryController::reachableGeometryFor(&window, offscreen);
    QVERIFY(WindowGeometryController::isReachableGeometry(&window, recovered));
    QCOMPARE(recovered.size(), offscreen.size());
}

void TestWindowGeometryController::tray_restore_uses_saved_geometry()
{
    RestoreWindow window;
    WindowGeometryController controller(&window);
    initialize(window, controller);
    const QRect before = controller.userRectFromWindow();
    window.hide();
    QVERIFY(!controller.canPersistGeometry());
    window.setGeometry(0, 0, 800, 500);
    controller.onUserGeometryChanged();
    QCOMPARE(controller.userGeometry(), before);
    controller.restoreAndActivate();
    QTRY_COMPARE(controller.state(), WindowGeomState::Idle);
    QCOMPARE(controller.userRectFromWindow(), before);
    QCOMPARE(window.minimumSize(), QSize(800, 500));
}

void TestWindowGeometryController::taskbar_restore_keeps_size_and_position()
{
    RestoreWindow window;
    WindowGeometryController controller(&window);
    initialize(window, controller);
    const QRect before = controller.userRectFromWindow();
    for (int i = 0; i < 3; ++i) {
        window.showMinimized();
        QTRY_VERIFY(window.isMinimized());
        QVERIFY(!controller.canPersistGeometry());
        // 直接从系统路径还原，不经过托盘 restoreAndActivate。
        window.showNormal();
        QTRY_COMPARE(controller.state(), WindowGeomState::Idle);
        QCOMPARE(controller.userRectFromWindow(), before);
        QCOMPARE(window.minimumSize(), QSize(800, 500));
    }
}

void TestWindowGeometryController::maximized_tray_restore_stays_maximized()
{
    RestoreWindow window;
    WindowGeometryController controller(&window);
    initialize(window, controller);
    const QRect normal = controller.userGeometry();
    window.showMaximized();
    QTRY_VERIFY(window.isMaximized());
    window.hide();
    window.watchPaint = true;
    controller.restoreAndActivate();
    QTRY_COMPARE(controller.state(), WindowGeomState::Idle);
    QVERIFY(window.isMaximized());
    QVERIFY(!window.paintedNormal);
    QCOMPARE(controller.userGeometry(), normal);
}

void TestWindowGeometryController::restore_does_not_schedule_a_second_move()
{
    RestoreWindow window;
    WindowGeometryController controller(&window);
    initialize(window, controller);
    window.hide();
    controller.restoreAndActivate();
    QTRY_COMPARE(controller.state(), WindowGeomState::Idle);
    // 用户恢复后立即调整大小，旧的半秒收尾不能把用户的新摆放再拉回去。
    window.resize(1110, 780);
    controller.onUserGeometryChanged();
    const QRect moved = controller.userRectFromWindow();
    QTest::qWait(650);
    QCOMPARE(controller.userRectFromWindow(), moved);
    QCOMPARE(controller.userGeometry(), moved);
}

void TestWindowGeometryController::activation_does_not_start_restore()
{
    RestoreWindow window;
    WindowGeometryController controller(&window);
    initialize(window, controller);
    const QRect before = controller.userRectFromWindow();
    QWindowStateChangeEvent activation(window.windowState());
    QApplication::sendEvent(&window, &activation);
    QCOMPARE(controller.state(), WindowGeomState::Idle);
    QCOMPARE(controller.userRectFromWindow(), before);
}

void TestWindowGeometryController::early_minimize_preserves_startup_geometry()
{
    RestoreWindow window;
    WindowGeometryController controller(&window);
    window.setMinimumSize(800, 500);
    window.setGeometry(savedGeometry);
    controller.onStartup(savedGeometry);
    window.show();
    window.showMinimized();
    controller.restoreAndActivate();
    QTRY_COMPARE(controller.state(), WindowGeomState::Idle);
    QCOMPARE(controller.userRectFromWindow(), savedGeometry);
}

void TestWindowGeometryController::offscreen_coordinates_do_not_replace_user_geometry()
{
    RestoreWindow window;
    WindowGeometryController controller(&window);
    initialize(window, controller);
    const auto before = controller.userRectFromWindow();
    // Qt 状态尚未同步时也不能把 Windows 临时位置写入正常摆放。
    window.move(-32000, -32000);
    controller.onUserGeometryChanged();
    QVERIFY(!controller.canPersistGeometry());
    QCOMPARE(controller.userGeometry(), before);
    controller.restoreAndActivate();
    QTRY_COMPARE(controller.state(), WindowGeomState::Idle);
    QCOMPARE(controller.userRectFromWindow(), before);
}

void TestWindowGeometryController::repeated_minimize_hide_restore_keeps_geometry()
{
    RestoreWindow window;
    WindowGeometryController controller(&window);
    initialize(window, controller);
    const auto before = controller.userRectFromWindow();
    for (int i = 0; i < 8; ++i) {
        window.showMinimized();
        window.hide();
        QVERIFY(controller.isSettling());
        controller.onUserGeometryChanged();
        QCOMPARE(controller.userGeometry(), before);
        controller.restoreAndActivate();
        QTRY_COMPARE(controller.state(), WindowGeomState::Idle);
        QCOMPARE(controller.userRectFromWindow(), before);
        controller.onUserGeometryChanged();
        QCOMPARE(controller.userGeometry(), before);
    }
}


void TestWindowGeometryController::native_hide_freezes_geometry_before_qt_hide()
{
#ifdef Q_OS_WIN
    RestoreWindow window;
    WindowGeometryController controller(&window);
    initialize(window, controller);
    const auto before = controller.userRectFromWindow();
    WINDOWPOS position{};
    position.flags = SWP_HIDEWINDOW;
    MSG message{};
    message.message = WM_WINDOWPOSCHANGING;
    message.lParam = reinterpret_cast<LPARAM>(&position);
    controller.handleNativeEvent(&message);
    QCOMPARE(controller.state(), WindowGeomState::Suspended);
    QVERIFY(!controller.canPersistGeometry());
    window.move(0, 0);
    controller.onUserGeometryChanged();
    QCOMPARE(controller.userGeometry(), before);
    window.hide();
    controller.restoreAndActivate();
    QTRY_COMPARE(controller.state(), WindowGeomState::Idle);
    QCOMPARE(controller.userRectFromWindow(), before);
#else
    QSKIP("原生隐藏通知仅用于 Windows");
#endif
}

void TestWindowGeometryController::dialog_memory_survives_first_show_and_content_scaling()
{
    QDialog dialog;
    dialog.setMinimumSize(280, 220);
    auto* layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSizeConstraint(QLayout::SetNoConstraint);
    auto* scroll = new QScrollArea(&dialog);
    scroll->setWidgetResizable(true);
    scroll->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    auto* content = new QWidget;
    content->setMinimumSize(1200, 900);
    scroll->setWidget(content);
    layout->addWidget(scroll);
    // 记忆大小恰好等于构造时的数值，也必须阻止首显按内容自动收缩。
    const QSize remembered = dialog.size();
    WindowGeometryController::applyWindowGeometry(&dialog, QRect(QPoint(20, 20), remembered));
    QCOMPARE(dialog.size(), remembered);
    dialog.show();
    QTest::qWait(10);
    QCOMPARE(dialog.size(), remembered);
    QVERIFY(scroll->horizontalScrollBar()->maximum() > 0);
    QVERIFY(scroll->verticalScrollBar()->maximum() > 0);
    // 模拟用户自行调整窗口后关闭，再次打开按记忆恢复。
    dialog.resize(700, 450);
    const QRect userGeometry(dialog.pos(), dialog.size());
    dialog.hide();
    dialog.resize(300, 220);
    WindowGeometryController::applyWindowGeometry(&dialog, userGeometry);
    dialog.show();
    QTest::qWait(10);
    QCOMPARE(dialog.size(), userGeometry.size());
    // 缩放内部元素只扩展滚动范围，不覆盖窗口尺寸。
    content->setMinimumSize(1800, 1350);
    QTest::qWait(10);
    QCOMPARE(dialog.size(), userGeometry.size());
    QVERIFY(scroll->horizontalScrollBar()->maximum() > 0);
    QVERIFY(scroll->verticalScrollBar()->maximum() > 0);
}

QTEST_MAIN(TestWindowGeometryController)
#include "windowgeometrycontroller_test.moc"
