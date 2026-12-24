/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/widget/tool/popupwindowshape.h"
#include "src/widget/style.h"
#include "src/widget/updatedialog.h"
#include "src/widget/windowgeometrycontroller.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFrame>
#include <QGraphicsDropShadowEffect>
#include <QImage>
#include <QLabel>
#include <QListWidget>
#include <QMainWindow>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QSignalSpy>
#include <QToolTip>
#include <QVBoxLayout>
#include <QWindow>
#include <QtTest/QtTest>
#include <memory>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

class TestPopupWindowShape : public QObject
{
    Q_OBJECT
private slots:
    void init();
    void cleanup();
    void onlyPopupWindowsAreHandled();
    void cornersAreTransparentAndBodyStaysOpaque_data();
    void cornersAreTransparentAndBodyStaysOpaque();
    void resizeAndScaleRefreshTheWholeOutline();
    void dialogButtonsAndMenuActionsStillWork();
    void tooltipReuseKeepsRealCorners();
    void queuedRefreshIsSafeAfterDestruction();
    void existingChildShadowIsPreserved();
    void transparentPanelMarginsRemainTransparent();
    void closeIconsFollowThemeAndRemainVisible();
    void updateDialogCloseKeepsItsAction();
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    void mainWindowEdgesResizeOverChildControls();
    void mainWindowResizePreservesLimitsAndTitleActions();
#endif
#ifdef Q_OS_WIN
    void nativeWindowsRegion();
    void nativeMenusAndDropdownsUseAlphaSurfaces();
#endif
private:
    std::unique_ptr<Style> style;
    int previousScale = 0;
};

void TestPopupWindowShape::init()
{
    style = std::make_unique<Style>();
    previousScale = Style::getUiScale();
    style->setThemeColor(0, 0);
}

void TestPopupWindowShape::cleanup()
{
    QToolTip::hideText();
    QCoreApplication::processEvents();
    style->setUiScale(previousScale);
    style.reset();
}

void TestPopupWindowShape::onlyPopupWindowsAreHandled()
{
    QMainWindow mainWindow;
    mainWindow.setWindowFlag(Qt::FramelessWindowHint);
    QVERIFY(!PopupWindowShape::accepts(&mainWindow));
    QWidget mainContent(&mainWindow);
    QVERIFY(!PopupWindowShape::accepts(&mainContent));
    QDialog login;
    login.setWindowFlag(Qt::FramelessWindowHint);
    login.setProperty("qtoxPreserveWindowGeometry", true);
    PopupWindowShape::apply(&login, *style);
    QVERIFY(login.mask().isEmpty());
    QVERIFY(!login.property("qtoxPopupWindowShape").isValid());
    QWidget capture(nullptr, Qt::Window | Qt::FramelessWindowHint);
    QVERIFY(!PopupWindowShape::accepts(&capture));
    QDialog popup(nullptr, Qt::Dialog | Qt::FramelessWindowHint);
    QVERIFY(PopupWindowShape::accepts(&popup));
    QDialog standard;
    standard.setWindowTitle(QStringLiteral("确认操作"));
    QVERIFY(PopupWindowShape::accepts(&standard));
    PopupWindowShape::apply(&standard, *style);
    QVERIFY(standard.windowFlags().testFlag(Qt::FramelessWindowHint));
    QVERIFY(standard.findChild<QWidget*>(QStringLiteral("qtoxPopupTitleBar")));
}

void TestPopupWindowShape::cornersAreTransparentAndBodyStaysOpaque_data()
{
    QTest::addColumn<int>("kind");
    QTest::newRow("context-menu") << 0;
    QTest::newRow("emoticon-menu-with-child-panel") << 1;
    QTest::newRow("dropdown-popup") << 2;
    QTest::newRow("forward-dialog-with-square-child") << 3;
    QTest::newRow("member-mention-tool") << 4;
}

