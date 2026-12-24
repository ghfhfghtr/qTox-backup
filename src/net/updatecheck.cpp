/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */
#include "src/net/updatecheck.h"
#include "src/net/betachannel.h"
#include "src/net/networkrequestpolicy.h"

#include "src/net/updateversion.h"
#include "src/net/updatecache.h"
#include "src/net/updateartifact.h"
#include "src/net/updateverify.h"
#include "src/persistence/databackupmanager.h"
#include "src/persistence/settings.h"
#include "src/updater/updaterland.h"
#include "src/version.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRandomGenerator>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QObject>
#include <QSet>
#include <QStandardPaths>
#include <QTimer>
#include <QSaveFile>
#include <QRegularExpression>

#include <algorithm>
#include <cassert>
#include <optional>

namespace {
#ifdef UPDATE_CHECK_ENABLED
// 测试专用：定义 QTOX_UPDATE_TEST_SOURCE 时，客户端指向独立的 test/ 更新源，
// 用于在发布前验证完整更新链，不污染线上。正常构建不定义此宏，不受影响。
#ifdef QTOX_UPDATE_TEST_SOURCE
const QUrl manifestUrl{QStringLiteral("https://tox.ccwu.cc/test/manifest.json")};
const QUrl pauseFileUrl{QStringLiteral("https://tox.ccwu.cc/test/update_paused.json")};
#else
const QUrl manifestUrl{QStringLiteral("https://tox.ccwu.cc/manifest.json")};
// 远端暂停开关：服务端置 paused=true 时，普通用户端不再检测/下载更新。
// 开发者构建（ENABLE_STAGING）忽略此开关，始终可检测/下载。
const QUrl pauseFileUrl{QStringLiteral("https://tox.ccwu.cc/update_paused.json")};
#endif
#endif

bool matchesUpdateHash(const QString& path, const QString& expected)
{
    if (expected.isEmpty()) return false;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() <= 0) return false;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return hash.addData(&file) && QString::fromLatin1(hash.result().toHex()) == expected.toLower();
}

// 返回当前平台标识
QString currentPlatform()
{
#if defined(Q_OS_WIN)
    // Windows 也有两类安装形态，必须分开走通道：
    //  - NSIS 安装版: installer.nsi 把 deploy\bin 整个目录拷到 $INSTDIR\bin，
    //    所以同目录下必然有 updater.exe / bspatch.exe / updater.ver 三件套。
    //    这类用户只能用全量 NSIS 包更新（installMode=package），因为依赖的
    //    Qt DLL / platforms/ 插件是多个文件，单文件补丁表达不了。
    //  - 免安装/绿色版: 只有一个裸 qtox.exe（可能另带 Qt 运行库），
    //    用单文件替换或增量 patch 更新，不需要也不应该跑 NSIS 安装器。
    // 判据是三件套是否齐全（只看 updater.exe 不够: 绿色版用户若从旧安装
    // 复制过文件也可能带着它）。
    // x64 安装版沿用 windows，x86 安装版固定走 windows-x86；两者绝不互相回退。
    // 裸 exe 也按架构隔离：windows-portable / windows-x86-portable。
    // 2609.x~2610.03 的旧客户端只认 windows，行为不受新增键影响。
    {
        const QString dir = QFileInfo(QCoreApplication::applicationFilePath()).absolutePath();
        const bool nsisInstall = QFile::exists(dir + QStringLiteral("/updater.exe"))
                               && QFile::exists(dir + QStringLiteral("/bspatch.exe"))
                               && QFile::exists(dir + QStringLiteral("/updater.ver"));
#if defined(_WIN64)
        return nsisInstall ? QStringLiteral("windows") : QStringLiteral("windows-portable");
#else
        // x86 与 x64 的 DLL、updater 和安装目录不能混用。x86 没有清单条目时宁可
        // 不提供更新，也绝不回退到 windows（x64）或 windows-portable（x64）。
        return nsisInstall ? QStringLiteral("windows-x86")
                           : QStringLiteral("windows-x86-portable");
#endif
    }
#elif defined(Q_OS_ANDROID)
    return QStringLiteral("android");
#elif defined(Q_OS_LINUX)
    // AppImage 与 deb/个人副本是两条互相隔离的更新通道：AppImage 只发全量包
    // （squashfs 镜像不适合 bsdiff，且只需整体换掉外层镜像），单独用
    // linux-appimage 键。老客户端只认 linux，不会因为多了这个键而行为异常。
    if (!qEnvironmentVariableIsEmpty("APPIMAGE")) {
        return QStringLiteral("linux-appimage");
    }
    // deb 走独立通道 linux-deb。难点: deb 与 tarball 的**个人副本路径完全相同**
    // (都是 ~/.local/share/qtox/app/qtox.bin，见 platform/linux/build_deb_appimage.sh
    // 生成的 /usr/bin/qtox wrapper)，所以不能靠自身路径区分。唯一可靠的判据是
    // dpkg 管理的只读出厂种子是否存在:
    //   有种子 -> deb 安装 -> 新版本要用 pkexec dpkg -i 换整个包(linux-deb)
    //   无种子 -> tarball -> 继续原地替换个人副本(linux)
    // 若把 deb 挂在 linux 键上，tarball 用户会被要求 dpkg 装包并丢掉 diff 增量。
    if (QFile::exists(QStringLiteral("/usr/lib/qtox/app/qtox.orig"))) {
        return QStringLiteral("linux-deb");
    }
    return QStringLiteral("linux");
#else
    return QString();
#endif
}

// 返回当前平台的文件扩展名
QString platformFileExt()
{
#if defined(Q_OS_WIN)
    return QStringLiteral(".exe");
#elif defined(Q_OS_ANDROID)
    return QStringLiteral(".apk");
#else
    return QString();
#endif
}

// 计算当前已安装主程序的 SHA-256（用于判断增量包 base 是否匹配）。
// 增量包(bspatch)要求本地 exe 与生成 patch 时所用的基准字节级一致，
// 否则应用会失败或损坏程序。客户端据此在下载前就决定走全量还是增量。
// 返回空串表示无法计算（此时宁可回退全量，不冒险用增量）。
QString installedExeSha256()
{
#if defined(Q_OS_ANDROID)
    return QString();
#else
    const QString exePath = QCoreApplication::applicationFilePath();
    if (exePath.isEmpty()) {
        qWarning() << "Cannot determine installed exe path";
        return QString();
    }
    QFile f(exePath);
    if (!f.open(QIODevice::ReadOnly)) {
        qWarning() << "Cannot open installed exe for hashing:" << exePath;
        return QString();
    }
    QCryptographicHash hasher(QCryptographicHash::Sha256);
    hasher.addData(&f);
    return QString::fromLatin1(hasher.result().toHex()).toLower();
#endif
}

} // namespace

bool UpdateCheck::isCurrentVersionStable()
{
    return isVersionStable(VersionInfo::gitDescribeExact());
}

