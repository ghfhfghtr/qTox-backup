/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2013 by Maxim Biro <nurupo.contributions@gmail.com>
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "settings.h"
#include "util/network.h"
#include "src/chatlog/content/imagefiletype.h"

#include "src/core/core.h"
#include "src/nexus.h"
#include "src/persistence/globalsettingsupgrader.h"
#include "src/persistence/filereceivepath.h"
#include "src/persistence/personalsettingsupgrader.h"
#include "src/persistence/profile.h"
#include "src/persistence/profilelocker.h"
#include "src/persistence/settingsserializer.h"

#ifdef QTOX_PLATFORM_EXT
#include "src/platform/autorun.h"
#endif
#include "src/widget/style.h"
#include "src/widget/tool/imessageboxmanager.h"

#include <QApplication>
#include <QCryptographicHash>
#include <QDebug>
#include <QDir>
#include <QErrorMessage>
#include <QFile>
#include <QFont>
#include <QFontInfo>
#include <QHostInfo>
#include <QList>
#include <QMutexLocker>
#include <QNetworkProxy>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QStyleFactory>
#include <QStyleHints>
#include <QThread>
#include <QTimer>
#include <QUuid>
#include <QtCore/QCommandLineParser>

#include <utility>

namespace {
constexpr int kThemeCatalogVersion = 1;
constexpr int kDefaultAutoCleanupDays = 30;
constexpr int kMinAutoCleanupDays = 1;
constexpr int kMaxAutoCleanupDays = 3650;

int sanitizeAutoCleanupDays(const QVariant& value)
{
    bool valid = false;
    const int days = value.toInt(&valid);
    if (valid && days >= kMinAutoCleanupDays && days <= kMaxAutoCleanupDays)
        return days;

    qWarning() << "Invalid automatic cleanup retention, using safe default:" << value;
    return kDefaultAutoCleanupDays;
}

template <typename Store>
int readThemeColor(const Store& store, int fallback)
{
    const QVariant stored = store.value(QStringLiteral("themeColor"));
    if (!stored.isValid()) return fallback;
    bool valid = false;
    int value = stored.toInt(&valid);
    if (!valid) return fallback;
    // 旧列表移除中间两项后只在读取时迁移，保存新版本标记防止重复平移。
    if (store.value(QStringLiteral("themeCatalogVersion"), 0).toInt() < kThemeCatalogVersion) {
        if (value == 2 || value == 3) value = 0;
        else if (value >= 4 && value <= 8) value -= 2;
        else if (value > 8) value = -1;
    }
    return Style::isThemeColorAvailable(value) ? value : fallback;
}

template <typename T, typename F>
void inGroup(T& ps, const QString& group, F&& f)
{
    ps.beginGroup(group);
    f();
    ps.endGroup();
}

template <typename T, typename C, typename F>
void inArray(T& ps, const QString& array, const C& container, F&& f)
{
    const qsizetype size = container.size();
    ps.beginWriteArray(array, size);
    qsizetype index = 0;
    for (const auto& item : container) {
        ps.setArrayIndex(index);
        f(item);
        ++index;
    }
    ps.endArray();
}

/* 【固定语言】设置页不再提供语言选项，界面语言恒为简体中文。
 * 所有平台（Windows / Debian）统一，不再按系统语言或用户偏好切换。 */
const QString kFixedTranslation = QStringLiteral("zh_CN");

/* 【自定义】聊天消息默认字体：优先使用微软雅黑等黑体类中文字体
 * （更清晰、不显瘦），依次回退到 macOS 苹方、Linux 的思源/文泉驿。
 * 找不到任何中文字体则由 Qt 按字体回退链自行选择，不会出现方块字。
 * 注意：此字体只作用于**消息气泡文字**（以及阅后即焚面板、资料页消息预览），
 * 设置页、按钮、菜单等界面字体不受影响。 */


template <typename T, typename C, typename F>
void inArray(T& ps, const QString& array, C* container, F&& f)
{
    const int size = ps.beginReadArray(array);
    container->clear();
    // 【自定义修复】旧版/损坏配置里数组长度可能是超大值或负数，
    // 直接 reserve(size) 会触发 std::bad_alloc 崩溃。这里对长度做安全钳制，
    // 只按实际能读到的有效元素数量预分配，避免恶意/损坏数据拖垮启动。
    if (size > 0 && size < (1 << 20))
        container->reserve(size);
    for (int i = 0; i < size; i++) {
        ps.setArrayIndex(i);
        f();
    }
    ps.endArray();
}
} // namespace

/**
 * @var QHash<QString, QByteArray> Settings::widgetSettings
 * @brief Assume all widgets have unique names
 * @warning Don't use it to save every single thing you want to save, use it
 * for some general purpose widgets, such as MainWindows or Splitters,
 * which have widget->saveX() and widget->loadX() methods.
 */

const QString Settings::globalSettingsFile = "qtox.ini";
QRecursiveMutex Settings::bigLock;
static constexpr int GLOBAL_SETTINGS_VERSION = 1;
static constexpr int PERSONAL_SETTINGS_VERSION = 1;
static constexpr int SAVE_TIMER_INTERVAL_MS = 500;

Settings::Settings(IMessageBoxManager& messageBoxManager_, Paths::Portable mode)
    : loaded{false}
    , useCustomDhtList{false}
    , dhtServerId{-1}
    , dontShowDhtDialog{false}
    , autoLogin{false}
    , compactLayout{false}
    , sortingMode{FriendListSortingMode::Name}
    , conferencePosition{true}
    , separateWindow{false}
    , dontGroupWindows{false}
    , showIdenticons{true}
    , enableIPv6{true}
    // 语言固定 zh_CN（设置页无语言选项，见 kFixedTranslation 说明）
    , translation{kFixedTranslation}
    , minimizeToTray{true}
    , lightTrayIcon{false}
    , useEmoticons{true}
    , checkUpdates{false}
    , notify{true}
    , incomingCallSound{true}
    , showWindow{true}
    , notifyHide{false}
    , nameColors{true}
    , imageCompression{Settings::ImageCompressionLevel::NoCompression}
    , chatMaxWindowSize{100}
    , chatWindowChunkSize{50}
    , forceTCP{false}
    , enableTcpRelay{false}  // 中继默认关闭，用户按需开启
    , enableLanDiscovery{true}
    , proxyType{ICoreSettings::ProxyType::ptNone}
    , proxyAddr{}
    , proxyPort{0}
    , currentProfile{}
    , currentProfileId{0}
    , enableLogging{true}
    , autoAwayTime{10}
    , widgetSettings{}
    , autoAccept{}
    , autoSaveEnabled{false}
    , globalAutoAcceptDir{}
    , autoAcceptMaxSize{1024 << 20}
    , friendRequests{}
    , smileyPack{":/smileys/EmojiOne/emoticons.xml"}
    , emojiFontPointSize{24}
    , uiScale{Style::AutomaticUiScale}
    , windowGeometry{}
    , windowState{}
    , splitterState{}
    , dialogGeometry{}
    , dialogSplitterState{}
    , dialogSettingsGeometry{}
    , style{}
    , chatMessageFontSize{qBound(8, QFontInfo(QFont()).pixelSize(), 48)}
    , stylePreference{StyleType::WITH_CHARS}
, chatDisplayStyle{ChatDisplayStyle::SenderName}
    , chatLayoutStyle{ChatLayoutStyle::Bubble}
    , sidebarCollapsed{false}
    , firstColumnHandlePos{50}
    , secondColumnHandlePosFromRight{50}
    , timestampFormat{"hh:mm:ss"}
    , dateFormat{"yyyy-MM-dd"}
    , statusChangeNotificationEnabled{false}
    , showConferenceJoinLeaveMessages{false}
    , spellCheckingEnabled{true}
    , hidePostNullSuffix{false}
    , typingNotification{true}
    , dbSyncType{static_cast<Db::syncType>(0)}
    , blockList{}
    , mutedConferenceIds{}
    , mutedFriendPks{}
    , inDev{}
    , audioInDevEnabled{true}
    , audioInGainDecibel{4.0}
    , audioThreshold{0.03}
    , outDev{}
    , audioOutDevEnabled{true}
    , outVolume{100}
    , audioBitrate{64}
    , enableTestSound{true}
    , videoDev{}
    , camVideoRes{}
    , screenRegion{}
    , screenGrabbed{false}
    , camVideoFPS{0}
    , remoteControlEnabled{false}
    , remoteControlAuthMode{0}
    , remoteControlPasscode{}
    , remoteControlAllowClipboard{true}
    , remoteControlBlockDangerousHotkeys{true}
    , remoteControlRestoreCamera{true}
    , themeColor{0}
    , paths{mode}
    , globalSettingsVersion{0}
    , personalSettingsVersion{0}
    , messageBoxManager{messageBoxManager_}
    , loadedProfile{nullptr}
{
    settingsThread = new QThread();
    settingsThread->setObjectName("qTox Settings");
    settingsThread->start(QThread::LowPriority);
    qRegisterMetaType<const ToxEncrypt*>("const ToxEncrypt*");

    saveTimer = new QTimer(this);
    saveTimer->setInterval(SAVE_TIMER_INTERVAL_MS);
    saveTimer->setSingleShot(true);
    connect(saveTimer, &QTimer::timeout, this, [this]() {
        saveGlobal();
        savePersonal();
    });

    moveToThread(settingsThread);
    loadGlobal();
}

Settings::~Settings()
{
    sync();
    if (settingsThread) {
        if (settingsThread->isRunning() && QThread::currentThread() != settingsThread) {
            QMetaObject::invokeMethod(
                this,
                [this]() {
                    if (saveTimer) {
                        saveTimer->stop();
                        delete saveTimer;
                        saveTimer = nullptr;
                    }
                    if (QCoreApplication::instance()) {
                        moveToThread(QCoreApplication::instance()->thread());
                    }
                },
                Qt::BlockingQueuedConnection);
        }
        settingsThread->exit(0);
        settingsThread->wait();
        delete settingsThread;
        settingsThread = nullptr;
    }
}

void Settings::setSaveTimerInterval(int ms)
{
    QMetaObject::invokeMethod(this, [this, ms]() { saveTimer->setInterval(ms); }, Qt::BlockingQueuedConnection);
}

