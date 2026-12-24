/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2022 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "appmanager.h"
#include "src/updater/installprogressdialog.h"

#include "src/ipc.h"
#include "src/net/toxuri.h"
#include "src/net/updatecheck.h"
#include "src/nexus.h"
#include "src/persistence/errorlogpath.h"
#include "src/persistence/profile.h"
#include "src/persistence/settings.h"
#include "src/persistence/toxsave.h"
#include "src/platform/posixsignalnotifier.h"
#include "src/platform/qtpluginpaths.h"
#include "src/version.h"
#include "src/video/camerasource.h"
#include "src/widget/tool/messageboxmanager.h"
#include "src/widget/translator.h"
#include "src/widget/widget.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QMessageBox>
#include <QObject>
#include <QRegularExpression>
#include <QSettings>

#ifdef Q_OS_WIN
#include <windows.h>
#endif
#include <QVector>
#include <QTimer>

#include <memory>

#ifdef Q_OS_WASM
#include <emscripten.h>

namespace {
const QString wasmConfigPath = QStringLiteral("/home/web_user/qTox");

bool mountIndexedDbFilesystem()
{
    EM_ASM(console.log('Creating config directory: /home/web_user/qTox');
           FS.mkdir('/home/web_user/qTox');
           // TODO(iphydf): Figure out why this blocks profile creation.
           // console.log('Mounting IndexedDB filesystem to /home/web_user/qTox');
           // FS.mount(IDBFS, {}, '/home/web_user/qTox');
           // console.log('Syncing filesystem');
           // FS.syncfs(true, function(err) {
           //     if (err) {
           //         console.error('Failed to sync filesystem:', err);
           //     } else {
           //         console.log('Filesystem mounted');
           //     }
           // });
    );

    return true;
}
} // namespace
#endif

