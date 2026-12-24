#ifdef __ANDROID__
#include "mobilepalette.h"
#include "mobile/mobilecontacts.h"
#include "mobile/mobilecombopopup.h"
#include "src/widget/tool/statusdotstyle.h"
#include "mobile/mobilelayout.h"
#endif
#include "src/model/voicemessagerecall.h"
#include "src/widget/notificationsounds.h"
#include "src/persistence/paths.h"
#include "src/widget/tool/notificationpolicy.h"
#include "src/widget/tool/chattextedit.h"
/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2022 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "widget.h"
#ifdef Q_OS_ANDROID
#include "mobile/mobilenavigationbutton.h"
#include "mobile/mobileaccountbutton.h"
#include "mobile/mobilesystembars.h"
#include "mobile/mobilekeyboardavoidance.h"
#endif
#ifdef Q_OS_ANDROID
#include <QtCore/qcoreapplication_platform.h>
#include <QJniObject>
#include <QInputMethod>
#include <QKeyEvent>
#endif
#include "src/persistence/filereceivepath.h"
#include "src/widget/tool/edgealignedseparator.h"
#include "sidebar/countbadge.h"
#include "sidebar/navrail.h"
#include "sidebar/navrailactions.h"
#include "sidebar/navrailcontroller.h"
#include "sidebar/sidebarcontainer.h"

#include "windowgeometrycontroller.h"
#include "updatedialog.h"
#include "src/core/remotecontrolmanager.h"
#include "src/video/cameradevice.h"
#include "src/video/camerasource.h"
#include "src/version.h"
#include "src/platform/crashdiagnostics.h"
#include "src/platform/x11_display.h"

#include <QActionGroup>
#include <QButtonGroup>
#include <QClipboard>
#include <QCursor>
#include <QDateTime>
#include <QDataStream>
#include <QDebug>
#include <QDir>
#include <QDesktopServices>
#include <QEasingCurve>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QScreen>
#include <QApplication>
#include <QTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFile>
#include <QLabel>
#include <QIcon>
#include <QInputDialog>
#include <QPixmap>
#include <QVBoxLayout>
#include <QLineEdit>
#include <QMessageBox>
#include <QMouseEvent>
#include <QFrame>
#include <QPainter>
#include <QPushButton>
#include <QTextStream>
#include <QShortcut>
#include <QVariant>
#include <QString>
#include "src/persistence/errorlogpath.h"
#include <QStandardPaths>
#include <QSvgRenderer>
#include <QWindow>
#ifndef QT_NO_SESSIONMANAGER
#include <QSessionManager>
#endif

#include <cassert>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>
#ifdef Q_OS_MAC
#include <QMenuBar>
#include <QSignalMapper>
#endif
#ifdef Q_OS_WIN
#include <windows.h>
#include <dbghelp.h>
// windows.h 的宏会污染 Qt 头文件（如 chatmessage.h 枚举里的 ERROR），这里清理
#undef ERROR
#undef DELETE
#undef OPTIONAL
#undef IN
#undef OUT
#endif

namespace {

/* 调试日志路径统一经 qtoxErrorLogDirPath() 解析（项目内 error_log 目录的
 * 单一事实来源，正确处理便携模式，并与 qtox.log 落在同一目录）；此前三处
 * 均硬编码为某台机器的绝对路径，换用户/换机器即静默失效。 */
inline void crashmark(const char* s) { qtoxDiagnosticTrace("widget", "%s", s); }
inline void geomLog(const char* s) { qtoxDiagnosticTrace("geometry", "%s", s); }
#define geomLogSeq qtoxDiagnosticTrace

#ifdef Q_OS_WIN
/* 设置主窗口 DWM 沉浸式标题栏颜色：dark=true→深色标题栏, dark=false→跟随系统 */
void applyDarkTitlebar(QWidget* w, bool dark)
{
    if (w == nullptr) {
        return;
    }
    const HWND hwnd = reinterpret_cast<HWND>(w->winId());
    if (hwnd == nullptr) {
        return;
    }
    using DwmSetWindowAttributeFn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    static DwmSetWindowAttributeFn dwmSetAttr = []() {
        HMODULE m = LoadLibraryW(L"dwmapi.dll");
        if (m == nullptr) {
            return static_cast<DwmSetWindowAttributeFn>(nullptr);
        }
        return reinterpret_cast<DwmSetWindowAttributeFn>(
            GetProcAddress(m, "DwmSetWindowAttribute"));
    }();
    if (dwmSetAttr == nullptr) {
        return;
    }
    const BOOL val = dark ? TRUE : FALSE;
    // DWMWA_USE_IMMERSIVE_DARK_MODE = 20 (Win10 2004+ / Win11)
    dwmSetAttr(hwnd, 20, &val, sizeof(val));
    // Windows 10 1809~1909 使用 19
    dwmSetAttr(hwnd, 19, &val, sizeof(val));
}
#endif

}  // namespace


#include "circlewidget.h"
#include "conferencewidget.h"
#include "contentdialog.h"
#include "contentlayout.h"
#include "friendlistwidget.h"
#include "friendwidget.h"
#include "maskablepixmapwidget.h"
#include "splitterrestorer.h"

#include "audio/audio.h"
#include "form/conferenceform.h"
#include "src/chatlog/content/filetransferwidget.h"
#include "src/chatlog/documentcache.h"
#include "src/conferencelist.h"
#include "src/core/core.h"
#include "src/core/coreav.h"
#include "src/core/corefile.h"
#include "src/friendlist.h"
#include "src/ipc.h"
#include "src/model/chathistory.h"
#include "src/model/chatmanager.h"
#include "src/model/chatroom/conferenceroom.h"
#include "src/model/chatroom/friendchatroom.h"
#include "src/model/conference.h"
#include "src/model/conferenceinvite.h"
#include "src/model/friend.h"
#include "src/model/profile/profileinfo.h"
#include "src/model/status.h"
#include "src/net/updatecheck.h"
#include "src/nexus.h"
#include "src/persistence/profile.h"
#include "src/persistence/groupinfomanager.h"
#include "src/persistence/messageeditmanager.h"
#include "src/persistence/favoritesmanager.h"
#include "src/persistence/history.h"
#include "src/persistence/settings.h"
#include "src/persistence/smileypack.h"
#include "src/persistence/toxsave.h"
#include "src/platform/globalhotkey.h"
#include "src/platform/timer.h"
#include "src/platform/windowcapture.h"
#include "src/widget/contentdialogmanager.h"
#include "src/widget/form/addfriendform.h"
#include "src/widget/form/chatform.h"
#include "src/widget/form/conferenceinviteform.h"
#include "src/core/sharedfilemanager.h"
#include "src/widget/form/filesform.h"
#include "src/widget/form/sharedcabinetform.h"
#include "src/widget/form/group/groupcreatedialog.h"
#include "src/widget/form/favoritesdialog.h"
#include "src/widget/form/friendinfopage.h"
#include "src/widget/form/groupinfopage.h"
#include "src/widget/form/profileform.h"
#include "src/widget/form/relaynodedialog.h"
#include "src/widget/form/settingswidget.h"
#include "src/widget/style.h"
#include "src/widget/tool/avatarflashdriver.h"
#include "src/model/networkqualitymonitor.h"
#include "src/widget/tool/messageboxmanager.h"
#include "src/widget/tool/popupwindowshape.h"
#include "src/widget/translator.h"
#include "src/widget/tool/autothemeswitcher.h"
#include "src/widget/forward/forwardtargets.h"
#include "tool/removechatdialog.h"
#include "util/errorlog.h"

namespace {

/**
 * @brief Check a new destination without modifying an existing file.
 * @param filepath Path to a new temporary probe file.
 * @return True, if file writeable, false otherwise.
 */
bool tryRemoveFile(const QString& filepath)
{
    QFile tmp(filepath);
    if (!tmp.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return false;
    return tmp.remove();
}

const QString activateHandlerKey("activate");
const QString saveHandlerKey("save");

// 【自定义】托盘未读头像闪动：头像边长（Windows 托盘常用 16px）；闪动节拍由共用驱动提供
static constexpr int kTrayAvatarSize = 16;

// 共用任务栏/托盘 SVG 图标渲染（按深色/亮色开关统一切换）
QIcon renderTaskbarIcon(Status::Status status, bool lightIcon, bool event = false)
{
    const QString path = Status::getTaskbarIconPath(status, lightIcon, event);
    QSvgRenderer renderer(path);
    QImage image(250, 250, QImage::Format_ARGB32);
    image.fill(Qt::transparent);
    {
        QPainter painter(&image);
        renderer.render(&painter);
    }
    return QIcon(QPixmap::fromImage(image));
}

/**
 * @brief 全高度渐变背景：始终按控件实际高度铺满，解决固定高度渐变留白问题。
 */
class GradientBackgroundWidget : public QWidget
{
public:
    explicit GradientBackgroundWidget(QWidget* parent = nullptr)
        : QWidget(parent)
    {}

    void setGradientColors(const QColor& top, const QColor& bottom)
    {
        topColor = top;
        bottomColor = bottom;
        update();
    }

    void setAnimationTimer(QTimer* timer)
    {
        animationTimer = timer;
        if (timer && isVisible()) timer->start();
    }

protected:
    void showEvent(QShowEvent* event) override
    {
        QWidget::showEvent(event);
        if (animationTimer) animationTimer->start();
    }

    void hideEvent(QHideEvent* event) override
    {
        if (animationTimer) animationTimer->stop();
        QWidget::hideEvent(event);
    }

    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        QLinearGradient grad(0, 0, 0, height());
        grad.setColorAt(0.0, topColor);
        grad.setColorAt(1.0, bottomColor);
        p.fillRect(rect(), grad);
    }

    // 作为整窗背景覆盖层时跟随父级缩放，始终保持铺满整个面板
    bool eventFilter(QObject* watched, QEvent* ev) override
    {
        if (ev->type() == QEvent::Resize) {
            if (auto* w = qobject_cast<QWidget*>(watched))
                setGeometry(w->rect());
        }
        return QWidget::eventFilter(watched, ev);
    }

private:
    QColor topColor;
    QColor bottomColor;
    QPointer<QTimer> animationTimer;
};

} // namespace

bool Widget::toxActivateEventHandler(const QByteArray& data, void* userData)
{
    std::ignore = data;

    qDebug() << "Handling" << activateHandlerKey << "event from other instance";
    static_cast<Widget*>(userData)->forceShow();
    return true;
}

void Widget::acceptFileTransfer(const ToxFile& file, const QString& path)
{
    const QString filepath = FileReceivePath::available(path, file.fileName);
    CoreFile* coreFile = core->getCoreFile();
    if (!filepath.isEmpty() && coreFile && tryRemoveFile(filepath)) {
        if (file.isConference)
            coreFile->acceptConferenceFileRecvRequest(file.conferenceId, file.fileNum, filepath);
        else
            coreFile->acceptFileRecvRequest(file.friendId, file.fileNum, filepath);
        qtoxDiagnosticEvent("文件接收", "提交自动接收", QStringLiteral("群聊=%1 文件=%2")
            .arg(file.isConference).arg(file.fileNum), 2000);
    } else {
        qtoxDiagnosticEvent("文件接收", "自动接收目录不可写", QStringLiteral("群聊=%1 文件=%2")
            .arg(file.isConference).arg(file.fileNum), 2000, true);
    }
}

Widget* Widget::instance{nullptr};

Widget* Widget::getInstance(IAudioControl*)
{
    return instance;
}

#ifdef Q_OS_ANDROID
void Widget::setActiveInstance(Widget* widget){instance=widget;}
void Widget::syncMobileAccounts(){nexus.syncMobileAccounts();}
void Widget::keyPressEvent(QKeyEvent* event)
{
    if(event->key()==Qt::Key_Back){
        if(qApp->inputMethod()->isVisible())qApp->inputMethod()->hide();
        else if(mobilePageStack && mobilePageStack->currentIndex()!=PAGE_CHATS)onMobileBackClicked();
        else QNativeInterface::QAndroidApplication::runOnAndroidMainThread([]{
            if(QNativeInterface::QAndroidApplication::isActivityContext()){
                QJniObject activity{QNativeInterface::QAndroidApplication::context()};
                activity.callMethod<jboolean>("moveTaskToBack","(Z)Z",JNI_TRUE);
            }
        });
        event->accept();return;
    }
    QMainWindow::keyPressEvent(event);
}
#endif

Widget::Widget(Profile& profile_, IAudioControl& audio_, CameraSource& cameraSource_,
               Settings& settings_, Style& style_, IPC& ipc_, Nexus& nexus_, QWidget* parent)
    : QMainWindow(parent)
    , profile{profile_}
    , trayMenu{nullptr}
    , ui(new Ui::MainWindow)
    , activeChatroomWidget{nullptr}
    , audio(audio_)
    , settings(settings_)
    , smileyPack(new SmileyPack(settings))
    , documentCache(new DocumentCache(*smileyPack, settings))
    , cameraSource{cameraSource_}
    , style{style_}
    , messageBoxManager(new MessageBoxManager(this))
    , friendList(new FriendList())
    , conferenceList(new ConferenceList())
    , contentDialogManager(new ContentDialogManager(*friendList))
    , ipc{ipc_}
    , toxSave(new ToxSave{settings, ipc, this})
    , nexus{nexus_}
{
    QElapsedTimer ctorTimer;
    ctorTimer.start();
    qDebug() << "[StartupTimer] Widget constructor START";
    instance = this;
    installEventFilter(this);
    // 【自定义】应用启动早期初始化群信息管理器（在 core 启动 loadGroups 之前加载群记录，
    // 供启动时按 chat_id 重新加入 NGC 群）
    GroupInfoManager::init(settings.getPaths().getSettingsDirPath());
    MessageEditManager::init(settings.getPaths().getSettingsDirPath());
    const QString locale = settings.getTranslationInUse();
    Translator::translate(locale);
    qDebug() << "[StartupTimer] Widget constructor DONE, elapsed=" << ctorTimer.elapsed() << "ms";
}

void Widget::init()
{
    QElapsedTimer initTimer;
    initTimer.start();
    qDebug() << "[StartupTimer] Widget::init() START";

    ui->setupUi(this);
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID) && defined(QTOX_PLATFORM_EXT)
    // Some X11 window managers ignore Motif title-only hints. Draw the title bar
    // in the shared window component so the side and bottom decorations are gone.
    setProperty("qtoxLinuxTitleOnlyFrame", true);
    PopupWindowShape::apply(this, style);
#endif
    initSidebar();
    qDebug() << "[StartupTimer] Widget::init() ui->setupUi DONE, elapsed=" << initTimer.elapsed() << "ms";

    // 初始化窗口与任务栏图标（按设置决定默认深色或亮色）
    const QIcon initTaskbarIcon =
        renderTaskbarIcon(Status::Status::Offline, settings.getLightTrayIcon());
    setWindowIcon(initTaskbarIcon);
    QApplication::setWindowIcon(initTaskbarIcon);

    // Initialised once and early. Notifications can happen through system backends
    // before we initialise the tray icon (if that even ever happens).
    notifier = std::make_unique<DesktopNotify>(settings, this);
    notificationGenerator = std::make_unique<NotificationGenerator>(settings, &profile);
    connect(notifier.get(), &DesktopNotify::notificationClosed, notificationGenerator.get(),
            &NotificationGenerator::onNotificationActivated);
    // 【点击通知打开聊天】点击桌面通知后，统一跳转并打开发送者的聊天窗口
    connect(notifier.get(), &DesktopNotify::notificationClicked, this,
            &Widget::onNotificationClicked);

    timer = new QTimer();
    timer->start(1000);

    icon_size = 15;

    actionShow = new QAction(this);
    connect(actionShow, &QAction::triggered, this, &Widget::forceShow);

    // Preparing icons and set their size
    statusOnline = new QAction(this);
    statusOnline->setIcon(
        prepareIcon(Status::getIconPath(Status::Status::Online), icon_size, icon_size));
    connect(statusOnline, &QAction::triggered, this, &Widget::setStatusOnline);

    statusAway = new QAction(this);
    statusAway->setIcon(prepareIcon(Status::getIconPath(Status::Status::Away), icon_size, icon_size));
    connect(statusAway, &QAction::triggered, this, &Widget::setStatusAway);

    statusBusy = new QAction(this);
    statusBusy->setIcon(prepareIcon(Status::getIconPath(Status::Status::Busy), icon_size, icon_size));
    connect(statusBusy, &QAction::triggered, this, &Widget::setStatusBusy);

    actionLogout = new QAction(this);
    actionLogout->setIcon(prepareIcon(":/img/others/logout-icon.svg", icon_size, icon_size));

    actionQuit = new QAction(this);
#ifndef Q_OS_MACOS
    actionQuit->setMenuRole(QAction::QuitRole);
#endif

    actionQuit->setIcon(prepareIcon(style.getImagePath("rejectCall/rejectCall.svg", settings),
                                    icon_size, icon_size));
    connect(actionQuit, &QAction::triggered, this, &Widget::requestQuit);

    layout()->setContentsMargins(0, 0, 0, 0);

    profilePicture = new MaskablePixmapWidget(this, QSize(40, 40), ":/img/avatar_mask.svg");
    profilePicture->setPixmap(QPixmap(":/img/contact_dark.svg"));
    profilePicture->setClickable(true);
    profilePicture->setObjectName("selfAvatar");
    ui->myProfile->insertWidget(0, profilePicture);
    ui->myProfile->insertSpacing(1, 7);
    sidebar_->setProfileAvatar(profilePicture, ui->myProfile);

    // 搜索框右侧筛选按钮的菜单：上半部分=状态（全部/在线/离线），下半部分=排序（按名称/按活跃度）
    filterMenu = new QMenu(this);
    filterGroup = new QActionGroup(this);
    filterStatusGroup = new QActionGroup(this);
    filterDisplayGroup = new QActionGroup(this);

    // ── 状态筛选（在线/离线，为点击“筛选”功能新增）──
    filterStatusAllAction = new QAction(this);
    filterStatusAllAction->setCheckable(true);
    filterStatusAllAction->setChecked(true);
    filterStatusGroup->addAction(filterStatusAllAction);
    filterMenu->addAction(filterStatusAllAction);
    filterStatusOnlineAction = new QAction(this);
    filterStatusOnlineAction->setCheckable(true);
    filterStatusGroup->addAction(filterStatusOnlineAction);
    filterMenu->addAction(filterStatusOnlineAction);
    filterStatusOfflineAction = new QAction(this);
    filterStatusOfflineAction->setCheckable(true);
    filterStatusGroup->addAction(filterStatusOfflineAction);
    filterMenu->addAction(filterStatusOfflineAction);
    filterMenu->addSeparator();

    // ── 排序方式 ──
    filterDisplayName = new QAction(this);
    filterDisplayName->setCheckable(true);
    filterDisplayName->setChecked(true);
    filterDisplayGroup->addAction(filterDisplayName);
    filterMenu->addAction(filterDisplayName);
    filterDisplayActivity = new QAction(this);
    filterDisplayActivity->setCheckable(true);
    filterDisplayGroup->addAction(filterDisplayActivity);
    filterMenu->addAction(filterDisplayActivity);
    settings.getFriendSortingMode() == FriendListWidget::SortingMode::Name
        ? filterDisplayName->setChecked(true)
        : filterDisplayActivity->setChecked(true);

    // ── 范围分类（驱动顶部 好友/群组/全部 标签）──
    filterAllAction = new QAction(this);
    filterAllAction->setCheckable(true);
    filterGroup->addAction(filterAllAction);
    filterFriendsAction = new QAction(this);
    filterFriendsAction->setCheckable(true);
    filterGroup->addAction(filterFriendsAction);
    filterGroupsAction = new QAction(this);
    filterGroupsAction->setCheckable(true);
    filterGroup->addAction(filterGroupsAction);
    // 默认停留在「好友」分类
    filterFriendsAction->setChecked(true);

    // === 侧栏分类标签：全部 / 好友 / 群组（QQ 式分开管理） ===
    auto* chatListTabGroup = new QButtonGroup(this);
    for (auto* button : {ui->filterAllTab, ui->filterFriendsTab, ui->filterGroupsTab})
        style.applyCapsuleHover(button);
    chatListTabGroup->setExclusive(true);
    chatListTabGroup->addButton(ui->filterAllTab);
    chatListTabGroup->addButton(ui->filterFriendsTab);
    chatListTabGroup->addButton(ui->filterGroupsTab);
    // 点标签即触发对应过滤 action，QActionGroup::triggered 已连到 searchChats()
    connect(ui->filterAllTab, &QPushButton::clicked, this, [this]() { filterAllAction->trigger(); });
    connect(ui->filterFriendsTab, &QPushButton::clicked, this, [this]() { filterFriendsAction->trigger(); });
    connect(ui->filterGroupsTab, &QPushButton::clicked, this, [this]() { filterGroupsAction->trigger(); });
    // 在过滤菜单里切换时同步标签高亮
    connect(filterAllAction, &QAction::triggered, ui->filterAllTab, &QPushButton::setChecked);
    connect(filterFriendsAction, &QAction::triggered, ui->filterFriendsTab, &QPushButton::setChecked);
    connect(filterGroupsAction, &QAction::triggered, ui->filterGroupsTab, &QPushButton::setChecked);
    // "群组"标签上的未读角标（统计有未读的群组数）
    connect(chatListTabGroup, &QButtonGroup::buttonClicked, this, [this](QAbstractButton*) {
        if (isActiveWindow() && !isMinimized() && isChatroomVisible(activeChatroomWidget)) {
            activeChatroomWidget->resetEventFlags();
            activeChatroomWidget->updateStatusLight();
        }
        updateFriendTabBadge();
        updateGroupTabBadge();
    });
    groupTabBadge = new CountBadge(ui->filterGroupsTab);
    updateGroupTabBadge();
    // "好友"标签上的未读角标（统计有未读的好友数）
    friendTabBadge = new CountBadge(ui->filterFriendsTab);
    updateFriendTabBadge();
    const auto applyContactCategoryTabs = [this] {
        const bool hidden = settings.getContactCategoryTabsHidden();
        ui->chatListTabsContainer->setVisible(!hidden);
        if (hidden) {
            filterAllAction->setChecked(true);
        }

        // The settings signal is connected before the contact list is constructed.
        // Applying the visual state is safe here, but filtering must wait for that list.
        if (!chatListWidget) {
            return;
        }
        searchChats();
    };
    connect(&settings, &Settings::contactCategoryTabsHiddenChanged, this,
            [applyContactCategoryTabs](bool) { applyContactCategoryTabs(); });
    // 默认停留在「好友」分类（过滤在 chatListWidget 创建后应用）

    // 搜索框右侧状态/排序筛选按钮：显示当前状态筛选，点击弹出菜单（状态 + 排序）
    // 按钮外观随主题在 reloadTheme() 里设置（跟随不同主题变色 + 细高亮边框）
    ui->searchContactFilterBox->setMenu(filterMenu);
    ui->searchContactFilterBox->setToolTip(tr("筛选：状态与排序"));
    ui->searchContactFilterBox->show();

    core = &profile.getCore();

    remoteControlManager = std::make_unique<RemoteControlManager>(settings, core, core->getAv(), this);
    auto syncLocalScreenToPeer = [this](uint32_t friendId) {
        if (!remoteControlManager) {
            return;
        }
        const bool isScr = cameraSource.isScreenActive();
        const VideoMode cur = cameraSource.currentMode();
        QRect region;
        if (isScr) {
            if (cur.width > 0 && cur.height > 0) {
                region = QRect(cur.x, cur.y, cur.width, cur.height);
            } else if (const QScreen* primary = QGuiApplication::primaryScreen()) {
                const QRect geo = primary->geometry();
                const qreal dpr = primary->devicePixelRatio();
                region = QRect(qRound(geo.x() * dpr), qRound(geo.y() * dpr),
                               qMax(2, qRound(geo.width() * dpr) & ~1),
                               qMax(2, qRound(geo.height() * dpr) & ~1));
            }
        }
        remoteControlManager->setLocalScreenSharing(friendId, isScr, region);
    };
    connect(core->getAv(), &CoreAV::callRemoteControlReady, this,
            [this, syncLocalScreenToPeer](uint32_t friendId, bool video, bool outgoing) {
                if (!remoteControlManager) {
                    return;
                }
                activeRemoteCallFriends.insert(friendId);
                remoteControlManager->setFriendPublicKey(friendId, core->getFriendPublicKey(friendId));
                syncLocalScreenToPeer(friendId);
                remoteControlManager->onCallStarted(friendId, video, outgoing);
            });
    connect(&cameraSource, &CameraSource::deviceOpened, this, [this, syncLocalScreenToPeer]() {
        for (uint32_t friendId : std::as_const(activeRemoteCallFriends)) {
            syncLocalScreenToPeer(friendId);
        }
    });
    connect(core->getAv(), &CoreAV::avEnd, this, [this](uint32_t friendId, bool) {
        activeRemoteCallFriends.remove(friendId);
        if (remoteControlManager) {
            remoteControlManager->onCallEnded(friendId);
        }
        if (floatingRemoteStopBanner && activeControlledFriendId == friendId) {
            floatingRemoteStopBanner->hide();
            activeControlledFriendId = std::numeric_limits<uint32_t>::max();
        }
    });
    connect(remoteControlManager.get(), &RemoteControlManager::controlPromptRequested, this,
            &Widget::onRemoteControlPromptRequested);
    connect(remoteControlManager.get(), &RemoteControlManager::passcodeControlPromptNeeded, this,
            [this](uint32_t friendId) {
                if (!remoteControlManager) {
                    return;
                }
                bool ok = false;
                const QString code = QInputDialog::getText(
                    this, tr("输入协助口令"), tr("对方已开启远程控制口令保护，请输入协助口令："),
                    QLineEdit::Normal, QString(), &ok);
                if (ok && !code.trimmed().isEmpty()) {
                    remoteControlManager->requestControl(friendId, code.trimmed(), false);
                }
            });
    connect(remoteControlManager.get(), &RemoteControlManager::controlledStateChanged, this,
            &Widget::onRemoteControlledStateChanged);

    // 【自定义】懒加载兜底：来电统一走 Widget 层转发。窗口未建时（懒加载）先 ensureFriendForm 现建再转发，
    // 避免丢失来电。窗口已存在时由 ChatForm 自身的 avStart/avEnd 处理进行中状态（avInvite 已改为仅此路由）
    connect(core->getAv(), &CoreAV::avInvite, this, &Widget::onRouteAvInvite);

    chatManager = std::make_unique<ChatManager>(profile, settings, *friendList, *conferenceList,
                                                contentDialogManager.get(), this);
    qDebug() << "[StartupTimer] Widget::init() chatManager created, elapsed=" << initTimer.elapsed() << "ms";
    connect(chatManager.get(), &ChatManager::friendAdded, this, &Widget::onFriendModelAdded);
    connect(chatManager.get(), &ChatManager::conferenceAdded, this, &Widget::onConferenceModelAdded);
    connect(chatManager.get(), &ChatManager::conferenceNeedsName, this, &Widget::onConferenceNeedsName);
    // 【自定义】自己掉线重连回群时，通知对应聊天窗口触发离线消息补发
    connect(chatManager.get(), &ChatManager::conferenceRejoined, this,
            [this](const ConferenceId& conferenceId) {
                auto it = conferenceForms.find(conferenceId);
                if (it != conferenceForms.end() && it.value() != nullptr) {
                    it.value()->onConferenceRejoined(conferenceId);
                }
            });

    chatListWidget =
        new FriendListWidget(*core, this, settings, style, *messageBoxManager, *friendList,
                             *conferenceList, profile, settings.getConferencePosition());
    qDebug() << "[StartupTimer] Widget::init() chatListWidget created, elapsed=" << initTimer.elapsed() << "ms";
    connect(chatListWidget, &FriendListWidget::searchCircle, this, &Widget::searchCircle);
    connect(sidebar_, &SidebarContainer::avatarOnlyChanged, chatListWidget, &FriendListWidget::setAvatarOnly);
    chatListWidget->setAvatarOnly(sidebar_->isAvatarOnly());
    connect(chatListWidget, &FriendListWidget::connectCircleWidget, this, &Widget::connectCircleWidget);
    ui->friendList->setWidget(chatListWidget);
    ui->friendList->setLayoutDirection(Qt::LeftToRight); // 【修复】联系人列表贴左对齐
    ui->friendList->setContextMenuPolicy(Qt::CustomContextMenu);
    applyContactCategoryTabs();
    // 应用默认「好友」分类过滤（隐藏群组），与默认勾选标签一致
    searchChats();

    ui->statusLabel->setEditable(true);

    auto* statusButtonMenu = new QMenu(ui->statusButton);
    statusButtonMenu->addAction(statusOnline);
    statusButtonMenu->addAction(statusAway);
    statusButtonMenu->addAction(statusBusy);
    ui->statusButton->setMenu(statusButtonMenu);

    // disable proportional scaling
    ui->mainSplitter->setStretchFactor(0, 0);
    ui->mainSplitter->setStretchFactor(1, 1);
    ui->mainSplitter->setCollapsible(0, false);
    if (ui->mainSplitter->count() > 1) ui->mainSplitter->setCollapsible(1, false);
    // 只保留一像素分界线，Qt 会自动扩展细分隔条的鼠标拖拽区域。
    ui->mainSplitter->setHandleWidth(1);

    onStatusSet(Status::Status::Offline);

    // Disable some widgets until we're connected to the DHT
    ui->statusButton->setEnabled(false);

    style.setThemeColor(settings.getThemeColor(), settings.getThemeColor());
    // 【自定义】启动时应用用户自定义的气泡背景色，并在设置变更时即时重绘
    connect(&settings, &Settings::bubbleIncomingColorChanged, this,
            &Widget::applyBubbleColorOverride);
    connect(&settings, &Settings::bubbleOutgoingColorChanged, this,
            &Widget::applyBubbleColorOverride);
    connect(&settings, &Settings::bubbleIncomingTextColorChanged, this,
            &Widget::applyBubbleColorOverride);
    connect(&settings, &Settings::bubbleOutgoingTextColorChanged, this,
            &Widget::applyBubbleColorOverride);
    applyBubbleColorOverride();
    const QString getImagePath(const QString& filename, const Settings& settings);

    CoreFile* coreFile = core->getCoreFile();
    filesForm = new FilesForm(*coreFile, settings, style, *messageBoxManager, *friendList);
    sharedFileManager = std::make_unique<SharedFileManager>(settings, core, coreFile, this);
    sharedCabinetForm = new SharedCabinetForm(*sharedFileManager, settings, style, *friendList);
    connect(sharedCabinetForm, &SharedCabinetForm::downloadStarted, this, &Widget::onTransferClicked);
    addFriendForm = new AddFriendForm(core->getSelfId(), settings, style, *messageBoxManager, *core);
    conferenceInviteForm = new ConferenceInviteForm(settings, style, *core);
    qDebug() << "[StartupTimer] Widget::init() forms created, elapsed=" << initTimer.elapsed() << "ms";

    updateCheck = std::make_unique<UpdateCheck>(settings);
#ifdef Q_OS_ANDROID
    connect(qGuiApp,&QGuiApplication::applicationStateChanged,updateCheck.get(),[this](Qt::ApplicationState state){if(state==Qt::ApplicationActive)updateCheck->checkForUpdateSilently();});
    QTimer::singleShot(1500,updateCheck.get(),&UpdateCheck::checkForUpdateSilently);
#endif
    connect(updateCheck.get(), &UpdateCheck::updateAvailable, this, &Widget::onUpdateAvailable);
    connect(updateCheck.get(), &UpdateCheck::upToDate, this, [this] { navRailCtrl_->setSettingsUpdateAvailable(false); });
    connect(updateCheck.get(), &UpdateCheck::updateChannelChanged, this, [this] {
        lastNotifiedUpdateVersion.clear();
        skipUpdateDialog = false;
        navRailCtrl_->setSettingsUpdateAvailable(false);
    });

    // 安卓不创建桌面安装器的提醒窗口。
#ifndef Q_OS_ANDROID
    // 创建更新提醒弹窗
    updateDialog = std::make_unique<UpdateDialog>(style, this);
    connect(updateDialog.get(), &UpdateDialog::downloadUpdateRequested, this, [this]() {
        showUpdateDownloadProgress();
    });
    connect(updateDialog.get(), &UpdateDialog::remindLaterRequested, this, [this]() {
        skipUpdateDialog = true;
        const QString reminderVersion = lastNotifiedUpdateVersion;
        // 2小时后再提醒
        QTimer::singleShot(2 * 60 * 60 * 1000, this, [this, reminderVersion]() {
            if (lastNotifiedUpdateVersion != reminderVersion) return;
            lastNotifiedUpdateVersion.clear();
            skipUpdateDialog = false;
            updateCheck->checkForUpdate();
        });
    });
    connect(updateDialog.get(), &UpdateDialog::skipRequested, this, [this]() {
        skipUpdateDialog = true;
    });