void Settings::loadGlobal()
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};

    if (loaded)
        return;

    createSettingsDir();

    const QDir dir(paths.getSettingsDirPath());
    QString filePath = dir.filePath(globalSettingsFile);

    // If no settings file exist -- use the default one
    bool defaultSettings = false;
    if (!QFile(filePath).exists()) {
        qDebug() << "No settings file found, using defaults";
        filePath = ":/conf/" + globalSettingsFile;
        defaultSettings = true;
    }

    qDebug() << "Loading settings from" << filePath;

    QSettings s(filePath, QSettings::IniFormat);
    inGroup(s, "Diagnostics", [this, &s] {
        toxcoreLogLevel = qBound(0, s.value("toxcoreLogLevel", 1).toInt(), 4);
    });


    inGroup(s, "Version", [this, &s, defaultSettings] {
        const auto defaultVersion = defaultSettings ? GLOBAL_SETTINGS_VERSION : 0;
        globalSettingsVersion = s.value("settingsVersion", defaultVersion).toInt();
    });

    auto upgradeSuccess =
        GlobalSettingsUpgrader::doUpgrade(*this, globalSettingsVersion, GLOBAL_SETTINGS_VERSION);
    if (!upgradeSuccess) {
        // 【自定义修复】取消 std::terminate：旧版/异常配置导致升级失败时不再直接终止进程。
        // 原逻辑会弹窗后立即 std::terminate()，用户看到的就是"一点登录立刻闪退"。
        // 现在仅告警并回退到当前版本，让程序以默认值正常启动，用户配置可后续再修。
        qWarning() << "全局设置升级失败，回退到当前版本继续启动，版本" << globalSettingsVersion << "->"
                   << GLOBAL_SETTINGS_VERSION;
    }
    globalSettingsVersion = GLOBAL_SETTINGS_VERSION;

    inGroup(s, "Login", [this, &s] { //
        autoLogin = s.value("autoLogin", autoLogin).toBool();
    });

    // 加载每个好友的阅后即焚设置
    inGroup(s, "DisappearingMessages", [this, &s] {
        disappearingMsgMap.clear();
        int count = s.value("count", 0).toInt();
        for (int i = 0; i < count; ++i) {
            uint32_t fid = s.value(QStringLiteral("fid%1").arg(i), 0).toUInt();
            DisappearingMsgSettings d;
            d.enabled = s.value(QStringLiteral("en%1").arg(i), false).toBool();
            d.afterRead = s.value(QStringLiteral("ar%1").arg(i), false).toBool();
            d.afterSend = s.value(QStringLiteral("as%1").arg(i), false).toBool();
            d.timerMinutes = s.value(QStringLiteral("tm%1").arg(i), 0).toInt();
            if (fid != 0) {
                disappearingMsgMap[fid] = d;
            }
        }
    });

    inGroup(s, "General", [this, &s] {
        /* 语言固定为简体中文，不读配置。
         * 设置页已移除语言选项（用户要求"默认简体中文、不给选择"），
         * 这里也不能再从 qtox.ini 读旧值 —— 否则老用户 ini 里残留的
         * translation=English 会让界面变英文，与"强制中文"的要求冲突。
         * 旧键值保留在 ini 里不动（不主动删除，避免手改配置的用户困惑），
         * 只是不再被读取。 */
        translation = kFixedTranslation;
        translationInUse = kFixedTranslation;
        if (currentProfile.isEmpty()) {
            currentProfile = s.value("currentProfile", "").toString();
            currentProfileId = makeProfileId(currentProfile);
        }
        autoAwayTime = s.value("autoAwayTime", autoAwayTime).toInt();
        checkUpdates = s.value("checkUpdates", false).toBool();
        // note: notifySound and busySound UI elements are now under UI settings
        // page, but kept under General in settings file to be backwards compatible
        notifyHide = s.value("notifyHide", notifyHide).toBool();
        autoSaveEnabled = s.value("autoSaveEnabled", autoSaveEnabled).toBool();
        // 仅当新用户或配置文件未设置全局保存路径时，默认使用“桌面/tox文件接收”并自动创建；
        // 已有配置文件保存了自定义路径时保持原样，绝不在桌面额外创建文件夹。
        globalAutoAcceptDir = s.value("globalAutoAcceptDir", QString{}).toString();
        if (globalAutoAcceptDir.isEmpty()) {
            globalAutoAcceptDir = FileReceivePath::defaultDirectory(true);
        } else {
            FileReceivePath::ensureDefaultDirectoryExists(globalAutoAcceptDir);
        }
        autoAcceptMaxSize = static_cast<size_t>(
            s.value("autoAcceptMaxSize", static_cast<qlonglong>(autoAcceptMaxSize)).toLongLong());
        stylePreference = static_cast<StyleType>(
            s.value("stylePreference", static_cast<int>(stylePreference)).toInt());
        chatDisplayStyle = static_cast<ChatDisplayStyle>(
            s.value("chatDisplayStyle", static_cast<int>(chatDisplayStyle)).toInt());
        chatLayoutStyle = static_cast<ChatLayoutStyle>(
            s.value("chatLayoutStyle", static_cast<int>(chatLayoutStyle)).toInt());
        sidebarCollapsed = s.value("sidebarCollapsed", sidebarCollapsed).toBool();
        friendPanelWidth = qMax(1, s.value("friendPanelWidth", friendPanelWidth).toInt());
    });

    inGroup(s, "Advanced", [this, &s] {
        paths.setPortable(s.value("makeToxPortable", paths.isPortable()).toBool());
        enableIPv6 = s.value("enableIPv6", enableIPv6).toBool();
        forceTCP = s.value("forceTCP", forceTCP).toBool();
        enableTcpRelay = s.value("enableTcpRelay", enableTcpRelay).toBool();  // 加载中继开关
        enableLanDiscovery = s.value("enableLanDiscovery", enableLanDiscovery).toBool();
    });

    inGroup(s, "Widgets", [this, &s] {
        const QList<QString> objectNames = s.childKeys();
        for (const QString& name : objectNames)
            widgetSettings[name] = s.value(name).toByteArray();
    });

    inGroup(s, "GUI", [this, &s] {
        // 首次合并默认开启；之后保留用户手动关闭的主开关。
        notify = s.value("messageNotificationVersion", 0).toInt() < 1
            ? true : s.value("notify", true).toBool();
        incomingCallSound = s.value("incomingCallSound", true).toBool();
        unreadFriendsOnTop = s.value("unreadFriendsOnTop", false).toBool();
        showWindow = s.value("openWindowOnMessage", true).toBool();
        conferencePosition = s.value("conferencePosition", conferencePosition).toBool();
        separateWindow = s.value("separateWindow", separateWindow).toBool();
        dontGroupWindows = s.value("dontGroupWindows", dontGroupWindows).toBool();
        showIdenticons = s.value("showIdenticons", showIdenticons).toBool();

        smileyPack = s.value("smileyPack", smileyPack).toString();
        if (!QFile::exists(smileyPack)) {
            smileyPack = ":/smileys/EmojiOne/emoticons.xml";
        }

        const Style::MainTheme systemTheme =
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
            QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark
#else
            QGuiApplication::palette().color(QPalette::Window).value() < 128
#endif
                ? Style::MainTheme::Dark
                : Style::MainTheme::Light;
        qDebug() << "System theme:" << systemTheme;

        emojiFontPointSize = s.value("emojiFontPointSize", emojiFontPointSize).toInt();
        uiScale = qBound(Style::AutomaticUiScale, s.value("uiScale", uiScale).toInt(), Style::MaximumUiScale);
        firstColumnHandlePos = s.value("firstColumnHandlePos", firstColumnHandlePos).toInt();
        secondColumnHandlePosFromRight =
            s.value("secondColumnHandlePosFromRight", secondColumnHandlePosFromRight).toInt();
        timestampFormat = s.value("timestampFormat", timestampFormat).toString();
        dateFormat = s.value("dateFormat", dateFormat).toString();
        // 精简托盘设置后首次升级默认开启；后续尊重用户手动关闭的选择。
        minimizeToTray = s.value("traySettingsVersion", 0).toInt() < 1
            ? true : s.value("minimizeToTray", true).toBool();
        // 合并旧版的两个开关：任一开启即保留托盘行为，只迁移一次。
        if (s.value("traySettingsVersion", 0).toInt() < 2) {
            minimizeToTray = minimizeToTray || s.value("minimizeOnClose", false).toBool();
        }
        // 托盘图标变色默认关闭（黑色/暗色图标），开启后切换为白色（亮色）图标
        lightTrayIcon = s.value("lightTrayIcon", lightTrayIcon).toBool();
        contactCategoryTabsHidden = s.value("contactCategoryTabsHidden", false).toBool();
        useEmoticons = s.value("useEmoticons", useEmoticons).toBool();
        statusChangeNotificationEnabled =
            s.value("statusChangeNotificationEnabled", statusChangeNotificationEnabled).toBool();
        showConferenceJoinLeaveMessages =
            s.value("showConferenceJoinLeaveMessages", showConferenceJoinLeaveMessages).toBool();
        spellCheckingEnabled = s.value("spellCheckingEnabled", spellCheckingEnabled).toBool();
        themeColor = readThemeColor(s, Style::defaultThemeColor(systemTheme));
        style = s.value("style", style).toString();
        if (style == "") // Default to Fusion if available, otherwise no style
        {
            if (QStyleFactory::keys().contains("Fusion"))
                style = "Fusion";
            else
                style = "None";
        }
        nameColors = true; // 群聊始终使用彩色昵称，兼容旧配置中关闭的状态。
        imageCompression =
            static_cast<Settings::ImageCompressionLevel>(s.value("imageCompression",
                                                                  static_cast<int>(imageCompression))
                                                             .toInt());
        chatMaxWindowSize = s.value("chatMaxWindowSize", chatMaxWindowSize).toInt();
        chatWindowChunkSize = s.value("chatWindowChunkSize", chatWindowChunkSize).toInt();
        hidePostNullSuffix = s.value("hidePostNullSuffix", hidePostNullSuffix).toBool();
    });


    inGroup(s, "Chat", [this, &s] {
        chatMessageFontSize = qBound(8, s.value("chatMessageFontSize", chatMessageFontSize).toInt(), 48);
    });

    inGroup(s, "State", [this, &s] {
        windowGeometry = s.value("windowGeometry", windowGeometry).toByteArray();
        windowState = s.value("windowState", windowState).toByteArray();
        splitterState = s.value("splitterState", splitterState).toByteArray();
        dialogGeometry = s.value("dialogGeometry", dialogGeometry).toByteArray();
        dialogSplitterState = s.value("dialogSplitterState", dialogSplitterState).toByteArray();
        dialogSettingsGeometry =
            s.value("dialogSettingsGeometry", dialogSettingsGeometry).toByteArray();
    });

    inGroup(s, "Audio", [this, &s] {
        inDev = s.value("inDev", inDev).toString();
        audioInDevEnabled = s.value("audioInDevEnabled", audioInDevEnabled).toBool();
        outDev = s.value("outDev", outDev).toString();
        audioOutDevEnabled = s.value("audioOutDevEnabled", audioOutDevEnabled).toBool();
        audioInGainDecibel = s.value("inGain", audioInGainDecibel).toReal();
        audioThreshold = s.value("audioThreshold", audioThreshold).toReal();
        outVolume = s.value("outVolume", outVolume).toInt();
        enableTestSound = s.value("enableTestSound", enableTestSound).toBool();
        audioBitrate = s.value("audioBitrate", audioBitrate).toInt();
    });

    inGroup(s, "Video", [this, &s] {
        videoDev = s.value("videoDev", videoDev).toString();
        camVideoRes = s.value("camVideoRes", camVideoRes).toRect();
        screenRegion = s.value("screenRegion", screenRegion).toRect();
        screenGrabbed = s.value("screenGrabbed", screenGrabbed).toBool();
        camVideoFPS =
            static_cast<float>(s.value("camVideoFPS", static_cast<double>(camVideoFPS)).toReal());
        remoteControlEnabled = s.value("remoteControlEnabled", remoteControlEnabled).toBool();
        remoteControlAuthMode = qBound(0, s.value("remoteControlAuthMode", remoteControlAuthMode).toInt(), 2);
        remoteControlAllowClipboard =
            s.value("remoteControlAllowClipboard", remoteControlAllowClipboard).toBool();
        remoteControlBlockDangerousHotkeys =
            s.value("remoteControlBlockDangerousHotkeys", remoteControlBlockDangerousHotkeys).toBool();
        remoteControlRestoreCamera =
            s.value("remoteControlRestoreCamera", remoteControlRestoreCamera).toBool();
    });

    inGroup(s, "VoiceChanger", [this, &s] {
        auto& o = voiceChangerOptions;
        o.enabled = s.value("enabled", false).toBool();
        o.useModel = s.value("useModel", false).toBool();
        o.managedModel = s.value("managedModel", true).toBool();
        o.referenceId = s.value("referenceId", QStringLiteral("male-1")).toString().toStdString();
        o.quantized = s.value("quantized", true).toBool();
        o.modelDirectory = s.value("modelDirectory").toString().toStdString();
        o.referenceAudio = s.value("referenceAudio").toString().toStdString();
        o.pythonExecutable = s.value("pythonExecutable").toString().toStdString();
        o.mode = static_cast<VoiceChange::Mode>(s.value("mode", 0).toInt());
        o.preset = static_cast<VoiceChange::Preset>(s.value("preset", 0).toInt());
        o.intensity = s.value("intensity", 50).toInt();
        o.pitch = s.value("pitchShift", 0).toInt();
        o.formant = s.value("formantShift", 50).toInt();
        o.jitter = s.value("pitchJitter", 30).toInt();
        o.speed = s.value("speedVariation", 20).toInt();
        o.noise = s.value("noiseInjection", 25).toInt();
        o = o.normalized();
        if (s.value("presetRevision", 0).toInt() < 2 && o.preset != VoiceChange::Preset::Custom
            && o.preset != VoiceChange::Preset::High) {
            const auto preset = VoiceChange::Options::forPreset(o.mode, o.preset);
            o.intensity = preset.intensity;
            o.pitch = preset.pitch;
            o.formant = preset.formant;
            o.jitter = preset.jitter;
            o.noise = preset.noise;
        }
    });

    loaded = true;
}

void Settings::updateProfileData(Profile& profile, const QCommandLineParser* parser, bool newProfile)
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};

    setCurrentProfile(profile.getName());
    saveGlobal();
    loadPersonal(profile, newProfile);
    if (parser != nullptr) {
        applyCommandLineOptions(*parser);
    }
}

/**
 * Verifies that commandline proxy settings are at least reasonable. Does not verify provided IP
 * or hostname addresses are valid. Code duplication with Settings::applyCommandLineOptions, which
 * also verifies arguments, should be removed in a future refactor.
 * @param parser QCommandLineParser instance
 */
bool Settings::verifyProxySettings(const QCommandLineParser& parser)
{
    const QString ipv6SettingString = parser.value("I").toLower();
    const QString lanSettingString = parser.value("L").toLower();
    const QString udpSettingString = parser.value("U").toLower();
    const QString proxySettingString = parser.value("proxy").toLower();
    const QStringList proxySettingStrings = proxySettingString.split(":");

    const QString SOCKS5 = QStringLiteral("socks5");
    const QString HTTP = QStringLiteral("http");
    const QString NONE = QStringLiteral("none");
    const QString ON = QStringLiteral("on");
    const QString OFF = QStringLiteral("off");

    // Check for incompatible settings
    bool activeProxyType = false;

    if (parser.isSet("P")) {
        activeProxyType = proxySettingStrings[0] == SOCKS5 || proxySettingStrings[0] == HTTP;
    }

    if (parser.isSet("I")) {
        if (!(ipv6SettingString == ON || ipv6SettingString == OFF)) {
            qCritical() << "Unable to parse IPv6 setting (-I was" << ipv6SettingString
                        << "but should be on/off).";
            return false;
        }
    }

    if (parser.isSet("U")) {
        if (!(udpSettingString == ON || udpSettingString == OFF)) {
            qCritical() << "Unable to parse UDP setting (-U was" << udpSettingString
                        << "but should be on/off).";
            return false;
        }
    }

    if (parser.isSet("L")) {
        if (!(lanSettingString == ON || lanSettingString == OFF)) {
            qCritical() << "Unable to parse LAN setting (-L was" << lanSettingString
                        << "but should be on/off).";
            return false;
        }
    }
    if (activeProxyType && udpSettingString == ON) {
        qCritical() << "Cannot set UDP on with proxy.";
        return false;
    }

    if (activeProxyType && lanSettingString == ON) {
        qCritical() << "Cannot use LAN discovery with proxy.";
        return false;
    }

    if (lanSettingString == ON && udpSettingString == OFF) {
        qCritical() << "Incompatible UDP/LAN settings: LAN discovery requires UDP.";
        return false;
    }

    if (parser.isSet("P")) {
        if (proxySettingStrings[0] == NONE) {
            // slightly lazy check here, accepting 'NONE[:.*]' is fine since no other
            // arguments will be investigated when proxy settings are applied.
            return true;
        }
        // Since the first argument isn't 'none', verify format of remaining arguments
        if (proxySettingStrings.size() != 3) {
            qCritical() << "Invalid number of proxy arguments (should be 3).";
            return false;
        }

        if (!(proxySettingStrings[0] == SOCKS5 || proxySettingStrings[0] == HTTP)) {
            qCritical() << "Unable to parse proxy type (was" << proxySettingStrings[0]
                        << "but should be SOCKS5/HTTP).";
            return false;
        }

        if (!NetworkUtil::isValidProxyAddress(proxySettingStrings[1])) {
            qCritical() << "Invalid proxy address format";
            return false;
        }

        bool ok;
        const int portNumber = proxySettingStrings[2].toInt(&ok);
        if (!ok) {
            qCritical() << "Invalid port number" << proxySettingStrings[2] << "(must be an integer).";
        }
        if (portNumber < 1 || portNumber > 65535) {
            qCritical() << "Invalid port number range: was" << portNumber << "but should be 1-65535.";
        }
    }
    return true;
}

/**
 * Applies command line options on top of loaded settings. Fails without changes if attempting to
 * apply contradicting settings.
 * @param parser QCommandLineParser instance
 * @return Success indicator (success = true)
 */
bool Settings::applyCommandLineOptions(const QCommandLineParser& parser)
{
    if (!verifyProxySettings(parser)) {
        return false;
    }

    const QString ipv6Setting = parser.value("I").toUpper();
    const QString lanSetting = parser.value("L").toUpper();
    const QString udpSetting = parser.value("U").toUpper();
    const QString proxySettingString = parser.value("proxy").toUpper();
    QStringList proxySettings = proxySettingString.split(":");

    const QString SOCKS5 = QStringLiteral("SOCKS5");
    const QString HTTP = QStringLiteral("HTTP");
    const QString NONE = QStringLiteral("NONE");
    const QString ON = QStringLiteral("ON");
    const QString OFF = QStringLiteral("OFF");

    if (parser.isSet("I")) {
        enableIPv6 = ipv6Setting == ON;
        qDebug() << "Setting IPv6 to" << ipv6Setting;
    }

    if (parser.isSet("P")) {
        qDebug() << "Setting proxy type to" << proxySettings[0];

        quint16 portNumber = 0;
        QString address = "";

        if (proxySettings[0] == NONE) {
            proxyType = ICoreSettings::ProxyType::ptNone;
        } else {
            if (proxySettings[0] == SOCKS5) {
                proxyType = ICoreSettings::ProxyType::ptSOCKS5;
            } else if (proxySettings[0] == HTTP) {
                proxyType = ICoreSettings::ProxyType::ptHTTP;
            } else {
                qCritical() << "Failed to set valid proxy type";
                assert(false); // verifyProxySettings should've made this impossible
            }

            forceTCP = true;
            enableLanDiscovery = false;

            address = proxySettings[1];
            portNumber = static_cast<quint16>(proxySettings[2].toInt());
        }


        proxyAddr = address;
        qDebug() << "Setting proxy address to" << address;
        proxyPort = portNumber;
        qDebug() << "Setting port number to" << portNumber;
    }

    if (parser.isSet("U")) {
        const bool shouldForceTCP = udpSetting == OFF;
        if (!shouldForceTCP && proxyType != ICoreSettings::ProxyType::ptNone) {
            qDebug() << "Cannot use UDP with proxy; disable proxy explicitly with '-P none'.";
        } else {
            forceTCP = shouldForceTCP;
            qDebug() << "Setting UDP" << udpSetting;
        }

        // LANSetting == ON is caught by verifyProxySettings, the OFF check removes needless debug
        if (shouldForceTCP && !(lanSetting == OFF) && enableLanDiscovery) {
            qDebug() << "Cannot perform LAN discovery without UDP; disabling LAN discovery.";
            enableLanDiscovery = false;
        }
    }

    if (parser.isSet("L")) {
        const bool shouldEnableLAN = lanSetting == ON;

        if (shouldEnableLAN && proxyType != ICoreSettings::ProxyType::ptNone) {
            qDebug()
                << "Cannot use LAN discovery with proxy; disable proxy explicitly with '-P none'.";
        } else if (shouldEnableLAN && forceTCP) {
            qDebug() << "Cannot use LAN discovery without UDP; enable UDP explicitly with '-U on'.";
        } else {
            enableLanDiscovery = shouldEnableLAN;
            qDebug() << "Setting LAN Discovery" << lanSetting;
        }
    }
    return true;
}

