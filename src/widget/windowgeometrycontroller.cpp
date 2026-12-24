#include "windowgeometrycontroller.h"


#include <QDebug>
#include <QCoreApplication>
#include <QScopedValueRollback>
#include <QEvent>
#include <QGuiApplication>
#include <QScreen>
#include <QTimer>
#include <QWidget>
#include <QResizeEvent>
#include <QMoveEvent>
#include <QWindow>
#include <QWindowStateChangeEvent>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {
// 几何诊断会在每次原生移动消息中读取窗口状态并格式化大量文本。它仅用于
// 定位窗口恢复问题，正常运行（尤其是 32 位设备）绝不能让它进入热路径。
bool geometryDiagnosticsEnabled()
{
    static const bool enabled = qEnvironmentVariableIntValue("QTOX_GEOMETRY_DIAGNOSTICS") > 0;
    return enabled;
}

#ifdef Q_OS_WIN
// 只读已有原生句柄；winId() 会尝试创建窗口，绝不能用于销毁回调中的查询。
HWND existingWindowHandle(const QWidget* window)
{
    if (window == nullptr || !window->testAttribute(Qt::WA_WState_Created)) return nullptr;
    const HWND handle = reinterpret_cast<HWND>(window->internalWinId());
    return handle != nullptr && ::IsWindow(handle) ? handle : nullptr;
}
#endif
// 诊断只观察事件，不改变窗口几何；两类窗口共用同一记录入口。
class GeometryDiagnosticObserver final : public QObject
{
public:
    explicit GeometryDiagnosticObserver(QWidget* window) : QObject(window) {}
protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        auto* window = static_cast<QWidget*>(watched);
        if (window->property("geometryDiagnosticsStopped").toBool()) return false;
        QString detail;
        switch (event->type()) {
        case QEvent::Move: {
            const auto* move = static_cast<QMoveEvent*>(event);
            detail = QStringLiteral("移动 旧=%1,%2 新=%3,%4")
                .arg(move->oldPos().x()).arg(move->oldPos().y()).arg(move->pos().x()).arg(move->pos().y());
            break;
        }
        case QEvent::Resize: {
            const auto* resize = static_cast<QResizeEvent*>(event);
            detail = QStringLiteral("缩放 旧=%1x%2 新=%3x%4")
                .arg(resize->oldSize().width()).arg(resize->oldSize().height())
                .arg(resize->size().width()).arg(resize->size().height());
            break;
        }
        case QEvent::Show: detail = QStringLiteral("显示事件"); break;
        case QEvent::Hide: detail = QStringLiteral("隐藏事件"); break;
        case QEvent::WindowStateChange:
            detail = QStringLiteral("状态变化 旧=%1").arg(int(static_cast<QWindowStateChangeEvent*>(event)->oldState()));
            break;
        case QEvent::Paint: {
            const int paints = window->property("geometryDiagnosticPaints").toInt();
            if (paints >= 4) return false;
            window->setProperty("geometryDiagnosticPaints", paints + 1);
            detail = QStringLiteral("初始绘制%1").arg(paints + 1);
            break;
        }
        default: return false;
        }
        WindowGeometryController::traceGeometry(window,
            detail + QStringLiteral(" 系统事件=%1").arg(event->spontaneous()));
        if (event->type() == QEvent::Show || event->type() == QEvent::WindowStateChange) {
            QTimer::singleShot(0, window, [window, detail] {
                WindowGeometryController::traceGeometry(window, detail + QStringLiteral(" 下一事件轮"));
            });
        }
        return false;
    }
};
}

void WindowGeometryController::installDiagnostics(QWidget* window)
{
    if (!geometryDiagnosticsEnabled() || window == nullptr
        || window->property("geometryDiagnosticsInstalled").toBool()) return;
    window->setProperty("geometryDiagnosticsInstalled", true);
    window->installEventFilter(new GeometryDiagnosticObserver(window));
    if (QCoreApplication::instance() != nullptr) {
        connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, window,
                [window] { stopDiagnostics(window); });
    }
    traceGeometry(window, QStringLiteral("诊断开始"));
}

