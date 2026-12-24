/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "nexus.h"
#ifdef Q_OS_ANDROID
#include "src/widget/mobilepalette.h"
#include "src/widget/mobile/mobilelayout.h"
#include "src/widget/mobile/mobileinstaller.h"
#endif

#include "src/widget/menu/contextmenu.h"

#include "audio/audio.h"
#include "persistence/settings.h"
#include "src/core/core.h"
#include "src/core/coreav.h"
#include "src/ipc.h"
#include "src/model/conferenceinvite.h"
#include "src/model/status.h"
#include "src/persistence/databackupmanager.h"
#include "src/persistence/errorlogpath.h"
#include "src/persistence/profile.h"
#include "src/widget/style.h"
#include "src/widget/tool/imessageboxmanager.h"
#include "src/widget/tool/firstframereveal.h"
#include "src/widget/widget.h"
#include "video/camerasource.h"
#include "widget/loginscreen.h"

#include <QApplication>
#include <QKeyEvent>
#include <QCommandLineParser>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QScreen>
#include <QStandardPaths>
#include <QElapsedTimer>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>
#include <QPushButton>
#include <QLabel>

#include <cassert>
#include <vpx/vpx_image.h>

// Debug log to /sdcard — remove after debugging
static void crashLog(const char* msg)
{
    qtoxDiagnosticTrace("interaction", "%s", msg);
}

#ifdef Q_OS_MAC
#include <QActionGroup>
#include <QMenuBar>
#include <QSignalMapper>
#include <QWindow>
#endif

Q_DECLARE_OPAQUE_POINTER(ToxAV*)


Nexus::Nexus(Settings& settings_, IMessageBoxManager& messageBoxManager_,
             CameraSource& cameraSource_, IPC& ipc_, QObject* parent)
    : QObject(parent)
    , profile{nullptr}
    , settings{settings_}
    , widget{nullptr}
    , cameraSource{cameraSource_}
    , style{new Style()}
    , messageBoxManager{messageBoxManager_}
    , ipc{ipc_}
{
    /* 【右键菜单统一外观·2026-10-10】把 Style 注入为全局单例。
     *
     * 此前菜单配色只有 Widget::applyMenuPalette() 一条路径，它靠
     * findChildren<QMenu*>() 遍历 —— 只能扫到**有父对象**的菜单。
     * 而右键菜单绝大多数是栈上临时对象（QMenu menu;），压根扫不到，
     * 于是显示成 Qt 默认外观；少数有父对象的又带上了主题色，
     * 两者放在一起看就"长得不一样"。
     *
     * 这里注入后，ContextMenu::build() 内部会兜底取用这个全局 Style，
     * 无论菜单何时创建、有没有父对象，都由 Style::applyThemeToMenu 统一上色。
     * 必须在此处（创建任何界面之前）注入，否则登录页与早期弹出的菜单会漏掉。 */
    ContextMenu::setGlobalStyle(style.get());

    // 【自定义】在创建任何界面（登录页/主窗口）之前应用全局界面大小档位
    style->setUiScale(settings.getUiScale());
    connect(this, &Nexus::saveGlobal, &settings, &Settings::saveGlobal);

    /* 主题切换后重设一次全局指针的关联状态：applyMenuPalette 会在主题刷新后
     * 重新遍历所有常驻菜单，而临时菜单由 build() 每次现上色，无需额外处理。 */
}

Nexus::~Nexus()
{
#ifdef Q_OS_ANDROID
    for (int i = 0; i < sessions.size(); ++i) {
        if (sessions[i]->profile) {
            sessions[i]->profile->save();
        }
    }
    sessions.clear();
#else
    if (profile != nullptr) {
        History* hist = profile->getHistory();
        if (hist) {
            hist->sync();
        }
        widget = nullptr;
        profile->save();
        profile = nullptr;
    } else {
        widget = nullptr;
    }
#endif
    emit saveGlobal();
    // 【自定义】数据自动备份（退出钩子）：放到 saveGlobal 之后，此时聊天历史已同步、
    // 账户已保存（数据库已在 profile 析构时关闭）、全局设置已写盘，数据处于最终状态。
    // 默认关闭；开启后仅当数据自上次备份以来有变化才复制。两个数据根目录与
    // Windows/debian 的差异由 DataBackup 内部走 Paths 统一处理。
    // 退出路径失败不弹窗（界面销毁中跑消息循环有重入风险），仅写日志；
    // 设置页的"立即手动备份一次"失败才弹窗提示。
    if (settings.getAutoBackupEnabled()) {
        QString backupError;
        if (!DataBackup::backupIfChanged(settings, &backupError)) {
            qWarning().noquote() << QStringLiteral("退出时自动备份失败：") << backupError;
        }
    }
#ifdef Q_OS_MAC
    delete globalMenuBar;
#endif
}