bool UpdateCheck::canInstallPackage() const
{
    // 认识 installMode=package（deb / AppImage / 安装器等多文件全量包）的最低版本。
    // 2609.25 起本客户端才带新 updater；更老的客户端遇到 package 只能提示手动安装，
    // 绝不能让旧 updater 把安装包当主程序覆盖。
    static const QString minVersion = QStringLiteral("2609.25");
    const auto minVer = tagToVersion(minVersion);
    const auto curVer = tagToVersion(VersionInfo::gitDescribe());
    return curVer && minVer && !(*minVer > *curVer);
}

bool UpdateCheck::updaterTooOld() const
{
    // 服务端没声明 updaterMin = 没设闸门（阶段一就是这种，replace 模式老 updater 也能安全跑）
    if (updaterMin_.isEmpty()) {
        return false;
    }
    const QString landed = landedUpdaterVersion();
    if (landed.isEmpty()) {
        // 拿不到本机 updater 版本：宁可保守拦住，让用户手动装，绝不自动动手写坏程序
        qWarning() << "[UpdateCheck] updaterMin=" << updaterMin_ << "but local updater version unknown; blocking auto-apply";
        return true;
    }
    const auto minVer = tagToVersion(updaterMin_);
    const auto ownVer = tagToVersion(landed);
    if (!minVer || !ownVer) {
        qWarning() << "[UpdateCheck] updaterMin/local version unparsable:" << updaterMin_ << landed << "; blocking auto-apply";
        return true;
    }
    if (*ownVer < *minVer) {
        qWarning() << "[UpdateCheck] local updater" << landed << "older than required" << updaterMin_ << "; blocking auto-apply";
        return true;
    }
    return false;
}

UpdateCheck::UpdateCheck(const Settings& settings_, QObject* parent)
    : QObject(parent)
    , settings(settings_)
{
    beta = std::make_unique<BetaChannel>(settings, this);
    connect(beta.get(), &BetaChannel::manifestReady, this, [this](const QByteArray& envelope) {
        processManifest(envelope, true);
    });
    connect(beta.get(), &BetaChannel::unavailable, this, [this] { fetchStableManifest(); });
    connect(beta.get(), &BetaChannel::joined, this, &UpdateCheck::checkForUpdate);
    connect(beta.get(), &BetaChannel::stateChanged, this, [this] {
        availableBuild.clear(); selectedVersion.clear(); expectedSha256.clear();
        fallbackUrl.clear(); fallbackHash.clear(); fallbackInstallMode.clear();
        cachedPreviousReleases_.clear();
        cancelPendingRollback();
        emit updateChannelChanged();
    });
    qRegisterMetaType<UpdateRollbackCandidate>();
    qRegisterMetaType<QList<UpdateRollbackCandidate>>();
    loadRollbackState();
    qInfo() << "qTox is running version:" << VersionInfo::gitDescribe();
    qInfo() << "Platform:" << currentPlatform();
    UpdateCache::cleanupInstalled(UpdateCache::directory(), VersionInfo::gitDescribe(), VersionInfo::buildId());
    UpdateCache::cleanupTemporaryHelpers();
    QTimer::singleShot(60000, this, [] { UpdateCache::cleanupTemporaryHelpers(); });
#ifdef UPDATE_CHECK_ENABLED
    // 长期在线也持续探测；后台失败不打扰用户，抖动避免客户端集中请求。
    updateTimer.setInterval(5 * 60 * 1000 + QRandomGenerator::global()->bounded(30001));
    connect(&updateTimer, &QTimer::timeout, this, &UpdateCheck::checkForUpdateSilently);
    updateTimer.start();
    connect(&settings, &Settings::checkUpdatesChanged, this, [this](bool enabled) {
        if (enabled) checkForUpdateSilently();
    });
    connect(&manager, &QNetworkAccessManager::finished, this, &UpdateCheck::handleResponse);
#endif
}

void UpdateCheck::checkForUpdate()
{
#ifdef UPDATE_CHECK_ENABLED
    checkForUpdateImpl(false);
#endif
}

void UpdateCheck::joinBeta(const QString& code)
{
    if (checkInProgress || downloadActive || readyToInstall || beta->busy()) {
        emit beta->error(tr("正在检查或处理更新，请完成后再加入内测。")); return;
    }
    beta->join(code);
}

void UpdateCheck::leaveBeta()
{
    if (checkInProgress || downloadActive || readyToInstall || beta->busy()) {
        emit beta->error(tr("正在检查或处理更新，请完成后再切换通道。")); return;
    }
    beta->leave();
    if (!beta->enabled()) checkForUpdate();
}

void UpdateCheck::checkForUpdateSilently()
{
#ifdef UPDATE_CHECK_ENABLED
    checkForUpdateImpl(true);
#endif
}

void UpdateCheck::checkForUpdateImpl(bool silent)
{
#ifdef UPDATE_CHECK_ENABLED
    if (checkInProgress) {
        if (!silent) { silentlyCheck = false; emit checking(); }
        return;
    }
    if (downloadActive || readyToInstall) return;
    UpdateCache::cleanupInstalled(UpdateCache::directory(), VersionInfo::gitDescribe(), VersionInfo::buildId());
    UpdateCache::cleanupTemporaryHelpers();
    silentlyCheck = silent;

    if (!settings.getCheckUpdates()) {
        qInfo() << "Update check disabled by settings; skipping check";
        if (!silent) emit updateCheckFailed();
        return;
    }

    checkInProgress = true;
    if (!silent) emit checking();
    manager.setProxy(settings.getProxy());
    // 先拉远端暂停开关；未暂停（或开发者构建）时再继续拉 manifest
    QNetworkRequest pauseReq{pauseFileUrl};
    NetworkRequestPolicy::applyCompatibilityPolicy(pauseReq);
    pauseReq.setAttribute(QNetworkRequest::CacheLoadControlAttribute,
                          QNetworkRequest::PreferNetwork);
    pauseReq.setTransferTimeout(30000);
    manager.get(pauseReq)->setProperty("qtoxUpdateRequest", "pause");
#endif
}

void UpdateCheck::fetchManifest()
{
    if (beta->enabled()) beta->fetchManifest();
    else fetchStableManifest();
}

void UpdateCheck::fetchStableManifest(bool legacy)
{
#ifdef UPDATE_CHECK_ENABLED
    checkInProgress = true;
    QNetworkRequest request{legacy ? manifestUrl : manifestUrl.resolved(QUrl(QStringLiteral("manifest-v2.json")))};
    NetworkRequestPolicy::applyCompatibilityPolicy(request);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute,
                         QNetworkRequest::PreferNetwork);
    request.setTransferTimeout(30000);
    manager.get(request)->setProperty("qtoxUpdateRequest", legacy ? "manifest" : "manifest-v2");
#endif
}