void Settings::loadPersonal(const Profile& profile, bool newProfile)
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};

    loadedProfile = &profile;
    const QDir dir(paths.getSettingsDirPath());
    QString filePath = dir.filePath(globalSettingsFile);

    // load from a profile specific friend data list if possible
    const QString tmp = dir.filePath(profile.getName() + ".ini");
    const QString tmpBak = tmp + QStringLiteral(".bak");
    if (QFile(tmp).exists()
        || (!newProfile && QFile::exists(tmpBak) && SettingsSerializer::copyFileAtomically(tmpBak, tmp))) {
        filePath = tmp;
    }

    qDebug() << "Loading personal settings from" << filePath;

    SettingsSerializer ps(filePath, profile.getPasskey());
    personalSettingsWritable = ps.load();
    if (!personalSettingsWritable && QFile::exists(filePath)) {
        const QString backupPath = filePath + QStringLiteral(".bak");
        SettingsSerializer backup(backupPath, profile.getPasskey());
        if (backup.load() && SettingsSerializer::copyFileAtomically(backupPath, filePath)) {
            qWarning() << "Recovered unreadable personal settings from backup" << backupPath;
            ps = std::move(backup);
            personalSettingsWritable = true;
        } else {
            qCritical() << "Personal settings could not be read; preserving the original file"
                        << filePath;
        }
    }

    if (!personalSettingsWritable) {
        // Do not interpret an unreadable encrypted file as an empty legacy
        // profile. In particular, do not run schema migration or schedule a
        // save that would replace the user's settings with defaults.
        return;
    }

    inGroup(ps, "Version", [this, &ps, newProfile] {
        const auto defaultVersion = newProfile ? PERSONAL_SETTINGS_VERSION : 0;
        personalSettingsVersion = ps.value("settingsVersion", defaultVersion).toInt();
    });

    auto upgradeSuccess =
        PersonalSettingsUpgrader::doUpgrade(ps, personalSettingsVersion, PERSONAL_SETTINGS_VERSION);
    if (!upgradeSuccess) {
        // 【自定义修复】取消 std::terminate：导入旧版本配置文件时，若个人设置升级失败，
        // 原逻辑会弹窗后立即 std::terminate()，表现为"点登录立刻闪退"。
        // 现在仅告警并回退到当前版本，让程序以默认值正常启动。
        qWarning() << "个人设置升级失败，回退到当前版本继续启动，版本" << personalSettingsVersion << "->"
                   << PERSONAL_SETTINGS_VERSION;
    }
    personalSettingsVersion = PERSONAL_SETTINGS_VERSION;

    inGroup(ps, "Privacy", [this, &ps] {
        typingNotification = ps.value("typingNotification", typingNotification).toBool();
        enableLogging = ps.value("enableLogging", enableLogging).toBool();
        blockList = ps.value("blackList").toString().split('\n');
        mutedConferenceIds = ps.value("mutedConferenceIds").toString().split('\n');
        mutedConferenceIds.removeAll(QString());
        mutedFriendPks = ps.value("mutedFriendPks").toString().split('\n');
        mutedFriendPks.removeAll(QString());
        // 【自定义】自动清理 / 截屏保护
        autoCleanupEnabled = ps.value("autoCleanupEnabled", autoCleanupEnabled).toBool();
        // Retention controls a destructive operation. Never allow a damaged
        // or legacy invalid value to turn the startup cleanup into a full
        // history wipe.
        autoCleanupDays = sanitizeAutoCleanupDays(
            ps.value("autoCleanupDays", kDefaultAutoCleanupDays));
        screenshotProtection = ps.value("screenshotProtection", screenshotProtection).toBool();
        // 【自定义】数据自动备份（默认关闭；目录为空表示用数据目录旁的"备份"文件夹）
        autoBackupEnabled = ps.value("autoBackupEnabled", autoBackupEnabled).toBool();
        autoBackupDir = ps.value("autoBackupDir", autoBackupDir).toString();
        // 【自定义】远程控制协助口令（个人加密设置，不落明文全局配置）
        remoteControlPasscode =
            ps.value("remoteControlPasscode", remoteControlPasscode).toString();
        sharedCabinetEnabled = ps.value("sharedCabinetEnabled", sharedCabinetEnabled).toBool();
        sharedCabinetAllowAllFriends =
            ps.value("sharedCabinetAllowAllFriends", sharedCabinetAllowAllFriends).toBool();
        sharedCabinetAllowUploads =
            ps.value("sharedCabinetAllowUploads", sharedCabinetAllowUploads).toBool();
        sharedCabinetDownloadDir =
            ps.value("sharedCabinetDownloadDir", sharedCabinetDownloadDir).toString();
        sharedCabinetMaxConcurrent =
            qBound(1, ps.value("sharedCabinetMaxConcurrent", sharedCabinetMaxConcurrent).toInt(), 5);
    });

    inGroup(ps, "SharedCabinetEntries", [this, &ps] {
        sharedCabinetEntries.clear();
        const int count = qBound(0, ps.value("count", 0).toInt(), 16);
        for (int i = 0; i < count; ++i) {
            SharedCabinetEntry e;
            e.id = ps.value(QStringLiteral("id%1").arg(i)).toString();
            e.alias = ps.value(QStringLiteral("alias%1").arg(i)).toString();
            e.path = ps.value(QStringLiteral("path%1").arg(i)).toString();
            e.passcode = ps.value(QStringLiteral("passcode%1").arg(i)).toString();
            if (!e.id.isEmpty() && !e.path.isEmpty()) {
                sharedCabinetEntries.append(e);
            }
        }
    });

    inGroup(ps, "ConferenceSharedCabinet", [this, &ps] {
        conferenceSharedCabinetLst.clear();
        const int count = qBound(0, ps.value("count", 0).toInt(), 512);
        for (int i = 0; i < count; ++i) {
            const QString hex = ps.value(QStringLiteral("hex%1").arg(i)).toString();
            if (!hex.isEmpty()) {
                conferenceSharedCabinetLst.insert(QByteArray::fromHex(hex.toUtf8()), true);
            }
        }
    });

    // 【自定义】群邀请跟踪：ConferenceId hex → 已受邀未入群的好友ID 列表
    inGroup(ps, "ConferenceInvites", [this, &ps] {
        conferenceInvitedFriends.clear();
        const int count = ps.value("count", 0).toInt();
        for (int i = 0; i < count; ++i) {
            const QString hex = ps.value(QStringLiteral("hex%1").arg(i)).toString();
            const QStringList idStrs = ps.value(QStringLiteral("ids%1").arg(i)).toString().split(',');
            QVector<int> ids;
            for (const QString& s : idStrs) {
                const int id = s.toInt();
                if (id > 0)
                    ids.append(id);
            }
            if (!hex.isEmpty() && !ids.isEmpty())
                conferenceInvitedFriends[hex] = ids;
        }
    });

    // 仅保存经过双通道核验的身份对应关系，使历史头像在重启后保持一致。
    inGroup(ps, "GroupMemberIdentities", [this, &ps] {
        groupMemberIdentities.clear();
        const int count = qBound(0, ps.value("count", 0).toInt(), 4096);
        for (int i = 0; i < count; ++i) {
            const auto peer = ps.value(QStringLiteral("peer%1").arg(i)).toString();
            const auto identity = ps.value(QStringLiteral("identity%1").arg(i)).toString();
            static const QRegularExpression keyPattern(QStringLiteral("^[0-9A-Fa-f]{64}$"));
            if (keyPattern.match(peer).hasMatch() && keyPattern.match(identity).hasMatch())
                groupMemberIdentities.insert(ToxPk(peer).toString(), ToxPk(identity).toString());
        }
    });

    inGroup(ps, "Friends", [this, &ps] {
        inArray(ps, "Friend", &friendLst, [this, &ps] {
            FriendProp fp{ps.value("addr").toString()};
            fp.alias = ps.value("alias").toString();
            fp.note = ps.value("note").toString();
            fp.chatBackground = ps.value("chatBackground").toString();
            fp.chatLockEnabled = ps.value("chatLockEnabled").toBool();
            fp.chatLockPasswordHash = ps.value("chatLockPasswordHash").toByteArray();
            fp.autoAcceptDir = ps.value("autoAcceptDir").toString();

            if (fp.autoAcceptDir == "")
                fp.autoAcceptDir = ps.value("autoAccept").toString();

            fp.autoAcceptCall =
                Settings::AutoAcceptCallFlags(QFlag(ps.value("autoAcceptCall", 0).toInt()));
            fp.autoConferenceInvite = ps.value("autoConferenceInvite").toBool();
            fp.remoteControlTrusted = ps.value("remoteControlTrusted").toBool();
            fp.sharedCabinetAllowed = ps.value("sharedCabinetAllowed").toBool();
            fp.circleID = ps.value("circle", -1).toInt();

            if (getEnableLogging())
                fp.activity = ps.value("activity", QDateTime()).toDateTime();
            friendLst.insert(ToxPk(fp.addr.mid(0, ToxPk::numHexChars)).getByteArray(), fp);
        });
    });

    // 读取群组本地别名表
    inGroup(ps, "Conferences", [this, &ps] {
        inArray(ps, "Conference", &conferenceAliasLst, [this, &ps] {
            QByteArray id = QByteArray::fromHex(ps.value("id").toString().toLatin1());
            QString alias = ps.value("alias").toString();
            conferenceAliasLst.insert(id, alias);
            // 兼容：旧配置可能没有 circle，默认为 -1
            int circleVal = ps.value("circle", -1).toInt();
            if (circleVal >= 0) {
                conferenceCircleLst.insert(id, circleVal);
            }
            // 群自定义聊天背景
            QString chatBg = ps.value("chatBackground").toString();
            if (!chatBg.isEmpty()) {
                conferenceChatBgLst.insert(id, chatBg);
            }
        });
    });

    inGroup(ps, "Requests", [this, &ps] {
        inArray(ps, "Request", &friendRequests, [this, &ps] {
            Request request;
            request.address = ps.value("addr").toString();
            request.message = ps.value("message").toString();
            request.read = ps.value("read").toBool();
            friendRequests.push_back(request);
        });
    });

    inGroup(ps, "GUI", [this, &ps] {
        compactLayout = ps.value("compactLayout", compactLayout).toBool();
        sortingMode = static_cast<FriendListSortingMode>(
            ps.value("friendSortingMethod", static_cast<int>(sortingMode)).toInt());
        // 【自定义修改】主题色改为每账号独立：优先读个人配置，缺省回退到当前(全局)值
        // 这样老用户首次升级时会继承原全局主题，之后各账号可各自设置、多开互不串色
        themeColor = readThemeColor(ps, themeColor);
        style = ps.value("style", style).toString();
        stylePreference =
            static_cast<StyleType>(ps.value("stylePreference", static_cast<int>(stylePreference)).toInt());
        chatDisplayStyle =
            static_cast<ChatDisplayStyle>(ps.value("chatDisplayStyle", static_cast<int>(chatDisplayStyle)).toInt());
        chatLayoutStyle =
            static_cast<ChatLayoutStyle>(ps.value("chatLayoutStyle", static_cast<int>(chatLayoutStyle)).toInt());
        sidebarCollapsed = ps.value("sidebarCollapsed", sidebarCollapsed).toBool();
        // 【自定义】气泡背景色（空 = 使用主题默认）
        {
            const QString incoming = ps.value("bubbleIncomingColor").toString();
            bubbleIncomingColor = incoming.isEmpty() ? QColor() : QColor(incoming);
            const QString outgoing = ps.value("bubbleOutgoingColor").toString();
            bubbleOutgoingColor = outgoing.isEmpty() ? QColor() : QColor(outgoing);
        }
        // 【自定义】气泡文字颜色（空 = 使用主题默认）
        {
            const QString inTxt = ps.value("bubbleIncomingTextColor").toString();
            bubbleIncomingTextColor = inTxt.isEmpty() ? QColor() : QColor(inTxt);
            const QString outTxt = ps.value("bubbleOutgoingTextColor").toString();
            bubbleOutgoingTextColor = outTxt.isEmpty() ? QColor() : QColor(outTxt);
        }
        // 【自定义】自动接收图片（默认开启）
        autoAcceptImages = ps.value("autoAcceptImages", autoAcceptImages).toBool();
        // 【自定义】每账号的界面偏好
        globalHotkeyEnabled = ps.value("globalHotkeyEnabled", globalHotkeyEnabled).toBool();
        ctrlEnterToSend = ps.value("ctrlEnterToSend", ctrlEnterToSend).toBool();
        chatBackground = ps.value("chatBackground", chatBackground).toString();
        globalFriendChatBackground = ps.value("globalFriendChatBackground", globalFriendChatBackground).toString();
        globalGroupChatBackground = ps.value("globalGroupChatBackground", globalGroupChatBackground).toString();
        autoThemeEnabled = ps.value("autoThemeEnabled", autoThemeEnabled).toBool();
        autoThemeFollowSystem = ps.value("autoThemeFollowSystem", autoThemeFollowSystem).toBool();
        autoThemeDarkStart = ps.value("autoThemeDarkStart", autoThemeDarkStart).toString();
        autoThemeDarkEnd = ps.value("autoThemeDarkEnd", autoThemeDarkEnd).toString();
    });

    inGroup(ps, "Proxy", [this, &ps] {
        proxyType = static_cast<ProxyType>(ps.value("proxyType", static_cast<int>(proxyType)).toInt());
        proxyType = fixInvalidProxyType(proxyType);
        proxyAddr = ps.value("proxyAddr", proxyAddr).toString();
        proxyPort = static_cast<quint16>(ps.value("proxyPort", proxyPort).toUInt());
    });

    inGroup(ps, "Circles", [this, &ps] {
        inArray(ps, "Circle", &circleLst, [this, &ps] {
            CircleProp cp;
            cp.name = ps.value("name").toString();
            const int scope = ps.value("scope", 0).toInt();
            cp.scope = scope >= 0 && scope <= 2 ? static_cast<CircleScope>(scope) : CircleScope::Unassigned;
            cp.family = ps.value("family").toString();
            if (cp.family.isEmpty()) cp.family = QUuid::createUuid().toString(QUuid::WithoutBraces);
            cp.expanded = ps.value("expanded", cp.expanded).toBool();
            circleLst.push_back(cp);
        });
    });
    normalizeCircleScopes();
}