#endif
    settingsWidget = new SettingsWidget(*updateCheck, audio, core, *smileyPack, cameraSource,
                                        settings, style, *messageBoxManager, profile, this);
    qDebug() << "[StartupTimer] Widget::init() settingsWidget created, elapsed=" << initTimer.elapsed() << "ms";
    // 用户在设置页点下载更新后，解除主界面设置齿轮的爆红提示
    connect(settingsWidget, &SettingsWidget::updateDownloadStarted, this,
            &Widget::onUpdateDownloadStarted);
    // 下载完成后，主界面设置齿轮恢复爆红："已下载待重启安装"
    connect(settingsWidget, &SettingsWidget::updateDownloadFinished, this,
            &Widget::onUpdateDownloadFinished);
    // 不在启动时立即联网检查更新：仅保留后台定时检测（用于有新版本时主动提醒）
    // 与"关于->检查更新"按钮的手动检测，避免一启动就显示"检查失败，点击重试"。
    // 但为让有新版本时尽早提醒，启动后延迟 30 秒做一次静默后台探测：
    // 成功发现新版本照样爆红提醒；检查失败/无新版本都不打扰用户（静默路径不触发 updateCheckFailed）。
    QTimer::singleShot(30 * 1000, this, [this]() {
        updateCheck->checkForUpdateSilently();
    });


    // 中继列表按需构建，不阻塞登录首帧。

    // 详情页由已有的首次打开入口创建，启动时不构建未使用的页面。

    profileInfo = new ProfileInfo(core, &profile, settings, nexus);
    profileForm = new ProfileForm(profileInfo, settings, style, *messageBoxManager);


    // connect logout tray menu action
    connect(actionLogout, &QAction::triggered, profileForm, &ProfileForm::onLogoutClicked);

    connect(&profile, &Profile::selfAvatarChanged, profileForm, &ProfileForm::onSelfAvatarLoaded);
    // 头像可能在未读消息之后才到达；刷新正在闪动的托盘图标，避免缓存旧的占位头像。
    connect(&profile, &Profile::friendAvatarChanged, this, [this](const ToxPk&, const QPixmap&) {
        if (trayFlashing_) updateTrayForUnread();
    });
    connect(&profile, &Profile::friendAvatarRemoved, this, [this](const ToxPk&) {
        if (trayFlashing_) updateTrayForUnread();
    });

    connect(coreFile, &CoreFile::fileReceiveRequested, this, &Widget::onFileReceiveRequested);
    connect(profilePicture, &MaskablePixmapWidget::clicked, this, &Widget::showProfile);
    connect(ui->nameLabel, &CroppingLabel::clicked, this, &Widget::showProfile);
    connect(ui->statusLabel, &CroppingLabel::editFinished, this, &Widget::onStatusMessageChanged);
    connect(ui->mainSplitter, &QSplitter::splitterMoved, this, &Widget::onSplitterMoved);
    connect(addFriendForm, &AddFriendForm::friendRequested, this, &Widget::friendRequested);
#ifdef Q_OS_ANDROID
    connect(core,&Core::requestSent,this,[this]{
        if(!addFriendForm->isShown())return;
        addFriendForm->finishMobileRequest();
        onMobileBackClicked();handleMobileNavClick(PAGE_FRIENDS);
    });
    connect(core, &Core::friendAdded, this, [this](uint32_t, const ToxPk&) {
        if (!addFriendForm->isShown()) return;
        QTimer::singleShot(0, this, [this] { onMobileBackClicked(); handleMobileNavClick(PAGE_FRIENDS); });
    });
    connect(core,&Core::emptyConferenceCreated,this,[this]{
        if(!conferenceInviteForm->isShown())return;
        QTimer::singleShot(0,this,[this]{onMobileBackClicked();mobileContacts->setFilter(0);handleMobileNavClick(PAGE_CHATS);});
    });
#endif

    /* 【修复】原来直接连到 Core::createConference，信号带的还是老协议的
     * uint8_t 类型参数（建群时被丢弃）。现改为携带真正生效的建群选项。 */
    connect(conferenceInviteForm, &ConferenceInviteForm::conferenceCreate, this,
            [this](Group::Privacy privacy, const QString& password, uint16_t peerLimit,
                   const QString& name) {
                core->createConference(privacy, password, peerLimit, name);
            });
    // 添加好友后自动切到「好友」标签；创建群聊后自动切到「群组」标签；
    // 若用户已隐藏分类标签（混排全部联系人），则保持「全部」不切换，避免好友/群聊被隐藏。
    connect(addFriendForm, &AddFriendForm::friendRequested, this, [this]() {
        if (!settings.getContactCategoryTabsHidden()) filterFriendsAction->trigger();
    });
    connect(conferenceInviteForm, &ConferenceInviteForm::conferenceCreate, this, [this]() {
        if (!settings.getContactCategoryTabsHidden()) filterGroupsAction->trigger();
    });
    connect(timer, &QTimer::timeout, this, &Widget::onUserAwayCheck);
    connect(timer, &QTimer::timeout, this, &Widget::onEventIconTick);
    connect(timer, &QTimer::timeout, this, &Widget::onTryCreateTrayIcon);
    connect(ui->searchContactText, &QLineEdit::textChanged, this, &Widget::searchChats);
    // 搜索框左侧放大镜图标
    ui->searchContactText->addAction(
        QIcon(QStringLiteral(":/themes/default/chatForm/menuSearch.svg")),
        QLineEdit::LeadingPosition);
    connect(filterGroup, &QActionGroup::triggered, this, &Widget::searchChats);
    connect(filterStatusGroup, &QActionGroup::triggered, this, &Widget::searchChats);
    connect(filterDisplayGroup, &QActionGroup::triggered, this, &Widget::changeDisplayMode);
    connect(ui->friendList, &QWidget::customContextMenuRequested, this, &Widget::friendListContextMenu);

    // NOTE: Order of these signals as well as the use of QueuedConnection is important!
    // Qt::AutoConnection, signals emitted from the same thread as Widget will
    // be serviced before other signals. This is a problem when we have tight
    // calls between file control and file info callbacks.
    //
    // File info callbacks are called from the core thread and will use
    // QueuedConnection by default, our control path can easily end up on the
    // same thread as widget. This can result in the following behavior if we
    // are not careful
    //
    // * File data is received
    // * User presses pause at the same time
    // * Pause waits for data receive callback to complete (and emit fileTransferInfo)
    // * Pause is executed and emits fileTransferPaused
    // * Pause signal is handled by Qt::DirectConnection
    // * fileTransferInfo signal is handled after by Qt::QueuedConnection
    //
    // This results in stale file state! In these conditions if we are not
    // careful toxcore will think we are paused but our UI will think we are
    // resumed, because the last signal they got was a transmitting file info
    // signal!
    connect(coreFile, &CoreFile::fileTransferInfo, this, &Widget::dispatchFile, Qt::QueuedConnection);
    connect(coreFile, &CoreFile::fileSendStarted, this, &Widget::dispatchFile, Qt::QueuedConnection);
    connect(coreFile, &CoreFile::fileReceiveRequested, this, &Widget::dispatchFile,
            Qt::QueuedConnection);
    connect(coreFile, &CoreFile::fileTransferAccepted, this, &Widget::dispatchFile,
            Qt::QueuedConnection);
    connect(coreFile, &CoreFile::fileTransferCancelled, this, &Widget::dispatchFile,
            Qt::QueuedConnection);
    connect(coreFile, &CoreFile::fileTransferFinished, this, &Widget::dispatchFile,
            Qt::QueuedConnection);
    connect(coreFile, &CoreFile::fileTransferPaused, this, &Widget::dispatchFile, Qt::QueuedConnection);
    auto forwardSharedDownload = [this](ToxFile file) {
        if (filesForm && file.direction == ToxFile::RECEIVING) {
            filesForm->onFileUpdated(file);
        }
    };
    connect(coreFile, &CoreFile::sharedFileTransferInfo, this, forwardSharedDownload, Qt::QueuedConnection);
    connect(coreFile, &CoreFile::sharedFileTransferFinished, this, forwardSharedDownload, Qt::QueuedConnection);
    connect(coreFile, &CoreFile::sharedFileTransferCancelled, this, forwardSharedDownload, Qt::QueuedConnection);
    connect(coreFile, &CoreFile::fileTransferRemotePausedUnpaused, this,
            &Widget::dispatchFileWithBool, Qt::QueuedConnection);
    connect(coreFile, &CoreFile::fileTransferBrokenUnbroken, this, &Widget::dispatchFileWithBool,
            Qt::QueuedConnection);
    connect(coreFile, &CoreFile::fileSendFailed, this, &Widget::dispatchFileSendFailed,
            Qt::QueuedConnection);
    // 群聊文件传输信号
    // 【自定义修改】接收请求不再直接弹保存框，改为写入群聊聊天记录，由 FileTransferWidget
    // 让接收方自行选择接收/保存（与单聊一致）
    connect(coreFile, &CoreFile::conferenceFileReceiveRequested, this, &Widget::dispatchConferenceFile,
            Qt::QueuedConnection);
    connect(coreFile, &CoreFile::conferenceFileTransferFinished, this, &Widget::dispatchConferenceFile,
            Qt::QueuedConnection);
    connect(coreFile, &CoreFile::conferenceFileTransferCancelled, this, &Widget::dispatchConferenceFile,
            Qt::QueuedConnection);
    connect(coreFile, &CoreFile::conferenceFileTransferInfo, this, &Widget::dispatchConferenceFile,
            Qt::QueuedConnection);
    connect(coreFile, &CoreFile::conferenceFileSendFailed, this, [this](uint32_t conferenceId,
                                                                         const QString& fname) {
        const ConferenceId persistentId = core->getConferencePersistentId(conferenceId);
        auto formIt = conferenceForms.find(persistentId);
        if (formIt != conferenceForms.end()) {
            formIt->data()->addSystemInfoMessage(QDateTime::currentDateTime(),
                                                 SystemMessageType::fileSendFailed, {fname});
        }
    }, Qt::QueuedConnection);
    connect(coreFile, &CoreFile::conferenceFileSizeLimitExceeded, this,
            [this](uint32_t, const QString& fname, qint64) {
        QMessageBox::warning(
            this, tr("群组文件过大"),
            tr("文件“%1”超过群组 1 MB 限制。群组传送大文件容易造成通道拥堵，"
               "请走单聊发送，或通过文件共享柜发送。")
                .arg(fname));
    }, Qt::QueuedConnection);
    // === 管理员系统信号 ===
    connect(coreFile, &CoreFile::conferenceAdminSet, this,
            [this](uint32_t conferenceId, uint32_t peerId, const ToxPk& targetPk, bool isAdmin) {
        const ConferenceId persistentId = core->getConferencePersistentId(conferenceId);
        Conference* conference = conferenceList->findConference(persistentId);
        if (conference == nullptr) return;
        // 管理员身份以自定义管理员列表为准（发送者需是群主或管理员才能设置）。
        // 群主身份取 toxcore Founder 权威值，普通成员端也能正确放行群主发来的设置指令。
        const ToxPk senderPk = core->getConferencePeerPk(conferenceId, peerId);
        const uint32_t senderNum = core->getConferencePeerNumber(conferenceId, senderPk);
        const bool senderIsFounder = (senderNum != UINT32_MAX)
            && core->getGroupPeerRole(conferenceId, senderNum) == TOX_GROUP_ROLE_FOUNDER;
        if (!senderIsFounder && !conference->isAdmin(senderPk)) {
            qWarning() << "管理员设置: 非管理员" << senderPk.toString() << "尝试设置管理员";
            return;
        }
        conference->applyAdminUpdate(targetPk, isAdmin);
    }, Qt::QueuedConnection);
    // NOTE: We intentionally do not connect the fileUploadFinished and fileDownloadFinished signals
    // because they are duplicates of fileTransferFinished.
    // NOTE: We don't hook up the fileNameChanged signal since it is only emitted before a fileReceiveRequest.
    // We get the initial request with the sanitized name so there is no work for us to do

    // keyboard shortcuts
    auto* const quitShortcut = new QShortcut(Qt::CTRL | Qt::Key_Q, this);
    connect(quitShortcut, &QShortcut::activated, qApp, &QApplication::quit);
    new QShortcut(Qt::CTRL | Qt::SHIFT | Qt::Key_Tab, this, this, &Widget::previousChat);
    new QShortcut(Qt::CTRL | Qt::Key_Tab, this, this, &Widget::nextChat);
    new QShortcut(Qt::CTRL | Qt::Key_PageUp, this, this, &Widget::previousChat);
    new QShortcut(Qt::CTRL | Qt::Key_PageDown, this, this, &Widget::nextChat);
    new QShortcut(Qt::Key_F11, this, this, &Widget::toggleFullScreen);

    // 【自定义】全局热键 Ctrl+Alt+Q：任何情况下呼出主窗口
    if (settings.getGlobalHotkeyEnabled()) {
        registerGlobalHotkey();
    }
    connect(&settings, &Settings::globalHotkeyEnabledChanged, this, [this](bool enabled) {
        if (enabled) {
            registerGlobalHotkey();
        } else {
            unregisterGlobalHotkey();
        }
    });

    // 【自定义】深色/浅色主题自动切换（跟随系统或按自定义时段）
    autoThemeSwitcher = std::make_unique<AutoThemeSwitcher>(settings, style, this);

    // 【自定义】自动清理：启动时清理一次，之后每天检测一次
    autoCleanupTimer = new QTimer(this);
    autoCleanupTimer->setInterval(24 * 60 * 60 * 1000);
    connect(autoCleanupTimer, &QTimer::timeout, this, &Widget::runAutoCleanup);
    connect(&settings, &Settings::autoCleanupSettingsChanged, this, &Widget::runAutoCleanup);
    autoCleanupTimer->start();
    runAutoCleanup();

    // 【自定义】截屏保护（Windows 2004+）：主窗口从截图/录屏中排除
    applyScreenshotProtection();
    connect(&settings, &Settings::screenshotProtectionChanged, this,
            [this](bool) { applyScreenshotProtection(); });

#ifdef Q_OS_MAC
    QMenuBar* globalMenu = nexus.globalMenuBar;
    QAction* windowMenu = nexus.windowMenu->menuAction();
    QAction* viewMenu = nexus.viewMenu->menuAction();
    QAction* frontAction = nexus.frontAction;

    fileMenu = globalMenu->insertMenu(viewMenu, new QMenu(this));

    editProfileAction = fileMenu->menu()->addAction(QString());
    connect(editProfileAction, &QAction::triggered, this, &Widget::showProfile);

    changeStatusMenu = fileMenu->menu()->addMenu(QString());
    fileMenu->menu()->addAction(changeStatusMenu->menuAction());
    changeStatusMenu->addAction(statusOnline);
    changeStatusMenu->addSeparator();
    changeStatusMenu->addAction(statusAway);
    changeStatusMenu->addAction(statusBusy);

    fileMenu->menu()->addSeparator();
    logoutAction = fileMenu->menu()->addAction(QString());
    connect(logoutAction, &QAction::triggered, this, [this]() { nexus.showLogin(); });

    editMenu = globalMenu->insertMenu(viewMenu, new QMenu(this));
    editMenu->menu()->addSeparator();

    viewMenu->menu()->insertMenu(nexus.fullScreenAction, filterMenu);
    viewMenu->menu()->insertSeparator(nexus.fullScreenAction);

    contactMenu = globalMenu->insertMenu(windowMenu, new QMenu(this));

    addContactAction = contactMenu->menu()->addAction(QString());
    connect(addContactAction, &QAction::triggered, this, &Widget::onAddClicked);

    nextConversationAction = new QAction(this);
    nexus.windowMenu->insertAction(frontAction, nextConversationAction);
    nextConversationAction->setShortcut(QKeySequence::SelectNextPage);
    connect(nextConversationAction, &QAction::triggered, this, [this]() {
        if (contentDialogManager->current() == QApplication::activeWindow())
            contentDialogManager->current()->cycleChats(true);
        else if (QApplication::activeWindow() == this)
            cycleChats(true);
    });

    previousConversationAction = new QAction(this);
    nexus.windowMenu->insertAction(frontAction, previousConversationAction);
    previousConversationAction->setShortcut(QKeySequence::SelectPreviousPage);
    connect(previousConversationAction, &QAction::triggered, this, [this] {
        if (contentDialogManager->current() == QApplication::activeWindow())
            contentDialogManager->current()->cycleChats(false);
        else if (QApplication::activeWindow() == this)
            cycleChats(false);
    });

    windowMenu->menu()->insertSeparator(frontAction);

    QAction* preferencesAction = viewMenu->menu()->addAction(QString());
    preferencesAction->setMenuRole(QAction::PreferencesRole);
    connect(preferencesAction, &QAction::triggered, this, &Widget::onShowSettings);

    QAction* aboutAction = viewMenu->menu()->addAction(QString());
    aboutAction->setMenuRole(QAction::AboutRole);
    connect(aboutAction, &QAction::triggered, this, [this]() {
        onShowSettings();
        settingsWidget->showAbout();
    });

    auto* dockChangeStatusMenu = new QMenu(tr("状态"), this);
    dockChangeStatusMenu->addAction(statusOnline);
    statusOnline->setIconVisibleInMenu(true);
    dockChangeStatusMenu->addSeparator();
    dockChangeStatusMenu->addAction(statusAway);
    dockChangeStatusMenu->addAction(statusBusy);
    nexus.dockMenu->addAction(dockChangeStatusMenu->menuAction());

    connect(this, &Widget::windowStateChanged, &nexus, &Nexus::onWindowStateChanged);
#endif

    contentLayout = nullptr;
    onSeparateWindowChanged(settings.getSeparateWindow(), false);


    if (contentLayout != nullptr) {
        showHomePage();
    }

    // 【自定义修复】先让 doReloadTheme/updateIcons 应用样式表，再恢复窗口几何，
    // 避免样式表变更触发 Qt 布局重算覆盖 restoreGeometry 的尺寸
    doReloadTheme();
    qDebug() << "[StartupTimer] init: reloadTheme returned, calling updateIcons";
    updateIcons();
    qDebug() << "[StartupTimer] init: updateIcons returned, calling retranslateUi";
    retranslateUi();
    qDebug() << "[StartupTimer] init: retranslateUi returned, calling registerHandler";
    Translator::registerHandler([this] { retranslateUi(); }, this);
    qDebug() << "[StartupTimer] Widget::init() reloadTheme/updateIcons/retranslateUi DONE, elapsed=" << initTimer.elapsed() << "ms";

#ifndef Q_OS_ANDROID
    // 【组件化】几何控制器在此接管：init 期间禁止保存几何，等布局稳定后由组件放行。
    if (geomController_ == nullptr) {
        geomController_ = new WindowGeometryController(this, this);
    }
    qDebug() << "[StartupTimer] init: geomController created, restoring geometry";

    // 【Signal 方式】从保存的整数恢复窗口几何，不走 Qt 的 restoreGeometry() QByteArray
    QByteArray geom = settings.getWindowGeometry();
    WindowGeometryController::traceGeometry(this, QStringLiteral("读取主界面记忆=%1").arg(QString::fromLatin1(geom.toHex())));
    bool geomRestored = false;
    QRect savedGeo; // 用于越界兜底后恢复

    if (geom.size() == 17) { // 4*int32 + 1*uint8 = 17 bytes
        QDataStream stream(&geom, QIODevice::ReadOnly);
        qint32 px = 0, py = 0, pw = 0, ph = 0;
        quint8 maximized = 0;
        stream >> px >> py >> pw >> ph >> maximized;
        // 越界兜底：窗口是否与任一屏幕可视区相交
        const QRect winGeo(px, py, pw, ph);
        const QList<QScreen*> screens = QGuiApplication::screens();
        bool onScreen = false;
        for (const QScreen* screen : screens) {
            if (screen == nullptr) continue;
            if (screen->availableGeometry().intersects(winGeo)) {
                onScreen = true;
                break;
            }
        }
        if (stream.status() == QDataStream::Ok && pw > 0 && ph > 0) {
            const QRect restored = WindowGeometryController::reachableGeometryFor(
                this, QRect(QPoint(px, py), QSize(pw, ph).expandedTo(minimumSize())));
            resize(restored.size());
            move(restored.topLeft());
            geomRestored = true;
            savedGeo = QRect(pos(), size());
            qDebug() << "[WindowGeom] init: restored" << pw << "x" << ph
                     << "+" << px << "+" << py << " maximized=" << maximized;
        } else {
            qWarning() << "[WindowGeom] init: saved geom off-screen or too small,"
                       << "geo=" << winGeo << "onScreen=" << onScreen;
            ErrorLog::record(QStringLiteral("window_geom_restore"),
                             QStringLiteral("saved geometry off-screen or too small, fell back to default"),
                             2,
                             QStringLiteral("saved=%1x%2+%3+%4 onScreen=%5 screens=%6")
                                 .arg(pw).arg(ph).arg(px).arg(py).arg(onScreen).arg(screens.size()));
        }
    } else if (!geom.isEmpty()) {
        qWarning() << "[WindowGeom] init: geom data too small, size=" << geom.size();
    }

    // 旧版 QByteArray 格式兼容：如果新版整数格式恢复失败，尝试旧版 restoreGeometry()
    if (!geomRestored && !geom.isEmpty() && geom.size() != 17) {
        qDebug() << "[WindowGeom] init: trying legacy restoreGeometry, geom.size=" << geom.size();
        restoreGeometry(geom);
        if (size().width() >= minimumWidth() && size().height() >= minimumHeight()) {
            geomRestored = true;
            savedGeo = QRect(pos(), size());
        }
    }

    // 最终兜底：无记忆数据或恢复失败，居中默认尺寸
    if (!geomRestored) {
        const QRect screenGeom = QGuiApplication::primaryScreen()->availableGeometry();
        const int w = qMin(1100, screenGeom.width() - 80);
        const int h = qMin(750, screenGeom.height() - 80);
        resize(w, h);
        move(screenGeom.center() - rect().center());
        savedGeo = QRect(x(), y(), w, h);
        qDebug() << "[WindowGeom] init: using default size" << w << "x" << h;
    }

    // 恢复窗口状态（工具栏位置等）
    restoreState(settings.getWindowState());
    qDebug() << "[WindowGeom] init: after restoreState: size=" << width() << "x" << height()
             << " pos=" << x() << "," << y();
    setMinimumSize(800, 500);
    // 主窗口下限独立于内部字号；设置页等内容空间不足时在容器内滚动。
    ui->centralwidget->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    ui->centralwidget->layout()->setSizeConstraint(QLayout::SetNoConstraint);
    qDebug() << "[WindowGeom] init: after setMinimumSize(800,500): size=" << width() << "x" << height()
             << " pos=" << x() << "," << y();

    // 记录最终窗口位置/尺寸，供splitter timer恢复
    const QSize savedSize = savedGeo.size().expandedTo(minimumSize());
    const int savedW = savedSize.width();
    const int savedH = savedSize.height();
    const int savedX = savedGeo.x();
    const int savedY = savedGeo.y();
    qDebug() << "[WindowGeom] init: final size=" << savedW << "x" << savedH
             << " pos=" << savedX << "," << savedY;

    SplitterRestorer restorer(ui->mainSplitter, SidebarContainer::kTotalWidth);
    restorer.restore(settings.getSplitterState(), size());

    // 【自定义修改】构造期 QSplitter 尚未布局，此时 setSizes 会在首次显示时被 QSplitter
    // 重新分配，导致侧栏被撑得异常宽、挤占右侧聊天区。
    // 【消除启动黑白闪】这里原本用 QTimer::singleShot(0) 推迟到下一轮事件循环，但
    // Nexus::showMainGUI() 在 init() 返回后立即 show()，首次上屏时 splitter 未恢复、
    // 窗口还是 sizeHint(500x194) 且 centralwidget 高度为 0，DWM 合成出一大片未绘制
    // 区域（侧栏黑、右侧聊天区白）。setupUi 已完成、splitter 已可用，这里改同步执行。
    {
        const int sideWidth = settings.getFriendPanelWidth() + qRound(SidebarContainer::kRailWidth * Style::uiScaleFactor());
        const int handleWidth = ui->mainSplitter->handleWidth();
        const int splitterWidth = qMax(sideWidth + handleWidth, ui->mainSplitter->width());
        ui->mainSplitter->setSizes({sideWidth, splitterWidth - sideWidth - handleWidth});
        ui->mainSplitter->setStretchFactor(0, 0);
        ui->mainSplitter->setStretchFactor(1, 1);
        ui->mainSplitter->setCollapsible(0, false);
        if (ui->mainSplitter->count() > 1) ui->mainSplitter->setCollapsible(1, false);

        // 【自定义】splitter布局完成后立即恢复用户窗口尺寸，避免延迟跳动
        resize(savedW, savedH);
        move(savedX, savedY);

        // 【组件化】把恢复出来的几何交给控制器作为唯一真值，并进入启动宽限期。
        // 宽限期内控制器拒绝一切程序主动改动，避免 layout 未完成时把窗口压塌。
        geomController_->onStartup(QRect(savedX, savedY, savedW, savedH));
        qDebug() << "[WindowGeom] splitterDone: controller onStartup" << savedW << "x" << savedH
                 << "+" << savedX << "+" << savedY;
    }

    // 页面放大后由内部滚动承接，只保留主窗口本身的基础尺寸下限。
    if (profileForm != nullptr) {
        updateMainWindowMinimumWidth();
    }

#endif

    friendRequestsButton = nullptr;

    friendRequestsButton = nullptr;
    conferenceInvitesButton = nullptr;
    unreadConferenceInvites = 0;

    connect(addFriendForm, &AddFriendForm::friendRequested, this, &Widget::friendRequestsUpdate);
    connect(addFriendForm, &AddFriendForm::friendRequestsSeen, this, &Widget::friendRequestsUpdate);
    connect(addFriendForm, &AddFriendForm::friendRequestAccepted, this, &Widget::friendRequestAccepted);
    connect(conferenceInviteForm, &ConferenceInviteForm::conferenceInvitesSeen, this,
            &Widget::conferenceInvitesClear);
    connect(conferenceInviteForm, &ConferenceInviteForm::conferenceInviteAccepted, this,
            &Widget::onConferenceInviteAccepted);


    // settings
    connect(&settings, &Settings::showSystemTrayChanged, this, &Widget::onSetShowSystemTray);
    connect(&settings, &Settings::lightTrayIconChanged, this, &Widget::updateIcons);
#ifndef QT_NO_SESSIONMANAGER
    connect(qApp, &QGuiApplication::commitDataRequest, this,
            [this](QSessionManager&) { explicitQuit_ = true; });
#endif
    connect(&settings, &Settings::notifyChanged, this, [this](bool) { updateTrayForUnread(); });
    connect(&settings, &Settings::incomingCallSoundChanged, this, [this](bool enabled) {
        // 关闭开关时立即停止来电铃声，不触碰正在进行的通话音频。
        if (!enabled && incomingCallRinging) {
            callNotification.reset();
            incomingCallRinging = false;
        }
    });
    connect(&settings, &Settings::separateWindowChanged, this, &Widget::onSeparateWindowClicked);
    connect(&settings, &Settings::compactLayoutChanged, chatListWidget,
            &FriendListWidget::onCompactChanged);
    connect(&settings, &Settings::conferencePositionChanged, chatListWidget,
            &FriendListWidget::onConferencePositionChanged);

    // Style already coalesces requests; update the window in the same refresh
    // as its children so a frame cannot mix the old and new themes.
    connect(&style, &Style::themeReload, this, &Widget::doReloadTheme);

#ifdef Q_OS_ANDROID
    // Mobile: never show system tray, set up mobile layout
    setupMobileUI();
    doReloadTheme();
#else
    // 几何和分栏先恢复，再恢复整个侧栏的显隐，避免后续恢复把折叠状态覆盖。
    sidebar_->setCollapsed(settings.getSidebarCollapsed(), true);
    // 【消除启动黑闪/白闪】此处原本是 show() + forceShow() + 1500/3000ms 两个
    // 补偿定时器，导致窗口在 Nexus::showMainGUI() 的 setEnabled(false) 保护之前
    // 就被抢先显示：原生 HWND 已经上屏，但 Qt 一帧都还没画，DWM 拿未初始化的
    // 表面去合成 —— 侧栏露出未绘制表面(黑)、聊天区露出窗口类背景刷(白)，随后
    // 首帧才画成深色主题，肉眼就是"进入主界面那一刹那黑白闪一下"。
    // 埋点实测(上次运行)：init 内 forceShow 在 t=3261ms 让窗口 SHOW，而 nexus 的
    // show() 迟到了 t=4200ms，首帧 PAINT 落在 t=4123ms，中间 800+ms 一直上屏未绘制。
    // 现在首次显示统一交给 Nexus::showMainGUI()：它先 setEnabled(false)，再 show()
    // 并紧跟 processEvents() 立即出首帧，全程没有"已上屏但未绘制"的空窗期。
    qDebug() << "[StartupTimer] Widget::init() END (首次显示交由 showMainGUI), total elapsed=" << initTimer.elapsed() << "ms";
#endif

    // 聊天窗口由打开会话、消息或来电入口按需创建，避免启动后持续阻塞界面。
    QTimer::singleShot(WindowGeometryController::kStartupGraceMs, this, &Widget::finishStartupLayout);

#ifdef Q_OS_MAC
    nexus.updateWindows();
#endif

    // 【调试】GUI 事件循环卡顿探针：每 1s 心跳一次，若事件循环被阻塞
    // （主线程忙于重活/卡死），心跳会延迟处理，>1.2s 缺口即输出警告。
    // 配合日志时间戳可反查"卡住点"是网络/渲染/设置页/其它。
    guiLagProbe = new QTimer(this);
    guiLagProbe->setTimerType(Qt::CoarseTimer);
    guiLagProbe->setInterval(1000);
    guiLagProbe->start();
    guiLagProbeTimer.start();
    guiLastHeartbeatMs_.store(QDateTime::currentMSecsSinceEpoch(), std::memory_order_relaxed);
    connect(guiLagProbe, &QTimer::timeout, this, [this]() {
        guiLastHeartbeatMs_.store(QDateTime::currentMSecsSinceEpoch(), std::memory_order_relaxed);
        const qint64 gapMs = guiLagProbeTimer.restart();
        if (gapMs > 1200) {
            qWarning().nospace() << "[PerfGui] GUI 事件循环被阻塞 " << gapMs
                                 << " ms（两次心跳缺口 >1.2s）";
        }
    });
    guiWatchdogStop_.store(false, std::memory_order_relaxed);
#ifdef Q_OS_WIN
    const DWORD guiTid = GetCurrentThreadId();
    guiWatchdogThread_ = std::thread([this, guiTid]() {
        qint64 lastDumpMs = 0;
        while (!guiWatchdogStop_.load(std::memory_order_relaxed)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1000));
            if (guiWatchdogStop_.load(std::memory_order_relaxed)) {
                break;
            }
            const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
            const qint64 lastHb = guiLastHeartbeatMs_.load(std::memory_order_relaxed);
            const qint64 stallMs = nowMs - lastHb;
            if (stallMs >= 4000 && (nowMs - lastDumpMs) >= 10000) {
                lastDumpMs = nowMs;
                DWORD64 pcs[24] = {};
                int frameCount = 0;
                HANDLE hThread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION,
                                            FALSE, guiTid);
                if (hThread != nullptr) {
                    if (SuspendThread(hThread) != static_cast<DWORD>(-1)) {
                        CONTEXT ctx{};
                        ctx.ContextFlags = CONTEXT_FULL;
                        if (GetThreadContext(hThread, &ctx)) {
                            STACKFRAME64 sf{};
#ifdef _M_X64
                            constexpr DWORD machine = IMAGE_FILE_MACHINE_AMD64;
                            sf.AddrPC.Offset = ctx.Rip;
                            sf.AddrFrame.Offset = ctx.Rbp;
                            sf.AddrStack.Offset = ctx.Rsp;
#else
                            constexpr DWORD machine = IMAGE_FILE_MACHINE_I386;
                            sf.AddrPC.Offset = ctx.Eip;
                            sf.AddrFrame.Offset = ctx.Ebp;
                            sf.AddrStack.Offset = ctx.Esp;
#endif
                            sf.AddrPC.Mode = AddrModeFlat;
                            sf.AddrFrame.Mode = AddrModeFlat;
                            sf.AddrStack.Mode = AddrModeFlat;
                            HANDLE proc = GetCurrentProcess();
                            for (int i = 0; i < 24; ++i) {
                                if (!StackWalk64(machine, proc, hThread, &sf, &ctx, nullptr,
                                                 SymFunctionTableAccess64, SymGetModuleBase64, nullptr)) {
                                    break;
                                }
                                if (sf.AddrPC.Offset == 0) {
                                    break;
                                }
                                pcs[frameCount++] = sf.AddrPC.Offset;
                            }
                        }
                        ResumeThread(hThread);
                    }
                    CloseHandle(hThread);
                }
                QString stackText;
                HANDLE proc = GetCurrentProcess();
                SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
                SymInitialize(proc, nullptr, TRUE);
                for (int i = 0; i < frameCount; ++i) {
                    DWORD64 disp = 0;
                    char buf[sizeof(SYMBOL_INFO) + 256] = {};
                    PSYMBOL_INFO sym = reinterpret_cast<PSYMBOL_INFO>(buf);
                    sym->SizeOfStruct = sizeof(SYMBOL_INFO);
                    sym->MaxNameLen = 255;
                    if (SymFromAddr(proc, pcs[i], &disp, sym)) {
                        stackText += QStringLiteral(" #%1 0x%2 %3+0x%4;")
                            .arg(i).arg(pcs[i], 0, 16)
                            .arg(QString::fromLatin1(sym->Name))
                            .arg(disp, 0, 16);
                    } else {
                        stackText += QStringLiteral(" #%1 0x%2;").arg(i).arg(pcs[i], 0, 16);
                    }
                }
                qWarning().noquote() << QStringLiteral("[PerfGuiWatchdog] GUI 主线程已卡死 %1 ms, 调用栈:%2")
                                            .arg(stallMs)
                                            .arg(stackText.isEmpty() ? QStringLiteral(" <unavailable>") : stackText);
            }
        }
    });
#endif
    qDebug() << "[PerfGui] GUI 卡顿探针已挂载";

    // 光标定位到消息区/输入框时，若当前会话正在可见激活中，立即清零未读气泡与角标
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* now) {
        if (!now || !isActiveWindow() || isMinimized() || !activeChatroomWidget) {
            return;
        }
        if (!isChatroomVisible(activeChatroomWidget)) {
            return;
        }
        QWidget* contentPane = ui->mainSplitter ? ui->mainSplitter->widget(1) : nullptr;
        if (contentPane && (now == contentPane || contentPane->isAncestorOf(now))) {
            activeChatroomWidget->resetEventFlags();
            activeChatroomWidget->updateStatusLight();
            updateFriendTabBadge();
            updateGroupTabBadge();
            updateTrayForUnread();
        }
    });
}

bool Widget::eventFilter(QObject*, QEvent* event)
{
#ifdef Q_OS_MAC
    if (event->type() == QEvent::WindowStateChange) emit windowStateChanged(windowState());
#else
    Q_UNUSED(event)
#endif
    return false;
}