void UpdateCheck::handleResponse(QNetworkReply* reply)
{
    assert(reply != nullptr);
    if (reply == nullptr) {
        qWarning() << "Update check returned null reply, ignoring";
        return;
    }

    // 按请求用途分流，不依赖 finished 回调中下载指针的清理顺序。
    const QString kind = reply->property("qtoxUpdateRequest").toString();
    if (kind.isEmpty()) return;
    if (kind == QStringLiteral("rollback-index")) {
        rollbackCheckInProgress = false;
        const auto networkError = reply->error();
        const QByteArray body = (networkError == QNetworkReply::NoError) ? reply->readAll() : QByteArray{};
        reply->deleteLater();
        if (downloadActive || readyToInstall) return;
        processRollbackIndexResponse(body, networkError != QNetworkReply::NoError);
        return;
    }
    if (downloadActive || readyToInstall) {
        checkInProgress = false;
        reply->deleteLater();
        return;
    }
    if (kind != QStringLiteral("pause") || reply->error() != QNetworkReply::NoError)
        checkInProgress = false;

#ifdef UPDATE_CHECK_ENABLED
    if (kind == QStringLiteral("manifest-v2")
        && reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 404) {
        reply->deleteLater();
        fetchStableManifest(true);
        return;
    }
    if (reply->error() != QNetworkReply::NoError) {
        qWarning() << "[UpdateCheck] request failed:" << reply->url().toString()
                   << "error:" << static_cast<int>(reply->error());
        if (!silentlyCheck) {
            emit updateCheckFailed();
        }
        reply->deleteLater();
        return;
    }

    // 远端暂停开关：若服务端置暂停，普通用户直接视为已是最新，不再检测/下载
    if (kind == QStringLiteral("pause")) {
        const QByteArray pauseBody = reply->readAll();
        const bool paused =
            QJsonDocument::fromJson(pauseBody).object()["paused"].toBool(false);
        reply->deleteLater();
#ifdef ENABLE_STAGING
        // 开发者构建：忽略暂停开关，继续正常检查更新
        qInfo() << "Developer build (ENABLE_STAGING): ignoring update pause flag";
        fetchManifest();
#else
        if (paused) {
            checkInProgress = false;
            qInfo() << "[UpdateCheck] server paused updates; hiding update";
            emit upToDate();
        } else {
            fetchManifest();
        }
#endif
        return;
    }

    const auto result = reply->readAll();
    reply->deleteLater();
    processManifest(result, false);
#endif
}

void UpdateCheck::processManifest(const QByteArray& result, bool fromBeta)
{
    checkInProgress = false;
#ifdef UPDATE_CHECK_ENABLED
    const auto fail = [this, fromBeta] {
        if (fromBeta) fetchStableManifest();
        else if (!silentlyCheck) emit updateCheckFailed();
    };


    // ---- 先验签，再信任（verify-before-trust） ----
    // manifest 是签名信封 {schema, payload(BASE64), signature(BASE64)}。
    // 只有内置公钥验签通过的内容才可信任；验签失败直接拒绝，绝不用未验签数据。
    QByteArray payloadBytes;
    if (!verifyUpdateManifest(result, &payloadBytes)) {
        qWarning() << "[UpdateCheck] manifest signature verification failed (tampered or wrong key)";
        fail();
        return;
    }

    processVerifiedManifest(payloadBytes, fromBeta);
#endif
}