void Settings::resetToDefault()
{
    // To stop saving
    loaded = false;

    // Remove file with profile settings
    const QDir dir(paths.getSettingsDirPath());
    const QString localPath = dir.filePath(loadedProfile->getName() + ".ini");
    QFile local(localPath);
    if (local.exists())
        local.remove();
}

/**
 * @brief Asynchronous, saves the global settings.
 */
void Settings::saveGlobal()
{
    if (QThread::currentThread() != settingsThread)
        return (void)QMetaObject::invokeMethod(this, "saveGlobal");

    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    if (!loaded)
        return;

    const QString path = paths.getSettingsDirPath() + globalSettingsFile;
    qDebug() << "Saving global settings at" << path;

    QSettings s(path, QSettings::IniFormat);

    s.clear();

    inGroup(s, "VoiceChanger", [this, &s] {
        const auto& o = voiceChangerOptions;
        s.setValue("presetRevision", 2);
        s.setValue("enabled", o.enabled);
        s.setValue("useModel", o.useModel); s.setValue("quantized", o.quantized);
        s.setValue("managedModel", o.managedModel);s.setValue("referenceId",QString::fromStdString(o.referenceId));
        s.setValue("modelDirectory", QString::fromStdString(o.modelDirectory));
        s.setValue("referenceAudio", QString::fromStdString(o.referenceAudio));
        s.setValue("pythonExecutable", QString::fromStdString(o.pythonExecutable));
        s.setValue("mode", static_cast<int>(o.mode));
        s.setValue("preset", static_cast<int>(o.preset));
        s.setValue("intensity", o.intensity); s.setValue("pitchShift", o.pitch);
        s.setValue("formantShift", o.formant); s.setValue("pitchJitter", o.jitter);
        s.setValue("speedVariation", o.speed); s.setValue("noiseInjection", o.noise);
    });

    inGroup(s, "Diagnostics", [this, &s] {
        s.setValue("toxcoreLogLevel", toxcoreLogLevel);
    });

    inGroup(s, "Login", [this, &s] { //
        s.setValue("autoLogin", autoLogin);
    });

    // 保存每个好友的阅后即焚设置
    inGroup(s, "DisappearingMessages", [this, &s] {
        s.setValue("count", static_cast<int>(disappearingMsgMap.size()));
        int i = 0;
        for (auto it = disappearingMsgMap.begin(); it != disappearingMsgMap.end(); ++it, ++i) {
            s.setValue(QStringLiteral("fid%1").arg(i), it.key());
            s.setValue(QStringLiteral("en%1").arg(i), it.value().enabled);
            s.setValue(QStringLiteral("ar%1").arg(i), it.value().afterRead);
            s.setValue(QStringLiteral("as%1").arg(i), it.value().afterSend);
            s.setValue(QStringLiteral("tm%1").arg(i), it.value().timerMinutes);
        }
    });

    inGroup(s, "General", [this, &s] {
        s.setValue("translation", translation);
        s.remove("showSystemTray");
        s.remove("autostartInTray");
        s.remove("closeToTray");
        s.setValue("currentProfile", currentProfile);
        s.setValue("autoAwayTime", autoAwayTime);
        s.setValue("checkUpdates", checkUpdates);
        s.remove("notifySound");
        s.setValue("notifyHide", notifyHide);
        s.remove("busySound");
        s.setValue("autoSaveEnabled", autoSaveEnabled);
        s.setValue("autoAcceptMaxSize", static_cast<qlonglong>(autoAcceptMaxSize));
        s.setValue("globalAutoAcceptDir", globalAutoAcceptDir);
        s.setValue("stylePreference", static_cast<int>(stylePreference));
        s.setValue("chatDisplayStyle", static_cast<int>(chatDisplayStyle));
        s.setValue("chatLayoutStyle", static_cast<int>(chatLayoutStyle));
        s.setValue("sidebarCollapsed", sidebarCollapsed);
        s.setValue("friendPanelWidth", friendPanelWidth);
    });

    inGroup(s, "Advanced", [this, &s] {
        s.setValue("makeToxPortable", paths.isPortable());
        s.setValue("enableIPv6", enableIPv6);
        s.setValue("forceTCP", forceTCP);
        s.setValue("enableTcpRelay", enableTcpRelay);  // 保存中继开关
        s.setValue("enableLanDiscovery", enableLanDiscovery);
        s.setValue("dbSyncType", static_cast<int>(dbSyncType));
    });

    inGroup(s, "Widgets", [this, &s] {
        const QList<QString> widgetNames = widgetSettings.keys();
        for (const QString& name : widgetNames)
            s.setValue(name, widgetSettings.value(name));
    });

    inGroup(s, "GUI", [this, &s] {
        s.remove("showWindow");
        s.setValue("notify", notify);
        s.setValue("unreadFriendsOnTop", unreadFriendsOnTop);
        s.setValue("incomingCallSound", incomingCallSound);
        s.setValue("openWindowOnMessage", showWindow);
        s.setValue("messageNotificationVersion", 1);
        s.remove("desktopNotify");
        s.remove("notifySystemBackend");
        s.remove("conferenceAlwaysNotify");
        s.setValue("separateWindow", separateWindow);
        s.setValue("dontGroupWindows", dontGroupWindows);
        s.setValue("conferencePosition", conferencePosition);
        s.setValue("showIdenticons", showIdenticons);

        s.setValue("smileyPack", smileyPack);
        s.setValue("emojiFontPointSize", emojiFontPointSize);
        s.setValue("uiScale", uiScale);
        s.setValue("firstColumnHandlePos", firstColumnHandlePos);
        s.setValue("secondColumnHandlePosFromRight", secondColumnHandlePosFromRight);
        s.setValue("timestampFormat", timestampFormat);
        s.setValue("dateFormat", dateFormat);
        s.remove("minimizeOnClose");
        s.setValue("minimizeToTray", minimizeToTray);
        s.setValue("contactCategoryTabsHidden", contactCategoryTabsHidden);
        s.setValue("traySettingsVersion", 2);
        s.setValue("lightTrayIcon", lightTrayIcon);
        s.setValue("useEmoticons", useEmoticons);
        s.setValue("themeColor", themeColor);
        s.setValue("themeCatalogVersion", kThemeCatalogVersion);
        s.setValue("style", style);
        s.setValue("nameColors", nameColors);
        s.remove("imagePreview");
        s.setValue("imageCompression", static_cast<int>(imageCompression));
        s.setValue("chatMaxWindowSize", chatMaxWindowSize);
        s.setValue("chatWindowChunkSize", chatWindowChunkSize);

        s.setValue("statusChangeNotificationEnabled", statusChangeNotificationEnabled);
        s.setValue("showConferenceJoinLeaveMessages", showConferenceJoinLeaveMessages);
        s.setValue("spellCheckingEnabled", spellCheckingEnabled);
        s.setValue("hidePostNullSuffix", hidePostNullSuffix);
    });

    inGroup(s, "Chat", [this, &s] {
        s.remove("chatMessageFont");
        s.setValue("chatMessageFontSize", chatMessageFontSize);
    });

    inGroup(s, "State", [this, &s] {
        s.setValue("windowGeometry", windowGeometry);
        s.setValue("windowState", windowState);
        s.setValue("splitterState", splitterState);
        s.setValue("dialogGeometry", dialogGeometry);
        s.setValue("dialogSplitterState", dialogSplitterState);
        s.setValue("dialogSettingsGeometry", dialogSettingsGeometry);
    });

    inGroup(s, "Audio", [this, &s] {
        s.setValue("inDev", inDev);
        s.setValue("audioInDevEnabled", audioInDevEnabled);
        s.setValue("outDev", outDev);
        s.setValue("audioOutDevEnabled", audioOutDevEnabled);
        s.setValue("inGain", audioInGainDecibel);
        s.setValue("audioThreshold", audioThreshold);
        s.setValue("outVolume", outVolume);
        s.setValue("enableTestSound", enableTestSound);
        s.setValue("audioBitrate", audioBitrate);
    });

    inGroup(s, "Video", [this, &s] {
        s.setValue("videoDev", videoDev);
        s.setValue("camVideoRes", camVideoRes);
        s.setValue("camVideoFPS", camVideoFPS);
        s.setValue("screenRegion", screenRegion);
        s.setValue("screenGrabbed", screenGrabbed);
        s.setValue("remoteControlEnabled", remoteControlEnabled);
        s.setValue("remoteControlAuthMode", remoteControlAuthMode);
        s.setValue("remoteControlAllowClipboard", remoteControlAllowClipboard);
        s.setValue("remoteControlBlockDangerousHotkeys", remoteControlBlockDangerousHotkeys);
        s.setValue("remoteControlRestoreCamera", remoteControlRestoreCamera);
    });

    inGroup(s, "Version", [this, &s] { //
        s.setValue("settingsVersion", globalSettingsVersion);
    });
}

/**
 * @brief Asynchronous, saves the profile.
 */
void Settings::savePersonal()
{
    if (loadedProfile == nullptr) {
        qDebug() << "Could not save personal settings because there is no active profile";
        return;
    }
    QMetaObject::invokeMethod(this, "savePersonal", Q_ARG(QString, loadedProfile->getName()),
                              Q_ARG(const ToxEncrypt*, loadedProfile->getPasskey()));
}

void Settings::savePersonal(QString profileName, const ToxEncrypt* passkey)
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    if (!loaded)
        return;

    if (!personalSettingsWritable) {
        qWarning() << "Skipping personal settings save because the existing file was unreadable";
        return;
    }

    const QString path = paths.getSettingsDirPath() + profileName + ".ini";

    qDebug() << "Saving personal settings at" << path;

    SettingsSerializer ps(path, passkey);
    inGroup(ps, "GroupMemberIdentities", [this, &ps] {
        ps.setValue("count", groupMemberIdentities.size());
        int i = 0;
        for (auto it = groupMemberIdentities.constBegin(); it != groupMemberIdentities.constEnd(); ++it, ++i) {
            ps.setValue(QStringLiteral("peer%1").arg(i), it.key());
            ps.setValue(QStringLiteral("identity%1").arg(i), it.value());
        }
    });
    inGroup(ps, "Friends", [this, &ps] {
        inArray(ps, "Friend", friendLst, [this, &ps](const FriendProp& frnd) {
            ps.setValue("addr", frnd.addr);
            ps.setValue("alias", frnd.alias);
            ps.setValue("note", frnd.note);
            ps.setValue("chatBackground", frnd.chatBackground);
            ps.setValue("chatLockEnabled", frnd.chatLockEnabled);
            ps.setValue("chatLockPasswordHash", frnd.chatLockPasswordHash);
            ps.setValue("autoAcceptDir", frnd.autoAcceptDir);
            ps.setValue("autoAcceptCall", static_cast<int>(frnd.autoAcceptCall));
            ps.setValue("autoConferenceInvite", frnd.autoConferenceInvite);
            ps.setValue("remoteControlTrusted", frnd.remoteControlTrusted);
            ps.setValue("sharedCabinetAllowed", frnd.sharedCabinetAllowed);
            ps.setValue("circle", frnd.circleID);

            if (getEnableLogging())
                ps.setValue("activity", frnd.activity);
        });
    });

    // 保存群组本地别名表（ConferenceId hex -> alias）及圈子
    inGroup(ps, "Conferences", [this, &ps] {
        // 合并所有有别名、圈子、通知音、背景的群组ID
        QSet<QByteArray> allIds;
        for (auto it = conferenceAliasLst.begin(); it != conferenceAliasLst.end(); ++it)
            allIds.insert(it.key());
        for (auto it = conferenceCircleLst.begin(); it != conferenceCircleLst.end(); ++it)
            allIds.insert(it.key());
        for (auto it = conferenceChatBgLst.begin(); it != conferenceChatBgLst.end(); ++it)
            allIds.insert(it.key());

        qsizetype index = 0;
        ps.beginWriteArray("Conference", allIds.size());
        for (const QByteArray& id : allIds) {
            ps.setArrayIndex(index);
            ps.setValue("id", QString::fromLatin1(id.toHex()));
            auto aliasIt = conferenceAliasLst.find(id);
            if (aliasIt != conferenceAliasLst.end() && !aliasIt.value().isEmpty()) {
                ps.setValue("alias", aliasIt.value());
            }
            auto circleIt = conferenceCircleLst.find(id);
            if (circleIt != conferenceCircleLst.end() && circleIt.value() >= 0) {
                ps.setValue("circle", circleIt.value());
            }
            auto bgIt = conferenceChatBgLst.find(id);
            if (bgIt != conferenceChatBgLst.end() && !bgIt.value().isEmpty()) {
                ps.setValue("chatBackground", bgIt.value());
            }
            ++index;
        }
        ps.endArray();
    });

    inGroup(ps, "Requests", [this, &ps] {
        inArray(ps, "Request", friendRequests, [&ps](const Request& request) {
            ps.setValue("addr", request.address);
            ps.setValue("message", request.message);
            ps.setValue("read", request.read);
        });
    });

    inGroup(ps, "GUI", [this, &ps] {
        ps.setValue("compactLayout", compactLayout);
        ps.setValue("friendSortingMethod", static_cast<int>(sortingMode));
        // 【自定义修改】主题色/风格随账号保存，实现每账号独立主题
        ps.setValue("themeColor", themeColor);
        ps.setValue("themeCatalogVersion", kThemeCatalogVersion);
        ps.setValue("style", style);
        ps.setValue("stylePreference", static_cast<int>(stylePreference));
        ps.setValue("chatDisplayStyle", static_cast<int>(chatDisplayStyle));
        ps.setValue("chatLayoutStyle", static_cast<int>(chatLayoutStyle));
        ps.setValue("sidebarCollapsed", sidebarCollapsed);
        // 【自定义】气泡背景色（空 = 使用主题默认）
        ps.setValue("bubbleIncomingColor",
                    bubbleIncomingColor.isValid() ? bubbleIncomingColor.name() : QString());
        ps.setValue("bubbleOutgoingColor",
                    bubbleOutgoingColor.isValid() ? bubbleOutgoingColor.name() : QString());
        // 【自定义】气泡文字颜色（空 = 使用主题默认）
        ps.setValue("bubbleIncomingTextColor",
                    bubbleIncomingTextColor.isValid() ? bubbleIncomingTextColor.name() : QString());
        ps.setValue("bubbleOutgoingTextColor",
                    bubbleOutgoingTextColor.isValid() ? bubbleOutgoingTextColor.name() : QString());
        // 【自定义】自动接收图片
        ps.setValue("autoAcceptImages", autoAcceptImages);
        // 【自定义】每账号的界面偏好
        ps.setValue("globalHotkeyEnabled", globalHotkeyEnabled);
        ps.setValue("ctrlEnterToSend", ctrlEnterToSend);
        ps.setValue("chatBackground", chatBackground);
        ps.setValue("globalFriendChatBackground", globalFriendChatBackground);
        ps.setValue("globalGroupChatBackground", globalGroupChatBackground);
        ps.setValue("autoThemeEnabled", autoThemeEnabled);
        ps.setValue("autoThemeFollowSystem", autoThemeFollowSystem);
        ps.setValue("autoThemeDarkStart", autoThemeDarkStart);
        ps.setValue("autoThemeDarkEnd", autoThemeDarkEnd);
    });

    inGroup(ps, "Proxy", [this, &ps] {
        ps.setValue("proxyType", static_cast<int>(proxyType));
        ps.setValue("proxyAddr", proxyAddr);
        ps.setValue("proxyPort", proxyPort);
    });

    inGroup(ps, "Circles", [this, &ps] {
        inArray(ps, "Circle", circleLst, [&ps](const CircleProp& circle) {
            ps.setValue("name", circle.name);
            ps.setValue("expanded", circle.expanded);
            ps.setValue("scope", static_cast<int>(circle.scope));
            ps.setValue("family", circle.family);
        });
    });

    inGroup(ps, "Privacy", [this, &ps] {
        ps.setValue("typingNotification", typingNotification);
        ps.setValue("enableLogging", enableLogging);
        ps.setValue("blackList", blockList.join('\n'));
        ps.setValue("mutedConferenceIds", mutedConferenceIds.join('\n'));
        ps.setValue("mutedFriendPks", mutedFriendPks.join('\n'));
        ps.setValue("autoCleanupEnabled", autoCleanupEnabled);
        ps.setValue("autoCleanupDays", autoCleanupDays);
        ps.setValue("screenshotProtection", screenshotProtection);
        ps.setValue("autoBackupEnabled", autoBackupEnabled);
        ps.setValue("autoBackupDir", autoBackupDir);
        ps.setValue("remoteControlPasscode", remoteControlPasscode);
        ps.setValue("sharedCabinetEnabled", sharedCabinetEnabled);
        ps.setValue("sharedCabinetAllowAllFriends", sharedCabinetAllowAllFriends);
        ps.setValue("sharedCabinetAllowUploads", sharedCabinetAllowUploads);
        ps.setValue("sharedCabinetDownloadDir", sharedCabinetDownloadDir);
        ps.setValue("sharedCabinetMaxConcurrent", sharedCabinetMaxConcurrent);
    });

    inGroup(ps, "SharedCabinetEntries", [this, &ps] {
        const int count = qMin(sharedCabinetEntries.size(), 16);
        ps.setValue("count", count);
        for (int i = 0; i < count; ++i) {
            const auto& e = sharedCabinetEntries.at(i);
            ps.setValue(QStringLiteral("id%1").arg(i), e.id);
            ps.setValue(QStringLiteral("alias%1").arg(i), e.alias);
            ps.setValue(QStringLiteral("path%1").arg(i), e.path);
            ps.setValue(QStringLiteral("passcode%1").arg(i), e.passcode);
        }
    });

    inGroup(ps, "ConferenceSharedCabinet", [this, &ps] {
        QStringList enabledHexes;
        for (auto it = conferenceSharedCabinetLst.constBegin();
             it != conferenceSharedCabinetLst.constEnd(); ++it) {
            if (it.value()) {
                enabledHexes.append(QString::fromUtf8(it.key().toHex()));
            }
        }
        ps.setValue("count", static_cast<int>(enabledHexes.size()));
        for (int i = 0; i < enabledHexes.size(); ++i) {
            ps.setValue(QStringLiteral("hex%1").arg(i), enabledHexes.at(i));
        }
    });

    // 【自定义】群邀请跟踪
    inGroup(ps, "ConferenceInvites", [this, &ps] {
        ps.setValue("count", static_cast<int>(conferenceInvitedFriends.size()));
        int i = 0;
        for (auto it = conferenceInvitedFriends.begin(); it != conferenceInvitedFriends.end(); ++it, ++i) {
            ps.setValue(QStringLiteral("hex%1").arg(i), it.key());
            QStringList ids;
            for (int id : it.value())
                ids.append(QString::number(id));
            ps.setValue(QStringLiteral("ids%1").arg(i), ids.join(','));
        }
    });

    inGroup(ps, "Version", [this, &ps] { //
        ps.setValue("settingsVersion", personalSettingsVersion);
    });
    const QString backupPath = path + QStringLiteral(".bak");
    if (QFile::exists(path) && !SettingsSerializer::copyFileAtomically(path, backupPath)) {
        qCritical() << "Skipping personal settings save because its backup could not be created";
        return;
    }
    if (!ps.save()) {
        qCritical() << "Failed to save personal settings" << path;
    }
}