void Nexus::start()
{
    qDebug() << "Starting up";
    qDebug() << "start: Q_OS_ANDROID =" 
#ifdef Q_OS_ANDROID
        "defined"
#else
        "NOT defined"
#endif
    ;

    qRegisterMetaType<Status::Status>("Status::Status");
    qRegisterMetaType<vpx_image>("vpx_image");
    qRegisterMetaType<uint8_t>("uint8_t");
    qRegisterMetaType<uint16_t>("uint16_t");
    qRegisterMetaType<uint32_t>("uint32_t");
    qRegisterMetaType<const int16_t*>("const int16_t*");
    qRegisterMetaType<int32_t>("int32_t");
    qRegisterMetaType<int64_t>("int64_t");
    qRegisterMetaType<size_t>("size_t");
    qRegisterMetaType<QPixmap>("QPixmap");
    qRegisterMetaType<Profile*>("Profile*");
    qRegisterMetaType<ToxAV*>("ToxAV*");
    qRegisterMetaType<ToxFile>("ToxFile");
    qRegisterMetaType<ToxFile::FileDirection>("ToxFile::FileDirection");
    qRegisterMetaType<std::shared_ptr<VideoFrame>>("std::shared_ptr<VideoFrame>");
    qRegisterMetaType<ToxPk>("ToxPk");
    qRegisterMetaType<ToxId>("ToxId");
    qRegisterMetaType<ToxPk>("ConferenceId");
    qRegisterMetaType<ToxPk>("ChatId");
    qRegisterMetaType<ConferenceInvite>("ConferenceInvite");
    qRegisterMetaType<ReceiptNum>("ReceiptNum");
    qRegisterMetaType<RowId>("RowId");
    qRegisterMetaType<uint64_t>("uint64_t");

    qDebug() << "start: after qRegisterMetaType, calling setQuitOnLastWindowClosed";
    qApp->setQuitOnLastWindowClosed(false);
    qDebug() << "start: setQuitOnLastWindowClosed done";

#ifdef Q_OS_MAC
    globalMenuBar = new QMenuBar();
    dockMenu = new QMenu(globalMenuBar);

    viewMenu = globalMenuBar->addMenu(QString());

    windowMenu = globalMenuBar->addMenu(QString());
    globalMenuBar->addAction(windowMenu->menuAction());

    fullScreenAction = viewMenu->addAction(QString());
    fullScreenAction->setShortcut(QKeySequence::FullScreen);
    connect(fullScreenAction, &QAction::triggered, this, &Nexus::toggleFullScreen);

    minimizeAction = windowMenu->addAction(QString());
    minimizeAction->setShortcut(Qt::CTRL | Qt::Key_M);
    connect(minimizeAction, &QAction::triggered, this, [this]() {
        minimizeAction->setEnabled(false);
        QApplication::focusWindow()->showMinimized();
    });

    windowMenu->addSeparator();
    frontAction = windowMenu->addAction(QString());
    connect(frontAction, &QAction::triggered, this, &Nexus::bringAllToFront);

    auto* quitAction = new QAction(globalMenuBar);
    quitAction->setMenuRole(QAction::QuitRole);
    connect(quitAction, &QAction::triggered, qApp, &QApplication::quit);

    retranslateUi();
#endif

    qDebug() << "start: after Q_OS_MAC block, checking Q_OS_ANDROID";

#ifdef Q_OS_ANDROID
    qDebug() << "start: Q_OS_ANDROID branch - calling showLogin()";
    // Show login dialog first; accountStack created after login succeeds
    showLogin();
#else
    qDebug() << "start: NON-Android branch - calling showMainGUI()";
    showMainGUI();
#endif
}