// 只供验签成功后的内部路径调用，普通入口不得直接解析未验签的更新记录。
void UpdateCheck::processVerifiedManifest(const QByteArray& payloadBytes, bool fromBeta)
{
#ifdef UPDATE_CHECK_ENABLED
    if (downloadActive || readyToInstall) return;
    const auto fail = [this, fromBeta] {
        if (fromBeta) fetchStableManifest();
        else if (!silentlyCheck) emit updateCheckFailed();
    };
    const QJsonDocument doc = QJsonDocument::fromJson(payloadBytes);
    const QJsonObject jObject = doc.object();

    const QString latestVersion = jObject["latest"].toString();
    if (latestVersion.isEmpty()) {
        qWarning() << "[UpdateCheck] no 'latest' field in manifest";
        fail();
        return;
    }

    const QString minSupported = jObject["minSupported"].toString();
    const auto currentVer = tagToVersion(VersionInfo::gitDescribe());

    if (!minSupported.isEmpty() && currentVer) {
        const auto minVer = tagToVersion(minSupported);
        if (minVer && *currentVer < *minVer) {
            qWarning() << "Current version" << *currentVer << "below minimum" << *minVer;
        }
    }

    const auto availableVer = tagToVersion(latestVersion);
    if (!availableVer) {
        qWarning() << "[UpdateCheck] cannot parse latest version:" << latestVersion;
        fail();
        return;
    }

    emit complete(VersionInfo::gitDescribe(), latestVersion, QUrl());

    if (!isCurrentVersionStable()) {
        qWarning() << "Currently running an untested/unstable version of qTox";
        emit versionIsUnstable();
    }

    const QString remoteChannel = jObject["channel"].toString();
    if ((!fromBeta && remoteChannel == QStringLiteral("beta"))
        || (fromBeta && remoteChannel != QStringLiteral("beta"))) {
        if (fromBeta) fetchStableManifest();
        else if (!silentlyCheck) emit updateCheckFailed();
        return;
    }
    availableBuild = jObject["build"].toString();
    if ((!availableBuild.isEmpty() && !QRegularExpression(QStringLiteral("^[0-9]{10,14}$")).match(availableBuild).hasMatch())
        || (fromBeta && availableBuild.isEmpty())) { fail(); return; }
    rollbackFloorVersion_ = jObject[QStringLiteral("minRollbackSupported")].toString();
    if (jObject.contains(QStringLiteral("previousReleases"))) {
        cachedPreviousReleases_ = parseRollbackEntries(
            jObject.value(QStringLiteral("previousReleases")).toArray(), rollbackFloorVersion_);
    }
    selectedVersion = latestVersion;
    selectedFromBeta_ = fromBeta;
    if (currentVer && isBuildUpdateAvailable(*currentVer, VersionInfo::buildId(), *availableVer, availableBuild)) {
        if (silentlyCheck && isUpdateVersionSkipped(latestVersion, availableBuild, fromBeta)) {
            qInfo() << "[UpdateCheck] 后台检查跳过用户已回退版本:" << latestVersion << availableBuild;
            emit upToDate();
            return;
        }
        cancelPendingRollback();
        qInfo() << "Update available:" << currentVer->toString() << "->" << availableVer->toString();

        const QString platform = platformOverride_.isEmpty() ? currentPlatform() : platformOverride_;
        selectedPlatform_ = platform;
        const QJsonArray releases = jObject["releases"].toArray();
        QString diffUrl;
        QString fullUrl;
        QString diffHash;
        QString fullHash;
        QString diffBaseHash;
        installMode_ = QStringLiteral("replace");
        selectedProgram = {};
        selectedBaseHash.clear();
        usingDiffPatch_ = false;
        updaterMin_.clear();
        fallbackUrl.clear();
        fallbackHash.clear();
        fallbackInstallMode.clear();

        const QString runtimeDir = runtimeDirectoryForPlatform(platform);
        const QString expectedProgramType = UpdateArtifact::expectedProgramType(platform);

        for (const QJsonValue& r : releases) {
            const QJsonObject rel = r.toObject();
            if ((!availableBuild.isEmpty() && rel["build"].toString() != availableBuild)
                || rel["to"].toString() != availableVer->toString()) {
                continue;
            }

            const QJsonObject platforms = rel["platforms"].toObject();
            if (platforms.isEmpty()) {
                // 兼容旧格式（无 platforms 字段）
                fullUrl = rel["fullUrl"].toString();
                diffUrl = rel["diffUrl"].toString();
                fullHash = rel["fullHash"].toString();
                diffHash = rel["diffHash"].toString();
                diffBaseHash = rel["diffBaseHash"].toString();
            } else {
                QJsonObject plat = platforms[platform].toObject();
                // 完整安装包仍是兜底通道；仅当运行库哈希与基准主程序完全一致时，才优先使用轻量级单文件/增量替换
                const QJsonObject package = plat;
                const QJsonObject program = plat.value(QStringLiteral("program")).toObject();
                if (!program.isEmpty() && !jObject["binaryOnly"].toBool()
                    && !expectedProgramType.isEmpty()
                    && package.value(QStringLiteral("installMode")).toString() == QStringLiteral("package")
                    && package.value(QStringLiteral("fullUrl")).toString().startsWith(QStringLiteral("https://"))
                    && QRegularExpression(QStringLiteral("^[a-fA-F0-9]{64}$"))
                           .match(package.value(QStringLiteral("fullHash")).toString()).hasMatch()
                    && QUrl(program.value(QStringLiteral("fullUrl")).toString()).scheme() == QStringLiteral("https")
                    && QRegularExpression(QStringLiteral("^[a-fA-F0-9]{64}$"))
                           .match(program.value(QStringLiteral("fullHash")).toString()).hasMatch()) {
                    const QString base = currentInstalledExeSha256();
                    if (UpdateArtifact::compatibleProgramForPlatform(program, platform, runtimeDir, base)) {
                        plat = program;
                    }
                }
                if (jObject["binaryOnly"].toBool() && plat.isEmpty()) {
                    emit upToDate();
                    return;
                }
                const QString artifactType = plat["artifactType"].toString();
                if (!expectedProgramType.isEmpty() && artifactType == expectedProgramType) {
                    selectedBaseHash = currentInstalledExeSha256();
                    if (!UpdateArtifact::compatibleProgramForPlatform(plat, platform, runtimeDir, selectedBaseHash)) {
                        selectedBaseHash.clear();
                        emit updateBlocked(tr("此版本需要兼容的基础版本，请使用完整安装包更新"));
                        return;
                    }
                    selectedProgram = plat;
                } else if (artifactType.endsWith(QStringLiteral("-program"))) {
                    fail();
                    return;
                } else if (jObject["binaryOnly"].toBool()) {
                    fail();
                    return;
                }
                fullUrl = plat["fullUrl"].toString();
                diffUrl = plat["diffUrl"].toString();
                fullHash = plat["fullHash"].toString();
                diffHash = plat["diffHash"].toString();
                diffBaseHash = plat["diffBaseHash"].toString();
                // 缺省即旧行为：单文件整体替换。声明 package 的包（deb/AppImage/安装器）
                // 必须交给新 updater 装，老客户端只能提示手动安装。
                const QString mode = plat["installMode"].toString();
                if (!mode.isEmpty()) {
                    if (mode != QStringLiteral("package") && mode != QStringLiteral("replace")) { fail(); return; }
                    installMode_ = mode;
                }
                // 【阶段一安全网】服务端可声明"本次更新至少需要 updaterMin 版本的
                // updater 才能自动动手"。本机 updater 比它旧就只提示手动下载。
                updaterMin_ = plat["updaterMin"].toString();
                if (plat == program && !program.isEmpty()) {
                    fallbackUrl = package["fullUrl"].toString();
                    fallbackHash = package["fullHash"].toString();
                    fallbackInstallMode = QStringLiteral("package");
                }
            }

            if (!fullUrl.isEmpty()) break;
        }

        if (fullUrl.isEmpty()) {
            qWarning() << "[UpdateCheck] no download available for platform:" << platform
                       << "from-version:" << VersionInfo::gitDescribe()
                       << "to-version:" << availableVer->toString();
            fail();
                return;
        }

        if (QUrl(fullUrl).scheme() != QStringLiteral("https")
            || !QRegularExpression(QStringLiteral("^[a-fA-F0-9]{64}$")).match(fullHash).hasMatch()) {
            fail(); return;
        }
        // 决策是否用增量包：
        // 1) 必须有 diffUrl，且 diffBaseHash、diffHash 都齐全 —— 缺 diffHash 就没法在下载后
        //    校验增量包完整性（only TLS 不足以防中间人调包），必须回退全量，绝不裸用增量；
        // 2) 当前已安装主程序的 SHA-256 必须与 diffBaseHash 字节一致，
        //    否则 bspatch 必然失败/损坏程序，回退到全量单文件或完整包（总能成功更新）。
        bool useDiff = false;
        const QRegularExpression hex64(QStringLiteral("^[a-fA-F0-9]{64}$"));
        if (platform != QStringLiteral("linux-appimage")
            && !fromBeta && !(*currentVer == *availableVer) && !diffUrl.isEmpty()
            && QUrl(diffUrl).scheme() == QStringLiteral("https")
            && hex64.match(diffHash).hasMatch() && hex64.match(diffBaseHash).hasMatch()) {
            const QString installedHash = currentInstalledExeSha256();
            if (installedHash.isEmpty()) {
                qWarning() << "Cannot hash installed exe; falling back to full package";
            } else if (installedHash == diffBaseHash.toLower()) {
                qInfo() << "Installed exe matches diff base; using incremental patch";
                useDiff = true;
            } else {
                qWarning() << "Installed exe does not match diff base"
                           << "(local" << installedHash.left(12)
                           << "!= base" << diffBaseHash.left(12)
                           << "); falling back to full package";
            }
        } else if (!diffUrl.isEmpty()) {
            qWarning() << "diffUrl present but unusable or diffBaseHash/diffHash invalid; falling back to full package";
        }
        usingDiffPatch_ = useDiff;

        // 优先用增量包；记录对应哈希用于下载后完整性校验。
        // 同时保存完整包 URL+hash 作为兜底（增量校验失败时自动回退完整单文件或安装包）
        QString targetLink;
        if (useDiff) {
            targetLink = diffUrl;
            expectedSha256 = diffHash;
            fallbackUrl = fullUrl;
            fallbackHash = fullHash;
            fallbackInstallMode.clear();
        } else {
            targetLink = fullUrl;
            expectedSha256 = fullHash;
        }
        emit updateAvailable(latestVersion, QUrl{targetLink});
    } else {
        if (currentVer) {
            qInfo() << "qTox is up to date:" << *currentVer;
        }
        emit upToDate();
    }

#endif
}

UpdateCheck::~UpdateCheck()
{
    downloadRetryTimer.stop();
    if (downloadReply) {
        disconnect(downloadReply, nullptr, this, nullptr);
        downloadReply->abort();
    }
    downloadFile.close();
}

