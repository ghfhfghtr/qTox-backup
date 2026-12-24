/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QNetworkAccessManager>
#include <QObject>
#include <QTimer>
#include <QUrl>
#include <QJsonObject>
#include <QNetworkReply>
#include <QFile>
#include <QList>
#include <memory>

class Settings;
class QString;
class BetaChannel;

// 已验签的可回退历史版本候选项
struct UpdateRollbackCandidate
{
    QString version;
    QString build;
    QString publishedAt;
    QString url;
    QString sha256;
    QString installMode;
    QString updaterMin;
};
Q_DECLARE_METATYPE(UpdateRollbackCandidate)
Q_DECLARE_METATYPE(QList<UpdateRollbackCandidate>)

class UpdateCheck : public QObject
{
    Q_OBJECT

public:
    static bool isCurrentVersionStable();

    explicit UpdateCheck(const Settings& settings_, QObject* parent = nullptr);

    static constexpr bool canCheck()
    {
#ifdef UPDATE_CHECK_ENABLED
        return true;
#else
        return false;
#endif
    }

    ~UpdateCheck() override;
    void checkForUpdate();

    // 静默检查：失败时不上报 updateCheckFailed（只记日志），
    // 用于启动后的后台探测——发现新版照常触发 updateAvailable，无新版/失败不打扰用户。
    void checkForUpdateSilently();

    // 下载增量包或完整包到目标路径
    void downloadUpdate(const QString& url, const QString& targetPath);

    bool isDownloading() const { return downloadActive; }
    QString availableBuildId() const { return availableBuild; }
    QString updateIdentity() const { return selectedVersion + QLatin1Char('/') + availableBuild; }
    BetaChannel& betaChannel() { return *beta; }
    void joinBeta(const QString& code);
    void leaveBeta();
    QString downloadSourceUrl() const { return downloadUrl; }

    // 更新包形态（来自已验签 manifest 的 platforms.<平台>.installMode）：
    //   "replace" = 单文件整体替换（旧行为，缺省值）
    //   "package" = 多文件全量包（deb / AppImage / 安装器），由 updater 按包类型安装
    QString installMode() const { return installMode_; }
    bool isProgramUpdate() const { return !selectedProgram.isEmpty(); }
    bool isDiffPatchUpdate() const { return usingDiffPatch_; }
    QString programHash() const { return expectedSha256; }
    QString baseProgramHash() const { return selectedBaseHash; }
    bool programStillCompatible() const;


    // 本客户端是否具备处理 package 包的能力。老客户端不认得 package 语义，
    // 遇到时只能提示手动安装，绝不自动应用（否则会把安装包当程序本体覆盖）。
    bool canInstallPackage() const;

    // 【阶段一安全网】manifest 声明的最低可用 updater 版本（updaterMin）。
    // 本机已落地 updater 的版本 < 它时，本次更新"不许自动动手"，只提示手动下载。
    // 作用：用户跳过阶段一（仍是旧 updater）时撞上阶段二的 package 包，
    // 由旧 updater 写入只会把程序写坏 —— 这里提前拦住。
    bool updaterTooOld() const;