#ifdef Q_OS_ANDROID
bool Nexus::eventFilter(QObject* watched,QEvent* event)
{
    static bool routing=false;
    auto* source=qobject_cast<QWidget*>(watched);
    if(!routing && accountStack && source && source->window()==accountStack && event->type()==QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key()==Qt::Key_Back) {
        if(auto* overlay=accountStack->findChild<QWidget*>(QStringLiteral("mobileComboOverlay"));overlay&&overlay->isVisible()) {overlay->hide();overlay->deleteLater();event->accept();return true;}
        auto* page=accountStack->currentWidget();
        routing=true;
        if(qobject_cast<Widget*>(page) || qobject_cast<LoginScreen*>(page))QApplication::sendEvent(page,event);
        else if(currentSessionIndex>=0)switchToSession(currentSessionIndex);
        routing=false;event->accept();return true;
    }
    return QObject::eventFilter(watched,event);
}
void Nexus::syncMobileAccounts()
{
    for(const auto& session:sessions) {
        if(!session->profile)continue;
        session->profile->syncForExport();
    }
}
void Nexus::ensureAccountStack()
{
    if(accountStack)return;
    MobileInstaller::cleanup();
    accountStack=new QStackedWidget();
    accountStack->setWindowTitle(QApplication::applicationName());
    accountStack->setObjectName(QStringLiteral("mobileAccountStack"));
    MobileLayout::constrainToParent(accountStack);
    accountStack->setPalette(MobilePalette::palette(*style));
    accountStack->setAutoFillBackground(true);
    qApp->installEventFilter(this);
}
#endif

int Nexus::showLogin(const QString& profileName)
{
#ifdef Q_OS_ANDROID
    if (sessionLoginActive)
        return QDialog::Accepted;

    sessionLoginActive = true;

    // 安卓登录和账号共用一个顶层窗口，避免原生全屏模态窗口争抢输入。
    ensureAccountStack();
    LoginScreen loginScreen{settings.getPaths(), *style, settings.getThemeColor(), profileName};
    connectLoginScreen(loginScreen);
    loginScreen.setParent(accountStack);
    loginScreen.setWindowFlags(Qt::Widget);
    loginScreen.setWindowModality(Qt::NonModal);
    MobileLayout::constrainToParent(&loginScreen);
    accountStack->addWidget(&loginScreen);
    accountStack->setCurrentWidget(&loginScreen);
    accountStack->setPalette(MobilePalette::palette(*style));
    QEventLoop loop;
    connect(&loginScreen, &QDialog::finished, &loop, &QEventLoop::quit);
    loginScreen.initAutoLoginState(settings.getAutoLogin() && sessions.empty());
    accountStack->showMaximized();
    loginScreen.show();
    loop.exec();
    accountStack->removeWidget(&loginScreen);

    const int returnval = loginScreen.result();
    sessionLoginActive = false;

    if (returnval == QDialog::Rejected && sessions.empty()) {
        qApp->quit();
    } else if (returnval == QDialog::Rejected && currentSessionIndex >= 0) {
        switchToSession(currentSessionIndex);
    }
    return returnval;
#else
    widget = nullptr;

    auto oldProfile = std::move(profile);
    if (oldProfile != nullptr) {
        oldProfile->save();
    }

    LoginScreen loginScreen{settings.getPaths(), *style, settings.getThemeColor(), profileName};
    connectLoginScreen(loginScreen);
    loginScreen.initAutoLoginState(settings.getAutoLogin());

    // 登录窗口统一负责恢复自己的上次位置。
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

    connect(this, &Nexus::currentProfileChanged, this, &Nexus::bootstrapWithProfile);
    const int returnval = loginScreen.exec();
    if (returnval == QDialog::Rejected) {
        qApp->quit();
    }
    disconnect(this, &Nexus::currentProfileChanged, this, &Nexus::bootstrapWithProfile);

    return returnval;
#endif
}

