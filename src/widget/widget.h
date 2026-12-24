/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "genericchatitemwidget.h"
#include "ui_mainwindow.h"

#include "audio/iaudiocontrol.h"
#include "audio/iaudiosink.h"
#include "src/widget/voicerecorder.h"
#include "src/widget/tool/notificationpolicy.h"
#include "src/core/conferenceid.h"
#include "src/core/toxfile.h"
#include "src/core/toxid.h"
#include "src/core/toxpk.h"
#include "src/model/notificationgenerator.h"
#include "src/platform/desktop_notifications/desktopnotify.h"
#include "src/video/videomode.h"

#include <QFileInfo>
#include <QLabel>
#include <QMainWindow>
#include <QPointer>
#include <QSet>
#include <QSystemTrayIcon>
#include <QUrl>
#include <QStackedWidget>
#include <QElapsedTimer>
#include <QBoxLayout>

#include <atomic>
#include <cstdint>
#include <limits>
#include <memory>
#include <thread>

namespace Ui {
class MainWindow;
}

class AddFriendForm;
class ChatManager;
class AlSink;
class Camera;
class ChatForm;
class CircleWidget;
class ContentDialog;
class ContentLayout;
class Core;
class WindowGeometryController;
class FilesForm;
class SharedCabinetForm;
class SharedFileManager;
class Friend;
class FriendChatroom;
class FriendListWidget;
class FriendWidget;
#ifdef Q_OS_ANDROID
class MobileContacts;
#endif
class GenericChatroomWidget;
class Conference;
class ConferenceForm;
class ConferenceRoom;
class ConferenceInvite;
class ConferenceInviteForm;
class ConferenceWidget;
class ConferenceMessageDispatcher;
class DocumentCache;
class FriendMessageDispatcher;
class MaskablePixmapWidget;
class ProfileForm;
class NavRail;
class NavRailController;
class SidebarContainer;
class CountBadge;
class ProfileInfo;
class QActionGroup;
class QMenu;
class QPushButton;
class QSplitter;
class QTimer;
class QGraphicsOpacityEffect;
class RelayNodeDialog;
class GroupInfoPage;
class FriendInfoPage;
class SettingsWidget;
class SystemTrayIcon;
class VideoSurface;
class UpdateCheck;
class UpdateDialog;
class Settings;
class FavoritesDialog;
class IChatLog;
class ChatHistory;
class SmileyPack;
class CameraSource;
class AutoThemeSwitcher;
class Style;
class IMessageBoxManager;
class ContentDialogManager;
class FriendList;
class ConferenceList;
class IPC;
class ToxSave;
class Nexus;
class RemoteControlManager;

class Widget final : public QMainWindow
{
    Q_OBJECT

private:
    enum class DialogType
    {
        AddDialog,
        TransferDialog,
        SettingDialog,
        ProfileDialog,
        ConferenceDialog,
        RelayDialog,
        GroupInfoDialog,
        FriendInfoDialog,
    };

    enum class FilterCriteria
    {
        All = 0,
        Online,
        Offline,
        Friends,
        Conferences
    };

public:
    void playSentMessageSound();
    Widget(Profile& profile_, IAudioControl& audio_, CameraSource& cameraSource, Settings& settings,
           Style& style, IPC& ipc, Nexus& nexus, QWidget* parent = nullptr);
    ~Widget() override;
    void init();
    void setCentralWidget(QWidget* widget, const QString& widgetName);
    QString getUsername();
    Camera* getCamera();
    Profile& getProfile() { return profile; } /* 【自定义修改】供群组头像等场景取 Profile */
    ChatManager* getChatManager(); /* 【自定义修改】供转发等场景取群 Dispatcher */
    Core* getCore() { return core; } /* 【自定义修改】供详情窗口等场景连接好友头像变更 */
    FriendList& getFriendList() { return *friendList; } /* 【自定义修改】供分享 ID 等场景取好友列表 */
    static Widget* getInstance(IAudioControl* audio = nullptr);
    static void setActiveInstance(Widget* widget);
    void syncMobileAccounts();
    void showUpdateDownloadProgress();
    void addFriendDialog(const Friend* frnd, ContentDialog* dialog);
    void addConferenceDialog(const Conference* conference, ContentDialog* dialog);
    bool newFriendMessageAlert(const ToxPk& friendId, const QString& text, bool sound = true,
                               QString filename = QString(), size_t filesize = 0);
    bool newConferenceMessageAlert(const ConferenceId& conferenceId, const ToxPk& authorPk,
                                   const QString& message, bool notify);
    bool getIsWindowMinimized();
    void updateIcons();