void UpdateCheck::downloadUpdate(const QString& url, const QString& targetPath)
{
    if (downloadActive) return;
    downloadActive = true;
    beta->cancelPending();
    checkInProgress = false;
    downloadRetries = 0;
    downloadUrl = url;
    downloadTargetPath = targetPath;
    downloadHash = expectedSha256.toLower();
    downloadEtag.clear();
    if (matchesUpdateHash(targetPath, downloadHash)) {
        downloadActive = false;
        const qint64 size = QFileInfo(targetPath).size();
        emit downloadProgress(size, size);
        readyToInstall = true;
        emit downloadFinished(targetPath);
        return;
    }
    QFile metadata(targetPath + QStringLiteral(".part.json"));
    QJsonObject saved;
    if (metadata.open(QIODevice::ReadOnly)) saved = QJsonDocument::fromJson(metadata.readAll()).object();
    metadata.close();
    // 只有同一地址、同一已验签哈希的部分文件才允许续传，跨版本绝不拼接。
    if (downloadHash.isEmpty() || saved["url"].toString() != url
        || saved["sha256"].toString() != downloadHash) {
        if (QFile::exists(targetPath + ".part") && !QFile::remove(targetPath + ".part")) {
            finishDownloadFailure(QStringLiteral("无法清理旧下载，请检查磁盘权限"));
            return;
        }
    } else {
        downloadEtag = saved["etag"].toString();
    }
    downloadFile.setFileName(targetPath + QStringLiteral(".part"));
    downloadRetryTimer.setSingleShot(true);
    disconnect(&downloadRetryTimer, nullptr, this, nullptr);
    connect(&downloadRetryTimer, &QTimer::timeout, this, &UpdateCheck::beginDownloadAttempt);
    saveDownloadMetadata();
    beginDownloadAttempt();
}

void UpdateCheck::saveDownloadMetadata()
{
    QSaveFile metadata(downloadTargetPath + QStringLiteral(".part.json"));
    if (!metadata.open(QIODevice::WriteOnly)) return;
    const QJsonObject saved{{"url", downloadUrl}, {"sha256", downloadHash}, {"etag", downloadEtag}};
    const QByteArray bytes = QJsonDocument(saved).toJson(QJsonDocument::Compact);
    if (metadata.write(bytes) == bytes.size()) metadata.commit();
}

void UpdateCheck::beginDownloadAttempt()
{
    if (!downloadActive || downloadReply) return;
    if (!downloadFile.open(QIODevice::ReadWrite)) {
        finishDownloadFailure(QStringLiteral("无法写入下载文件：%1").arg(downloadFile.errorString()));
        return;
    }
    downloadOffset = downloadFile.size();
    if (downloadHash.isEmpty() && downloadOffset > 0) {
        if (!downloadFile.resize(0)) {
            finishDownloadFailure(QStringLiteral("无法重置不支持续传的旧更新包"));
            return;
        }
        downloadOffset = 0;
    }
    downloadTotal = -1;
    downloadResponseAccepted = false;
    downloadRestartFresh = false;
    downloadWriteError.clear();
    if (!downloadFile.seek(downloadOffset)) {
        finishDownloadFailure(QStringLiteral("无法定位下载断点"));
        return;
    }
    // 上次可能已收齐但未完成回调，先校验，避免对完整文件发 Range 得到 416。
    if (downloadOffset > 0 && !downloadHash.isEmpty() && verifyDownloadedFile()) {
        downloadFile.close();
        publishDownloadedFile();
        return;
    }
    emit downloadProgress(downloadOffset, -1);
    QNetworkRequest request{QUrl(downloadUrl)};
    NetworkRequestPolicy::applyCompatibilityPolicy(request);
    request.setRawHeader("Accept-Encoding", "identity");
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    request.setTransferTimeout(60000);
    if (downloadOffset > 0) {
        request.setRawHeader("Range", "bytes=" + QByteArray::number(downloadOffset) + '-');
        if (!downloadEtag.isEmpty() && !downloadEtag.startsWith(QStringLiteral("W/")))
            request.setRawHeader("If-Range", downloadEtag.toLatin1());
    }
    manager.setProxy(settings.getProxy());
    downloadReply = manager.get(request);
    downloadReply->setReadBufferSize(256 * 1024);
    connect(downloadReply, &QNetworkReply::readyRead, this, &UpdateCheck::consumeDownloadData);
    connect(downloadReply, &QNetworkReply::downloadProgress, this, &UpdateCheck::onDownloadProgress);
    connect(downloadReply, &QNetworkReply::finished, this, &UpdateCheck::onDownloadFinished);
    qInfo() << "[UpdateDownload] 请求下载，续传字节=" << downloadOffset << "重试次数=" << downloadRetries;
}

bool UpdateCheck::acceptDownloadResponse()
{
    if (downloadResponseAccepted) return true;
    const int status = downloadReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status != 200 && status != 206) return false;
    const QByteArray encoding = downloadReply->rawHeader("Content-Encoding");
    if (!encoding.isEmpty() && encoding != "identity") {
        downloadWriteError = QStringLiteral("更新服务器返回了不支持续传的压缩响应");
        downloadReply->abort();
        return false;
    }
    if (status == 206) {
        static const QRegularExpression range(QStringLiteral("^bytes ([0-9]+)-([0-9]+)/([0-9]+)$"));
        const auto match = range.match(QString::fromLatin1(downloadReply->rawHeader("Content-Range")));
        bool startOk = false, endOk = false, totalOk = false;
        const qint64 start = match.captured(1).toLongLong(&startOk);
        const qint64 end = match.captured(2).toLongLong(&endOk);
        const qint64 total = match.captured(3).toLongLong(&totalOk);
        const QString etag = QString::fromLatin1(downloadReply->rawHeader("ETag"));
        if (!match.hasMatch() || !startOk || !endOk || !totalOk || start != downloadOffset
            || end < start || total <= end
            || (!downloadEtag.isEmpty() && !etag.isEmpty() && etag != downloadEtag)) {
            downloadRestartFresh = true;
            downloadReply->abort();
            return false;
        }
        downloadTotal = total;
    } else {
        // 服务端忽略 Range 或 If-Range 判断文件已变化时会返回 200，必须从零覆盖。
        if (downloadOffset > 0 && (!downloadFile.resize(0) || !downloadFile.seek(0))) {
            downloadWriteError = QStringLiteral("无法重置下载文件");
            downloadReply->abort();
            return false;
        }
        downloadOffset = 0;
        bool ok = false;
        const qint64 total = downloadReply->rawHeader("Content-Length").toLongLong(&ok);
        downloadTotal = ok ? total : -1;
    }
    downloadEtag = QString::fromLatin1(downloadReply->rawHeader("ETag"));
    saveDownloadMetadata();
    downloadResponseAccepted = true;
    return true;
}

void UpdateCheck::consumeDownloadData()
{
    if (!downloadReply || !acceptDownloadResponse()) return;
    while (downloadReply->bytesAvailable() > 0) {
        const QByteArray block = downloadReply->read(64 * 1024);
        if (block.isEmpty()) break;
        if (downloadFile.write(block) != block.size()) {
            downloadWriteError = QStringLiteral("写入更新包失败：%1").arg(downloadFile.errorString());
            downloadReply->abort();
            return;
        }
    }
    if (!downloadFile.flush()) {
        downloadWriteError = QStringLiteral("保存下载进度失败，请检查磁盘空间");
        downloadReply->abort();
        return;
    }
    emit downloadProgress(downloadFile.size(), downloadTotal);
}

