/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/widget/sidebar/countbadge.h"
#include "src/widget/sidebar/navrail.h"
#include "src/widget/sidebar/navrailbutton.h"
#include "src/widget/sidebar/navrailactions.h"
#include "src/widget/sidebar/navrailcontroller.h"
#include "src/widget/sidebar/sidebarcontainer.h"
#include "src/widget/sidebar/edgehotzone.h"
#include "src/widget/style.h"
#include "src/widget/notificationscrollarea.h"
#include "src/widget/tool/hoverscrollbar.h"
#include "src/platform/autoruncommand.h"
#include "src/persistence/settings.h"
#include "src/widget/tool/messageboxmanager.h"
#include "ui_mainwindow.h"
#include <QtTest/QtTest>
#include <QMainWindow>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QTextEdit>
#include <QListWidget>
#include <QScrollBar>
#include <QScrollArea>
#include <QTemporaryDir>
#include <QFile>
#include <QPixmapCache>
#include <QSettings>
#include <QCursor>
#include <QPushButton>
#include <QGraphicsOpacityEffect>
#include <QWheelEvent>
#include <limits>

class TestSidebar : public QObject
{
    Q_OBJECT
private slots:
    void actionsAndTheme();
    void iconsDoNotDependOnTemporaryFiles();
    void railNeverShowsHorizontalScrollbar();
    void badgeOwnershipAndScaling();
    void unreadBadgeSurvivesCapsuleHostAndUsesMessageCounts();
    void collapseKeepsChatAndList();
    void interruptedAnimationEndsAtLatestTarget();
    void scaleAndThemeKeepWindowGeometry();
    void hotZoneIsGuardedAndDoesNotOverlay();
    void collapsePreferenceUsesNewKey();
    void draggingAndExpandKeepPanelWidth();
    void avatarModeKeepsProfileAndRestoresControls();
    void expandArrowStaysSmallBesideAvatar();
    void scrollbarOnlyAppearsDuringInteraction();
    void startupCommandDoesNotUseConsole();
};

void TestSidebar::railNeverShowsHorizontalScrollbar()
{
    Style style;
    const auto previous = Style::getUiScale();
    NavRail rail;
    auto* scroll = rail.findChild<QScrollArea*>(QStringLiteral("navRailScroll"));
    QVERIFY(scroll);
    auto* oversized = new QWidget;
    oversized->setMinimumWidth(500);
    scroll->setWidget(oversized);
    rail.resize(72, 300);
    rail.show();
    for (int scale : {1, 6, 1}) {
        style.setUiScale(scale);
        Style::scaleUiTree(&rail);
        QCoreApplication::processEvents();
        QCOMPARE(scroll->horizontalScrollBarPolicy(), Qt::ScrollBarAlwaysOff);
        QVERIFY(!scroll->horizontalScrollBar()->isVisible());
    }
    style.setUiScale(previous);
}

namespace {
struct Fixture
{
    QTemporaryDir data;
    MessageBoxManager messages{nullptr};
    Settings settings{messages, Paths::Portable::Portable};
    Style style;
    QMainWindow window;
    Ui::MainWindow ui;
    NavRail* rail = nullptr;
    NavRailController* actions = nullptr;
    SidebarContainer* sidebar = nullptr;
    QTextEdit* chat = nullptr;
    QListWidget* list = nullptr;
    Fixture()
    {
        settings.getPaths().setPortablePath(data.path());
        style.setUiScale(1);
        style.setThemeColor(0, 0);
        ui.setupUi(&window);
        window.resize(960, 680);
        rail = new NavRail(ui.sidebarContainer);
        ui.sidebarContainerLayout->insertWidget(0, rail);
        actions = new NavRailController(rail, &window);
        chat = new QTextEdit(ui.mainSplitter);
        chat->setPlainText(QStringLiteral("聊天内容保持不变"));
        ui.mainSplitter->addWidget(chat);
        ui.mainSplitter->setStretchFactor(0, 0);
        ui.mainSplitter->setStretchFactor(1, 1);
        auto* content = ui.friendList->widget();
        auto* layout = qobject_cast<QVBoxLayout*>(content->layout());
        if (!layout) layout = new QVBoxLayout(content);
        layout->setContentsMargins(0, 0, 0, 0);
        list = new QListWidget(content);
        for (int i = 0; i < 80; ++i) list->addItem(QStringLiteral("测试好友 %1").arg(i));
        layout->addWidget(list);
        sidebar = new SidebarContainer(ui.sidebarContainer, ui.mainSplitter, &window);
        sidebar->setRail(rail);
        sidebar->applyTheme(style, settings);
        ui.mainSplitter->setSizes({SidebarContainer::kTotalWidth, 600});
        window.show();
        QCoreApplication::processEvents();
        sidebar->setCollapsed(false, true);
        QCoreApplication::processEvents();
    }
};
}