void TestPopupWindowShape::cornersAreTransparentAndBodyStaysOpaque()
{
    QFETCH(int, kind);
    std::unique_ptr<QWidget> window;
    if (kind <= 1) {
        auto* menu = new QMenu;
        window.reset(menu);
        if (kind == 0) {
            menu->addAction("First action");
            menu->addAction("Second action");
        } else {
            auto* layout = new QVBoxLayout(menu);
            layout->setContentsMargins(0, 0, 0, 0);
            auto* panel = new QLabel("Emoticon panel", menu);
            panel->setStyleSheet("background: #397bb7; color: white;");
            layout->addWidget(panel);
        }
    } else if (kind == 2) {
        window = std::make_unique<QFrame>(nullptr, Qt::Popup);
        window->setStyleSheet("background: #397bb7;");
    } else if (kind == 3) {
        window = std::make_unique<QDialog>(nullptr, Qt::Dialog | Qt::FramelessWindowHint);
        auto* layout = new QVBoxLayout(window.get());
        layout->setContentsMargins(0, 0, 0, 0);
        auto* child = new QLabel("Forward panel", window.get());
        child->setStyleSheet("background: #397bb7; color: white;");
        layout->addWidget(child);
    } else {
        window = std::make_unique<QListWidget>();
        window->setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus);
        window->setAttribute(Qt::WA_ShowWithoutActivating);
        window->setFocusPolicy(Qt::NoFocus);
        window->setStyleSheet("background: #397bb7;");
    }
    const auto flags = window->windowFlags();
    window->resize(180, 100);
    window->show(); // 不显式调用组件，验证所有入口由公共 Style 自动接入。
    QCoreApplication::processEvents();
    const auto size = window->size();
    const auto position = window->pos();
    PopupWindowShape::apply(window.get(), *style);
    PopupWindowShape::apply(window.get(), *style);
    const auto presentationHints = Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint;
    QCOMPARE(window->windowFlags() & ~presentationHints, flags & ~presentationHints);
    if (window->windowType() == Qt::Popup || window->windowType() == Qt::ToolTip)
        QVERIFY((window->windowFlags() & presentationHints) == presentationHints);
    QCOMPARE(window->size(), size);
    QCOMPARE(window->pos(), position);
    QVERIFY(window->testAttribute(Qt::WA_TranslucentBackground));
    QVERIFY(!window->mask().isEmpty());
    QVERIFY(!window->mask().contains(QPoint(0,0)));
    QVERIFY(window->mask().contains(window->rect().center()));
    const QImage image = window->grab().toImage().convertToFormat(QImage::Format_ARGB32);
    QCOMPARE(qAlpha(image.pixel(0, 0)), 0);
    QCOMPARE(qAlpha(image.pixel(image.width() - 1, 0)), 0);
    QCOMPARE(qAlpha(image.pixel(0, image.height() - 1)), 0);
    QCOMPARE(qAlpha(image.pixel(image.width() - 1, image.height() - 1)), 0);
    QCOMPARE(qAlpha(image.pixel(image.width() / 2, image.height() / 2)), 255);
    int fractional = 0;
    for (int y = 0; y < qMin(24, image.height()); ++y)
        for (int x = 0; x < qMin(24, image.width()); ++x)
            fractional += qAlpha(image.pixel(x, y)) > 0 && qAlpha(image.pixel(x, y)) < 255;
    QVERIFY2(fractional > 2, "Rounded corners must retain antialiased coverage pixels");
}