    static QString fromDialogType(DialogType type);
    ContentDialog* createContentDialog() const;
    ContentLayout* createContentDialog(DialogType type) const;

    void clearAllReceipts();

    static inline QIcon prepareIcon(QString path, int w = 0, int h = 0);

    bool conferencesVisible() const;

    void resetIcon();
    void registerIpcHandlers();
    static bool toxActivateEventHandler(const QByteArray& data, void* userData);
    bool handleToxSave(const QString& path);

#ifdef Q_OS_ANDROID
    void setMobileNavigationVisible(bool visible);
#endif

public:
    bool startVoiceRecording(QObject* owner = nullptr);
    bool ownsVoiceRecording(const QObject* owner) const { return voiceRecordingOwner.data()==owner; }
    QString stopVoiceRecording();
    bool isRecording() const { return voiceRecorder.isRecording(); }
    IAudioControl& getAudio() { return audio; }
    VoiceRecorder& getVoiceRecorder() { return voiceRecorder; }
    RemoteControlManager* getRemoteControlManager() const { return remoteControlManager.get(); }

public slots:
    void reloadTheme();
    void doReloadTheme();
    void applyMenuPalette(); /* 【修复右键菜单看不见】按主题同步所有 QMenu 调色板 */
    void applySplitterHandlePalette(); /* 【修复侧栏旁窄边】mainSplitter 分隔条跟随聊天区背景 */
    void onShowSettings();
    void onSeparateWindowClicked(bool separate);
    void onSeparateWindowChanged(bool separate, bool clicked);
    void onRelayClicked();
    void setWindowTitle(const QString& title);
    void forceShow();
    void onConnected();
    void onDisconnected();
    void onConnectionTypeChanged(int type);
    void onStatusSet(Status::Status status);
    void onFailedToStartCore();
    void onBadProxyCore();
    void onSelfAvatarLoaded(const QPixmap& pic);
    void setUsername(const QString& username);
    void setStatusMessage(const QString& statusMessage);
    void addFriendFailed(const ToxPk& userId, const QString& errorInfo = QString());
    void onFriendStatusChanged(const ToxPk& friendPk, Status::Status status);
    void onFriendStatusMessageUpdated(const ToxPk& friendPk, const QString& message);
    void onFriendDisplayedNameChanged(const QString& displayed);
    void onFriendAliasChanged(const ToxPk& friendId, const QString& alias);
    void onFriendRequestReceived(const ToxPk& friendPk, const QString& message);
    void onFileReceiveRequested(const ToxFile& file);
    void onConferenceInviteReceived(const ConferenceInvite& inviteInfo);
    void onConferenceInviteAccepted(const ConferenceInvite& inviteInfo);
    void titleChangedByUser(const QString& title);
    void onConferenceSendFailed(uint32_t conferencenumber);
    void onConferenceJoinFailed(uint32_t groupNumber, QString reason);
    void onFriendTypingChanged(uint32_t friendNumber, bool isTyping);
    void nextChat();
    void previousChat();
    void onFriendDialogShown(const Friend* f);
    void onConferenceDialogShown(Conference* c);
    void toggleFullScreen();
    void refreshPeerListsLocal(const QString& username);
    void onUpdateAvailable(QString latestVersion, QUrl link);
    void onUpdateDownloadStarted();
    void onUpdateDownloadFinished();
    void onCoreChanged(Core& core);
    void onCoreRecovered();
#ifdef Q_OS_ANDROID
    void showMobilePage(int index);
    void onMobileBackClicked();
#endif

signals:
    void friendRequestAccepted(const ToxPk& friendPk);
    void friendRequested(const ToxId& friendAddress, const QString& message);
    void statusSet(Status::Status status);
    void statusSelected(Status::Status status);
    void usernameChanged(const QString& username);
    void changeConferenceTitle(uint32_t conferencenumber, const QString& title);
    void statusMessageChanged(const QString& statusMessage);
    void resized();
    void windowStateChanged(Qt::WindowStates states);
#ifdef Q_OS_ANDROID
    void switchAccountRequested();
    void addAccountRequested();
#endif

private slots:
    void onAddClicked();
    void onConferenceClicked();
    void onTransferClicked();
    void onCabinetClicked();
    void onRelayBackRequested();
    void showGroupInfoPage(Conference* conference);
    void onGroupInfoPageBackRequested();
    void showFriendInfoPage(Friend* friendInfo);
    void onFriendInfoPageBackRequested();
    void applyBubbleColorOverride();
    void showProfile();
    void openNewDialog(GenericChatroomWidget* widget);
    void onChatroomWidgetClicked(GenericChatroomWidget* widget);
    void onNotificationClicked(QObject* target);  // 【点击通知打开聊天】
    void onStatusMessageChanged(const QString& newStatusMessage);
    void removeFriend(const ToxPk& friendId);
    void copyFriendIdToClipboard(const ToxPk& friendId);
    void removeConference(const ConferenceId& conferenceId);
    void setStatusOnline();
    void setStatusAway();
    void setStatusBusy();
    void onIconClick(QSystemTrayIcon::ActivationReason reason);
    void onUserAwayCheck();
    void onEventIconTick();
    void checkCoreHealth();
    void onTryCreateTrayIcon();
    void onSetShowSystemTray(bool newValue);
    void onSplitterMoved(int pos, int index);
    // 【自定义】侧栏底部工具栏自动隐藏：光标靠近底边平滑滑出，离开后平滑滑回
    void friendListContextMenu(const QPoint& pos);
    void openFavoritesDialog();
    void openChatFromFavorite(const QString& chatKey, bool isConference);
    void friendRequestsUpdate();
    void conferenceInvitesUpdate();
    void conferenceInvitesClear();
    void onDialogShown(GenericChatroomWidget* widget);
    void outgoingNotification();
    void onCallStart(uint32_t friendId);
    void onCallEnd(uint32_t friendId);
    void incomingNotification(uint32_t friendNum);
    void onRejectCall(uint32_t friendId);
    void onStopNotification();
    void dispatchFile(ToxFile file);
    void dispatchFileWithBool(ToxFile file, bool pausedOrBroken);
    void dispatchFileSendFailed(uint32_t friendId, const QString& fileName);
    void dispatchConferenceFile(ToxFile file);
    void onConferenceFileReceiveRequested(const ToxFile& file);
    void connectCircleWidget(CircleWidget& circleWidget) const;
    void connectFriendWidget(FriendWidget& friendWidget) const;
    void searchCircle(CircleWidget& circleWidget);
    void updateFriendActivity(const Friend& frnd);
    void registerContentDialog(ContentDialog& contentDialog) const;