uint32_t Settings::makeProfileId(const QString& profile)
{
    const QByteArray data = QCryptographicHash::hash(profile.toUtf8(), QCryptographicHash::Md5);
    const auto* dwords = reinterpret_cast<const uint32_t*>(data.constData());
    return dwords[0] ^ dwords[1] ^ dwords[2] ^ dwords[3];
}

Paths& Settings::getPaths()
{
    return paths;
}

const Paths& Settings::getPaths() const
{
    return paths;
}

bool Settings::getEnableTestSound() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return enableTestSound;
}

void Settings::setEnableTestSound(bool newValue)
{
    if (setVal(enableTestSound, newValue)) {
        emit enableTestSoundChanged(newValue);
    }
}

bool Settings::getEnableIPv6() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return enableIPv6;
}

void Settings::setEnableIPv6(bool enabled)
{
    if (setVal(enableIPv6, enabled)) {
        emit enableIPv6Changed(enabled);
    }
}

bool Settings::getMakeToxPortable() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return paths.isPortable();
}

void Settings::setMakeToxPortable(bool newValue)
{
    bool changed = false;
    {
        const QMutexLocker<QRecursiveMutex> locker{&bigLock};
        const auto oldSettingsPath = paths.getSettingsDirPath() + globalSettingsFile;
        changed = paths.setPortable(newValue);
        if (changed) {
            QFile(oldSettingsPath).remove();
            saveGlobal();
            emit makeToxPortableChanged(newValue);
        }
    }
}

bool Settings::getAutorun() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};

#ifdef QTOX_PLATFORM_EXT
    return Platform::getAutorun(*this);
#else
    return false;
#endif
}

void Settings::setAutorun(bool newValue)
{
#ifdef QTOX_PLATFORM_EXT
    const bool autorun = Platform::getAutorun(*this);

    if (newValue != autorun) {
        Platform::setAutorun(*this, newValue);
        emit autorunChanged(autorun);
    }
#else
    std::ignore = newValue;
#endif
}



QString Settings::getStyle() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return style;
}

void Settings::setStyle(const QString& newStyle)
{
    if (setVal(style, newStyle)) {
        emit styleChanged(style);
    }
}

bool Settings::getShowSystemTray() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return minimizeToTray;
}

void Settings::setShowSystemTray(bool newValue)
{
    setMinimizeToTray(newValue);
}

void Settings::setUseEmoticons(bool newValue)
{
    if (setVal(useEmoticons, newValue)) {
        emit useEmoticonsChanged(newValue);
    }
}

bool Settings::getUseEmoticons() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return useEmoticons;
}

void Settings::setAutoSaveEnabled(bool newValue)
{
    if (setVal(autoSaveEnabled, newValue)) {
        emit autoSaveEnabledChanged(newValue);
    }
}

bool Settings::getAutoSaveEnabled() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return autoSaveEnabled;
}








bool Settings::getMinimizeToTray() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return minimizeToTray;
}

void Settings::setMinimizeToTray(bool newValue)
{
    if (setVal(minimizeToTray, newValue)) {
        emit minimizeToTrayChanged(newValue);
        emit showSystemTrayChanged(newValue);
    }
}

bool Settings::getLightTrayIcon() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return lightTrayIcon;
}

void Settings::setLightTrayIcon(bool newValue)
{
    if (setVal(lightTrayIcon, newValue)) {
        emit lightTrayIconChanged(newValue);
    }
}

bool Settings::getContactCategoryTabsHidden() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return contactCategoryTabsHidden;
}

void Settings::setContactCategoryTabsHidden(bool hidden)
{
    if (setVal(contactCategoryTabsHidden, hidden)) emit contactCategoryTabsHiddenChanged(hidden);
}

bool Settings::getStatusChangeNotificationEnabled() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return statusChangeNotificationEnabled;
}

void Settings::setStatusChangeNotificationEnabled(bool newValue)
{
    if (setVal(statusChangeNotificationEnabled, newValue)) {
        emit statusChangeNotificationEnabledChanged(newValue);
    }
}

bool Settings::getShowConferenceJoinLeaveMessages() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return showConferenceJoinLeaveMessages;
}

void Settings::setShowConferenceJoinLeaveMessages(bool newValue)
{
    if (setVal(showConferenceJoinLeaveMessages, newValue)) {
        emit showConferenceJoinLeaveMessagesChanged(newValue);
    }
}

bool Settings::getSpellCheckingEnabled() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return spellCheckingEnabled;
}

void Settings::setSpellCheckingEnabled(bool newValue)
{
    if (setVal(spellCheckingEnabled, newValue)) {
        emit spellCheckingEnabledChanged(newValue);
    }
}

bool Settings::getNotifySound() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return notify;
}

void Settings::setNotifySound(bool newValue)
{
    setNotify(newValue);
}

bool Settings::getNotifyHide() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return notifyHide;
}

void Settings::setNotifyHide(bool newValue)
{
    if (setVal(notifyHide, newValue)) {
        emit notifyHideChanged(newValue);
    }
}

bool Settings::getBusySound() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return true;
}

void Settings::setBusySound(bool newValue)
{
    Q_UNUSED(newValue) // 已合并为固定策略，不再保留独立开关。
}

bool Settings::getConferenceAlwaysNotify() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return true;
}

void Settings::setConferenceAlwaysNotify(bool newValue)
{
    Q_UNUSED(newValue) // 已合并为固定策略，不再保留独立开关。
}

QString Settings::getTranslationInUse() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return translationInUse;
}

QString Settings::getTranslation() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return translation;
}

/**
 * @brief 设置界面语言（已停用：语言固定为简体中文）
 * @note 设置页已移除语言下拉框，正常流程不会走到这里。
 *       保留函数只为维持 Q_PROPERTY 的 WRITE 接口不被破坏；
 *       任何传入值都会被忽略并纠正回 zh_CN —— 即使有残留调用点
 *       （例如将来误加的代码）也无法把界面改成别的语言。
 */
void Settings::setTranslation(const QString& newValue)
{
    Q_UNUSED(newValue)
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    if (translation == kFixedTranslation && translationInUse == kFixedTranslation) {
        return;
    }
    translation = kFixedTranslation;
    translationInUse = kFixedTranslation;
    emit translationChanged(kFixedTranslation);
}

bool Settings::getForceTCP() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return forceTCP;
}

void Settings::setForceTCP(bool enabled)
{
    if (setVal(forceTCP, enabled)) {
        emit forceTCPChanged(enabled);
    }
}

bool Settings::getEnableTCPRelay() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return enableTcpRelay;
}

void Settings::setEnableTCPRelay(bool enabled)
{
    if (setVal(enableTcpRelay, enabled)) {
        emit enableTCPRelayChanged(enabled);
    }
}

bool Settings::getEnableLanDiscovery() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return enableLanDiscovery;
}

void Settings::setEnableLanDiscovery(bool enabled)
{
    if (setVal(enableLanDiscovery, enabled)) {
        emit enableLanDiscoveryChanged(enabled);
    }
}

QNetworkProxy Settings::getProxy() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};

    QNetworkProxy proxy;
    switch (Settings::getProxyType()) {
    case ProxyType::ptNone:
        proxy.setType(QNetworkProxy::NoProxy);
        break;
    case ProxyType::ptSOCKS5:
        proxy.setType(QNetworkProxy::Socks5Proxy);
        break;
    case ProxyType::ptHTTP:
        proxy.setType(QNetworkProxy::HttpProxy);
        break;
    default:
        proxy.setType(QNetworkProxy::NoProxy);
        qWarning() << "Invalid proxy type, setting to NoProxy";
        break;
    }

    proxy.setHostName(Settings::getProxyAddr());
    proxy.setPort(Settings::getProxyPort());
    return proxy;
}

Settings::ProxyType Settings::getProxyType() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return proxyType;
}

void Settings::setProxyType(ProxyType newValue)
{
    if (setVal(proxyType, newValue)) {
        emit proxyTypeChanged(newValue);
    }
}

QString Settings::getProxyAddr() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return proxyAddr;
}

void Settings::setProxyAddr(const QString& address)
{
    if (setVal(proxyAddr, address)) {
        emit proxyAddressChanged(address);
    }
}

quint16 Settings::getProxyPort() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return proxyPort;
}

void Settings::setProxyPort(quint16 port)
{
    if (setVal(proxyPort, port)) {
        emit proxyPortChanged(port);
    }
}

QString Settings::getCurrentProfile() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return currentProfile;
}

uint32_t Settings::getCurrentProfileId() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return currentProfileId;
}

void Settings::setCurrentProfile(const QString& profile)
{
    bool updated = false;
    uint32_t newProfileId = 0;
    {
        const QMutexLocker<QRecursiveMutex> locker{&bigLock};

        if (profile != currentProfile) {
            currentProfile = profile;
            currentProfileId = makeProfileId(currentProfile);
            newProfileId = currentProfileId;
            updated = true;
        }
    }
    if (updated) {
        emit currentProfileIdChanged(newProfileId);
    }
}

bool Settings::getEnableLogging() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return enableLogging;
}

void Settings::setEnableLogging(bool newValue)
{
    if (setVal(enableLogging, newValue)) {
        emit enableLoggingChanged(newValue);
    }
}

int Settings::getAutoAwayTime() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return autoAwayTime;
}

/**
 * @brief Sets how long the user may stay idle, before online status is set to "away".
 * @param[in] newValue  the user idle duration in minutes
 * @note Values < 0 default to 10 minutes.
 */
void Settings::setAutoAwayTime(int newValue)
{
    if (newValue < 0) {
        newValue = 10;
    }

    if (setVal(autoAwayTime, newValue)) {
        emit autoAwayTimeChanged(newValue);
    }
}

QString Settings::getAutoAcceptDir(const ToxPk& id) const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};

    auto it = friendLst.find(id.getByteArray());
    if (it != friendLst.end())
        return it->autoAcceptDir;

    return {};
}

void Settings::setAutoAcceptDir(const ToxPk& id, const QString& dir)
{
    bool updated = false;
    {
        const QMutexLocker<QRecursiveMutex> locker{&bigLock};

        auto& frnd = getOrInsertFriendPropRef(id);

        if (frnd.autoAcceptDir != dir) {
            frnd.autoAcceptDir = dir;
            updated = true;
        }
    }
    if (updated) {
        emit autoAcceptDirChanged(id, dir);
        requestSave();
    }
}

Settings::AutoAcceptCallFlags Settings::getAutoAcceptCall(const ToxPk& id) const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};

    auto it = friendLst.find(id.getByteArray());
    if (it != friendLst.end())
        return it->autoAcceptCall;

    return {};
}

void Settings::setAutoAcceptCall(const ToxPk& id, AutoAcceptCallFlags accept)
{
    bool updated = false;
    {
        const QMutexLocker<QRecursiveMutex> locker{&bigLock};

        auto& frnd = getOrInsertFriendPropRef(id);

        if (frnd.autoAcceptCall != accept) {
            frnd.autoAcceptCall = accept;
            updated = true;
        }
    }
    if (updated) {
        emit autoAcceptCallChanged(id, accept);
    }
}