void TestPopupWindowShape::resizeAndScaleRefreshTheWholeOutline()
{
    QDialog popup(nullptr, Qt::Dialog | Qt::FramelessWindowHint);
    popup.setStyleSheet("background: white;");
    popup.resize(200, 120);
    popup.show();
    QCoreApplication::processEvents();
    QVERIFY(!popup.mask().isEmpty());
    QVERIFY(!popup.mask().contains(QPoint(0,0)));
    QVERIFY(popup.mask().contains(popup.rect().center()));
    popup.resize(350, 230);
    QCoreApplication::processEvents();
    QImage before = popup.grab().toImage();
    QCOMPARE(before.pixelColor(0, 0).alpha(), 0);
    QCOMPARE(before.pixelColor(before.width()/2, before.height()/2).alpha(), 255);
    const int sample = qMax(1, PopupWindowShape::radius() / 2);
    const int oldAlpha = before.pixelColor(sample, sample).alpha();
    style->setUiScale(4);
    style->themeReload();
    QCoreApplication::processEvents();
    const QImage after = popup.grab().toImage();
    QVERIFY(after.pixelColor(sample, sample).alpha() <= oldAlpha);
    QVERIFY(!popup.mask().isEmpty());
    QVERIFY(!popup.mask().contains(QPoint(0,0)));
    QVERIFY(popup.mask().contains(popup.rect().center()));
    popup.hide();
    popup.resize(260, 150);
    popup.show();
    QCoreApplication::processEvents();
    const auto restored = popup.grab().toImage();
    QCOMPARE(restored.pixelColor(0, 0).alpha(), 0);
    QCOMPARE(restored.pixelColor(restored.width()/2, restored.height()/2).alpha(), 255);

}

void TestPopupWindowShape::dialogButtonsAndMenuActionsStillWork()
{
    QDialog dialog(nullptr, Qt::Dialog | Qt::FramelessWindowHint);
    auto* layout = new QVBoxLayout(&dialog);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QSignalSpy accepted(&dialog, &QDialog::accepted);
    dialog.show();
    QCoreApplication::processEvents();
    QTest::mouseClick(buttons->button(QDialogButtonBox::Ok), Qt::LeftButton);
    QCOMPARE(accepted.count(), 1);
    QCOMPARE(dialog.result(), int(QDialog::Accepted));
    QMenu menu;
    auto* action = menu.addAction("Select");
    QSignalSpy triggered(action, &QAction::triggered);
    menu.popup(QPoint(30, 30));
    QCoreApplication::processEvents();
    QTest::mouseClick(&menu, Qt::LeftButton, Qt::NoModifier, menu.actionGeometry(action).center());
    QCOMPARE(triggered.count(), 1);
    QVERIFY(!menu.isVisible());
}