void Widget::initSidebar()
{
    auto* layout = qobject_cast<QHBoxLayout*>(ui->sidebarContainer->layout());
    Q_ASSERT(layout);
    navRail_ = new NavRail(ui->sidebarContainer);
    layout->insertWidget(0, navRail_);
    navRailCtrl_ = new NavRailController(navRail_, this);
#ifdef Q_OS_ANDROID
    connect(navRailCtrl_, &NavRailController::settingsUpdateAvailableChanged, this, [this](bool) { refreshMobileChrome(); });
#endif
    connect(navRailCtrl_, &NavRailController::addFriendRequested, this, &Widget::onAddClicked);
    connect(navRailCtrl_, &NavRailController::conferenceRequested, this, &Widget::onConferenceClicked);
    connect(navRailCtrl_, &NavRailController::transferRequested, this, &Widget::onTransferClicked);
    connect(navRailCtrl_, &NavRailController::cabinetRequested, this, &Widget::onCabinetClicked);
    connect(navRailCtrl_, &NavRailController::settingsRequested, this, &Widget::onShowSettings);
    sidebar_ = new SidebarContainer(ui->sidebarContainer, ui->mainSplitter, this);
    sidebar_->setRail(navRail_);
    sidebar_->setPanelWidth(settings.getFriendPanelWidth());
    connect(sidebar_, &SidebarContainer::panelWidthChanged, this, [this](int width) {
        settings.setFriendPanelWidth(width);
        settings.saveGlobal();
    });
    connect(sidebar_, &SidebarContainer::collapsedChanged, this, [this](bool collapsed) {
        settings.setSidebarCollapsed(collapsed);
        settings.saveGlobal();
        settings.savePersonal();
    });
    connect(&settings, &Settings::sidebarCollapsedChanged, sidebar_, [this](bool collapsed) {
        sidebar_->setCollapsed(collapsed);
    });
    auto* toggle = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Backslash), this);
    toggle->setContext(Qt::WindowShortcut);
    connect(toggle, &QShortcut::activated, sidebar_, &SidebarContainer::toggleCollapsed);
}

void Widget::updateIcons()
{
    const auto currentStatus =
        static_cast<Status::Status>(ui->statusButton->property("status").toInt());
    const QIcon ico = renderTaskbarIcon(currentStatus, settings.getLightTrayIcon(),
                                        messageIconState_.highlighted());

    setWindowIcon(ico);
    QApplication::setWindowIcon(ico);
    // 【自定义】缓存默认托盘图标；实际写入交 refreshTrayIcon()：
    // 未读闪动时改用发送者头像，平时/无未读时用这里的默认图标。
    trayBaseIcon_ = ico;
    refreshTrayIcon();
}

/* 【自定义】未读发送者入队/置顶：队首始终是最新一条未读消息的发送者。
 * 同一会话（好友本人 / 同一群）重复来消息时只更新并置顶，不重复入队。 */
void Widget::pushTrayUnreadSender(const ToxPk& pk, bool conference, const ConferenceId& confId)
{
    for (int i = 0; i < trayUnreadSenders_.size(); ++i) {
        const TrayUnreadSender& s = trayUnreadSenders_.at(i);
        const bool same = conference ? (s.conference && s.confId == confId)
                                     : (!s.conference && s.pk == pk);
        if (same) {
            // 置顶并刷新发送者（群聊的发言人可能已经变化）
            TrayUnreadSender updated = s;
            updated.pk = pk;
            trayUnreadSenders_.move(i, 0);
            trayUnreadSenders_[0] = updated;
            return;
        }
    }

    TrayUnreadSender s;
    s.pk = pk;
    s.conference = conference;
    s.confId = confId;
    trayUnreadSenders_.prepend(s);
}

void Widget::removeTrayUnreadSender(const ToxPk& pk, bool conference, const ConferenceId& confId)
{
    for (int i = trayUnreadSenders_.size() - 1; i >= 0; --i) {
        const TrayUnreadSender& s = trayUnreadSenders_.at(i);
        const bool same = conference ? (s.conference && s.confId == confId)
                                     : (!s.conference && s.pk == pk);
        if (same) {
            trayUnreadSenders_.removeAt(i);
        }
    }
}

void Widget::applyTrayAvatar(const ToxPk& pk, const QString& displayName)
{
    // 群成员不一定是好友，必须使用当前群的成员名；头像存储和身份映射由 Profile 统一处理。
    const QPixmap raw = profile.loadAvatar(pk, displayName);
    if (raw.isNull()) {
        trayAvatarValid_ = false;
        return;
    }

    trayAvatarPixmap_ = Forward::TargetBuilder::makeCircleAvatar(raw, kTrayAvatarSize);
    trayAvatarValid_ = !trayAvatarPixmap_.isNull();
}

void Widget::refreshTrayIcon()
{
    if (!icon) {
        return;
    }

    if (trayFlashing_ && trayFlashShowAvatar_ && trayAvatarValid_) {
        icon->setIcon(QIcon(trayAvatarPixmap_));
    } else {
        icon->setIcon(trayBaseIcon_);
    }
}

void Widget::startTrayFlash()
{
    if (!trayAvatarValid_) {
        // 没有可用头像，退回默认图标且不闪动
        stopTrayFlash();
        return;
    }

    if (!trayFlashing_) {
        trayFlashing_ = true;
        trayFlashShowAvatar_ = true; // 立即先亮出头像
        // 与联系人列表头像闪动共用同一驱动（订阅计数 +1）
        AvatarFlashDriver::instance().retain();
    }

    refreshTrayIcon();
}

void Widget::stopTrayFlash()
{
    if (!trayFlashing_ && !trayFlashShowAvatar_) return;
    if (trayFlashing_) {
        trayFlashing_ = false;
        // 与联系人列表头像闪动共用同一驱动（订阅计数 -1）
        AvatarFlashDriver::instance().release();
    }

    trayFlashShowAvatar_ = false;
    refreshTrayIcon();
}

void Widget::updateTrayForUnread()
{
    // 1) 防御性剪枝：底层未读已清零的发送者从队列剔除
    for (int i = trayUnreadSenders_.size() - 1; i >= 0; --i) {
        const TrayUnreadSender& s = trayUnreadSenders_.at(i);
        int remain = 0;
        if (s.conference) {
            if (Conference* c = conferenceList->findConference(s.confId)) {
                remain = c->getUnreadMessages();
            }
        } else {
            if (Friend* f = friendList->findFriend(s.pk)) {
                remain = f->getUnreadMessages();
            }
        }

        if (remain <= 0) {
            trayUnreadSenders_.removeAt(i);
        }
    }

    // 2) 仅在"有未读 且 窗口未激活"时才需要提醒（窗口激活会清零当前会话未读）
    const bool windowInactive = isMinimized() || !isActiveWindow();
    const bool iconChanged = messageIconState_.synchronize(settings.getNotify(),
        !trayUnreadSenders_.isEmpty(), windowInactive);
    if (iconChanged) updateIcons();
    if (!messageIconState_.active()) {
        stopTrayFlash();
        return;
    }

    // 3) 取最新一条未读的发送者，缓存其头像后开始闪动
    const TrayUnreadSender& latest = trayUnreadSenders_.first();
    QString senderName;
    if (latest.conference) {
        if (Conference* conference = conferenceList->findConference(latest.confId))
            senderName = conference->getPeerList().value(latest.pk);
    }
    if (senderName.isEmpty()) {
        if (Friend* sender = friendList->findFriend(latest.pk))
            senderName = sender->getDisplayedName();
    }
    if (senderName.isEmpty()) senderName = tr("联系人");
    applyTrayAvatar(latest.pk, senderName);
    startTrayFlash();
}

Widget::~Widget()
{
    guiWatchdogStop_.store(true, std::memory_order_relaxed);
    if (guiWatchdogThread_.joinable()) {
        guiWatchdogThread_.join();
    }
    // 先停止几何及诊断回调，再释放窗口、热键和聊天表单。
    if (geomController_ != nullptr) geomController_->shutdown();
    WindowGeometryController::stopDiagnostics(this);
    unregisterGlobalHotkey(); /* 【自定义】注销全局热键 */
#ifndef ANDROID
    ipc.unregisterEventHandler(activateHandlerKey);
#endif

    const QWidgetList windowList = QApplication::topLevelWidgets();

    for (QWidget* window : windowList) {
        if (window != this) {
            window->close();
        }
    }

    Translator::unregister(this);
    if (icon) {
        icon->hide();
    }

    for (Conference* c : conferenceList->getAllConferences()) {
        removeConference(c, true);
    }

    for (Friend* f : friendList->getAllFriends()) {
        removeFriend(f, true);
    }

    // 表单由 QSharedPointer 持有，剩余条目在此统一释放（条目已随 removeFriend 清空）
    chatForms.clear();
    // 【自定义懒加载】未打开的聊天窗口数据一并释放
    lazyFriendData.clear();

    delete profileForm;
    delete profileInfo;
    delete addFriendForm;
    delete conferenceInviteForm;
    delete sharedCabinetForm;
    delete filesForm;
    delete timer;
    delete contentLayout;
    delete settingsWidget;

    friendList->clear();
    conferenceList->clear();
    delete trayMenu;
    delete ui;
    instance = nullptr;
}

/**
 * @brief Switches to the About settings page.
 */
void Widget::showUpdateDownloadProgress()
{
    onShowSettings();
    settingsWidget->showAbout();
    // 【自动开始下载】此前只跳到关于页，下载仍需用户再点一次"有新版需更新"，
    // 属于多余的一步操作。弹窗能出现即说明 updateAvailable 信号早已发出，
    // AboutForm 的 pendingDownloadUrl / pendingLatestVersion 已就绪，可直接开下。
    // 若将来出现"无可用更新"的时序（理论上不会），startPendingUpdateDownload()
    // 返回 false，保持原跳转行为，不会白屏也不会误触发。
    if (settingsWidget->startPendingUpdateDownload()) {
        qDebug() << "[Update] 弹窗直接开始下载更新";
    } else {
        qDebug() << "[Update] 无待下载更新，仅跳转到关于页";
    }
}

void Widget::moveEvent(QMoveEvent* event)
{
    const QPoint oldPos = event->oldPos();
    const QPoint newPos = event->pos();
    QMainWindow::moveEvent(event);
    // 只采样用户正常摆放，隐藏与恢复阶段由控制器统一屏蔽。
    const bool persistable = geomController_ == nullptr || geomController_->canPersistGeometry();
    if (!isMinimized() && persistable) {
        qDebug() << "[WindowGeom] moveEvent:" << oldPos.x() << "," << oldPos.y()
                 << " -> " << newPos.x() << "," << newPos.y() << " (saving)";
        if (geomController_ != nullptr) {
            geomController_->onUserGeometryChanged();
        }
        saveWindowGeometryDebounced();
    }
    saveSplitterGeometry();
}

bool Widget::hideToTrayIfAvailable(bool persistBeforeHide)
{
    if (!settings.getMinimizeToTray() || !QSystemTrayIcon::isSystemTrayAvailable()) {
        return false;
    }

    // 托盘图标尚未就绪或处于隐藏态时先补建并显示，防止窗口隐藏后无法从托盘找回。
    if (!icon) {
        onTryCreateTrayIcon();
    }
    if (!icon) {
        return false;
    }
    if (!icon->isVisible()) {
        icon->show();
    }
    if (!icon->isVisible()) {
        return false;
    }

    if (saveGeometryTimer_) {
        saveGeometryTimer_->stop();
    }
    if (persistBeforeHide) {
        saveWindowGeometry();
        saveSplitterGeometry();
    }

    hide();
    updateTrayForUnread();
    return true;
}

void Widget::requestQuit()
{
    explicitQuit_ = true;
    // 先关闭所有独立弹窗/预览窗口，避免顶层 QDialog 残留导致事件循环无法退出。
    for (QWidget* top : QApplication::topLevelWidgets()) {
        if (top && top != this) {
            top->close();
        }
    }
    close();
    qApp->quit();
    QTimer::singleShot(1000, qApp, &QCoreApplication::quit);
}

void Widget::closeEvent(QCloseEvent* event)
{
    // 最小化和关闭共用同一托盘开关，托盘菜单的主动退出始终退出软件。
    if (!explicitQuit_ && hideToTrayIfAvailable(true)) {
        event->ignore();
        return;
    }
    if (autoAwayActive) {
        emit statusSet(Status::Status::Online);
        autoAwayActive = false;
    }
    if (saveGeometryTimer_) {
        saveGeometryTimer_->stop();
    }
    // 退出沿用统一几何保存规则，避免最小化状态覆盖用户摆放的位置。
    saveWindowGeometry();
    saveSplitterGeometry();
    // 【自定义修复】BlockingQueuedConnection 确保 settings 线程同步写盘完成后再 quit
    QMetaObject::invokeMethod(&settings, "saveGlobal", Qt::BlockingQueuedConnection);
    History* const hist = profile.getHistory();
    if (hist) {
        hist->sync();
    }
    QWidget::closeEvent(event);
    qApp->quit();
}

void Widget::changeEvent(QEvent* event)
{
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::WindowStateChange) {
        scheduleMinimizeToTray();
        // 【自定义】最小化/恢复会改变窗口激活态 → 重新评估托盘闪动
        updateTrayForUnread();
        // 取消待保存的几何, 防止最小化/恢复过程中的中间坐标被落盘
        if (saveGeometryTimer_) {
            saveGeometryTimer_->stop();
        }
    }
}

void Widget::scheduleMinimizeToTray()
{
    if (minimizeToTrayQueued_ || !settings.getMinimizeToTray()) {
        return;
    }

    minimizeToTrayQueued_ = true;
    QTimer::singleShot(0, this, [this] {
        minimizeToTrayQueued_ = false;
        if (!isMinimized() || isHidden()) {
            return;
        }

        // Windows 会在首次最小化后才完成通知区域初始化，延迟到本轮事件末尾调用公用托盘收起入口。
        hideToTrayIfAvailable(false);
    });
}

void Widget::resizeEvent(QResizeEvent* event)
{
    const QSize oldSize = event->oldSize();
    const QSize newSize = event->size();
    QMainWindow::resizeEvent(event);
#ifdef Q_OS_ANDROID
    return; // 手机尺寸由 Android 和父级堆栈管理，不保存桌面窗口几何。
#endif
    // 恢复过程只跳过布局干预，不在 resizeEvent 中再次调整窗口大小。
    const bool persistable = geomController_ == nullptr || geomController_->canPersistGeometry();
    if (geomController_ != nullptr && geomController_->isSettling()) {
        return;
    }
    if (!isMinimized() && persistable) {
        qDebug() << "[WindowGeom] resizeEvent:" << oldSize.width() << "x" << oldSize.height()
                 << " -> " << newSize.width() << "x" << newSize.height() << " (saving)";
        if (geomController_ != nullptr) {
            geomController_->onUserGeometryChanged();
        }
        saveWindowGeometryDebounced();
    } else if (isMinimized()) {
        qDebug() << "[WindowGeom] resizeEvent BLOCKED (minimized):" << oldSize.width() << "x" << oldSize.height()
                 << " -> " << newSize.width() << "x" << newSize.height();
    }
    positionGroupTabBadge();
}


void Widget::showEvent(QShowEvent* event)
{
    QMainWindow::showEvent(event);
    // 几何控制器在 Show 事件过滤阶段已经完成显示前准备。
    // 窗口句柄在显示后才有效，此时应用截屏保护
    applyScreenshotProtection();
    positionGroupTabBadge();

}

void Widget::runAutoCleanup()
{
    // 自动清理：删除 N 天前的消息/文件（含收到文件的磁盘副本）
    if (!settings.getAutoCleanupEnabled())
        return;
    History* const history = profile.getHistory();
    if (history == nullptr || !history->isValid())
        return;
    const int retentionDays = settings.getAutoCleanupDays();
    const qint64 now = QDateTime::currentDateTime().toMSecsSinceEpoch();
    const qint64 cutoff = QDateTime::currentDateTime().addDays(-retentionDays).toMSecsSinceEpoch();
    // Do not execute a destructive delete when a clock or configuration error
    // would place the retention boundary at or after the current moment.
    if (cutoff <= 0 || cutoff >= now) {
        qCritical() << "Automatic cleanup skipped due to an unsafe retention cutoff"
                    << "days=" << retentionDays << "cutoff=" << cutoff << "now=" << now;
        return;
    }
    qInfo() << "Automatic cleanup retaining" << retentionDays << "days; cutoff=" << cutoff;
    history->removeMessagesOlderThan(cutoff);
}

void Widget::applyScreenshotProtection()
{
    // 【自定义】截屏保护仅 Windows 平台实现（SetWindowDisplayAffinity 系统级排除）；
    // Linux 桌面（GNOME 等）无此系统机制，设置页开关已在非 Windows 平台隐藏，此处也不调用
#if defined(QTOX_PLATFORM_EXT) && defined(Q_OS_WIN)
    Platform::setWindowExcludedFromCapture(reinterpret_cast<void*>(winId()),
                                           settings.getScreenshotProtection());
#endif
}

ChatManager* Widget::getChatManager()
{
    return chatManager.get();
}

QString Widget::getUsername()
{
    return core->getUsername();
}

void Widget::onSelfAvatarLoaded(const QPixmap& pic)
{
    profilePicture->setPixmap(pic);
}

static const int CORE_WATCHDOG_INTERVAL_MS = 5000;
static const int CORE_FREEZE_THRESHOLD_MS = 30000;

void Widget::onCoreChanged(Core& core_)
{
    core = &core_;

    // watchdog timer to detect core thread freeze
    coreWatchdog = new QTimer(this);
    coreWatchdog->setSingleShot(false);
    coreWatchdog->start(CORE_WATCHDOG_INTERVAL_MS);
    connect(coreWatchdog, &QTimer::timeout, this, &Widget::checkCoreHealth);

    // Model signal handlers are connected via ChatManager.
    chatManager->connectToCore(core_);

    // UI-specific Core signal connections.
    connect(core, &Core::connected, this, &Widget::onConnected);
    connect(core, &Core::disconnected, this, &Widget::onDisconnected);
    connect(core, &Core::connectionTypeChanged, this, &Widget::onConnectionTypeChanged);
    connect(core, &Core::statusSet, this, &Widget::onStatusSet);
    connect(core, &Core::usernameSet, this, &Widget::setUsername);
    connect(core, &Core::statusMessageSet, this, &Widget::setStatusMessage);
    connect(core, &Core::failedToAddFriend, this, &Widget::addFriendFailed);
    connect(core, &Core::friendRequestReceived, this, &Widget::onFriendRequestReceived);
    connect(core, &Core::conferenceInviteReceived, this, &Widget::onConferenceInviteReceived);
    connect(core, &Core::friendTypingChanged, this, &Widget::onFriendTypingChanged);
    connect(core, &Core::conferenceSentFailed, this, &Widget::onConferenceSendFailed);
    // 【修复】入群失败独立通道：只提示、不碰 conferenceList
    connect(core, &Core::conferenceJoinFailed, this, &Widget::onConferenceJoinFailed);
    connect(core, &Core::conferenceRemovedByModerator, this, [this](const ConferenceId& id) {
        if (auto* conference = conferenceList->findConference(id)) removeConference(conference, true);
    });
    connect(core, &Core::conferenceJoinStarted, this,
            [this](uint32_t group, const ConferenceId& id, const QString&) {
        // 核心自动重试可能换了编号，仍须配回同一个已同意的邀请。
        for (auto it = pendingGroupJoinInvites.cbegin(); it != pendingGroupJoinInvites.cend(); ++it) {
            if (it.value().getInvite().left(TOX_GROUP_CHAT_ID_SIZE) != id.getByteArray()) continue;
            const auto invite = it.value();
            const bool prompted = passwordPromptedForInvites.contains(it.key());
            trackPendingGroupJoin(group, invite, prompted);
            break;
        }
    });
    connect(core, &Core::conferenceJoined, this, [this](uint32_t group, const ConferenceId& id, const QString&) {
        for (auto it = pendingGroupJoinInvites.begin(); it != pendingGroupJoinInvites.end();) {
            if (it.key() == group || it.value().getInvite().left(TOX_GROUP_CHAT_ID_SIZE) == id.getByteArray()) {
                passwordPromptedForInvites.remove(it.key());
                it = pendingGroupJoinInvites.erase(it);
            } else ++it;
        }
        passwordPromptedForInvites.remove(group);
#ifdef Q_OS_ANDROID
        if (conferenceInviteForm && conferenceInviteForm->isShown()) {
            QTimer::singleShot(0, this, [this] { onMobileBackClicked(); handleMobileNavClick(PAGE_CHATS); });
        }
#endif
    });
    connect(core, &Core::usernameSet, this, &Widget::refreshPeerListsLocal);
    // 【自定义懒加载】Core 更换后重建来电路由（旧 CoreAV 的连接随旧 setAv 一并失效）
    connect(core->getAv(), &CoreAV::avInvite, this, &Widget::onRouteAvInvite);

    connect(this, &Widget::statusSet, core, &Core::setStatus);
    connect(this, &Widget::friendRequested, core, &Core::requestFriendship);
    connect(this, &Widget::friendRequestAccepted, core, &Core::acceptFriendRequest);
    connect(this, &Widget::changeConferenceTitle, core, &Core::changeConferenceTitle);
}

void Widget::checkCoreHealth()
{
    if (!core) return;
    qint64 now = QDateTime::currentMSecsSinceEpoch();
    qint64 lastTick = core->getLastIterationTime();
    // lastTick == 0 means core thread hasn't started its first process() yet
    if (lastTick > 0 && (now - lastTick) > CORE_FREEZE_THRESHOLD_MS) {
        qWarning() << "Core heartbeat stopped, trying to save data...";
        settings.requestSave();
        onConnectionTypeChanged(2);
    }
}

void Widget::onCoreRecovered()
{
    if (core && core->getLastIterationTime() > 0) {
        qDebug() << "Core recovered, resuming normal operation";
        onConnectionTypeChanged(1);
    }
}

bool Widget::startVoiceRecording(QObject* owner)
{
    if (voiceRecorder.isRecording() || voiceRecorder.isProcessing()) {
        return false;
    }
    const QString voiceDir = settings.getPaths().getSettingsDirPath() + "voice";
    QDir().mkpath(voiceDir);
    voiceRecorder.setSaveDir(voiceDir);
    voiceRecorder.setVoiceOptions(settings.getVoiceChangerOptions());
    const bool started=voiceRecorder.start(audio);
    if (started) voiceRecordingOwner=owner;
    return started;
}

QString Widget::stopVoiceRecording()
{
    return voiceRecorder.stop();
}

void Widget::onConnected()
{
    ui->statusButton->setEnabled(true);
    emit core->statusSet(core->getStatus());
}

void Widget::onDisconnected()
{
    ui->statusButton->setEnabled(false);
    emit core->statusSet(Status::Status::Offline);
}

void Widget::onConnectionTypeChanged(int type)
{
    // 0=断开, 1=UDP, 2=TCP中继
    // 侧栏圆点已移除，状态改由高级设置"中继节点"卡片显示（默认红，启用 TCP 中继后绿）
    if (settingsWidget != nullptr) {
        settingsWidget->updateRelayStatus(type);
    }
}

void Widget::onRelayBackRequested()
{
    if (!relayNodeForm) return;
    // 分离窗口模式：直接关闭承载中继列表的窗口
    if (settings.getSeparateWindow()) {
        QWidget* w = relayNodeForm->window();
        if (w != nullptr && w != this) {
            w->close();
        }
        return;
    }

    // 非分离窗口模式：清空中继列表，恢复到打开它之前的高级设置页
    relayNodeForm->hide();
    if (contentLayout != nullptr) {
        contentLayout->clear();
    }
    if (settingsWidget != nullptr && !settingsWidget->isShown()) {
        settingsWidget->show(contentLayout);
        settingsWidget->showAdvanced();
    }
}

void Widget::onRelayClicked()
{
    if (!relayNodeForm) {
        QFile relayFile(":/conf/nodes.json");
        QJsonArray relayNodes;
        if (relayFile.open(QIODevice::ReadOnly)) {
            relayNodes = QJsonDocument::fromJson(relayFile.readAll()).object()["nodes"].toArray();
    }
    relayNodeForm = new RelayNodeDialog(relayNodes, style, settings, this);
    connect(relayNodeForm, &RelayNodeDialog::backRequested, this, &Widget::onRelayBackRequested);
    }
    if (settings.getSeparateWindow()) {
        if (!relayNodeForm->isShown()) {
            relayNodeForm->show(createContentDialog(DialogType::RelayDialog));
        }

        navRailCtrl_->setActiveAction(QStringLiteral(""));
    } else {
        hideMainForms(nullptr);
        relayNodeForm->show(contentLayout);
        setWindowTitle(fromDialogType(DialogType::RelayDialog));
    }
}

void Widget::showGroupInfoPage(Conference* conference)
{
    crashmark("widget:showGroupInfoPage:enter");
    if (conference == nullptr) {
        return;
    }
    // 页面可能随承载它的分离窗口（WA_DeleteOnClose）被销毁，QPointer 自动置空后重建
    if (groupInfoPage == nullptr) {
        crashmark("widget:showGroupInfoPage:creating page");
        groupInfoPage = new GroupInfoPage(*core, settings, style, profile, *friendList, this);
        connect(groupInfoPage, &GroupInfoPage::backRequested, this, &Widget::onGroupInfoPageBackRequested);
        connect(groupInfoPage, &GroupInfoPage::privateChatRequested, this,
                [this](const ToxPk& peer, const QString& name) {
            const auto form = conferenceForms.value(m_groupInfoConferenceId);
            if (!form) return;
            onGroupInfoPageBackRequested();
            form->startPrivateChat(peer, name);
        });
        connect(groupInfoPage, &GroupInfoPage::leaveConferenceRequested, this, [this]() {
            if (m_groupInfoConferenceId.isEmpty()) {
                return;
            }
            removeConference(m_groupInfoConferenceId);
        });
    }
    m_groupInfoConferenceId = conference->getPersistentId();
    crashmark("widget:showGroupInfoPage:before setConference");
    groupInfoPage->setConference(conference);
#ifdef Q_OS_ANDROID
    showMobileForm(tr("群聊详情"), [this] { groupInfoPage->show(contentLayout); });
    return;
#endif

    if (settings.getSeparateWindow()) {
        if (!groupInfoPage->isShown()) {
            crashmark("widget:showGroupInfoPage:separate window");
            groupInfoPage->show(createContentDialog(DialogType::GroupInfoDialog));
        }
        navRailCtrl_->setActiveAction(QStringLiteral(""));
    } else {
        hideMainForms(nullptr);
        groupInfoPage->show(contentLayout);
#ifdef Q_OS_ANDROID
        topBar->show();topBackBtn->show();topAddBtn->hide();topSwitchAccountBtn->hide();updateMobileTopBar(tr("群聊详情"));refreshMobileChrome();
#endif
        setWindowTitle(conference->getDisplayedName());
        navRailCtrl_->setActiveAction(QStringLiteral(""));
    }
    crashmark("widget:showGroupInfoPage:done");
}

void Widget::onGroupInfoPageBackRequested()
{
    if (groupInfoPage == nullptr) {
        return;
    }
    // 分离窗口模式：直接关闭承载群信息页的窗口
    if (settings.getSeparateWindow()) {
        QWidget* w = groupInfoPage->window();
        if (w != nullptr && w != this) {
            w->close();
        }
        return;
    }

    // 非分离窗口模式：恢复该群聊天窗口
    if (m_groupInfoConferenceId.isEmpty()) {
        return;
    }
    ConferenceWidget* w = conferenceWidgets.value(m_groupInfoConferenceId, nullptr);
    if (w != nullptr) {
        openDialog(w, /* newWindow = */ false);
    }
}

void Widget::applyBubbleColorOverride()
{
    // 【自定义】用户自定义气泡背景色/文字色：写入 Style 覆盖并触发全量重绘
    style.setBubbleColorOverride(settings.getBubbleIncomingColor(),
                                 settings.getBubbleOutgoingColor());
    style.setBubbleTextColorOverride(settings.getBubbleIncomingTextColor(),
                                     settings.getBubbleOutgoingTextColor());
    style.applyTheme();
}

void Widget::showFriendInfoPage(Friend* friendInfo)
{
    if (friendInfo == nullptr) {
        return;
    }
    // 页面可能随承载它的分离窗口（WA_DeleteOnClose）被销毁，QPointer 自动置空后重建
    if (friendInfoPage == nullptr) {
        friendInfoPage = new FriendInfoPage(*core, settings, style, profile, this);
        connect(friendInfoPage, &FriendInfoPage::backRequested, this, &Widget::onFriendInfoPageBackRequested);
        connect(friendInfoPage, &FriendInfoPage::removeFriendRequested, this, [this]() {
            if (m_friendInfoPk.isEmpty()) {
                return;
            }
            removeFriend(m_friendInfoPk);
        });
        connect(friendInfoPage, &FriendInfoPage::historyCleared, this, [this]() {
            auto form = chatForms.value(m_friendInfoPk);
            if (form != nullptr) {
                form->clearChatArea();
            }
        });
    }
    m_friendInfoPk = friendInfo->getPublicKey();
    friendInfoPage->setFriend(friendInfo);
#ifdef Q_OS_ANDROID
    showMobileForm(tr("好友详情"), [this] { friendInfoPage->show(contentLayout); });
    return;
#endif

    if (settings.getSeparateWindow()) {
        if (!friendInfoPage->isShown()) {
            friendInfoPage->show(createContentDialog(DialogType::FriendInfoDialog));
        }
        navRailCtrl_->setActiveAction(QStringLiteral(""));
    } else {
        hideMainForms(nullptr);
        friendInfoPage->show(contentLayout);
#ifdef Q_OS_ANDROID
        topBar->show();topBackBtn->show();topAddBtn->hide();topSwitchAccountBtn->hide();updateMobileTopBar(tr("好友详情"));refreshMobileChrome();
#endif
        setWindowTitle(friendInfo->getDisplayedName());
        navRailCtrl_->setActiveAction(QStringLiteral(""));
    }
}

void Widget::onFriendInfoPageBackRequested()
{
    if (friendInfoPage == nullptr) {
        return;
    }
    // 分离窗口模式：直接关闭承载好友信息页的窗口
    if (settings.getSeparateWindow()) {
        QWidget* w = friendInfoPage->window();
        if (w != nullptr && w != this) {
            w->close();
        }
        return;
    }

    // 非分离窗口模式：恢复该好友聊天窗口
    if (m_friendInfoPk.isEmpty()) {
        return;
    }
    FriendWidget* w = friendWidgets.value(m_friendInfoPk, nullptr);
    if (w != nullptr) {
        openDialog(w, /* newWindow = */ false);
    }
}

void Widget::onFailedToStartCore()
{
    qWarning() << "Core failed to start, attempting recovery...";
    onConnectionTypeChanged(0);
    QTimer::singleShot(3000, this, [this]() {
        onConnectionTypeChanged(2);
    });
}

void Widget::onBadProxyCore()
{
    qDebug() << "Bad proxy settings, resetting to no proxy";
    settings.setProxyType(Settings::ProxyType::ptNone);
    onConnectionTypeChanged(0);
    QTimer::singleShot(3000, this, [this]() {
        onConnectionTypeChanged(2);
    });
}

void Widget::onStatusSet(Status::Status status)
{
    ui->statusButton->setProperty("status", static_cast<int>(status));
    ui->statusButton->setIcon(prepareIcon(getIconPath(status), icon_size, icon_size));
    updateIcons();
}

void Widget::onSeparateWindowClicked(bool separate)
{
    onSeparateWindowChanged(separate, true);
}

void Widget::onSeparateWindowChanged(bool separate, bool clicked)
{
    if (!separate) {
        const QWindowList windowList = QGuiApplication::topLevelWindows();

        for (QWindow* window : windowList) {
            if (window->objectName() == "detachedWindow") {
                window->close();
            }
        }

        auto* contentWidget = new QWidget(this);
        contentWidget->setObjectName("contentWidget");

        contentLayout = new ContentLayout(settings, style, contentWidget);
        ui->mainSplitter->addWidget(contentWidget);
        ui->mainSplitter->setCollapsible(1, false);

        // 恢复主窗口基础尺寸限制，页面内容放大由内部滚动承接。
        updateMainWindowMinimumWidth();

        SplitterRestorer restorer(ui->mainSplitter, SidebarContainer::kTotalWidth);
        restorer.restore(settings.getSplitterState(), size());

        onShowSettings();
    } else {
        const int width = ui->friendList->size().width();
        QSize size;
        QPoint pos;

        if (contentLayout != nullptr) {
            pos = mapToGlobal(ui->mainSplitter->widget(1)->pos());
            size = ui->mainSplitter->widget(1)->size();
        }

        if (contentLayout != nullptr) {
            contentLayout->clear();
            contentLayout->parentWidget()->setParent(nullptr); // Remove from splitter.
            contentLayout->parentWidget()->hide();
            contentLayout->parentWidget()->deleteLater();
            contentLayout->deleteLater();
            contentLayout = nullptr;
        }

        // 同样走统一入口。这里原本只按工具栏图标区宽度设下限，几乎等于不限制，
        // 会让窗口缩到把内容盖住的尺寸。
        updateMainWindowMinimumWidth();

        if (clicked) {
            showNormal();
            resize(width, height());

            if (settingsWidget != nullptr) {
                ContentLayout* contentLayout_ = createContentDialog((DialogType::SettingDialog));
                contentLayout_->parentWidget()->resize(size);
                contentLayout_->parentWidget()->move(pos);
                settingsWidget->show(contentLayout_);
                navRailCtrl_->setActiveAction(QStringLiteral(""));
            }
        }

        setWindowTitle(QString());
        navRailCtrl_->setActiveAction(QStringLiteral(""));
    }
    // 切换独立窗口模式会重建分栏，恢复当前侧栏状态而不重置搜索和列表。
    if (sidebar_) sidebar_->setCollapsed(sidebar_->isCollapsed(), true);
}

void Widget::setWindowTitle(const QString& title)
{
    if (title.isEmpty()) {
        QMainWindow::setWindowTitle(QApplication::applicationName());
    } else {
        QString tmp = title;
        /// <[^>]*> Regexp to remove HTML tags, in case someone used them in title
        QMainWindow::setWindowTitle(tmp.remove(QRegularExpression("<[^>]*>"))
                                    + QStringLiteral(" - ") + QApplication::applicationName());
    }
}