bool Settings::getAutoConferenceInvite(const ToxPk& id) const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};

    auto it = friendLst.find(id.getByteArray());
    if (it != friendLst.end()) {
        return it->autoConferenceInvite;
    }

    return false;
}

void Settings::setAutoConferenceInvite(const ToxPk& id, bool accept)
{
    bool updated = false;
    {
        const QMutexLocker<QRecursiveMutex> locker{&bigLock};

        auto& frnd = getOrInsertFriendPropRef(id);

        if (frnd.autoConferenceInvite != accept) {
            frnd.autoConferenceInvite = accept;
            updated = true;
        }
    }

    if (updated) {
        emit autoConferenceInviteChanged(id, accept);
    }
}

bool Settings::getRemoteControlTrusted(const ToxPk& id) const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};

    auto it = friendLst.find(id.getByteArray());
    if (it != friendLst.end()) {
        return it->remoteControlTrusted;
    }

    return false;
}

void Settings::setRemoteControlTrusted(const ToxPk& id, bool trusted)
{
    bool updated = false;
    {
        const QMutexLocker<QRecursiveMutex> locker{&bigLock};

        auto& frnd = getOrInsertFriendPropRef(id);

        if (frnd.remoteControlTrusted != trusted) {
            frnd.remoteControlTrusted = trusted;
            updated = true;
        }
    }

    if (updated) {
        emit remoteControlTrustedChanged(id, trusted);
    }
}

bool Settings::getSharedCabinetAllowed(const ToxPk& id) const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    const auto it = friendLst.find(id.getByteArray());
    return it != friendLst.end() ? it->sharedCabinetAllowed : false;
}

void Settings::setSharedCabinetAllowed(const ToxPk& id, bool allowed)
{
    bool updated = false;
    {
        const QMutexLocker<QRecursiveMutex> locker{&bigLock};
        auto& frnd = getOrInsertFriendPropRef(id);
        if (frnd.sharedCabinetAllowed != allowed) {
            frnd.sharedCabinetAllowed = allowed;
            updated = true;
        }
    }
    if (updated) {
        emit sharedCabinetAllowedChanged(id, allowed);
        emit sharedCabinetChanged();
    }
}

bool Settings::getSharedCabinetEnabled() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return sharedCabinetEnabled;
}

void Settings::setSharedCabinetEnabled(bool enabled)
{
    bool updated = false;
    {
        const QMutexLocker<QRecursiveMutex> locker{&bigLock};
        if (sharedCabinetEnabled != enabled) {
            sharedCabinetEnabled = enabled;
            updated = true;
        }
    }
    if (updated) {
        savePersonal();
        emit sharedCabinetChanged();
    }
}

bool Settings::getSharedCabinetAllowAllFriends() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return sharedCabinetAllowAllFriends;
}

void Settings::setSharedCabinetAllowAllFriends(bool allowAll)
{
    bool updated = false;
    {
        const QMutexLocker<QRecursiveMutex> locker{&bigLock};
        if (sharedCabinetAllowAllFriends != allowAll) {
            sharedCabinetAllowAllFriends = allowAll;
            updated = true;
        }
    }
    if (updated) {
        savePersonal();
        emit sharedCabinetChanged();
    }
}

bool Settings::getSharedCabinetAllowUploads() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return sharedCabinetAllowUploads;
}

void Settings::setSharedCabinetAllowUploads(bool allowUploads)
{
    bool updated = false;
    {
        const QMutexLocker<QRecursiveMutex> locker{&bigLock};
        if (sharedCabinetAllowUploads != allowUploads) {
            sharedCabinetAllowUploads = allowUploads;
            updated = true;
        }
    }
    if (updated) {
        savePersonal();
        emit sharedCabinetChanged();
    }
}

QString Settings::getSharedCabinetDownloadDir() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return sharedCabinetDownloadDir;
}

void Settings::setSharedCabinetDownloadDir(const QString& dir)
{
    bool updated = false;
    {
        const QMutexLocker<QRecursiveMutex> locker{&bigLock};
        if (sharedCabinetDownloadDir != dir) {
            sharedCabinetDownloadDir = dir;
            updated = true;
        }
    }
    if (updated) {
        savePersonal();
        emit sharedCabinetChanged();
    }
}

int Settings::getSharedCabinetMaxConcurrent() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return sharedCabinetMaxConcurrent;
}

void Settings::setSharedCabinetMaxConcurrent(int maxConcurrent)
{
    const int clamped = qBound(1, maxConcurrent, 5);
    bool updated = false;
    {
        const QMutexLocker<QRecursiveMutex> locker{&bigLock};
        if (sharedCabinetMaxConcurrent != clamped) {
            sharedCabinetMaxConcurrent = clamped;
            updated = true;
        }
    }
    if (updated) {
        savePersonal();
        emit sharedCabinetChanged();
    }
}

QList<Settings::SharedCabinetEntry> Settings::getSharedCabinetEntries() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return sharedCabinetEntries;
}

void Settings::setSharedCabinetEntries(const QList<SharedCabinetEntry>& entries)
{
    QList<SharedCabinetEntry> trimmed = entries.mid(0, 16);
    bool updated = false;
    {
        const QMutexLocker<QRecursiveMutex> locker{&bigLock};
        if (sharedCabinetEntries != trimmed) {
            sharedCabinetEntries = trimmed;
            updated = true;
        }
    }
    if (updated) {
        savePersonal();
        emit sharedCabinetChanged();
    }
}

bool Settings::getConferenceSharedCabinetEnabled(const QByteArray& confIdBytes) const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return conferenceSharedCabinetLst.value(confIdBytes, false);
}

void Settings::setConferenceSharedCabinetEnabled(const QByteArray& confIdBytes, bool enabled)
{
    bool updated = false;
    {
        const QMutexLocker<QRecursiveMutex> locker{&bigLock};
        const bool prev = conferenceSharedCabinetLst.value(confIdBytes, false);
        if (prev != enabled) {
            if (enabled) {
                conferenceSharedCabinetLst.insert(confIdBytes, true);
            } else {
                conferenceSharedCabinetLst.remove(confIdBytes);
            }
            updated = true;
        }
    }
    if (updated) {
        savePersonal();
        emit sharedCabinetChanged();
    }
}

QString Settings::getContactNote(const ToxPk& id) const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};

    auto it = friendLst.find(id.getByteArray());
    if (it != friendLst.end())
        return it->note;

    return {};
}

void Settings::setContactNote(const ToxPk& id, const QString& note)
{
    bool updated = false;
    {
        const QMutexLocker<QRecursiveMutex> locker{&bigLock};

        auto& frnd = getOrInsertFriendPropRef(id);

        if (frnd.note != note) {
            frnd.note = note;
            updated = true;
        }
    }
    if (updated) {
        emit contactNoteChanged(id, note);
    }
}

QString Settings::getGlobalAutoAcceptDir() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return globalAutoAcceptDir;
}

void Settings::setGlobalAutoAcceptDir(const QString& newValue)
{
    if (setVal(globalAutoAcceptDir, newValue)) {
        emit globalAutoAcceptDirChanged(newValue);
    }
}

QString Settings::getFileReceiveDirectory(const ToxPk& friendPk) const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    const QString personal = friendPk.isEmpty() ? QString{} : getAutoAcceptDir(friendPk);
    if (!personal.isEmpty()) return personal;
    const QString global = getGlobalAutoAcceptDir();
    // 保持已有自定义路径；空设置回退到共用默认桌面接收目录（“tox文件接收”）。
    if (global.isEmpty()) {
        return FileReceivePath::defaultDirectory(true);
    }
    FileReceivePath::ensureDefaultDirectoryExists(global);
    return global;
}

QString Settings::getAutoAcceptFileDirectory(const QString& fileName, quint64 fileSize,
                                            const ToxPk& friendPk) const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    if (autoAcceptMaxSize != 0 && fileSize > autoAcceptMaxSize) return {};
    const bool personal = !friendPk.isEmpty() && !getAutoAcceptDir(friendPk).isEmpty();
    if (!personal && !autoSaveEnabled && !(autoAcceptImages && qtox::isImageFile(fileName))) return {};
    return getFileReceiveDirectory(friendPk);
}

size_t Settings::getMaxAutoAcceptSize() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return autoAcceptMaxSize;
}

void Settings::setMaxAutoAcceptSize(size_t size)
{
    if (setVal(autoAcceptMaxSize, size)) {
        emit autoAcceptMaxSizeChanged(size);
    }
}

QFont Settings::getChatMessageFont() const
{
    QFont font = Style::getFont(Style::Font::Medium);
    font.setPixelSize(qMax(1, qRound(getChatMessageFontSize() * Style::uiScaleFactor())));
    return font;
}

int Settings::getChatMessageFontSize() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return chatMessageFontSize;
}

void Settings::setChatMessageFontSize(int size)
{
    if (setVal(chatMessageFontSize, qBound(8, size, 48)))
        emit chatMessageFontSizeChanged(getChatMessageFontSize());
}


bool Settings::getHidePostNullSuffix() const
{
    const QMutexLocker<QRecursiveMutex> locker(&bigLock);
    return hidePostNullSuffix;
}

void Settings::setHidePostNullSuffix(bool hide)
{
    if (setVal(hidePostNullSuffix, hide)) {
        emit hidePostNullSuffixChanged(hide);
    }
}

void Settings::setWidgetData(const QString& uniqueName, const QByteArray& data)
{
    bool updated = false;
    {
        const QMutexLocker<QRecursiveMutex> locker{&bigLock};

        if (!widgetSettings.contains(uniqueName) || widgetSettings[uniqueName] != data) {
            widgetSettings[uniqueName] = data;
            updated = true;
        }
    }
    if (updated) {
        requestSave();
        emit widgetDataChanged(uniqueName);
    }
}

QByteArray Settings::getWidgetData(const QString& uniqueName) const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return widgetSettings.value(uniqueName);
}

QString Settings::getSmileyPack() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return smileyPack;
}

void Settings::setSmileyPack(const QString& value)
{
    if (setVal(smileyPack, value)) {
        emit smileyPackChanged(value);
    }
}

int Settings::getEmojiFontPointSize() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return emojiFontPointSize;
}

void Settings::setEmojiFontPointSize(int value)
{
    if (setVal(emojiFontPointSize, value)) {
        emit emojiFontPointSizeChanged(value);
    }
}

int Settings::getUiScale() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return uiScale;
}

void Settings::setUiScale(int value)
{
    value = qBound(Style::AutomaticUiScale, value, Style::MaximumUiScale);
    if (setVal(uiScale, value)) {
        emit uiScaleChanged(value);
    }
}

const QString& Settings::getTimestampFormat() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return timestampFormat;
}

void Settings::setTimestampFormat(const QString& format)
{
    if (setVal(timestampFormat, format)) {
        emit timestampFormatChanged(format);
    }
}

const QString& Settings::getDateFormat() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return dateFormat;
}

void Settings::setDateFormat(const QString& format)
{
    if (setVal(dateFormat, format)) {
        emit dateFormatChanged(format);
    }
}

Settings::StyleType Settings::getStylePreference() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return stylePreference;
}

void Settings::setStylePreference(StyleType newValue)
{
    if (setVal(stylePreference, newValue)) {
        emit stylePreferenceChanged(newValue);
    }
}

Settings::ChatDisplayStyle Settings::getChatDisplayStyle() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return chatDisplayStyle;
}

void Settings::setChatDisplayStyle(ChatDisplayStyle newValue)
{
    if (setVal(chatDisplayStyle, newValue)) {
        emit chatDisplayStyleChanged(newValue);
    }
}

Settings::ChatLayoutStyle Settings::getChatLayoutStyle() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return chatLayoutStyle;
}

void Settings::setChatLayoutStyle(ChatLayoutStyle newValue)
{
    if (setVal(chatLayoutStyle, newValue)) {
        emit chatLayoutStyleChanged(newValue);
    }
}

QColor Settings::getBubbleIncomingColor() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return bubbleIncomingColor;
}

void Settings::setBubbleIncomingColor(const QColor& newValue)
{
    if (setVal(bubbleIncomingColor, newValue)) {
        emit bubbleIncomingColorChanged(newValue);
    }
}

QColor Settings::getBubbleOutgoingColor() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return bubbleOutgoingColor;
}

void Settings::setBubbleOutgoingColor(const QColor& newValue)
{
    if (setVal(bubbleOutgoingColor, newValue)) {
        emit bubbleOutgoingColorChanged(newValue);
    }
}

QColor Settings::getBubbleIncomingTextColor() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return bubbleIncomingTextColor;
}

void Settings::setBubbleIncomingTextColor(const QColor& newValue)
{
    if (setVal(bubbleIncomingTextColor, newValue)) {
        emit bubbleIncomingTextColorChanged(newValue);
    }
}

QColor Settings::getBubbleOutgoingTextColor() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return bubbleOutgoingTextColor;
}

void Settings::setBubbleOutgoingTextColor(const QColor& newValue)
{
    if (setVal(bubbleOutgoingTextColor, newValue)) {
        emit bubbleOutgoingTextColorChanged(newValue);
    }
}

bool Settings::getAutoAcceptImages() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return autoAcceptImages;
}

void Settings::setAutoAcceptImages(bool enabled)
{
    if (setVal(autoAcceptImages, enabled)) {
        emit autoAcceptImagesChanged(enabled);
    }
}



int Settings::getFriendPanelWidth() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return friendPanelWidth;
}

void Settings::setFriendPanelWidth(int width)
{
    setVal(friendPanelWidth, qMax(1, width));
}

bool Settings::getSidebarCollapsed() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return sidebarCollapsed;
}

void Settings::setSidebarCollapsed(bool enabled)
{
    if (setVal(sidebarCollapsed, enabled)) {
        emit sidebarCollapsedChanged(enabled);
    }
}

QByteArray Settings::getWindowGeometry() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return windowGeometry;
}

void Settings::setWindowGeometry(const QByteArray& value)
{
    if (setVal(windowGeometry, value)) {
        emit windowGeometryChanged(value);
    }
}

QByteArray Settings::getWindowState() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return windowState;
}

void Settings::setWindowState(const QByteArray& value)
{
    if (setVal(windowState, value)) {
        emit windowStateChanged(value);
    }
}

bool Settings::getCheckUpdates() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return checkUpdates;
}

void Settings::setCheckUpdates(bool newValue)
{
    if (setVal(checkUpdates, newValue)) {
        emit checkUpdatesChanged(newValue);
    }
}

bool Settings::getNotify() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return notify;
}

bool Settings::getUnreadFriendsOnTop() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return unreadFriendsOnTop;
}

void Settings::setUnreadFriendsOnTop(bool enabled)
{
    if (setVal(unreadFriendsOnTop, enabled)) emit unreadFriendsOnTopChanged(enabled);
}

void Settings::setNotify(bool newValue)
{
    if (setVal(notify, newValue)) {
        emit notifyChanged(newValue);
        emit notifySoundChanged(newValue);
        emit desktopNotifyChanged(newValue);
    }
}

bool Settings::getIncomingCallSound() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return incomingCallSound;
}

ToxPk Settings::getGroupMemberIdentity(const ToxPk& peer) const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    const auto identity = groupMemberIdentities.value(peer.toString());
    return identity.isEmpty() ? peer : ToxPk(identity);
}