    void onFriendModelAdded(Friend* newFriend, std::shared_ptr<FriendChatroom> chatroom,
                            std::shared_ptr<FriendMessageDispatcher> dispatcher,
                            std::shared_ptr<ChatHistory> chatHistory);
    void onConferenceModelAdded(Conference* newConference, std::shared_ptr<ConferenceRoom> chatroom,
                                std::shared_ptr<ConferenceMessageDispatcher> dispatcher,
                                std::shared_ptr<IChatLog> chatHistory);
    void onConferenceNeedsName(const ConferenceId& conferenceId);

private:
    bool eventFilter(QObject* obj, QEvent* event) final;
    bool event(QEvent* e) final;
    void closeEvent(QCloseEvent* event) final;
#ifdef Q_OS_ANDROID
    void keyPressEvent(QKeyEvent* event) override;
#endif
    void changeEvent(QEvent* event) final;
    void scheduleMinimizeToTray();
    void resizeEvent(QResizeEvent* event) final;
    void moveEvent(QMoveEvent* event) final;
    void showEvent(QShowEvent* event) final;
    bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) final;

    bool newMessageAlert(QWidget* currentWindow, bool isActive, bool sound = true, bool notify = true);
    void hideMainForms(GenericChatroomWidget* chatroomWidget, bool retainContent = false);
    // 公用托盘收起与主动退出入口：避免最小化与关闭按钮逻辑重复分叉。
    bool hideToTrayIfAvailable(bool persistBeforeHide = false);
    void requestQuit();
    void addFriendDialogImpl(const Friend* frnd, ContentDialog* dialog, bool selectChat);
    void trackPendingGroupJoin(uint32_t group, const ConferenceInvite& invite,
                               bool passwordPrompted = false);
    void showHomePage();

    /**
     * @brief 统一设置主窗口最小宽度。
     *
     * 档案页是主窗口里最宽的一页：六个操作按钮单行横排、不换行、保持原始尺寸，
     * 它们的自然宽度加起来超过侧栏之外的可用宽度，窗口一旦缩到那个尺寸以下，
     * 档案页右侧就被盖住。与其在档案页内部换行或压缩（那会把按钮压小、版面变形），
     * 不如让档案页报出所需宽度，再据此抬高窗口最小宽度，用户就缩不到盖住内容的尺寸。
     *
     * 之前这个下限散落在三处分别 setMinimumWidth：init() 里按档案页算、onShowSettings()
     * 里写死 775、隐藏内容页时又改成工具栏图标宽度。后写的会覆盖先写的，导致档案页
     * 的下限在切页后失效、右侧仍然被盖住。现在全部收敛到这个函数，由它统一取
     * max(基础下限, 侧栏 + 分隔条 + 当前内容页所需宽度) 后落地。
     */
    void updateMainWindowMinimumWidth();
    void setRequiredContentWidth(int width);
    void removeFriend(Friend* f, bool fake = false);
    void removeConference(Conference* c, bool fake = false);
    void saveWindowGeometry();
    void saveWindowGeometryDebounced(); /* 【自定义】防抖保存：500ms 内无新 resize/move 才真正落盘 */
    void saveSplitterGeometry();
    void cycleChats(bool forward);
    void searchChats();
    void changeDisplayMode();
    void updateFilterText();
    /** @brief 刷新侧栏"群组"标签上的未读角标 */
    bool isChatroomVisible(const GenericChatroomWidget* chatroom) const;
    void updateGroupTabBadge();
    /** @brief 按"群组"按钮当前尺寸重定位角标 */
    void positionGroupTabBadge();
    /** @brief 刷新侧栏"好友"标签上的未读角标（有未读消息的好友数） */
    void updateFriendTabBadge();
    /** @brief 按"好友"按钮当前尺寸重定位角标 */
    void positionFriendTabBadge();
    void retranslateUi();
    void initSidebar();
    void focusChatInput();
    void openDialog(GenericChatroomWidget* widget, bool newWindow);
    /* 【自定义】懒加载：为好友创建并缓存 ChatForm（含全套连接/头像/活跃时间）。已有则直接返回 */
    ChatForm* ensureFriendForm(const ToxPk& friendPk);
    /* 【自定义】懒加载兜底：来电时若该好友聊天窗口未创建，强制现建再转发 */
    void onRouteAvInvite(uint32_t friendId, bool video);
    void playNotificationSound(IAudioSink::Sound sound, bool loop = false, int soundEvent = -1);
    /* 【自定义】播放自定义通知音（qrc 预设 PCM 或本地音频文件），失败返回 false 供调用方回退默认音 */
    void cleanupNotificationSound();
    void registerGlobalHotkey();   /* 【自定义】注册全局热键 Ctrl+Alt+Q */
    void unregisterGlobalHotkey(); /* 【自定义】注销全局热键 */
    void runAutoCleanup();         /* 【自定义】自动清理：删除 N 天前的消息/文件 */
    void applyScreenshotProtection(); /* 【自定义】截屏保护：主窗口从截图/录屏中排除 */
    void acceptFileTransfer(const ToxFile& file, const QString& path);
    void formatWindowTitle(const QString& content);

    /* 【自定义】托盘未读头像闪动：
     * 有新未读消息时把系统托盘图标换成"最新一条未读消息的发送者"头像并定时闪动，
     * 全部未读清零（或窗口被激活）后恢复默认图标并停止闪动。
     * 闪动节拍由公用驱动 AvatarFlashDriver 统一提供（与列表头像闪动共用一份实现）。 */
    void updateTrayForUnread();             // 重新评估未读状态，决定开始/停止闪动
    void startTrayFlash();                  // 开始（或续跑）头像闪动
    void stopTrayFlash();                   // 停止闪动并恢复默认图标
    void refreshTrayIcon();                 // 按当前相位把图标写入系统托盘
    void applyTrayAvatar(const ToxPk& pk, const QString& displayName); // 加载发送者头像
    /* 【自定义】未读发送者入队/置顶：队首恒为最新一条未读消息的发送者 */
    void pushTrayUnreadSender(const ToxPk& pk, bool conference, const ConferenceId& confId);
    /* 【自定义】某会话未读清零时把它从闪动队列移除 */
    void removeTrayUnreadSender(const ToxPk& pk, bool conference, const ConferenceId& confId);