#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
namespace {
void dragResizeGrip(QWidget* grip, const QPoint& delta)
{
    const QPoint local = grip->rect().center();
    const QPoint global = grip->mapToGlobal(local);
    QTest::mousePress(grip, Qt::LeftButton, Qt::NoModifier, local);
    QMouseEvent move(QEvent::MouseMove, local + delta, global + delta, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(grip, &move);
    QMouseEvent release(QEvent::MouseButtonRelease, grip->mapFromGlobal(global + delta), global + delta,
                        Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(grip, &release);
    QCoreApplication::processEvents();
}
}

void TestPopupWindowShape::mainWindowEdgesResizeOverChildControls()
{
    if (QGuiApplication::platformName() != QStringLiteral("offscreen"))
        QSKIP("Deterministic mouse fallback test uses the offscreen platform");
    for (int level : {0, 3}) {
        style->setUiScale(level);
        QMainWindow window;
        window.setProperty("qtoxLinuxTitleOnlyFrame", true);
        window.setCentralWidget(new QPushButton("Content fills the window", &window));
        window.setMinimumSize(200, 140);
        window.setGeometry(100, 100, 480, 360);
        PopupWindowShape::apply(&window, *style);
        window.show();
        QCoreApplication::processEvents();
        const auto grips = window.findChildren<QWidget*>(QStringLiteral("qtoxWindowResizeGrip"));
        QCOMPARE(grips.size(), 8);
        for (auto* grip : grips) {
            const QRect before(100, 100, 480, 360);
            window.setGeometry(before);
            QCoreApplication::processEvents();
            const Qt::Edges edges(grip->property("qtoxResizeEdges").toInt());
            const QPoint point = grip->mapTo(&window, grip->rect().center());
            QCOMPARE(window.childAt(point), grip);
            const QPoint delta(edges.testFlag(Qt::LeftEdge) ? -24 : edges.testFlag(Qt::RightEdge) ? 24 : 0,
                               edges.testFlag(Qt::TopEdge) ? -18 : edges.testFlag(Qt::BottomEdge) ? 18 : 0);
            dragResizeGrip(grip, delta);
            QRect expected = before;
            if (edges.testFlag(Qt::LeftEdge)) expected.adjust(-24, 0, 0, 0);
            if (edges.testFlag(Qt::RightEdge)) expected.adjust(0, 0, 24, 0);
            if (edges.testFlag(Qt::TopEdge)) expected.adjust(0, -18, 0, 0);
            if (edges.testFlag(Qt::BottomEdge)) expected.adjust(0, 0, 0, 18);
            QCOMPARE(window.geometry(), expected);
        }
    }
}

void TestPopupWindowShape::mainWindowResizePreservesLimitsAndTitleActions()
{
    if (QGuiApplication::platformName() != QStringLiteral("offscreen"))
        QSKIP("Deterministic mouse fallback test uses the offscreen platform");
    QMainWindow window;
    window.setProperty("qtoxLinuxTitleOnlyFrame", true);
    auto* content = new QPushButton("Content", &window);
    window.setCentralWidget(content);
    window.setMinimumSize(240, 160);
    window.setMaximumSize(640, 480);
    window.setGeometry(100, 100, 480, 360);
    auto* controller = new WindowGeometryController(&window, &window);
    controller->onStartup(window.geometry());
    PopupWindowShape::apply(&window, *style);
    window.show();
    QCoreApplication::processEvents();
    const auto grips = window.findChildren<QWidget*>(QStringLiteral("qtoxWindowResizeGrip"));
    QWidget* bottomRight = nullptr;
    for (auto* grip : grips)
        if (grip->property("qtoxResizeEdges").toInt() == int(Qt::BottomEdge | Qt::RightEdge)) bottomRight = grip;
    QVERIFY(bottomRight);
    dragResizeGrip(bottomRight, QPoint(-1000, -1000));
    QCOMPARE(window.size(), window.minimumSize());
    controller->finishStartupGrace();
    QCOMPARE(window.size(), window.minimumSize());
    dragResizeGrip(bottomRight, QPoint(1000, 1000));
    QCOMPARE(window.size(), window.maximumSize());
    QSignalSpy clicked(content, &QPushButton::clicked);
    QTest::mouseClick(content, Qt::LeftButton);
    QCOMPARE(clicked.count(), 1);
    auto* title = window.findChild<QWidget*>(QStringLiteral("qtoxPopupTitleBar"));
    QVERIFY(title);
    const QPoint before = window.pos();
    const QPoint local(80, title->height() / 2);
    const QPoint global = title->mapToGlobal(local);
    QTest::mousePress(title, Qt::LeftButton, Qt::NoModifier, local);
    QMouseEvent move(QEvent::MouseMove, local + QPoint(30, 20), global + QPoint(30, 20),
                     Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(title, &move);
    QTest::mouseRelease(title, Qt::LeftButton, Qt::NoModifier, local);
    QCOMPARE(window.pos(), before + QPoint(30, 20));
    auto* maximize = window.findChild<QPushButton*>(QStringLiteral("qtoxPopupMaximize"));
    QVERIFY(maximize);
    QTest::mouseClick(maximize, Qt::LeftButton);
    QVERIFY(window.isMaximized());
    for (auto* grip : grips) QVERIFY(!grip->isVisible());
    QTest::mouseClick(maximize, Qt::LeftButton);
    QVERIFY(!window.isMaximized());
    auto* minimize = window.findChild<QPushButton*>(QStringLiteral("qtoxPopupMinimize"));
    QVERIFY(minimize);
    QTest::mouseClick(minimize, Qt::LeftButton);
    QVERIFY(window.isMinimized());
    window.showNormal();
    QCoreApplication::processEvents();
    QTest::mouseClick(window.findChild<QPushButton*>(QStringLiteral("qtoxPopupClose")), Qt::LeftButton);
    QVERIFY(!window.isVisible());
}
#endif

void TestPopupWindowShape::tooltipReuseKeepsRealCorners()
{
    QWidget source;
    source.show();
    QCoreApplication::processEvents();
    for (const auto& text : {QStringLiteral("Background preview"), QStringLiteral("Next background")}) {
        QToolTip::showText(source.mapToGlobal(QPoint(10, 10)), text, &source);
        QCoreApplication::processEvents();
        QWidget* tooltip = nullptr;
        for (auto* widget : QApplication::topLevelWidgets())
            if (widget->windowType() == Qt::ToolTip && widget->isVisible()) tooltip = widget;
        QVERIFY(tooltip);
        QVERIFY(!tooltip->mask().contains(QPoint(0, 0)));
        const QImage image = tooltip->grab().toImage();
        QCOMPARE(image.pixelColor(0, 0).alpha(), 0);
        QCOMPARE(image.pixelColor(image.width() / 2, image.height() / 2).alpha(), 255);
    }
}

void TestPopupWindowShape::queuedRefreshIsSafeAfterDestruction()
{
    auto* popup = new QDialog(nullptr, Qt::Dialog | Qt::FramelessWindowHint);
    PopupWindowShape::apply(popup, *style);
    popup->resize(200, 100);
    delete popup;
    QCoreApplication::processEvents();
}

void TestPopupWindowShape::transparentPanelMarginsRemainTransparent()
{
    for (int theme = 0; theme < Style::getThemeColorNames().size(); ++theme) {
        if (!Style::isThemeColorAvailable(theme)) continue;
        style->setThemeColor(theme, theme);
        QDialog window(nullptr, Qt::Dialog | Qt::FramelessWindowHint);
        window.setAttribute(Qt::WA_TranslucentBackground);
        auto* layout = new QVBoxLayout(&window);
        layout->setContentsMargins(12, 12, 12, 12);
        auto* panel = new QLabel(QStringLiteral("Panel"), &window);
        panel->setStyleSheet(QStringLiteral("background: %1; border-radius: 12px;")
            .arg(style->getColor(Style::ColorPalette::CardBackground).name()));
        layout->addWidget(panel);
        window.resize(200, 120);
        PopupWindowShape::apply(&window, *style);
        window.show();
        QCoreApplication::processEvents();
        const auto image = window.grab().toImage();
        QCOMPARE(image.pixelColor(0, 0).alpha(), 0);
        QCOMPARE(image.pixelColor(2, image.height() / 2).alpha(), 0);
        QCOMPARE(image.pixelColor(image.width() / 2, image.height() / 2).alpha(), 255);
        QVERIFY(window.windowFlags().testFlag(Qt::NoDropShadowWindowHint));
    }
}

void TestPopupWindowShape::existingChildShadowIsPreserved()
{
    QDialog dialog(nullptr, Qt::Dialog | Qt::FramelessWindowHint);
    dialog.setStyleSheet("background: white;");
    auto* layout = new QVBoxLayout(&dialog);
    auto* child = new QLabel("Update panel", &dialog);
    auto* shadow = new QGraphicsDropShadowEffect(child);
    shadow->setBlurRadius(10);
    child->setGraphicsEffect(shadow);
    layout->addWidget(child);
    dialog.resize(240, 120);
    dialog.show();
    QCoreApplication::processEvents();
    QCOMPARE(child->graphicsEffect(), shadow);
    const auto image = dialog.grab().toImage();
    QCOMPARE(image.pixelColor(0, 0).alpha(), 0);
    QCOMPARE(image.pixelColor(image.width() / 2, image.height() / 2).alpha(), 255);
}

#ifdef Q_OS_WIN
void TestPopupWindowShape::nativeMenusAndDropdownsUseAlphaSurfaces()
{
    if (QGuiApplication::platformName() != QStringLiteral("windows"))
        QSKIP("Requires the native Windows platform plugin");
    QMenu menu;
    menu.addAction(QStringLiteral("Menu action"));
    QComboBox combo;
    combo.addItems({QStringLiteral("First"), QStringLiteral("Second")});
    QWidget tooltip(nullptr, Qt::ToolTip);
    for (QWidget* popup : {static_cast<QWidget*>(&menu), combo.view()->window(), &tooltip}) {
        popup->setAttribute(Qt::WA_DontShowOnScreen);
        popup->resize(180, 100);
        PopupWindowShape::apply(popup, *style);
        popup->show();
        QCoreApplication::processEvents();
        const HWND hwnd = reinterpret_cast<HWND>(popup->winId());
        QVERIFY(IsWindow(hwnd));
        QVERIFY(!IsWindowVisible(hwnd));
        QVERIFY2(GetWindowLongPtr(hwnd, GWL_EXSTYLE) & WS_EX_LAYERED,
                 "Native popup must composite per-pixel alpha, not paint transparent corners black");
        QVERIFY(popup->windowHandle()->format().alphaBufferSize() > 0);
        const QImage image = popup->grab().toImage();
        QCOMPARE(image.pixelColor(0, 0).alpha(), 0);
        QCOMPARE(image.pixelColor(image.width() - 1, image.height() - 1).alpha(), 0);
        QCOMPARE(image.pixelColor(image.width() / 2, image.height() / 2).alpha(), 255);
        popup->hide();
    }
}

void TestPopupWindowShape::nativeWindowsRegion()
{
    if (QGuiApplication::platformName() != QStringLiteral("windows"))
        QSKIP("Native HWND region is checked separately with the Windows platform plugin");
    QDialog popup(nullptr, Qt::Dialog | Qt::FramelessWindowHint);
    popup.setAttribute(Qt::WA_DontShowOnScreen);
    popup.setStyleSheet("background: white;");
    popup.resize(220, 140);
    PopupWindowShape::apply(&popup, *style);
    popup.show();
    const HWND hwnd = reinterpret_cast<HWND>(popup.winId());
    QCoreApplication::processEvents();
    QVERIFY(IsWindow(hwnd));
    QVERIFY(!IsWindowVisible(hwnd));
    HRGN region = CreateRectRgn(0, 0, 0, 0);
    QVERIFY(region != nullptr);
    const int kind = GetWindowRgn(hwnd, region);
    QCOMPARE(kind, COMPLEXREGION);
    QVERIFY(!PtInRegion(region, 0, 0));
    QVERIFY(PtInRegion(region, popup.width()/2, popup.height()/2));
    DeleteObject(region);
    QVERIFY(!popup.mask().isEmpty());
    QVERIFY(!popup.mask().contains(QPoint(0,0)));
    QVERIFY(popup.mask().contains(popup.rect().center()));
    const auto image = popup.grab().toImage();
    QCOMPARE(image.pixelColor(0, 0).alpha(), 0);
    QCOMPARE(image.pixelColor(image.width()/2, image.height()/2).alpha(), 255);

}
#endif

void TestPopupWindowShape::closeIconsFollowThemeAndRemainVisible()
{
    QDialog native;
    native.setWindowTitle(QStringLiteral("提示窗口"));
    auto* nativeLayout = new QVBoxLayout(&native);
    nativeLayout->addWidget(new QLabel(QStringLiteral("窗口内容"), &native));
    native.show();
    QDialog custom(nullptr, Qt::Dialog | Qt::FramelessWindowHint);
    auto* layout = new QVBoxLayout(&custom);
    QList<QPushButton*> buttons;
    const QStringList glyphs{QStringLiteral("\u00d7"), QStringLiteral("\u2715"),
                             QStringLiteral("\u2716"), QStringLiteral("\u274c")};
    for (int i = 0; i < glyphs.size(); ++i) {
        auto* button = new QPushButton(glyphs.at(i));
        button->setFixedSize(20 + 4 * i, 20 + 4 * i);
        button->setStyleSheet("QPushButton { color: transparent; background: white; padding: 12px; }");
        button->ensurePolished(); // 先创建普通按钮，再挂到弹窗，验证显示时也能接管。
        layout->addWidget(button);
        buttons.append(button);
    }
    custom.show();
    QTest::qWait(30);
    auto* nativeClose = native.findChild<QPushButton*>(QStringLiteral("qtoxPopupClose"));
    QVERIFY(nativeClose);
    buttons.append(nativeClose);
    for (int theme = 0; theme < Style::getThemeColorNames().size(); ++theme) {
        if (!Style::isThemeColorAvailable(theme)) continue;
        style->setThemeColor(theme, theme);
        for (int scale : {1, 4, Style::MaximumUiScale}) {
            style->setUiScale(scale);
            Style::scaleUiTree(&custom);
            style->themeReload();
            QTest::qWait(30);
            const QColor foreground = style->getColor(Style::ColorPalette::MainText);
            for (auto* button : buttons) {
                button->setStyleSheet("QPushButton { color: transparent; background: white; padding: 12px; }");
                QVERIFY(button->property("qtoxPopupCloseButton").toBool());
                QVERIFY(button->text().isEmpty());
                QVERIFY(!button->icon().isNull());
                QVERIFY(button->iconSize().width() < button->width());
                QVERIFY(button->iconSize().height() < button->height());
                QVERIFY(!button->accessibleName().isEmpty());
                for (bool pressed : {false, true}) {
                    button->setDown(pressed);
                    const QImage rendered = button->grab().toImage().convertToFormat(QImage::Format_ARGB32);
                    int visibleStroke = 0;
                    for (int y = rendered.height() / 5; y < rendered.height() * 4 / 5; ++y)
                        for (int x = rendered.width() / 5; x < rendered.width() * 4 / 5; ++x) {
                            const QColor pixel = rendered.pixelColor(x, y);
                            if (pixel.alpha() > 230 && qAbs(pixel.red() - foreground.red()) < 8
                                && qAbs(pixel.green() - foreground.green()) < 8
                                && qAbs(pixel.blue() - foreground.blue()) < 8) ++visibleStroke;
                        }
                    QVERIFY(visibleStroke > 3);
                    const QColor background = rendered.pixelColor(qRound(2 * rendered.devicePixelRatio()), rendered.height() / 2);
                    QVERIFY(qAbs(background.red() - foreground.red()) + qAbs(background.green() - foreground.green())
                            + qAbs(background.blue() - foreground.blue()) > 120);
                }
                button->setDown(false);
            }
        }
    }
    QSignalSpy rejected(&native, &QDialog::rejected);
    QTest::mouseClick(nativeClose, Qt::LeftButton);
    QCOMPARE(rejected.count(), 1);
    QVERIFY(!native.isVisible());
}

void TestPopupWindowShape::updateDialogCloseKeepsItsAction()
{
    UpdateDialog dialog(*style);
    dialog.showUpdateDialog(QStringLiteral("2610.31"), QStringLiteral("2611.01"));
    auto* close = dialog.findChild<QPushButton*>(QStringLiteral("updateDialogCloseBtn"));
    QVERIFY(close);
    QTRY_VERIFY(close->property("qtoxPopupCloseButton").toBool());
    style->setThemeColor(1, 1);
    dialog.reloadTheme();
    style->themeReload();
    QCoreApplication::processEvents();
    QVERIFY(!close->icon().isNull());
    QVERIFY(close->text().isEmpty());
    QSignalSpy skipped(&dialog, &UpdateDialog::skipRequested);
    QTest::mouseClick(close, Qt::LeftButton);
    QCOMPARE(skipped.count(), 1);
    QVERIFY(!dialog.isVisible());
}

QTEST_MAIN(TestPopupWindowShape)
#include "popupwindowshape_test.moc"