void UpdateCheck::onDownloadProgress(qint64 bytesReceived, qint64 bytesTotal)
{
    Q_UNUSED(bytesReceived)
    Q_UNUSED(bytesTotal)
    // 界面以实际落盘字节计量，续传进度包含已下载部分，避免虚报完成。
    if (downloadResponseAccepted) emit downloadProgress(downloadFile.size(), downloadTotal);
}

bool UpdateCheck::verifyDownloadedFile() const
{
    return matchesUpdateHash(downloadTargetPath + QStringLiteral(".part"), downloadHash);
}

void UpdateCheck::finishDownloadFailure(const QString& error)
{
    downloadFile.close();
    downloadActive = false;
    downloadRetryTimer.stop();
    qWarning() << "[UpdateDownload] 下载失败，保留断点：" << error;
    emit downloadFailed(error);
}

void UpdateCheck::publishDownloadedFile()
{
    downloadFile.close();
    if (QFile::exists(downloadTargetPath) && !QFile::remove(downloadTargetPath)) {
        finishDownloadFailure(QStringLiteral("无法替换旧更新包，已保留下载文件"));
        return;
    }
    if (!QFile::rename(downloadTargetPath + ".part", downloadTargetPath)) {
        finishDownloadFailure(QStringLiteral("更新包验证完成但无法保存，已保留断点文件"));
        return;
    }
    QFile::remove(downloadTargetPath + QStringLiteral(".part.json"));
    downloadActive = false;
    const qint64 size = QFileInfo(downloadTargetPath).size();
    qInfo() << "[UpdateDownload] 下载校验完成，字节=" << size;
    emit downloadProgress(size, size);
    readyToInstall = true;
    emit downloadFinished(downloadTargetPath);
}

void UpdateCheck::onDownloadFinished()
{
    if (!downloadReply) return;
    consumeDownloadData();
    const auto error = downloadReply->error();
    const QString errorText = downloadReply->errorString();
    const int status = downloadReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    disconnect(downloadReply, nullptr, this, nullptr);
    downloadReply->deleteLater();
    downloadReply = nullptr;
    downloadFile.close();
    if (!downloadWriteError.isEmpty()) {
        finishDownloadFailure(downloadWriteError);
        return;
    }
    if (verifyDownloadedFile()) {
        publishDownloadedFile();
        return;
    }
    if (status == 416) downloadRestartFresh = true;
    const bool incomplete = downloadTotal > 0 && QFileInfo(downloadFile.fileName()).size() < downloadTotal;
    if (downloadRestartFresh || error != QNetworkReply::NoError || incomplete
        || QFileInfo(downloadFile.fileName()).size() == 0) {
        if (downloadRestartFresh) {
            if (QFile::exists(downloadFile.fileName()) && !QFile::remove(downloadFile.fileName())) {
                finishDownloadFailure(QStringLiteral("无法重置续传文件，请检查磁盘权限"));
                return;
            }
            downloadEtag.clear();
            saveDownloadMetadata();
        }
        if (downloadRetries < kMaxDownloadRetries
            && (status == 0 || status == 200 || status == 206 || status == 408 || status == 416
                || status == 429 || status >= 500)) {
            ++downloadRetries;
            downloadRetryTimer.start(1000 * (1 << downloadRetries));
            qInfo() << "[UpdateDownload] 网络中断，准备从断点重试，次数=" << downloadRetries;
            return;
        }
        finishDownloadFailure(QStringLiteral("下载中断，重试时将继续已保存进度：%1").arg(errorText));
        return;
    }
    if (downloadHash.isEmpty() && downloadResponseAccepted && status == 200) {
        // 保留旧清单无哈希时的完整下载兼容行为，这种包不启用跨请求续传。
        publishDownloadedFile();
        return;
    }
    QFile::remove(downloadFile.fileName());
    QFile::remove(downloadTargetPath + QStringLiteral(".part.json"));
    if (!fallbackUrl.isEmpty()) {
        const QString url = fallbackUrl;
        expectedSha256 = fallbackHash;
        usingDiffPatch_ = false;
        if (!fallbackInstallMode.isEmpty()) {
            installMode_ = fallbackInstallMode;
            selectedProgram = {};
            selectedBaseHash.clear();
            fallbackInstallMode.clear();
        }
        fallbackUrl.clear();
        fallbackHash.clear();
        downloadActive = false;
        const QString suffix = QFileInfo(QUrl(url).path()).suffix();
        const QFileInfo target(downloadTargetPath);
        const QString strippedBase = target.suffix().compare(QStringLiteral("patch"), Qt::CaseInsensitive) == 0
            ? target.completeBaseName()
            : target.fileName();
        const QString fullTarget = suffix.isEmpty()
            ? target.absolutePath() + '/' + strippedBase
            : target.absolutePath() + '/' + target.completeBaseName() + '.' + suffix;
        qWarning() << "[UpdateDownload] 增量校验失败，改用完整包";
        downloadUpdate(url, fullTarget);
        return;
    }
    finishDownloadFailure(QStringLiteral("更新包完整性校验失败，未启动安装，请重新下载"));
}

QString UpdateCheck::runtimeDirectoryForPlatform(const QString& platform) const
{
    if (!runtimeDirOverride_.isEmpty()) {
        return runtimeDirOverride_;
    }
    if (platform == QStringLiteral("linux-deb")) {
        return QStringLiteral("/usr/lib/qtox");
    }
    return QCoreApplication::applicationDirPath();
}

QString UpdateCheck::currentInstalledExeSha256() const
{
    return installedExeHashOverride_.isEmpty() ? installedExeSha256() : installedExeHashOverride_;
}

bool UpdateCheck::programStillCompatible() const
{
    const QString platform = selectedPlatform_.isEmpty()
        ? (platformOverride_.isEmpty() ? currentPlatform() : platformOverride_)
        : selectedPlatform_;
    return !selectedProgram.isEmpty()
        && UpdateArtifact::compatibleProgramForPlatform(
               selectedProgram, platform, runtimeDirectoryForPlatform(platform),
               currentInstalledExeSha256());
}

void UpdateCheck::checkForRollback()
{
#ifdef UPDATE_CHECK_ENABLED
    if (checkInProgress || rollbackCheckInProgress || downloadActive || readyToInstall) {
        emit rollbackUnavailable(tr("当前正在检查或处理更新，请完成后再试。"));
        return;
    }
    rollbackCheckInProgress = true;
    emit rollbackChecking();
    manager.setProxy(settings.getProxy());
    QNetworkRequest request{manifestUrl.resolved(QUrl(QStringLiteral("release-index.json")))};
    NetworkRequestPolicy::applyCompatibilityPolicy(request);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute,
                         QNetworkRequest::PreferNetwork);
    request.setTransferTimeout(30000);
    manager.get(request)->setProperty("qtoxUpdateRequest", QStringLiteral("rollback-index"));
#else
    emit rollbackUnavailable(tr("当前构建未启用在线更新与回退。"));
#endif
}