#ifdef Q_OS_ANDROID
    void setupMobileUI();
    void refreshMobileContacts();
    void showMobileForm(const QString& title,const std::function<void()>& display);
    void scheduleMobileContactsRefresh();
    void refreshMobileChrome();
    void moveMobileContent(int page);
    void setupMobileBottomNav();
    void setupMobileTopBar();
    void showMobileChatFullscreen();
    void hideMobileChatFullscreen();
    void updateMobileTopBar(const QString& title);
    void handleMobileNavClick(int index);
#endif

private:
    Profile& profile;
    std::unique_ptr<QSystemTrayIcon> icon;
    QMenu* trayMenu;
    QAction* statusOnline;
    QAction* statusAway;
    QAction* statusBusy;
    QAction* actionLogout;
    QAction* actionQuit;
    QAction* actionShow;

    QMenu* filterMenu;

    QActionGroup* filterGroup;
    QAction* filterAllAction;
    QAction* filterFriendsAction;
    QAction* filterGroupsAction;

    QActionGroup* filterStatusGroup;
    QAction* filterStatusAllAction;
    QAction* filterStatusOnlineAction;
    QAction* filterStatusOfflineAction;

    QActionGroup* filterDisplayGroup;
    QAction* filterDisplayName;
    QAction* filterDisplayActivity;

    Ui::MainWindow* ui;
    QSplitter* centralLayout;
    QPoint dragPosition;
    /* 【自定义】窗口几何记忆：缓存最近一次写入的几何/状态，保存时去重，避免拖动过程中重复落盘 */
    QByteArray lastSavedGeometry_;
    QByteArray lastSavedState_;
    /* 【组件化】主窗口几何的唯一所有者。
     *
     * 此前"把窗口摆到某个位置"有五套并行实现，几何副本有五份，状态开关有五个，
     * 彼此关系从未定义，导致缩放互相回弹、恢复闪烁。现全部收口到此组件：
     *   - 唯一真值 userGeometry_
     *   - 恢复入口 restoreAndActivate()
     *   - 隐藏/最小化状态冻结正常摆放，恢复前准备，收尾不再落位
     *   - 原生坐标只由几何组件读写，不与 Qt 坐标混用
     *
     * 规矩：Widget 不得直接对主窗口 setGeometry/resize，一律走本组件。 */
    WindowGeometryController* geomController_ = nullptr;
    ContentLayout* contentLayout;
    AddFriendForm* addFriendForm;
    ConferenceInviteForm* conferenceInviteForm;
    QPointer<QWidget> homePage;
    bool homeReloadConnected = false;

    ProfileInfo* profileInfo;
    ProfileForm* profileForm;

    /**
     * @brief 当前内容页完整显示所需要的宽度，0 表示没有额外要求。
     *
     * 由各内容页在显示时通过 setRequiredContentWidth() 报上来，供
     * updateMainWindowMinimumWidth() 换算成主窗口最小宽度。离开档案页时置回 0。
     */
    int requiredContentWidth = 0;

    QPointer<SettingsWidget> settingsWidget;
    QPointer<FavoritesDialog> favoritesDialog;
    RelayNodeDialog* relayNodeForm = nullptr;
    QPointer<GroupInfoPage> groupInfoPage;
    ConferenceId m_groupInfoConferenceId;
    QPointer<FriendInfoPage> friendInfoPage;
    ToxPk m_friendInfoPk;
    std::unique_ptr<UpdateCheck> updateCheck;
    std::unique_ptr<UpdateDialog> updateDialog;
    bool skipUpdateDialog = false; // 当前版本不再重复提醒
    QString lastNotifiedUpdateVersion;
    FilesForm* filesForm;
    SharedCabinetForm* sharedCabinetForm = nullptr;
    static Widget* instance;
    GenericChatroomWidget* activeChatroomWidget;
    FriendListWidget* chatListWidget;
    MaskablePixmapWidget* profilePicture;
    bool notify(QObject* receiver, QEvent* event);
    bool autoAwayActive = false;
    bool hotkeyRegistered = false; /* 【自定义】全局热键是否已注册 */
    QTimer* timer;
    QTimer* autoCleanupTimer = nullptr; /* 【自定义】自动清理定时器（每天一次） */
    QTimer* saveGeometryTimer_ = nullptr; /* 【自定义】窗口几何防抖：resize/move 后延迟 500ms 再落盘 */
    NotificationPolicy::MessageIconState messageIconState_;
    QPushButton* friendRequestsButton = nullptr;
    QPushButton* conferenceInvitesButton = nullptr;
    unsigned int unreadConferenceInvites = 0;
    QSet<QByteArray> unreadConferenceInviteKeys;
    int icon_size;

    /* 【自定义】托盘未读头像闪动相关状态（节拍由公用驱动 AvatarFlashDriver 提供） */
    bool trayFlashing_ = false;          // 是否正在闪动（订阅驱动中）
    bool trayFlashShowAvatar_ = false;   // 当前相位：true=显示头像，false=默认图标
    QIcon trayBaseIcon_;                 // 缓存的默认托盘图标（闪动结束/平时恢复用）
    QPixmap trayAvatarPixmap_;           // 已裁圆/缩放的托盘头像（缓存，避免每帧重算）
    bool trayAvatarValid_ = false;       // 当前头像缓存是否有效
    bool explicitQuit_ = false;          // 主动退出标记（托盘退出菜单或系统会话关闭时置为 true）
    bool minimizeToTrayQueued_ = false;

    /* 【自定义】未读发送者队列：队首 = 最新一条未读消息的发送者。
     * 单聊存好友本人，群聊存"最新发言人"（而非群本身）。用于实现"最新优先、
     * 清除最新后自动退到次新、全部清零后恢复默认"。 */
    struct TrayUnreadSender
    {
        ToxPk pk;            // 头像发送者（单聊=好友；群聊=发言成员）
        bool conference;     // 是否来自群聊
        ConferenceId confId; // 群聊标识（conference=true 时有效）
    };
    QList<TrayUnreadSender> trayUnreadSenders_;

    IAudioControl& audio;
    std::unique_ptr<IAudioSink> audioNotification;
    std::unique_ptr<IAudioSink> callNotification;
    bool incomingCallRinging = false;
    QPointer<QObject> voiceRecordingOwner;
    VoiceRecorder voiceRecorder;
    Settings& settings;

    QMap<ToxPk, FriendWidget*> friendWidgets;
    QMap<ToxPk, QMetaObject::Connection> friendAlertConnections;
    QMap<ToxPk, QSharedPointer<ChatForm>> chatForms;
    QTimer* coreWatchdog = nullptr;

    struct LazyFriendData
    {
        Friend* newFriend = nullptr;
        std::shared_ptr<FriendChatroom> chatroom;
        std::shared_ptr<FriendMessageDispatcher> dispatcher;
        std::shared_ptr<ChatHistory> chatHistory;
    };
    // 【自定义】懒加载：启动时仅保存好友元数据，首次打开聊天窗口时才创建 ChatForm
    QMap<ToxPk, LazyFriendData> lazyFriendData;
    /* 【自定义】空闲预构建：启动后在事件循环空闲时逐个预构建好友 ChatForm，
     * 避免首次点击时4642ms级阻塞 */
    void finishStartupLayout();
    void onRemoteControlPromptRequested(uint32_t friendId, uint32_t requestId, bool viewOnly);
    void onRemoteControlledStateChanged(uint32_t friendId, bool active);
    QElapsedTimer friendAddTimer;
    int friendAddCount = 0;
    bool friendAddLogStarted = false;
    /* 好友批量加入完成后，延迟一拍输出启动总耗时（重启式判完成） */
    QTimer* friendAddDoneTimer = nullptr;

    /* 【调试】GUI 事件循环卡顿探针：每 1s 心跳一次，若两次心跳间隔 >1.2s
     * 说明 GUI 线程（主线程）曾被阻塞，日志时间戳可反查阻塞点；
     * 后台看门狗线程在心跳停滞 >=4s 时自动抓主线程调用栈写入日志。 */
    QTimer* guiLagProbe = nullptr;
    QElapsedTimer guiLagProbeTimer;
    std::atomic<bool> guiWatchdogStop_{false};
    std::atomic<qint64> guiLastHeartbeatMs_{0};
    std::thread guiWatchdogThread_;

    QMap<ConferenceId, ConferenceWidget*> conferenceWidgets;
    QMap<ConferenceId, QMetaObject::Connection> conferenceAlertConnections;
    QMap<ConferenceId, QSharedPointer<ConferenceForm>> conferenceForms;

    /// 【修复·群邀请】正在等待协议层确认的入群尝试，按本次协议群编号索引。
    /// 入群是异步的：点"同意"只是提交请求，真正结果由 onGroupSelfJoin /
    /// onGroupJoinFail 异步通知，必须先挂上号才能把失败结果配对回具体是哪次邀请。
    /// 上面这些尝试各自对应的邀请原文，重试（补密码）时要用
    QHash<uint32_t, ConferenceInvite> pendingGroupJoinInvites;
    /// 已弹过密码框的入群请求，避免密码输错时无限追问
    QSet<uint32_t> passwordPromptedForInvites;

    CountBadge* groupTabBadge = nullptr;
    CountBadge* friendTabBadge = nullptr;
    Core* core = nullptr;

    std::unique_ptr<ChatManager> chatManager;
    std::unique_ptr<NotificationGenerator> notificationGenerator;
    std::unique_ptr<DesktopNotify> notifier;