void Widget::forceShow()
{
    if (geomController_ != nullptr && geomController_->isShuttingDown()) return;
    // 任务栏、托盘、热键共用几何控制器，调用点不再自行清状态或反复落位。
    if (geomController_ != nullptr) {
        geomController_->restoreAndActivate();
    } else {
        show();
        raise();
        activateWindow();
    }
#ifdef Q_OS_WIN
    applyDarkTitlebar(this, !Style::isLightColor(style.getColor(Style::ColorPalette::GroundBase)));
#endif
    // 资料页只由对应的页面入口显示，避免随主窗口恢复带出未布局的子窗口。
    for (QWidget* page : QWidgetList{friendInfoPage.data(), groupInfoPage.data(), relayNodeForm}) {
        if (page != nullptr) {
            page->hide();
        }
    }
}

void Widget::registerGlobalHotkey()
{
#ifdef QTOX_PLATFORM_EXT
    unregisterGlobalHotkey();
    const bool ok = Platform::registerGlobalHotkey(reinterpret_cast<void*>(winId()));
    hotkeyRegistered = ok;
    if (ok) {
        qDebug() << "Registered global hotkey Ctrl+Alt+Q";
    } else {
        qWarning() << "Failed to register global hotkey Ctrl+Alt+Q";
    }
#endif
}

void Widget::unregisterGlobalHotkey()
{
#ifdef QTOX_PLATFORM_EXT
    if (!hotkeyRegistered) {
        return;
    }
    Platform::unregisterGlobalHotkey(reinterpret_cast<void*>(internalWinId()));
    hotkeyRegistered = false;
#endif
}

bool Widget::nativeEvent(const QByteArray& eventType, void* message, qintptr* result)
{
#ifdef Q_OS_WIN
    if (geomController_ != nullptr) {
        geomController_->handleNativeEvent(message);
    }
#endif
#ifdef QTOX_PLATFORM_EXT
    Q_UNUSED(eventType)
    if (Platform::isGlobalHotkeyEvent(message)) {
        qDebug() << "[ForceShowSrc] global hotkey";
        forceShow();
        if (result != nullptr) {
            *result = 0;
        }
        return true;
    }
#endif
    return QMainWindow::nativeEvent(eventType, message, result);
}









void Widget::onAddClicked()
{
#ifdef Q_OS_ANDROID
    showMobileForm(tr("添加好友"),[this]{addFriendForm->show(contentLayout);});return;
#endif
    if (settings.getSeparateWindow()) {
        if (!addFriendForm->isShown()) {
            addFriendForm->show(createContentDialog(DialogType::AddDialog));
        }

        navRailCtrl_->setActiveAction(QStringLiteral(""));
    } else {
        hideMainForms(nullptr);
        addFriendForm->show(contentLayout);
        setWindowTitle(fromDialogType(DialogType::AddDialog));
        navRailCtrl_->setActiveAction(QStringLiteral("addFriend"));
    }
}