void WindowGeometryController::stopDiagnostics(QWidget* window)
{
    if (window != nullptr) window->setProperty("geometryDiagnosticsStopped", true);
}

void WindowGeometryController::traceGeometry(QWidget* window, const QString& stage)
{
    if (!geometryDiagnosticsEnabled() || window == nullptr || QCoreApplication::closingDown()
        || window->property("geometryDiagnosticsStopped").toBool()) return;
    // 原生事件可能重入，诊断不能再次进入窗口查询链。
    static thread_local bool tracing = false;
    if (tracing) return;
    QScopedValueRollback<bool> guard(tracing, true);
    // 限定每个窗口的记录量，避免拖动窗口时产生巨量日志。
    const int count = window->property("geometryDiagnosticCount").toInt();
    if (count >= 1000) return;
    window->setProperty("geometryDiagnosticCount", count + 1);
    QString native;
#ifdef Q_OS_WIN
    if (const HWND handle = existingWindowHandle(window)) {
        RECT rect{};
        WINDOWPLACEMENT placement{};
        placement.length = sizeof(placement);
        if (::GetWindowRect(handle, &rect) && ::GetWindowPlacement(handle, &placement)) {
            const RECT& normal = placement.rcNormalPosition;
            native = QStringLiteral(" 原生框=%1,%2,%3,%4 正常摆放=%5,%6,%7,%8 显示命令=%9 原生最小化=%10")
                .arg(rect.left).arg(rect.top).arg(rect.right).arg(rect.bottom)
                .arg(normal.left).arg(normal.top).arg(normal.right).arg(normal.bottom)
                .arg(placement.showCmd).arg(::IsIconic(handle));
        }
    }
#endif
    const auto* screen = window->screen();
    qInfo().noquote() << "[WindowGeometryDiag]" << count + 1 << window->metaObject()->className()
        << stage << "位置=" << window->pos() << "尺寸=" << window->size()
        << "客户区=" << window->geometry() << "边框=" << window->frameGeometry()
        << "正常区域=" << window->normalGeometry() << "最小=" << window->minimumSize()
        << "最大=" << window->maximumSize() << "建议=" << window->sizeHint()
        << "可见=" << window->isVisible() << "状态=" << int(window->windowState())
        << "屏幕=" << (screen ? screen->name() : QString())
        << "可用区=" << (screen ? screen->availableGeometry() : QRect())
        << "缩放=" << window->devicePixelRatioF() << native;
}

WindowGeometryController::WindowGeometryController(QWidget* target, QObject* parent)
    : QObject(parent)
    , target_(target)
{
    restoreTimer_ = new QTimer(this);
    restoreTimer_->setSingleShot(true);
    // 只合并本轮状态事件，不延迟半秒再移动已显示的窗口。
    restoreTimer_->setInterval(0);
    connect(restoreTimer_, &QTimer::timeout, this, &WindowGeometryController::completeRestore);
    if (QCoreApplication::instance() != nullptr) {
        connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit,
                this, &WindowGeometryController::shutdown);
    }
    graceTimer_ = new QTimer(this);
    graceTimer_->setSingleShot(true);
    connect(graceTimer_, &QTimer::timeout, this, &WindowGeometryController::finishStartupGrace);
    if (target_ != nullptr) {
        target_->installEventFilter(this);
        installDiagnostics(target_);
        connect(target_, &QObject::destroyed, this, [this] {
            target_ = nullptr;
            shutdown();
        });
    }
}

WindowGeometryController::~WindowGeometryController()
{
    shutdown();
}

void WindowGeometryController::shutdown()
{
    if (stopping_) return;
    stopping_ = true;
    restoreTimer_->stop();
    graceTimer_->stop();
    restoreTarget_ = {};
    if (target_ != nullptr) {
        stopDiagnostics(target_);
        target_->removeEventFilter(this);
    }
}