#ifdef Q_OS_MAC
    QAction* fileMenu;
    QAction* editMenu;
    QAction* contactMenu;
    QMenu* changeStatusMenu;
    QAction* editProfileAction;
    QAction* logoutAction;
    QAction* addContactAction;
    QAction* nextConversationAction;
    QAction* previousConversationAction;
#endif
    std::unique_ptr<SmileyPack> smileyPack;
    std::unique_ptr<DocumentCache> documentCache;
    CameraSource& cameraSource;
    Style& style;
    IMessageBoxManager* messageBoxManager = nullptr;
    std::unique_ptr<FriendList> friendList;
    std::unique_ptr<ConferenceList> conferenceList;
    std::unique_ptr<ContentDialogManager> contentDialogManager;
    IPC& ipc;
    std::unique_ptr<ToxSave> toxSave;
    NavRail* navRail_ = nullptr;
    NavRailController* navRailCtrl_ = nullptr;
    SidebarContainer* sidebar_ = nullptr;
    /* 【性能优化】上次已设置的应用级 QSS：只含与主题无关的几何信息（圆角/内边距/字号），
     * 颜色全部由 QPalette 提供。换色时该字符串不变 → 不再重复 qApp->setStyleSheet，
     * 避免全应用控件重刷（实测那一步占了换色耗时的九成）。 */
    QString lastAppQss_;
    std::unique_ptr<AutoThemeSwitcher> autoThemeSwitcher; /* 【自定义】深色/浅色主题自动切换 */
    std::unique_ptr<RemoteControlManager> remoteControlManager;
    std::unique_ptr<SharedFileManager> sharedFileManager;
    QSet<uint32_t> activeRemoteCallFriends;
    bool autoSwitchedScreenForRemote = false;
    QString savedCameraBeforeRemote;
    VideoMode savedModeBeforeRemote;
    QFrame* floatingRemoteStopBanner = nullptr;
    QLabel* floatingRemoteStopLabel = nullptr;
    QPushButton* floatingRemoteStopBtn = nullptr;
    uint32_t activeControlledFriendId = std::numeric_limits<uint32_t>::max();
    Nexus& nexus;