void UpdateCheck::processRollbackIndexResponse(const QByteArray& body, bool networkFailed)
{
    QList<UpdateRollbackCandidate> merged = cachedPreviousReleases_;
    bool verifiedIndex = false;
    if (!networkFailed && !body.isEmpty()) {
        QByteArray payloadBytes;
        if (verifyUpdateManifest(body, &payloadBytes)) {
            verifiedIndex = true;
            merged.append(processVerifiedRollbackCandidates(payloadBytes));
        } else {
            qWarning() << "[UpdateRollback] release-index.json 签名校验失败，已拒绝";
        }
    }

    QList<UpdateRollbackCandidate> unique;
    QSet<QString> seen;
    for (const auto& candidate : std::as_const(merged)) {
        const QString key = candidate.version + QLatin1Char('/') + candidate.build;
        if (!seen.contains(key)) {
            seen.insert(key);
            unique.append(candidate);
        }
    }
    std::sort(unique.begin(), unique.end(), [](const UpdateRollbackCandidate& a, const UpdateRollbackCandidate& b) {
        const auto verA = tagToVersion(a.version);
        const auto verB = tagToVersion(b.version);
        if (verA && verB && !(*verA == *verB)) {
            return *verA > *verB;
        }
        return a.build.toULongLong() > b.build.toULongLong();
    });

    // 每个版本号只保留最新一次有效构建，且最多展示上个版本与上上版本两个候选项
    QList<UpdateRollbackCandidate> limited;
    QSet<QString> seenVersions;
    for (const auto& candidate : std::as_const(unique)) {
        const auto ver = tagToVersion(candidate.version);
        const QString verKey = ver ? ver->toString() : candidate.version;
        if (seenVersions.contains(verKey)) {
            continue;
        }
        seenVersions.insert(verKey);
        limited.append(candidate);
        if (limited.size() >= 2) {
            break;
        }
    }

    if (limited.isEmpty()) {
        if (!networkFailed && !body.isEmpty() && !verifiedIndex) {
            emit rollbackUnavailable(tr("历史版本索引签名校验失败，已阻止不安全的回退。"));
        } else if (networkFailed) {
            emit rollbackUnavailable(tr("无法获取历史版本列表，请检查网络连接。"));
        } else {
            emit rollbackUnavailable(tr("暂无符合安全与兼容性要求的可回退版本。"));
        }
        return;
    }
    emit rollbackOptionsAvailable(limited);
}

QList<UpdateRollbackCandidate> UpdateCheck::processVerifiedRollbackCandidates(const QByteArray& payloadBytes) const
{
    const QJsonObject root = QJsonDocument::fromJson(payloadBytes).object();
    const QString rootFloor = root[QStringLiteral("minRollbackSupported")].toString();
    QString effectiveFloor = rollbackFloorVersion_;
    if (!rootFloor.isEmpty()) {
        const auto rf = tagToVersion(rootFloor);
        const auto ef = tagToVersion(effectiveFloor);
        if (rf && (!ef || *rf > *ef)) {
            effectiveFloor = rootFloor;
        }
    }
    QJsonArray releases = root.value(QStringLiteral("previousReleases")).toArray();
    if (releases.isEmpty()) {
        releases = root.value(QStringLiteral("releases")).toArray();
    }
    return parseRollbackEntries(releases, effectiveFloor);
}

QList<UpdateRollbackCandidate> UpdateCheck::parseRollbackEntries(const QJsonArray& array, const QString& floorVersion) const
{
    QList<UpdateRollbackCandidate> results;
    const auto currentVer = tagToVersion(VersionInfo::gitDescribe());
    if (!currentVer) {
        return results;
    }

    const QString platform = currentPlatform();
    if (platform.isEmpty()) {
        return results;
    }

    static const QRegularExpression numericBuild(QStringLiteral("^[0-9]{10,14}$"));
    static const QRegularExpression sha256Regex(QStringLiteral("^[a-fA-F0-9]{64}$"));
    const auto globalFloorVer = floorVersion.isEmpty() ? std::nullopt : tagToVersion(floorVersion);

    QSet<QString> seen;
    for (const QJsonValue& value : array) {
        const QJsonObject rel = value.toObject();
        if (rel[QStringLiteral("binary_only")].toBool() || rel[QStringLiteral("binaryOnly")].toBool()) {
            continue;
        }

        QString version = rel[QStringLiteral("version")].toString();
        if (version.isEmpty()) {
            version = rel[QStringLiteral("to")].toString();
        }
        const auto candVer = tagToVersion(version);
        if (!candVer) {
            continue;
        }

        const QString build = rel[QStringLiteral("build")].toString();
        if (!build.isEmpty() && !numericBuild.match(build).hasMatch()) {
            continue;
        }

        // 只允许严格早于当前正在运行版本+构建号的历史版本进入回退列表
        if (!isBuildUpdateAvailable(*candVer, build, *currentVer, VersionInfo::buildId())) {
            continue;
        }

        // 兼容性底线检查：低于 minRollbackSupported 的历史版本可能与当前数据库不兼容
        if (globalFloorVer && *candVer < *globalFloorVer) {
            continue;
        }
        const QString entryFloor = rel[QStringLiteral("minRollbackSupported")].toString();
        if (!entryFloor.isEmpty()) {
            const auto entryFloorVer = tagToVersion(entryFloor);
            if (entryFloorVer && *candVer < *entryFloorVer) {
                continue;
            }
        }

        const QJsonObject platforms = rel[QStringLiteral("platforms")].toObject();
        const QJsonObject plat = platforms[platform].toObject();
        if (plat.isEmpty()) {
            continue;
        }
        if (plat[QStringLiteral("artifactType")].toString() == QStringLiteral("windows-program")) {
            continue;
        }

        QString mode = plat[QStringLiteral("installMode")].toString();
        if (mode.isEmpty()) {
            mode = QStringLiteral("replace");
        }
        if (mode != QStringLiteral("package") && mode != QStringLiteral("replace")) {
            continue;
        }
        // 安装版与多文件运行库平台回退时必须使用完整安装包，防止运行库版本错配
        if ((platform == QStringLiteral("windows") || platform == QStringLiteral("windows-x86")
             || platform == QStringLiteral("linux-deb") || platform == QStringLiteral("linux-appimage"))
            && mode != QStringLiteral("package")) {
            continue;
        }

        const QString fullUrl = plat[QStringLiteral("fullUrl")].toString();
        const QString fullHash = plat[QStringLiteral("fullHash")].toString().toLower();
        if (QUrl(fullUrl).scheme() != QStringLiteral("https") || !sha256Regex.match(fullHash).hasMatch()) {
            continue;
        }
#ifdef Q_OS_ANDROID
        if (!QUrl(fullUrl).path().endsWith(QStringLiteral(".apk"), Qt::CaseInsensitive)) {
            continue;
        }
#endif

        const QString key = candVer->toString() + QLatin1Char('/') + build;
        if (seen.contains(key)) {
            continue;
        }
        seen.insert(key);

        results.append(UpdateRollbackCandidate{
            candVer->toString(),
            build,
            rel[QStringLiteral("published_at")].toString(),
            fullUrl,
            fullHash,
            mode,
            plat[QStringLiteral("updaterMin")].toString(),
        });
    }

    std::sort(results.begin(), results.end(), [](const UpdateRollbackCandidate& a, const UpdateRollbackCandidate& b) {
        const auto verA = tagToVersion(a.version);
        const auto verB = tagToVersion(b.version);
        if (verA && verB && !(*verA == *verB)) {
            return *verA > *verB;
        }
        return a.build.toULongLong() > b.build.toULongLong();
    });
    return results;
}