void WindowGeometryController::setState(WindowGeomState state)
{
    if (state_ != state) {
        traceGeometry(target_, QStringLiteral("控制器状态 %1->%2 记忆=%3,%4,%5x%6 目标=%7,%8,%9x%10")
            .arg(int(state_)).arg(int(state)).arg(userGeometry_.x()).arg(userGeometry_.y())
            .arg(userGeometry_.width()).arg(userGeometry_.height()).arg(restoreTarget_.x()).arg(restoreTarget_.y())
            .arg(restoreTarget_.width()).arg(restoreTarget_.height()));
        state_ = state;
        qDebug() << "[WindowGeometry] state=" << static_cast<int>(state);
    }
}

QRect WindowGeometryController::userRectFromWindow() const
{
    // 与设置落盘使用同一基准，不能混入 Win32 边框尺寸和物理像素。
    return target_ != nullptr
               ? QRect(target_->x(), target_->y(), target_->width(), target_->height()) : QRect();
}

bool WindowGeometryController::canPersistGeometry() const
{
    return !stopping_ && !applyingGeometry_ && target_ != nullptr && target_->isVisible() && !target_->isMinimized()
           && !isNativeMinimized() && isReachable(userRectFromWindow())
           && (state_ == WindowGeomState::Idle || state_ == WindowGeomState::UserResizing);
}

bool WindowGeometryController::isNativeMinimized() const
{
#ifdef Q_OS_WIN
    if (target_ != nullptr && target_->testAttribute(Qt::WA_WState_Created)) {
        return ::IsIconic(existingWindowHandle(target_));
    }
#endif
    return false;
}

bool WindowGeometryController::isReachable(const QRect& geometry) const
{
    return isReachableGeometry(target_, geometry);
}

bool WindowGeometryController::isReachableGeometry(const QWidget* target, const QRect& geometry)
{
    if (!geometry.isValid()) return false;
    if (target != nullptr && !target->isWindow()) return true;
    // 检查标题栏而非整个窗口；允许副屏负坐标和部分越界，不接受最小化临时坐标。
    const QRect caption(geometry.topLeft(), QSize(geometry.width(), qMin(32, geometry.height())));
    for (const auto* screen : QGuiApplication::screens()) {
        const auto visible = caption.intersected(screen->availableGeometry());
        if (visible.width() >= qMin(80, caption.width())
            && visible.height() >= qMin(16, caption.height())) return true;
    }
    return false;
}

QRect WindowGeometryController::reachableGeometry(const QRect& geometry) const
{
    return reachableGeometryFor(target_, geometry);
}

QRect WindowGeometryController::reachableGeometryFor(const QWidget* target, const QRect& geometry)
{
    if (isReachableGeometry(target, geometry) || target == nullptr) return geometry;
    const auto* screen = target->screen() != nullptr ? target->screen() : QGuiApplication::primaryScreen();
    if (screen == nullptr) return geometry;
    const auto available = screen->availableGeometry();
    const QSize size = (geometry.isValid() ? geometry.size() : target->size()).expandedTo(target->minimumSize());
    QRect result(geometry.topLeft(), size);
    result.moveLeft(qBound(available.left(), result.left(),
                          available.right() - qMin(result.width(), available.width()) + 1));
    result.moveTop(qBound(available.top(), result.top(),
                         available.bottom() - qMin(result.height(), available.height()) + 1));
    return result;
}

void WindowGeometryController::applyUserGeometry(const QRect& geometry)
{
    if (stopping_) return;
    if (target_ == nullptr || !geometry.isValid()) {
        return;
    }
    const QScopedValueRollback<bool> applying(applyingGeometry_, true);
    applyWindowGeometry(target_, geometry);
}