void Nexus::bootstrapWithProfile(Profile* p)
{
    QElapsedTimer bootstrapTimer;
    bootstrapTimer.start();
    qDebug() << "[StartupTimer] bootstrapWithProfile START";

#ifdef Q_OS_ANDROID
    crashLog("bootstrapWithProfile: entry");
    if (p == nullptr) {
        crashLog("bootstrapWithProfile: p is null, returning");
        return;
    }
    crashLog("bootstrapWithProfile: p is valid");

    const QString name = p->getName();
    crashLog(QString("bootstrapWithProfile: name=%1").arg(name).toUtf8().constData());

    // Check if session already exists
    for (int i = 0; i < sessions.size(); ++i) {
        if (sessions[i]->name == name) {
            delete p;
            switchToSession(i);
            return;
        }
    }

    if (!audioControl) {
        audioControl = std::unique_ptr<IAudioControl>(Audio::makeAudio(settings));
        assert(audioControl != nullptr);
    }
    if (!audioControl || !p->getCore().getAv()) {
        qWarning() << "Android audio backend unavailable";
        delete p;
        emit profileLoadFailed();
        return;
    }
    p->getCore().getAv()->setAudio(*audioControl);

    crashLog("bootstrapWithProfile: creating Widget");
    Settings& accountSettings=pendingSessionSettings ? *pendingSessionSettings : settings;
    auto* w = new Widget(*p, *audioControl, cameraSource, accountSettings, *style, ipc, *this);
    crashLog("bootstrapWithProfile: Widget created");
    w->setObjectName("accountWidget_" + name);
    w->setWindowFlags(Qt::Widget);
    crashLog("bootstrapWithProfile: window flags set");

    profile = std::unique_ptr<Profile>(p);
    widget.reset(w);
    crashLog("bootstrapWithProfile: calling showMainGUI");
    showMainGUI();
    crashLog("bootstrapWithProfile: showMainGUI returned");

    auto session = std::make_unique<AccountSession>();
    session->settings = std::move(pendingSessionSettings);
    session->profile = std::move(profile);
    session->widget = std::move(widget);
    session->name = name;

    crashLog("bootstrapWithProfile: adding widget to accountStack");
    ensureAccountStack();
    MobileLayout::constrainToParent(session->widget.get());
    accountStack->addWidget(session->widget.get());
    sessions.push_back(std::move(session));
    switchToSession(sessions.size() - 1);
    new FirstFrameReveal(sessions.back()->widget.get(), [this] { emit profileLoaded(); }, true);
    accountStack->showMaximized();
    crashLog("bootstrapWithProfile: session added and switched");
#else
    crashLog("bootstrapWithProfile: non-Android entry");
    profile = std::unique_ptr<Profile>(p);

    if (profile != nullptr) {
        crashLog("bootstrapWithProfile: creating audioControl");
        qDebug() << "[StartupTimer] bootstrapWithProfile: creating audioControl, elapsed=" << bootstrapTimer.elapsed() << "ms";
        audioControl = std::unique_ptr<IAudioControl>(Audio::makeAudio(settings));
        assert(audioControl != nullptr);
        profile->getCore().getAv()->setAudio(*audioControl);
        
        crashLog("bootstrapWithProfile: creating Widget");
        qDebug() << "[StartupTimer] bootstrapWithProfile: creating Widget, elapsed=" << bootstrapTimer.elapsed() << "ms";
        widget = std::make_unique<Widget>(*profile, *audioControl, cameraSource, settings, *style, ipc, *this);
        qDebug() << "[StartupTimer] bootstrapWithProfile: Widget created, elapsed=" << bootstrapTimer.elapsed() << "ms";
        crashLog("bootstrapWithProfile: Widget created, calling start");
        
        start();
        qDebug() << "[StartupTimer] bootstrapWithProfile: start() returned, total elapsed=" << bootstrapTimer.elapsed() << "ms";
        crashLog("bootstrapWithProfile: start returned");
    } else {
        crashLog("bootstrapWithProfile: profile is null!");
    }
#endif
}

void Nexus::connectLoginScreen(const LoginScreen& loginScreen)
{
    connect(this, &Nexus::profileLoaded, &loginScreen, &LoginScreen::onProfileLoaded);
    connect(this, &Nexus::profileLoadFailed, &loginScreen, &LoginScreen::onProfileLoadFailed);
    connect(&loginScreen, &LoginScreen::createNewProfile, this, &Nexus::onCreateNewProfile);
    connect(&loginScreen, &LoginScreen::loadProfile, this, &Nexus::onLoadProfile);
    connect(&loginScreen, &LoginScreen::autoLoginChanged, &settings, &Settings::setAutoLogin);
    connect(&loginScreen, &LoginScreen::autoLoginChanged, &settings, &Settings::saveGlobal);
    connect(&settings, &Settings::autoLoginChanged, &loginScreen, &LoginScreen::onAutoLoginChanged);
    connect(&loginScreen, &LoginScreen::failure, this,
            [this](const QString& title, const QString& message) {
                messageBoxManager.showError(title, message);
            });
}