void UpdateCheck::startRollbackDownload(const UpdateRollbackCandidate& candidate, const QString& targetPath)
{
    if (downloadActive) return;
    selectedProgram = {};
    selectedBaseHash.clear();
    fallbackUrl.clear();
    fallbackHash.clear();
    fallbackInstallMode.clear();
    selectedVersion = candidate.version;
    availableBuild = candidate.build;
    installMode_ = candidate.installMode;
    updaterMin_ = candidate.updaterMin;
    expectedSha256 = candidate.sha256;

    pendingRollback_ = true;
    rollbackTargetVersion_ = candidate.version;
    rollbackTargetBuild_ = candidate.build;
    rollbackInstallMode_ = candidate.installMode;
    downloadUpdate(candidate.url, targetPath);
}

bool UpdateCheck::backupDataForRollback(QString* errorOut) const
{
    return DataBackup::backupNow(settings, errorOut);
}

QString UpdateCheck::rollbackBackupDirectory() const
{
    return DataBackup::effectiveBackupDir(settings);
}

QString UpdateCheck::rollbackStatePath() const
{
    return QDir(settings.getPaths().getSettingsDirPath()).filePath(QStringLiteral("update-rollback.json"));
}

void UpdateCheck::loadRollbackState()
{
    QFile file(rollbackStatePath());
    if (!file.open(QIODevice::ReadOnly) || file.size() > 65536) {
        return;
    }
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    const QJsonObject stableObj = root.value(QStringLiteral("stable")).toObject();
    const QJsonObject betaObj = root.value(QStringLiteral("beta")).toObject();
    skippedStableVersion_ = stableObj.value(QStringLiteral("skippedVersion")).toString();
    skippedStableBuild_ = stableObj.value(QStringLiteral("skippedBuild")).toString();
    skippedBetaVersion_ = betaObj.value(QStringLiteral("skippedVersion")).toString();
    skippedBetaBuild_ = betaObj.value(QStringLiteral("skippedBuild")).toString();

    const auto currentVer = tagToVersion(VersionInfo::gitDescribe());
    if (!currentVer) {
        return;
    }
    auto clearIfReached = [&currentVer](QString& verStr, QString& buildStr) {
        if (verStr.isEmpty()) return false;
        const auto skippedVer = tagToVersion(verStr);
        if (!skippedVer) {
            verStr.clear();
            buildStr.clear();
            return true;
        }
        // 若当前已运行等于或高于曾跳过的版本，则自动清理历史跳过记录
        if (!isBuildUpdateAvailable(*currentVer, VersionInfo::buildId(), *skippedVer, buildStr)) {
            verStr.clear();
            buildStr.clear();
            return true;
        }
        return false;
    };
    const bool clearedStable = clearIfReached(skippedStableVersion_, skippedStableBuild_);
    const bool clearedBeta = clearIfReached(skippedBetaVersion_, skippedBetaBuild_);
    if (clearedStable || clearedBeta) {
        saveRollbackState();
    }
}

bool UpdateCheck::saveRollbackState() const
{
    const QString path = rollbackStatePath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        return false;
    }
    const QJsonObject root{
        {QStringLiteral("schema"), 1},
        {QStringLiteral("stable"), QJsonObject{
            {QStringLiteral("skippedVersion"), skippedStableVersion_},
            {QStringLiteral("skippedBuild"), skippedStableBuild_},
        }},
        {QStringLiteral("beta"), QJsonObject{
            {QStringLiteral("skippedVersion"), skippedBetaVersion_},
            {QStringLiteral("skippedBuild"), skippedBetaBuild_},
        }},
        {QStringLiteral("lastRolledBackTo"), rollbackTargetVersion_},
        {QStringLiteral("lastRolledBackToBuild"), rollbackTargetBuild_},
        {QStringLiteral("updatedAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
    };
    const QByteArray bytes = QJsonDocument(root).toJson(QJsonDocument::Compact);
    return file.write(bytes) == bytes.size() && file.commit();
}

void UpdateCheck::markRollbackApplied()
{
    QString currentVersion = VersionInfo::gitDescribe();
    if (currentVersion.startsWith(QLatin1Char('v'))) {
        currentVersion.remove(0, 1);
    }
    const QString currentBuild = VersionInfo::buildId();
    QString& skippedVerStr = (beta && beta->enabled()) ? skippedBetaVersion_ : skippedStableVersion_;
    QString& skippedBuildStr = (beta && beta->enabled()) ? skippedBetaBuild_ : skippedStableBuild_;
    bool keepExistingCeiling = false;
    if (!skippedVerStr.isEmpty()) {
        const auto existingVer = tagToVersion(skippedVerStr);
        const auto currentVer = tagToVersion(currentVersion);
        if (existingVer && currentVer
            && !isBuildUpdateAvailable(*existingVer, skippedBuildStr, *currentVer, currentBuild)) {
            keepExistingCeiling = true;
        }
    }
    if (!keepExistingCeiling) {
        skippedVerStr = currentVersion;
        skippedBuildStr = currentBuild;
    }
    if (!saveRollbackState()) {
        qWarning() << "[UpdateRollback] 无法写入跳过状态文件:" << rollbackStatePath();
    } else {
        qInfo() << "[UpdateRollback] 已记录跳过问题版本上限:" << skippedVerStr << skippedBuildStr
                << "目标回退版本:" << rollbackTargetVersion_ << rollbackTargetBuild_;
    }
    pendingRollback_ = false;
}

bool UpdateCheck::isPendingUpdateSkipped() const
{
    if (selectedVersion.isEmpty()) {
        return false;
    }
    return isUpdateVersionSkipped(selectedVersion, availableBuild, selectedFromBeta_);
}

bool UpdateCheck::isUpdateVersionSkipped(const QString& version, const QString& build, bool fromBeta) const
{
    const QString& skippedVerStr = fromBeta ? skippedBetaVersion_ : skippedStableVersion_;
    const QString& skippedBuildStr = fromBeta ? skippedBetaBuild_ : skippedStableBuild_;
    if (skippedVerStr.isEmpty()) {
        return false;
    }
    const auto skippedVer = tagToVersion(skippedVerStr);
    const auto candidateVer = tagToVersion(version);
    if (!skippedVer || !candidateVer) {
        return false;
    }
    // 只有当线上存在严格高于“曾回退放弃的版本/构建”的新修复版时，才恢复静默弹窗提示
    return !isBuildUpdateAvailable(*skippedVer, skippedBuildStr, *candidateVer, build);
}

void UpdateCheck::cancelPendingRollback()
{
    pendingRollback_ = false;
    rollbackTargetVersion_.clear();
    rollbackTargetBuild_.clear();
    rollbackInstallMode_.clear();
}