namespace {
// logMessageHandler and associated data must be static due to qInstallMessageHandler's
// inability to register a void* to get back to a class
// 日志格式与隐私处理保留在消息处理器，写盘策略由公共组件管理。
constexpr std::string_view sourceRootPath()
{
    // We're not using QT_MESSAGELOG_FILE here, because that can be 0, NULL, or
    // nullptr in release builds.
    constexpr std::string_view path = __FILE__;
    constexpr size_t srcRootPos = [=]() {
        size_t pos = path.rfind("/src/");
        if (pos == std::string_view::npos) {
            pos = path.rfind("\\src\\");
        }
        return pos;
    }();
    // If this fails, we might not be getting a long enough path from __FILE__.
    // In that case, we'll need to use a different method to find the source root,
    // or only show the filename without the path.
    static_assert(srcRootPos != std::string_view::npos);
    return path.substr(0, srcRootPos);
}

// Clean up the file path to avoid leaking the user's username or build directory structure.
QString canonicalLogFilePath(const char* filename)
{
    QString file = QString::fromUtf8(filename);
    constexpr std::string_view srcPath = sourceRootPath();
    if (file.startsWith(QString::fromUtf8(srcPath.data(), srcPath.size()))) {
        file = file.mid(srcPath.length() + 1);
    }

    // The file path is outside of the project directory, but if it's in the user's $HOME, we should
    // still strip the path to prevent leaking the user's username.
    const auto home = QDir::homePath();
    if (file.startsWith(home)) {
        file = QStringLiteral("~") + file.mid(home.length());
    }

    return file;
}

// Replace the user's home with "~" to prevent leaking the user's username in log messages.
QString canonicalLogMessage(QString msg)
{
    // Replace the user's home with "~" to prevent leaking the user's username in log messages.
    return msg.replace(QDir::homePath(), QStringLiteral("~"));
}

void logMessageHandler(QtMsgType type, const QMessageLogContext& ctxt, const QString& msg)
{
    // Silence qWarning spam due to bug in QTextBrowser (trying to open a file for base64 images)
    if (QString::fromUtf8(ctxt.function)
            == QStringLiteral("virtual bool QFSFileEngine::open(QIODevice::OpenMode)")
        && msg == QStringLiteral("QFSFileEngine::open: No file name specified")) {
        return;
    }
    if (msg.startsWith("Unable to find any suggestion for")) {
        // Prevent sonnet's complaints from leaking user chat messages to logs
        return;
    }

    if (msg
        == QStringLiteral(
            "attempted to send message with network family 10 (probably IPv6) on IPv4 socket")) {
        // non-stop c-toxcore spam for IPv4 users: https://github.com/TokTok/c-toxcore/issues/1432
        return;
    }

    // 【日志暴涨修复】正式运行只把信息/警告/错误/致命写进日志文件。
    // 调试级日志（每次重绘、每条群消息、每次拖动…）默认丢弃，
    // 需要完整现场时设环境变量 QTOX_DIAG_LOG=1 再启动。
    if (type == QtDebugMsg && !qtoxDiagLogEnabled()) {
        return;
    }

    // 【日志降噪】Qt 的 connectSlotsByName 提示属于"控件名与槽函数不同名"的正常现象，
    // 每开一个聊天窗口就报几条，对用户没有任何意义；需要时再用 QTOX_DIAG_LOG=1 查看。
    if (!qtoxDiagLogEnabled()
        && msg.contains(QStringLiteral("QMetaObject::connectSlotsByName: No matching signal for"))) {
        return;
    }

    // 【日志降噪】头像文件缺失时会自动回退成字母头像，属于正常情况，不再当警告刷屏。
    if (!qtoxDiagLogEnabled() && msg.contains(QStringLiteral("[ErrLog] op=avatar_load"))) {
        return;
    }

    const QString file = canonicalLogFilePath(ctxt.file);
    const QString category =
        (ctxt.category != nullptr) ? QString::fromUtf8(ctxt.category) : QStringLiteral("default");
    if ((type == QtDebugMsg && category == QStringLiteral("tox.core")
         && (file == QStringLiteral("rtp.c") || file == QStringLiteral("video.c")))
        || (file == QStringLiteral("bwcontroller.c") && msg.contains("update"))) {
        // Don't log verbose toxav messages.
        return;
    }

    // 保留错误码和必要上下文，避免旧版 120 字截断掩盖根因。
    const QString level = type == QtFatalMsg ? QStringLiteral("F")
        : type == QtCriticalMsg ? QStringLiteral("C")
        : type == QtWarningMsg ? QStringLiteral("W")
        : type == QtInfoMsg ? QStringLiteral("I") : QStringLiteral("D");
    // 窗口诊断含坐标、边框及原生摆放，需完整保留，避免关键字段被截断。
    const bool geometryDiagnostic = type == QtInfoMsg && msg.startsWith(QStringLiteral("[WindowGeometryDiag]"));
    const int limit = (geometryDiagnostic || type == QtCriticalMsg || type == QtFatalMsg) ? 4096 : 768;
    const QString body = canonicalLogMessage(msg).simplified().left(limit);
    const QByteArray line = (QDateTime::currentDateTime().toString("HH:mm:ss.zzz ")
        + level + QLatin1Char(' ') + QFileInfo(file).fileName() + QLatin1Char(':')
        + QString::number(ctxt.line) + QLatin1Char(' ') + body + QLatin1Char('\n')).toUtf8();
    static thread_local bool handling = false;
    if (handling)
        return;
    handling = true;
#ifdef LOG_TO_FILE
    const bool accepted = qtoxWriteDailyLog(type, line);
#else
    const bool accepted = true;
#endif
    if (accepted)
        fwrite(line.constData(), 1, line.size(), stderr);
    handling = false;
}

bool toxURIEventHandler(const QByteArray& eventData, void* userData)
{
    auto* uriDialog = static_cast<ToxURIDialog*>(userData);
    if (!eventData.startsWith("tox:")) {
        return false;
    }

    if (uriDialog == nullptr) {
        return false;
    }

    uriDialog->handleToxURI(QString::fromUtf8(eventData));
    return true;
}

// 【自定义】启动早期部署自检：开机自启出现过"缺少依赖"（libtoxcore/ffmpeg 等 DLL 找不全）
// 导致无法启动的案例。导入表 DLL 缺失时进程在 main 之前就死掉，那种情况本函数跑不到；
// 但只要程序能起来，就在这里把部署现场完整记一笔，下次出问题可直接对比：
//   - 当前 exe 路径 / 运行目录
//   - 注册表 Run 键（开机自启命令）实际指向哪里
//   - 关键依赖 DLL 逐项是否存在（Qt、libtoxcore、ffmpeg 系列）
//   - 目录内 DLL 总数、Qt 平台插件是否存在
// 这样"Run 键指错目录 / 目录被清空或隔离 / exe 与 DLL 版本漂移"都能一眼从日志定位。
void logDeployCheck(const QString& currentProfile)
{
#ifdef Q_OS_WIN
    const QString exe = QCoreApplication::applicationFilePath();
    const QFileInfo exeInfo(exe);
    const QString dir = exeInfo.absolutePath();

    qInfo().nospace() << "[DeployCheck] exe=" << exe
                       << " dir=" << dir
                       << " cwd=" << QDir::currentPath()
                       << " profile=" << currentProfile;

    {
        HANDLE token = nullptr;
        if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
            TOKEN_ELEVATION elev{};
            DWORD cb = sizeof(elev);
            if (GetTokenInformation(token, TokenElevation, &elev, sizeof(elev), &cb) && elev.TokenIsElevated) {
                qWarning().nospace() << "[DeployCheck] 当前进程处于管理员提权状态 (Elevated=1)，"
                                     << "Windows UIPI 会拦截普通权限资源管理器向 qTox 拖放文件";
            }
            CloseHandle(token);
        }
    }

