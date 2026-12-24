/*
 * 主窗口几何统一由本组件管理。
 * Qt 摆放坐标与 Windows 工作区坐标分开保存，恢复前准备，显示后不再延时追赶。
 */
#ifndef WIDGET_WINDOWGEOMETRYCONTROLLER_H
#define WIDGET_WINDOWGEOMETRYCONTROLLER_H

#include <QObject>
#include <QRect>

class QWidget;
class QTimer;

enum class WindowGeomState {
    Idle,
    StartupGrace,
    Restoring,
    UserResizing,
    Suspended,
};

class WindowGeometryController final : public QObject
{
    Q_OBJECT
public:
    explicit WindowGeometryController(QWidget* target, QObject* parent = nullptr);
    ~WindowGeometryController() override;
    static constexpr int kMinWindowHeight = 500;
    static constexpr int kStartupGraceMs = 3000;

    static void installDiagnostics(QWidget* window);
    static void stopDiagnostics(QWidget* window);
    void shutdown();
    bool isShuttingDown() const { return stopping_; }
    static void traceGeometry(QWidget* window, const QString& stage);
    void onStartup(const QRect& savedGeometry);
    void restoreAndActivate();
    void restoreForNotification();
    static void showForNotification(QWidget* window);
    void handleNativeEvent(void* message);
    void onShow();
    void onUserGeometryChanged();
    void finishStartupGrace();
    void onUserResizeBegin();
    void onUserResizeEnd();

    static bool isReachableGeometry(const QWidget* target, const QRect& geometry);
    static QRect reachableGeometryFor(const QWidget* target, const QRect& geometry);
    // 统一按保存时的客户区大小和窗口位置恢复，不混用窗框尺寸。
    static void applyWindowGeometry(QWidget* target, const QRect& geometry);
    QRect userRectFromWindow() const;
    QRect userGeometry() const { return userGeometry_; }
    bool canPersistGeometry() const;
    WindowGeomState state() const { return state_; }
    bool isSettling() const
    {
        return state_ == WindowGeomState::Restoring || state_ == WindowGeomState::Suspended;
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void restore(bool activate);
    static void showWindow(QWidget* window, bool activate, bool maximized);
    void suspend(Qt::WindowStates previousState, bool minimizing = false);
    void prepareRestore();
    void completeRestore();
    void restoreClientSize();
    void rememberNativePlacement();
    void restoreNativePlacement();
    void applyUserGeometry(const QRect& geometry);
    bool isNativeMinimized() const;
    bool isReachable(const QRect& geometry) const;
    QRect reachableGeometry(const QRect& geometry) const;
    void setState(WindowGeomState state);

    QWidget* target_ = nullptr;
    QRect userGeometry_;
    // Qt 逻辑坐标与 Win32 工作区坐标不能互相替代。
    QRect restoreTarget_;
    QRect nativeNormalGeometry_;
    bool stopping_ = false;
    bool applyingGeometry_ = false;
    bool startupShown_ = false;
    bool restoreMaximized_ = false;
    bool restoreFromMinimized_ = false;
    WindowGeomState state_ = WindowGeomState::Idle;
    QTimer* restoreTimer_ = nullptr;
    QTimer* graceTimer_ = nullptr;
};
#endif