void WindowGeometryController::applyWindowGeometry(QWidget* target, const QRect& geometry)
{
    if (!target || !geometry.isValid()) return;
    // 与保存的 pos()/size() 一致，先恢复客户区大小，再设置窗口位置。
    // 数值相同时也明确标记隐藏窗口已设置尺寸，阻止 QDialog 首显自动 adjustSize。
    if (!target->isVisible() || target->size() != geometry.size()) target->resize(geometry.size());
    // 隐藏时也调用 move，明确告知 Qt 这是窗框位置，避免首显偏移。
    if (!target->isVisible() || target->pos() != geometry.topLeft()) target->move(geometry.topLeft());
}

void WindowGeometryController::onStartup(const QRect& savedGeometry)
{
    if (stopping_) return;
    traceGeometry(target_, QStringLiteral("onStartup 入口"));
    userGeometry_ = reachableGeometry(savedGeometry);
    restoreTarget_ = {};
    restoreMaximized_ = target_ != nullptr && target_->isMaximized();
    setState(WindowGeomState::StartupGrace);
    startupShown_ = false;
    // 保存的位置只在首次显示前设置，不能等窗口可交互后再追回旧位置。
    if (target_ != nullptr && !target_->isVisible()
        && !target_->isMaximized() && !target_->isFullScreen()) {
        applyUserGeometry(userGeometry_);
    }
    graceTimer_->start(kStartupGraceMs + 2000);
}

void WindowGeometryController::rememberNativePlacement()
{
    if (stopping_) return;
#ifdef Q_OS_WIN
    if (target_ == nullptr || !target_->isVisible() || target_->isMinimized() || isNativeMinimized()
        || target_->isMaximized() || target_->isFullScreen()) {
        return;
    }
    WINDOWPLACEMENT placement{};
    placement.length = sizeof(placement);
    const HWND handle = existingWindowHandle(target_);
    if (::GetWindowPlacement(handle, &placement)) {
        const RECT& rect = placement.rcNormalPosition;
        const QRect normal(rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top);
        if (normal.isValid()) {
            nativeNormalGeometry_ = normal;
        }
    }
#endif
}

void WindowGeometryController::restoreNativePlacement()
{
    if (stopping_) return;
#ifdef Q_OS_WIN
    // 只在 Windows 尚未还原时预置其正常摆放，显示后绝不再次写系统几何。
    // rcNormalPosition 使用 Win32 工作区坐标：必须从同一接口原样取回，
    // 不能使用 GetWindowRect 的屏幕坐标，也不能使用 Qt 的逻辑坐标。
    if (target_ == nullptr || !target_->isMinimized() || !nativeNormalGeometry_.isValid()) {
        return;
    }
    WINDOWPLACEMENT placement{};
    placement.length = sizeof(placement);
    const HWND handle = existingWindowHandle(target_);
    if (::GetWindowPlacement(handle, &placement)) {
        placement.rcNormalPosition = {
            nativeNormalGeometry_.x(), nativeNormalGeometry_.y(),
            nativeNormalGeometry_.x() + nativeNormalGeometry_.width(),
            nativeNormalGeometry_.y() + nativeNormalGeometry_.height()};
        // 保留 showCmd 和 flags，准备阶段不能提前显示或取消最小化。
        ::SetWindowPlacement(handle, &placement);
    }
#endif
}

void WindowGeometryController::onUserGeometryChanged()
{
    if (!canPersistGeometry() || target_->isMaximized() || target_->isFullScreen()) {
        return;
    }
    const QRect rect = userRectFromWindow();
    if (rect.isValid()) {
        userGeometry_ = rect;
        rememberNativePlacement();
    }
}

void WindowGeometryController::suspend(Qt::WindowStates previousState, bool minimizing)
{
    if (stopping_) return;
    if (target_ == nullptr) {
        return;
    }
    if (state_ == WindowGeomState::Suspended) {
        restoreFromMinimized_ = restoreFromMinimized_ || minimizing || target_->isMinimized() || isNativeMinimized();
        return;
    }
    // 原生最小化命令到达时窗口仍正常；Qt 补发状态事件不得再拍一次快照。
    onUserGeometryChanged();
    if (state_ != WindowGeomState::Restoring) {
        restoreMaximized_ = previousState.testFlag(Qt::WindowMaximized);
        restoreTarget_ = userGeometry_;
        restoreFromMinimized_ = minimizing || target_->isMinimized() || isNativeMinimized();
    }
    restoreTimer_->stop();
    graceTimer_->stop();
    setState(WindowGeomState::Suspended);
    qInfo() << "[WindowGeometry] suspend saved=" << restoreTarget_
            << "minimized=" << restoreFromMinimized_ << "maximized=" << restoreMaximized_;
}