    // 检查可用于安全回退的历史已签名版本
    void checkForRollback();
    // 开始下载已选定的历史版本完整安装包
    void startRollbackDownload(const UpdateRollbackCandidate& candidate, const QString& targetPath);
    bool isRollbackPending() const { return pendingRollback_; }
    QString rollbackTargetVersion() const { return rollbackTargetVersion_; }
    QString rollbackTargetBuild() const { return rollbackTargetBuild_; }
    QString rollbackInstallMode() const { return rollbackInstallMode_; }
    bool backupDataForRollback(QString* errorOut) const;
    QString rollbackBackupDirectory() const;
    // 回退包准备就绪并启动安装器时持久化"跳过当前问题版本"状态
    void markRollbackApplied();
    bool isUpdateVersionSkipped(const QString& version, const QString& build, bool fromBeta) const;
    bool isPendingUpdateSkipped() const;
    void cancelPendingRollback();

signals:
    void checking();
    void rollbackChecking();
    void rollbackOptionsAvailable(const QList<UpdateRollbackCandidate>& candidates);
    void rollbackUnavailable(const QString& reason);
    void updateBlocked(QString reason);
    void updateChannelChanged();
    void complete(QString currentVersion, QString latestVersion, QUrl link);
    void updateAvailable(QString latestVersion, QUrl link);
    void upToDate();
    void updateCheckFailed();
    void versionIsUnstable();
    void downloadProgress(qint64 bytesReceived, qint64 bytesTotal);
    void downloadFinished(const QString& filePath);
    void downloadFailed(const QString& errorString);

private slots:
    void handleResponse(QNetworkReply* reply);
    void onDownloadProgress(qint64 bytesReceived, qint64 bytesTotal);
    void onDownloadFinished();

private:
    friend class TestUpdateCheck;
    void fetchManifest();
    void fetchStableManifest(bool legacy = false);
    void processManifest(const QByteArray& envelope, bool fromBeta);
    void processVerifiedManifest(const QByteArray& payload, bool fromBeta);
    void processRollbackIndexResponse(const QByteArray& body, bool networkFailed);
    QList<UpdateRollbackCandidate> processVerifiedRollbackCandidates(const QByteArray& payloadBytes) const;
    QList<UpdateRollbackCandidate> parseRollbackEntries(const QJsonArray& array, const QString& floorVersion) const;
    QString rollbackStatePath() const;
    QString runtimeDirectoryForPlatform(const QString& platform) const;
    QString currentInstalledExeSha256() const;
    void loadRollbackState();
    bool saveRollbackState() const;
    void beginDownloadAttempt();
    bool acceptDownloadResponse();
    void consumeDownloadData();
    void finishDownloadFailure(const QString& error);
    bool verifyDownloadedFile() const;
    void publishDownloadedFile();
    void saveDownloadMetadata();
    void checkForUpdateImpl(bool silent);
    QNetworkAccessManager manager;
    QTimer updateTimer;
    std::unique_ptr<BetaChannel> beta;
    QString availableBuild, selectedVersion;
    bool readyToInstall = false;
    const Settings& settings;
    // 静默后台探测标志：失败时不上报 updateCheckFailed（防止启动后台检查失败外显）
    bool silentlyCheck = false;
    bool checkInProgress = false;
    QNetworkReply* downloadReply = nullptr;
    QString downloadTargetPath;
    QString downloadUrl;
    QString downloadHash;
    QString downloadEtag;
    QFile downloadFile;
    QTimer downloadRetryTimer;
    qint64 downloadOffset = 0;
    qint64 downloadTotal = -1;
    bool downloadActive = false;
    bool downloadResponseAccepted = false;
    bool downloadRestartFresh = false;
    QString downloadWriteError;
    QString expectedSha256;
    // 兜底用：校验失败时回退下载完整包。fallbackUrl 非空表示还有完整包可退
    QString fallbackUrl;
    QString fallbackHash;
    QString fallbackInstallMode;
    // 下载失败/空响应时的重试计数，提高对服务端偶发 500/空响应 的鲁棒性
    int downloadRetries = 0;
    static constexpr int kMaxDownloadRetries = 3;
    // 本次更新包形态（来自已验签 manifest），供 AboutForm 决定由谁安装
    QString installMode_;
    QJsonObject selectedProgram;
    QString selectedBaseHash;
    QString selectedPlatform_;
    bool usingDiffPatch_ = false;
    bool selectedFromBeta_ = false;
    QString platformOverride_;
    QString runtimeDirOverride_;
    QString installedExeHashOverride_;
    // manifest 的 platforms.<平台>.updaterMin，空 = 服务端未设闸门（阶段一）
    QString updaterMin_;
    bool rollbackCheckInProgress = false;
    bool pendingRollback_ = false;
    QString rollbackTargetVersion_;
    QString rollbackTargetBuild_;
    QString rollbackInstallMode_;
    QString rollbackFloorVersion_;
    QList<UpdateRollbackCandidate> cachedPreviousReleases_;
    QString skippedStableVersion_;
    QString skippedStableBuild_;
    QString skippedBetaVersion_;
    QString skippedBetaBuild_;
};