void TestSidebar::actionsAndTheme()
{
    Fixture f;
    // The expansion icon must come from the current theme rather than the system's black arrow.
    for (int theme = 0; theme < Style::getThemeColorNames().size(); ++theme) {
        if (!Style::isThemeColorAvailable(theme)) continue;
        f.style.setThemeColor(theme, theme);
        f.sidebar->applyTheme(f.style, f.settings);
        auto* button = f.ui.statusPanel->findChild<QPushButton*>("expandNavRail");
        QVERIFY(button);
        const auto image = button->icon().pixmap(32, 32).toImage();
        bool visible = false;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                if (image.pixelColor(x, y).alpha() >= 128) {
                    const QColor actual = image.pixelColor(x, y);
                    const QColor expected = f.style.expandHandleColor();
                    // 单线折角含抗锯齿，半透明像素反预乘时允许一个色阶的舍入。
                    QVERIFY(qAbs(actual.red() - expected.red()) <= 2);
                    QVERIFY(qAbs(actual.green() - expected.green()) <= 2);
                    QVERIFY(qAbs(actual.blue() - expected.blue()) <= 2);
                    visible = true;
                }
        QVERIFY(visible);
    }
    QSignalSpy add(f.actions, &NavRailController::addFriendRequested);
    QSignalSpy group(f.actions, &NavRailController::conferenceRequested);
    QSignalSpy files(f.actions, &NavRailController::transferRequested);
    QSignalSpy cabinet(f.actions, &NavRailController::cabinetRequested);
    QSignalSpy settings(f.actions, &NavRailController::settingsRequested);
    const QList<QSignalSpy*> spies{&add, &group, &cabinet, &files, &settings};
    int index = 0;
    for (const auto& definition : NavRailActions::standardActions()) {
        auto* button = f.rail->buttonById(definition.id);
        QVERIFY(button);
        QVERIFY(!button->accessibleName().isEmpty());
        QVERIFY(!button->normalIcon().isNull());
        QVERIFY(!button->hoverIcon().isNull());
        button->click();
        QCOMPARE(spies[index++]->count(), 1);
    }
    f.actions->setActiveAction(NavRailActions::Settings);
    QVERIFY(f.rail->isButtonChecked(NavRailActions::Settings));
    QVERIFY(!f.rail->isButtonChecked(NavRailActions::Transfer));
    f.actions->setSettingsUpdateAvailable(true);
    auto* button = f.rail->buttonById(NavRailActions::Settings);
    QVERIFY(!button->findChild<QWidget*>("navRailUpdateDot"));
    QVERIFY(button->isUpdateAvailable());
    f.actions->setSettingsUpdateAvailable(false);
    QVERIFY(!button->isUpdateAvailable());
    f.actions->setAddFriendEnabled(false);
    f.rail->buttonById(NavRailActions::AddFriend)->click();
    QCOMPARE(add.count(), 1);
}