void Settings::setGroupMemberIdentity(const ToxPk& peer, const ToxPk& identity)
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    if (peer.isEmpty()) return;
    if (identity.isEmpty() || peer == identity) {
        auto updated = groupMemberIdentities;
        if (updated.remove(peer.toString()) > 0) setVal(groupMemberIdentities, updated);
        return;
    }
    if (!groupMemberIdentities.contains(peer.toString()) && groupMemberIdentities.size() >= 4096) return;
    auto updated = groupMemberIdentities;
    updated.insert(peer.toString(), identity.toString());
    setVal(groupMemberIdentities, updated);
}

void Settings::setIncomingCallSound(bool enabled)
{
    if (setVal(incomingCallSound, enabled))
        emit incomingCallSoundChanged(enabled);
}

bool Settings::getShowWindow() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return showWindow;
}

void Settings::setShowWindow(bool newValue)
{
    if (setVal(showWindow, newValue))
        emit showWindowChanged(newValue);
}

bool Settings::getDesktopNotify() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return notify;
}

void Settings::setDesktopNotify(bool newValue)
{
    setNotify(newValue);
}

bool Settings::getNotifySystemBackend() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return true;
}

void Settings::setNotifySystemBackend(bool newValue)
{
    Q_UNUSED(newValue) // 已合并为固定策略，不再保留独立开关。
}

QByteArray Settings::getSplitterState() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return splitterState;
}

void Settings::setSplitterState(const QByteArray& value)
{
    if (setVal(splitterState, value)) {
        emit splitterStateChanged(value);
    }
}

QByteArray Settings::getDialogGeometry() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return dialogGeometry;
}

void Settings::setDialogGeometry(const QByteArray& value)
{
    if (setVal(dialogGeometry, value)) {
        emit dialogGeometryChanged(value);
    }
}

QByteArray Settings::getDialogSplitterState() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return dialogSplitterState;
}

void Settings::setDialogSplitterState(const QByteArray& value)
{
    if (setVal(dialogSplitterState, value)) {
        emit dialogSplitterStateChanged(value);
    }
}

QByteArray Settings::getDialogSettingsGeometry() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return dialogSettingsGeometry;
}

void Settings::setDialogSettingsGeometry(const QByteArray& value)
{
    if (setVal(dialogSettingsGeometry, value)) {
        emit dialogSettingsGeometryChanged(value);
    }
}

bool Settings::getTypingNotification() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return typingNotification;
}

void Settings::setTypingNotification(bool enabled)
{
    if (setVal(typingNotification, enabled)) {
        emit typingNotificationChanged(enabled);
    }
}

QStringList Settings::getBlockList() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return blockList;
}

void Settings::setBlockList(const QStringList& blist)
{
    if (setVal(blockList, blist)) {
        emit blockListChanged(blist);
    }
}

QStringList Settings::getMutedConferenceIds() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return mutedConferenceIds;
}

void Settings::setMutedConferenceIds(const QStringList& list)
{
    QStringList clean = list;
    clean.removeAll(QString());
    if (setVal(mutedConferenceIds, clean)) {
        emit mutedConferenceIdsChanged(clean);
    }
}

bool Settings::isConferenceMuted(const QString& conferenceIdHex) const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return !conferenceIdHex.isEmpty() && mutedConferenceIds.contains(conferenceIdHex);
}

QVector<int> Settings::getConferenceInvitedFriendIds(const QString& conferenceIdHex) const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return conferenceInvitedFriends.value(conferenceIdHex);
}

bool Settings::isFriendInvitedToConference(const QString& conferenceIdHex, int friendId) const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return conferenceInvitedFriends.value(conferenceIdHex).contains(friendId);
}

void Settings::addConferenceInvitedFriend(const QString& conferenceIdHex, int friendId)
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    auto& vec = conferenceInvitedFriends[conferenceIdHex];
    if (!vec.contains(friendId)) {
        vec.append(friendId);
    }
}

void Settings::removeConferenceInvitedFriend(const QString& conferenceIdHex, int friendId)
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    auto it = conferenceInvitedFriends.find(conferenceIdHex);
    if (it == conferenceInvitedFriends.end()) {
        return;
    }
    it.value().removeAll(friendId);
    if (it.value().isEmpty()) {
        conferenceInvitedFriends.erase(it);
    }
}

QStringList Settings::getMutedFriendPks() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return mutedFriendPks;
}

void Settings::setMutedFriendPks(const QStringList& list)
{
    QStringList clean = list;
    clean.removeAll(QString());
    if (setVal(mutedFriendPks, clean)) {
        emit mutedFriendPksChanged(clean);
    }
}

bool Settings::isFriendMuted(const QString& pkHex) const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return !pkHex.isEmpty() && mutedFriendPks.contains(pkHex);
}

QString Settings::getInDev() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return inDev;
}

void Settings::setInDev(const QString& deviceSpecifier)
{
    if (setVal(inDev, deviceSpecifier)) {
        emit inDevChanged(deviceSpecifier);
    }
}

bool Settings::getAudioInDevEnabled() const
{
    const QMutexLocker<QRecursiveMutex> locker(&bigLock);
    return audioInDevEnabled;
}

void Settings::setAudioInDevEnabled(bool enabled)
{
    if (setVal(audioInDevEnabled, enabled)) {
        emit audioInDevEnabledChanged(enabled);
    }
}

qreal Settings::getAudioInGainDecibel() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return audioInGainDecibel;
}

void Settings::setAudioInGainDecibel(qreal dB)
{
    if (setVal(audioInGainDecibel, dB)) {
        emit audioInGainDecibelChanged(audioInGainDecibel);
    }
}

qreal Settings::getAudioThreshold() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return audioThreshold;
}

void Settings::setAudioThreshold(qreal percent)
{
    if (setVal(audioThreshold, percent)) {
        emit audioThresholdChanged(percent);
    }
}

QString Settings::getVideoDev() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return videoDev;
}

void Settings::setVideoDev(const QString& deviceSpecifier)
{
    if (setVal(videoDev, deviceSpecifier)) {
        emit videoDevChanged(deviceSpecifier);
    }
}

QString Settings::getOutDev() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return outDev;
}

void Settings::setOutDev(const QString& deviceSpecifier)
{
    if (setVal(outDev, deviceSpecifier)) {
        emit outDevChanged(deviceSpecifier);
    }
}

bool Settings::getAudioOutDevEnabled() const
{
    const QMutexLocker<QRecursiveMutex> locker(&bigLock);
    return audioOutDevEnabled;
}

void Settings::setAudioOutDevEnabled(bool enabled)
{
    if (setVal(audioOutDevEnabled, enabled)) {
        emit audioOutDevEnabledChanged(enabled);
    }
}

int Settings::getOutVolume() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return outVolume;
}

void Settings::setOutVolume(int volume)
{
    if (setVal(outVolume, volume)) {
        emit outVolumeChanged(volume);
    }
}

int Settings::getAudioBitrate() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return audioBitrate;
}

void Settings::setAudioBitrate(int bitrate)
{
    if (setVal(audioBitrate, bitrate)) {
        emit audioBitrateChanged(bitrate);
    }
}

QRect Settings::getScreenRegion() const
{
    const QMutexLocker<QRecursiveMutex> locker(&bigLock);
    return screenRegion;
}

void Settings::setScreenRegion(const QRect& value)
{
    if (setVal(screenRegion, value)) {
        emit screenRegionChanged(value);
    }
}

bool Settings::getScreenGrabbed() const
{
    const QMutexLocker<QRecursiveMutex> locker(&bigLock);
    return screenGrabbed;
}

void Settings::setScreenGrabbed(bool value)
{
    if (setVal(screenGrabbed, value)) {
        emit screenGrabbedChanged(value);
    }
}

QRect Settings::getCamVideoRes() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return camVideoRes;
}

void Settings::setCamVideoRes(QRect newValue)
{
    if (setVal(camVideoRes, newValue)) {
        emit camVideoResChanged(newValue);
    }
}

float Settings::getCamVideoFPS() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return camVideoFPS;
}

void Settings::setCamVideoFPS(float newValue)
{
    if (setVal(camVideoFPS, newValue)) {
        emit camVideoFPSChanged(newValue);
    }
}

bool Settings::getRemoteControlEnabled() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return remoteControlEnabled;
}

void Settings::setRemoteControlEnabled(bool enabled)
{
    if (setVal(remoteControlEnabled, enabled)) {
        emit remoteControlEnabledChanged(enabled);
    }
}

int Settings::getRemoteControlAuthMode() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return remoteControlAuthMode;
}

void Settings::setRemoteControlAuthMode(int mode)
{
    const int bounded = qBound(0, mode, 2);
    if (setVal(remoteControlAuthMode, bounded)) {
        emit remoteControlAuthModeChanged(bounded);
    }
}

QString Settings::getRemoteControlPasscode() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return remoteControlPasscode;
}

void Settings::setRemoteControlPasscode(const QString& passcode)
{
    if (setVal(remoteControlPasscode, passcode)) {
        emit remoteControlPasscodeChanged(passcode);
    }
}

bool Settings::getRemoteControlAllowClipboard() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return remoteControlAllowClipboard;
}

void Settings::setRemoteControlAllowClipboard(bool enabled)
{
    if (setVal(remoteControlAllowClipboard, enabled)) {
        emit remoteControlAllowClipboardChanged(enabled);
    }
}

bool Settings::getRemoteControlBlockDangerousHotkeys() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return remoteControlBlockDangerousHotkeys;
}

void Settings::setRemoteControlBlockDangerousHotkeys(bool enabled)
{
    if (setVal(remoteControlBlockDangerousHotkeys, enabled)) {
        emit remoteControlBlockDangerousHotkeysChanged(enabled);
    }
}

bool Settings::getRemoteControlRestoreCamera() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return remoteControlRestoreCamera;
}

void Settings::setRemoteControlRestoreCamera(bool enabled)
{
    if (setVal(remoteControlRestoreCamera, enabled)) {
        emit remoteControlRestoreCameraChanged(enabled);
    }
}

void Settings::updateFriendAddress(const QString& newAddr)
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    auto key = ToxPk(newAddr);
    auto& frnd = getOrInsertFriendPropRef(key);
    frnd.addr = newAddr;
}

QString Settings::getFriendAlias(const ToxPk& id) const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    auto it = friendLst.find(id.getByteArray());
    if (it != friendLst.end())
        return it->alias;

    return {};
}

void Settings::setFriendAlias(const ToxPk& id, const QString& alias)
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    auto& frnd = getOrInsertFriendPropRef(id);
    frnd.alias = alias;
}

QString Settings::getConferenceAlias(const QByteArray& conferenceId) const
{
    // 读取群组本地别名
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    auto it = conferenceAliasLst.find(conferenceId);
    if (it != conferenceAliasLst.end())
        return *it;
    return {};
}

void Settings::setConferenceAlias(const QByteArray& conferenceId, const QString& alias)
{
    // 保存群组本地别名（alias 为空则删除条目）
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    if (alias.isEmpty()) {
        conferenceAliasLst.remove(conferenceId);
    } else {
        conferenceAliasLst[conferenceId] = alias;
    }
}

int Settings::getFriendCircleID(const ToxPk& id) const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    auto it = friendLst.find(id.getByteArray());
    if (it != friendLst.end())
        return it->circleID;

    return -1;
}

void Settings::setFriendCircleID(const ToxPk& id, int circleID)
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    auto& frnd = getOrInsertFriendPropRef(id);
    frnd.circleID = circleID;
}

int Settings::getConferenceCircleID(const QByteArray& conferenceId) const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    auto it = conferenceCircleLst.find(conferenceId);
    if (it != conferenceCircleLst.end())
        return it.value();
    return -1;
}

void Settings::setConferenceCircleID(const QByteArray& conferenceId, int circleID)
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    if (circleID < 0)
        conferenceCircleLst.remove(conferenceId);
    else
        conferenceCircleLst[conferenceId] = circleID;
}

QDateTime Settings::getFriendActivity(const ToxPk& id) const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    auto it = friendLst.find(id.getByteArray());
    if (it != friendLst.end())
        return it->activity;

    return {};
}

void Settings::setFriendActivity(const ToxPk& id, const QDateTime& activity)
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    auto& frnd = getOrInsertFriendPropRef(id);
    frnd.activity = activity;
}

void Settings::saveFriendSettings(const ToxPk& id)
{
    std::ignore = id;
    savePersonal();
}

void Settings::removeFriendSettings(const ToxPk& id)
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    friendLst.remove(id.getByteArray());
}

bool Settings::getCompactLayout() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return compactLayout;
}

void Settings::setCompactLayout(bool value)
{
    if (setVal(compactLayout, value)) {
        emit compactLayoutChanged(value);
    }
}

Settings::FriendListSortingMode Settings::getFriendSortingMode() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return sortingMode;
}

void Settings::setFriendSortingMode(FriendListSortingMode mode)
{
    if (setVal(sortingMode, mode)) {
        emit sortingModeChanged(mode);
    }
}

bool Settings::getSeparateWindow() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return separateWindow;
}

void Settings::setSeparateWindow(bool value)
{
    if (setVal(separateWindow, value)) {
        emit separateWindowChanged(value);
    }
}

bool Settings::getDontGroupWindows() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return dontGroupWindows;
}

void Settings::setDontGroupWindows(bool value)
{
    if (setVal(dontGroupWindows, value)) {
        emit dontGroupWindowsChanged(value);
    }
}

bool Settings::getConferencePosition() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return conferencePosition;
}

void Settings::setConferencePosition(bool value)
{
    if (setVal(conferencePosition, value)) {
        emit conferencePositionChanged(value);
    }
}

bool Settings::getShowIdenticons() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return showIdenticons;
}

void Settings::setShowIdenticons(bool value)
{
    if (setVal(showIdenticons, value)) {
        emit showIdenticonsChanged(value);
    }
}

int Settings::getCircleCount() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return circleLst.size();
}

QString Settings::getCircleName(int id) const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return circleLst[id].name;
}

void Settings::setCircleName(int id, const QString& name)
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    circleLst[id].name = name;
    savePersonal();
}

int Settings::addCircle(const QString& name, CircleScope scope)
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};

    CircleProp cp;
    cp.expanded = false;
    cp.scope = scope;
    cp.family = QUuid::createUuid().toString(QUuid::WithoutBraces);

    if (name.isEmpty())
        cp.name = tr("分组 #%1").arg(circleLst.count() + 1);
    else
        cp.name = name;

    circleLst.append(cp);
    savePersonal();
    return circleLst.count() - 1;
}

Settings::CircleScope Settings::getCircleScope(int id) const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return id >= 0 && id < circleLst.size() ? circleLst[id].scope : CircleScope::Unassigned;
}

bool Settings::circleAcceptsScope(int id, CircleScope scope) const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return id >= 0 && id < circleLst.size()
        && (circleLst[id].scope == CircleScope::Unassigned || circleLst[id].scope == scope);
}

void Settings::normalizeCircleScopes()
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    // 旧共享分组按实际成员拆分；同名独立分组不能按名称关联。
    for (auto& member : friendLst)
        member.circleID = resolveCircleForScope(member.circleID, CircleScope::Friends);
    for (auto it = conferenceCircleLst.begin(); it != conferenceCircleLst.end(); ++it)
        it.value() = resolveCircleForScope(it.value(), CircleScope::Conferences);
}