void WindowGeometryController::prepareRestore()
{
    if (stopping_) return;
    if (target_ == nullptr || state_ == WindowGeomState::Restoring) {
        return;
    }
    restoreFromMinimized_ = restoreFromMinimized_ || target_->isMinimized() || isNativeMinimized();
    if (!restoreTarget_.isValid()) {
        restoreTarget_ = userGeometry_;
    }
    restoreTarget_ = reachableGeometry(restoreTarget_);
    // 恢复前关闭几何采样，避免中间状态覆盖用户位置。
    setState(WindowGeomState::Restoring);
    graceTimer_->stop();
    restoreNativePlacement();
}

void WindowGeometryController::restoreAndActivate()
{
    restore(true);
}

void WindowGeometryController::restoreForNotification()
{
    restore(false);
}

void WindowGeometryController::showForNotification(QWidget* window)
{
    if (!window || (window->isVisible() && !window->isMinimized())) return;
    showWindow(window, false, window->isMaximized());
}

void WindowGeometryController::showWindow(QWidget* window, bool activate, bool maximized)
{
    if (!window) return;
    // 此属性只影响自动显示；用户点击托盘或窗口时仍可显式激活。
    window->setAttribute(Qt::WA_ShowWithoutActivating, !activate);
    if (window->isFullScreen()) window->show();
    else if (maximized) window->showMaximized();
    else window->showNormal();
    if (activate) {
        window->raise();
        window->activateWindow();
    }
}

void WindowGeometryController::restore(bool activate)
{
    if (stopping_) return;
    if (target_ == nullptr) {
        return;
    }
    if (target_->isVisible() && !target_->isMinimized() && !isNativeMinimized()
        && isReachable(userRectFromWindow())) {
        if (activate) {
            traceGeometry(target_, QStringLiteral("用户激活已显示窗口"));
            target_->setAttribute(Qt::WA_ShowWithoutActivating, false);
            target_->raise();
            target_->activateWindow();
        }
        return;
    }
    traceGeometry(target_, activate ? QStringLiteral("用户恢复窗口") : QStringLiteral("通知恢复窗口，不激活"));
    prepareRestore();
    // hide 的普通窗口在显示前还原 Qt 几何；最小化窗口使用原生 placement。
    // 不能先清最小化标记，再以普通窗口显示一次，最后又恢复最大化。
    if (!restoreFromMinimized_ && !target_->isMinimized() && !restoreMaximized_ && !target_->isFullScreen()
        && restoreTarget_.isValid() && userRectFromWindow() != restoreTarget_) {
        applyUserGeometry(restoreTarget_);
    }
    showWindow(target_, activate, restoreMaximized_);
    if (state_ == WindowGeomState::Restoring) {
        restoreTimer_->start();
    }
}

void WindowGeometryController::onShow()
{
    if (stopping_) return;
    traceGeometry(target_, QStringLiteral("onShow 入口"));
    if (target_ == nullptr || target_->isMinimized()) {
        return;
    }
    if (state_ == WindowGeomState::StartupGrace) {
        const QScopedValueRollback<bool> applying(applyingGeometry_, true);
        if (!target_->isMaximized() && !target_->isFullScreen() && userGeometry_.isValid()
            && target_->size() != userGeometry_.size()) {
            target_->resize(userGeometry_.size());
        }
        startupShown_ = true;
        return;
    }
    if (state_ == WindowGeomState::Suspended) {
        prepareRestore();
    }
    if (state_ != WindowGeomState::Restoring) {
        return;
    }
    // 最小化恢复时 Qt 的帧位置尚可能是系统临时坐标，不能在 Show/状态事件中再次 move。
    // Windows 使用同源原生 placement 还原；普通隐藏窗口才在首帧前应用 Qt 摆放。
    if (!restoreFromMinimized_ && !target_->isMaximized() && !target_->isFullScreen() && restoreTarget_.isValid()
        && userRectFromWindow() != restoreTarget_) {
        applyUserGeometry(restoreTarget_);
    }
    restoreClientSize();
    restoreTimer_->start();
}