void TestSidebar::badgeOwnershipAndScaling()
{
    Fixture f;
    QWidget first;
    QWidget second;
    first.resize(120, 40);
    second.resize(180, 50);
    auto* badge = new CountBadge(&first);
    badge->applyTheme(f.style, f.settings);
    badge->setCount(125);
    QCOMPARE(badge->text(), QStringLiteral("99+"));
    badge->attachTo(&second);
    QCOMPARE(badge->parentWidget(), &second);
    const QPoint attached = badge->pos();
    first.resize(400, 40);
    QCoreApplication::processEvents();
    QCOMPARE(badge->pos(), attached);
    f.style.setUiScale(4);
    badge->applyTheme(f.style, f.settings);
    QVERIFY(badge->height() >= badge->fontMetrics().height());
    QVERIFY(badge->geometry().right() < second.width());
    badge->setCount(0);
    QVERIFY(badge->isHidden());
}

void TestSidebar::collapseKeepsChatAndList()
{
    Fixture f;
    f.ui.searchContactText->setText(QStringLiteral("搜索内容"));
    f.ui.filterGroupsTab->setChecked(true);
    f.list->verticalScrollBar()->setValue(30);
    const int scroll = f.list->verticalScrollBar()->value();
    QVERIFY(scroll > 0);
    const QSize size = f.window.size();
    const int expanded = f.ui.sidebarContainer->width();
    const QPoint avatarPosition = f.ui.statusHead->pos();
    const QPoint searchPosition = f.ui.searchContactText->mapTo(f.ui.statusPanel, QPoint());
    QCOMPARE(expanded, SidebarContainer::kTotalWidth);
    f.chat->setFocus();
    for (int i = 0; i < 5; ++i) {
        f.sidebar->setCollapsed(true, true);
        QCoreApplication::processEvents();
        QVERIFY(!f.ui.sidebarContainer->isHidden());
        QVERIFY(f.rail->isHidden());
        QCOMPARE(f.ui.statusPanel->width(), expanded - NavRail::kRailWidth);
        auto* expand = f.ui.statusPanel->findChild<QPushButton*>("expandNavRail");
        QVERIFY(expand && expand->isVisible());
        QCOMPARE(f.ui.statusHead->pos(), avatarPosition);
        QCOMPARE(f.ui.searchContactText->mapTo(f.ui.statusPanel, QPoint()), searchPosition);
        QVERIFY(expand->width() <= qRound(18 * Style::uiScaleFactor()));
        QVERIFY(f.ui.mainSplitter->handleWidth() > 0);
        QCOMPARE(f.window.size(), size);
        f.sidebar->setCollapsed(false, true);
        QCoreApplication::processEvents();
        QCOMPARE(f.ui.sidebarContainer->width(), expanded);
        QCOMPARE(f.ui.searchContactText->text(), QStringLiteral("搜索内容"));
        QVERIFY(f.ui.filterGroupsTab->isChecked());
        QCOMPARE(f.list->verticalScrollBar()->value(), scroll);
        QCOMPARE(f.chat->toPlainText(), QStringLiteral("聊天内容保持不变"));
    }
    const QString capture = qEnvironmentVariable("QTOX_SIDEBAR_CAPTURE");
    if (!capture.isEmpty()) QVERIFY(f.window.grab().save(capture));
}

void TestSidebar::interruptedAnimationEndsAtLatestTarget()
{
    Fixture f;
    QSignalSpy changed(f.sidebar, &SidebarContainer::collapsedChanged);
    f.sidebar->setCollapsed(true);
    QTest::qWait(40);
    f.sidebar->setCollapsed(false);
    QTest::qWait(40);
    f.sidebar->setCollapsed(true);
    QTRY_VERIFY_WITH_TIMEOUT(f.rail->isHidden(), 1000);
    QCOMPARE(changed.count(), 1);
    QVERIFY(changed.last().at(0).toBool());
    f.sidebar->setCollapsed(false);
    QTRY_COMPARE_WITH_TIMEOUT(changed.count(), 2, 1000);
    QVERIFY(!f.ui.sidebarContainer->isHidden());
    QCOMPARE(f.ui.mainSplitter->handleWidth(), SidebarContainer::kHotZonePx);
}