void Nexus::showMainGUI()
{
    QElapsedTimer showTimer;
    showTimer.start();
    qDebug() << "[StartupTimer] showMainGUI START";
    crashLog("showMainGUI: entry");
    if (!profile) { qCritical() << "showMainGUI: profile is NULL!"; crashLog("showMainGUI: profile NULL, returning"); return; }
    if (!widget) { qCritical() << "showMainGUI: widget is NULL!"; crashLog("showMainGUI: widget NULL, returning"); return; }

#ifdef Q_OS_ANDROID
    widget->init();
    widget->setEnabled(false);

    connect(profile.get(), &Profile::selfAvatarChanged, widget.get(), &Widget::onSelfAvatarLoaded);
    connect(profile.get(), &Profile::coreChanged, widget.get(), &Widget::onCoreChanged);
    connect(profile.get(), &Profile::failedToStart, widget.get(), &Widget::onFailedToStartCore,
            Qt::BlockingQueuedConnection);
    connect(profile.get(), &Profile::badProxy, widget.get(), &Widget::onBadProxyCore,
            Qt::BlockingQueuedConnection);
    connect(widget.get(), &Widget::switchAccountRequested, this, &Nexus::switchAccount);
    connect(widget.get(), &Widget::addAccountRequested, this, [this]() { addNewSession(); });

    profile->startCore();

    widget->setEnabled(true);
#else
    crashLog("showMainGUI: non-Android branch");

    qDebug() << "[StartupTimer] showMainGUI: calling widget->init(), elapsed=" << showTimer.elapsed() << "ms";
    widget->init();
    qtoxDiagnosticEvent(QStringLiteral("启动性能"), QStringLiteral("主界面构建完成"),
                        QStringLiteral("耗时=%1毫秒").arg(showTimer.elapsed()));
    crashLog("showMainGUI: widget->init() done");
    qDebug() << "[StartupTimer] showMainGUI: widget->init() DONE, elapsed=" << showTimer.elapsed() << "ms";
    widget->setEnabled(false);

    connect(profile.get(), &Profile::selfAvatarChanged, widget.get(), &Widget::onSelfAvatarLoaded);
    connect(profile.get(), &Profile::coreChanged, widget.get(), &Widget::onCoreChanged);
    connect(profile.get(), &Profile::failedToStart, widget.get(), &Widget::onFailedToStartCore,
            Qt::BlockingQueuedConnection);
    connect(profile.get(), &Profile::badProxy, widget.get(), &Widget::onBadProxyCore,
            Qt::BlockingQueuedConnection);

    crashLog("showMainGUI: calling widget->show()");
    qDebug() << "[StartupTimer] showMainGUI: calling widget->show(), elapsed=" << showTimer.elapsed() << "ms";
#ifndef Q_OS_ANDROID
    new FirstFrameReveal(widget.get(), [this] {
        crashLog("showMainGUI: first frame ready, completing login handoff");
        emit profileLoaded();
        // 让登录窗口先完成关闭和主窗口首帧交接，再启动网络与头像同步。
        QTimer::singleShot(0, this, [this] {
            if (!profile || !widget) return;
            profile->startCore();
            qtoxDiagnosticEvent(QStringLiteral("启动性能"), QStringLiteral("主界面启动完成"),
                                QStringLiteral("首帧交接后启动通信核心"));
        });
    });
#endif
    // 首次可见帧直接使用启用状态，避免先灰显再恢复的整窗闪动。
    widget->setEnabled(true);
    widget->forceShow();
    qDebug() << "[StartupTimer] showMainGUI: widget->show() DONE, elapsed=" << showTimer.elapsed() << "ms";
    crashLog("showMainGUI: calling widget->forceShow()");
    qDebug() << "[StartupTimer] showMainGUI: forceShow DONE, elapsed=" << showTimer.elapsed() << "ms";

    // 【侧栏提速】先启用窗口（可交互、首帧可出），再起 core。好友/头像随 core 信号
    // 到达即填入，不用等 startCore 全程结束才亮窗。之前顺序是 startCore→setEnabled，
    // 透明门把这段全变成不可见等待，体感就是"侧栏慢半拍"。
    widget->setEnabled(true);
    crashLog("showMainGUI: widget enabled, starting core");

    crashLog("showMainGUI: calling profile->startCore()");
    qDebug() << "[StartupTimer] showMainGUI: calling startCore(), elapsed=" << showTimer.elapsed() << "ms";
    crashLog("showMainGUI: core start deferred until first frame");

    crashLog("showMainGUI: widget enabled, scheduling timers");
    qDebug() << "[StartupTimer] showMainGUI: ALL DONE, total elapsed=" << showTimer.elapsed() << "ms";
    
    // 窗口已完成显示与激活，不再定时唤起，避免干扰启动后立即拖动或最小化。
#endif
}

