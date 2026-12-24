/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "genericsettings.h"

#include <QList>
#include <QUrl>
#include <QElapsedTimer>
#include <QColor>

struct UpdateRollbackCandidate;

class QTimer;
class QLabel;
class QString;
class UpdateCheck;
class QLayoutItem;
class Style;
class QProgressBar;
class QPushButton;
class QGroupBox;

namespace Ui {
class AboutSettings;
}

class AboutForm : public GenericForm
{
    Q_OBJECT
public:
    AboutForm(UpdateCheck& updateCheck_, QString contactInfo_, QString errorLogDir_,
              Style& style_);
    ~AboutForm() override;
    QString getFormName() final
    {
        return tr("关于");
    }

public slots:
    void onUpdateAvailable(QString latestVersion, QUrl link);
    void onUpToDate();
    void onUpdateCheckFailed();
    void reloadTheme() override;
    void onUnstableVersion();

    /**
     * @brief 若确有可用更新，立即开始下载（无需用户再点一次按钮）
     *
     * 供主界面更新弹窗"立即下载"调用：弹窗此前只负责跳转到关于页，下载仍需
     * 用户手动点一次"有新版需更新"，多一步操作。
     *
     * 依赖 pendingDownloadUrl / pendingLatestVersion —— 二者由 onUpdateAvailable()
     * 填充。AboutForm 与主界面共用同一个 UpdateCheck 实例，因此弹窗出现即意味着
     * onUpdateAvailable() 早已执行完毕，这里可直接使用。
     * @return true 已触发下载；false 无待下载更新（调用方应保持原跳转行为）
     */
    bool startPendingUpdateDownload();

signals:
    // 用户点击红色"有新版需更新"按钮并开始下载时发出，用于通知主界面解除齿轮爆红
    void updateDownloadStarted();
    // 下载完成：通知主界面齿轮恢复爆红，提示"已下载待重启安装"
    void updateDownloadFinished();

private slots:
    void onCheckUpdateClicked();
    void onCheckStarted();
    void onStartDownload();
    void onDownloadProgress(qint64 bytesReceived, qint64 bytesTotal);
    void onDownloadFinished(const QString& filePath);
    void onDownloadFailed(const QString& errorString);
    void onRestartUpdateClicked();  // 【自定义】已下载待重启：点击"立即重启安装"
    void onExportLogClicked();      // 【自定义】导出报错日志到桌面 zip
    void onRollbackClicked();       // 【自定义】检查并回退到上一个已签名版本
    void onRollbackChecking();
    void onRollbackOptionsAvailable(const QList<UpdateRollbackCandidate>& candidates);
    void onRollbackUnavailable(const QString& reason);

protected:
    void showEvent(QShowEvent* event) override;

private:
    bool changelogLoaded = false;
    QColor changelogTextColor;
    void retranslateUi();
    void replaceVersions();
    void loadChangelog();
    void resetDownloadDetails();
    void refreshDownloadDetails();
    void tryRestartUpdate();  // 【自定义】启动 updater 重启安装（成功后退出本程序）

    // 检查更新按钮状态,决定配色(全部取自当前主题,主题切换自动跟随)
    enum class UpdateButtonState { Idle, Checking, Success, UpdateReady, Downloaded, Failure };
    void applyCheckUpdateStyle();
    void applyRollbackButtonStyle();
    void applyExportButtonStyle();  // 【自定义】导出日志胶囊按钮样式

private:
    Ui::AboutSettings* bodyUI;
    QTimer* progressTimer;
    UpdateCheck& updateCheck;
    QString contactInfo;
    QString errorLogDir;
    QMetaObject::Connection linkConnection;
    Style& style;
    QString pendingDownloadUrl;
    QString pendingLatestVersion;
    QString downloadedUpdatePath;  // 【自定义】已下载待重启安装的更新包路径
    QProgressBar* downloadProgressBar = nullptr;
    QLabel* downloadDetailsLabel = nullptr;
    QTimer* downloadDetailsTimer = nullptr;
    QElapsedTimer downloadSampleClock;
    qint64 downloadReceived = 0;
    qint64 downloadTotal = -1;
    qint64 downloadSampleBytes = 0;
    double downloadSpeed = 0;

    QPushButton* checkUpdateButton = nullptr;
    QPushButton* rollbackButton = nullptr;
    QPushButton* exportLogButton = nullptr;
    QGroupBox* exportLogGroup = nullptr;
    UpdateButtonState buttonState = UpdateButtonState::Idle;
    int checkDots = 0;
    bool isDownloading = false;
    bool isUpdatePending = false;
#ifdef Q_OS_ANDROID
    bool installPermissionPending = false;
#endif
};
