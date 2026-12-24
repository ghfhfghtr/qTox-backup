/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2013 by Maxim Biro <nurupo.contributions@gmail.com>
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "audio/iaudiosettings.h"
#include "src/audio/voicechanger/voicechanger.h"
#include "src/widget/style.h"
#include "src/core/icoresettings.h"
#include "src/core/conferenceid.h"
#include "src/core/toxencrypt.h"
#include "src/core/toxpk.h"
#include "src/persistence/iconferencesettings.h"
#include "src/persistence/ifriendsettings.h"
#include "src/persistence/inotificationsettings.h"
#include "src/persistence/ismileysettings.h"
#include "src/persistence/paths.h"
#include "src/video/ivideosettings.h"

#include <QDateTime>
#include <QFlags>
#include <QFont>
#include <QHash>
#include <QMap>
#include <QMutex>
#include <QNetworkProxy>
#include <QObject>
#include <QPixmap>
#include <QVector>

#include <utility>

class Profile;
class QCommandLineParser;
class IMessageBoxManager;
class QTimer;

namespace Db {
enum class syncType;
}

class Settings : public QObject,
                 public ICoreSettings,
                 public IFriendSettings,
                 public IConferenceSettings,
                 public IAudioSettings,
                 public IVideoSettings,
                 public INotificationSettings,
                 public ISmileySettings
{
    Q_OBJECT

    Q_ENUMS(StyleType)
    Q_ENUMS(ChatDisplayStyle)
    Q_ENUMS(ChatLayoutStyle)

    // general
    Q_PROPERTY(bool compactLayout READ getCompactLayout WRITE setCompactLayout NOTIFY compactLayoutChanged FINAL)
    Q_PROPERTY(bool autorun READ getAutorun WRITE setAutorun NOTIFY autorunChanged FINAL)

    // GUI
    Q_PROPERTY(bool separateWindow READ getSeparateWindow WRITE setSeparateWindow NOTIFY
                   separateWindowChanged FINAL)
    Q_PROPERTY(QString smileyPack READ getSmileyPack WRITE setSmileyPack NOTIFY smileyPackChanged FINAL)
    Q_PROPERTY(int emojiFontPointSize READ getEmojiFontPointSize WRITE setEmojiFontPointSize NOTIFY
                   emojiFontPointSizeChanged FINAL)
    // 【自定义】全局界面大小档位（-1=自动，0~9=手动）
    Q_PROPERTY(int uiScale READ getUiScale WRITE setUiScale NOTIFY uiScaleChanged FINAL)
    Q_PROPERTY(int chatMessageFontSize READ getChatMessageFontSize WRITE setChatMessageFontSize
                   NOTIFY chatMessageFontSizeChanged FINAL)
    Q_PROPERTY(QByteArray windowGeometry READ getWindowGeometry WRITE setWindowGeometry NOTIFY
                   windowGeometryChanged FINAL)
    Q_PROPERTY(QByteArray windowState READ getWindowState WRITE setWindowState NOTIFY windowStateChanged FINAL)
    Q_PROPERTY(QByteArray splitterState READ getSplitterState WRITE setSplitterState NOTIFY
                   splitterStateChanged FINAL)
    Q_PROPERTY(QByteArray dialogGeometry READ getDialogGeometry WRITE setDialogGeometry NOTIFY
                   dialogGeometryChanged FINAL)
    Q_PROPERTY(QByteArray dialogSplitterState READ getDialogSplitterState WRITE
                   setDialogSplitterState NOTIFY dialogSplitterStateChanged FINAL)
    Q_PROPERTY(QByteArray dialogSettingsGeometry READ getDialogSettingsGeometry WRITE
                   setDialogSettingsGeometry NOTIFY dialogSettingsGeometryChanged FINAL)
    Q_PROPERTY(QString style READ getStyle WRITE setStyle NOTIFY styleChanged FINAL)
    Q_PROPERTY(bool showSystemTray READ getShowSystemTray WRITE setShowSystemTray NOTIFY
                   showSystemTrayChanged FINAL)
    Q_PROPERTY(bool lightTrayIcon READ getLightTrayIcon WRITE setLightTrayIcon NOTIFY
                   lightTrayIconChanged FINAL)
    Q_PROPERTY(bool showIdenticons READ getShowIdenticons WRITE setShowIdenticons NOTIFY
                   showIdenticonsChanged FINAL)
    // 整个侧栏的折叠状态，使用独立的新键，旧账号默认展开。
    Q_PROPERTY(bool sidebarCollapsed READ getSidebarCollapsed WRITE
                   setSidebarCollapsed NOTIFY sidebarCollapsedChanged FINAL)

    // ChatView
    Q_PROPERTY(bool conferencePosition READ getConferencePosition WRITE setConferencePosition NOTIFY
                   conferencePositionChanged FINAL)
    Q_PROPERTY(StyleType stylePreference READ getStylePreference WRITE setStylePreference NOTIFY
                   stylePreferenceChanged FINAL)
    Q_PROPERTY(ChatDisplayStyle chatDisplayStyle READ getChatDisplayStyle WRITE setChatDisplayStyle
                   NOTIFY chatDisplayStyleChanged FINAL)
    Q_PROPERTY(ChatLayoutStyle chatLayoutStyle READ getChatLayoutStyle WRITE setChatLayoutStyle
                   NOTIFY chatLayoutStyleChanged FINAL)
    Q_PROPERTY(QString timestampFormat READ getTimestampFormat WRITE setTimestampFormat NOTIFY
                   timestampFormatChanged FINAL)
    Q_PROPERTY(QString dateFormat READ getDateFormat WRITE setDateFormat NOTIFY dateFormatChanged FINAL)
    Q_PROPERTY(bool statusChangeNotificationEnabled READ getStatusChangeNotificationEnabled WRITE
                   setStatusChangeNotificationEnabled NOTIFY statusChangeNotificationEnabledChanged FINAL)
    Q_PROPERTY(bool spellCheckingEnabled READ getSpellCheckingEnabled WRITE setSpellCheckingEnabled
                   NOTIFY spellCheckingEnabledChanged FINAL)

    // Privacy
    Q_PROPERTY(bool typingNotification READ getTypingNotification WRITE setTypingNotification NOTIFY
                   typingNotificationChanged FINAL)
    Q_PROPERTY(QStringList blockList READ getBlockList WRITE setBlockList NOTIFY blockListChanged FINAL)

    // Audio
    Q_PROPERTY(QString inDev READ getInDev WRITE setInDev NOTIFY inDevChanged FINAL)
    Q_PROPERTY(bool audioInDevEnabled READ getAudioInDevEnabled WRITE setAudioInDevEnabled NOTIFY
                   audioInDevEnabledChanged FINAL)
    Q_PROPERTY(qreal audioInGainDecibel READ getAudioInGainDecibel WRITE setAudioInGainDecibel
                   NOTIFY audioInGainDecibelChanged FINAL)
    Q_PROPERTY(qreal audioThreshold READ getAudioThreshold WRITE setAudioThreshold NOTIFY
                   audioThresholdChanged FINAL)
    Q_PROPERTY(QString outDev READ getOutDev WRITE setOutDev NOTIFY outDevChanged FINAL)
    Q_PROPERTY(bool audioOutDevEnabled READ getAudioOutDevEnabled WRITE setAudioOutDevEnabled NOTIFY
                   audioOutDevEnabledChanged FINAL)
    Q_PROPERTY(int outVolume READ getOutVolume WRITE setOutVolume NOTIFY outVolumeChanged FINAL)
    Q_PROPERTY(int audioBitrate READ getAudioBitrate WRITE setAudioBitrate NOTIFY audioBitrateChanged FINAL)

    // Video
    Q_PROPERTY(QString videoDev READ getVideoDev WRITE setVideoDev NOTIFY videoDevChanged FINAL)
    Q_PROPERTY(QRect camVideoRes READ getCamVideoRes WRITE setCamVideoRes NOTIFY camVideoResChanged FINAL)
    Q_PROPERTY(QRect screenRegion READ getScreenRegion WRITE setScreenRegion NOTIFY screenRegionChanged FINAL)
    Q_PROPERTY(bool screenGrabbed READ getScreenGrabbed WRITE setScreenGrabbed NOTIFY screenGrabbedChanged FINAL)
    Q_PROPERTY(float camVideoFPS READ getCamVideoFPS WRITE setCamVideoFPS NOTIFY camVideoFPSChanged FINAL)

public:
    enum class StyleType
    {
        NONE = 0,
        WITH_CHARS = 1,
        WITHOUT_CHARS = 2
    };

    enum class ChatDisplayStyle
    {
        SenderName = 0,
        SenderAvatar = 1
    };

    enum class ChatLayoutStyle
    {
        Simple = 0,
        Bubble = 1
    };

    // 发送前图片压缩档位
    enum class ImageCompressionLevel
    {
        NoCompression = 0,  // 不压缩，原图发送
        High = 1,           // 高质量（JPEG 质量 90）
        Balanced = 2,       // 标准（JPEG 质量 70）
        Low = 3,            // 低质量（JPEG 质量 40）
    };

    enum class FriendListSortingMode
    {
        Name,
        Activity,
    };

public:
    explicit Settings(IMessageBoxManager& messageBoxManager,
                      Paths::Portable mode = Paths::Portable::Auto);
    ~Settings() override;
    Settings(Settings& settings) = delete;
    Settings& operator=(const Settings&) = delete;

    void setSaveTimerInterval(int ms);

    Paths& getPaths();
    const Paths& getPaths() const;
    void createSettingsDir();
    static void createPersonal(const Paths& paths, const QString& basename);

    VoiceChange::Options getVoiceChangerOptions() const;
    void setVoiceChangerOptions(VoiceChange::Options options);
    void savePersonal();

    void loadGlobal();
    void loadPersonal(const Profile& profile, bool newProfile);

    void resetToDefault();

    struct Request
    {
        QString address;
        QString message;
        bool read;
    };

public slots:
    void saveGlobal();
    void sync();
    void setAutoLogin(bool state);
    void updateProfileData(Profile& profile, const QCommandLineParser* parser, bool newProfile);

signals:
    void sharedCabinetChanged();
    // General
    void autorunChanged(bool enabled);
    void autoSaveEnabledChanged(bool enabled);
    void minimizeToTrayChanged(bool enabled);
    void lightTrayIconChanged(bool enabled);
    void notifyChanged(bool enabled);
    void unreadFriendsOnTopChanged(bool enabled);
    void incomingCallSoundChanged(bool enabled);
    void desktopNotifyChanged(bool enabled);
    void notifySystemBackendChanged(bool enabled);
    void showWindowChanged(bool enabled);
    void makeToxPortableChanged(bool enabled);
    void busySoundChanged(bool enabled);
    void notifySoundChanged(bool enabled);
    void notifyHideChanged(bool enabled);
    void conferenceAlwaysNotifyChanged(bool enabled);
    void translationChanged(const QString& translation);
    void currentProfileIdChanged(quint32 id);
    void enableLoggingChanged(bool enabled);
    void autoAwayTimeChanged(int minutes);
    void globalAutoAcceptDirChanged(const QString& path);
    void autoAcceptMaxSizeChanged(size_t size);
    void checkUpdatesChanged(bool enabled);
    void widgetDataChanged(const QString& key);

    // GUI
    void autoLoginChanged(bool enabled);
    void contactCategoryTabsHiddenChanged(bool hidden);
    void separateWindowChanged(bool enabled);
    void showSystemTrayChanged(bool enabled);
    void windowGeometryChanged(const QByteArray& rect);
    void windowStateChanged(const QByteArray& state);
    void splitterStateChanged(const QByteArray& state);
    void dialogGeometryChanged(const QByteArray& rect);
    void dialogSplitterStateChanged(const QByteArray& state);
    void dialogSettingsGeometryChanged(const QByteArray& rect);
    void styleChanged(const QString& style);
    void themeColorChanged(int color);
    void globalHotkeyEnabledChanged(bool enabled);
    void ctrlEnterToSendChanged(bool enabled);
    void chatBackgroundChanged(const QString& path);
    void autoThemeSettingsChanged();
    void compactLayoutChanged(bool enabled);
    void sortingModeChanged(FriendListSortingMode mode);
    void showIdenticonsChanged(bool enabled);
    void nameColorsChanged(bool enabled);
    void imageCompressionChanged(Settings::ImageCompressionLevel level);
    void chatMaxWindowSizeChanged(int max);
    void chatWindowChunkSizeChanged(int chunk);

    // ChatView
    void useEmoticonsChanged(bool enabled);
    void emojiFontPointSizeChanged(int size);
    // 【自定义】全局界面大小档位
    void uiScaleChanged(int size);
    void chatMessageFontSizeChanged(int size);
    void dontGroupWindowsChanged(bool enabled);
    void conferencePositionChanged(bool enabled);
    void stylePreferenceChanged(StyleType type);
    void chatDisplayStyleChanged(ChatDisplayStyle type);
    void chatLayoutStyleChanged(ChatLayoutStyle type);
    // 整栏折叠状态变更。
    void sidebarCollapsedChanged(bool enabled);
    // 【自定义】气泡背景色（无效色 = 使用主题默认）
    void bubbleIncomingColorChanged(const QColor& color);
    void bubbleOutgoingColorChanged(const QColor& color);
    // 【自定义】气泡文字颜色（无效色 = 使用主题默认）
    void bubbleIncomingTextColorChanged(const QColor& color);
    void bubbleOutgoingTextColorChanged(const QColor& color);
    // 【自定义】自动接收图片
    void autoAcceptImagesChanged(bool enabled);
    void timestampFormatChanged(const QString& format);
    void dateFormatChanged(const QString& format);
    void statusChangeNotificationEnabledChanged(bool enabled);
    void spellCheckingEnabledChanged(bool enabled);
    void hidePostNullSuffixChanged(bool show);

    // Privacy
    void typingNotificationChanged(bool enabled);
    void dbSyncTypeChanged(Db::syncType type);
    // 【自定义】安全/隐私
    void autoCleanupSettingsChanged();
    void screenshotProtectionChanged(bool enabled);
    void chatLockChanged(const ToxPk& pk);

public:
    bool applyCommandLineOptions(const QCommandLineParser& parser);
    static bool verifyProxySettings(const QCommandLineParser& parser);

    bool getMakeToxPortable() const;
    void setMakeToxPortable(bool newValue);

    bool getAutorun() const;
    void setAutorun(bool newValue);



    bool getMinimizeToTray() const;
    void setMinimizeToTray(bool newValue);

    /// 获取托盘与任务栏是否启用亮色（白色）图标
    bool getLightTrayIcon() const;
    /// 设置托盘与任务栏是否启用亮色（白色）图标
    void setLightTrayIcon(bool newValue);
    bool getContactCategoryTabsHidden() const;
    void setContactCategoryTabsHidden(bool hidden);


    QString getStyle() const;
    void setStyle(const QString& newStyle);

    bool getShowSystemTray() const;
    void setShowSystemTray(bool newValue);

    bool getUseEmoticons() const;
    void setUseEmoticons(bool newValue);

    QString getCurrentProfile() const;
    uint32_t getCurrentProfileId() const;
    void setCurrentProfile(const QString& profile);

    /* 语言固定 zh_CN：原 getSystemTranslation() 已随设置页移除语言选项一并删除，
     * 不再按系统语言推断。 */
    QString getTranslationInUse() const;
    QString getTranslation() const;
    void setTranslation(const QString& newValue);

    void setAutoSaveEnabled(bool newValue);
    bool getAutoSaveEnabled() const;



    // ICoreSettings
    int getToxcoreLogLevel() const override;
    void setToxcoreLogLevel(int level);
    bool getEnableIPv6() const override;
    void setEnableIPv6(bool enabled) override;

    bool getForceTCP() const override;
    void setForceTCP(bool enabled) override;

    bool getEnableTCPRelay() const override;   // 中继开关
    void setEnableTCPRelay(bool enabled) override;

    bool getEnableLanDiscovery() const override;
    void setEnableLanDiscovery(bool enabled) override;

    QString getProxyAddr() const override;
    void setProxyAddr(const QString& address) override;

    ICoreSettings::ProxyType getProxyType() const override;
    void setProxyType(ICoreSettings::ProxyType newValue) override;

    quint16 getProxyPort() const override;
    void setProxyPort(quint16 port) override;

    QNetworkProxy getProxy() const override;

    SIGNAL_IMPL(Settings, enableIPv6Changed, bool enabled)
    SIGNAL_IMPL(Settings, forceTCPChanged, bool enabled)
    SIGNAL_IMPL(Settings, enableTCPRelayChanged, bool enabled)
    SIGNAL_IMPL(Settings, enableLanDiscoveryChanged, bool enabled)
    SIGNAL_IMPL(Settings, proxyTypeChanged, ICoreSettings::ProxyType type)
    SIGNAL_IMPL(Settings, proxyAddressChanged, const QString& address)
    SIGNAL_IMPL(Settings, proxyPortChanged, quint16 port)

    bool getEnableLogging() const;
    void setEnableLogging(bool newValue);

    Db::syncType getDbSyncType() const;
    void setDbSyncType(Db::syncType newValue);

    int getAutoAwayTime() const;
    void setAutoAwayTime(int newValue);

    bool getCheckUpdates() const;
    void setCheckUpdates(bool newValue);

    bool getNotify() const override;
    void setNotify(bool newValue) override;
    bool getUnreadFriendsOnTop() const;
    void setUnreadFriendsOnTop(bool enabled);
    bool getIncomingCallSound() const;
    ToxPk getGroupMemberIdentity(const ToxPk& peer) const;
    void setGroupMemberIdentity(const ToxPk& peer, const ToxPk& identity);
    void setIncomingCallSound(bool enabled);

    bool getShowWindow() const override;
    void setShowWindow(bool newValue) override;

    bool getDesktopNotify() const override;
    void setDesktopNotify(bool newValue) override;

    bool getNotifySystemBackend() const override;
    void setNotifySystemBackend(bool newValue) override;

    bool getNotifySound() const override;
    void setNotifySound(bool newValue) override;

    bool getNotifyHide() const override;
    void setNotifyHide(bool newValue) override;

    bool getBusySound() const override;
    void setBusySound(bool newValue) override;

    bool getConferenceAlwaysNotify() const override;
    void setConferenceAlwaysNotify(bool newValue) override;

    QString getInDev() const override;
    void setInDev(const QString& deviceSpecifier) override;

    bool getAudioInDevEnabled() const override;
    void setAudioInDevEnabled(bool enabled) override;

    QString getOutDev() const override;
    void setOutDev(const QString& deviceSpecifier) override;

    bool getAudioOutDevEnabled() const override;
    void setAudioOutDevEnabled(bool enabled) override;

    qreal getAudioInGainDecibel() const override;
    void setAudioInGainDecibel(qreal dB) override;

    qreal getAudioThreshold() const override;
    void setAudioThreshold(qreal percent) override;

    int getOutVolume() const override;
    int getOutVolumeMin() const override
    {
        return 0;
    }
    int getOutVolumeMax() const override
    {
        return 100;
    }
    void setOutVolume(int volume) override;

    int getAudioBitrate() const override;
    void setAudioBitrate(int bitrate) override;

    bool getEnableTestSound() const override;
    void setEnableTestSound(bool newValue) override;

    SIGNAL_IMPL(Settings, inDevChanged, const QString& device)
    SIGNAL_IMPL(Settings, audioInDevEnabledChanged, bool enabled)

    SIGNAL_IMPL(Settings, outDevChanged, const QString& device)
    SIGNAL_IMPL(Settings, audioOutDevEnabledChanged, bool enabled)

    SIGNAL_IMPL(Settings, audioInGainDecibelChanged, qreal dB)
    SIGNAL_IMPL(Settings, audioThresholdChanged, qreal percent)
    SIGNAL_IMPL(Settings, outVolumeChanged, int volume)
    SIGNAL_IMPL(Settings, audioBitrateChanged, int bitrate)
    SIGNAL_IMPL(Settings, enableTestSoundChanged, bool newValue)

    QString getVideoDev() const override;
    void setVideoDev(const QString& deviceSpecifier) override;

    QRect getScreenRegion() const override;
    void setScreenRegion(const QRect& value) override;

    bool getScreenGrabbed() const override;
    void setScreenGrabbed(bool value) override;

    QRect getCamVideoRes() const override;
    void setCamVideoRes(QRect newValue) override;

    float getCamVideoFPS() const override;
    void setCamVideoFPS(float newValue) override;

    struct SharedCabinetEntry
    {
        QString id;
        QString alias;
        QString path;
        QString passcode;
        bool operator==(const SharedCabinetEntry&) const = default;
    };

    bool getSharedCabinetEnabled() const;
    void setSharedCabinetEnabled(bool enabled);
    bool getSharedCabinetAllowAllFriends() const;
    void setSharedCabinetAllowAllFriends(bool allowAll);
    bool getSharedCabinetAllowUploads() const;
    void setSharedCabinetAllowUploads(bool allowUploads);
    QString getSharedCabinetDownloadDir() const;
    void setSharedCabinetDownloadDir(const QString& dir);
    int getSharedCabinetMaxConcurrent() const;
    void setSharedCabinetMaxConcurrent(int maxConcurrent);
    QList<SharedCabinetEntry> getSharedCabinetEntries() const;
    void setSharedCabinetEntries(const QList<SharedCabinetEntry>& entries);
    bool getConferenceSharedCabinetEnabled(const QByteArray& confIdBytes) const;
    void setConferenceSharedCabinetEnabled(const QByteArray& confIdBytes, bool enabled);

    bool getRemoteControlEnabled() const override;
    void setRemoteControlEnabled(bool enabled) override;

    int getRemoteControlAuthMode() const override;
    void setRemoteControlAuthMode(int mode) override;

    QString getRemoteControlPasscode() const override;
    void setRemoteControlPasscode(const QString& passcode) override;

    bool getRemoteControlAllowClipboard() const override;
    void setRemoteControlAllowClipboard(bool enabled) override;

    bool getRemoteControlBlockDangerousHotkeys() const override;
    void setRemoteControlBlockDangerousHotkeys(bool enabled) override;

    bool getRemoteControlRestoreCamera() const override;
    void setRemoteControlRestoreCamera(bool enabled) override;

    SIGNAL_IMPL(Settings, videoDevChanged, const QString& device)
    SIGNAL_IMPL(Settings, screenRegionChanged, const QRect& region)
    SIGNAL_IMPL(Settings, screenGrabbedChanged, bool enabled)
    SIGNAL_IMPL(Settings, camVideoResChanged, const QRect& region)
    SIGNAL_IMPL(Settings, camVideoFPSChanged, unsigned short fps)
    SIGNAL_IMPL(Settings, remoteControlEnabledChanged, bool enabled)
    SIGNAL_IMPL(Settings, remoteControlAuthModeChanged, int mode)
    SIGNAL_IMPL(Settings, remoteControlPasscodeChanged, const QString& passcode)
    SIGNAL_IMPL(Settings, remoteControlAllowClipboardChanged, bool enabled)
    SIGNAL_IMPL(Settings, remoteControlBlockDangerousHotkeysChanged, bool enabled)
    SIGNAL_IMPL(Settings, remoteControlRestoreCameraChanged, bool enabled)

    bool isAnimationEnabled() const;
    void setAnimationEnabled(bool newValue);

    QString getSmileyPack() const override;
    void setSmileyPack(const QString& value);
    SIGNAL_IMPL(Settings, smileyPackChanged, const QString& name)

    int getThemeColor() const;
    void setThemeColor(int value);

    // 全局快捷键（Ctrl+Alt+Q 呼出主窗口）
    bool getGlobalHotkeyEnabled() const;
    void setGlobalHotkeyEnabled(bool enabled);

    // 发送键模式：false = 按 Enter 发送（默认）；true = 按 Ctrl+Enter 发送
    bool getCtrlEnterToSend() const;
    void setCtrlEnterToSend(bool enabled);

    // 全局聊天背景图片（空 = 使用主题纯色背景）
    QString getChatBackground() const;
    void setChatBackground(const QString& path);

    // 聊天类别默认背景（空 = 回退到总背景；单个会话背景优先）
    QString getGlobalFriendChatBackground() const;
    void setGlobalFriendChatBackground(const QString& path);
    QString getGlobalGroupChatBackground() const;
    void setGlobalGroupChatBackground(const QString& path);

    // 深色/浅色主题自动切换
    bool getAutoThemeEnabled() const;
    void setAutoThemeEnabled(bool enabled);
    // true = 跟随系统深色模式；false = 按自定义时段切换
    bool getAutoThemeFollowSystem() const;
    void setAutoThemeFollowSystem(bool enabled);
    QString getAutoThemeDarkStart() const;
    void setAutoThemeDarkStart(const QString& time);
    QString getAutoThemeDarkEnd() const;
    void setAutoThemeDarkEnd(const QString& time);

    StyleType getStylePreference() const;
    void setStylePreference(StyleType newValue);

    ChatDisplayStyle getChatDisplayStyle() const;
    void setChatDisplayStyle(ChatDisplayStyle newValue);

    ChatLayoutStyle getChatLayoutStyle() const;
    void setChatLayoutStyle(ChatLayoutStyle newValue);

    // 【自定义】气泡背景色（无效色 = 使用主题默认）
    QColor getBubbleIncomingColor() const;
    void setBubbleIncomingColor(const QColor& newValue);
    QColor getBubbleOutgoingColor() const;
    void setBubbleOutgoingColor(const QColor& newValue);

    // 【自定义】气泡文字颜色（无效色 = 使用主题默认）
    QColor getBubbleIncomingTextColor() const;
    void setBubbleIncomingTextColor(const QColor& newValue);
    QColor getBubbleOutgoingTextColor() const;
    void setBubbleOutgoingTextColor(const QColor& newValue);

    // 【自定义】自动接收图片
    bool getAutoAcceptImages() const;
    void setAutoAcceptImages(bool enabled);


    int getFriendPanelWidth() const;
    void setFriendPanelWidth(int width);
    bool getSidebarCollapsed() const;
    void setSidebarCollapsed(bool enabled);

    int getEmojiFontPointSize() const;
    void setEmojiFontPointSize(int value);

    // 【自定义】全局界面大小档位（-1=自动，0~9=手动）
    int getUiScale() const;
    void setUiScale(int value);

    QString getContactNote(const ToxPk& id) const override;
    void setContactNote(const ToxPk& id, const QString& note) override;


    // 每好友聊天背景图片（空 = 使用好友全局背景）
    QString getFriendChatBackground(const ToxPk& id) const;
    void setFriendChatBackground(const ToxPk& id, const QString& path);


    // 每群聊天背景图片（空 = 使用群组全局背景）
    QString getGroupChatBackground(const ConferenceId& id) const;
    void setGroupChatBackground(const ConferenceId& id, const QString& path);

    QString getAutoAcceptDir(const ToxPk& id) const override;
    void setAutoAcceptDir(const ToxPk& id, const QString& dir) override;

    AutoAcceptCallFlags getAutoAcceptCall(const ToxPk& id) const override;
    void setAutoAcceptCall(const ToxPk& id, AutoAcceptCallFlags accept) override;

    QString getGlobalAutoAcceptDir() const;
    void setGlobalAutoAcceptDir(const QString& newValue);
    QString getFileReceiveDirectory(const ToxPk& friendPk = {}) const;
    QString getAutoAcceptFileDirectory(const QString& fileName, quint64 fileSize,
                                       const ToxPk& friendPk = {}) const;

    size_t getMaxAutoAcceptSize() const;
    void setMaxAutoAcceptSize(size_t size);

    bool getAutoConferenceInvite(const ToxPk& id) const override;
    void setAutoConferenceInvite(const ToxPk& id, bool accept) override;
    bool getRemoteControlTrusted(const ToxPk& id) const override;
    void setRemoteControlTrusted(const ToxPk& id, bool trusted) override;

    bool getSharedCabinetAllowed(const ToxPk& id) const override;
    void setSharedCabinetAllowed(const ToxPk& id, bool allowed) override;

    // ChatView
    QFont getChatMessageFont() const;
    int getChatMessageFontSize() const;
    void setChatMessageFontSize(int size);

    const QString& getTimestampFormat() const;
    void setTimestampFormat(const QString& format);

    const QString& getDateFormat() const;
    void setDateFormat(const QString& format);


    bool getStatusChangeNotificationEnabled() const;
    void setStatusChangeNotificationEnabled(bool newValue);

    bool getSpellCheckingEnabled() const;
    void setSpellCheckingEnabled(bool newValue);

    bool getHidePostNullSuffix() const override;
    void setHidePostNullSuffix(bool hide) override;

    // Privacy
    bool getTypingNotification() const;
    void setTypingNotification(bool enabled);

    QStringList getBlockList() const override;
    void setBlockList(const QStringList& blist) override;
    SIGNAL_IMPL(Settings, blockListChanged, const QStringList& blist)

    // 单群免打扰：被列入的群（ConferenceId hex 串）来消息时不响铃不弹通知
    QStringList getMutedConferenceIds() const;
    void setMutedConferenceIds(const QStringList& list);
    bool isConferenceMuted(const QString& conferenceIdHex) const;
    SIGNAL_IMPL(Settings, mutedConferenceIdsChanged, const QStringList& list)

    // 阅后即焚/邀请：记录某群（ConferenceId hex 串）已发出但尚未被接受入群的好友ID
    QVector<int> getConferenceInvitedFriendIds(const QString& conferenceIdHex) const;
    bool isFriendInvitedToConference(const QString& conferenceIdHex, int friendId) const;
    void addConferenceInvitedFriend(const QString& conferenceIdHex, int friendId);
    void removeConferenceInvitedFriend(const QString& conferenceIdHex, int friendId);

    // 单好友免打扰：被列入的好友（ToxPk hex 串）来消息时不响铃不弹通知
    QStringList getMutedFriendPks() const;
    void setMutedFriendPks(const QStringList& list);
    bool isFriendMuted(const QString& pkHex) const;
    SIGNAL_IMPL(Settings, mutedFriendPksChanged, const QStringList& list)

    bool getShowConferenceJoinLeaveMessages() const override;
    void setShowConferenceJoinLeaveMessages(bool newValue) override;
    SIGNAL_IMPL(Settings, showConferenceJoinLeaveMessagesChanged, bool show)

    // State
    QByteArray getWindowGeometry() const;
    void setWindowGeometry(const QByteArray& value);

    QByteArray getWindowState() const;
    void setWindowState(const QByteArray& value);

    QByteArray getSplitterState() const;
    void setSplitterState(const QByteArray& value);

    QByteArray getDialogGeometry() const;
    void setDialogGeometry(const QByteArray& value);

    QByteArray getDialogSplitterState() const;
    void setDialogSplitterState(const QByteArray& value);

    QByteArray getDialogSettingsGeometry() const;
    void setDialogSettingsGeometry(const QByteArray& value);

    void updateFriendAddress(const QString& newAddr);

    QString getFriendAlias(const ToxPk& id) const override;
    void setFriendAlias(const ToxPk& id, const QString& alias) override;

    // 群组本地别名读写（持久化到配置文件，仅自己可见）
    QString getConferenceAlias(const QByteArray& conferenceId) const;
    void setConferenceAlias(const QByteArray& conferenceId, const QString& alias);

    int getFriendCircleID(const ToxPk& id) const override;
    void setFriendCircleID(const ToxPk& id, int circleID) override;

    int getConferenceCircleID(const QByteArray& conferenceId) const;
    void setConferenceCircleID(const QByteArray& conferenceId, int circleID);

    QDateTime getFriendActivity(const ToxPk& id) const override;
    void setFriendActivity(const ToxPk& id, const QDateTime& activity) override;

    void saveFriendSettings(const ToxPk& id) override;
    void removeFriendSettings(const ToxPk& id) override;

    SIGNAL_IMPL(Settings, autoAcceptCallChanged, const ToxPk& id,
                IFriendSettings::AutoAcceptCallFlags accept)
    SIGNAL_IMPL(Settings, autoConferenceInviteChanged, const ToxPk& id, bool accept)
    SIGNAL_IMPL(Settings, remoteControlTrustedChanged, const ToxPk& id, bool trusted)
    SIGNAL_IMPL(Settings, sharedCabinetAllowedChanged, const ToxPk& id, bool allowed)
    SIGNAL_IMPL(Settings, autoAcceptDirChanged, const ToxPk& id, const QString& dir)
    SIGNAL_IMPL(Settings, contactNoteChanged, const ToxPk& id, const QString& note)

    bool getCompactLayout() const;
    void setCompactLayout(bool value);

    FriendListSortingMode getFriendSortingMode() const;
    void setFriendSortingMode(FriendListSortingMode mode);

    bool getSeparateWindow() const;
    void setSeparateWindow(bool value);

    bool getDontGroupWindows() const;
    void setDontGroupWindows(bool value);

    bool getConferencePosition() const;
    void setConferencePosition(bool value);

    bool getShowIdenticons() const;
    void setShowIdenticons(bool value);

    bool getImagePreview() const;

    ImageCompressionLevel getImageCompressionLevel() const;
    void setImageCompressionLevel(ImageCompressionLevel level);

    // Maximum number of rendered messages at any given time
    int getChatMaxWindowSize() const;
    void setChatMaxWindowSize(int value);

    // Amount of messages to purge when removing messages
    int getChatWindowChunkSize() const;
    void setChatWindowChunkSize(int value);

    bool getAutoLogin() const;

    // ===== 阅后即焚（按好友设置） =====
    struct DisappearingMsgSettings {
        bool enabled = false;      // 总开关：开启/关闭阅后即焚
        bool afterRead = false;    // 阅读后焚毁：消息被对方阅读后自动焚毁
        bool afterSend = false;    // 发送后焚毁：消息发送后立即焚毁
        int timerMinutes = 0;       // 定时器：xx分钟后自动焚毁（0=不启用）
    };
    DisappearingMsgSettings getDisappearingMsgSettings(uint32_t friendId) const;     // 获取指定好友的阅后即焚设置
    void setDisappearingMsgSettings(uint32_t friendId, const DisappearingMsgSettings& data);  // 保存指定好友的阅后即焚设置

    // ===== 聊天锁（按好友设置） =====
    bool getChatLockEnabled(const ToxPk& id) const;             // 该好友聊天是否启用密码锁
    void setChatLockEnabled(const ToxPk& id, bool enabled);     // 启用/停用聊天锁
    QByteArray getChatLockPasswordHash(const ToxPk& id) const;  // 聊天锁密码的 SHA-256 哈希
    void setChatLockPassword(const ToxPk& id, const QString& password); // 设置/修改聊天锁密码
    bool checkChatLockPassword(const ToxPk& id, const QString& password) const; // 校验密码（空密码/未设置时返回 false）

    // ===== 自动清理（全局） =====
    bool getAutoCleanupEnabled() const;
    void setAutoCleanupEnabled(bool enabled);
    int getAutoCleanupDays() const;
    void setAutoCleanupDays(int days);

    // ===== 截屏保护（全局，Windows 2004+） =====
    bool getScreenshotProtection() const;
    void setScreenshotProtection(bool enabled);

    // ===== 数据自动备份（隐私页，退出程序时自动 / 设置页手动） =====
    bool getAutoBackupEnabled() const;
    void setAutoBackupEnabled(bool enabled);
    QString getAutoBackupDir() const;
    void setAutoBackupDir(const QString& dir);

    void setEnableConferencesColor(bool state);
    bool getEnableConferencesColor() const;

    int getCircleCount() const;
    enum class CircleScope { Unassigned = 0, Friends = 1, Conferences = 2 };
    int addCircle(const QString& name = QString(), CircleScope scope = CircleScope::Unassigned);
    CircleScope getCircleScope(int id) const;
    int resolveCircleForScope(int id, CircleScope scope);
    void normalizeCircleScopes();
    bool circleAcceptsScope(int id, CircleScope scope) const;
    bool circleVisibleInView(int id, bool hideFriends, bool hideConferences) const;
    int removeCircle(int id);
    QString getCircleName(int id) const;
    void setCircleName(int id, const QString& name);
    bool getCircleExpanded(int id) const;
    void setCircleExpanded(int id, bool expanded);

    bool addFriendRequest(const QString& friendAddress, const QString& message);
    unsigned int getUnreadFriendRequests() const;
    Request getFriendRequest(int index) const;
    int getFriendRequestSize() const;
    void clearUnreadFriendRequests();
    void removeFriendRequest(int index);
    void readFriendRequest(int index);

    QByteArray getWidgetData(const QString& uniqueName) const;
    void setWidgetData(const QString& uniqueName, const QByteArray& data);

    // Wrappers around getWidgetData() and setWidgetData()
    // Assume widget has a unique objectName set
    template <class T>
    void restoreGeometryState(T* widget) const
    {
        widget->restoreGeometry(getWidgetData(widget->objectName() + "Geometry"));
        widget->restoreState(getWidgetData(widget->objectName() + "State"));
    }
    template <class T>
    void saveGeometryState(const T* widget)
    {
        setWidgetData(widget->objectName() + "Geometry", widget->saveGeometry());
        setWidgetData(widget->objectName() + "State", widget->saveState());
    }

    static uint32_t makeProfileId(const QString& profile);

private:
    struct FriendProp;
    FriendProp& getOrInsertFriendPropRef(const ToxPk& id);
    static ICoreSettings::ProxyType fixInvalidProxyType(ICoreSettings::ProxyType proxyType);

    template <typename T>
    bool setVal(T& savedVal, T newVal);

private slots:
    void savePersonal(QString profileName, const ToxEncrypt* passkey);

public slots:
    void requestSave();

private:
    QTimer* saveTimer{nullptr};
    bool loaded;

    bool useCustomDhtList;
    int dhtServerId;
    bool dontShowDhtDialog;

    bool autoLogin;
    QMap<uint32_t, DisappearingMsgSettings> disappearingMsgMap;  // 每个好友的阅后即焚设置（key=friendId）
    bool compactLayout{false};
    FriendListSortingMode sortingMode;
    bool conferencePosition;
    bool separateWindow;
    bool dontGroupWindows;
    bool showIdenticons;
    int toxcoreLogLevel = 1;
    bool enableIPv6;
    QString translation;
    QString translationInUse;
    bool minimizeToTray;
    bool lightTrayIcon;
    bool contactCategoryTabsHidden = false;
    bool useEmoticons;
    bool checkUpdates;
    bool notify;
    bool unreadFriendsOnTop = false;
    bool incomingCallSound;
    QMap<QString, QString> groupMemberIdentities;
    bool showWindow;
    bool notifyHide;
    bool nameColors;
    ImageCompressionLevel imageCompression;
    int chatMaxWindowSize;
    int chatWindowChunkSize;

    bool forceTCP;
    bool enableTcpRelay;  // 中继节点开关
    bool enableLanDiscovery;

    ICoreSettings::ProxyType proxyType;
    QString proxyAddr;
    quint16 proxyPort;

    QString currentProfile;
    uint32_t currentProfileId;

    bool enableLogging;

    int autoAwayTime;


    QHash<QString, QByteArray> widgetSettings;
    QHash<QString, QString> autoAccept;
    bool autoSaveEnabled;
    QString globalAutoAcceptDir;
    size_t autoAcceptMaxSize;

    QList<Request> friendRequests;

    // GUI
    QString smileyPack;
    int emojiFontPointSize;
    // 【自定义】全局界面大小档位（-1=自动，0~9=手动）
    int uiScale;
    QByteArray windowGeometry;
    QByteArray windowState;
    QByteArray splitterState;
    QByteArray dialogGeometry;
    QByteArray dialogSplitterState;
    QByteArray dialogSettingsGeometry;
    QString style;
    int chatMessageFontSize;

    // ChatView
    StyleType stylePreference;
    ChatDisplayStyle chatDisplayStyle{ChatDisplayStyle::SenderName};
    ChatLayoutStyle chatLayoutStyle{ChatLayoutStyle::Bubble};
    // 【自定义】气泡背景色（无效色 = 使用主题默认）
    QColor bubbleIncomingColor;
    QColor bubbleOutgoingColor;
    // 【自定义】气泡文字颜色（无效色 = 使用主题默认）
    QColor bubbleIncomingTextColor;
    QColor bubbleOutgoingTextColor;
    // 【自定义】自动接收图片
    bool autoAcceptImages{true};
    // 默认展开侧栏。
    bool sidebarCollapsed{false};
    int friendPanelWidth{260};
    int firstColumnHandlePos;
    int secondColumnHandlePosFromRight;
    QString timestampFormat;
    QString dateFormat;
    bool statusChangeNotificationEnabled;
    bool showConferenceJoinLeaveMessages;
    bool spellCheckingEnabled;
    bool hidePostNullSuffix;

    // Privacy
    bool typingNotification;
    Db::syncType dbSyncType;
    QStringList blockList;
    QStringList mutedConferenceIds;
    QStringList mutedFriendPks;
    // 群邀请跟踪：ConferenceId hex → 已受邀但未入群的好友ID 列表
    QMap<QString, QVector<int>> conferenceInvitedFriends;

    // Audio
    QString inDev;
    bool audioInDevEnabled;
    qreal audioInGainDecibel;
    qreal audioThreshold;
    QString outDev;
    bool audioOutDevEnabled;
    int outVolume;
    int audioBitrate;
    bool enableTestSound;

    // Video
    QString videoDev;
    QRect camVideoRes;
    QRect screenRegion;
    bool screenGrabbed;
    float camVideoFPS;
    bool remoteControlEnabled;
    int remoteControlAuthMode;
    QString remoteControlPasscode;
    bool remoteControlAllowClipboard;
    bool remoteControlBlockDangerousHotkeys;
    bool remoteControlRestoreCamera;

    struct FriendProp
    {
        FriendProp() = delete;
        explicit FriendProp(QString addr_)
            : addr(std::move(addr_))
        {
        }
        QString alias = "";
        QString addr = "";
        QString autoAcceptDir = "";
        QString note = "";
        QString chatBackground = "";    /* 每好友聊天背景图片（空 = 用全局） */
        bool chatLockEnabled = false;   /* 聊天锁：进入该聊天需密码验证 */
        QByteArray chatLockPasswordHash; /* 聊天锁密码的 SHA-256 哈希 */
        int circleID = -1;
        QDateTime activity = QDateTime();
        AutoAcceptCallFlags autoAcceptCall;
        bool autoConferenceInvite = false;
        bool remoteControlTrusted = false;
        bool sharedCabinetAllowed = false;
    };

    struct CircleProp
    {
        CircleProp();
        QString name;
        bool expanded;
        CircleScope scope = CircleScope::Unassigned;
        QString family;
    };

    QHash<QByteArray, FriendProp> friendLst;
    QHash<QByteArray, QString> conferenceAliasLst; // <-- 群组本地别名表 key=ConferenceId bytes
    QHash<QByteArray, QString> conferenceChatBgLst;     // 群自定义聊天背景 key=ConferenceId bytes
    QHash<QByteArray, int> conferenceCircleLst;    // <-- 群组分圈表 key=ConferenceId bytes -> circleID

    QVector<CircleProp> circleLst;

    int themeColor;

    // 【自定义】全局快捷键 / 发送键 / 聊天背景 / 自动主题
    bool globalHotkeyEnabled = true;
    bool ctrlEnterToSend = false;
    QString chatBackground;
    QString globalFriendChatBackground;
    QString globalGroupChatBackground;
    bool autoThemeEnabled = false;
    bool autoThemeFollowSystem = true;
    QString autoThemeDarkStart = QStringLiteral("21:00");
    QString autoThemeDarkEnd = QStringLiteral("07:00");

    // 【自定义】安全/隐私：自动清理、截屏保护
    VoiceChange::Options voiceChangerOptions;
    bool autoCleanupEnabled = false;   // 自动清理总开关
    int autoCleanupDays = 30;          // 自动清理：删除 N 天前的消息/文件
    bool screenshotProtection = false; // 截屏保护（Windows 2004+ 生效）

    // 【自定义】数据自动备份（隐私页开关，默认关闭）
    bool autoBackupEnabled = false; // 退出程序时若数据有变化则自动备份

    // 【自定义】点对点共享文件柜（加密个人配置，默认关闭）
    bool sharedCabinetEnabled = false;
    bool sharedCabinetAllowAllFriends = false;
    bool sharedCabinetAllowUploads = true;
    QString sharedCabinetDownloadDir;
    int sharedCabinetMaxConcurrent = 2;
    QList<SharedCabinetEntry> sharedCabinetEntries;
    QHash<QByteArray, bool> conferenceSharedCabinetLst;
    QString autoBackupDir;          // 备份目录，空 = 数据目录旁的"备份"文件夹

    static QRecursiveMutex bigLock;
    static const QString globalSettingsFile;
    QThread* settingsThread{nullptr};
    Paths paths;
    int globalSettingsVersion = 0;
    int personalSettingsVersion = 0;
    // False after an unreadable encrypted profile settings file. It prevents a
    // later auto-save from replacing user preferences with defaults.
    bool personalSettingsWritable = true;
    IMessageBoxManager& messageBoxManager;
    const Profile* loadedProfile = nullptr;
};