#ifdef Q_OS_ANDROID
void Nexus::addNewSession(const QString& profileName)
{
    showLogin(profileName);
}

void Nexus::switchToSession(int index)
{
    if (index < 0 || index >= sessions.size() || !accountStack) {
        qWarning() << "Nexus::switchToSession: invalid index" << index << "sessions.size()=" << sessions.size();
        return;
    }

    if (currentSessionIndex >= 0 && currentSessionIndex < sessions.size()) {
        sessions[currentSessionIndex]->widget->hide();
    }

    currentSessionIndex = index;
    Widget::setActiveInstance(sessions[index]->widget.get());
    accountStack->setCurrentWidget(sessions[index]->widget.get());
    sessions[index]->widget->show();
    sessions[index]->widget->raise();
}

void Nexus::switchAccount()
{
    if (!accountStack) {
        qWarning() << "Nexus::switchAccount: accountStack is null";
        return;
    }

    // Create a switcher page overlay
    auto* switcherPage = new QWidget();
    switcherPage->setObjectName("accountSwitcher");switcherPage->setProperty("qtoxMobileSurface",true);
    auto* layout = new QVBoxLayout(switcherPage);
    layout->setContentsMargins(24, 24, 24, 24);
    layout->setSpacing(16);

    auto* title = new QLabel(tr("切换账号"));
    title->setAlignment(Qt::AlignCenter);
    title->setStyleSheet("font-size:24px;font-weight:600;padding:20px;background:transparent;");
    layout->addWidget(title);

    for (int i = 0; i < sessions.size(); ++i) {
        auto* btn = new QPushButton(sessions[i]->name);
        btn->setObjectName(QStringLiteral("mobileSessionChoice"));
        connect(btn, &QPushButton::clicked, this, [this, i]() {
            switchToSession(i);
        });
        layout->addWidget(btn);
    }

    auto* addBtn = new QPushButton(tr("+ 添加账号"));
    // 【自定义修改】按钮圆角跟随全局界面风格（不再写死16px）
    addBtn->setObjectName(QStringLiteral("mobilePrimary"));
    connect(addBtn, &QPushButton::clicked, this, [this]() {
        // Remove switcher page
        if (accountStack->count() > sessions.size()) {
            QWidget* sw = accountStack->widget(sessions.size());
            accountStack->removeWidget(sw);
            sw->deleteLater();
        }
        addNewSession();
    });
    layout->addWidget(addBtn);

    auto* cancelBtn = new QPushButton(tr("取消"));
    // 【自定义修改】取消按钮圆角跟随全局界面风格（不再写死12px）
    cancelBtn->setObjectName(QStringLiteral("mobileTextBtn"));
    connect(cancelBtn, &QPushButton::clicked, this, [this]() {
        // Remove switcher page and go back
        if (accountStack->count() > sessions.size()) {
            QWidget* sw = accountStack->widget(sessions.size());
            accountStack->removeWidget(sw);
            sw->deleteLater();
        }
        if (currentSessionIndex >= 0) {
            accountStack->setCurrentWidget(sessions[currentSessionIndex]->widget.get());
        }
    });
    layout->addWidget(cancelBtn);

    layout->addStretch();

    switcherPage->setStyleSheet(MobilePalette::mobileStylesheet(*style));

    // Add as last page in the stack
    int idx = accountStack->addWidget(switcherPage);
    accountStack->setCurrentIndex(idx);
}
#endif

Profile* Nexus::getProfile()
{
#ifdef Q_OS_ANDROID
    if (currentSessionIndex >= 0 && currentSessionIndex < sessions.size()) {
        return sessions[currentSessionIndex]->profile.get();
    }
    return nullptr;
#else
    return profile.get();
#endif
}