void TestSidebar::scaleAndThemeKeepWindowGeometry()
{
    Fixture f;
    const QRect geometry = f.window.geometry();
    for (int theme = 0; theme < Style::getThemeColorNames().size(); ++theme) {
        if (!Style::isThemeColorAvailable(theme)) continue;
        f.style.setThemeColor(theme, theme);
        f.settings.setThemeColor(theme);
        for (const int level : {1, 4, 9, 1}) {
            f.style.setUiScale(level);
            f.sidebar->applyTheme(f.style, f.settings);
            QCoreApplication::processEvents();
            QCOMPARE(f.rail->width(), qRound(NavRail::kRailWidth * Style::uiScaleFactor()));
            const auto* button = f.rail->buttonById(NavRailActions::Settings);
            QCOMPARE(button->iconSize().width(), qRound(20 * Style::uiScaleFactor()));
            QVERIFY(!button->icon().isNull());
            QCOMPARE(f.window.geometry(), geometry);
        }
        f.sidebar->setCollapsed(true, true);
        f.sidebar->applyTheme(f.style, f.settings);
        QVERIFY(f.rail->isHidden());
        QVERIFY(!f.ui.statusPanel->isHidden());
        QVERIFY(f.ui.mainSplitter->handleWidth() > 0);
        f.sidebar->setCollapsed(false, true);
    }
}

void TestSidebar::hotZoneIsGuardedAndDoesNotOverlay()
{
    Fixture f;
    f.window.activateWindow();
    QCoreApplication::processEvents();
    EdgeHotZone hotZone(&f.window);
    QSignalSpy entered(&hotZone, &EdgeHotZone::entered);
    hotZone.setGuard([] { return false; });
    hotZone.setEnabled(true);
    const int children = f.window.findChildren<QWidget*>().size();
    QCursor::setPos(f.window.mapToGlobal(QPoint(1, 50)));
    QTest::qWait(100);
    QCOMPARE(entered.count(), 0);
    QCOMPARE(f.window.findChildren<QWidget*>().size(), children);
    hotZone.setGuard([] { return true; });
    QCursor::setPos(f.window.mapToGlobal(QPoint(40, 50)));
    QTest::qWait(80);
    QCursor::setPos(f.window.mapToGlobal(QPoint(1, 50)));
    QTRY_COMPARE_WITH_TIMEOUT(entered.count(), 1, 500);
    QTest::qWait(120);
    QCOMPARE(entered.count(), 1);
    hotZone.setEnabled(false);
    QVERIFY(!hotZone.isEnabled());
}

void TestSidebar::collapsePreferenceUsesNewKey()
{
    Fixture f;
    QVERIFY(!f.settings.getSidebarCollapsed());
    QSignalSpy changed(&f.settings, &Settings::sidebarCollapsedChanged);
    f.settings.setSidebarCollapsed(true);
    f.settings.saveGlobal();
    f.settings.sync();
    QCOMPARE(changed.count(), 1);
    QSettings stored(f.settings.getPaths().getSettingsDirPath() + "qtox.ini", QSettings::IniFormat);
    QCOMPARE(stored.value("General/sidebarCollapsed").toBool(), true);
    QVERIFY(!stored.contains("General/autoHideToolBarEnabled"));
}