void Widget::showHomePage()
{
    hideMainForms(nullptr);

    // 切换主题时若正停留在首页，重建整页以应用新主题配色
    if (!homeReloadConnected) {
        homeReloadConnected = true;
        connect(&style, &Style::themeReload, this, [this]() {
            if (homePage != nullptr && homePage->isVisible()) {
                delete homePage; // QPointer 自动置空，重建应用最新主题颜色
                showHomePage();
            }
        });
    }

    if (!homePage) {
        auto* homeBg = new GradientBackgroundWidget(this);
        homeBg->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        homePage = homeBg;

        // —— 主题取色 ——
        const QColor bg = style.getColor(Style::ColorPalette::GroundBase);
        const bool light = Style::isLightColor(bg);
        const QColor mainText = style.getColor(Style::ColorPalette::MainText);
        // 主题强调色（按钮 / 微章环 / 渐变点缀），跟随主题切换
        const QColor accent = style.getColor(Style::ColorPalette::Action);
        const QColor subText = light ? QColor(130, 130, 130) : QColor(175, 175, 175);
        const QColor badgeBg = style.getColor(Style::ColorPalette::CardBackground);
        const QColor badgeRing = accent;
        // Logo 颜色：浅色主题用深灰，深色主题用浅灰，两端都清晰
        const QColor logoColor = light ? QColor(45, 45, 45) : QColor(232, 234, 236);

        // —— 整页渐变背景：顶部微带强调色，向下融入主背景，铺满整个页面 ——
        const QColor top = light
                               ? QColor::fromRgbF(bg.redF() * 0.82f + accent.redF() * 0.18f,
                                                  bg.greenF() * 0.82f + accent.greenF() * 0.18f,
                                                  bg.blueF() * 0.82f + accent.blueF() * 0.18f)
                               : QColor::fromRgbF(bg.redF() * 0.85f + accent.redF() * 0.15f,
                                                  bg.greenF() * 0.85f + accent.greenF() * 0.15f,
                                                  bg.blueF() * 0.85f + accent.blueF() * 0.15f);
        homeBg->setGradientColors(top, bg);
        // 把首页渐变延伸到分隔条，不留主题底色窄缝；页面隐藏时自动撤去。
        EdgeAlignedSeparator::fillSidebarBackground(ui->mainSplitter, homeBg, top, bg, style);

        auto* rootLayout = new QVBoxLayout(homePage);
        rootLayout->setContentsMargins(0, 0, 0, 0);
        rootLayout->addStretch(1);

        // —— Logo 徽章：居中圆形 Logo + 外圈彩色旋转光环 ——
        const qreal homeScale = Style::uiScaleFactor();
        const int badgeSize = qRound(112 * homeScale);
        const int logoSize = qRound(68 * homeScale);
        const int ringThickness = qMax(1, qRound(4 * homeScale));
        const int ringGap = qRound(8 * homeScale);
        const int outerSize = badgeSize + 2 * (ringThickness + ringGap);
        const QColor ringColors[7] = {
            QColor(231, 76, 60),   // 红
            QColor(243, 156, 18),  // 橙
            QColor(241, 196, 15),  // 黄
            QColor(46, 204, 113),  // 绿
            QColor(52, 152, 219),  // 蓝
            QColor(155, 89, 182),  // 紫
            QColor(192, 57, 43),   // 深红
        };

        auto* badge = new QLabel(homePage);
        badge->setFixedSize(outerSize, outerSize);
        badge->setAlignment(Qt::AlignCenter);

        // 加载 Logo 并重染为主题配色（浅色主题深灰 / 深色主题浅灰），两端都清晰
        QPixmap coloredLogo;
        {
            const QPixmap logoRaw(QStringLiteral(":/img/icons/qtox.svg"));
            const QPixmap logoRawScaled = logoRaw.scaled(
                logoSize, logoSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            coloredLogo = QPixmap(logoRawScaled.size());
            coloredLogo.fill(Qt::transparent);
            QPainter lp(&coloredLogo);
            lp.drawPixmap(0, 0, logoRawScaled);
            lp.setCompositionMode(QPainter::CompositionMode_SourceIn);
            lp.fillRect(coloredLogo.rect(), logoColor);
        }

        // 绘制函数：按给定角度旋转彩色光环
        auto drawBadge = [=](qreal angle) {
            QPixmap pm(outerSize, outerSize);
            pm.fill(Qt::transparent);
            QPainter p(&pm);
            p.setRenderHint(QPainter::Antialiasing, true);

            const qreal center = outerSize / 2.0;

            // 旋转的彩色锥形渐变光环
            QPen ringPen;
            ringPen.setWidthF(ringThickness);
            ringPen.setCapStyle(Qt::RoundCap);
            QConicalGradient cg(center, center, angle);
            for (int i = 0; i < 7; ++i) {
                cg.setColorAt(i / 7.0, ringColors[i]);
            }
            cg.setColorAt(1.0, ringColors[0]);
            ringPen.setBrush(QBrush(cg));
            ringPen.setJoinStyle(Qt::RoundJoin);
            p.setBrush(Qt::NoBrush);
            p.setPen(ringPen);
            const qreal ringRadius = outerSize / 2.0 - ringThickness / 2.0;
            p.drawEllipse(QPointF(center, center), ringRadius, ringRadius);

            // 圆盘底色（盖住光环内圈）
            p.setPen(Qt::NoPen);
            p.setBrush(badgeBg);
            const qreal discR = badgeSize / 2.0;
            p.drawEllipse(QPointF(center, center), discR, discR);

            // 圆盘外细环
            QPen thinPen(QBrush(badgeRing), qMax(1, qRound(1 * homeScale)));
            p.setBrush(Qt::NoBrush);
            p.setPen(thinPen);
            p.drawEllipse(QPointF(center, center), discR - 3, discR - 3);

            // 居中圆形 Logo（已按主题重染）
            p.drawPixmap(center - coloredLogo.width() / 2.0,
                         center - coloredLogo.height() / 2.0, coloredLogo);
            return pm;
        };

        badge->setPixmap(drawBadge(0));
        rootLayout->addWidget(badge, 0, Qt::AlignCenter);

        // 用定时器驱动光环缓慢旋转（约 30 帧/秒）
        auto* ringTimer = new QTimer(homePage);
        ringTimer->setInterval(33);
        const qreal rotStep = 3.0;
        connect(ringTimer, &QTimer::timeout, badge, [badge, drawBadge, rotStep, angle = qreal(0)]() mutable {
            angle += rotStep;
            if (angle >= 360) {
                angle -= 360;
            }
            badge->setPixmap(drawBadge(angle));
        });
        homeBg->setAnimationTimer(ringTimer);

        rootLayout->addSpacing(qRound(18 * Style::uiScaleFactor()));

        // —— 标题 ——
        auto* title = new QLabel(homePage);
        title->setText(QStringLiteral("qTox"));
        QFont titleFont = Style::getFont(Style::Font::ExtraBig);
        titleFont.setPointSize(qRound(22 * Style::uiScaleFactor()));
        titleFont.setBold(true);
        Style::setScaledFont(title, titleFont);
        title->setStyleSheet(QStringLiteral("color: %1; background: transparent;").arg(mainText.name()));
        title->setAlignment(Qt::AlignCenter);
        rootLayout->addWidget(title, 0, Qt::AlignCenter);

        rootLayout->addSpacing(8);

        // —— 标语 ——
        auto* subtitle = new QLabel(homePage);
        subtitle->setText(tr("安全、开源、加密的即时通讯"));
        QFont subtitleFont = Style::getFont(Style::Font::Medium);
        subtitleFont.setPointSize(qRound(10 * Style::uiScaleFactor()));
        Style::setScaledFont(subtitle, subtitleFont);
        subtitle->setStyleSheet(QStringLiteral("color: %1; background: transparent;").arg(subText.name()));
        subtitle->setAlignment(Qt::AlignCenter);
        rootLayout->addWidget(subtitle, 0, Qt::AlignCenter);

        rootLayout->addStretch(1);
    }

    // 整窗铺满：作为 contentWidget 的背景覆盖层，压住顶部头栏与分隔线，
    // 铺满整个右侧面板（无边缘缝隙），并跟随窗口缩放
    if (auto* pane = contentLayout->parentWidget()) {
        homePage->setParent(pane);
        homePage->setGeometry(pane->rect());
        homePage->raise();
        pane->removeEventFilter(homePage);
        pane->installEventFilter(homePage);
        homePage->show();
    }
    setWindowTitle(QStringLiteral("qTox"));
    navRailCtrl_->setActiveAction(QStringLiteral(""));
}

void Widget::onConferenceClicked()
{
#ifdef Q_OS_ANDROID
    showMobileForm(tr("创建群组"),[this]{conferenceInviteForm->show(contentLayout);});return;
#endif
    if (settings.getSeparateWindow()) {
        if (!conferenceInviteForm->isShown()) {
            conferenceInviteForm->show(createContentDialog(DialogType::ConferenceDialog));
        }

        navRailCtrl_->setActiveAction(QStringLiteral(""));
    } else {
        hideMainForms(nullptr);
        conferenceInviteForm->show(contentLayout);
        setWindowTitle(fromDialogType(DialogType::ConferenceDialog));
        navRailCtrl_->setActiveAction(QStringLiteral("conference"));
    }
}

void Widget::onTransferClicked()
{
#ifdef Q_OS_ANDROID
    showMobileForm(tr("传输文件"),[this]{filesForm->show(contentLayout);});return;
#endif
    if (settings.getSeparateWindow()) {
        if (!filesForm->isShown()) {
            filesForm->show(createContentDialog(DialogType::TransferDialog));
        }

        navRailCtrl_->setActiveAction(QStringLiteral(""));
    } else {
        hideMainForms(nullptr);
        filesForm->show(contentLayout);
        setWindowTitle(fromDialogType(DialogType::TransferDialog));
        navRailCtrl_->setActiveAction(QStringLiteral("transfer"));
    }
}

void Widget::onCabinetClicked()
{
    if (!sharedCabinetForm) {
        return;
    }
    hideMainForms(nullptr);
    sharedCabinetForm->show(contentLayout);
    setWindowTitle(tr("共享文件柜"));
    navRailCtrl_->setActiveAction(NavRailActions::Cabinet);
}

void Widget::onIconClick(QSystemTrayIcon::ActivationReason reason)
{
    if (reason == QSystemTrayIcon::Trigger) {
        // 【修复·伪托盘点击 vs 真实单击】
        // Windows 外壳会在托盘图标被 NIM_MODIFY（qTox 有未读事件时每秒闪烁托盘图标）
        // 且鼠标恰好悬停其上时，补发一次 NIN_SELECT，Qt 把它转成 QSystemTrayIcon::Trigger。
        // 这就是"没碰鼠标、窗口却自己弹一下"的伪点击来源。
        //
        // 区分真伪不能再只看"处理器执行瞬间左键是否按住"：外壳回调是投递进消息队列的，
        // 快速单击往往在消息被处理前就已松手，于是真实点击也被误判丢弃 —— 表现为
        // "单击托盘打不开，只能用右键菜单里的显示"。改为看"距上次用户输入的毫秒数"：
        // 真实单击刚产生输入，间隔极小；悬停不动时的伪回调，间隔是数秒。
        // 同时保留"左键正被按住"这一路，覆盖长按慢点。
#ifdef Q_OS_WIN
        LASTINPUTINFO lii{};
        lii.cbSize = sizeof(LASTINPUTINFO);
        const DWORD idleMs = GetLastInputInfo(&lii) ? (GetTickCount() - lii.dwTime) : 0;
        const bool buttonHeld = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        if (!buttonHeld && idleMs > 1000) {
            qDebug().nospace() << "[TrayGuard] ignore synthetic tray Trigger (idleMs=" << idleMs << ")";
            return;
        }
#endif
        if (isHidden() || isMinimized()) {
            // 【修复】托盘左键恢复：统一走 forceShow()。它会在显示前后用“最小化前记忆的
            // 几何”校正被 Windows 挪到底部/边缘的错误位置，并武装抑制贴边宽限期——
            // 否则窗口会在正确显示前先被误判贴边吸到边缘收起来。
            qDebug() << "[ForceShowSrc] tray Trigger";
            forceShow();
            activateWindow();
        } else if (!isActiveWindow()) {
            activateWindow();
        } else {
            hide();
        }
    } else if (reason == QSystemTrayIcon::Unknown) {
        if (isHidden()) {
            // 【修复·伪激活】Unknown 不代表用户点击。Windows 外壳通知图标变化时会派发
            // 伪激活，照旧 forceShow 会把用户隐藏的窗口强行弹出，故一律忽略。
            qDebug() << "[TrayGuard] ignore tray Unknown activation";
        }
    }
}

void Widget::onShowSettings()
{
    QElapsedTimer setTimer;
    setTimer.start();
    if (settings.getSeparateWindow()) {
        if (!settingsWidget->isShown()) {
            settingsWidget->show(createContentDialog(DialogType::SettingDialog));
        }

        navRailCtrl_->setActiveAction(QStringLiteral(""));
    } else {
        hideMainForms(nullptr, true);
#ifdef Q_OS_ANDROID
        moveMobileContent(PAGE_SETTINGS);
#endif
        settingsWidget->show(contentLayout);
        setWindowTitle(fromDialogType(DialogType::SettingDialog));
        navRailCtrl_->setActiveAction(QStringLiteral("settings"));
    }

    const qint64 setMs = setTimer.elapsed();
    if (setMs > 30) {
        qDebug().nospace() << "[PerfGui] 打开设置页耗时=" << setMs << "ms";
    }
}

void Widget::setRequiredContentWidth(int width)
{
    if (requiredContentWidth == width)
        return;

    requiredContentWidth = qMax(0, width);
    updateMainWindowMinimumWidth();
}

void Widget::updateMainWindowMinimumWidth()
{
#ifdef Q_OS_ANDROID
    setMinimumWidth(0);return;
#endif
    // 基础下限：主窗口本身至少要能放下侧栏和工具栏。
    constexpr int kBaseMinWidth = 775;
    // 档案页内容的兜底上限：万一某处布局给出异常大的提示宽度，也不要把窗口撑到无法使用。
    constexpr int kContentWidthCap = 900;

    int required = kBaseMinWidth;

    if (requiredContentWidth > 0) {
        const int sideWidth = SidebarContainer::kTotalWidth;
        const int handleWidth = ui->mainSplitter->handleWidth();
        const int contentWidth = qMin(requiredContentWidth, kContentWidthCap);
        required = qMax(required, sideWidth + handleWidth + contentWidth);
    } else {
        // 没有内容页报要求时，也不能退回到"只有工具栏那么宽"，否则窗口能被拖到
        // 把侧栏以外的内容全部盖掉。至少要保证侧栏加内容区有一个基本可用的宽度。
        const int sideWidth = SidebarContainer::kTotalWidth;
        const int handleWidth = ui->mainSplitter->handleWidth();
        required = qMax(required, sideWidth + handleWidth + 400);
    }

    if (required != minimumWidth()) {
        setMinimumWidth(required);
    }

    // 老配置里可能存过比新下限更窄的尺寸，顶到下限，避免一启动就看到被盖住的内容。
    if (width() < minimumWidth()) {
        resize(minimumWidth(), height());
    }

    // 走 CrashDiag 通道输出：普通 qDebug 在 GUI 启动方式下进不了 %TEMP%\qtox_debug.log，
    // 而这份日志是核对最小宽度取值的主要依据。
    const QByteArray geomDiag = QStringLiteral("WindowGeom requiredContentWidth=%1 minWidth=%2 currentWidth=%3")
                                    .arg(requiredContentWidth)
                                    .arg(minimumWidth())
                                    .arg(width())
                                    .toUtf8();
    CRASH_DIAG_LOG(geomDiag.constData());
}

void Widget::showProfile() // onAvatarClicked, onUsernameClicked
{
    // 【自定义埋点】点击个人资料头像/名称的响应耗时检测；>100ms 视为卡顿
    QElapsedTimer avatarTimer;
    avatarTimer.start();

    if (settings.getSeparateWindow()) {
        if (!profileForm->isShown()) {
            auto* layout = createContentDialog(DialogType::ProfileDialog);
            // 档案内容由滚动区域承接，不按缩放后的内容宽度撑大外层窗口。
            profileForm->show(layout);
        }

        navRailCtrl_->setActiveAction(QStringLiteral(""));
    } else {
        // 与其他可滚动页面一致，保留用户选择的主窗口尺寸。
        hideMainForms(nullptr);
#ifdef Q_OS_ANDROID
        // Android: 把内容布局移到个人资料页
        moveMobileContent(PAGE_PROFILE);
#endif
        profileForm->show(contentLayout);
        setWindowTitle(fromDialogType(DialogType::ProfileDialog));
        navRailCtrl_->setActiveAction(QStringLiteral(""));
    }

    const qint64 avatarMs = avatarTimer.elapsed();
    if (avatarMs > 100) {
        qWarning().nospace() << "[AvatarLag] showProfile took " << avatarMs
                             << "ms (THRESHOLD 100ms)";
    }
}

void Widget::hideMainForms(GenericChatroomWidget* chatroomWidget, bool retainContent)
{
    CRASH_DIAG_LOG("hideMainForms ENTER");
    navRailCtrl_->setActiveAction(QStringLiteral(""));

    // 离开档案页后不再有"必须这么宽"的要求，把窗口下限降回基础值，
    // 否则档案页打开一次之后窗口就再也缩不回去了。
    setRequiredContentWidth(0);

    // 首页背景覆盖层退出时隐藏，避免遮挡后续聊天 / 设置等内容
    if (homePage != nullptr) {
        if (auto* prevParent = homePage->parentWidget()) {
            prevParent->removeEventFilter(homePage);
        }
        homePage->hide();
    }

    if (contentLayout != nullptr) {
        if (chatroomWidget != nullptr || retainContent) {
            CRASH_DIAG_LOG("hideMainForms: hiding chat widgets");
            // 切换到聊天：不清空/重建内容布局（避免每次点击好友导致整个 ChatForm
            // 及 QGraphicsScene 全量重排而卡顿几秒），但仍需清空头部 headWidget，
            // 否则新旧好友的头像栏会在 mainHead 中堆叠显示。
            QLayout* mainContentLayout = contentLayout->mainContent->layout();
            if (mainContentLayout) {
                for (int i = mainContentLayout->count() - 1; i >= 0; --i) {
                    QLayoutItem* item = mainContentLayout->itemAt(i);
                    if (!item) continue;
                    QWidget* w = item->widget();
                    if (w != nullptr) {
                        w->hide();
                    }
                }
            }
            QLayout* mainHeadLayout = contentLayout->mainHead->layout();
            if (mainHeadLayout) {
                while (mainHeadLayout->count() > 0) {
                    QLayoutItem* item = mainHeadLayout->takeAt(0);
                    if (!item) continue;
                    if (item->widget() != nullptr) {
                        item->widget()->hide();
                    }
                    delete item;
                }
            }
        } else {
            // 回到主页等场景：完整清空布局
            contentLayout->clear();
        }
    }

    // home 页是 contentWidget 的整窗覆盖层，离开首页时必须隐藏并解除事件过滤，
    // 否则会以最上层压住聊天/设置等其他页面
    if (homePage != nullptr) {
        if (QWidget* prevParent = homePage->parentWidget())
            prevParent->removeEventFilter(homePage);
        homePage->hide();
    }

    if (activeChatroomWidget != nullptr) {
        activeChatroomWidget->setAsInactiveChatroom();
    }

    activeChatroomWidget = chatroomWidget;
    CRASH_DIAG_LOG("hideMainForms EXIT");
}

void Widget::setUsername(const QString& username)
{
    if (username.isEmpty()) {
        ui->nameLabel->setText(tr("你的名字"));
        ui->nameLabel->setToolTip(tr("你的名字"));
    } else {
        ui->nameLabel->setText(username);
        // 【自定义】纯文本提示，交给全局折行过滤器 → 横排长条，避免无空格中文竖排窄条
        ui->nameLabel->setToolTip(username.simplified());
    }

    if (core && profilePicture) {
        const QPixmap avatar = profile.loadAvatar(core->getSelfPublicKey(), username);
        onSelfAvatarLoaded(avatar);
        if (profileForm) profileForm->onSelfAvatarLoaded(avatar);
        if (topAvatarBtn) refreshMobileChrome();
    }
    chatManager->getSharedMessageProcessorParams().onUserNameSet(username);
}

void Widget::onStatusMessageChanged(const QString& newStatusMessage)
{
    // Keep old status message until Core tells us to set it.
    core->setStatusMessage(newStatusMessage);
}

void Widget::setStatusMessage(const QString& statusMessage)
{
    ui->statusLabel->setText(statusMessage);
    // 【自定义】纯文本提示，交给全局折行过滤器 → 横排长条，避免无空格中文竖排窄条
    ui->statusLabel->setToolTip(statusMessage.simplified());
}

/**
 * @brief Plays a sound via the audioNotification AudioSink
 * @param sound Sound to play
 * @param loop if true, loop the sound until onStopNotification() is called
 */
void Widget::playNotificationSound(IAudioSink::Sound sound, bool loop, int soundEvent)
{
    if (!NotificationPolicy::shouldPlaySound(settings.getAudioOutDevEnabled(), settings.getNotify(), sound,
                                            settings.getIncomingCallSound())) {
        // don't try to play sounds if audio is disabled
        return;
    }

    // 来电铃声使用独立播放通道，避免收到消息时打断正在循环的铃声；
    // 非循环提示音每次播放前重建通道，避免连续来消息时复用同一 OpenAL 源导致漏响。
    const bool callSound = sound == IAudioSink::Sound::IncomingCall
        || sound == IAudioSink::Sound::OutgoingCall || sound == IAudioSink::Sound::CallEnd;
    auto& sink = callSound ? callNotification : audioNotification;
    if (!loop)
        sink.reset();
    if (sink == nullptr) {
        sink = std::unique_ptr<IAudioSink>(audio.makeSink());
        if (sink == nullptr) {
            static bool loggedSinkFailure = false;
            if (!loggedSinkFailure) {
                loggedSinkFailure = true;
                qWarning() << "无法创建提示音播放通道（后续将静默跳过）";
            }
            return;
        }
        sink->connectTo_finishedPlaying(this, [this, callSound]() {
            if (callSound) {
                callNotification.reset();
                incomingCallRinging = false;
            } else
                cleanupNotificationSound();
        });
    }

    if (callSound)
        incomingCallRinging = sound == IAudioSink::Sound::IncomingCall;
    if (soundEvent < 0) {
        if (sound == IAudioSink::Sound::NewMessage) soundEvent = NotificationSounds::ReceivedInactive;
        else if (sound == IAudioSink::Sound::IncomingCall) soundEvent = NotificationSounds::CallIncoming;
        else if (sound == IAudioSink::Sound::OutgoingCall) soundEvent = NotificationSounds::CallOutgoing;
        else if (sound == IAudioSink::Sound::CallEnd) soundEvent = NotificationSounds::CallEnd;
    }
    const QString custom = soundEvent >= 0 && soundEvent < NotificationSounds::Count
        ? NotificationSounds::selectedPath(settings.getPaths().getSettingsDirPath(), static_cast<NotificationSounds::Event>(soundEvent)) : QString();
    if (custom.isEmpty()) sink->playMono16Sound(sound);
    else sink->playMono16SoundFile(custom);

    if (loop) {
        sink->startLoop();
    }
}

void Widget::playSentMessageSound()
{
    const auto event = NotificationSounds::Sent;
    if (!NotificationSounds::selectedPath(settings.getPaths().getSettingsDirPath(), event).isEmpty())
        playNotificationSound(IAudioSink::Sound::NewMessage, false, event);
}

void Widget::cleanupNotificationSound()
{
    audioNotification.reset();
}

void Widget::incomingNotification(uint32_t friendNum)
{
    const auto& friendId = friendList->id2Key(friendNum);
    newFriendMessageAlert(friendId, {}, false);

    // loop until call answered or rejected
    playNotificationSound(IAudioSink::Sound::IncomingCall, true);
}

void Widget::outgoingNotification()
{
    // loop until call answered or rejected
    playNotificationSound(IAudioSink::Sound::OutgoingCall, true);
}



void Widget::onCallStart(uint32_t friendId)
{
    const ToxPk& toxPk = friendList->id2Key(friendId);
    // Check if we have such friend in the list
    // as toxPk can be a default value.
    Friend* f = friendList->findFriend(toxPk);
    if (f == nullptr) {
        qWarning() << "onCallStart: 找不到好友" << toxPk.toString();
        return;
    }
    if (friendWidgets.contains(toxPk)) {
        FriendWidget* widget = friendWidgets[toxPk];
        widget->startCall();
    }
}

void Widget::onCallEnd(uint32_t friendId)
{
    playNotificationSound(IAudioSink::Sound::CallEnd);
    const ToxPk& toxPk = friendList->id2Key(friendId);
    // Check if we have such friend in the list
    // as toxPk can be a default value.
    Friend* f = friendList->findFriend(toxPk);
    if (f == nullptr) {
        qWarning() << "onCallEnd: 找不到好友" << toxPk.toString();
        return;
    }
    if (friendWidgets.contains(toxPk)) {
        FriendWidget* widget = friendWidgets[toxPk];
        widget->stopCall();
    }
}

/**
 * @brief Widget::onStopNotification Stop the notification sound.
 */
void Widget::onStopNotification()
{
    incomingCallRinging = false;
    callNotification.reset();
    audioNotification.reset();
}

/**
 * @brief Dispatches file to the appropriate chat log and accepts the transfer if necessary
 */
void Widget::dispatchFile(ToxFile file)
{
    // 群聊文件走 dispatchConferenceFile
    if (file.isConference) {
        dispatchConferenceFile(file);
        return;
    }

    // 头像及旧版误续传的无名内部任务，不创建消息卡片或落入聊天历史。
    if (!file.isChatFile()) {
        return;
    }

    const auto& friendId = friendList->id2Key(file.friendId);
    Friend* f = friendList->findFriend(friendId);
    if (f == nullptr) {
        qWarning() << "dispatchFile: 找不到好友" << friendId.toString();
        return;
    }

    auto pk = f->getPublicKey();
    const auto senderPk = (file.direction == ToxFile::SENDING) ? core->getSelfPublicKey() : pk;
    if (VoiceMessageRecall::recalled(senderPk, file)) {
        if (auto* chatLog = chatManager->getFriendChatLog(pk)) chatLog->onFileUpdated(senderPk, file);
        if (file.status == ToxFile::INITIALIZING || file.status == ToxFile::TRANSMITTING
            || file.status == ToxFile::PAUSED) {
            core->getCoreFile()->cancelFileTransfer(file);
        }
        return;
    }

    if (file.status == ToxFile::INITIALIZING && file.direction == ToxFile::RECEIVING) {
        const QString directory = settings.getAutoAcceptFileDirectory(
            file.fileName, file.progress.getFileSize(), pk);
        if (!directory.isEmpty()) acceptFileTransfer(file, directory);
    }

    qDebug() << "[FT_DEBUG] dispatchFile dir=" << file.direction << "status=" << file.status << "isConf=" << file.isConference << "friendId=" << file.friendId << "fileNum=" << file.fileNum << "name=" << file.fileName;
    if (auto* chatLog = chatManager->getFriendChatLog(pk)) {
        qDebug() << "[FT_DEBUG] dispatchFile has chatLog for friend";
        chatLog->onFileUpdated(senderPk, file);
    } else {
        qDebug() << "[FT_DEBUG] dispatchFile NO chatLog for friend pk=" << pk.toString().left(8);
    }

    filesForm->onFileUpdated(file);
}

void Widget::dispatchFileWithBool(ToxFile file, bool pausedOrBroken)
{
    std::ignore = pausedOrBroken;
    dispatchFile(file);
}

void Widget::dispatchFileSendFailed(uint32_t friendId, const QString& fileName)
{
    const auto& friendPk = friendList->id2Key(friendId);

    auto chatForm = chatForms.find(friendPk);
    if (chatForm == chatForms.end()) {
        return;
    }

    chatForm.value()->addSystemInfoMessage(QDateTime::currentDateTime(),
                                           SystemMessageType::fileSendFailed, {fileName});
}

void Widget::dispatchConferenceFile(ToxFile file)
{
    const ConferenceId persistentId = core->getConferencePersistentId(file.conferenceId);

    // 【自定义修改】把群聊文件传输写入群聊聊天记录，使聊天窗口显示 FileTransferWidget
    // 发送方=自己则归属自己，否则归属群成员发送方公钥（announce 时已记录）
    ToxPk senderPk = (file.direction == ToxFile::SENDING)
                         ? core->getSelfPublicKey()
                         : file.conferenceSenderPk;
    if (senderPk.isEmpty()) {
        senderPk = core->getSelfPublicKey();
    }

    if (VoiceMessageRecall::recalled(senderPk, file)) {
        if (auto* log = chatManager->getConferenceChatHistory(persistentId)) log->onFileUpdated(senderPk, file);
        if (file.status == ToxFile::INITIALIZING || file.status == ToxFile::TRANSMITTING
            || file.status == ToxFile::PAUSED) {
            core->getCoreFile()->cancelFileTransfer(file);
        }
        return;
    }
    if (file.status == ToxFile::INITIALIZING && file.direction == ToxFile::RECEIVING) {
        const QString directory = settings.getAutoAcceptFileDirectory(file.fileName, file.progress.getFileSize());
        if (!directory.isEmpty()) acceptFileTransfer(file, directory);
    }


    ChatHistory* chatLog = chatManager->getConferenceChatHistory(persistentId);
    if (chatLog != nullptr) {
        chatLog->onFileUpdated(senderPk, file);
    } else {
        qWarning() << "dispatchConferenceFile: No conference chat log for" << persistentId.toString();
    }

    // 更新全局文件传输表单
    filesForm->onFileUpdated(file);
}

void Widget::onConferenceFileReceiveRequested(const ToxFile& file)
{
    const ConferenceId persistentId = core->getConferencePersistentId(file.conferenceId);
    auto formIt = conferenceForms.find(persistentId);
    if (formIt == conferenceForms.end()) {
        qWarning() << "onConferenceFileReceiveRequested: No conference form for" << file.conferenceId;
        return;
    }

    const QString directory = settings.getAutoAcceptFileDirectory(file.fileName, file.progress.getFileSize());
    if (!directory.isEmpty()) {
        acceptFileTransfer(file, directory);
        return;
    }

    // 弹出保存文件对话框，由接收方自己选择是否接收及保存位置
    const QString path = QFileDialog::getSaveFileName(nullptr, tr("保存文件为..."),
                                                       QDir::homePath() + '/' + file.fileName);
    if (path.isEmpty()) {
        // 用户取消接收，本地清除接收文件条目
        core->getCoreFile()->cancelConferenceFileRecv(file.conferenceId, file.fileNum);
        return;
    }

    core->getCoreFile()->acceptConferenceFileRecvRequest(file.conferenceId, file.fileNum, path);
}

void Widget::onRejectCall(uint32_t friendId)
{
    CoreAV* const av = core->getAv();
    av->cancelCall(friendId);
}

void Widget::onFriendModelAdded(Friend* newFriend, std::shared_ptr<FriendChatroom> chatroom,
                                std::shared_ptr<FriendMessageDispatcher> friendMessageDispatcher,
                                std::shared_ptr<ChatHistory> chatHistory)
{
    const ToxPk& friendPk = newFriend->getPublicKey();
    if (remoteControlManager) {
        remoteControlManager->setFriendPublicKey(newFriend->getId(), friendPk);
    }

    // 【自定义埋点】懒加载：启动加载好友性能分析。单好友生命周期：模型加载→列表插入→懒建窗口
    if (!friendAddLogStarted) {
        friendAddLogStarted = true;
        friendAddTimer.start();
        qDebug().nospace() << "[BootFriend] start building friend list";
    }
    friendAddCount++;
    const qint64 addTick = friendAddTimer.elapsed();
    if (friendAddCount <= 3 || (friendAddCount % 10 == 0)) {
        qDebug().nospace() << "[BootFriend] #" << friendAddCount << " struct at " << addTick << "ms";
    }
    // 重启式完成检测：100ms 内无新好友加入，判定批量加载完成并打印总结
    if (friendAddDoneTimer == nullptr) {
        friendAddDoneTimer = new QTimer(this);
        friendAddDoneTimer->setSingleShot(true);
        connect(friendAddDoneTimer, &QTimer::timeout, this, [this]() {
            qDebug().nospace() << "[BootFriend] list COMPLETE: " << friendAddCount
                               << " friends in " << friendAddTimer.elapsed() << "ms";
        });
    }
    friendAddDoneTimer->start(100);

    const auto compact = settings.getCompactLayout();
    auto* widget =
        new FriendWidget(chatroom, compact, settings, style, *messageBoxManager, profile, this);
    connectFriendWidget(*widget);

    friendWidgets[friendPk] = widget;
#ifdef Q_OS_ANDROID
    connect(chatHistory.get(), &IChatLog::itemUpdated, widget, [this]{scheduleMobileContactsRefresh();});
    for(auto signal:{&Friend::eventFlagChanged,&Friend::typingChanged})connect(newFriend,signal,this,[this]{scheduleMobileContactsRefresh();});
    connect(newFriend,&Friend::displayedNameChanged,this,[this]{scheduleMobileContactsRefresh();});
    connect(newFriend,&Friend::statusChanged,this,[this]{scheduleMobileContactsRefresh();});
    connect(newFriend,&Friend::statusMessageChanged,this,[this]{scheduleMobileContactsRefresh();});
    connect(newFriend,&Friend::unreadMessagesChanged,this,[this]{scheduleMobileContactsRefresh();});
    connect(newFriend,&QObject::destroyed,this,[this]{scheduleMobileContactsRefresh();});
    scheduleMobileContactsRefresh();
#endif


    chatListWidget->addFriendWidget(widget);
    qtoxDiagnosticEvent("单聊", "好友条目已绑定", QStringLiteral("好友=%1 条目对象=%2 好友条目总数=%3")
        .arg(newFriend->getId()).arg(reinterpret_cast<quintptr>(widget), 0, 16).arg(friendWidgets.size()), 1000);

    // 【自定义修改】懒加载：此处不再创建 ChatForm 及加载头像，仅保存轻量元数据，
    // 首次打开聊天窗口时由 ensureFriendForm() 完成全部创建工作（含本函数原有全套连接）
    LazyFriendData data;
    data.newFriend = newFriend;
    data.chatroom = chatroom;
    data.dispatcher = friendMessageDispatcher;
    data.chatHistory = chatHistory;
    lazyFriendData[friendPk] = data;

    auto notifyReceivedConnection =
        connect(friendMessageDispatcher.get(), &IMessageDispatcher::messageReceived, this,
                [this, friendPk](const ToxPk& author, const Message& message) {
                    std::ignore = author;
                    newFriendMessageAlert(friendPk, message.content);
                });

    friendAlertConnections.insert(friendPk, notifyReceivedConnection);
    connect(newFriend, &Friend::aliasChanged, this, &Widget::onFriendAliasChanged);
    connect(newFriend, &Friend::displayedNameChanged, this, &Widget::onFriendDisplayedNameChanged);
    connect(newFriend, &Friend::statusChanged, this, &Widget::onFriendStatusChanged);
    connect(newFriend, &Friend::statusMessageChanged, this, &Widget::onFriendStatusMessageUpdated);
    // 好友未读标志变化 → 刷新"好友"标签角标
    connect(newFriend, &Friend::eventFlagChanged, this, [this](bool) { updateFriendTabBadge(); });

    connect(widget, &FriendWidget::newWindowOpened, this, &Widget::openNewDialog);
    connect(widget, &FriendWidget::chatroomWidgetClicked, this, &Widget::onChatroomWidgetClicked);
    connect(widget, &FriendWidget::copyFriendIdToClipboard, this, &Widget::copyFriendIdToClipboard);
    connect(widget, &FriendWidget::contextMenuCalled, widget, &FriendWidget::onContextMenuCalled);
    connect(widget, &FriendWidget::removeFriend, this, qOverload<const ToxPk&>(&Widget::removeFriend));


    // 【自定义】未读清零时更新托盘：把该好友移出闪动队列，切换到下一个未读发送者
    connect(newFriend, &Friend::unreadMessagesChanged, this, [this, friendPk](int count) {
        updateFriendTabBadge();
        if (count == 0) {
            removeTrayUnreadSender(friendPk, false, ConferenceId());
        }
        updateTrayForUnread();
    });
}

/* 【自定义】懒加载：为好友创建并缓存 ChatForm（含全套连接/头像/活跃时间）。已有则直接返回。
 * 原 onFriendModelAdded 中与 ChatForm 强绑定的逻辑全部移入此处，启动时不再为每个好友建窗。
 * 返回空表示好友数据缺失（理论不发生）。 */
ChatForm* Widget::ensureFriendForm(const ToxPk& friendPk)
{
    CRASH_DIAG_LOG("ensureFriendForm ENTER");
    auto it = chatForms.find(friendPk);
    if (it != chatForms.end()) {
        CRASH_DIAG_LOG("ensureFriendForm: return cached");
        return it.value().data();
    }

    const auto lazyIt = lazyFriendData.find(friendPk);
    if (lazyIt == lazyFriendData.end()) {
        qWarning() << "ensureFriendForm: no lazy data for" << friendPk.toString();
        CRASH_DIAG_LOG("ensureFriendForm: no lazy data");
        return nullptr;
    }
    const LazyFriendData data = lazyIt.value();
    if (data.newFriend == nullptr || data.chatroom == nullptr || data.dispatcher == nullptr
        || data.chatHistory == nullptr) {
        qWarning() << "ensureFriendForm: lazy data has null ptr";
        CRASH_DIAG_LOG("ensureFriendForm: null lazy ptr");
        lazyFriendData.erase(lazyIt);
        return nullptr;
    }
    if (friendList == nullptr) {
        qWarning() << "ensureFriendForm: null friendList";
        CRASH_DIAG_LOG("ensureFriendForm: null friendList");
        return nullptr;
    }
    // 从头像/数据库构建的角度看，此调用发生在用户操作线程（GUI 线程），耗时记档
    QElapsedTimer buildTimer;
    buildTimer.start();
    CRASH_DIAG_LOG("ensureFriendForm: before new ChatForm");

    auto* friendForm =
        new ChatForm(profile, data.newFriend, *data.chatHistory, *data.dispatcher, *documentCache,
                     *smileyPack, cameraSource, settings, style, *messageBoxManager,
                     *contentDialogManager, *friendList, *conferenceList);
    CRASH_DIAG_LOG("ensureFriendForm: ChatForm created");
    connect(friendForm, &ChatForm::updateFriendActivity, this, &Widget::updateFriendActivity);
    connect(friendForm, &ChatForm::friendInfoRequested, this, &Widget::showFriendInfoPage);

    chatForms[friendPk] = QSharedPointer<ChatForm>(friendForm);

    const auto activityTime = settings.getFriendActivity(friendPk);
    const auto chatTime = friendForm->getLatestTime();
    if (chatTime > activityTime && chatTime.isValid()) {
        settings.setFriendActivity(friendPk, chatTime);
    }
    chatListWidget->itemsChanged();

    connect(friendForm, &ChatForm::incomingNotification, this, &Widget::incomingNotification);
    connect(friendForm, &ChatForm::outgoingNotification, this, &Widget::outgoingNotification);
    connect(friendForm, &ChatForm::stopNotification, this, &Widget::onStopNotification);
    connect(friendForm, &ChatForm::startCallNotification, this, &Widget::onCallStart);
    connect(friendForm, &ChatForm::endCallNotification, this, &Widget::onCallEnd);
    connect(friendForm, &ChatForm::rejectCall, this, &Widget::onRejectCall);

    // 聊天头部按需加载，侧栏头像由FriendWidget自行维护。
    const QPixmap avatar = profile.loadAvatar(friendPk, data.newFriend->getDisplayedName());
    if (!avatar.isNull()) {
        friendForm->onAvatarChanged(friendPk, avatar);
    }

    lazyFriendData.erase(lazyIt);

    const qint64 buildMs = buildTimer.elapsed();
    if (buildMs > 100) {
        // 【日志精简】懒加载耗时属于性能诊断，默认不写盘（需要时设 QTOX_DIAG_LOG=1）。
        qDebug().nospace() << "[LazyBuild] " << data.newFriend->getDisplayedName()
                             << " ChatForm built in " << buildMs << "ms (THRESHOLD 100ms)";
    } else {
        qDebug().nospace() << "[LazyBuild] " << data.newFriend->getDisplayedName()
                           << " ChatForm built in " << buildMs << "ms";
    }
    CRASH_DIAG_LOG("ensureFriendForm EXIT");
    return friendForm;
}

// 窗口几何保存只等待布局宽限期，不再依赖批量构建全部好友窗口。
void Widget::finishStartupLayout()
{
    if (geomController_ != nullptr) geomController_->finishStartupGrace();
    if (!saveGeometryTimer_) {
        saveGeometryTimer_ = new QTimer(this);
        saveGeometryTimer_->setSingleShot(true);
        saveGeometryTimer_->setInterval(500);
        connect(saveGeometryTimer_, &QTimer::timeout, this, &Widget::saveWindowGeometry);
    }
}

/* 【自定义】懒加载兜底：来电时如果该好友的聊天窗口尚未创建（未点开过），强制作出来再转发，
 * 避免丢失来电。原实现由每个 ChatForm 各自连接 CoreAV::avInvite，窗口不存在时来电会被丢弃。 */
void Widget::onRouteAvInvite(uint32_t friendId, bool video)
{
    const ToxPk& friendPk = friendList->id2Key(friendId);
    if (friendPk.isEmpty()) {
        qWarning() << "onRouteAvInvite: unknown friendId" << friendId;
        return;
    }

    if (ChatForm* chatForm = ensureFriendForm(friendPk)) {
        chatForm->onAvInvite(friendId, video);
    }
}

void Widget::addFriendFailed(const ToxPk& userId, const QString& errorInfo)
{
    std::ignore = userId;
    QString info = QString(tr("无法发送好友请求"));
    if (!errorInfo.isEmpty()) {
        info = info + QStringLiteral(": ") + errorInfo;
    }

    QMessageBox::critical(nullptr, tr("错误"), info);
}

void Widget::onFriendStatusChanged(const ToxPk& friendPk, Status::Status status)
{
    FriendWidget* widget = friendWidgets[friendPk];

    if (Status::isOnline(status)) {
        chatListWidget->moveWidget(widget, Status::Status::Online);
    } else {
        chatListWidget->moveWidget(widget, Status::Status::Offline);
    }
    if (sharedFileManager) {
        if (const Friend* f = friendList->findFriend(friendPk)) {
            sharedFileManager->setFriendOnline(f->getId(), friendPk, Status::isOnline(status));
        }
    }

    widget->updateStatusLight();
    if (widget->isActive()) {
        setWindowTitle(widget->getTitle());
    }

    contentDialogManager->updateFriendStatus(friendPk);
}

void Widget::onFriendStatusMessageUpdated(const ToxPk& friendPk, const QString& message)
{
    friendWidgets[friendPk]->setStatusMsg(message);
    if (chatForms.contains(friendPk)) {
        chatForms[friendPk]->setStatusMessage(message);
    }
}

void Widget::onFriendDisplayedNameChanged(const QString& displayed)
{
    auto* f = qobject_cast<Friend*>(sender());
    const auto& friendPk = f->getPublicKey();
    for (Conference* c : conferenceList->getAllConferences()) {
        if (c->getPeerList().contains(friendPk)) {
            c->updateUsername(friendPk, displayed);
        }
    }

    FriendWidget* friendWidget = friendWidgets[f->getPublicKey()];
    if (friendWidget->isActive()) {
        formatWindowTitle(displayed);
    }

    chatListWidget->itemsChanged();
}

void Widget::onFriendAliasChanged(const ToxPk& friendId, const QString& alias)
{
    settings.setFriendAlias(friendId, alias);
    settings.savePersonal();

    // 【自定义修复】好友备注修改后，同步刷新所有群内该成员的显示名（群详情页/@弹窗立即更新）
    Friend* f = friendList->findFriend(friendId);
    if (f != nullptr) {
        for (Conference* c : conferenceList->getAllConferences()) {
            if (c->getPeerList().contains(friendId)) {
                c->updateUsername(friendId, f->getDisplayedName());
            }
        }
    }
}

void Widget::onChatroomWidgetClicked(GenericChatroomWidget* widget)
{
    CRASH_DIAG_LOG("onChatroomWidgetClicked");
    if (widget == nullptr) {
        qWarning() << "onChatroomWidgetClicked: null widget";
        CRASH_DIAG_LOG("onChatroomWidgetClicked: null widget");
        return;
    }
    openDialog(widget, /* newWindow = */ false);
}

void Widget::onNotificationClicked(QObject* target)
{
    // 【点击通知打开聊天】打开通知对应的聊天窗口并激活主窗口。
    // 好友/群聊在构建通知时都把各自的聊天列表控件放进 NotificationData::target，
    // 这里用同一套 qobject_cast + onChatroomWidgetClicked 处理，不区分类型、不散写。
    auto* chatroomWidget = qobject_cast<GenericChatroomWidget*>(target);
    if (chatroomWidget == nullptr) {
        return;
    }

    // 若主窗口被最小化/隐藏，先恢复再跳转，否则打开了也看不见
    if (isMinimized()) {
        setWindowState(windowState() & ~Qt::WindowMinimized);
    }
    if (isHidden()) {
        forceShow();
    }
    raise();
    activateWindow();

    onChatroomWidgetClicked(chatroomWidget);
}

void Widget::openNewDialog(GenericChatroomWidget* widget)
{
    openDialog(widget, /* newWindow = */ true);
}

void Widget::openDialog(GenericChatroomWidget* widget, bool newWindow)
{
    CRASH_DIAG_LOG("openDialog ENTER");
    if (widget == nullptr) {
        qWarning() << "openDialog: null widget";
        CRASH_DIAG_LOG("openDialog: null widget");
        return;
    }
    QElapsedTimer openTimer;
    openTimer.start();

    widget->resetEventFlags();
    widget->updateStatusLight();

    GenericChatForm* form;
    const Friend* frnd = widget->getFriend();
    const Conference* conference = widget->getConference();
    bool chatFormIsSet;
    if (frnd != nullptr) {
        // 【自定义】懒加载：打开聊天时若 ChatForm 尚未创建，此处现建（含历史/头像/全套连接）
        const ToxPk frndPk = frnd->getPublicKey();
        CRASH_DIAG_LOG("openDialog: before ensureFriendForm");
        if (friendList != nullptr && friendList->findFriend(frndPk) == nullptr) {
            qWarning() << "openDialog: friend not found in friendList, abort";
            CRASH_DIAG_LOG("openDialog: friend missing from list");
            return;
        }
        form = ensureFriendForm(frndPk);
        CRASH_DIAG_LOG("openDialog: after ensureFriendForm");
        const qint64 ensureMs = openTimer.elapsed();
        if (contentDialogManager != nullptr) {
            contentDialogManager->focusChat(frnd->getPersistentId());
        }
        const qint64 focusMs = openTimer.elapsed();
        chatFormIsSet = contentDialogManager != nullptr
            && contentDialogManager->chatWidgetExists(frnd->getPersistentId());
        if (focusMs > 30) {
            qDebug().nospace() << "[OpenDialog] friend ensure=" << ensureMs << "ms focus=" << (focusMs - ensureMs) << "ms";
        }
    } else {
        form = conferenceForms[conference->getPersistentId()].data();
        contentDialogManager->focusChat(conference->getPersistentId());
        chatFormIsSet = contentDialogManager->chatWidgetExists(conference->getPersistentId());
    }

    if (form == nullptr) {
        qWarning() << "openDialog: no chat form for" << widget->getTitle();
        return;
    }

    if ((chatFormIsSet || form->isVisible()) && !newWindow) {
        return;
    }

    if (settings.getSeparateWindow() || newWindow) {
        ContentDialog* dialog = nullptr;

        if (!settings.getDontGroupWindows() && !newWindow) {
            dialog = contentDialogManager->current();
        }

        if (dialog == nullptr) {
            dialog = createContentDialog();
        }

        dialog->show();

        if (frnd != nullptr) {
            addFriendDialog(frnd, dialog);
        } else {
            addConferenceDialog(conference, dialog);
        }

        dialog->raise();
        dialog->activateWindow();
    } else {
        CRASH_DIAG_LOG("openDialog: hideMainForms START");
        hideMainForms(widget);
        CRASH_DIAG_LOG("openDialog: hideMainForms DONE");
        const qint64 hideMs = openTimer.elapsed();
#ifdef Q_OS_ANDROID
        moveMobileContent(PAGE_CHAT);
#endif
        if (frnd != nullptr) {
            CRASH_DIAG_LOG("openDialog: show friend form");
            form->show(contentLayout);
        } else {
            CRASH_DIAG_LOG("openDialog: show conference form");
            conferenceForms[conference->getPersistentId()]->show(contentLayout);
        }
        CRASH_DIAG_LOG("openDialog: show DONE");
        const qint64 showMs = openTimer.elapsed();
        widget->setAsActiveChatroom();
        // 【自定义】原连接形式（chatroomWidgetClicked→focusInput）已改由打开路径统一触发
        form->focusInput();
        setWindowTitle(widget->getTitle());
        const qint64 totalMs = openTimer.elapsed();
        if (totalMs > 50) {
            // 【日志精简】打开对话耗时属于性能诊断，默认不写盘（需要时设 QTOX_DIAG_LOG=1）。
            qDebug().nospace() << "[OpenDialog] SLOW total=" << totalMs
                                << "ms ensure/focus=" << hideMs
                                << "ms hideMainForms=" << (showMs - hideMs)
                                << "ms show=" << (totalMs - showMs) << "ms";
        }
#ifdef Q_OS_ANDROID
        showMobileChatFullscreen();
#endif
    }
    CRASH_DIAG_LOG("openDialog EXIT");
}

void Widget::addFriendDialog(const Friend* frnd, ContentDialog* dialog)
{
    addFriendDialogImpl(frnd, dialog, true);
}

void Widget::addFriendDialogImpl(const Friend* frnd, ContentDialog* dialog, bool selectChat)
{
    const ToxPk& friendPk = frnd->getPublicKey();
    ContentDialog* contentDialog = contentDialogManager->getFriendDialog(friendPk);
    const bool isSeparate = settings.getSeparateWindow();
    FriendWidget* widget = friendWidgets[friendPk];
    const bool isCurrent = activeChatroomWidget == widget;
    if ((contentDialog == nullptr) && !isSeparate && isCurrent) {
        onAddClicked();
    }

    auto* form = ensureFriendForm(friendPk);
    if (form == nullptr) {
        qWarning() << "addFriendDialog: no chat form for" << friendPk.toString();
        return;
    }
    auto chatroom = chatManager->getFriendChatroom(friendPk);
    FriendWidget* friendWidget = contentDialogManager->addFriendToDialog(dialog, chatroom, form, selectChat);

    friendWidget->setStatusMsg(widget->getStatusMsg());

    auto widgetRemoveFriend = QOverload<const ToxPk&>::of(&Widget::removeFriend);
    connect(friendWidget, &FriendWidget::removeFriend, this, widgetRemoveFriend);
    connect(friendWidget, &FriendWidget::middleMouseClicked, dialog,
            [=]() { dialog->removeFriend(friendPk); });
    connect(friendWidget, &FriendWidget::copyFriendIdToClipboard, this,
            &Widget::copyFriendIdToClipboard);
    connect(friendWidget, &FriendWidget::newWindowOpened, this, &Widget::openNewDialog);

    // Signal transmission from the created `friendWidget` (which shown in
    // ContentDialog) to the `widget` (which shown in main widget)
    // FIXME: emit should be removed
    connect(friendWidget, &FriendWidget::contextMenuCalled, widget,
            [=](QContextMenuEvent* event) { emit widget->contextMenuCalled(event); });

    connect(friendWidget, &FriendWidget::chatroomWidgetClicked, widget,
            [widget](GenericChatroomWidget* w) {
                std::ignore = w;
                emit widget->chatroomWidgetClicked(widget);
            });
    connect(friendWidget, &FriendWidget::newWindowOpened, widget, [widget](GenericChatroomWidget* w) {
        std::ignore = w;
        emit widget->newWindowOpened(widget);
    });

}

void Widget::addConferenceDialog(const Conference* conference, ContentDialog* dialog)
{
    const ConferenceId& conferenceId = conference->getPersistentId();
    ContentDialog* conferenceDialog = contentDialogManager->getConferenceDialog(conferenceId);
    const bool separated = settings.getSeparateWindow();
    Q_ASSERT(conferenceWidgets.contains(conferenceId));
    ConferenceWidget* widget = conferenceWidgets[conferenceId];
    const bool isCurrentWindow = activeChatroomWidget == widget;
    if ((conferenceDialog == nullptr) && !separated && isCurrentWindow) {
        onAddClicked();
    }

    auto* chatForm = conferenceForms[conferenceId].data();
    auto chatroom = chatManager->getConferenceRoom(conferenceId);
    auto* conferenceWidget = contentDialogManager->addConferenceToDialog(dialog, chatroom, chatForm);

    auto removeConference = qOverload<const ConferenceId&>(&Widget::removeConference);
    connect(conferenceWidget, &ConferenceWidget::removeConference, this, removeConference);
    connect(conferenceWidget, &ConferenceWidget::chatroomWidgetClicked, chatForm,
            &GenericChatForm::focusInput);
    connect(conferenceWidget, &ConferenceWidget::middleMouseClicked, dialog,
            [=]() { dialog->removeConference(conferenceId); });
    connect(conferenceWidget, &ConferenceWidget::chatroomWidgetClicked, chatForm,
            &GenericChatForm::focusInput);
    connect(conferenceWidget, &ConferenceWidget::newWindowOpened, this, &Widget::openNewDialog);

    // Signal transmission from the created `conferenceWidget` (which shown in
    // ContentDialog) to the `widget` (which shown in main widget)
    // FIXME: emit should be removed
    connect(conferenceWidget, &ConferenceWidget::chatroomWidgetClicked, widget,
            [widget](GenericChatroomWidget* w) {
                std::ignore = w;
                emit widget->chatroomWidgetClicked(widget);
            });

    connect(conferenceWidget, &ConferenceWidget::newWindowOpened, widget,
            [widget](GenericChatroomWidget* w) {
                std::ignore = w;
                emit widget->newWindowOpened(widget);
            });
}

bool Widget::newFriendMessageAlert(const ToxPk& friendId, const QString& text, bool sound,
                                   QString filename, size_t filesize)
{
    // 【诊断】未读告警打点：记录文本是否为空，配合 [MsgFilter]/[CustRecv] 排查"空消息"
    qDebug().nospace() << "[UnreadAlert] textEmpty=" << text.isEmpty() << " len=" << text.size();
    bool hasActive;
    QWidget* currentWindow;
    ContentDialog* contentDialog = contentDialogManager->getFriendDialog(friendId);
    Friend* f = friendList->findFriend(friendId);
    if (f == nullptr) {
        qWarning() << "newFriendMessageAlert: unknown friend" << friendId.toString();
        return false;
    }

    // 单好友免打扰：该好友来消息时不响铃不弹通知，仅保留未读角标
    const bool muted = settings.isFriendMuted(friendId.toString());

    if (contentDialog != nullptr) {
        currentWindow = contentDialog->window();
        hasActive = contentDialogManager->isChatActive(friendId);
    } else {
        const auto displayedForm = chatForms.value(friendId);
        const bool alreadyDisplayed = displayedForm && displayedForm->isVisible();
        if (settings.getSeparateWindow() && settings.getShowWindow() && settings.getNotify()
            && !muted && !alreadyDisplayed) {
            if (settings.getDontGroupWindows()) {
                contentDialog = createContentDialog();
            } else {
                contentDialog = contentDialogManager->current();
                if (contentDialog == nullptr) {
                    contentDialog = createContentDialog();
                }
            }

            addFriendDialogImpl(f, contentDialog, false);
            currentWindow = contentDialog->window();
            hasActive = contentDialogManager->isChatActive(friendId);
        } else {
            currentWindow = window();
            FriendWidget* widget = friendWidgets[friendId];
            hasActive = isChatroomVisible(widget);
        }
    }

    const bool needsAttention = NotificationPolicy::needsAttention(hasActive,
        currentWindow->isMinimized() || !currentWindow->isActiveWindow());
    const bool shouldNotify = NotificationPolicy::shouldNotify(settings.getNotify(), muted, needsAttention);
    const bool alertHandled = newMessageAlert(currentWindow, hasActive,
        !muted && sound, !muted);

    if (alertHandled) {
        FriendWidget* widget = friendWidgets[friendId];
        if (widget == nullptr) {
            qWarning() << "newFriendMessageAlert: no friend widget for" << friendId.toString();
            return false;
        }
        f->setEventFlag(shouldNotify);
        // 【自定义】未读数气泡：仅当该好友聊天未处于前置激活时累加，打开即清零
        if (needsAttention) {
            f->addUnreadMessage();
            // 【自定义】记录"最新未读发送者"，并把托盘图标换成该好友头像闪动
            if (shouldNotify)
                pushTrayUnreadSender(friendId, false, ConferenceId());
            updateTrayForUnread();
        }
        widget->updateStatusLight();
#ifdef Q_OS_ANDROID
        if (shouldNotify && !text.isEmpty()) {
            const auto context = QNativeInterface::QAndroidApplication::context();
            const auto key = QJniObject::fromString(QStringLiteral("f:") + friendId.toString());
            const auto title = QJniObject::fromString(f->getDisplayedName());
            const auto body = QJniObject::fromString(text);
            QJniObject::callStaticMethod<void>("io/github/qtox/android/MobilePlatform", "showMessageNotification",
                "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)V",
                context, key.object<jstring>(), title.object<jstring>(), body.object<jstring>());
        }
#endif
        ui->friendList->trackWidget(settings, style, widget);
        if (shouldNotify && notifier != nullptr) {
            NotificationData notificationData;
            if (filename.isEmpty()) {
                if (text.isEmpty()) {
                    notificationData = notificationGenerator->incomingCallNotification(f);
                } else {
                    notificationData = notificationGenerator->friendMessageNotification(f, text);
                }
            } else {
                notificationData =
                    notificationGenerator->fileTransferNotification(f, filename, filesize);
            }
            notificationData.target = friendWidgets.value(friendId);
            notifier->notifyMessage(notificationData);
        }

        if (contentDialog == nullptr) {
            if (hasActive) {
                setWindowTitle(widget->getTitle());
            }
        } else {
            contentDialogManager->updateFriendStatus(friendId);
        }

        return true;
    }

    return false;
}

bool Widget::newConferenceMessageAlert(const ConferenceId& conferenceId, const ToxPk& authorPk,
                                       const QString& message, bool notify)
{
    QtoxDiagnosticScope diagnostic("处理群消息提醒", -1, this);
    bool hasActive;
    QWidget* currentWindow;
    ContentDialog* contentDialog = contentDialogManager->getConferenceDialog(conferenceId);
    Conference* c = conferenceList->findConference(conferenceId);
    ConferenceWidget* widget = conferenceWidgets.value(conferenceId);
    if (c == nullptr || widget == nullptr) {
        qWarning().nospace() << "[GroupLifecycle] dropped late message alert conf="
                             << conferenceId.toString().left(16);
        return false;
    }

    if (contentDialog != nullptr) {
        currentWindow = contentDialog->window();
        hasActive = contentDialogManager->isChatActive(conferenceId);
    } else {
        currentWindow = window();

        hasActive = isChatroomVisible(widget);
    }

    const QPointer<Conference> modelAlive(c);
    const QPointer<ConferenceWidget> viewAlive(widget);
    const bool muted = settings.isConferenceMuted(conferenceId.toString());
    const bool needsAttention = NotificationPolicy::needsAttention(hasActive,
        currentWindow->isMinimized() || !currentWindow->isActiveWindow());
    const bool shouldNotify = NotificationPolicy::shouldNotify(settings.getNotify(), muted, needsAttention);
    diagnostic.stage("提醒策略已确定，处理窗口与声音");
    newMessageAlert(currentWindow, hasActive, !muted, !muted && notify);
    if (!modelAlive || !viewAlive) { diagnostic.stage("群对象已释放，停止提醒"); return false; }

    c->setEventFlag(shouldNotify);
    if (!modelAlive || !viewAlive) { diagnostic.stage("群对象已释放，停止提醒"); return false; }
    // 【自定义】未读数气泡：仅当该群聊天未处于前置激活时累加，打开或聚焦即清零
    if (needsAttention) {
        c->addUnreadMessage();
        if (!modelAlive || !viewAlive) { diagnostic.stage("群对象已释放，停止提醒"); return false; }
        // 【自定义】群聊未读：托盘头像用"最新发言成员"而非群头像
        if (shouldNotify)
            pushTrayUnreadSender(authorPk, true, conferenceId);
        updateTrayForUnread();
    } else if (hasActive) {
        c->resetUnreadMessages();
        if (!modelAlive || !viewAlive) { diagnostic.stage("群对象已释放，停止提醒"); return false; }
        updateGroupTabBadge();
    }
    widget->updateStatusLight();
#ifdef Q_OS_ANDROID
    if (shouldNotify && notify && !message.isEmpty()) {
        const auto context = QNativeInterface::QAndroidApplication::context();
        const auto key = QJniObject::fromString(QStringLiteral("g:") + conferenceId.toString());
        const auto title = QJniObject::fromString(c->getDisplayedName());
        const auto body = QJniObject::fromString(message);
        QJniObject::callStaticMethod<void>("io/github/qtox/android/MobilePlatform", "showMessageNotification",
            "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)V",
            context, key.object<jstring>(), title.object<jstring>(), body.object<jstring>());
    }
#endif
    if (shouldNotify && notifier != nullptr) {
        diagnostic.stage("生成桌面通知");
        auto notificationData =
            notificationGenerator->conferenceMessageNotification(c, authorPk, message);
        notificationData.target = conferenceWidgets.value(conferenceId);
        diagnostic.stage("提交桌面通知后端");
        notifier->notifyMessage(notificationData);
        if (!modelAlive || !viewAlive) { diagnostic.stage("群对象已释放，停止提醒"); return false; }
    }

    if (contentDialog == nullptr) {
        if (hasActive) {
            setWindowTitle(widget->getTitle());
        }
    } else {
        contentDialogManager->updateConferenceStatus(conferenceId);
    }

    return true;
}

QString Widget::fromDialogType(DialogType type)
{
    switch (type) {
    case DialogType::AddDialog:
        return tr("添加好友", "title of the window");
    case DialogType::TransferDialog:
        return tr("文件传输", "title of the window");
    case DialogType::SettingDialog:
        return tr("设置", "title of the window");
    case DialogType::ProfileDialog:
        return tr("我的档案", "title of the window");
    case DialogType::ConferenceDialog:
        return tr("群聊邀请", "title of the window");
    case DialogType::RelayDialog:
        return tr("中继节点", "title of the window");
    case DialogType::GroupInfoDialog:
        return tr("群聊信息", "title of the window");
    case DialogType::FriendInfoDialog:
        return tr("好友信息", "title of the window");
    }

    assert(false);
    return {};
}

bool Widget::newMessageAlert(QWidget* currentWindow, bool isActive, bool sound, bool notify)
{
    const bool inactiveWindow = currentWindow->isMinimized() || !currentWindow->isActiveWindow();

    if (!inactiveWindow && isActive) {
        if (sound && settings.getNotify() && !NotificationSounds::selectedPath(
                settings.getPaths().getSettingsDirPath(), NotificationSounds::ReceivedActive).isEmpty())
            playNotificationSound(IAudioSink::Sound::NewMessage, false, NotificationSounds::ReceivedActive);
        return false;
    }

    // 默认音与自定义音共用消息开关；返回值保留给未读统计，不能因静音丢掉未读。
    if (settings.getNotify() && sound) {
        playNotificationSound(IAudioSink::Sound::NewMessage, false,
                              inactiveWindow ? NotificationSounds::ReceivedInactive
                                             : NotificationSounds::ReceivedActive);
    }

    if (notify && settings.getNotify()) {
        if (settings.getShowWindow()) {
            // 收到消息可以显示窗口，但只有用户操作才能激活，避免跨账号抢走输入。
            if (currentWindow == window() && geomController_ != nullptr)
                geomController_->restoreForNotification();
            else
                WindowGeometryController::showForNotification(currentWindow);
        }
    }

    return true;
}

void Widget::onFriendRequestReceived(const ToxPk& friendPk, const QString& message)
{
    if (addFriendForm->addFriendRequest(friendPk.toString(), message)) {
        friendRequestsUpdate();
        newMessageAlert(window(), isActiveWindow(), true, true);
        if (notifier != nullptr) {
            auto notificationData =
                notificationGenerator->friendRequestNotification(friendPk, message);
            notifier->notifyMessage(notificationData);
        }
    }
}

void Widget::onFileReceiveRequested(const ToxFile& file)
{
    const ToxPk& friendPk = friendList->id2Key(file.friendId);
    newFriendMessageAlert(friendPk, {}, true, file.fileName, file.progress.getFileSize());
}

void Widget::updateFriendActivity(const Friend& frnd)
{
    const ToxPk& pk = frnd.getPublicKey();
    const auto oldTime = settings.getFriendActivity(pk);
    const auto newTime = QDateTime::currentDateTime();
    settings.setFriendActivity(pk, newTime);
    FriendWidget* widget = friendWidgets[frnd.getPublicKey()];
    // 时间分类桶未变化时，该好友在列表中的位置不会发生改变，无需重建/移动列表，
    // 避免每次收发消息都触发整表重排导致卡顿。
    if (chatListWidget->activityBucketChanged(oldTime, newTime)) {
        chatListWidget->moveWidget(widget, frnd.getStatus());
        chatListWidget->updateActivityTime(oldTime); // update old category widget
    }
}

void Widget::removeFriend(Friend* f, bool fake)
{
    assert(f);
    if (!fake) {
        RemoveChatDialog ask(this, *f);
        ask.exec();

        if (!ask.accepted()) {
            return;
        }

        if (ask.removeHistory()) {
            History* const history = profile.getHistory();
            if (history != nullptr) {
                history->removeChatHistory(f->getPersistentId());
            }
        }
    }

    // 好友信息页若正展示该好友，先清空引用并隐藏，避免后续 delete f 造成悬垂指针
    if (friendInfoPage != nullptr && friendInfoPage->getFriend() == f) {
        friendInfoPage->setFriend(nullptr);
        friendInfoPage->hide();
    }

    const ToxPk friendPk = f->getPublicKey();
    auto* widget = friendWidgets[friendPk];
    widget->setAsInactiveChatroom();
    if (widget == activeChatroomWidget) {
        activeChatroomWidget = nullptr;
#ifndef Q_OS_ANDROID
        onAddClicked();
#endif
    }

    friendAlertConnections.remove(friendPk);

    chatListWidget->removeFriendWidget(widget);

    ContentDialog* lastDialog = contentDialogManager->getFriendDialog(friendPk);
    if (lastDialog != nullptr) {
        lastDialog->removeFriend(friendPk);
    }

    friendWidgets.remove(friendPk);
#ifdef Q_OS_ANDROID
    scheduleMobileContactsRefresh();
#endif
    updateFriendTabBadge();

    // Delete ChatForm before ChatManager removes the model, because
    // ChatForm holds references to chatLog and chatState owned by ChatManager.
    // 表单由 QSharedPointer 持有，remove 释放最后一个引用时同步销毁。
    chatForms.remove(friendPk);
    // 【自定义懒加载】若好友从未打开过，lazyFriendData 仍持有 shared_ptr，须在删除 model 前释放
    lazyFriendData.remove(friendPk);

    if (!fake) {
        chatManager->removeFriend(friendPk);
    } else {
        chatManager->removeFriendModel(friendPk);
    }
    friendList->removeFriend(friendPk, settings, fake);

    delete f;
#ifdef Q_OS_ANDROID
    if (!fake) handleMobileNavClick(PAGE_CHATS);
#else
    if ((contentLayout != nullptr) && contentLayout->mainHead->layout()->isEmpty()) {
        onAddClicked();
    }
#endif
}

void Widget::removeFriend(const ToxPk& friendId)
{
    removeFriend(friendList->findFriend(friendId), false);
}

void Widget::onDialogShown(GenericChatroomWidget* widget)
{
    widget->resetEventFlags();
    widget->updateStatusLight();

    ui->friendList->updateTracking(widget);
    resetIcon();
}

void Widget::onFriendDialogShown(const Friend* f)
{
    onDialogShown(friendWidgets[f->getPublicKey()]);
}

void Widget::onConferenceDialogShown(Conference* c)
{
    const ConferenceId& conferenceId = c->getPersistentId();
    onDialogShown(conferenceWidgets[conferenceId]);
}

void Widget::toggleFullScreen()
{
    if (windowState().testFlag(Qt::WindowFullScreen)) {
        setWindowState(windowState() & ~Qt::WindowFullScreen);
    } else {
        setWindowState(windowState() | Qt::WindowFullScreen);
    }
}

void Widget::onUpdateAvailable(QString latestVersion, QUrl link)
{
    if (updateCheck && (updateCheck->isRollbackPending() || updateCheck->isPendingUpdateSkipped())) {
        return;
    }
#ifdef Q_OS_ANDROID
    if(Widget::getInstance()!=this || !isVisible() || qGuiApp->applicationState()!=Qt::ApplicationActive)return;
    const QString androidIdentity=updateCheck->updateIdentity();
    if(lastNotifiedUpdateVersion==androidIdentity)return;
    lastNotifiedUpdateVersion=androidIdentity;
    MobileComboPopup::openActions(topSwitchAccountBtn,{tr("下载更新 %1").arg(latestVersion),tr("稍后提醒")},[this](int row){
        if(row!=0)return;
        handleMobileNavClick(PAGE_SETTINGS);settingsWidget->showAbout();settingsWidget->startPendingUpdateDownload();
    });
    return;
#endif
    // 更新提示由共用导航控制器显示为齿轮右上角红点。
    navRailCtrl_->setSettingsUpdateAvailable(true);

    // 显示更新提醒弹窗（如果用户没有选择跳过）
    const QString identity = updateCheck->updateIdentity();
    const bool newVersion = lastNotifiedUpdateVersion != identity;
    if (newVersion) skipUpdateDialog = false;
    if (newVersion && !skipUpdateDialog && updateDialog) {
        lastNotifiedUpdateVersion = identity;
        QString currentVersion = VersionInfo::gitDescribe();
        updateDialog->showUpdateDialog(currentVersion, latestVersion);
    }
}

void Widget::onUpdateDownloadStarted()
{
    // 尚未安装完成时继续显示更新提示。
    navRailCtrl_->setSettingsUpdateAvailable(true);
}

void Widget::onUpdateDownloadFinished()
{
    // 下载完成、等待重启安装时恢复更新红点。
    navRailCtrl_->setSettingsUpdateAvailable(true);
}

ContentDialog* Widget::createContentDialog() const
{
    auto* contentDialog = new ContentDialog(*core, settings, style, *messageBoxManager, *friendList,
                                            *conferenceList, profile);
    registerContentDialog(*contentDialog);
    return contentDialog;
}

void Widget::registerContentDialog(ContentDialog& contentDialog) const
{
    contentDialog.setSettingsUpdateAvailable(navRailCtrl_->settingsUpdateAvailable());
    connect(navRailCtrl_, &NavRailController::settingsUpdateAvailableChanged,
            &contentDialog, &ContentDialog::setSettingsUpdateAvailable);
    contentDialogManager->addContentDialog(contentDialog);
    connect(&contentDialog, &ContentDialog::friendDialogShown, this, &Widget::onFriendDialogShown);
    connect(&contentDialog, &ContentDialog::conferenceDialogShown, this,
            &Widget::onConferenceDialogShown);
    connect(core, &Core::usernameSet, &contentDialog, &ContentDialog::setUsername);
    connect(&settings, &Settings::conferencePositionChanged, &contentDialog,
            &ContentDialog::reorderLayouts);
    connect(&contentDialog, &ContentDialog::addFriendDialog, this, &Widget::addFriendDialog);
    connect(&contentDialog, &ContentDialog::addConferenceDialog, this, &Widget::addConferenceDialog);
    connect(&contentDialog, &ContentDialog::connectFriendWidget, this, &Widget::connectFriendWidget);

    connect(&contentDialog, &ContentDialog::addClicked, this, [this](ContentDialog* dialog) {
        if (!addFriendForm->isShown()) {
            dialog->showFormContent(NavRailActions::AddFriend);
            addFriendForm->show(dialog->getContentLayout());
        }
    });
    connect(&contentDialog, &ContentDialog::conferenceClicked, this, [this](ContentDialog* dialog) {
        if (!conferenceInviteForm->isShown()) {
            dialog->showFormContent(NavRailActions::Conference);
            conferenceInviteForm->show(dialog->getContentLayout());
        }
    });
    connect(&contentDialog, &ContentDialog::transferClicked, this, [this](ContentDialog* dialog) {
        if (!filesForm->isShown()) {
            dialog->showFormContent(NavRailActions::Transfer);
            filesForm->show(dialog->getContentLayout());
        }
    });
    connect(&contentDialog, &ContentDialog::settingsClicked, this, [this](ContentDialog* dialog) {
        if (!settingsWidget->isShown()) {
            dialog->showFormContent(NavRailActions::Settings);
            settingsWidget->show(dialog->getContentLayout());
        }
    });
#ifdef Q_OS_MAC
    connect(&contentDialog, &ContentDialog::destroyed, &nexus, &Nexus::updateWindowsClosed);
    connect(&contentDialog, &ContentDialog::windowStateChanged, &nexus, &Nexus::onWindowStateChanged);
    QWindow* window = contentDialog.windowHandle();
    if (window != nullptr) {
        connect(window, &QWindow::windowTitleChanged, &nexus, &Nexus::updateWindows);
    } else {
        qWarning() << "Null window handle for ContentDialog";
    }
    nexus.updateWindows();
#endif
}

ContentLayout* Widget::createContentDialog(DialogType type) const
{
    class Dialog : public ActivateDialog
    {
    public:
        explicit Dialog(DialogType type_, Settings& settings_, Core* core_, Style& style_)
            : ActivateDialog(style_, nullptr, Qt::Window)
            , type(type_)
            , settings(settings_)
            , core{core_}
            , style{style_}
        {
            restoreGeometry(settings.getDialogSettingsGeometry());
            Translator::registerHandler([this] { retranslateUi(); }, this);
            retranslateUi();
            const auto applyDialogIcon = [this]() {
                const QIcon appIco = QApplication::windowIcon();
                setWindowIcon(appIco.isNull()
                                  ? renderTaskbarIcon(Status::Status::Offline,
                                                      settings.getLightTrayIcon())
                                  : appIco);
            };
            applyDialogIcon();
            connect(&settings, &Settings::lightTrayIconChanged, this, [this, applyDialogIcon](bool) {
                // 等待主窗口先刷新应用级图标后再同步弹窗图标
                QTimer::singleShot(0, this, applyDialogIcon);
            });
            reloadTheme();

            connect(core, &Core::usernameSet, this, &Dialog::retranslateUi);
        }

        ~Dialog() override
        {
            Translator::unregister(this);
        }

    public slots:

        void retranslateUi()
        {
            setWindowTitle(core->getUsername() + QStringLiteral(" - ") + Widget::fromDialogType(type));
        }

        void reloadTheme() final
        {
            setStyleSheet(style.getStylesheet("window/general.qss", settings)
#ifdef Q_OS_ANDROID
                          + QStringLiteral(R"(
        QPushButton { min-height: 48px; border-radius: 24px; padding: 0 24px; }
        QLineEdit { min-height: 44px; border-radius: 8px; padding: 4px 12px; }
        )")
#endif
            );
        }

    protected:
        void resizeEvent(QResizeEvent* event) override
        {
            settings.setDialogSettingsGeometry(saveGeometry());
            QDialog::resizeEvent(event);
        }

        void moveEvent(QMoveEvent* event) override
        {
            settings.setDialogSettingsGeometry(saveGeometry());
            QDialog::moveEvent(event);
        }

    private:
        DialogType type;
        Settings& settings;
        Core* core;
        Style& style;
    };

    auto* dialog = new Dialog(type, settings, core, style);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    auto* contentLayoutDialog = new ContentLayout(settings, style, dialog);

    dialog->setObjectName("detached");
    dialog->setLayout(contentLayoutDialog);
    dialog->layout()->setContentsMargins(0, 0, 0, 0);
    dialog->layout()->setSpacing(0);
    dialog->setMinimumSize(720, 400);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->show();

#ifdef Q_OS_MAC
    connect(dialog, &Dialog::destroyed, &nexus, &Nexus::updateWindowsClosed);
    connect(dialog, &ActivateDialog::windowStateChanged, &nexus, &Nexus::updateWindowsStates);
    connect(dialog->windowHandle(), &QWindow::windowTitleChanged, &nexus, &Nexus::updateWindows);
    nexus.updateWindows();
#endif

    return contentLayoutDialog;
}

void Widget::copyFriendIdToClipboard(const ToxPk& friendId)
{
    Friend* f = friendList->findFriend(friendId);
    if (f != nullptr) {
        QClipboard* clipboard = QApplication::clipboard();
        clipboard->setText(friendId.toString(), QClipboard::Clipboard);
    }
}

void Widget::onConferenceInviteReceived(const ConferenceInvite& inviteInfo)
{
    const uint32_t friendId = inviteInfo.getFriendId();
    const ToxPk& friendPk = friendList->id2Key(friendId);
    const Friend* f = friendList->findFriend(friendPk);
    if (f == nullptr) {
        qWarning() << "[GroupJoin] invitation ignored: friend no longer exists" << friendId;
        return;
    }
    updateFriendActivity(*f);

    const uint8_t confType = inviteInfo.getType();
    qDebug() << "[GrpLog] widget 收到群邀请 friendID=" << friendId << " type=" << confType;
    if (confType == TOX_CONFERENCE_TYPE_TEXT || confType == TOX_CONFERENCE_TYPE_AV) {
        if (settings.getAutoConferenceInvite(f->getPublicKey())) {
            qDebug() << "[GrpLog] widget 该好友设置自动接受，直接入群";
            onConferenceInviteAccepted(inviteInfo);
        } else {
            if (!conferenceInviteForm->addConferenceInvite(inviteInfo)) {
                return;
            }

            const QByteArray inviteKey = QByteArray::number(inviteInfo.getFriendId())
                                         + ':' + inviteInfo.getInvite();
            if (unreadConferenceInviteKeys.contains(inviteKey)) return;
            unreadConferenceInviteKeys.insert(inviteKey);
            unreadConferenceInvites = unreadConferenceInviteKeys.size();
            conferenceInvitesUpdate();
            newMessageAlert(window(), isActiveWindow(), true, true);
            if (notifier != nullptr) {
                auto notificationData = notificationGenerator->conferenceInvitationNotification(f);
                notifier->notifyMessage(notificationData);
            }
        }
    } else {
        qWarning() << "onConferenceInviteReceived: Unknown conference type:" << confType;
        qWarning() << "[GrpLog] widget 未识别群邀请类型" << confType;
        return;
    }
}

void Widget::trackPendingGroupJoin(uint32_t group, const ConferenceInvite& invite,
                                   bool passwordPrompted)
{
    const auto chatId = invite.getInvite().left(TOX_GROUP_CHAT_ID_SIZE);
    for (auto it = pendingGroupJoinInvites.begin(); it != pendingGroupJoinInvites.end();) {
        if (it.key() == group || it.value().getInvite().left(TOX_GROUP_CHAT_ID_SIZE) == chatId) {
            passwordPromptedForInvites.remove(it.key());
            it = pendingGroupJoinInvites.erase(it);
        } else ++it;
    }
    passwordPromptedForInvites.remove(group);
    if (!core->isGroupConnected(group)) {
        pendingGroupJoinInvites.insert(group, invite);
        if (passwordPrompted) passwordPromptedForInvites.insert(group);
    }
}

void Widget::onConferenceInviteAccepted(const ConferenceInvite& inviteInfo)
{
    qtoxDiagnosticEvent("群邀请", "界面同意邀请", QStringLiteral("好友=%1 邀请字节数=%2")
        .arg(inviteInfo.getFriendId()).arg(inviteInfo.getInvite().size()));
    const uint32_t groupNumber = core->joinConference(inviteInfo);
    if (groupNumber == std::numeric_limits<uint32_t>::max()) {
        QMessageBox::warning(this, tr("加入群聊失败"),
            tr("无法接受该邀请。请确认双方在线，并重新获取邀请后重试。"));
        return;
    }
    trackPendingGroupJoin(groupNumber, inviteInfo);
#ifdef Q_OS_ANDROID
    // The invitation was accepted; return to the list while the real connection continues.
    if (conferenceInviteForm && conferenceInviteForm->isShown()) {
        QTimer::singleShot(0, this, [this] {
            if (!conferenceInviteForm || !conferenceInviteForm->isShown()) return;
            onMobileBackClicked();
            if (mobileContacts) mobileContacts->setFilter(0);
            handleMobileNavClick(PAGE_CHATS);
        });
    }
#endif
    conferenceInvitesUpdate();
}

void Widget::onConferenceJoinFailed(uint32_t groupNumber, QString reason)
{
    qWarning().nospace() << "[GrpLog] 界面侧收到入群失败 grp=" << groupNumber
                         << " 原因:" << reason;

    const bool alreadyPrompted = passwordPromptedForInvites.remove(groupNumber);
    const auto pending = pendingGroupJoinInvites.find(groupNumber);
    if (pending == pendingGroupJoinInvites.end()) {
        QMessageBox::warning(this, tr("加入群聊失败"), reason);
        return;
    }
    const ConferenceInvite invite = pending.value();
    pendingGroupJoinInvites.erase(pending);

    // 密码问题补问一次。多半是加密群，而邀请卡上没有密码栏。
    if (reason.contains(tr("密码")) && !alreadyPrompted) {
        bool ok = false;
        const QString pwd = QInputDialog::getText(
            this, tr("需要群密码"), tr("这个群设置了密码，请输入群密码："),
            QLineEdit::Password, QString(), &ok);
        if (ok) {
            const uint32_t retry = core->joinConference(invite, pwd);
            if (retry != std::numeric_limits<uint32_t>::max()) {
                trackPendingGroupJoin(retry, invite, true);
                return;
            }
            reason = tr("带密码重试仍未能加入该群");
        } else {
            reason = tr("未提供群密码，无法加入该群");
        }
    }

    conferenceInvitesUpdate();
    QMessageBox::warning(this, tr("加入群聊失败"), reason);
}

void Widget::titleChangedByUser(const QString& title)
{
    const auto* conference = qobject_cast<Conference*>(sender());
    assert(conference != nullptr);
    qDebug().nospace() << "[GrpLog] UI_RENAME grp=" << conference->getId()
                       << " 用户改名 -> " << title.left(80);
    emit changeConferenceTitle(conference->getId(), title);
}



void Widget::removeConference(Conference* c, bool fake)
{
    assert(c);
    // 【GrpLog】UI 层退出/解散群入口打点（含删除历史标记）
    qDebug().nospace() << "[GrpLog] UI_REMOVE grp=" << c->getId()
                       << " id=" << c->getPersistentId().toString().left(16)
                       << " fake=" << fake;
    // 群信息页若正展示该群，先清空引用并隐藏，避免后续 delete c 造成悬垂指针
    if (groupInfoPage != nullptr && groupInfoPage->getConference() == c) {
        groupInfoPage->setConference(nullptr);
        groupInfoPage->hide();
    }
    bool wantDeleteHistory = false;
    if (!fake) {
        RemoveChatDialog ask(this, *c);
        ask.exec();

        if (!ask.accepted()) {
            // 用户取消退出群时，已调用 backRequested() 回退到主界面。
            // 取消后需恢复群信息页引用，避免界面状态错乱
            if (m_groupInfoConferenceId == c->getPersistentId() && groupInfoPage != nullptr) {
                groupInfoPage->setConference(c);
            }
            return;
        }

        wantDeleteHistory = ask.removeHistory();
    }

    const ConferenceId conferenceId = c->getPersistentId();
    const auto conferencenumber = c->getId();
    auto conferenceWidgetIt = conferenceWidgets.find(conferenceId);
    if (conferenceWidgetIt == conferenceWidgets.end()) {
        qWarning() << "Tried to remove conference" << conferencenumber
                   << "but ConferenceWidget doesn't exist";
        return;
    }
    auto* widget = conferenceWidgetIt.value();
    widget->setAsInactiveChatroom();
    if (static_cast<GenericChatroomWidget*>(widget) == activeChatroomWidget) {
        activeChatroomWidget = nullptr;
#ifndef Q_OS_ANDROID
        onAddClicked();
#endif
    }

    ContentDialog* contentDialog = contentDialogManager->getConferenceDialog(conferenceId);
    if (contentDialog != nullptr) {
        contentDialog->removeConference(conferenceId);
    }

    chatListWidget->removeConferenceWidget(widget); // deletes widget

    conferenceWidgets.remove(conferenceId);
#ifdef Q_OS_ANDROID
    scheduleMobileContactsRefresh();
#endif
    updateGroupTabBadge();
    conferenceAlertConnections.remove(conferenceId);

    // Destroy ConferenceForm before ChatManager removes the model, because
    // ~ConferenceForm() calls addSystemInfoMessage() which accesses chatLog.
    auto conferenceFormIt = conferenceForms.find(conferenceId);
    if (conferenceFormIt != conferenceForms.end()) {
        conferenceForms.erase(conferenceFormIt);
    }

    if (!fake) {
        chatManager->removeConference(conferenceId);
        // 【自定义修复】主动退群并删除群组后，不再自动重新加入。
        // 只有重新收到邀请且同意才会再次加入。
        GroupInfoManager::getInstance().removeConferenceRecord(conferenceId);
    } else {
        chatManager->removeConferenceModel(conferenceId);
    }
    conferenceList->removeConference(conferenceId, fake);

    delete c;

    // 删除历史记录必须在 ConferenceForm 析构之后执行，否则析构函数里
    // 调 addSystemInfoMessage() 写 DB 时 chats 行已被删导致崩溃
    if (wantDeleteHistory) {
        History* const history = profile.getHistory();
        if (history != nullptr) {
            history->removeChatHistory(conferenceId);
        }
    }
#ifdef Q_OS_ANDROID
    if (!fake) handleMobileNavClick(PAGE_CHATS);
#else
    if ((contentLayout != nullptr) && contentLayout->mainHead->layout()->isEmpty()) {
        onAddClicked();
    }
#endif
}

void Widget::removeConference(const ConferenceId& conferenceId)
{
    removeConference(conferenceList->findConference(conferenceId));
}

void Widget::onConferenceModelAdded(Conference* newConference, std::shared_ptr<ConferenceRoom> chatroom,
                                    std::shared_ptr<ConferenceMessageDispatcher> messageDispatcher,
                                    std::shared_ptr<IChatLog> chatHistory)
{
    const ConferenceId& conferenceId = newConference->getPersistentId();

    const auto compact = settings.getCompactLayout();
    auto* widget = new ConferenceWidget(chatroom, compact, settings, style, this);

    auto notifyReceivedConnection =
        connect(messageDispatcher.get(), &IMessageDispatcher::messageReceived, this,
                [this, conferenceId](const ToxPk& author, const Message& message) {
                    auto isTargeted =
                        std::any_of(message.metadata.begin(), message.metadata.end(),
                                    [](MessageMetadata metadata) {
                                        return metadata.type == MessageMetadataType::selfMention;
                                    });
                    const bool muted = settings.isConferenceMuted(conferenceId.toString());
                    newConferenceMessageAlert(conferenceId, author, message.content,
                                              (isTargeted || settings.getConferenceAlwaysNotify())
                                                  && !muted);
                });
    conferenceAlertConnections.insert(conferenceId, notifyReceivedConnection);

    auto* form = new ConferenceForm(*core, newConference, *chatHistory, *messageDispatcher,
                                    settings, *documentCache, *smileyPack, style,
                                    *messageBoxManager, *friendList, *conferenceList, profile);
    connect(&settings, &Settings::nameColorsChanged, form, &GenericChatForm::setColorizedNames);
    form->setColorizedNames(settings.getEnableConferencesColor());
    conferenceWidgets[conferenceId] = widget;
#ifdef Q_OS_ANDROID
    connect(chatHistory.get(), &IChatLog::itemUpdated, widget, [this]{scheduleMobileContactsRefresh();});
    connect(newConference,&Conference::displayedNameChanged,this,[this]{scheduleMobileContactsRefresh();});
    connect(newConference,&Conference::unreadMessagesChanged,this,[this]{scheduleMobileContactsRefresh();});
    connect(newConference,&Conference::typingChanged,this,[this]{scheduleMobileContactsRefresh();});
    connect(newConference,&Conference::numPeersChanged,this,[this]{scheduleMobileContactsRefresh();});
    connect(newConference,&QObject::destroyed,this,[this]{scheduleMobileContactsRefresh();});
    scheduleMobileContactsRefresh();
#endif

    conferenceForms[conferenceId] = QSharedPointer<ConferenceForm>(form);
    // 群组语音复用单聊的统一来电提示通道，隐藏的群聊窗口同样会响铃，并在选择后停止。
    connect(form, &ConferenceForm::groupVoiceCallInvitationReceived, this,
            [this, conferenceId](Conference*) {
                newConferenceMessageAlert(conferenceId, ToxPk{}, tr("群组语音通话邀请"), true);
                playNotificationSound(IAudioSink::Sound::IncomingCall, true);
            });
    connect(form, &ConferenceForm::groupVoiceCallInvitationFinished, this,
            &Widget::onStopNotification);
    // 群组未读标志变化 → 刷新"群组"标签角标
    connect(newConference, &Conference::eventFlagChanged, this,
            [this](bool) { updateGroupTabBadge(); });
    // 【自定义】群未读清零时更新托盘（移除该群所有发言人，退到下一个未读发送者）
    connect(newConference, &Conference::unreadMessagesChanged, this,
            [this, conferenceId](int count) {
                updateGroupTabBadge();
                if (count == 0) {
                    removeTrayUnreadSender(ToxPk(), true, conferenceId);
                }
                updateTrayForUnread();
            });

    chatListWidget->addConferenceWidget(widget);
    qtoxDiagnosticEvent("群聊", "群聊条目已绑定", QStringLiteral("群=%1 条目对象=%2 群条目总数=%3")
        .arg(newConference->getId()).arg(reinterpret_cast<quintptr>(widget), 0, 16).arg(conferenceWidgets.size()), 1000);
    widget->updateStatusLight();
    // 群同步/自动入群只更新列表，不激活后台账号窗口。

    connect(widget, &ConferenceWidget::chatroomWidgetClicked, this, &Widget::onChatroomWidgetClicked);
    connect(widget, &ConferenceWidget::newWindowOpened, this, &Widget::openNewDialog);
    auto widgetRemoveConference = QOverload<const ConferenceId&>::of(&Widget::removeConference);
    connect(widget, &ConferenceWidget::removeConference, this, widgetRemoveConference);
    connect(widget, &ConferenceWidget::middleMouseClicked, this,
            [this, conferenceId]() { removeConference(conferenceId); });
    connect(widget, &ConferenceWidget::chatroomWidgetClicked, form, &GenericChatForm::focusInput);
    // 从设置中加载本地别名并应用到群组
    const QString savedAlias = settings.getConferenceAlias(conferenceId.getByteArray());
    if (!savedAlias.isEmpty()) {
        newConference->setAlias(savedAlias);
    }
    // 本地别名变更时持久化保存到配置文件
    connect(newConference, &Conference::aliasChanged, this,
            [this](const ConferenceId& id, const QString& alias) {
                settings.setConferenceAlias(id.getByteArray(), alias);
                settings.savePersonal();
            });

    connect(newConference, &Conference::titleChangedByUser, this, &Widget::titleChangedByUser);
    connect(newConference, &Conference::titleChanged, this,
            [this, conferenceId](const QString& /* author */, const QString& title) {
                ConferenceWidget* w = conferenceWidgets.value(conferenceId, nullptr);
                if (w != nullptr && w->isActive()) {
                    formatWindowTitle(title);
                }
                // ⑤ 兜底：未设置本地别名时，将远程群名持久化，重启后仍能显示正确群名
                if (settings.getConferenceAlias(conferenceId.getByteArray()).isEmpty()) {
                    settings.setConferenceAlias(conferenceId.getByteArray(), title);
                    settings.savePersonal();
                }
                chatListWidget->itemsChanged();
            });

    connect(form, &ConferenceForm::groupInfoRequested, this, &Widget::showGroupInfoPage);
}

void Widget::onConferenceNeedsName(const ConferenceId& conferenceId)
{
    if (conferencesVisible()) {
        auto it = conferenceWidgets.find(conferenceId);
        if (it != conferenceWidgets.end()) {
            it.value()->editName();
        }
    }
}

/**
 * @brief Used to reset the blinking icon.
 */
void Widget::resetIcon()
{
    messageIconState_.reset();
    updateIcons();
}

bool Widget::event(QEvent* e)
{
    switch (e->type()) {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
        focusChatInput();
        break;
    case QEvent::Paint:
        ui->friendList->updateVisualTracking();
        break;
    case QEvent::Wheel: {
        auto* we = static_cast<QWheelEvent*>(e);
        if (we->modifiers() & Qt::ControlModifier) {
            const int delta = we->angleDelta().y();
            if (delta != 0) {
                const int cur = settings.getUiScale();
                const int next = Style::steppedUiScaleLevel(cur, delta);
                if (next != cur) {
                    settings.setUiScale(next);
                    style.setUiScale(next);
                }
            }
            we->accept();
            return true;
        }
        break;
    }
    case QEvent::Show:
    case QEvent::Hide:
    case QEvent::WindowDeactivate:
        // 【自定义】窗口显示/隐藏/失活会改变"是否需要提醒"，重新评估托盘闪动
        updateTrayForUnread();
        break;
    case QEvent::WindowActivate:
        if (isChatroomVisible(activeChatroomWidget)) {
            activeChatroomWidget->resetEventFlags();
            activeChatroomWidget->updateStatusLight();
            setWindowTitle(activeChatroomWidget->getTitle());
        }

        if (messageIconState_.active()) {
            resetIcon();
        }

        // 【自定义】窗口激活 → 当前会话未读清零，停止头像闪动并恢复默认图标
        updateTrayForUnread();

        // 保留 Qt 的原有焦点，手动切换会话时由 focusInput 负责聚焦。

#ifdef Q_OS_MAC
        emit windowStateChanged(windowState());

    case QEvent::WindowStateChange:
        nexus.updateWindowsStates();
#endif
        break;
    default:
        break;
    }

    return QMainWindow::event(e);
}

void Widget::onUserAwayCheck()
{
#ifdef QTOX_PLATFORM_EXT
    const uint32_t autoAwayTime = settings.getAutoAwayTime() * 60 * 1000;
    const bool online = static_cast<Status::Status>(ui->statusButton->property("status").toInt())
                        == Status::Status::Online;
    const bool away = (autoAwayTime != 0u) && Platform::getIdleTime() >= autoAwayTime;

    if (online && away) {
        qDebug() << "auto away activated at" << QTime::currentTime().toString();
        emit statusSet(Status::Status::Away);
        autoAwayActive = true;
    } else if (autoAwayActive && !away) {
        qDebug() << "auto away deactivated at" << QTime::currentTime().toString();
        emit statusSet(Status::Status::Online);
        autoAwayActive = false;
    }
#endif
}

void Widget::onEventIconTick()
{
    // 每次闪动前核对真实未读，已读、删除会话、关闭通知都应立即安静。
    updateTrayForUnread();
    if (messageIconState_.tick()) {
        updateIcons();
    }
}

void Widget::onTryCreateTrayIcon()
{
    static int32_t tries = 15;
    if (!icon && ((tries--) != 0)) {
        if (QSystemTrayIcon::isSystemTrayAvailable()) {
            icon = std::make_unique<QSystemTrayIcon>(this);
            updateIcons();
            trayMenu = new QMenu(this);

            // adding activate to the top, avoids accidentally clicking quit
            trayMenu->addAction(actionShow);
            trayMenu->addSeparator();
            trayMenu->addAction(statusOnline);
            trayMenu->addAction(statusAway);
            trayMenu->addAction(statusBusy);
            trayMenu->addSeparator();
            trayMenu->addAction(actionLogout);
            trayMenu->addAction(actionQuit);
            icon->setContextMenu(trayMenu);

            connect(icon.get(), &QSystemTrayIcon::activated, this, &Widget::onIconClick);

            // 【自定义】订阅公用闪动驱动：相位切换时刷新托盘图标（未闪动时由 trayFlashing_ 门控）
            connect(&AvatarFlashDriver::instance(), &AvatarFlashDriver::phaseChanged, this,
                    [this](bool bright) {
                        if (trayFlashing_) {
                            trayFlashShowAvatar_ = bright;
                            refreshTrayIcon();
                        }
                    });

            if (settings.getShowSystemTray()) {
                icon->show();
            }
            // 创建托盘图标只负责图标，不再另起一轮显示和延迟恢复；首显由 Nexus 负责。

#ifdef Q_OS_MAC
            nexus.dockMenu->setAsDockMenu();
#endif
        } else if (!isVisible()) {
            show();
        }
    } else {
        disconnect(timer, &QTimer::timeout, this, &Widget::onTryCreateTrayIcon);
        if (!icon) {
            qWarning() << "No system tray detected";
            show();
        }
    }

    notifier->setIcon(icon.get());
}

void Widget::setStatusOnline()
{
    if (!ui->statusButton->isEnabled()) {
        return;
    }

    core->setStatus(Status::Status::Online);
}

void Widget::setStatusAway()
{
    if (!ui->statusButton->isEnabled()) {
        return;
    }

    core->setStatus(Status::Status::Away);
}

void Widget::setStatusBusy()
{
    if (!ui->statusButton->isEnabled()) {
        return;
    }

    core->setStatus(Status::Status::Busy);
}

void Widget::onConferenceSendFailed(uint32_t conferencenumber)
{
    qWarning().nospace() << "[GrpLog] 群消息发送失败 (界面侧收到 conferenceSentFailed) conferenceNumber="
                         << conferencenumber;
    const auto& conferenceId = conferenceList->id2Key(conferencenumber);
    auto* form = conferenceForms[conferenceId].data();
    // 【防御】群对象可能已经不存在（已退群/解散），此时不能硬解引用。
    // 此前这里只有 assert，release 下 assert 被编译掉，form 为空直接崩溃。
    if (form == nullptr) {
        qWarning().nospace() << "[GrpLog] 发送失败回调时群已不存在，跳过提示 grp="
                             << conferencenumber;
        return;
    }

    const auto curTime = QDateTime::currentDateTime();
    form->addSystemInfoMessage(curTime, SystemMessageType::messageSendFailed, {});
}

void Widget::onFriendTypingChanged(uint32_t friendNumber, bool isTyping)
{
    const auto& friendId = friendList->id2Key(friendNumber);
    Friend* f = friendList->findFriend(friendId);
    if (f == nullptr) {
        return;
    }

    f->setTyping(isTyping);
}

void Widget::onSetShowSystemTray(bool newValue)
{
    // 关闭托盘开关时，先恢复已隐藏的窗口，再撤下托盘图标。
    if (!newValue && !isVisible())
        forceShow();
    if (newValue && !icon && QSystemTrayIcon::isSystemTrayAvailable()) {
        onTryCreateTrayIcon();
    }
    if (icon) {
        icon->setVisible(newValue);
    }
}

void Widget::saveWindowGeometry()
{
#ifdef Q_OS_ANDROID
    return;
#endif
    // 只持久化控制器记录的正常窗口尺寸。托盘退出、最大化和启动布局期间
    // 仍使用最后有效记忆，不能把隐藏窗口或最大化客户区当成用户的正常尺寸。
    if (geomController_ != nullptr) {
        geomController_->onUserGeometryChanged();
    }
    const QRect remembered = geomController_ != nullptr ? geomController_->userGeometry()
                                                       : QRect(pos(), size());
    if (!remembered.isValid()) {
        return;
    }
    QByteArray geo;
    QDataStream stream(&geo, QIODevice::WriteOnly);
    stream << static_cast<qint32>(remembered.x()) << static_cast<qint32>(remembered.y())
           << static_cast<qint32>(remembered.width()) << static_cast<qint32>(remembered.height())
           << static_cast<quint8>(isMaximized() ? 1 : 0);

    WindowGeometryController::traceGeometry(this, QStringLiteral("准备保存主界面记忆=%1").arg(QString::fromLatin1(geo.toHex())));
    const QByteArray state = saveState();
    bool changed = false;
    if (geo != lastSavedGeometry_) {
        settings.setWindowGeometry(geo);
        lastSavedGeometry_ = geo;
        changed = true;
    }
    if (state != lastSavedState_) {
        settings.setWindowState(state);
        lastSavedState_ = state;
        changed = true;
    }

    // 【新增·真正落盘】上面两步只改了 settings 内存里的字段, 写盘只发生在 saveGlobal(),
    // 而 saveGlobal() 只有退出(AppManager::cleanup)或 closeEvent 才会调。实测日志里
    // "closeEvent forced save" 0 次、qtox.ini 停在 09/26 22:09 而程序一直跑到 09/27
    // 14:16 —— 几何从头到尾没落过盘, 这就是"窗口大小完全没记忆"的根因。
    // 现在保存后立刻走一次 saveGlobal()+sync(), 不再依赖"用户一定会正常退出"。
    if (changed) {
        settings.saveGlobal();
        settings.sync();
        geomLogSeq("geoSave", "flushed to disk: %dx%d@(%d,%d) max=%d",
                   width(), height(), x(), y(), (int)isMaximized());
    }

    qDebug() << "[WindowGeom] saveWindowGeometry: size=" << width() << "x" << height()
             << " pos=" << x() << "," << y() << " maximized=" << isMaximized()
             << " changed=" << changed << " geoSize=" << geo.size() << " flushed=" << changed;
    if (changed) {
        ErrorLog::recordOk(QStringLiteral("window_geom_save"),
                           QStringLiteral("main window geometry persisted"),
                           QStringLiteral("size=%1x%2 pos=%3,%4 screens=%5")
                               .arg(width()).arg(height()).arg(x()).arg(y())
                               .arg(QGuiApplication::screens().size()));
    }
}

void Widget::saveWindowGeometryDebounced()
{
#ifdef Q_OS_ANDROID
    return;
#endif
    // 【自定义】每次 resize/move 只重启定时器，500ms 无新事件才真正落盘
    // 防止启动阶段 Qt 布局调整 / 好友渲染 / reloadTheme 等内部 resize 覆盖正确尺寸
    if (geomController_ != nullptr && !geomController_->canPersistGeometry()) {
        return;
    }
    // 启动后立刻最小化会提前结束启动宽限期，保存计时器不能依赖那条回调才能创建。
    if (!saveGeometryTimer_) {
        saveGeometryTimer_ = new QTimer(this);
        saveGeometryTimer_->setSingleShot(true);
        saveGeometryTimer_->setInterval(500);
        connect(saveGeometryTimer_, &QTimer::timeout, this, &Widget::saveWindowGeometry);
    }
    saveGeometryTimer_->start();
}

void Widget::saveSplitterGeometry()
{
#ifdef Q_OS_ANDROID
    return;
#endif
    if (!settings.getSeparateWindow()) {
        settings.setSplitterState(ui->mainSplitter->saveState());
    }
}

void Widget::onSplitterMoved(int pos, int index)
{
    std::ignore = pos;
    std::ignore = index;
    saveSplitterGeometry();
}

void Widget::cycleChats(bool forward)
{
    chatListWidget->cycleChats(activeChatroomWidget, forward);
}


void Widget::clearAllReceipts()
{
    if (friendList == nullptr || chatManager == nullptr) {
        return;
    }
    const QList<Friend*> friends = friendList->getAllFriends();
    for (Friend* f : friends) {
        auto* dispatcher = chatManager->getFriendDispatcher(f->getPublicKey());
        if (dispatcher != nullptr) {
            dispatcher->clearOutgoingMessages();
        }
    }
}

void Widget::reloadTheme()
{
    doReloadTheme();
}

/**
 * @brief 同步所有 QMenu 的调色板
 *
 * QMenu 弹出时是独立的顶层窗口，不会自动继承应用调色板，
 * 因此在部分主题下会出现「深色菜单底 + 深色文字」整个菜单看不见。
 * 这里按当前主题色显式写入菜单的 Window/WindowText/Base/Text 等角色，
 * 使菜单在浅色与深色主题下都清晰可读。
 */
void Widget::applyMenuPalette()
{
    // 【统一实现】菜单配色只有 Style::applyThemeToMenu 一份实现，
    // 这里只负责在主题刷新后把已经存在的菜单重新上色（新弹出的菜单由
    // Style 的显示事件兜底处理）。此前这里复制了一整份调色板代码，
    // 与 Style 里的那份逐行重复，改一处必漏另一处。
    const auto menus = findChildren<QMenu*>();
    for (auto* menu : menus) {
        style.applyThemeToMenu(menu);
    }
    if (filterMenu != nullptr) {
        style.applyThemeToMenu(filterMenu);
    }
}

/**
 * @brief mainSplitter 分隔条跟随聊天区背景
 *
 * 侧栏与聊天区之间的分隔条（handleWidth=6）被主题 general.qss 的
 * "QSplitter::handle { background-color: @groundBase; }" 刷成主题底色，
 * 于是聊天区背景铺到此处时对不上，形成紧贴侧栏的一条窄边。
 *
 * 注意：不能只用子控件 setStyleSheet 去覆盖 —— 应用级样式表在每次主题刷新时
 * 都会重新应用，把子控件的样式冲掉。这里改为在统一入口同步 handle 的调色板，
 * 并关掉自动填充，让它对聊天区背景保持透明。
 */
void Widget::applySplitterHandlePalette()
{
    if (ui == nullptr || ui->mainSplitter == nullptr) {
        return;
    }
    for (int i = 0; i < ui->mainSplitter->count(); ++i) {
        QSplitterHandle* h = ui->mainSplitter->handle(i);
        if (h == nullptr) {
            continue;
        }
        h->setAutoFillBackground(false);
        h->setAttribute(Qt::WA_NoSystemBackground, true);
        // 样式表与调色板双管齐下：样式表里 QSplitter::handle 带背景色，
        // 只改调色板不够；只改样式表又会被主题重刷覆盖。两者同时设置才稳。
        QPalette pal = h->palette();
        pal.setBrush(QPalette::Window, Qt::NoBrush);
        h->setPalette(pal);
        h->setStyleSheet(QStringLiteral("QSplitterHandle { background: transparent; }"));
    }
    EdgeAlignedSeparator::applySidebarBoundary(ui->mainSplitter, style);
}

void Widget::doReloadTheme()
{
    QElapsedTimer themeTimer;
    themeTimer.start();
    applyMenuPalette(); /* 【修复右键菜单看不见】主题刷新后统一同步所有菜单调色板 */
    // 【修复侧栏旁窄边】必须在 setStyleSheet(general.qss) 之后再做：
    // 主题样式表里的 "QSplitter::handle { background-color: @groundBase; }"
    // 会把分隔条刷成主题底色（深色主题下即那条白色竖条的来源）。
    // 若在本行同步，会被紧随其后的 setStyleSheet 覆盖回去，故排到事件循环末尾。
    QTimer::singleShot(0, this, &Widget::applySplitterHandlePalette);
    // 注意：不能清空所有子控件的样式表。FriendInfoPage/GroupInfoPage/设置页等
    // 在各自构造函数（及 Style::themeReload 信号）里用主题色设置了背景样式；
    // 若在这里 findChildren 逐一 setStyleSheet("")，这些深色背景会被抹掉，
    // 页面回落到浅色 Fusion 默认 palette，表现为"白色长条/白底"。这些页面
    // 都自行监听 Style::themeReload 刷新，这里只需重新应用顶层与固定面板。
    setStyleSheet(style.getStylesheet("window/general.qss", settings)
#ifdef Q_OS_ANDROID
                  + QStringLiteral(R"(
    * { font-size: 15px; }
    QPushButton { min-height: 48px; border-radius: 24px; padding: 0 24px; }
    QLineEdit { min-height: 44px; border-radius: 8px; padding: 4px 12px; }
    QGroupBox { font-size: 16px; font-weight: bold; border-radius: 12px; padding-left: 12px; padding-right: 12px; padding-bottom: 12px; }
)")
#endif
    );
    qDebug() << "[StartupTimer] reloadTheme: setStyleSheet DONE, elapsed=" << themeTimer.elapsed() << "ms";

    // 【性能优化·关键】QMenu/QToolTip 是顶层弹窗，主题色改为由 QPalette 提供
    // （Style::setThemeColor 已同步 QGuiApplication::setPalette：Window/Text/Highlight/
    //  ToolTipBase/ToolTipText 等），因此这里的应用级 QSS 只保留与主题无关的"几何"信息
    // （圆角/内边距/分隔线高度/跟随界面大小的字号）。
    //
    // 之前这段把颜色也写进 qApp->setStyleSheet()，而应用级样式表一变，Qt 必须对
    // 全应用每个控件重算合并样式并重刷一遍 —— 实测一次换色/缩放里 1.25s 有 1.1s 花在这里，
    // 正是"切换颜色和缩放要等一会"的主因。现在换色时这段字符串完全不变 → 直接跳过，
    // 弹窗尺寸在菜单、提示框和下拉框的公用组件里独立更新。
    const qreal appScale = 1.0;
    const QString appItemPad = QStringLiteral("%1px %2px")
                                   .arg(qRound(6 * appScale))
                                   .arg(qRound(20 * appScale));
    const QString appMenuPad = QStringLiteral("%1px").arg(qRound(4 * appScale));
    const QString appTipPad = QStringLiteral("%1px %2px")
                                  .arg(qRound(2 * appScale))
                                  .arg(qRound(4 * appScale));
    const QString appSepMargin = QStringLiteral("%1px %2px")
                                     .arg(qRound(4 * appScale))
                                     .arg(qRound(8 * appScale));
    const QString appTipFont = QStringLiteral("%1px").arg(qRound(11 * appScale));
    const QString appQss = QStringLiteral(
        "QMenu { border-radius: 8px; padding: %1; }"
        "QMenu::item { padding: %2; border-radius: 4px; }"
        "QMenu::separator { height: 1px; margin: %3; }"
        "QToolTip {"
        "  border-radius: 4px; padding: %4; font-size: %5;"
        "  margin: 0px; min-width: 0px;"
        "}"
        "QComboBox QAbstractItemView::item { padding: %6; }"
    ).arg(appMenuPad, appItemPad, appSepMargin, appTipPad, appTipFont, appTipPad);
    if (appQss != lastAppQss_) {
        lastAppQss_ = appQss;
        // 【消除启动闪屏】应用级样式表一变, Qt 会对全应用控件重算合并样式并整窗重刷。
        // 首启动时 doReloadTheme() 是在 init() 里(窗口还没显示)跑的, 这时同步应用
        // 即可让第一帧就带上最终样式; 只有窗口已经可见(运行期换色/改缩放)才需要
        // 推到下一轮事件循环, 避免阻塞当前这一帧的绘制。
        if (isVisible()) {
            QTimer::singleShot(0, this, [qss = appQss]() { qApp->setStyleSheet(qss); });
        } else {
            qApp->setStyleSheet(appQss);
        }
    }

#ifdef Q_OS_ANDROID
    refreshMobileChrome();
#endif
    const QString statusPanelStyle = style.getStylesheet("window/statusPanel.qss", settings);
    sidebar_->applyTheme(style, settings);
    if (groupTabBadge) groupTabBadge->applyTheme(style, settings);
    if (friendTabBadge) friendTabBadge->applyTheme(style, settings);
    ui->statusPanel->setStyleSheet(statusPanelStyle);
    ui->statusHead->setStyleSheet(statusPanelStyle);
    ui->friendList->setStyleSheet(style.getStylesheet("friendList/friendList.qss", settings));
    ui->statusButton->setStyleSheet(style.getStylesheet("statusButton/statusButton.qss", settings));
    icon_size = qRound(12 * Style::uiScaleFactor());
    ui->statusButton->setIconSize(QSize(icon_size, icon_size));
    ui->statusButton->setIcon(prepareIcon(getIconPath(static_cast<Status::Status>(
        ui->statusButton->property("status").toInt())), icon_size, icon_size));

    // 【自定义】侧栏顶部的“好友/群组/全部”筛选标签跟随主题，
    // 覆盖 .ui 中写死的灰色/绿色；悬停底色用带透明度的 rgba（QColor::name() 会丢 alpha，故直接拼字符串）
    {
        const QColor tbBarBg = style.getColor(Style::ColorPalette::ThemeDark);
        const bool tbDark = !Style::isLightColor(tbBarBg);
        const QColor tbText = tbDark ? QColor(190, 190, 190) : QColor(120, 120, 120);
        const QColor tbHover = tbDark ? QColor(255, 255, 255) : QColor(40, 40, 40);
        const QColor tbHov = tbDark ? QColor(255, 255, 255) : QColor(120, 120, 120);
        const QString tbHovBg = tbDark
            ? QStringLiteral("rgba(255,255,255,32)")
            : QStringLiteral("rgba(110,110,110,55)");
        const QColor tbChecked = tbDark ? QColor(255, 255, 255) : QColor(30, 30, 30);
        const QColor tbAccent = style.getColor(Style::ColorPalette::CardBorder);
        const qreal s = Style::uiScaleFactor();
        ui->chatListTabsContainer->setStyleSheet(QStringLiteral(
            "QPushButton { border: none; border-bottom: 2px solid transparent;"
            " background: transparent; color: %1; font-size: %6px; padding: 3px 12px; margin: 1px; }"
            "QPushButton:hover { color: %2; background: %3; }"
            "QPushButton:checked { color: %4; border-bottom: 2px solid %5; }"
        ).arg(tbText.name(), tbHover.name(), tbHovBg, tbChecked.name(), tbAccent.name(),
              QString::number(qRound(12 * s))));

        style.applyContactSearchStyle(ui->searchContactText, ui->searchContactFilterBox);
        style.applyContactTabIcons(ui->chatListTabsContainer);
        if (style.isDefaultTheme())
            ui->chatListTabsContainer->setStyleSheet(ui->chatListTabsContainer->styleSheet()
                + style.themeControlStyleSheet(QStringLiteral("contactTabs")));
    }

    profilePicture->setStyleSheet(style.getStylesheet("window/profile.qss", settings));

    // 【根治白条】qTox 从不设置全局深色调色板，顶层窗口背景用的是 Fusion
    // 默认浅色 QPalette::Window。当窗口顶部区域在启动/显示时未完整绘制（陈旧
    // 后备缓冲），浅色背景就会露出，表现为标题栏下方的"白色长条"，直到打开
    // 群组/好友详情页触发全窗口重绘才消失。这里把顶层背景固定为深色，并用
    // update()（异步）替代 repaint()（同步），避免阻塞主线程造成启动卡顿。
    const QColor windowBg = style.getColor(Style::ColorPalette::GroundBase);
    const QColor windowDark = style.getColor(Style::ColorPalette::ThemeDark);
    const QColor mainText = style.getColor(Style::ColorPalette::MainText);
    const QColor actionColor = style.getColor(Style::ColorPalette::Action);
    QPalette pal = palette();
    pal.setColor(QPalette::Window, windowBg);
    pal.setColor(QPalette::Base, windowBg);
    pal.setColor(QPalette::Dark, windowDark);
    pal.setColor(QPalette::Text, mainText);
    pal.setColor(QPalette::ButtonText, mainText);
    pal.setColor(QPalette::Mid, Style::themedBorder(windowBg));
    pal.setColor(QPalette::Highlight, actionColor);
    pal.setColor(QPalette::HighlightedText,
                 Style::isLightColor(actionColor) ? QColor(30, 30, 30) : QColor(245, 245, 245));
    setPalette(pal);
    setAutoFillBackground(true);
    if (centralWidget() != nullptr) {
        centralWidget()->setAutoFillBackground(true);
        centralWidget()->setStyleSheet(
            QStringLiteral("QWidget#centralwidget { background-color: %1; }").arg(windowBg.name()));
    }
    update();

    // 标题栏跟随主题：深色主题→深色标题栏, 浅色主题→浅色标题栏
#ifdef Q_OS_WIN
    applyDarkTitlebar(this, !Style::isLightColor(windowBg));
#endif

    // 更新弹窗跟随主题
    if (updateDialog) {
        updateDialog->reloadTheme();
    }
    Style::ensureReadableControls(this);
    qDebug() << "[StartupTimer] reloadTheme DONE, total elapsed=" << themeTimer.elapsed() << "ms";
}

void Widget::nextChat()
{
    cycleChats(true);
}

void Widget::previousChat()
{
    cycleChats(false);
}

// Preparing needed to set correct size of icons for GTK tray backend
inline QIcon Widget::prepareIcon(QString path, int w, int h)
{
#ifdef Q_OS_LINUX

    QString desktop = QString::fromUtf8(getenv("XDG_CURRENT_DESKTOP"));
    if (desktop.isEmpty()) {
        desktop = QString::fromUtf8(getenv("DESKTOP_SESSION"));
    }

    desktop = desktop.toLower();
    if (desktop == "xfce" || desktop.contains("gnome") || desktop == "mate" || desktop == "x-cinnamon") {
        if (w > 0 && h > 0) {
            QSvgRenderer renderer(path);

            QPixmap pm(w, h);
            pm.fill(Qt::transparent);
            QPainter painter(&pm);
            renderer.render(&painter, pm.rect());

            return pm;
        }
    }
#else
    std::ignore = w;
    std::ignore = h;
#endif
    return QIcon(path);
}

void Widget::searchChats()
{
    const QString searchString = ui->searchContactText->text();

    // 范围分类（好友/群组/全部）
    bool hideConferences = false; // 隐藏群组
    bool hideFriends = false;     // 隐藏好友
    if (filterGroup->checkedAction() == filterFriendsAction) {
        hideConferences = true;
    } else if (filterGroup->checkedAction() == filterGroupsAction) {
        hideFriends = true;
    }

    // 状态筛选（全部/在线/离线）
    bool hideOnline = false;
    bool hideOffline = false;
    if (filterStatusGroup->checkedAction() == filterStatusOnlineAction) {
        hideOffline = true;
    } else if (filterStatusGroup->checkedAction() == filterStatusOfflineAction) {
        hideOnline = true;
    }

    chatListWidget->searchChatRooms(searchString, hideOnline, hideOffline, hideConferences,
                                    hideFriends);

    updateFilterText();
}

void Widget::changeDisplayMode()
{
    filterDisplayGroup->setEnabled(false);

    if (filterDisplayGroup->checkedAction() == filterDisplayActivity) {
        chatListWidget->setMode(FriendListWidget::SortingMode::Activity);
    } else if (filterDisplayGroup->checkedAction() == filterDisplayName) {
        chatListWidget->setMode(FriendListWidget::SortingMode::Name);
    }

    searchChats();
    filterDisplayGroup->setEnabled(true);

    updateFilterText();
}

void Widget::updateFilterText()
{
    // 按钮文字显示当前状态筛选（全部/在线/离线）
    QString text;
    if (filterStatusGroup->checkedAction() == filterStatusOnlineAction)
        text = tr("在线");
    else if (filterStatusGroup->checkedAction() == filterStatusOfflineAction)
        text = tr("离线");
    else
        text = tr("全部");
    ui->searchContactFilterBox->setText(text);
}

bool Widget::isChatroomVisible(const GenericChatroomWidget* chatroom) const
{
    if (!chatroom) return false;
    bool visible = false;
    const bool isGroup = chatroom->getConference() != nullptr;
    if (isGroup) {
        const auto form = conferenceForms.value(chatroom->getConference()->getPersistentId());
        visible = form && form->isVisible();
    } else if (const auto* friendModel = chatroom->getFriend()) {
        const auto form = chatForms.value(friendModel->getPublicKey());
        visible = form && form->isVisible();
    }
    const bool avatarOnly = chatListWidget->isAvatarOnly();
    return NotificationPolicy::conversationVisible(chatroom == activeChatroomWidget, visible, isGroup,
        !avatarOnly && ui->filterFriendsTab->isChecked(), !avatarOnly && ui->filterGroupsTab->isChecked());
}

void Widget::updateGroupTabBadge()
{
    if (groupTabBadge == nullptr || ui->filterGroupsTab == nullptr) {
        return;
    }

    QList<int> unread;
    for (auto it = conferenceWidgets.constBegin(); it != conferenceWidgets.constEnd(); ++it) {
        const ConferenceWidget* w = it.value();
        if (w != nullptr && w->getConference() != nullptr) {
            unread.append(w->getConference()->getUnreadMessages());
        }
    }

    const int total = CountBadge::totalUnread(unread);
    if ((groupTabBadge->count() == 0) != (total == 0))
        qtoxDiagnosticEvent("侧栏未读", "群标签角标显示状态变化",
            QStringLiteral("未读条数=%1，群条目数=%2").arg(total).arg(conferenceWidgets.size()), 1000);
    groupTabBadge->setCount(total);
}

void Widget::positionGroupTabBadge()
{
    if (groupTabBadge) groupTabBadge->reposition();
}

void Widget::updateFriendTabBadge()
{
    if (friendTabBadge == nullptr || ui->filterFriendsTab == nullptr) {
        return;
    }

    QList<int> unread;
    for (auto it = friendWidgets.constBegin(); it != friendWidgets.constEnd(); ++it) {
        const FriendWidget* w = it.value();
        if (w != nullptr && w->getFriend() != nullptr) {
            unread.append(w->getFriend()->getUnreadMessages());
        }
    }

    friendTabBadge->setCount(CountBadge::totalUnread(unread));
}

void Widget::positionFriendTabBadge()
{
    if (friendTabBadge) friendTabBadge->reposition();
}

void Widget::searchCircle(CircleWidget& circleWidget)
{
    chatListWidget->applyCircleSearch(circleWidget);
}

bool Widget::conferencesVisible() const
{
    // 群组是否可见：好友/全部分类可见，仅「群组」分类时隐藏好友但群组仍可见
    return chatListWidget->isAvatarOnly() || filterGroup->checkedAction() != filterFriendsAction;
}

void Widget::friendListContextMenu(const QPoint& pos)
{
    QMenu menu(this);
    QAction* createConferenceAction = menu.addAction(QIcon(QStringLiteral(":/img/conference.svg")), tr("创建新群聊..."));
    QAction* createCircleAction = menu.addAction(QIcon(QStringLiteral(":/themes/default/chatForm/menuGroupPlus.svg")), tr("创建新分组..."));
    QAction* chosenAction = menu.exec(ui->friendList->mapToGlobal(pos));

    if (chosenAction == createCircleAction) {
        chatListWidget->addCircleWidget();
    } else if (chosenAction == createConferenceAction) {
        /* 【修复】原先直接建公开群；现在先让用户选群类型、密码与人数上限 */
        Group::CreateOptions options;
        if (!Group::NewGroupDialog::run(this, options)) {
            return;
        }
        core->createConference(options.privacy, options.password, options.peerLimit, options.name);
        filterGroupsAction->trigger();
    }
}

void Widget::openFavoritesDialog()
{
    FavoritesManager::init(settings.getPaths().getSettingsDirPath());
    if (favoritesDialog.isNull()) {
        favoritesDialog = new FavoritesDialog(this);
        connect(favoritesDialog.data(), &FavoritesDialog::openChatRequested, this,
                &Widget::openChatFromFavorite);
    }
    favoritesDialog->refresh();
    favoritesDialog->show();
    favoritesDialog->raise();
    favoritesDialog->activateWindow();
}

void Widget::openChatFromFavorite(const QString& chatKey, bool isConference)
{
    if (isConference) {
        for (auto it = conferenceWidgets.constBegin(); it != conferenceWidgets.constEnd(); ++it) {
            if (it.key().toString() == chatKey) {
                openDialog(it.value(), /* newWindow = */ false);
                return;
            }
        }
    } else {
        for (auto it = friendWidgets.constBegin(); it != friendWidgets.constEnd(); ++it) {
            if (it.key().toString() == chatKey) {
                openDialog(it.value(), /* newWindow = */ false);
                return;
            }
        }
    }
}

void Widget::friendRequestsUpdate()
{
    const unsigned int unreadFriendRequests = settings.getUnreadFriendRequests();
#ifdef Q_OS_ANDROID
    if(mobileContacts)mobileContacts->setInvitations(unreadFriendRequests,unreadConferenceInvites);
#endif

    if (unreadFriendRequests == 0) {
        delete friendRequestsButton;
        friendRequestsButton = nullptr;
    } else if (friendRequestsButton == nullptr) {
        friendRequestsButton = new QPushButton(this);
        Style::applyInvitationBannerStyle(friendRequestsButton);
        ui->statusLayout->insertWidget(ui->statusLayout->indexOf(ui->searchContactsContainer) + 1,
                                      friendRequestsButton);

        connect(friendRequestsButton, &QPushButton::released, this, [this]() {
            onAddClicked();
            addFriendForm->setMode(AddFriendForm::Mode::FriendRequest);
        });
    }

    if (friendRequestsButton != nullptr) {
        friendRequestsButton->setText(tr("%n 个新好友请求", "", unreadFriendRequests));
    }
}

void Widget::conferenceInvitesUpdate()
{
#ifdef Q_OS_ANDROID
    if(mobileContacts)mobileContacts->setInvitations(settings.getUnreadFriendRequests(),unreadConferenceInvites);
#endif
    if (unreadConferenceInvites == 0) {
        delete conferenceInvitesButton;
        conferenceInvitesButton = nullptr;
    } else if (conferenceInvitesButton == nullptr) {
        conferenceInvitesButton = new QPushButton(this);
        Style::applyInvitationBannerStyle(conferenceInvitesButton);
        ui->statusLayout->insertWidget(ui->statusLayout->indexOf(ui->searchContactsContainer) + 1,
                                      conferenceInvitesButton);

        connect(conferenceInvitesButton, &QPushButton::released, this, &Widget::onConferenceClicked);
    }

    if (conferenceInvitesButton != nullptr) {
        conferenceInvitesButton->setText(tr("%n 个新群聊邀请", "", unreadConferenceInvites));
    }
}

void Widget::conferenceInvitesClear()
{
    unreadConferenceInviteKeys.clear();
    unreadConferenceInvites = 0;
    conferenceInvitesUpdate();
}


void Widget::retranslateUi()
{
    if (navRailCtrl_) navRailCtrl_->retranslateUi();
    qDebug() << "[StartupTimer] retranslateUi: calling ui->retranslateUi(this)";
    ui->retranslateUi(this);
    qDebug() << "[StartupTimer] retranslateUi: ui done, checking core=" << (core != nullptr);
    if (core) {
        setUsername(core->getUsername());
        setStatusMessage(core->getStatusMessage());
    } else {
        qWarning() << "[retranslateUi] core is null, skipping username/status";
    }
    qDebug() << "[StartupTimer] retranslateUi: username/status done";
    qDebug() << "[StartupTimer] retranslateUi: setText filterDisplayName...";
    filterDisplayName->setText(tr("按名称"));
    qDebug() << "[StartupTimer] retranslateUi: setText filterDisplayActivity...";
    filterDisplayActivity->setText(tr("按活跃度"));
    qDebug() << "[StartupTimer] retranslateUi: setText filterAllAction...";
    filterAllAction->setText(tr("全部"));
    filterStatusAllAction->setText(tr("全部"));
    filterStatusOnlineAction->setText(tr("在线"));
    filterStatusOfflineAction->setText(tr("离线"));
    filterFriendsAction->setText(tr("好友"));
    filterGroupsAction->setText(tr("群聊"));
    ui->searchContactText->setPlaceholderText(tr("搜索联系人"));
    updateFilterText();
    qDebug() << "[StartupTimer] retranslateUi: filter/text done";

    statusOnline->setText(tr("在线", "Button to set your status to 'Online'"));
    statusAway->setText(tr("离开", "Button to set your status to 'Away'"));
    statusBusy->setText(tr("忙碌", "Button to set your status to 'Busy'"));
    actionLogout->setText(tr("退出登录", "Tray action menu to logout user"));
    actionQuit->setText(tr("退出", "Tray action menu to exit Tox"));
    actionShow->setText(tr("显示", "Tray action menu to show qTox window"));
    qDebug() << "[StartupTimer] retranslateUi: status/action done";

    if (!settings.getSeparateWindow() && ((settingsWidget != nullptr) && settingsWidget->isShown())) {
        setWindowTitle(fromDialogType(DialogType::SettingDialog));
    }

    friendRequestsUpdate();
    conferenceInvitesUpdate();


#ifdef Q_OS_MAC
    nexus.retranslateUi();

    filterMenu->menuAction()->setText(tr("筛选..."));

    fileMenu->setText(tr("文件"));
    editMenu->setText(tr("编辑"));
    contactMenu->setText(tr("联系人"));
    changeStatusMenu->menuAction()->setText(tr("更改状态"));
    editProfileAction->setText(tr("编辑个人资料"));
    logoutAction->setText(tr("退出登录"));
    addContactAction->setText(tr("添加联系人..."));
    nextConversationAction->setText(tr("下一个会话"));
    previousConversationAction->setText(tr("上一个会话"));
#endif
}

void Widget::focusChatInput()
{
    if (!ChatTextEdit::canFocusInWindow(this)) return;
    if (activeChatroomWidget != nullptr) {
        if (const Friend* f = activeChatroomWidget->getFriend()) {
            // 【自定义】懒加载：active 窗口理论上必已建，保险起见仍走 ensureFriendForm
            if (auto* form = ensureFriendForm(f->getPublicKey())) {
                form->focusInput();
            }
        } else if (Conference* c = activeChatroomWidget->getConference()) {
            if (auto form = conferenceForms.value(c->getPersistentId())) form->focusInput();
        }
    }
}

void Widget::refreshPeerListsLocal(const QString& username)
{
    for (Conference* c : conferenceList->getAllConferences()) {
        c->updateUsername(core->getSelfPublicKey(), username);
    }
}

void Widget::connectCircleWidget(CircleWidget& circleWidget) const
{
    connect(&circleWidget, &CircleWidget::newContentDialog, this, &Widget::registerContentDialog);
}

void Widget::connectFriendWidget(FriendWidget& friendWidget) const
{
    connect(&friendWidget, &FriendWidget::updateFriendActivity, this, &Widget::updateFriendActivity);
}

/**
 * @brief Change the title of the main window.
 * @param title Title to set.
 *
 * This is usually always visible to the user.
 */
void Widget::formatWindowTitle(const QString& content)
{
    if (content.isEmpty()) {
        setWindowTitle("qTox");
    } else {
        setWindowTitle(content + " - qTox");
    }
}

void Widget::registerIpcHandlers()
{
    ipc.registerEventHandler(activateHandlerKey, &toxActivateEventHandler, this);
    ipc.registerEventHandler(saveHandlerKey, &ToxSave::toxSaveEventHandler, toxSave.get());
}

bool Widget::handleToxSave(const QString& path)
{
    return toxSave->handleToxSave(path);
}

#ifdef Q_OS_ANDROID
void Widget::setupMobileUI()
{
    ui->mainSplitter->hide();MobileLayout::constrainToParent(this);
    auto* central=centralWidget();MobileLayout::constrainToParent(central);
    central->layout()->setContentsMargins(0,0,0,0);central->layout()->setSpacing(0);central->layout()->setSizeConstraint(QLayout::SetNoConstraint);
    auto* mobileRoot=new QWidget(central);mobileRoot->setObjectName("mobileRoot");mobileRoot->setProperty("qtoxMobileSurface",true);
    auto* root=new QVBoxLayout(mobileRoot);root->setContentsMargins(0,0,0,0);root->setSpacing(0);
    MobileLayout::constrainToParent(mobileRoot);mobileRoot->setAutoFillBackground(true);
    setupMobileTopBar();root->addWidget(topBar);new MobileKeyboardAvoidance(mobileRoot);
    mobilePageStack=new QStackedWidget(mobileRoot);MobileLayout::constrainToParent(mobilePageStack);root->addWidget(mobilePageStack,1);
    for(int page=0;page<=PAGE_CHAT;++page){
        auto* host=new QWidget(mobilePageStack);host->setMinimumSize(0,0);
        auto* layout=new QVBoxLayout(host);layout->setContentsMargins(0,0,0,0);layout->setSpacing(0);MobileLayout::constrainToParent(host);mobilePageStack->addWidget(host);
    }
    friendListContainer=mobilePageStack->widget(PAGE_FRIENDS);
    ui->statusPanel->hide();
    mobileContacts=new MobileContacts(mobilePageStack->widget(PAGE_CHATS));
    mobilePageStack->widget(PAGE_CHATS)->layout()->addWidget(mobileContacts);
    mobileFriends=new MobileContacts(mobilePageStack->widget(PAGE_FRIENDS));
    mobileFriends->setFriendsOnly(true);
    mobileContacts->hideSearch();mobileFriends->hideSearch();
    mobileContacts->setInvitations(settings.getUnreadFriendRequests(),unreadConferenceInvites);
    connect(mobileContacts,&MobileContacts::friendInvitationsClicked,this,[this]{onAddClicked();addFriendForm->setMode(AddFriendForm::Mode::FriendRequest);});
    connect(mobileContacts,&MobileContacts::groupInvitationsClicked,this,&Widget::onConferenceClicked);
    for(auto* list:{mobileContacts,mobileFriends})connect(list,&MobileContacts::friendDropped,this,[this](const QString& key,int circleId){
        if(!key.startsWith(QStringLiteral("f:")) || circleId<0 || circleId>=settings.getCircleCount())return;
        const ToxPk pk(key.mid(2));if(auto* item=friendWidgets.value(pk,nullptr)){item->moveToCircle(circleId);scheduleMobileContactsRefresh();}
    });
    for(auto* list:{mobileContacts,mobileFriends})connect(list,&MobileContacts::held,this,[this,list](const QString& key,const QPoint& position){
        const auto menuColors = MobilePalette::palette(style);
        if (key.startsWith(QStringLiteral("g:"))) {
            const QByteArray rawId = QByteArray::fromHex(key.mid(2).toLatin1());
            if (rawId.size() != ConferenceId::size) return;
            const ConferenceId id(rawId);
            if (!conferenceList->findConference(id)) return;
            MobileComboPopup::openActionsAt(list, position, {tr("查看群聊资料"), tr("退出群聊"), tr("取消")}, [this, id](int action) {
                auto* group = conferenceList->findConference(id);
                if (!group) return;
                if (action == 0) showGroupInfoPage(group);
                else if (action == 1) removeConference(group);
            }, &menuColors);
            return;
        }
        if(!key.startsWith(QStringLiteral("f:")))return;
        const ToxPk pk(key.mid(2));
        if(!friendList->findFriend(pk))return;
        MobileComboPopup::openActionsAt(list,position,{tr("查看好友资料"),tr("修改备注"),tr("删除好友"),tr("创建分组"),tr("移动到分组"),tr("删除分组"),tr("创建群聊并邀请"),tr("邀请到群聊"),tr("取消")},[this,pk,list,position](int action){
            auto* person=friendList->findFriend(pk);if(!person)return;
            if(action==0)showFriendInfoPage(person);
            else if(action==1){
                auto* dialog=new QInputDialog(this);dialog->setAttribute(Qt::WA_DeleteOnClose);
                dialog->setWindowTitle(tr("修改备注"));dialog->setLabelText(tr("好友名称："));
                dialog->setTextValue(person->getDisplayedName());
                connect(dialog,&QInputDialog::textValueSelected,this,[this,pk](const QString& value){
                    if(auto* current=friendList->findFriend(pk))current->setAlias(value.trimmed());
                });
                dialog->open();
            } else if(action==2)removeFriend(person,false);
            else if(action==3) {
                auto* dialog = new QInputDialog(this); dialog->setAttribute(Qt::WA_DeleteOnClose);
                dialog->setWindowTitle(tr("创建分组")); dialog->setLabelText(tr("分组名称："));
                connect(dialog, &QInputDialog::textValueSelected, this, [this](const QString& name) {
                    const QString trimmed = name.trimmed(); if (trimmed.isEmpty()) return;
                    const int id = settings.addCircle(trimmed, Settings::CircleScope::Friends);
                    chatListWidget->addCircleWidget(id); settings.savePersonal(); scheduleMobileContactsRefresh();
                }); dialog->open();
            } else if(action==4 || action==5) {
                QStringList names; QVector<int> ids;
                for(int i=0;i<settings.getCircleCount();++i) if(settings.circleAcceptsScope(i,Settings::CircleScope::Friends) && CircleWidget::getFromID(i)) {names.append(settings.getCircleName(i)); ids.append(i);}
                if(names.isEmpty()) { QMessageBox::information(this,tr("分组"),tr("还没有分组")); return; }
                const auto colors=MobilePalette::palette(style);
                MobileComboPopup::openActionsAt(list,position,names,[this,pk,ids,action](int row) {
                    if(row<0 || row>=ids.size()) return;
                    const int id=ids.at(row);
                    if(action==4) {if(auto* item=friendWidgets.value(pk,nullptr)) {item->moveToCircle(id);scheduleMobileContactsRefresh();}}
                    else if(auto* circle=CircleWidget::getFromID(id)) {
                        auto* confirm=new QMessageBox(QMessageBox::Question,tr("删除分组"),tr("确定删除分组“%1”？").arg(settings.getCircleName(id)),QMessageBox::Yes|QMessageBox::No,this);
                        confirm->setAttribute(Qt::WA_DeleteOnClose);
                        connect(confirm,&QMessageBox::finished,this,[this,id](int answer){if(answer==QMessageBox::Yes)if(auto* current=CircleWidget::getFromID(id)){chatListWidget->removeCircleWidget(current);scheduleMobileContactsRefresh();}});confirm->open();
                    }
                }, &colors);
            } else if(action==6) {
                const auto room=chatManager->getFriendChatroom(pk);
                if (!room || !room->canBeInvited()) {
                    QMessageBox::information(this,tr("邀请好友"),tr("好友当前不在线，在线后才能邀请入群。"));
                    return;
                }
                room->inviteToNewConference();
            } else if(action==7) {
                const auto room=chatManager->getFriendChatroom(pk);
                if(!room || !room->canBeInvited()) { QMessageBox::information(this,tr("邀请好友"),tr("好友当前不在线，在线后才能邀请入群。")); return; }
                QStringList names; QVector<ConferenceId> ids;
                for(const auto& entry:room->getConferences()) if(entry.conference && entry.conference->canInvite(entry.conference->getSelfPk())) {names.append(entry.name);ids.append(entry.conference->getPersistentId());}
                if(names.isEmpty()) { QMessageBox::information(this,tr("邀请到群聊"),tr("没有可邀请的群聊"));return; }
                const auto colors=MobilePalette::palette(style);
                MobileComboPopup::openActionsAt(list,position,names,[this,pk,ids](int row){if(row<0 || row>=ids.size())return; const auto room=chatManager->getFriendChatroom(pk); const auto* group=conferenceList->findConference(ids.at(row));if(room && group && room->canBeInvited() && group->canInvite(group->getSelfPk()))room->inviteFriend(group);}, &colors);
            }
        }, &menuColors);
    });
    connect(&profile,&Profile::selfAvatarChanged,this,[this]{refreshMobileChrome();});
    connect(core,&Core::statusSet,this,[this]{refreshMobileChrome();});
    mobilePageStack->widget(PAGE_FRIENDS)->layout()->addWidget(mobileFriends);
    mobileContactsTimer=new QTimer(this);mobileContactsTimer->setSingleShot(true);mobileContactsTimer->setInterval(60);
    connect(mobileContactsTimer,&QTimer::timeout,this,&Widget::refreshMobileContacts);
    connect(&profile,&Profile::friendAvatarChanged,this,[this]{scheduleMobileContactsRefresh();});
    connect(&NetworkQualityMonitor::instance(), &NetworkQualityMonitor::qualityChanged, this, [this]{scheduleMobileContactsRefresh();});
    for(auto* list:{mobileContacts,mobileFriends})connect(list,&MobileContacts::activated,this,[this](const QString& key){
        for(auto* item:friendWidgets)if(item && QStringLiteral("f:")+item->getFriend()->getPublicKey().toString()==key){onChatroomWidgetClicked(item);return;}
        for(auto* item:conferenceWidgets)if(item && QStringLiteral("g:")+item->getConference()->getPersistentId().toString()==key){onChatroomWidgetClicked(item);return;}
    });
    if(navRail_)navRail_->hide();moveMobileContent(PAGE_CHAT);
    setupMobileBottomNav();root->addWidget(bottomNav);central->layout()->addWidget(mobileRoot);
    showMobilePage(PAGE_CHATS);updateMobileTopBar(tr("聊天"));
    refreshMobileChrome();refreshMobileContacts();
    QNativeInterface::QAndroidApplication::runOnAndroidMainThread([] {
        const auto context = QNativeInterface::QAndroidApplication::context();
        QJniObject::callStaticMethod<void>("io/github/qtox/android/MobilePlatform", "prepareNotifications", "(Landroid/content/Context;)V", context);
    });
    auto* notificationTimer = new QTimer(this);
    notificationTimer->setInterval(500);
    connect(notificationTimer, &QTimer::timeout, this, [this] {
        const QString key = QJniObject::callStaticObjectMethod("io/github/qtox/android/MobilePlatform", "takeNotificationConversation", "()Ljava/lang/String;").toString();
        if (key.isEmpty()) return;
        for (auto* item : friendWidgets) if (item && QStringLiteral("f:") + item->getFriend()->getPublicKey().toString() == key) { onChatroomWidgetClicked(item); return; }
        for (auto* item : conferenceWidgets) if (item && QStringLiteral("g:") + item->getConference()->getPersistentId().toString() == key) { onChatroomWidgetClicked(item); return; }
    });
    notificationTimer->start();
}

void Widget::showMobileForm(const QString& title,const std::function<void()>& display)
{
    hideMainForms(nullptr);moveMobileContent(PAGE_CHAT);display();showMobileChatFullscreen();updateMobileTopBar(title);topBar->show();
}

void Widget::moveMobileContent(int page)
{
    if(!mobilePageStack || !contentLayout || !contentLayout->parentWidget())return;
    auto* host=contentLayout->parentWidget();auto* destination=mobilePageStack->widget(page);
    if(host==destination)return;
    MobileLayout::constrainToParent(host);destination->layout()->addWidget(host);host->show();
}

void Widget::setupMobileTopBar()
{
    topBar=new QWidget;topBar->setObjectName(QStringLiteral("mobileTopBar"));topBar->setProperty("qtoxMobileSurface",true);topBar->setFixedHeight(64);
    auto* layout=new QHBoxLayout(topBar);layout->setContentsMargins(14,0,10,0);layout->setSpacing(6);
    topBackBtn=new MobileNavigationButton(topBar);topBackBtn->setAccessibleName(tr("返回"));topBackBtn->hide();
    topAvatarBtn=new MobileAccountButton(topBar);
    topStatusBtn=new MobileAccountButton(topBar);topStatusBtn->setProperty("statusOnly",true);topStatusBtn->setAccessibleName(tr("选择状态"));
    connect(topStatusBtn,&QPushButton::clicked,this,[this]{const auto colors=MobilePalette::palette(style);MobileComboPopup::openActions(topStatusBtn,{tr("在线"),tr("离开"),tr("忙碌")},[this](int row){const auto chosen=row==0?Status::Status::Online:row==1?Status::Status::Away:Status::Status::Busy;core->setStatus(chosen);qInfo()<<"[MobileStatus] selected="<<row<<"connected="<<ui->statusButton->isEnabled();},&colors,{QColor("#35a85a"),QColor("#c6a53c"),QColor("#d45b5b")});});
    connect(topAvatarBtn,&QPushButton::clicked,this,[this]{QTimer::singleShot(0,this,[this]{handleMobileNavClick(PAGE_PROFILE);});});
    topSearchBtn=new MobileIconButton(topBar);topSearchBtn->setCheckable(true);topSearchBtn->setAccessibleName(tr("搜索"));
    mobileHeaderSearch=new QLineEdit(topBar);mobileHeaderSearch->setPlaceholderText(tr("搜索"));mobileHeaderSearch->setClearButtonEnabled(true);mobileHeaderSearch->hide();
    connect(mobileHeaderSearch,&QLineEdit::textChanged,this,[this](const QString& text){if(mobilePageStack->currentIndex()==PAGE_FRIENDS)mobileFriends->setSearchQuery(text);else mobileContacts->setSearchQuery(text);});
    connect(topSearchBtn,&QPushButton::clicked,this,[this](bool checked){mobileHeaderSearch->setVisible(checked);topAvatarBtn->setVisible(!checked);topTitle->setVisible(!checked);if(checked)mobileHeaderSearch->setFocus();else {mobileHeaderSearch->clear();QGuiApplication::inputMethod()->hide();}refreshMobileChrome();});
    topTitle=new QLabel(tr("聊天"),topBar);topTitle->setMinimumWidth(0);topTitle->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Preferred);
    topAddBtn=new QPushButton(topBar);topAddBtn->setAccessibleName(tr("添加好友"));
    topSwitchAccountBtn=new QPushButton(topBar);topSwitchAccountBtn->setAccessibleName(tr("切换账号"));
    layout->addWidget(topBackBtn);layout->addWidget(topAvatarBtn);layout->addWidget(topTitle,1);layout->addWidget(mobileHeaderSearch,1);layout->addWidget(topSearchBtn);layout->addWidget(topAddBtn);layout->addWidget(topSwitchAccountBtn);layout->addWidget(topStatusBtn);
    connect(topBackBtn,&QPushButton::clicked,this,&Widget::onMobileBackClicked);
    connect(topAddBtn,&QPushButton::clicked,this,[this]{
        const auto mobileMenuColors=MobilePalette::palette(style);
        MobileComboPopup::openActions(topAddBtn,{tr("添加好友"),tr("扫一扫"),tr("创建群组"),tr("传输文件")},[this](int row){
            if(row==0)onAddClicked();else if(row==1){onAddClicked();addFriendForm->scanFriend();}else if(row==2)onConferenceClicked();else onTransferClicked();
        }, &mobileMenuColors);
    });
    connect(topSwitchAccountBtn,&QPushButton::clicked,this,[this]{emit switchAccountRequested();});
}
void Widget::setupMobileBottomNav()
{
    bottomNav=new QWidget;bottomNav->setObjectName(QStringLiteral("mobileBottomNav"));bottomNav->setProperty("qtoxMobileSurface",true);bottomNav->setFixedHeight(64);
    auto* layout=new QHBoxLayout(bottomNav);layout->setContentsMargins(8,4,8,6);layout->setSpacing(4);
    const QStringList labels{tr("聊天"),tr("好友"),tr("设置"),tr("我的")};
    QVector<QPushButton*> buttons;
    for(int i=0;i<labels.size();++i){auto* button=new QPushButton(labels[i],bottomNav);button->setCheckable(true);button->setChecked(i==0);button->setMinimumHeight(48);button->setMinimumWidth(0);layout->addWidget(button,1);buttons.push_back(button);
        connect(button,&QPushButton::clicked,this,[this,i]{for(auto* other:{navChats,navFriends,navSettings,navProfile})if(other)other->setChecked(false);auto* selected=QVector<QPushButton*>{navChats,navFriends,navSettings,navProfile}.at(i);selected->setChecked(true);handleMobileNavClick(i);refreshMobileChrome();});
    }
    navChats=buttons[0];navFriends=buttons[1];navSettings=buttons[2];navProfile=buttons[3];navProfile->hide();
}
void Widget::refreshMobileChrome()
{
    MobileSystemBars::apply(MobilePalette::surface(style));
    const auto colors=MobilePalette::palette(style);const auto ink=colors.color(QPalette::Text);const auto muted=colors.color(QPalette::PlaceholderText);const auto accent=colors.color(QPalette::Highlight);
    if(mobileContacts)mobileContacts->applyColors(colors);
    if(mobileFriends)mobileFriends->applyColors(colors);
    if(auto* root=findChild<QWidget*>(QStringLiteral("mobileRoot"))){root->setPalette(colors);root->setAutoFillBackground(true);}

    if(topAvatarBtn && mobilePageStack){
        const bool rootPage=!inChatFullscreen && (mobilePageStack->currentIndex()==PAGE_CHATS||mobilePageStack->currentIndex()==PAGE_FRIENDS);
        if(!rootPage && topSearchBtn->isChecked()){topSearchBtn->setChecked(false);mobileHeaderSearch->clear();mobileHeaderSearch->hide();}
        topAvatarBtn->setVisible(rootPage&&!topSearchBtn->isChecked());topSearchBtn->setVisible(rootPage);
        if(rootPage){topTitle->clear();topTitle->setVisible(!topSearchBtn->isChecked());}else topTitle->show();
        auto* account=static_cast<MobileAccountButton*>(topAvatarBtn);account->avatar=profile.loadAvatar(core->getSelfPublicKey(),core->getUsername());account->background=MobilePalette::surface(style);
        const auto status=ui->statusButton->isEnabled()?core->getStatus():Status::Status::Offline;account->statusColor=status==Status::Status::Online?QColor("#35a85a"):status==Status::Status::Away?QColor("#c6a53c"):status==Status::Status::Busy?QColor("#d45b5b"):QColor("#9399a3");account->update();
        auto* state=static_cast<MobileAccountButton*>(topStatusBtn);state->background=account->background;state->statusColor=account->statusColor;state->update();
        const bool profilePage=!inChatFullscreen && mobilePageStack->currentIndex()==PAGE_PROFILE;topStatusBtn->setVisible(profilePage);topStatusBtn->setEnabled(ui->statusButton->isEnabled());topStatusBtn->setToolTip(Status::getTitle(status));
        topSwitchAccountBtn->setVisible(rootPage);if(profilePage)topTitle->setText(tr("我"));
        auto* search=static_cast<MobileIconButton*>(topSearchBtn);search->foreground=ink;search->symbol=topSearchBtn->isChecked()?MobileIconButton::Close:MobileIconButton::Search;search->update();
        mobileHeaderSearch->setStyleSheet(QStringLiteral("QLineEdit{background:%1;color:%2;border:0;border-radius:18px;padding:0 10px;min-height:36px;}").arg(colors.color(QPalette::Base).name(),ink.name()));
    }
    if(topBar){
        topBar->setPalette(colors);
        if(auto* back=dynamic_cast<MobileNavigationButton*>(topBackBtn)){back->foreground=ink;back->update();}
        topBar->setStyleSheet(QStringLiteral("QWidget#mobileTopBar{background:%1;}").arg(MobilePalette::surface(style).name()));
        if(topTitle)topTitle->setStyleSheet(QStringLiteral("color:%1;background:transparent;font-size:22px;font-weight:600;").arg(ink.name()));
        const QVector<QPushButton*> buttons{topBackBtn,topAddBtn,topSwitchAccountBtn};const QStringList icons{QStringLiteral("back"),QStringLiteral("add"),QStringLiteral("menu")};
        for(int i=0;i<buttons.size();++i)if(auto* button=buttons[i]){button->setPalette(colors);button->setFixedSize(44,44);button->setIcon(MobilePalette::navigationIcon(icons[i],ink));button->setIconSize(QSize(24,24));button->setStyleSheet(QStringLiteral("QPushButton{background:transparent;border:0;border-radius:22px;}QPushButton:pressed{background:%1;}").arg(colors.color(QPalette::Base).name()));}
    }
    if(bottomNav){
        bottomNav->setStyleSheet(QStringLiteral("QWidget#mobileBottomNav{background:%1;border-top:1px solid %2;}").arg(MobilePalette::surface(style).name(),colors.color(QPalette::Mid).name()));
        const QVector<QPushButton*> buttons{navChats,navFriends,navSettings,navProfile};const QStringList icons{QStringLiteral("chat"),QStringLiteral("friends"),QStringLiteral("settings"),QStringLiteral("profile")};
        for(int i=0;i<buttons.size();++i)if(auto* button=buttons[i]){button->setIcon(MobilePalette::navigationIcon(icons[i],button->isChecked()?ink:muted));button->setIconSize(QSize(22,22));button->setStyleSheet(QStringLiteral("QPushButton{background:transparent;color:%1;border:0;border-radius:20px;font-size:14px;padding:0 2px;}QPushButton:checked{background:%2;color:%3;font-weight:600;}").arg(muted.name(),MobilePalette::navigationSelection(colors).name(),ink.name()));}
        if (navSettings && navRailCtrl_ && navRailCtrl_->settingsUpdateAvailable()) {
            navSettings->setIcon(MobilePalette::navigationIcon(QStringLiteral("settings"), Qt::white));
            navSettings->setStyleSheet(QStringLiteral("QPushButton, QPushButton:checked { background:#d53443; color:white; border:0; border-radius:20px; font-size:14px; padding:0 2px; font-weight:600; }"));
        }
    }
}
void Widget::scheduleMobileContactsRefresh(){if(mobileContactsTimer && !mobileContactsTimer->isActive())mobileContactsTimer->start();}
void Widget::refreshMobileContacts()
{
    if(!mobileContacts)return;QVector<MobileContacts::Entry> entries;
    const auto conversation = [](MobileContacts::Entry& entry, IChatLog* log) {
        if (!log || log->getNextIdx() <= log->getFirstIdx()) return;
        entry.conversation = entry.group;
        auto index = log->getNextIdx();
        int scanned = 0;
        while(index > log->getFirstIdx() && scanned++ < 64) {
            index = index - 1;
            const auto type = log->at(index).getContentType();
            if(type != ChatLogItem::ContentType::systemMessage) { entry.conversation = true; break; }
        }
        if(!entry.conversation) return;
        const auto& last = log->at(index);
        if(last.getContentType()==ChatLogItem::ContentType::unloaded) return;
        const auto time = last.getTimestamp();
        if(time.isValid()) entry.activity = time.toMSecsSinceEpoch();
        if(entry.subtitle!=tr("正在输入…") && last.getContentType()==ChatLogItem::ContentType::message)
            entry.subtitle=last.getContentAsMessage().message.content.simplified().left(160);
        else if(entry.subtitle!=tr("正在输入…") && last.getContentType()==ChatLogItem::ContentType::fileTransfer)
            entry.subtitle=tr("文件");
    };
    for(auto* item:friendWidgets){if(!item || !item->getFriend())continue;const auto* model=item->getFriend();MobileContacts::Entry entry;entry.key=QStringLiteral("f:")+model->getPublicKey().toString();entry.name=model->getDisplayedName();entry.subtitle=model->isTyping()?tr("正在输入…"):model->getStatusMessage();if(entry.subtitle.isEmpty())entry.subtitle=Status::getTitle(model->getStatus());entry.avatar=item->mobileAvatarPixmap();entry.unread=model->getUnreadMessages();entry.online=Status::isOnline(model->getStatus());entry.statusColor=StatusDot::colorFor(model->getStatus());entry.signalBars=NetworkQualityMonitor::instance().qualityFor(model->getPublicKey()).first;entry.circleId=settings.getFriendCircleID(model->getPublicKey());entry.activity=item->getLastActivity().isValid()?item->getLastActivity().toMSecsSinceEpoch():0;entry.contactSubtitle=entry.subtitle;conversation(entry,chatManager->getFriendChatLog(model->getPublicKey()));entries.push_back(entry);}
    for(auto* item:conferenceWidgets){if(!item || !item->getConference())continue;const auto* model=item->getConference();MobileContacts::Entry entry;entry.key=QStringLiteral("g:")+model->getPersistentId().toString();entry.name=model->getDisplayedName();entry.subtitle=model->isTyping()?tr("正在输入…"):tr("%1 位成员").arg(model->getPeersCount());entry.avatar=item->mobileAvatarPixmap();entry.unread=model->getUnreadMessages();entry.group=true;entry.conversation=true;entry.activity=0;conversation(entry,chatManager->getConferenceChatLog(model->getPersistentId()));entries.push_back(entry);}
    QVector<QPair<int, QString>> circles;
    for(int i=0;i<settings.getCircleCount();++i)if(settings.circleAcceptsScope(i,Settings::CircleScope::Friends))circles.append({i,settings.getCircleName(i)});
    if(mobileFriends){mobileFriends->setGroups(circles);mobileFriends->setEntries(entries);}
    mobileContacts->setGroups(circles);mobileContacts->setEntries(std::move(entries));
}