bool Settings::circleVisibleInView(int id, bool hideFriends, bool hideConferences) const
{
    const auto scope = getCircleScope(id);
    if (scope == CircleScope::Friends) return !hideFriends;
    if (scope == CircleScope::Conferences) return !hideConferences;
    return !hideFriends && !hideConferences;
}

int Settings::resolveCircleForScope(int id, CircleScope scope)
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    if (id < 0 || id >= circleLst.size()) return -1;
    if (scope == CircleScope::Unassigned) return id;
    if (circleLst[id].family.isEmpty())
        circleLst[id].family = QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (circleLst[id].scope == CircleScope::Unassigned) {
        circleLst[id].scope = scope;
        savePersonal();
    }
    if (circleLst[id].scope == scope) return id;
    const auto family = circleLst[id].family;
    for (int i = 0; i < circleLst.size(); ++i)
        if (circleLst[i].family == family && circleLst[i].scope == scope) return i;
    CircleProp split = circleLst[id];
    split.scope = scope;
    circleLst.append(split);
    savePersonal();
    return circleLst.size() - 1;
}

bool Settings::getCircleExpanded(int id) const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return circleLst[id].expanded;
}

void Settings::setCircleExpanded(int id, bool expanded)
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    circleLst[id].expanded = expanded;
}

bool Settings::addFriendRequest(const QString& friendAddress, const QString& message)
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};

    for (auto& queued : friendRequests) {
        if (queued.address == friendAddress) {
            queued.message = message;
            queued.read = false;
            return false;
        }
    }

    Request request;
    request.address = friendAddress;
    request.message = message;
    request.read = false;

    friendRequests.push_back(request);
    return true;
}

unsigned int Settings::getUnreadFriendRequests() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    unsigned int unreadFriendRequests = 0;
    for (auto request : friendRequests)
        if (!request.read)
            ++unreadFriendRequests;

    return unreadFriendRequests;
}

Settings::Request Settings::getFriendRequest(int index) const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return friendRequests.at(index);
}

int Settings::getFriendRequestSize() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return friendRequests.size();
}

void Settings::clearUnreadFriendRequests()
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};

    for (auto& request : friendRequests)
        request.read = true;
}

void Settings::removeFriendRequest(int index)
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    friendRequests.removeAt(index);
}

void Settings::readFriendRequest(int index)
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    friendRequests[index].read = true;
}

int Settings::removeCircle(int id)
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    if (id < 0 || id >= circleLst.size()) return -1;
    const int last = circleLst.size() - 1;
    // 同一次变更处理全部好友和群聊记录，包括尚未显示的条目。
    const auto remap = [id, last](int value) {
        return value == id ? -1 : value == last ? id : value;
    };
    for (auto& entry : friendLst) entry.circleID = remap(entry.circleID);
    for (auto it = conferenceCircleLst.begin(); it != conferenceCircleLst.end();) {
        const int value = remap(it.value());
        if (value < 0) it = conferenceCircleLst.erase(it);
        else { it.value() = value; ++it; }
    }
    // Replace index with last one and remove last one instead.
    // This gives you contiguous ids all the time.
    circleLst[id] = circleLst.last();
    circleLst.pop_back();
    savePersonal();
    return circleLst.count();
}

int Settings::getThemeColor() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return themeColor;
}

void Settings::setThemeColor(int value)
{
    if (!Style::isThemeColorAvailable(value)) value = 0;
    if (setVal(themeColor, value)) {
        emit themeColorChanged(value);
    }
}

// ===== 全局快捷键 =====
bool Settings::getGlobalHotkeyEnabled() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return globalHotkeyEnabled;
}

void Settings::setGlobalHotkeyEnabled(bool enabled)
{
    if (setVal(globalHotkeyEnabled, enabled)) {
        emit globalHotkeyEnabledChanged(enabled);
    }
}

// ===== 发送键模式 =====
bool Settings::getCtrlEnterToSend() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return ctrlEnterToSend;
}

void Settings::setCtrlEnterToSend(bool enabled)
{
    if (setVal(ctrlEnterToSend, enabled)) {
        emit ctrlEnterToSendChanged(enabled);
    }
}

// ===== 全局聊天背景 =====
QString Settings::getChatBackground() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return chatBackground;
}

void Settings::setChatBackground(const QString& path)
{
    if (setVal(chatBackground, path)) {
        emit chatBackgroundChanged(path);
    }
}

QString Settings::getGlobalFriendChatBackground() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return globalFriendChatBackground;
}

void Settings::setGlobalFriendChatBackground(const QString& path)
{
    if (setVal(globalFriendChatBackground, path)) {
        emit chatBackgroundChanged(path);
    }
}

QString Settings::getGlobalGroupChatBackground() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return globalGroupChatBackground;
}

void Settings::setGlobalGroupChatBackground(const QString& path)
{
    if (setVal(globalGroupChatBackground, path)) {
        emit chatBackgroundChanged(path);
    }
}

// ===== 深色/浅色自动切换 =====
bool Settings::getAutoThemeEnabled() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return autoThemeEnabled;
}

void Settings::setAutoThemeEnabled(bool enabled)
{
    if (setVal(autoThemeEnabled, enabled)) {
        emit autoThemeSettingsChanged();
    }
}

bool Settings::getAutoThemeFollowSystem() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return autoThemeFollowSystem;
}

void Settings::setAutoThemeFollowSystem(bool enabled)
{
    if (setVal(autoThemeFollowSystem, enabled)) {
        emit autoThemeSettingsChanged();
    }
}

QString Settings::getAutoThemeDarkStart() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return autoThemeDarkStart;
}

void Settings::setAutoThemeDarkStart(const QString& time)
{
    if (setVal(autoThemeDarkStart, time)) {
        emit autoThemeSettingsChanged();
    }
}

QString Settings::getAutoThemeDarkEnd() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return autoThemeDarkEnd;
}

void Settings::setAutoThemeDarkEnd(const QString& time)
{
    if (setVal(autoThemeDarkEnd, time)) {
        emit autoThemeSettingsChanged();
    }
}

// ===== 每好友聊天背景 =====
QString Settings::getFriendChatBackground(const ToxPk& id) const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    auto it = friendLst.find(id.getByteArray());
    if (it != friendLst.end())
        return it->chatBackground;
    return {};
}

void Settings::setFriendChatBackground(const ToxPk& id, const QString& path)
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    auto& frnd = getOrInsertFriendPropRef(id);
    if (frnd.chatBackground != path) {
        frnd.chatBackground = path;
        emit chatBackgroundChanged(path); /* 触发各聊天窗口重新解析背景 */
    }
}

// ===== 每群聊天背景图片 =====
QString Settings::getGroupChatBackground(const ConferenceId& id) const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    auto it = conferenceChatBgLst.find(id.getByteArray());
    if (it != conferenceChatBgLst.end())
        return *it;
    return {};
}

void Settings::setGroupChatBackground(const ConferenceId& id, const QString& path)
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    conferenceChatBgLst[id.getByteArray()] = path;
    requestSave();
    emit chatBackgroundChanged(path);
}

bool Settings::getAutoLogin() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return autoLogin;
}

void Settings::setAutoLogin(bool state)
{
    if (setVal(autoLogin, state)) {
        emit autoLoginChanged(state);
    }
}

// ===== 阅后即焚：获取指定好友的设置 =====
Settings::DisappearingMsgSettings Settings::getDisappearingMsgSettings(uint32_t friendId) const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return disappearingMsgMap.value(friendId);
}

// ===== 阅后即焚：保存指定好友的设置 =====
void Settings::setDisappearingMsgSettings(uint32_t friendId, const DisappearingMsgSettings& data)
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    disappearingMsgMap[friendId] = data;
    requestSave();
}

// ===== 聊天锁（按好友设置） =====
bool Settings::getChatLockEnabled(const ToxPk& id) const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    auto it = friendLst.find(id.getByteArray());
    if (it != friendLst.end())
        return it->chatLockEnabled;
    return false;
}

void Settings::setChatLockEnabled(const ToxPk& id, bool enabled)
{
    {
        const QMutexLocker<QRecursiveMutex> locker{&bigLock};
        auto& frnd = getOrInsertFriendPropRef(id);
        if (frnd.chatLockEnabled == enabled)
            return;
        frnd.chatLockEnabled = enabled;
        if (!enabled)
            frnd.chatLockPasswordHash.clear(); // 关闭锁时清除密码
    }
    emit chatLockChanged(id);
    requestSave();
}

QByteArray Settings::getChatLockPasswordHash(const ToxPk& id) const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    auto it = friendLst.find(id.getByteArray());
    if (it != friendLst.end())
        return it->chatLockPasswordHash;
    return {};
}

void Settings::setChatLockPassword(const ToxPk& id, const QString& password)
{
    {
        const QMutexLocker<QRecursiveMutex> locker{&bigLock};
        auto& frnd = getOrInsertFriendPropRef(id);
        frnd.chatLockPasswordHash =
            QCryptographicHash::hash(password.toUtf8(), QCryptographicHash::Sha256);
    }
    emit chatLockChanged(id);
    requestSave();
}

bool Settings::checkChatLockPassword(const ToxPk& id, const QString& password) const
{
    const QByteArray expected = getChatLockPasswordHash(id);
    if (expected.isEmpty())
        return false;
    const QByteArray actual = QCryptographicHash::hash(password.toUtf8(), QCryptographicHash::Sha256);
    return actual == expected;
}

// ===== 自动清理（全局） =====
bool Settings::getAutoCleanupEnabled() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return autoCleanupEnabled;
}

void Settings::setAutoCleanupEnabled(bool enabled)
{
    if (setVal(autoCleanupEnabled, enabled)) {
        emit autoCleanupSettingsChanged();
    }
}

int Settings::getAutoCleanupDays() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return sanitizeAutoCleanupDays(autoCleanupDays);
}

void Settings::setAutoCleanupDays(int days)
{
    if (setVal(autoCleanupDays, qBound(kMinAutoCleanupDays, days, kMaxAutoCleanupDays))) {
        emit autoCleanupSettingsChanged();
    }
}

// ===== 截屏保护（全局，Windows 2004+） =====
bool Settings::getScreenshotProtection() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return screenshotProtection;
}

void Settings::setScreenshotProtection(bool enabled)
{
    if (setVal(screenshotProtection, enabled)) {
        emit screenshotProtectionChanged(enabled);
    }
}

// ===== 数据自动备份（隐私页） =====
bool Settings::getAutoBackupEnabled() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return autoBackupEnabled;
}

void Settings::setAutoBackupEnabled(bool enabled)
{
    setVal(autoBackupEnabled, enabled);
}

QString Settings::getAutoBackupDir() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return autoBackupDir;
}

void Settings::setAutoBackupDir(const QString& dir)
{
    setVal(autoBackupDir, dir);
}

void Settings::setEnableConferencesColor(bool state)
{
    state = true;
    if (setVal(nameColors, state)) {
        emit nameColorsChanged(state);
    }
}

bool Settings::getEnableConferencesColor() const
{
    return nameColors;
}

bool Settings::getImagePreview() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return true;
}



Settings::ImageCompressionLevel Settings::getImageCompressionLevel() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return imageCompression;
}

void Settings::setImageCompressionLevel(ImageCompressionLevel level)
{
    if (setVal(imageCompression, level)) {
        emit imageCompressionChanged(level);
    }
}

int Settings::getChatMaxWindowSize() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return chatMaxWindowSize;
}

void Settings::setChatMaxWindowSize(int value)
{
    if (setVal(chatMaxWindowSize, value)) {
        emit chatMaxWindowSizeChanged(value);
    }
}

int Settings::getChatWindowChunkSize() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return chatWindowChunkSize;
}

void Settings::setChatWindowChunkSize(int value)
{
    if (setVal(chatWindowChunkSize, value)) {
        emit chatWindowChunkSizeChanged(value);
    }
}

/**
 * @brief Write a default personal .ini settings file for a profile.
 * @param basename Filename without extension to save settings.
 *
 * @note If basename is "profile", settings will be saved in profile.ini
 */
void Settings::createPersonal(const Paths& paths, const QString& basename)
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};

    const QString path = paths.getSettingsDirPath() + QDir::separator() + basename + ".ini";
    qDebug() << "Creating new profile settings in" << path;

    QSettings ps(path, QSettings::IniFormat);
    inGroup(ps, "Friends", [&ps] { //
        inArray(ps, "Friend", QHash<QByteArray, FriendProp>{},
                [](const FriendProp& frnd) { std::ignore = frnd; });
    });

    inGroup(ps, "Privacy", [] {});
}

/**
 * @brief Creates a path to the settings dir, if it doesn't already exist
 */
void Settings::createSettingsDir()
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};

    const QString dir = paths.getSettingsDirPath();
    const QDir directory(dir);
    if (!directory.exists() && !directory.mkpath(directory.absolutePath()))
        qCritical() << "Error while creating directory" << dir;
}

/**
 * @brief Waits for all asynchronous operations to complete
 */
void Settings::sync()
{
    if (QThread::currentThread() != settingsThread) {
        QMetaObject::invokeMethod(this, "sync", Qt::BlockingQueuedConnection);
        return;
    }

    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    qApp->processEvents();
}

Settings::FriendProp& Settings::getOrInsertFriendPropRef(const ToxPk& id)
{
    // No mutex lock, this is a private fn that should only be called by other
    // public functions that already locked the mutex
    auto it = friendLst.find(id.getByteArray());
    if (it != friendLst.end()) {
        return *it;
    }

    return *friendLst.insert(id.getByteArray(), FriendProp{id.toString()});
}

Settings::CircleProp::CircleProp()
    : name{}
    , expanded{true}
{
}

ICoreSettings::ProxyType Settings::fixInvalidProxyType(ICoreSettings::ProxyType proxyType)
{
    // Repair uninitialized enum that was saved to settings due to bug (https://github.com/qTox/qTox/issues/5311)
    switch (proxyType) {
    case ICoreSettings::ProxyType::ptNone:
    case ICoreSettings::ProxyType::ptSOCKS5:
    case ICoreSettings::ProxyType::ptHTTP:
        return proxyType;
    default:
        qWarning() << "Repairing invalid ProxyType, UDP will be enabled";
        return ICoreSettings::ProxyType::ptNone;
    }
}

void Settings::requestSave()
{
    if (QThread::currentThread() != thread()) {
        QMetaObject::invokeMethod(this, "requestSave", Qt::QueuedConnection);
        return;
    }
    saveTimer->start();
}

template <typename T>
bool Settings::setVal(T& savedVal, T newVal)
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    if (savedVal != newVal) {
        savedVal = newVal;
        requestSave();
        return true;
    }
    return false;
}

int Settings::getToxcoreLogLevel() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return toxcoreLogLevel;
}

void Settings::setToxcoreLogLevel(int level)
{
    setVal(toxcoreLogLevel, qBound(0, level, 4));
}


VoiceChange::Options Settings::getVoiceChangerOptions() const
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    return voiceChangerOptions;
}
void Settings::setVoiceChangerOptions(VoiceChange::Options options)
{
    const QMutexLocker<QRecursiveMutex> locker{&bigLock};
    voiceChangerOptions = options.normalized();
}