void TestSidebar::draggingAndExpandKeepPanelWidth()
{
    Fixture f;
    f.ui.mainSplitter->setSizes({380, 540});
    QCoreApplication::processEvents();
    const int panel = f.ui.statusPanel->width();
    const QSize size = f.window.size();
    for (int i = 0; i < 4; ++i) {
        f.sidebar->setCollapsed(true, true);
        QCoreApplication::processEvents();
        QCOMPARE(f.ui.statusPanel->width(), panel);
        auto* expand = f.ui.statusPanel->findChild<QPushButton*>("expandNavRail");
        QVERIFY(expand && expand->isVisible());
        expand->click();
        QTRY_VERIFY(!f.sidebar->isCollapsed());
        QTest::qWait(SidebarContainer::kCollapseMs + 50);
        QCOMPARE(f.ui.statusPanel->width(), panel);
        QCOMPARE(f.window.size(), size);
    }
    f.settings.setFriendPanelWidth(panel);
    f.settings.saveGlobal(); f.settings.sync();
    QSettings stored(f.settings.getPaths().getSettingsDirPath() + "qtox.ini", QSettings::IniFormat);
    QCOMPARE(stored.value("General/friendPanelWidth").toInt(), panel);
}

void TestSidebar::avatarModeKeepsProfileAndRestoresControls()
{
    Fixture f;
    auto* avatar = new QPushButton("A", f.ui.statusHead);
    avatar->setFixedSize(40, 40);
    f.ui.myProfile->insertWidget(0, avatar);
    f.sidebar->setProfileAvatar(avatar, f.ui.myProfile);
    f.ui.searchContactText->setText("saved search");
    const QSize windowSize = f.window.size();
    for (int i = 0; i < 3; ++i) {
        f.ui.mainSplitter->setSizes({NavRail::kRailWidth + SidebarContainer::kAvatarPanelWidth, 2000});
        QCoreApplication::processEvents();
        QVERIFY(f.sidebar->isAvatarOnly());
        QVERIFY(f.ui.statusHead->isHidden());
        QVERIFY(f.ui.searchContactsContainer->isHidden());
        QVERIFY(f.ui.chatListTabsContainer->isHidden());
        QVERIFY(avatar->isVisible());
        QCOMPARE(avatar->parentWidget()->objectName(), QString("avatarOnlyProfileHead"));
        QVERIFY(avatar->parentWidget()->rect().contains(avatar->geometry()));
        QVERIFY(f.ui.statusPanel->width() >= SidebarContainer::kAvatarPanelWidth);
        f.sidebar->setCollapsed(true, true);
        QCoreApplication::processEvents();
        QVERIFY(avatar->isVisible());
        QVERIFY(f.ui.statusPanel->width() >= SidebarContainer::kAvatarPanelWidth);
        f.ui.mainSplitter->setSizes({320, 600});
        QCoreApplication::processEvents();
        QVERIFY(!f.sidebar->isAvatarOnly());
        QVERIFY(f.ui.statusHead->isVisible());
        QVERIFY(f.ui.searchContactsContainer->isVisible());
        QCOMPARE(avatar->parentWidget(), f.ui.statusHead);
        QCOMPARE(f.ui.searchContactText->text(), QString("saved search"));
        QCOMPARE(f.window.size(), windowSize);
        f.sidebar->setCollapsed(false, true);
    }
    f.settings.setFriendPanelWidth(SidebarContainer::kAvatarPanelWidth);
    f.settings.saveGlobal(); f.settings.sync();
    QSettings stored(f.settings.getPaths().getSettingsDirPath() + "qtox.ini", QSettings::IniFormat);
    QCOMPARE(stored.value("General/friendPanelWidth").toInt(), SidebarContainer::kAvatarPanelWidth);
    f.ui.mainSplitter->setSizes({NavRail::kRailWidth + SidebarContainer::kAvatarPanelWidth, 2000});
    QCoreApplication::processEvents();
    f.style.setUiScale(4);
    f.sidebar->applyTheme(f.style, f.settings);
    QCoreApplication::processEvents();
    QVERIFY(f.sidebar->isAvatarOnly());
    QCOMPARE(avatar->size(), QSize(60, 60));
    QVERIFY(avatar->isVisible());
    QVERIFY(avatar->parentWidget()->rect().contains(avatar->geometry()));
    QCOMPARE(f.window.size(), windowSize);
    f.style.setUiScale(0);
}