// ====== 导航逻辑 ======
void Widget::handleMobileNavClick(int index)
{
    if(topSearchBtn){topSearchBtn->setChecked(false);mobileHeaderSearch->clear();mobileHeaderSearch->hide();mobileContacts->setSearchQuery(QString());mobileFriends->setSearchQuery(QString());}
    const QVector<QPushButton*> tabs{navChats,navFriends,navSettings,navProfile};for(int i=0;i<tabs.size();++i)if(tabs[i])tabs[i]->setChecked(i==index);

    // 如果正在聊天全屏，先退回去
    if (inChatFullscreen) {
        hideMobileChatFullscreen();
    }

    switch (index) {
    case PAGE_CHATS:
        showMobilePage(PAGE_CHATS);
        updateMobileTopBar(tr("聊天"));
        topBackBtn->setVisible(false);
        topAddBtn->setVisible(true);
        break;

    case PAGE_FRIENDS:
        showMobilePage(PAGE_FRIENDS);
        updateMobileTopBar(tr("好友"));
        topBackBtn->setVisible(false);
        topAddBtn->setVisible(true);
        break;

    case PAGE_SETTINGS:
        onShowSettings(); // 内部已调 hideMainForms + reparent contentLayout
        showMobilePage(PAGE_SETTINGS);
        updateMobileTopBar(tr("设置"));
        topBackBtn->setVisible(true);
        topAddBtn->setVisible(false);
        break;

    case PAGE_PROFILE:
        showProfile(); // 内部已调 hideMainForms + reparent contentLayout
        showMobilePage(PAGE_PROFILE);
        updateMobileTopBar(tr("我"));
        topBackBtn->setVisible(true);
        topAddBtn->setVisible(false);
        break;
    }
    refreshMobileChrome();
}