void WindowGeometryController::restoreClientSize()
{
    if (stopping_) return;
    // 系统还原和布局事件可能压缩客户区；恢复完成前始终以用户尺寸为准。
    // 此处不移动窗口，避免原生还原期间边框坐标尚未稳定造成偏移。
    if (!restoreMaximized_ && !target_->isMaximized() && !target_->isFullScreen()
        && restoreTarget_.isValid() && target_->size() != restoreTarget_.size()) {
        target_->resize(restoreTarget_.size());
    }
}

void WindowGeometryController::completeRestore()
{
    if (stopping_) return;
    traceGeometry(target_, QStringLiteral("completeRestore 入口"));
    if (state_ != WindowGeomState::Restoring || target_ == nullptr) {
        return;
    }
    if (target_->isMinimized() || isNativeMinimized() || !target_->isVisible()) {
        setState(WindowGeomState::Suspended);
        return;
    }
    restoreClientSize();
    // 只有旧位置已失去可用屏幕时才兜底移回；正常恢复不进行第二次定位。
    if (!target_->isMaximized() && !target_->isFullScreen() && !isReachable(userRectFromWindow())) {
        applyUserGeometry(reachableGeometry(restoreTarget_));
    }
    qInfo() << "[WindowGeometry] restored target=" << restoreTarget_ << "actual=" << userRectFromWindow();
    restoreTarget_ = {};
    restoreFromMinimized_ = false;
    setState(WindowGeomState::Idle);
    rememberNativePlacement();
}

void WindowGeometryController::finishStartupGrace()
{
    if (stopping_) return;
    traceGeometry(target_, QStringLiteral("finishStartupGrace 入口"));
    if (state_ != WindowGeomState::StartupGrace) {
        return;
    }
    graceTimer_->stop();
    // 宽限期只保护布局期间的尺寸。显示后的窗口位置由窗口管理器和用户掌控，
    // 到期不得 move()，也不能把标题栏边框修正后的坐标追回启动值。
    if (target_ != nullptr && target_->isVisible() && !target_->isMinimized()
        && !target_->isMaximized() && !target_->isFullScreen() && userGeometry_.isValid()) {
        const QScopedValueRollback<bool> applying(applyingGeometry_, true);
        if (target_->size() != userGeometry_.size()) {
            target_->resize(userGeometry_.size());
        }
    }
    setState(WindowGeomState::Idle);
    onUserGeometryChanged();
    rememberNativePlacement();
}

void WindowGeometryController::onUserResizeBegin()
{
    if (stopping_) return;
    traceGeometry(target_, QStringLiteral("onUserResizeBegin 入口"));
    restoreTimer_->stop();
    graceTimer_->stop();
    restoreTarget_ = {};
    setState(WindowGeomState::UserResizing);
}

void WindowGeometryController::onUserResizeEnd()
{
    if (stopping_) return;
    traceGeometry(target_, QStringLiteral("onUserResizeEnd 入口"));
    if (state_ != WindowGeomState::UserResizing) {
        return;
    }
    onUserGeometryChanged();
    setState(WindowGeomState::Idle);
}