void TestSidebar::expandArrowStaysSmallBesideAvatar()
{
    Fixture f;
    auto* avatar = new QPushButton("A", f.ui.statusHead);
    avatar->setFixedSize(40, 40);
    f.ui.myProfile->insertWidget(0, avatar);
    f.sidebar->setProfileAvatar(avatar, f.ui.myProfile);
    for (int level : {1, 4, 6, 1}) {
        f.style.setUiScale(level);
        f.sidebar->applyTheme(f.style, f.settings);
        f.sidebar->setCollapsed(true, true);
        QCoreApplication::processEvents();
        auto* arrow = f.ui.statusPanel->findChild<QPushButton*>("expandNavRail");
        QVERIFY(arrow && arrow->isVisible());
        QVERIFY(arrow->text().isEmpty());
        QVERIFY(!arrow->icon().isNull());
        for (bool narrow : {false, true}) {
            const int panelWidth = qRound((narrow ? SidebarContainer::kAvatarPanelWidth
                                                   : SidebarContainer::kPanelWidth) * Style::uiScaleFactor());
            f.ui.mainSplitter->setSizes({panelWidth, 2000});
            QCoreApplication::processEvents();
            QCOMPARE(f.sidebar->isAvatarOnly(), narrow);
            const QRect avatarRect(avatar->mapTo(f.ui.statusPanel, QPoint()), avatar->size());
            QVERIFY(f.ui.statusPanel->rect().contains(arrow->geometry()));
            QVERIFY(!arrow->geometry().intersects(avatarRect));
            QVERIFY(arrow->geometry().right() + qRound(4 * Style::uiScaleFactor()) < avatarRect.left());
            QVERIFY(qAbs(arrow->geometry().center().y() - avatarRect.center().y()) <= 1);
        }
        QCOMPARE(arrow->width(), qRound(15 * Style::uiScaleFactor()));
        QCOMPARE(arrow->iconSize().width(), qRound(11 * Style::uiScaleFactor()));
        QVERIFY(arrow->styleSheet().contains("background: transparent"));
        arrow->click();
        QTRY_VERIFY(!f.sidebar->isCollapsed());
        QTest::qWait(SidebarContainer::kCollapseMs + 20);
    }
    f.style.setUiScale(1);
}

void TestSidebar::scrollbarOnlyAppearsDuringInteraction()
{
    NotificationScrollArea area;
    area.resize(240, 300);
    auto* content = new QWidget;
    content->setMinimumSize(100, 2500);
    area.setWidget(content);
    area.setWidgetResizable(true);
    HoverScrollBar::apply(&area);
    QCOMPARE(area.findChildren<QObject*>("hoverScrollBar", Qt::FindDirectChildrenOnly).size(), 1);
    QCursor::setPos(area.mapToGlobal(QPoint(-40, -40)));
    area.show();
    QCoreApplication::processEvents();
    auto* bar = area.verticalScrollBar();
    auto* opacity = qobject_cast<QGraphicsOpacityEffect*>(bar->graphicsEffect());
    QVERIFY(opacity);
    QVERIFY(bar->maximum() > 0);
    QCOMPARE(opacity->opacity(), 0.0);
    const auto viewportSize = area.viewport()->size();
    const int range = bar->maximum();
    bar->setValue(100); // 程序恢复位置不应触发闪现。
    QCOMPARE(opacity->opacity(), 0.0);
    QCursor::setPos(area.mapToGlobal(QPoint(area.width() - 2, area.height() / 2)));
    QTRY_COMPARE(opacity->opacity(), 1.0);
    QCOMPARE(area.viewport()->size(), viewportSize);
    QCursor::setPos(area.mapToGlobal(QPoint(-40, -40)));
    bar->setSliderDown(true);
    QTest::qWait(1150);
    QCOMPARE(opacity->opacity(), 1.0);
    bar->setSliderDown(false);
    QTRY_COMPARE_WITH_TIMEOUT(opacity->opacity(), 0.0, 2000);
    QWheelEvent wheel(QPointF(40, 40), area.viewport()->mapToGlobal(QPoint(40, 40)),
                      QPoint(), QPoint(0, -120), Qt::NoButton, Qt::NoModifier,
                      Qt::NoScrollPhase, false);
    QApplication::sendEvent(area.viewport(), &wheel);
    QCOMPARE(opacity->opacity(), 1.0);
    QVERIFY(bar->value() > 100);
    QTRY_COMPARE_WITH_TIMEOUT(opacity->opacity(), 0.0, 2000);
    QCOMPARE(area.viewport()->size(), viewportSize);
    QCOMPARE(bar->maximum(), range);
}