void Widget::updateMobileTopBar(const QString& title)
{
    if (topTitle) {
        topTitle->setText(title);
    }
}

void Widget::showMobilePage(int index)
{
    if (mobilePageStack) {
        if(index==PAGE_CHATS || index==PAGE_FRIENDS)scheduleMobileContactsRefresh();
        mobilePageStack->setCurrentIndex(index);
    }
}

void Widget::onMobileBackClicked()
{
    if(friendInfoPage && friendInfoPage->isVisible()){onFriendInfoPageBackRequested();return;}
    if(groupInfoPage && groupInfoPage->isVisible()){onGroupInfoPageBackRequested();return;}
    qInfo() << "[MobileNavigation] back page=" << (mobilePageStack?mobilePageStack->currentIndex():-1) << "chat=" << inChatFullscreen;
    if (inChatFullscreen) {
        hideMobileChatFullscreen();
        return;
    }

    // 从设置/资料页返回消息列表
    hideMainForms(nullptr);
    showMobilePage(PAGE_CHATS);
    updateMobileTopBar(tr("聊天"));
    topBackBtn->setVisible(false);
    topAddBtn->setVisible(true);

    // 重置底部导航选中态
    if (navChats)    navChats->setChecked(true);
    if (navFriends)  navFriends->setChecked(false);
    if (navSettings) navSettings->setChecked(false);
    if (navProfile)  navProfile->setChecked(false);
    refreshMobileChrome();
}