#ifdef Q_OS_ANDROID
    MobileContacts* mobileContacts=nullptr;
    MobileContacts* mobileFriends=nullptr;
    QTimer* mobileContactsTimer=nullptr;
    // Mobile UI components
    QStackedWidget* mobilePageStack = nullptr;
    QWidget* bottomNav = nullptr;
    QPushButton* navChats = nullptr;
    QPushButton* navFriends = nullptr;
    QPushButton* navSettings = nullptr;
    QPushButton* navProfile = nullptr;
    QWidget* topBar = nullptr;
    QPushButton* topBackBtn = nullptr;
    QPushButton* topAvatarBtn = nullptr;
    QPushButton* topStatusBtn = nullptr;
    QPushButton* topSearchBtn = nullptr;
    QLineEdit* mobileHeaderSearch = nullptr;
    QPushButton* topAddBtn = nullptr;
    QPushButton* topSwitchAccountBtn = nullptr;
    QLabel* topTitle = nullptr;
    QWidget* contentContainer = nullptr;
    QWidget* friendListContainer = nullptr;
    bool inChatFullscreen = false;
    static const int PAGE_CHATS = 0;
    static const int PAGE_FRIENDS = 1;
    static const int PAGE_SETTINGS = 2;
    static const int PAGE_PROFILE = 3;
    static const int PAGE_CHAT = 4;
#endif
};