bool WindowGeometryController::eventFilter(QObject* watched, QEvent* event)
{
    if (stopping_ || watched != target_) {
        return false;
    }
    switch (event->type()) {
    case QEvent::Move:
    case QEvent::Resize:
        // X11/Wayland 的标题栏拖动由窗口管理器处理，不能依赖 Windows 的
        // WM_ENTERSIZEMOVE。可交互后的有效移动立即让用户接管；自发缩放
        // 同样结束宽限期，程序同步 resize 则仍保留原来的布局尺寸保护。
        if (!applyingGeometry_ && startupShown_ && state_ == WindowGeomState::StartupGrace
            && target_->isVisible() && !target_->isMinimized()
            && !target_->isMaximized() && !target_->isFullScreen()
            && isReachable(userRectFromWindow())
            && ((event->type() == QEvent::Move
                 && userRectFromWindow().topLeft() != userGeometry_.topLeft())
                || (event->type() == QEvent::Resize && event->spontaneous()))) {
            traceGeometry(target_, QStringLiteral("启动期间移动或缩放，取消延迟恢复"));
            onUserResizeBegin();
            onUserResizeEnd();
        }
        break;
    case QEvent::Hide:
        // 最小化触发的 Hide 不能丢掉原来的最大化标志，等带 oldState 的事件处理。
        if (!target_->isMinimized()) {
            suspend(target_->windowState());
        }
        break;
    case QEvent::WindowStateChange: {
        const auto oldState = static_cast<QWindowStateChangeEvent*>(event)->oldState();
        if (target_->isMinimized() && !oldState.testFlag(Qt::WindowMinimized)) {
            suspend(oldState, true);
        } else if (!target_->isMinimized() && oldState.testFlag(Qt::WindowMinimized)) {
            prepareRestore();
            onShow();
        }
        break;
    }
    case QEvent::Show:
        onShow();
        break;
    default:
        break;
    }
    return false;
}

void WindowGeometryController::handleNativeEvent(void* message)
{
#ifdef Q_OS_WIN
    if (stopping_ || target_ == nullptr || message == nullptr) {
        return;
    }
    const auto* native = static_cast<const MSG*>(message);
    if (native->message == WM_SYSCOMMAND || native->message == WM_ENTERSIZEMOVE
        || native->message == WM_EXITSIZEMOVE || native->message == WM_SIZE
        || native->message == WM_WINDOWPOSCHANGING || native->message == WM_WINDOWPOSCHANGED) {
        QString detail = QStringLiteral("原生消息=%1 参数=%2 控制器=%3")
            .arg(native->message).arg(qulonglong(native->wParam)).arg(int(state_));
        if ((native->message == WM_WINDOWPOSCHANGING || native->message == WM_WINDOWPOSCHANGED) && native->lParam) {
            const auto* position = reinterpret_cast<const WINDOWPOS*>(native->lParam);
            detail += QStringLiteral(" 请求=%1,%2,%3x%4 标志=%5")
                .arg(position->x).arg(position->y).arg(position->cx).arg(position->cy).arg(position->flags);
        }
        traceGeometry(target_, detail);
    }
    if (native->message == WM_SYSCOMMAND) {
        const WPARAM command = native->wParam & 0xfff0;
        if (command == SC_MINIMIZE) {
            suspend(target_->windowState(), true);
        } else if (command == SC_RESTORE && (target_->isMinimized() || isNativeMinimized())) {
            prepareRestore();
        } else if (command == SC_MAXIMIZE) {
            onUserGeometryChanged();
        }
    } else if (native->message == WM_ENTERSIZEMOVE) {
        onUserResizeBegin();
    } else if (native->message == WM_EXITSIZEMOVE) {
        onUserResizeEnd();
    } else if (native->message == WM_WINDOWPOSCHANGING && state_ != WindowGeomState::Restoring) {
        const auto* position = reinterpret_cast<const WINDOWPOS*>(native->lParam);
        // 原生隐藏先于 Qt Hide；先冻结采样，不能等 Qt 状态同步后再保护坐标。
        if (position != nullptr && ((position->flags & SWP_HIDEWINDOW) || isNativeMinimized())) {
            suspend(target_->windowState(), isNativeMinimized());
        }
    }
#else
    Q_UNUSED(message)
#endif
}