void Widget::setMobileNavigationVisible(bool visible)
{
    if (bottomNav) bottomNav->setVisible(visible);
    if (topBar) topBar->setVisible(visible);
}

void Widget::showMobileChatFullscreen()
{
    moveMobileContent(PAGE_CHAT);
    inChatFullscreen = true;
    if(bottomNav)bottomNav->hide();
    if(topBar)topBar->hide();
    showMobilePage(PAGE_CHAT);
    topBackBtn->setVisible(true);
    topAddBtn->setVisible(false);
    topBar->raise();
    topBackBtn->raise();
    refreshMobileChrome();
}

void Widget::hideMobileChatFullscreen()
{
    inChatFullscreen = false;
    QGuiApplication::inputMethod()->hide();
    hideMainForms(nullptr);
    setMobileNavigationVisible(true);
    showMobilePage(PAGE_CHATS);
    updateMobileTopBar(tr("聊天"));
    topBackBtn->setVisible(false);
    topAddBtn->setVisible(true);

    // 重置底部导航
    if (navChats)    navChats->setChecked(true);
    if (navFriends)  navFriends->setChecked(false);
    if (navSettings) navSettings->setChecked(false);
    if (navProfile)  navProfile->setChecked(false);
    refreshMobileChrome();
}
#endif

void Widget::onRemoteControlPromptRequested(uint32_t friendId, uint32_t requestId, bool viewOnly)
{
    if (!remoteControlManager || !core) {
        return;
    }
    const ToxPk pk = core->getFriendPublicKey(friendId);
    Friend* f = friendList ? friendList->findFriend(pk) : nullptr;
    const QString peerName = f ? f->getDisplayedName() : pk.toString().left(8);

    auto* box = new QMessageBox(
        QMessageBox::Question, tr("远程控制请求"),
        viewOnly ? tr("好友「%1」请求仅查看您的屏幕（不会操纵键鼠），是否同意？").arg(peerName)
                 : tr("好友「%1」请求远程操控您的电脑，是否允许？\n控制期间您可随时点击「立即停止」收回控制权。")
                       .arg(peerName),
        QMessageBox::Yes | QMessageBox::No, this);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setButtonText(QMessageBox::Yes, tr("允许控制"));
    box->setButtonText(QMessageBox::No, tr("拒绝"));
    box->setDefaultButton(QMessageBox::No);
    connect(box, &QDialog::finished, this, [this, friendId, requestId](int result) {
        if (remoteControlManager) {
            remoteControlManager->respondToControlRequest(friendId, requestId,
                                                          result == QMessageBox::Yes);
        }
    });
    box->open();
}

void Widget::onRemoteControlledStateChanged(uint32_t friendId, bool active)
{
    if (!active) {
        if (floatingRemoteStopBanner && (activeControlledFriendId == friendId
                                         || activeControlledFriendId == std::numeric_limits<uint32_t>::max())) {
            floatingRemoteStopBanner->hide();
            activeControlledFriendId = std::numeric_limits<uint32_t>::max();
        }
        if (autoSwitchedScreenForRemote) {
            autoSwitchedScreenForRemote = false;
            if (settings.getRemoteControlRestoreCamera()) {
                if (!savedCameraBeforeRemote.isEmpty()
                    && !CameraDevice::isScreen(savedCameraBeforeRemote)
                    && savedCameraBeforeRemote != CameraDevice::NONE) {
                    cameraSource.setupDevice(savedCameraBeforeRemote, savedModeBeforeRemote);
                } else if (cameraSource.isScreenActive()) {
                    cameraSource.setupDevice(CameraDevice::NONE, VideoMode());
                }
            }
            savedCameraBeforeRemote.clear();
        }
        return;
    }

    // 若本端当前未在共享屏幕，同意被控制后自动为主控方开启低带宽主屏幕共享
    if (!cameraSource.isScreenActive()) {
        QString screenDev;
        for (const auto& pair : CameraDevice::getDeviceList()) {
            if (CameraDevice::isScreen(pair.first)) {
                screenDev = pair.first;
                break;
            }
        }
#ifdef Q_OS_WIN
        if (screenDev.isEmpty()) {
            screenDev = QStringLiteral("gdigrab#desktop");
        }
#endif
        if (!screenDev.isEmpty()) {
            QScreen* primary = QGuiApplication::primaryScreen();
            QRect region(0, 0, 1920, 1080);
            if (primary) {
                const QRect geo = primary->geometry();
                const qreal dpr = primary->devicePixelRatio();
                region = QRect(qRound(geo.x() * dpr), qRound(geo.y() * dpr),
                               qMax(2, qRound(geo.width() * dpr) & ~1),
                               qMax(2, qRound(geo.height() * dpr) & ~1));
            }
            savedCameraBeforeRemote = cameraSource.currentDeviceName();
            savedModeBeforeRemote = cameraSource.currentMode();
            autoSwitchedScreenForRemote = true;
            VideoMode mode(region);
            mode.fps = 24.0f;
            cameraSource.setupDevice(screenDev, mode);
            if (remoteControlManager) {
                remoteControlManager->setLocalScreenSharing(friendId, true, region);
            }
        }
    }

    activeControlledFriendId = friendId;
    if (!floatingRemoteStopBanner) {
        floatingRemoteStopBanner = new QFrame(this);
        floatingRemoteStopBanner->setObjectName(QStringLiteral("floatingRemoteStopBanner"));
#ifdef Q_OS_ANDROID
        floatingRemoteStopBanner->setWindowFlags(Qt::Tool | Qt::FramelessWindowHint);
#else
        floatingRemoteStopBanner->setWindowFlags(Qt::Tool | Qt::FramelessWindowHint
                                                 | Qt::WindowStaysOnTopHint);
        floatingRemoteStopBanner->setAttribute(Qt::WA_ShowWithoutActivating);
#endif
        floatingRemoteStopBanner->setStyleSheet(QStringLiteral(
            "QFrame#floatingRemoteStopBanner { background-color: rgba(180, 83, 9, 240);"
            " border: 1px solid #F59E0B; border-radius: 10px; }"
            "QFrame#floatingRemoteStopBanner QLabel { color: #FFFFFF; font-weight: 600;"
            " background: transparent; }"
            "QFrame#floatingRemoteStopBanner QPushButton { background-color: #DC2626; color: #FFFFFF;"
            " border: none; border-radius: 6px; padding: 5px 12px; font-weight: 600; }"
            "QFrame#floatingRemoteStopBanner QPushButton:hover { background-color: #B91C1C; }"));
        auto* layout = new QHBoxLayout(floatingRemoteStopBanner);
        layout->setContentsMargins(14, 8, 14, 8);
        layout->setSpacing(10);
        floatingRemoteStopLabel = new QLabel(floatingRemoteStopBanner);
        floatingRemoteStopBtn = new QPushButton(tr("立即停止"), floatingRemoteStopBanner);
        floatingRemoteStopBtn->setCursor(Qt::PointingHandCursor);
        layout->addWidget(floatingRemoteStopLabel);
        layout->addWidget(floatingRemoteStopBtn);
        connect(floatingRemoteStopBtn, &QPushButton::clicked, this, [this] {
            if (remoteControlManager
                && activeControlledFriendId != std::numeric_limits<uint32_t>::max()) {
                remoteControlManager->stopControl(activeControlledFriendId,
                                                  RemoteControl::StopReason::UserStopped);
            }
        });
    }

    QString peerName = tr("好友");
    if (core && friendList) {
        if (Friend* f = friendList->findFriend(core->getFriendPublicKey(friendId))) {
            peerName = f->getDisplayedName();
        }
    }
    floatingRemoteStopLabel->setText(tr("正在被 %1 远程控制").arg(peerName));
    floatingRemoteStopBanner->adjustSize();
    if (QScreen* scr = QGuiApplication::primaryScreen()) {
        const QRect avail = scr->availableGeometry();
        const int x = avail.center().x() - floatingRemoteStopBanner->width() / 2;
        const int y = avail.top() + 14;
        floatingRemoteStopBanner->move(x, y);
    }
    floatingRemoteStopBanner->show();
    floatingRemoteStopBanner->raise();
}