void TestSidebar::startupCommandDoesNotUseConsole()
{
    const auto command = Platform::windowsAutorunCommand("C:/Program Files/qTox/qtox.exe", QStringLiteral("中文账号 1"));
    QCOMPARE(command, QStringLiteral("\"C:\\Program Files\\qTox\\qtox.exe\" -p \"中文账号 1\""));
    QVERIFY(!command.contains("cmd", Qt::CaseInsensitive));
}

void TestSidebar::unreadBadgeSurvivesCapsuleHostAndUsesMessageCounts()
{
    QTemporaryDir data;
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(data.path());
    Style style;
    style.setUiScale(1);
    style.setThemeColor(0,0);
    QPushButton host(QStringLiteral("群组"));
    host.resize(100,32);
    host.setStyleSheet(QStringLiteral("QPushButton { border-radius:16px; background:#eeeeee; }"));
    CountBadge badge(&host);
    badge.applyTheme(style,settings);
    badge.setCount(CountBadge::totalUnread({0,2,4,-1}));
    host.show();
    Style::ensureReadableControls(&host);
    QCoreApplication::processEvents();
    QCOMPARE(badge.count(),6);
    QVERIFY(badge.isVisible());
    QVERIFY(host.mask().isEmpty() || host.mask().contains(badge.geometry()));
    QVERIFY(host.rect().contains(badge.geometry()));
    const auto image = badge.grab().toImage();
    int red = 0;
    for (int y=0;y<image.height();++y)
        for (int x=0;x<image.width();++x) {
            const auto color=image.pixelColor(x,y);
            red += color.red()>150 && color.red()>color.green()*1.5;
        }
    QVERIFY(red>20);
    badge.setCount(0);
    QVERIFY(!badge.isVisible());
    QCOMPARE(CountBadge::totalUnread({std::numeric_limits<int>::max(),1}),std::numeric_limits<int>::max());
}

QTEST_MAIN(TestSidebar)
#include "sidebar_test.moc"

void TestSidebar::iconsDoNotDependOnTemporaryFiles(){
    QTemporaryDir dir;
    const auto path=dir.filePath(QStringLiteral("navigation.svg"));
    QVERIFY(QFile::copy(QStringLiteral(":/themes/default/navRail/icons/nav_settings_normal.svg"),path));
    QVERIFY(QFile::setPermissions(path,QFileDevice::ReadOwner|QFileDevice::WriteOwner));
    NavRailButton button;button.setActionId(QStringLiteral("settings"));QVERIFY(button.setIconSource(path,false));
    QVERIFY(!button.icon().pixmap(button.iconSize()).isNull());
    QVERIFY(QFile::remove(path));QPixmapCache::clear();
    QVERIFY(!button.icon().pixmap(button.iconSize()).isNull());
    button.setNormalIcon(QIcon());QVERIFY(!button.icon().pixmap(button.iconSize()).isNull());
}