void Nexus::onCreateNewProfile(const QString& name, const QString& pass)
{
#ifdef Q_OS_ANDROID
    pendingSessionSettings.reset();
    if(!sessions.empty())pendingSessionSettings=std::make_unique<Settings>(messageBoxManager);
    setProfile(Profile::createProfile(name, pass, pendingSessionSettings ? *pendingSessionSettings : settings, parser, cameraSource, messageBoxManager));
#else
    setProfile(Profile::createProfile(name, pass, settings, parser, cameraSource, messageBoxManager));
#endif
    parser = nullptr;
}

void Nexus::onLoadProfile(const QString& name, const QString& pass, bool recoveryLogin)
{
    QElapsedTimer loadTimer;
    loadTimer.start();
    qDebug() << "[StartupTimer] onLoadProfile START, name=" << name;
    crashLog("onLoadProfile: entry");
#ifdef Q_OS_ANDROID
    for(int index=0;index<static_cast<int>(sessions.size());++index) {
        if(sessions[index]->name==name) { switchToSession(index);emit profileLoaded();return; }
    }
    pendingSessionSettings.reset();
    if(!sessions.empty())pendingSessionSettings=std::make_unique<Settings>(messageBoxManager);
    auto prof = Profile::loadProfile(name, pass, pendingSessionSettings ? *pendingSessionSettings : settings, parser, cameraSource, messageBoxManager);
#else
    auto prof = Profile::loadProfile(name, pass, settings, parser, cameraSource, messageBoxManager);
#endif
    qDebug() << "[StartupTimer] onLoadProfile: loadProfile DONE, elapsed=" << loadTimer.elapsed() << "ms";
    qtoxDiagnosticEvent(QStringLiteral("启动性能"), QStringLiteral("档案加载完成"),
                        QStringLiteral("耗时=%1毫秒").arg(loadTimer.elapsed()));
    crashLog("onLoadProfile: loadProfile returned");
    if (prof && recoveryLogin) {
        // The recovery code already proved possession of the profile secret.
        // Keep this authorization only in the current in-memory profile.
        prof->authorizeRecoveryPasswordChange(pass);
    }
    setProfile(std::move(prof));
    qDebug() << "[StartupTimer] onLoadProfile: setProfile DONE, elapsed=" << loadTimer.elapsed() << "ms";
    crashLog("onLoadProfile: setProfile returned");
    parser = nullptr;
    crashLog("onLoadProfile: done");
}

void Nexus::setProfile(std::unique_ptr<Profile> p)
{
    qDebug() << "[StartupTimer] setProfile START";
    crashLog("setProfile: entry");
    if (p == nullptr) {
        crashLog("setProfile: p is null -> profileLoadFailed");
#ifdef Q_OS_ANDROID
        pendingSessionSettings.reset();
#endif
        emit profileLoadFailed();
        return;
    }
#ifdef Q_OS_ANDROID
    crashLog("setProfile: Android branch");
    pendingProfile = std::move(p);
    crashLog("setProfile: stored pending profile; retain login until first frame");
    crashLog("setProfile: profileLoaded emitted, scheduling timer");
    QTimer::singleShot(0, this, [this]() {
        crashLog("setProfile timer: firing");
        if (pendingProfile) {
            crashLog("setProfile timer: calling bootstrapWithProfile");
            bootstrapWithProfile(pendingProfile.release());
            crashLog("setProfile timer: bootstrapWithProfile returned");
        } else {
            crashLog("setProfile timer: pendingProfile was null");
        }
    });
    crashLog("setProfile: timer scheduled");
#else
    // 登录页保留到主窗口首帧完成，由 FirstFrameReveal 通知关闭。
    emit currentProfileChanged(p.release());
#endif
    crashLog("setProfile: exit");
}

void Nexus::setParser(QCommandLineParser* parser_)
{
    parser = parser_;
}

void Nexus::registerIpcHandlers()
{
#ifdef Q_OS_ANDROID
    if (!sessions.empty() && currentSessionIndex >= 0) {
        sessions[currentSessionIndex]->widget->registerIpcHandlers();
    }
#else
    widget->registerIpcHandlers();
#endif
}

bool Nexus::handleToxSave(const QString& path)
{
#ifdef Q_OS_ANDROID
    assert(!sessions.empty());
    return sessions[0]->widget->handleToxSave(path);
#else
    assert(widget);
    return widget->handleToxSave(path);
#endif
}