    QSettings runKey(
        QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"),
        QSettings::NativeFormat);
    const QString keyName = QStringLiteral("qTox - ") + currentProfile;
    const QString runValue = runKey.value(keyName).toString();
    qInfo().nospace() << "[DeployCheck] RunKey[" << keyName << "]="
                       << (runValue.isEmpty() ? QStringLiteral("<未设置>") : runValue);
    if (!runValue.isEmpty()) {
        // Run 命令解析出的 exe 路径（cmd /c cd /d "dir" && "exe" -p "profile" 或直接 "exe"）
        QRegularExpression re{QStringLiteral(R"raw("([^"]+\\qtox\.exe)")raw"),
                              QRegularExpression::CaseInsensitiveOption};
        const QRegularExpressionMatch m = re.match(runValue);
        if (m.hasMatch()) {
            const QString runExe = m.captured(1);
            if (!QFileInfo::exists(runExe)) {
                qWarning().nospace() << "[DeployCheck] Run 键指向的 exe 不存在: " << runExe;
            } else {
                qInfo().nospace() << "[DeployCheck] Run 键 exe 存在: " << runExe;
            }
        } else {
            qWarning().nospace() << "[DeployCheck] Run 键值未能解析出 exe 路径: " << runValue;
        }
    }

    // 关键依赖 DLL 检查（部署目录是扁平布局：exe 与全部 DLL/插件同目录）
    const QStringList keyDlls = {
        QStringLiteral("Qt6Core.dll"), QStringLiteral("Qt6Gui.dll"),
        QStringLiteral("Qt6Widgets.dll"), QStringLiteral("libtoxcore.dll"),
    };
    int missingCount = 0;
    for (const QString& dll : keyDlls) {
        if (!QFileInfo(dir + QLatin1Char('/') + dll).exists()) {
            qWarning().nospace() << "[DeployCheck] 缺少依赖: " << dll;
            ++missingCount;
        }
    }
    if (missingCount == 0) {
        qInfo().nospace()
            << "[DeployCheck] 关键依赖 DLL 全部存在 (Qt6Core/Gui/Widgets + libtoxcore)";
    }

    // ffmpeg 系列：按前缀枚举，缺一个就会在启动期判定为"缺好几个依赖"。
    // 注意 Windows 构建产出的文件名**不带 lib 前缀**(avcodec-62.dll 等),
    // 而 Linux 的 .so 才是 libavcodec.so.N。通配符必须同时覆盖两种命名,
    // 否则 Windows 上永远匹配到 0 个 -> 每次启动都误报"ffmpeg 缺失"。
    const QStringList ffDlls = QDir(dir).entryList(
        {QStringLiteral("avcodec-*.dll"), QStringLiteral("avformat-*.dll"),
         QStringLiteral("avutil-*.dll"), QStringLiteral("avfilter-*.dll"),
         QStringLiteral("avdevice-*.dll"), QStringLiteral("swscale-*.dll"),
         QStringLiteral("swresample-*.dll"),
         /* Linux 风格命名, 兼容交叉构建出来的目录 */
         QStringLiteral("libav*.dll"), QStringLiteral("libsw*.dll"),
         QStringLiteral("libpostproc*.dll")},
        QDir::Files, QDir::Name);

    // ffmpeg 主库齐全 = avcodec / avformat / avutil 三者都在(允许带版本号后缀)
    const auto hasFfMain = [&ffDlls](const QString& stem) {
        for (const QString& f : ffDlls) {
            if (f.startsWith(stem) || f.startsWith(QStringLiteral("lib") + stem)) {
                return true;
            }
        }
        return false;
    };
    const bool ffMainOk = hasFfMain(QStringLiteral("avcodec"))
                          && hasFfMain(QStringLiteral("avformat"))
                          && hasFfMain(QStringLiteral("avutil"));
    if (ffMainOk) {
        qInfo().nospace() << "[DeployCheck] ffmpeg 系列 DLL 数量=" << ffDlls.size()
                           << " 主库齐全 (avcodec/avformat/avutil)";
    } else {
        qWarning().nospace() << "[DeployCheck] ffmpeg 主 DLL 缺失/不全 (avformat/avcodec/avutil)，"
                             << "当前目录内 ffmpeg 系列共 " << ffDlls.size() << " 个";
    }

    // 目录内全部 DLL 总数 + 平台插件
    const int totalDll = QDir(dir).entryList({QStringLiteral("*.dll")}, QDir::Files, QDir::Name).size();
    const QString platformPlugin = dir + QLatin1String("/platforms/qwindows.dll");
    qInfo().nospace() << "[DeployCheck] 目录 DLL 总数=" << totalDll << " 平台插件="
                       << (QFileInfo::exists(platformPlugin) ? QStringLiteral("存在")
                                                             : QStringLiteral("缺失!"));
#else
    Q_UNUSED(currentProfile)
    // 非 Windows：只记录运行目录，便于与资源/崩溃等其他启动期问题对比
    qInfo().nospace() << "[DeployCheck] exe=" << QCoreApplication::applicationFilePath()
                       << " cwd=" << QDir::currentPath();
#endif
}
} // namespace

AppManager::AppManager(int& argc, char** argv)
    : qapp([&] {
        preConstructionInitialization();
        auto* application = new QApplication(argc, argv);
        QtPluginPaths::enforce();
        return application;
    }())
    , messageBoxManager(new MessageBoxManager(nullptr))
    , settings(new Settings(*messageBoxManager))
    , ipc(new IPC(settings->getCurrentProfileId()))
{
}

void AppManager::preConstructionInitialization()
{
    qInstallMessageHandler(logMessageHandler);
    QtPluginPaths::prepare();
}

int AppManager::startGui(QCommandLineParser& parser)
{
    watchUpdateStartupReady(parser.value(QStringLiteral("update-ready-file")));
    if (ipc->isAttached()) {
        connect(settings.get(), &Settings::currentProfileIdChanged, ipc.get(), &IPC::setProfileId);
    } else {
#ifndef Q_OS_ANDROID
        qWarning() << "Can't init IPC, maybe we're in a jail? Continuing with reduced multi-client "
                      "functionality.";
#endif
    }

#ifdef LOG_TO_FILE
    qtoxConfigureDailyLog(settings->getPaths().getErrorLogDirPath());
    auto* logTimer = new QTimer(this);
    connect(logTimer, &QTimer::timeout, this, [] { qtoxMaintainDailyLog(); });
    logTimer->start(60 * 1000);
    qInfo() << "日志按本地日期记录，保留今天及前两天，每日文件上限 8 MiB";
#endif

    // 【自定义】启动早期部署自检（见 logDeployCheck 注释）：记录 exe/Run 键/依赖 DLL 现场
    logDeployCheck(settings->getCurrentProfile());

#ifdef Q_OS_WASM
    mountIndexedDbFilesystem();
#endif

#ifdef Q_OS_WIN
    // Windows 的相邻 DLL 规则不能带到 Linux，尤其不能从当前工作目录加载插件。
    QCoreApplication::addLibraryPath(QCoreApplication::applicationDirPath());
    QApplication::addLibraryPath("platforms");
#endif

    qInfo() << "Commit:" << VersionInfo::gitVersion();
    // 构建时间戳: gitVersion 是 CMake 配置期烘焙的, 提交后不刷新, 没法用来判断
    // 跑的是哪个包(实测连续三次都因此无法确认虚拟机里装的是不是最新构建)。
    // __DATE__/__TIME__ 是编译期常量, 每次构建都变, 用来核对测试版本。
    qInfo() << "BuildStamp:" << __DATE__ << __TIME__;
    qInfo() << "Process ID:" << QCoreApplication::applicationPid();

    QString profileName;
    bool autoLogin = settings->getAutoLogin();
    qDebug() << "startGui: autoLogin from settings=" << autoLogin;

    uint32_t ipcDest = 0;
    bool doIpc = ipc->isAttached();
    QString eventType;
    QString firstParam;
    if (parser.isSet("p")) {
        profileName = parser.value("p");
        if (!Profile::exists(profileName, settings->getPaths())) {
            qWarning() << "-p profile" << profileName + ".tox" << "doesn't exist, opening login screen";
            doIpc = false;
            autoLogin = false;
        } else {
            ipcDest = Settings::makeProfileId(profileName);
            autoLogin = true;
        }
    } else if (parser.isSet("l")) {
        qDebug() << "startGui: parser.isSet(l) = true";
        doIpc = false;
        autoLogin = false;
    } else {
        qDebug() << "startGui: parser.isSet(l) = false, using current profile";
        profileName = settings->getCurrentProfile();
    }
    qDebug() << "startGui: after parser checks, autoLogin=" << autoLogin << " profileName=" << profileName;

    if (parser.positionalArguments().empty()) {
        eventType = "activate";
    } else {
        firstParam = parser.positionalArguments()[0];
        // Tox URIs. If there's already another qTox instance running, we ask it to handle the URI
        // and we exit
        // Otherwise we start a new qTox instance and process it ourselves
        if (firstParam.startsWith("tox:")) {
            eventType = "uri";
        } else if (firstParam.endsWith(".tox")) {
            eventType = ToxSave::eventHandlerKey;
        } else {
            qCritical() << "Invalid argument";
            return EXIT_FAILURE;
        }
    }

    // ===== 多开账号支持：注释掉 IPC 单例检测，允许多实例同时运行 =====
    // 原代码在检测到已有 qTox 实例运行时直接退出，
    // 现在跳过此检测，用户可以同时启动多个账号
    // if (doIpc && !ipc->isCurrentOwner()) {
    //     const time_t event = ipc->postEvent(eventType, firstParam.toUtf8(), ipcDest);
    //     if (ipc->waitUntilAccepted(event, 2)) {
    //         if (eventType == "activate") {
    //             qDebug()
    //                 << "Another qTox instance is already running. If you want to start a second "
    //                    "instance, please open login screen (qtox -l) or start with a profile (qtox "
    //                    "-p <profile name>).";
    //         } else {
    //             qDebug() << "Event" << eventType << "was handled by other client.";
    //         }
    //         return EXIT_SUCCESS;
    //     }
    // }

    if (!Settings::verifyProxySettings(parser)) {
        return -1;
    }

    // TODO(kriby): Consider moving application initializing variables into a globalSettings object
    //  note: Because Settings is shouldering global settings as well as model specific ones it
    //  cannot be integrated into a central model object yet
    cameraSource = std::make_unique<CameraSource>(*settings);
    nexus = std::make_unique<Nexus>(*settings, *messageBoxManager, *cameraSource, *ipc);
    // Autologin
    // TODO (kriby): Shift responsibility of linking views to model objects from nexus
    // Further: generate view instances separately (loginScreen, mainGUI, audio)
    Profile* profile = nullptr;
    qDebug() << "startGui: before autologin check, autoLogin=" << autoLogin << " profileName=" << profileName;
    if (autoLogin && Profile::exists(profileName, settings->getPaths())
        && !Profile::isEncrypted(profileName, settings->getPaths())) {
        // Release ownership temporarily because we're calling Qt slot bootstrapWithProfile below.
        profile = Profile::loadProfile(profileName, QString(), *settings, &parser, *cameraSource,
                                       *messageBoxManager)
                      .release();
        if (profile == nullptr) {
            qCritical() << "自动登录失败: profile" << profileName;
            QMessageBox::information(nullptr, tr("错误"), tr("自动加载档案失败。"));
        }
    }
    if (profile != nullptr) {
        nexus->bootstrapWithProfile(profile);
    } else {
        nexus->setParser(&parser);
        const int returnval = nexus->showLogin(profileName);
        if (returnval == QDialog::Rejected) {
            return -1;
        }
        profile = nexus->getProfile();
    }

    uriDialog = std::make_unique<ToxURIDialog>(nullptr, profile->getCore(), *messageBoxManager);

    if (ipc->isAttached()) {
        // Start to accept Inter-process communication
        ipc->registerEventHandler("uri", &toxURIEventHandler, uriDialog.get());
        nexus->registerIpcHandlers();
    }

    // Event was not handled by already running instance therefore we handle it ourselves
    if (eventType == "uri") {
        uriDialog->handleToxURI(firstParam);
    } else if (eventType == ToxSave::eventHandlerKey) {
        nexus->handleToxSave(firstParam);
    }

    connect(qapp.get(), &QApplication::aboutToQuit, this, &AppManager::cleanup);

    return 0;
}

int AppManager::run()
{
    // Terminating signals are connected directly to quit() without any filtering.
    connect(&PosixSignalNotifier::globalInstance(), &PosixSignalNotifier::terminatingSignal,
            qapp.get(), &QApplication::quit);
    PosixSignalNotifier::watchCommonTerminatingSignals();

    // User signal 1 is used to screenshot the application.
    connect(&PosixSignalNotifier::globalInstance(), &PosixSignalNotifier::usrSignal, qapp.get(),
            [this](PosixSignalNotifier::UserSignal signal) {
                if (signal == PosixSignalNotifier::UserSignal::Screenshot) {
                    nexus->screenshot();
                }
            });
    PosixSignalNotifier::watchUsrSignals();

    QApplication::setApplicationName("qTox");
    QApplication::setDesktopFileName("io.github.qtox.qTox");
    QApplication::setApplicationVersion(QStringLiteral("%1, git commit %2 (%3)")
                                            .arg(VersionInfo::gitDescribe())
                                            .arg(VersionInfo::gitVersion())
                                            .arg(UpdateCheck::isCurrentVersionStable()
                                                     ? QStringLiteral("stable")
                                                     : QStringLiteral("unstable")));

    // Install Unicode 6.1 supporting font
    // Keep this as close to the beginning of `main()` as possible, otherwise
    // on systems that have poor support for Unicode qTox will look bad.
    if (QFontDatabase::addApplicationFont("://font/DejaVuSans.ttf") == -1) {
        qWarning() << "Couldn't load font";
    }

    const QString locale = settings->getTranslationInUse();
    // We need to init the resources in the translations_library explicitly.
    // See https://doc.qt.io/qt-5/resources.html#using-resources-in-a-library
    Q_INIT_RESOURCE(translations);
    Translator::translate(locale);

    // Process arguments
    QCommandLineParser parser;
    parser.setApplicationDescription("qTox, version: " + VersionInfo::gitVersion());
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument("uri", tr("要解析的 Tox URI"));
    parser.addOptions({
        {{"p", "profile"}, tr("启动新实例并加载指定档案。"), tr("profile")},
        {{"D", "portable"},
         tr("以便携模式启动；从该目录加载档案。"),
         tr("path", "文件系统中的目录")},
        {{"l", "login"}, tr("启动新实例并打开登录界面。")},
        {{"I", "ipv6"},
         tr("设置 IPv6 <on>/<off>。默认为开启。",
            "不应翻译 on 和 off，它们是标志值"),
         "on/off"},
        {{"U", "udp"},
         tr("设置 UDP <on>/<off>。默认为开启。",
            "不应翻译 on 和 off，它们是标志值"),
         "on/off"},
        {{"L", "lan"},
         tr("设置局域网发现 <on>/<off>。关闭 UDP 时此项将被覆盖。默认为开启。",
            "不应翻译 on 和 off，它们是标志值"),
         "on/off"},
        {{"P", "proxy"},
         tr("设置代理设置。默认为 NONE。",
            "不应翻译 NONE，它是标志值"),
         "(SOCKS5/HTTP/NONE):(ADDRESS):(PORT)"},
#ifdef UPDATE_CHECK_ENABLED
        {{"u", "update-check"}, tr("检查此程序是否正在运行最新版 qTox。")},
#endif // UPDATE_CHECK_ENABLED
    });
    QCommandLineOption updateReady(QStringLiteral("update-ready-file"), QString(), QStringLiteral("file"));
    updateReady.setFlags(QCommandLineOption::HiddenFromHelp);
    parser.addOption(updateReady);
#ifdef Q_OS_WASM
    // Set to portable mode and TCP-only for WASM.
    parser.process({"qtox", "-D", wasmConfigPath, "-U", "off", "-L", "off"});
#else
    parser.process(*qapp);
#endif

    if (parser.isSet("portable")) {
        // We don't go through settings here, because we're not making qTox
        // portable (which moves files around). Instead, we start up in
        // portable mode from the beginning without having to move any files.
        settings->getPaths().setPortable(true);
        settings->getPaths().setPortablePath(parser.value("portable"));
    }

    // If update-check is requested, do it and exit.
    if (parser.isSet("update-check")) {
        auto* updateCheck = new UpdateCheck(*settings, qapp.get());
        updateCheck->checkForUpdate();
        connect(updateCheck, &UpdateCheck::updateCheckFailed, qapp.get(), &QApplication::quit);
        connect(updateCheck, &UpdateCheck::complete, this,
                [](QString currentVersion, QString latestVersion, const QUrl& link) {
                    const QString message =
                        QStringLiteral("Current version: %1\nLatest version: %2\n%3\n")
                            .arg(currentVersion, latestVersion, link.toString());
                    // Output to stdout.
                    QTextStream(stdout) << message;
                    QApplication::quit();
                });
    } else {
        const int result = startGui(parser);
        if (result != 0) {
            return result;
        }
    }

    return QApplication::exec();
}

AppManager::~AppManager() = default;

void AppManager::cleanup()
{
    // force save early even though destruction saves, because Windows OS will
    // close qTox before cleanup() is finished if logging out or shutting down,
    // once the top level window has exited, which occurs in ~Widget within
    // ~nexus-> Re-ordering Nexus destruction is not trivial.
    if (settings) {
        settings->saveGlobal();
        settings->savePersonal();
        settings->sync();
    }

    qDebug() << "Cleanup success";

#ifdef LOG_TO_FILE
    qtoxMaintainDailyLog();
#endif
}