#ifdef Q_OS_MAC
void Nexus::retranslateUi() const
{
    viewMenu->menuAction()->setText(tr("视图", "macOS Menu bar"));
    windowMenu->menuAction()->setText(tr("窗口", "macOS Menu bar"));
    minimizeAction->setText(tr("最小化", "macOS Menu bar"));
    frontAction->setText((tr("全部置于最前", "macOS Menu bar")));
}

void Nexus::onWindowStateChanged(Qt::WindowStates state)
{
    minimizeAction->setEnabled(QApplication::activeWindow() != nullptr);

    if (QApplication::activeWindow() != nullptr && sender() == QApplication::activeWindow()) {
        if ((state & Qt::WindowFullScreen) != 0u)
            minimizeAction->setEnabled(false);

        if ((state & Qt::WindowFullScreen) != 0u)
            fullScreenAction->setText(tr("退出全屏"));
        else
            fullScreenAction->setText(tr("进入全屏"));

        updateWindows();
    }

    updateWindowsStates();
}

void Nexus::updateWindows()
{
    updateWindowsArg(nullptr);
}

void Nexus::updateWindowsArg(QWindow* closedWindow)
{
    QWindowList windowList = QApplication::topLevelWindows();
    delete windowActions;
    windowActions = new QActionGroup(this);

    windowMenu->addSeparator();

    QAction* dockLast;
    if (!dockMenu->actions().isEmpty())
        dockLast = dockMenu->actions().first();
    else
        dockLast = nullptr;

    QWindow* activeWindow;

    if (QApplication::activeWindow() != nullptr)
        activeWindow = QApplication::activeWindow()->windowHandle();
    else
        activeWindow = nullptr;

    for (auto* window : windowList) {
        if (closedWindow == window)
            continue;

        QAction* action = windowActions->addAction(window->title());
        action->setCheckable(true);
        action->setChecked(window == activeWindow);
        connect(action, &QAction::triggered, this, [this, window] { onOpenWindow(window); });
        windowMenu->addAction(action);
        dockMenu->insertAction(dockLast, action);
    }

    if (dockLast != nullptr && !dockLast->isSeparator())
        dockMenu->insertSeparator(dockLast);
}

void Nexus::updateWindowsClosed()
{
    updateWindowsArg(static_cast<QWidget*>(sender())->windowHandle());
}

void Nexus::updateWindowsStates() const
{
    bool exists = false;
    QWindowList windowList = QApplication::topLevelWindows();

    for (QWindow* window : windowList) {
        if (!(window->windowState() & Qt::WindowMinimized)) {
            exists = true;
            break;
        }
    }

    frontAction->setEnabled(exists);
}

void Nexus::onOpenWindow(QObject* object)
{
    auto* window = static_cast<QWindow*>(object);

    if ((window->windowState() & QWindow::Minimized) != 0)
        window->showNormal();

    window->raise();
    window->requestActivate();
}

void Nexus::toggleFullScreen()
{
    QWidget* window = QApplication::activeWindow();

    if (window->isFullScreen())
        window->showNormal();
    else
        window->showFullScreen();
}

void Nexus::bringAllToFront()
{
    QWindowList windowList = QApplication::topLevelWindows();
    QWindow* focused = QApplication::focusWindow();

    for (QWindow* window : windowList)
        window->raise();

    focused->raise();
}
#endif

void Nexus::screenshot()
{
    const QString filename = QString::fromUtf8(qgetenv("QTOX_SCREENSHOT"));
    if (filename.isEmpty()) {
        return;
    }

#ifdef Q_OS_ANDROID
    if (sessions.empty() || currentSessionIndex < 0) {
        qWarning() << "No active widget to take screenshot of";
        return;
    }
    QPixmap pixmap(sessions[currentSessionIndex]->widget->size());
    sessions[currentSessionIndex]->widget->render(&pixmap);
#else
    if (widget == nullptr) {
        qWarning() << "No widget to take screenshot of";
        return;
    }
    QPixmap pixmap(widget->size());
    widget->render(&pixmap);
#endif

    QString path = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    if (path.isEmpty()) {
        path = QDir::currentPath();
    }
    path += "/" + filename;
    if (pixmap.save(path)) {
        qDebug() << "Saved screenshot to" << path;
    } else {
        qWarning() << "Failed to save screenshot to" << path;
    }
}
