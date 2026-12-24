/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "aboutform.h"
#ifdef Q_OS_ANDROID
#include "src/widget/mobile/mobileinstaller.h"
#include "src/widget/widget.h"
#include <QGuiApplication>
#endif
#include "src/widget/flowlayout.h"
#include "src/widget/tool/betaaccesscard.h"
#include "src/widget/tool/combopopuplayout.h"
#include "src/widget/tool/themedcomboarrow.h"
#ifdef Q_OS_ANDROID
#include <QJniObject>
#include <QTemporaryDir>
#endif

#include "ui_aboutsettings.h"

#include "src/net/updatecheck.h"
#include "src/platform/folderopener.h"
#include "src/updater/updaterland.h"
#include "src/version.h"
#include "src/widget/style.h"
#include "src/net/updatecache.h"
#include "src/persistence/errorlogpath.h"
#include "src/widget/tool/recursivesignalblocker.h"
#include "src/widget/translator.h"
#include "util/display.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QMessageBox>
#include <QPalette>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTimer>
#include <cmath>
#include <QToolButton>
#include <QPixmap>
#include <QPainter>
#include <QPolygon>
#include <QVBoxLayout>

#include <tox/tox.h>
#include <utility>

namespace {

void revealFileInFolder(const QString& filePath)
{
    const QFileInfo info(filePath);
    if (filePath.isEmpty() || !info.exists()) {
        return;
    }
#if defined(Q_OS_WIN)
    QProcess::startDetached(QStringLiteral("explorer.exe"),
                            {QStringLiteral("/select,") + QDir::toNativeSeparators(info.absoluteFilePath())});
#else
    Platform::openFolder(info.absolutePath());
#endif
}

// 画一个白色"下载/导出"箭头图标（下方横杠 + 向下箭头），无需外部图标资源
QIcon makeExportLogIcon()
{
    QPixmap pm(18, 18);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(Qt::white);
    // 向下箭头
    QPolygon arrow;
    arrow << QPoint(9, 11) << QPoint(4, 6) << QPoint(14, 6);
    p.drawPolygon(arrow);
    // 竖杆（箭头颈部）
    p.drawRect(QRect(8, 1, 2, 6));
    // 底部横杠
    p.drawRoundedRect(QRect(2, 13, 14, 2), 1, 1);
    p.end();
    return QIcon(pm);
}

class ChangelogContentLabel : public QLabel
{
public:
    using QLabel::QLabel;

    QSize sizeHint() const override
    {
        if (wordWrap() && width() > 0 && !text().isEmpty()) {
            return {width(), heightForWidth(width())};
        }
        return QLabel::sizeHint();
    }
};

} // namespace

AboutForm::AboutForm(UpdateCheck& updateCheck_, QString contactInfo_, QString errorLogDir_,
                     Style& style_)
    : GenericForm(QPixmap(":/img/settings/general.png"), style_)
    , bodyUI(new Ui::AboutSettings)
    , progressTimer(new QTimer(this))
    , updateCheck(updateCheck_)
    , contactInfo{std::move(contactInfo_)}
    , errorLogDir{std::move(errorLogDir_)}
    , style{style_}
{
    bodyUI->setupUi(this);

    bodyUI->unstableVersion->setVisible(false);
    connect(&updateCheck, &UpdateCheck::versionIsUnstable, this, &AboutForm::onUnstableVersion);

    // 隐藏旧的 updateStack（不再使用）
    bodyUI->updateStack->setVisible(false);

    // 【自定义】导出日志卡片：位于"版本信息"与"更新日志"之间，一键打包报错日志到桌面
    exportLogGroup = new QGroupBox(tr("导出日志"), this);
    exportLogGroup->setObjectName(QStringLiteral("exportLogGroup"));
    auto* exportLogLayout = new QVBoxLayout(exportLogGroup);
    exportLogLayout->setContentsMargins(12, 12, 12, 12);
    exportLogLayout->setSpacing(8);

    exportLogButton = new QPushButton(tr("导出报错日志"), exportLogGroup);
    exportLogButton->setObjectName(QStringLiteral("exportLogButton"));
    exportLogButton->setCursor(Qt::PointingHandCursor);
    exportLogButton->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    exportLogButton->setMinimumHeight(24);
    exportLogButton->setMaximumHeight(24);
    exportLogButton->setIcon(makeExportLogIcon());
    exportLogButton->setIconSize(QSize(12, 12));
    applyExportButtonStyle();
    exportLogLayout->addWidget(exportLogButton);

    connect(exportLogButton, &QPushButton::clicked, this, &AboutForm::onExportLogClicked);

    // 插到"版本信息"之后、"更新日志"之前
    bodyUI->verticalLayout_2->insertWidget(1, exportLogGroup);
#ifndef Q_OS_ANDROID
    bodyUI->verticalLayout_2->insertWidget(1, new BetaAccessCard(updateCheck, style, this));
#endif

    // 版本号旁边加「检查更新」与「回退版本」按钮
    checkUpdateButton = new QPushButton(tr("检查更新"), this);
    checkUpdateButton->setObjectName(QStringLiteral("checkUpdateButton"));
    checkUpdateButton->setFixedHeight(22);
    checkUpdateButton->setMinimumWidth(118);
    checkUpdateButton->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
    checkUpdateButton->setCursor(Qt::PointingHandCursor);
    applyCheckUpdateStyle();

    rollbackButton = new QPushButton(tr("回退版本"), this);
    rollbackButton->setObjectName(QStringLiteral("rollbackButton"));
    rollbackButton->setFixedHeight(22);
    rollbackButton->setMinimumWidth(78);
    rollbackButton->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
    rollbackButton->setCursor(Qt::PointingHandCursor);
    rollbackButton->setToolTip(tr("回退到上一个已签名的兼容版本（回退前自动备份本地数据）"));
    applyRollbackButtonStyle();

    // 共用流式布局：宽窗口左右排列，窄窗口或大字号自动换行。
    bodyUI->gridLayout->removeWidget(bodyUI->youAreUsing);
    auto* versionHeader = new QWidget(bodyUI->versioGroup);
    auto* versionFlow = new FlowLayout(versionHeader, 0, 12, 8);
    versionFlow->setEqualWidthColumns(2);
    auto* versionInfo = new QWidget(versionHeader);
    auto* versionInfoLayout = new QVBoxLayout(versionInfo);
    versionInfoLayout->setContentsMargins(0, 0, 0, 0);
    versionInfoLayout->setSpacing(4);
    auto* productName = new QLabel(QStringLiteral("<b>qTox</b>"), versionInfo);
    versionInfoLayout->addWidget(productName);
    versionInfoLayout->addWidget(bodyUI->youAreUsing);
    versionFlow->addWidget(versionInfo);
    auto* versionAction = new QWidget(versionHeader);
    auto* versionActionLayout = new QHBoxLayout(versionAction);
    versionActionLayout->setContentsMargins(0, 0, 0, 0);
    versionActionLayout->setSpacing(8);
    versionActionLayout->addStretch(1);
    versionActionLayout->addWidget(rollbackButton, 0, Qt::AlignRight | Qt::AlignVCenter);
    versionActionLayout->addWidget(checkUpdateButton, 0, Qt::AlignRight | Qt::AlignVCenter);
    versionFlow->addWidget(versionAction);
    bodyUI->gridLayout->addWidget(versionHeader, 2, 0, 1, 2);

    connect(checkUpdateButton, &QPushButton::clicked, this, &AboutForm::onCheckUpdateClicked);
    connect(rollbackButton, &QPushButton::clicked, this, &AboutForm::onRollbackClicked);

    // 检查中省略号动画
    connect(progressTimer, &QTimer::timeout, this, [this]() {
        checkDots = (checkDots + 1) % 4;
        const QString dots = QString().fill(QLatin1Char('.'), checkDots);
        checkUpdateButton->setText(tr("检查更新%1").arg(dots));
    });

    // 下载进度条
    downloadProgressBar = new QProgressBar(this);
    downloadProgressBar->setObjectName(QStringLiteral("updateDownloadProgress"));
    downloadProgressBar->setRange(0, 100);
    downloadProgressBar->setValue(0);
    downloadProgressBar->setVisible(false);
    downloadProgressBar->setTextVisible(true);
    style.applyThemeToProgressBar(downloadProgressBar);
    bodyUI->gridLayout->addWidget(downloadProgressBar, 3, 0, 1, 2);
    downloadDetailsLabel = new QLabel(this);
    downloadDetailsLabel->setTextFormat(Qt::PlainText);
    downloadDetailsLabel->setWordWrap(true);
    downloadDetailsLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    downloadDetailsLabel->hide();
    QPalette detailsPalette = downloadDetailsLabel->palette();
    detailsPalette.setColor(QPalette::WindowText, style.getColor(Style::ColorPalette::MainText));
    downloadDetailsLabel->setPalette(detailsPalette);
    bodyUI->gridLayout->addWidget(downloadDetailsLabel, 4, 0, 1, 2);
    downloadDetailsTimer = new QTimer(this);
    downloadDetailsTimer->setInterval(500);
    connect(downloadDetailsTimer, &QTimer::timeout, this, &AboutForm::refreshDownloadDetails);


    // 连接信号
    connect(&updateCheck, &UpdateCheck::updateAvailable, this, &AboutForm::onUpdateAvailable);
    connect(&updateCheck, &UpdateCheck::checking, this, &AboutForm::onCheckStarted);
    connect(&updateCheck, &UpdateCheck::rollbackChecking, this, &AboutForm::onRollbackChecking);
    connect(&updateCheck, &UpdateCheck::rollbackOptionsAvailable, this, &AboutForm::onRollbackOptionsAvailable);
    connect(&updateCheck, &UpdateCheck::rollbackUnavailable, this, &AboutForm::onRollbackUnavailable);
    connect(&updateCheck, &UpdateCheck::updateChannelChanged, this, [this] {
        pendingDownloadUrl.clear(); pendingLatestVersion.clear();
        isUpdatePending = false;
        buttonState = UpdateButtonState::Idle;
        checkUpdateButton->setText(tr("检查更新"));
        checkUpdateButton->setEnabled(true);
        applyCheckUpdateStyle();
        if (rollbackButton) {
            rollbackButton->setText(tr("回退版本"));
            rollbackButton->setEnabled(true);
            applyRollbackButtonStyle();
        }
    });
    connect(&updateCheck, &UpdateCheck::updateBlocked, this, [this](const QString& reason) {
        progressTimer->stop();
        buttonState = UpdateButtonState::Failure;
        checkUpdateButton->setText(tr("需要完整安装包"));
        checkUpdateButton->setToolTip(reason);
        checkUpdateButton->setEnabled(true);
        applyCheckUpdateStyle();
    });
    connect(&updateCheck, &UpdateCheck::upToDate, this, &AboutForm::onUpToDate);
    connect(&updateCheck, &UpdateCheck::updateCheckFailed, this, &AboutForm::onUpdateCheckFailed);
    connect(&updateCheck, &UpdateCheck::downloadProgress, this, &AboutForm::onDownloadProgress);
    connect(&updateCheck, &UpdateCheck::downloadFinished, this, &AboutForm::onDownloadFinished);
    connect(&updateCheck, &UpdateCheck::downloadFailed, this, &AboutForm::onDownloadFailed);

    // block all child signals during initialization
    const RecursiveSignalBlocker signalBlocker(this);

    replaceVersions();
    // 更新历史在首次打开关于页时构建，不阻塞登录。
    style.connectThemeReload(this, [this] { loadChangelog(); });

    bodyUI->verticalLayout_2->addSpacerItem(
        new QSpacerItem(0, 0, QSizePolicy::Minimum, QSizePolicy::Expanding));

#ifdef Q_OS_ANDROID
    connect(qGuiApp,&QGuiApplication::applicationStateChanged,this,[this](Qt::ApplicationState state){
        if(state==Qt::ApplicationActive && installPermissionPending && MobileInstaller::canInstall())
            QTimer::singleShot(0,this,[this]{tryRestartUpdate();});
    });
#endif
    eventsInit();
    Translator::registerHandler([this] { retranslateUi(); }, this);
}

void AboutForm::replaceVersions()
{
    bodyUI->youAreUsing->setText(tr("当前版本 %1")
                                     .arg(VersionInfo::gitDescribe()));

    if (!UpdateCheck::canCheck()) {
        checkUpdateButton->setVisible(false);
        if (rollbackButton) rollbackButton->setVisible(false);
    }

}

void AboutForm::onCheckUpdateClicked()
{
    // 已下载待重启：再次点击 -> 直接重启安装
    if (buttonState == UpdateButtonState::Downloaded) {
        tryRestartUpdate();
        return;
    }

    // 已发现新版本且等待用户确认下载：再次点击 -> 开始下载
    if (isUpdatePending && !pendingDownloadUrl.isEmpty()) {
        onStartDownload();
        return;
    }

    // 触发检查
    updateCheck.checkForUpdate();
}

void AboutForm::onCheckStarted()
{
    checkUpdateButton->setEnabled(false);
    buttonState = UpdateButtonState::Checking;
    checkDots = 0;
    checkUpdateButton->setText(tr("检查更新"));
    applyCheckUpdateStyle();
    progressTimer->start(350);

}

void AboutForm::onUpdateAvailable(QString latestVersion, QUrl link)
{
    if (isDownloading || !downloadedUpdatePath.isEmpty()) return;
    progressTimer->stop();
    pendingLatestVersion = latestVersion;
    pendingDownloadUrl = link.toString();

    // 用户曾从该问题版本回退：手动检查仍允许在此重装，但不用红点强提示
    checkUpdateButton->setEnabled(true);
    isUpdatePending = true;
    if (updateCheck.isPendingUpdateSkipped()) {
        buttonState = UpdateButtonState::Idle;
        checkUpdateButton->setText(tr("线上 %1（已跳过，点此重装）").arg(latestVersion));
    } else {
        // 有更新：按钮变红 + 提示文字，点击直接开始下载
        buttonState = UpdateButtonState::UpdateReady;
        checkUpdateButton->setText(tr("有新版需更新"));
    }
    applyCheckUpdateStyle();
}

void AboutForm::onUpToDate()
{
    if (isDownloading || !downloadedUpdatePath.isEmpty()) return;
    progressTimer->stop();
    isUpdatePending = false;
    checkUpdateButton->setEnabled(true);
    buttonState = UpdateButtonState::Success;
    checkUpdateButton->setText(tr("已是最新版本 ✓"));
    applyCheckUpdateStyle();

    // 3秒后恢复原文
    QTimer::singleShot(3000, this, [this]() {
        if (!isDownloading) {
            buttonState = UpdateButtonState::Idle;
            checkUpdateButton->setText(tr("检查更新"));
            applyCheckUpdateStyle();
        }
    });
}

void AboutForm::onUpdateCheckFailed()
{
    progressTimer->stop();
    isUpdatePending = false;
    checkUpdateButton->setEnabled(true);
    buttonState = UpdateButtonState::Failure;
    checkUpdateButton->setText(tr("检查失败，点击重试"));
    applyCheckUpdateStyle();
}

bool AboutForm::startPendingUpdateDownload()
{
    // 无待下载更新、或已在下载中：不重复触发，交给调用方处理。
    if (!isUpdatePending || isDownloading || pendingDownloadUrl.isEmpty()) {
        return false;
    }
    onStartDownload();
    return true;
}

void AboutForm::onStartDownload()
{
    if (isDownloading || pendingDownloadUrl.isEmpty()) return;

    // 【阶段一安全网】服务端声明了 updaterMin，而本机 updater 比它旧
    // （典型：用户跳过了阶段一，机器上还是旧 updater）。此时若自动动手，
    // 旧 updater 会把多文件全量包当主程序覆盖，把程序写坏。绝不下载、绝不自动
    // 应用，只把手动安装包摆到用户面前让人自己点。
    if (updateCheck.updaterTooOld()) {
        QDesktopServices::openUrl(QUrl(pendingDownloadUrl));
        buttonState = UpdateButtonState::Success;
        checkUpdateButton->setText(tr("本机更新组件过旧，已打开下载链接，请手动安装"));
        checkUpdateButton->setEnabled(true);
        applyCheckUpdateStyle();
        return;
    }

    isUpdatePending = false;
    isDownloading = true;
    updateCheck.cancelPendingRollback();
    resetDownloadDetails();
    checkUpdateButton->setEnabled(false);
    if (rollbackButton) rollbackButton->setEnabled(false);

    // 已开始下载：主界面齿轮解除爆红提示
    emit updateDownloadStarted();

    const QString downloadDir = UpdateCache::directory();
    if (!QDir().mkpath(downloadDir)) {
        onDownloadFailed(tr("无法创建更新缓存目录"));
        return;
    }
    // 保持下载对象的真实扩展名: 增量包(.patch)必须保留 .patch,
    // 否则 updater 会把它当完整包整文件覆盖, 破坏程序。
    // 多文件全量包(.deb/.AppImage)同样保留真实扩展名, updater 靠它区分包类型。
    const QString urlSuffix = QFileInfo(QUrl(pendingDownloadUrl).path()).suffix().toLower();
    QString fileName;
    if (urlSuffix == QStringLiteral("patch")) {
        fileName = QStringLiteral("qtox-update-%1.patch").arg(pendingLatestVersion);
    } else if (urlSuffix == QStringLiteral("deb")) {
        fileName = QStringLiteral("qtox-update-%1.deb").arg(pendingLatestVersion);
    } else if (urlSuffix == QStringLiteral("appimage")) {
        fileName = QStringLiteral("qtox-update-%1.AppImage").arg(pendingLatestVersion);
    } else if (urlSuffix == QStringLiteral("exe")) {
        fileName = QStringLiteral("qtox-update-%1.exe").arg(pendingLatestVersion);
    } else if (urlSuffix == QStringLiteral("apk")) {
        fileName = QStringLiteral("qtox-update-%1.apk").arg(pendingLatestVersion);
    } else {
#if defined(Q_OS_WIN)
        fileName = QStringLiteral("qtox-update-%1.exe").arg(pendingLatestVersion);
#elif defined(Q_OS_ANDROID)
        fileName = QStringLiteral("qtox-update-%1.apk").arg(pendingLatestVersion);
#else
        fileName = QStringLiteral("qtox-update-%1.bin").arg(pendingLatestVersion);
#endif
    }
    if (!updateCheck.availableBuildId().isEmpty()) {
        const QFileInfo info(fileName);
        fileName = info.completeBaseName() + QStringLiteral("-b%1.").arg(updateCheck.availableBuildId()) + info.suffix();
    }
    const QString targetPath = QDir(downloadDir).absoluteFilePath(fileName);

    updateCheck.downloadUpdate(pendingDownloadUrl, targetPath);
}

void AboutForm::resetDownloadDetails()
{
    downloadReceived = 0;
    downloadTotal = -1;
    downloadSampleBytes = 0;
    downloadSpeed = 0;
    downloadSampleClock.start();
    downloadProgressBar->setRange(0, 0);
    downloadProgressBar->show();
    downloadDetailsLabel->show();
    checkUpdateButton->setText(tr("正在下载…"));
    downloadDetailsTimer->start();
    refreshDownloadDetails();
}

void AboutForm::refreshDownloadDetails()
{
    if (!isDownloading) return;
    const qint64 elapsed = downloadSampleClock.elapsed();
    if (elapsed >= 500) {
        downloadSpeed = qMax<qint64>(0, downloadReceived - downloadSampleBytes) * 1000.0 / elapsed;
        downloadSampleBytes = downloadReceived;
        downloadSampleClock.restart();
    }
    const QString total = downloadTotal > 0 ? getHumanReadableSize(downloadTotal) : tr("总大小未知");
    QString remaining = tr("正在估算");
    if (downloadTotal > 0 && downloadReceived >= downloadTotal) {
        remaining = tr("正在校验");
    } else if (downloadTotal > 0 && downloadSpeed > 0) {
        const qint64 seconds = static_cast<qint64>(std::ceil((downloadTotal - downloadReceived) / downloadSpeed));
        remaining = seconds >= 60 ? tr("%1 分 %2 秒").arg(seconds / 60).arg(seconds % 60)
                                  : tr("%1 秒").arg(seconds);
    }
    downloadDetailsLabel->setText(tr("已下载 %1 / %2｜速度 %3/秒｜剩余 %4")
        .arg(getHumanReadableSize(downloadReceived), total,
             getHumanReadableSize(static_cast<quint64>(downloadSpeed)), remaining));
}

void AboutForm::onDownloadProgress(qint64 bytesReceived, qint64 bytesTotal)
{
    if (!isDownloading) return;
    // 新请求（含自动重试、增量包回退）必须清除上一包的速度和总大小。
    if ((bytesReceived == 0 && bytesTotal < 0) || bytesReceived < downloadReceived) {
        resetDownloadDetails();
    }
    if (downloadReceived == 0 && bytesReceived > 0) {
        downloadSampleBytes = bytesReceived; // 已有断点不计入本轮网络速度。
        downloadSampleClock.restart();
    }
    downloadReceived = qMax<qint64>(0, bytesReceived);
    downloadTotal = bytesTotal;
    if (bytesTotal > 0) {
        const int percent = qBound(0, static_cast<int>(100.0 * downloadReceived / bytesTotal), 100);
        downloadProgressBar->setRange(0, 100);
        downloadProgressBar->setValue(percent);
        checkUpdateButton->setText(tr("正在下载… %1%").arg(percent));
    } else {
        downloadProgressBar->setRange(0, 0);
        checkUpdateButton->setText(tr("正在下载…"));
    }
    refreshDownloadDetails();
}

void AboutForm::onDownloadFinished(const QString& filePath)
{
    downloadDetailsTimer->stop();
    downloadDetailsLabel->setText(tr("下载完成｜安装包大小 %1")
        .arg(getHumanReadableSize(qMax<qint64>(0, QFileInfo(filePath).size()))));
    isDownloading = false;
    downloadProgressBar->setVisible(false);
    downloadedUpdatePath = filePath;
#ifdef Q_OS_ANDROID
    emit updateDownloadFinished();
    buttonState=UpdateButtonState::Downloaded;
    checkUpdateButton->setText(tr("安装更新"));checkUpdateButton->setEnabled(true);applyCheckUpdateStyle();
    tryRestartUpdate();return;
#endif

    // 【自定义】下载完成后不再立即重启：齿轮恢复爆红提示，自动打开保存目录并弹窗让用户选择何时重启安装
    emit updateDownloadFinished();
    revealFileInFolder(filePath);

    const bool isRollback = updateCheck.isRollbackPending();
    // 主题化小弹窗：按钮颜色跟随当前主题，换主题不出现看不清的情况
    QMessageBox msgBox(this);
    msgBox.setWindowTitle(isRollback ? tr("回退包已下载") : tr("更新已下载"));
    msgBox.setIcon(QMessageBox::Question);
    msgBox.setText(isRollback
                       ? tr("历史兼容版本已下载并校验通过，是否立即重启并安装回退？")
                       : tr("新版已下载完成，是否立即重启安装？"));
    msgBox.setInformativeText(isRollback
                                  ? tr("回退前已完成数据备份；回退后将跳过当前版本弹窗，直至线上发布更新的修复版本。")
                                  : tr("您可以稍后重启，期间点击设置里的\"立即重启安装\"随时安装。"));
    QPushButton* restartBtn = msgBox.addButton(tr("立即重启"), QMessageBox::AcceptRole);
    restartBtn->setObjectName(QStringLiteral("restartUpdateBtn"));
    QPushButton* laterBtn = msgBox.addButton(tr("稍后重启"), QMessageBox::RejectRole);
    msgBox.setDefaultButton(restartBtn);

    // 复用公用弹窗主题与全局缩放组件，仅追加主按钮强调色（不写死 9pt 字号）
    style.applyThemeToMessageBox(&msgBox);
    const QColor restartColor(224, 85, 85); // 与"立即重启安装"按钮同款红
    msgBox.setStyleSheet(msgBox.styleSheet() + Style::scaleStyleSheet(QStringLiteral(
        "QPushButton#restartUpdateBtn { background-color: %1; color: #FFFFFF;"
        "  border: 1px solid %1; border-radius: 6px; padding: 6px 16px; min-width: 64px; font-weight: bold; }"
        "QPushButton#restartUpdateBtn:hover { background-color: %2; border-color: %2; }")
        .arg(restartColor.name(), QColor(240, 105, 105).name()), Style::uiScaleFactor()));
    Style::scaleUiTree(&msgBox);

    msgBox.exec();

    if (msgBox.clickedButton() == restartBtn) {
        tryRestartUpdate();
    } else {
        // 稍后重启：按钮变红色"立即重启安装"，用户随时点击安装
        buttonState = UpdateButtonState::Downloaded;
        checkUpdateButton->setText(tr("立即重启安装"));
        checkUpdateButton->setEnabled(true);
        applyCheckUpdateStyle();
    }
}

void AboutForm::onRestartUpdateClicked()
{
    tryRestartUpdate();
}

void AboutForm::tryRestartUpdate()
{
    if (downloadedUpdatePath.isEmpty()) {
        buttonState = UpdateButtonState::Failure;
        checkUpdateButton->setText(tr("更新失败：未找到已下载的更新包"));
        checkUpdateButton->setEnabled(true);
        applyCheckUpdateStyle();
        return;
    }

    const QString filePath = downloadedUpdatePath;
    const QString appDir = QCoreApplication::applicationDirPath();
    const bool isRollback = updateCheck.isRollbackPending();

    // 多文件全量包（NSIS 安装器 / deb / AppImage）必须由新 updater 安装。老客户端
    // 不认得 package 语义，交给旧 updater 会把安装包当主程序覆盖写坏程序，
    // 因此这里只提示手动安装，绝不自动动手。
    if (updateCheck.installMode() == QStringLiteral("package") && !updateCheck.canInstallPackage()) {
        // 【自定义】打开目录统一走公用组件，Linux/debian 多后端兜底
        Platform::openFolder(QFileInfo(filePath).absolutePath());
        if (isRollback) updateCheck.markRollbackApplied();
        buttonState = UpdateButtonState::Success;
        checkUpdateButton->setText(tr("下载完成，当前版本过旧，请手动安装"));
        checkUpdateButton->setEnabled(true);
        applyCheckUpdateStyle();
        return;
    }

#if defined(Q_OS_WIN)
    const QString currentExe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
    // 优先用自愈落地的新 updater（阶段一），回退程序目录的三件套。
    // 落地副本里 updater.exe 与 bspatch.exe 必然同目录，apply_bspatch 找得到。
    const QString updaterPath = resolveUpdater(appDir, QStringLiteral("updater.exe"));
    if (updaterPath.isEmpty()) {
        if (updateCheck.installMode() == QStringLiteral("package")) {
            QDesktopServices::openUrl(QUrl::fromLocalFile(filePath));
            if (isRollback) updateCheck.markRollbackApplied();
            buttonState = UpdateButtonState::Success;
            checkUpdateButton->setText(tr("已打开完整安装包，请按向导完成安装"));
            checkUpdateButton->setEnabled(true);
            applyCheckUpdateStyle();
            return;
        }
        qWarning() << "updater.exe not found (neither landed dir nor appDir):" << appDir;
        buttonState = UpdateButtonState::Failure;
        checkUpdateButton->setText(tr("更新失败：找不到 updater.exe"));
        checkUpdateButton->setEnabled(true);
        applyCheckUpdateStyle();
        return;
    }
    QStringList updateArguments{currentExe, filePath};
    if (updateCheck.isProgramUpdate()) {
        if (!updateCheck.programStillCompatible()) {
            buttonState = UpdateButtonState::Failure;
            checkUpdateButton->setText(tr("运行库已变化，请下载完整安装包"));
            checkUpdateButton->setEnabled(true);
            applyCheckUpdateStyle();
            return;
        }
        if (!updateCheck.isDiffPatchUpdate()
            && !filePath.endsWith(QStringLiteral(".patch"), Qt::CaseInsensitive)) {
            updateArguments << QStringLiteral("--replace") << updateCheck.programHash() << updateCheck.baseProgramHash();
        }
    }
    qint64 updaterPid = 0;
    if (!startUpdateHelper(updaterPath, updateArguments, errorLogDir, &updaterPid)) {
        qWarning() << "[UpdateInstall] 更新助手启动失败，保留主程序和安装包";
        buttonState = UpdateButtonState::Failure;
        checkUpdateButton->setText(tr("无法启动更新助手，请重试或手动安装"));
        checkUpdateButton->setEnabled(true);
        applyCheckUpdateStyle();
        return;
    }
    if (isRollback) updateCheck.markRollbackApplied();
    qInfo() << "[UpdateInstall] 已启动更新助手，进程=" << updaterPid;
    QCoreApplication::quit();

#elif defined(Q_OS_ANDROID)
    if (isRollback) {
        updateCheck.markRollbackApplied();
        QMessageBox::information(
            this, tr("Android 回退说明"),
            tr("历史安装包已下载并校验完成：\n%1\n\n"
               "由于 Android 系统不允许低版本号直接覆盖安装，请先备份/确认以下目录中的账号与聊天记录：\n%2\n\n"
               "卸载当前版本后，再安装上述历史安装包并恢复数据。")
                .arg(filePath, updateCheck.rollbackBackupDirectory()));
        buttonState = UpdateButtonState::Success;
        checkUpdateButton->setText(tr("回退包已就绪"));
        checkUpdateButton->setEnabled(true);
        if (rollbackButton) rollbackButton->setEnabled(true);
        applyCheckUpdateStyle();
        return;
    }
    QUrl fileUrl = QUrl::fromLocalFile(filePath);
    if (!QDesktopServices::openUrl(fileUrl)) {
        qWarning() << "Failed to open APK for install:" << filePath;
        buttonState = UpdateButtonState::Failure;
        checkUpdateButton->setText(tr("更新失败：无法打开安装器"));
        checkUpdateButton->setEnabled(true);
        if (rollbackButton) rollbackButton->setEnabled(true);
        applyCheckUpdateStyle();
        return;
    }
    if(auto* active=Widget::getInstance())active->syncMobileAccounts();
    const QString result=MobileInstaller::start(filePath);
    buttonState=UpdateButtonState::Downloaded;
    checkUpdateButton->setEnabled(true);
    installPermissionPending=result==QStringLiteral("permission");
    if(installPermissionPending)checkUpdateButton->setText(tr("授权后继续安装"));
    else if(result==QStringLiteral("started"))checkUpdateButton->setText(tr("已打开安装器"));
    else {
        const QString detail=result.isEmpty()?tr("无法打开安卓安装器"):result;
        qWarning()<<"[AndroidUpdate] install failed:"<<detail<<filePath;
        checkUpdateButton->setText(tr("重试安装"));
        checkUpdateButton->setToolTip(detail);
        downloadDetailsLabel->setText(detail);
        downloadDetailsLabel->show();
        QMessageBox::warning(this,tr("无法启动安装"),detail);
    }
    applyCheckUpdateStyle();

#else
    // AppImage 必须替换外层镜像文件本身（$APPIMAGE），而不是 /tmp/.mount_*/usr/bin/qtox：
    // 后者在只读挂载里，替换只会失败，用户下次启动仍是旧版本。
    QString updateTarget = QCoreApplication::applicationFilePath();
    const QString appImage = qEnvironmentVariable("APPIMAGE");
    if (!appImage.isEmpty()) {
        updateTarget = appImage;
    }
    // $APPIMAGE 缺失时程序仍可能跑在 AppImage 挂载里（无此变量即非 AppImage 运行，
    // 但防御性检查避免 updater 去写只读挂载）。
    if (updateTarget.contains(QStringLiteral("/.mount_"))) {
        qWarning() << "Refusing to update inside AppImage mount:" << updateTarget;
        // 【自定义】打开目录统一走公用组件，Linux/debian 多后端兜底
        Platform::openFolder(QFileInfo(filePath).absolutePath());
        if (isRollback) updateCheck.markRollbackApplied();
        buttonState = UpdateButtonState::Success;
        checkUpdateButton->setText(tr("下载完成，请手动替换") + tr("（AppImage 运行中无法自动更新）"));
        checkUpdateButton->setEnabled(true);
        applyCheckUpdateStyle();
        return;
    }

    if (updateCheck.isProgramUpdate() && !updateCheck.programStillCompatible()) {
        buttonState = UpdateButtonState::Failure;
        checkUpdateButton->setText(tr("运行库已变化，请下载完整安装包"));
        checkUpdateButton->setEnabled(true);
        applyCheckUpdateStyle();
        return;
    }

    // 优先用自愈落地的新 updater.sh（阶段一），回退程序目录。
    const QString updaterPath = resolveUpdater(appDir, QStringLiteral("updater.sh"));
    if (!updaterPath.isEmpty()) {
        if (!startUpdateHelper(QStringLiteral("bash"), {updaterPath, updateTarget, filePath}, errorLogDir)) {
            buttonState = UpdateButtonState::Failure;
            checkUpdateButton->setText(tr("无法启动更新助手，安装包已保留"));
            checkUpdateButton->setEnabled(true);
            applyCheckUpdateStyle();
            return;
        }
    } else {
        // 【自定义】打开目录统一走公用组件，Linux/debian 多后端兜底
        Platform::openFolder(QFileInfo(filePath).absolutePath());
        if (isRollback) updateCheck.markRollbackApplied();
        buttonState = UpdateButtonState::Success;
        checkUpdateButton->setText(tr("下载完成，请手动替换"));
        checkUpdateButton->setEnabled(true);
        applyCheckUpdateStyle();
        return;
    }
    if (isRollback) updateCheck.markRollbackApplied();
    QCoreApplication::quit();
#endif
}

void AboutForm::onDownloadFailed(const QString& errorString)
{
    const bool wasRollback = updateCheck.isRollbackPending();
    if (!wasRollback && !updateCheck.downloadSourceUrl().isEmpty())
        pendingDownloadUrl = updateCheck.downloadSourceUrl();
    updateCheck.cancelPendingRollback();
    downloadDetailsTimer->stop();
    downloadDetailsLabel->setText(tr("下载已停止｜已下载 %1 / %2")
        .arg(getHumanReadableSize(downloadReceived),
             downloadTotal > 0 ? getHumanReadableSize(downloadTotal) : tr("总大小未知")));
    isDownloading = false;
    isUpdatePending = !wasRollback && !pendingDownloadUrl.isEmpty();
    downloadProgressBar->setVisible(false);
    checkUpdateButton->setEnabled(true);
    if (rollbackButton) rollbackButton->setEnabled(true);
    buttonState = UpdateButtonState::Failure;
    checkUpdateButton->setText(tr("下载失败: %1").arg(errorString));
    applyCheckUpdateStyle();
}

void AboutForm::loadChangelog()
{
    const QColor textColor = style.getColor(Style::ColorPalette::MainText);
    if (changelogLoaded && changelogTextColor == textColor) {
        // 颜色没变仍需同步字号；保留当前展开状态及滚动位置。
        for (auto* heading : bodyUI->changelogGroup->findChildren<QToolButton*>())
            Style::setScaledFont(heading, Style::getFont(Style::Font::Medium));
        Style::ensureReadableControls(bodyUI->changelogGroup);
        return;
    }
    changelogLoaded = true;
    changelogTextColor = textColor;
    auto* layout = bodyUI->changelogLayout;

    while (QLayoutItem* item = layout->takeAt(0)) {
        if (QWidget* widget = item->widget()) {
            widget->deleteLater();
        }
        delete item;
    }

    QFile file(QStringLiteral(":/changelog.md"));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return;
    }

    const QRegularExpression boldRegex(QStringLiteral(R"(\*\*(.+?)\*\*)"));
    const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));

    QToolButton* currentButton = nullptr;
    QLabel* currentContent = nullptr;
    QString html;

    auto flushHtml = [&currentContent, &html]() {
        if (currentContent && !html.isEmpty()) {
            currentContent->setText(
                QStringLiteral("<body style='line-height:1.8'>%1</body>").arg(html));
            html.clear();
        }
    };
    auto finishVersion = [&]() {
        flushHtml();
        currentButton = nullptr;
        currentContent = nullptr;
    };
    auto startVersion = [&]() {
        finishVersion();
        const QString textColor = style.getColor(Style::ColorPalette::MainText).name();
        auto* button = new QToolButton(bodyUI->changelogGroup);
        button->setCheckable(true);
        Style::setScaledFont(button, Style::getFont(Style::Font::Medium));
        button->setAutoRaise(true);
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        button->setArrowType(Qt::RightArrow);
        button->setToolTip(tr("点击展开 / 收起该版本更新内容"));
        button->setStyleSheet(QStringLiteral(
            "QToolButton { border: none; background: transparent; text-align: left;"
            " font-weight: bold; padding: 4px 2px; color: %1; }").arg(textColor));
        QPalette btnPal = button->palette();
        btnPal.setColor(QPalette::WindowText, style.getColor(Style::ColorPalette::MainText));
        btnPal.setColor(QPalette::ButtonText, style.getColor(Style::ColorPalette::MainText));
        button->setPalette(btnPal);
        auto* content = new ChangelogContentLabel(bodyUI->changelogGroup);
        content->setWordWrap(true);
        content->setTextFormat(Qt::RichText);
        content->setTextInteractionFlags(Qt::TextSelectableByMouse);
        content->setContentsMargins(22, 0, 4, 8);
        content->setAlignment(Qt::AlignLeft | Qt::AlignTop);
        content->setVisible(false);
        QFont contentFont = content->font();
        contentFont.setLetterSpacing(QFont::AbsoluteSpacing, 1);
        content->setFont(contentFont);
        QPalette contentPal = content->palette();
        contentPal.setColor(QPalette::WindowText, style.getColor(Style::ColorPalette::MainText));
        content->setPalette(contentPal);
        layout->addWidget(button);
        layout->addWidget(content);
        connect(button, &QToolButton::toggled, this, [this, button, content](bool checked) {
            if (checked) {
                const auto siblings = bodyUI->changelogGroup->findChildren<QToolButton*>();
                for (QToolButton* other : siblings) {
                    if (other != button && other->isChecked()) {
                        other->setChecked(false);
                    }
                }
            }
            content->setVisible(checked);
            button->setArrowType(checked ? Qt::DownArrow : Qt::RightArrow);
            if (!checked) {
                // 收起时解除固定高度，恢复自动布局
                content->setMinimumHeight(0);
                content->setMaximumHeight(QWIDGETSIZE_MAX);
            }
            if (checked) {
                // 【自定义】展开后把当前版本标题滚到可视位置，不再跳到底部；
                // 并按实际内容宽度精确重算 label 高度 + 刷新容器高度，
                // 消除最后一个版本之后的滚动空白与版本间空隙
                QTimer::singleShot(0, this, [this, button, content]() {
                    const int w = content->width();
                    if (w > 0) {
                        content->setMinimumHeight(content->heightForWidth(w));
                        content->setMaximumHeight(content->heightForWidth(w));
                    }
                    if (QWidget* containerBody = bodyUI->scrollArea->widget()) {
                        containerBody->adjustSize();
                    }
                    bodyUI->scrollArea->ensureWidgetVisible(button, 0, 12);
                });
            }
        });
        currentButton = button;
        currentContent = content;
    };

    // 【自定义】版本标题识别：形如 "🔖 v2609.12 (2026-09-12)"。
    // 只有真正是本文件的版本标题时才开启新版本卡片；
    // 其它不以 "- " 或 "### " 开头的裸文本（如 changelog 里偶发漏写 "- " 的条目）
    // 一律并入当前版本内容区，绝不再被误当成新的版本主标题。
    const QRegularExpression versionHeaderRegex{QStringLiteral(
        R"(^[^0-9]*v?([0-9]{4}\.[0-9]{2})[^0-9]*([0-9]{4}-[0-9]{2}-[0-9]{2})[^0-9]*$)")};

    for (const QString& rawLine : lines) {
        const QString line = rawLine.trimmed();
        if (line.isEmpty() || line.startsWith(QStringLiteral("---"))) {
            continue;
        }
        if (line.startsWith(QStringLiteral("### "))) {
            html += QStringLiteral("<b>%1</b><br/>").arg(line.mid(4).toHtmlEscaped());
        } else if (line.startsWith(QStringLiteral("- "))) {
            QString text = line.mid(2).toHtmlEscaped();
            text.replace(boldRegex, QStringLiteral("<b>\\1</b>"));
            html += QStringLiteral("•&nbsp;%1<br/>").arg(text);
        } else if (const auto match = versionHeaderRegex.match(line); match.hasMatch()) {
            startVersion();
            currentButton->setText(QStringLiteral("v%1 (%2)").arg(match.captured(1), match.captured(2)));
        } else if (currentContent) {
            // 裸文本防御：并入当前版本内容区（即使漏了 "- " 前缀也安全显示）
            QString text = line.toHtmlEscaped();
            text.replace(boldRegex, QStringLiteral("<b>\\1</b>"));
            html += QStringLiteral("•&nbsp;%1<br/>").arg(text);
        } else {
            // changelog 开头若直接是裸文本（无任何版本标题可归入），兜底成一版
            startVersion();
            currentButton->setText(line);
        }
    }
    finishVersion();
}

void AboutForm::reloadTheme()
{
    QPalette detailsPalette = downloadDetailsLabel->palette();
    detailsPalette.setColor(QPalette::WindowText, style.getColor(Style::ColorPalette::MainText));
    downloadDetailsLabel->setPalette(detailsPalette);
    applySpinBoxTheming(style);
    replaceVersions();
    if (isVisible()) loadChangelog();
    applyCheckUpdateStyle();
    applyRollbackButtonStyle();
    applyExportButtonStyle();
}

void AboutForm::applyCheckUpdateStyle()
{
    if (!checkUpdateButton) {
        return;
    }
    // —— 以下颜色全部取自当前主题，reloadTheme() 时会重新调用本函数，自动跟随主题切换 ——
    const QColor bg = style.getColor(Style::ColorPalette::GroundBase);
    const bool light = Style::isLightColor(bg);
    const QColor muted = style.isTintedTheme() ? style.controlThemeColors()->secondary : QColor(150, 150, 150);
    const QColor fill = Style::themedInputBackground(bg);
    const QColor border = Style::themedBorder(bg);
    const QColor action = style.getColor(Style::ColorPalette::Action);
    // 成功(有更新/已最新)与失败态的动态配色
    const QColor successColor = style.isTintedTheme() ? style.controlThemeColors()->accent : light ? action.darker(120) : action;
    const QColor successHover = style.isTintedTheme() ? style.controlThemeColors()->accentHover : light ? action.darker(150) : action.lighter(120);
    const QColor successPressed = style.isTintedTheme() ? style.controlThemeColors()->accentPressed : successColor.darker(150);
    const QColor failColor = QColor(224, 85, 85); // 红，深浅主题通用
    const QColor failFill = light ? QColor(253, 241, 241) : QColor(74, 38, 38);
    // 有新版可下载：醒目的红色实底白字（深浅主题通用红）
    const QColor updateReadyColor(213, 52, 67);
    const QColor updateReadyHover(231, 75, 90);
    const QColor updateReadyPressed = updateReadyColor.darker(150);
    const QColor updateReadyFill = updateReadyColor;

    // 用 #checkUpdateButton 压掉 app 全局 QSS 的"QPushButton { min-height:48px; border-radius:24px }"
    // 高度保持 22px + 11px 圆角(=高度一半)= 真胶囊; 宽度收紧：min-width 118→68px、左右内边距 12→8px，减少横向留白
    const auto base = [&](const QColor& bkg, const QColor& fg, const QColor& brk) {
        return QStringLiteral(
                   "QPushButton#checkUpdateButton { background-color: %1; color: %2;"
                   " border: 1px solid %3; border-radius: 11px;"
                   " min-height: 20px; max-height: 22px; min-width: 68px;"
                   " padding: 0 8px; font-size: 9pt; font-weight: bold; }"
                   "QPushButton#checkUpdateButton:hover { border: 1px solid %4; }"
                   "QPushButton#checkUpdateButton:pressed { background-color: %5; }")
            .arg(bkg.name(), fg.name(), brk.name());
    };

    const auto apply = [&](const QString& sheet) {
        checkUpdateButton->setStyleSheet(Style::scaleStyleSheet(sheet, Style::uiScaleFactor())
            + ((buttonState == UpdateButtonState::UpdateReady || buttonState == UpdateButtonState::Downloaded)
               ? QString() : style.actionSurfaceStyleSheet(QStringLiteral("QPushButton#checkUpdateButton"))));
    };

    switch (buttonState) {
    case UpdateButtonState::Checking: {
        // 检查中：隐藏 禁用 + 灰字，圆角不变
        apply(
            base(fill, muted, border).arg(muted.name(), style.getColor(Style::ColorPalette::GroundBase).name()));
        break;
    }
    case UpdateButtonState::Success:
        // 已最新：主题强调色实底白字 + hover/pressed 变亮/变暗
        apply(
            base(successColor, QColor(255, 255, 255), successColor)
                .arg(successHover.name(), successPressed.name()));
        break;
    case UpdateButtonState::UpdateReady:
        // 已发现新版本：红色实底白字（醒目提示可下载），点击直接开始下载
        apply(
            base(updateReadyFill, QColor(255, 255, 255), updateReadyColor)
                .arg(updateReadyHover.name(), updateReadyPressed.name()));
        break;
    case UpdateButtonState::Downloaded:
        // 已下载待重启：同一款红色保持醒目，点击直接重启安装
        apply(
            base(updateReadyFill, QColor(255, 255, 255), updateReadyColor)
                .arg(updateReadyHover.name(), updateReadyPressed.name()));
        break;
    case UpdateButtonState::Failure:
        // 失败：红字红边，浅色主题浅红底、深色主题暗红底
        apply(
            base(failFill, failColor, failColor).arg(failColor.lighter(135).name(), failFill.darker(108).name()));
        break;
    case UpdateButtonState::Idle:
    default:
        // 空闲：绿色"检查更新"按钮（默认正常态），hover/pressed 变亮/变暗
        apply(
            base(successColor, QColor(255, 255, 255), successColor)
                .arg(successHover.name(), successPressed.name()));
        break;
    }
}

void AboutForm::applyRollbackButtonStyle()
{
    if (!rollbackButton) {
        return;
    }
    const QColor bg = style.getColor(Style::ColorPalette::GroundBase);
    const QColor fill = Style::themedInputBackground(bg);
    const QColor text = style.getColor(Style::ColorPalette::MainText);
    const QColor border = Style::themedBorder(bg);
    const QColor hoverFill = Style::isLightColor(bg) ? fill.darker(106) : fill.lighter(115);
    const QColor pressFill = Style::isLightColor(bg) ? fill.darker(114) : fill.lighter(128);
    rollbackButton->setStyleSheet(Style::scaleStyleSheet(QStringLiteral(
        "QPushButton#rollbackButton {"
        "  background-color: %1; color: %2; border: 1px solid %3; border-radius: 11px;"
        "  min-height: 20px; max-height: 22px; min-width: 72px;"
        "  padding: 0 10px; font-size: 9pt; font-weight: bold; }"
        "QPushButton#rollbackButton:hover { background-color: %4; }"
        "QPushButton#rollbackButton:pressed { background-color: %5; }"
        "QPushButton#rollbackButton:disabled { opacity: 0.55; }")
        .arg(fill.name(), text.name(), border.name(), hoverFill.name(), pressFill.name()),
        Style::uiScaleFactor()));
}

void AboutForm::onRollbackClicked()
{
    if (isDownloading || !downloadedUpdatePath.isEmpty()) {
        QMessageBox::information(this, tr("版本回退"),
                                 tr("当前正在下载或已有待重启安装包，请完成后再试。"));
        return;
    }
    updateCheck.checkForRollback();
}

void AboutForm::onRollbackChecking()
{
    if (rollbackButton) {
        rollbackButton->setEnabled(false);
        rollbackButton->setText(tr("检查历史中…"));
    }
}

void AboutForm::onRollbackUnavailable(const QString& reason)
{
    if (rollbackButton) {
        rollbackButton->setEnabled(true);
        rollbackButton->setText(tr("回退版本"));
    }
    QMessageBox::information(this, tr("版本回退"), reason);
}

void AboutForm::onRollbackOptionsAvailable(const QList<UpdateRollbackCandidate>& candidates)
{
    if (rollbackButton) {
        rollbackButton->setEnabled(true);
        rollbackButton->setText(tr("回退版本"));
    }
    if (candidates.isEmpty()) {
        onRollbackUnavailable(tr("暂无可回退的历史兼容版本。"));
        return;
    }

    QDialog dialog(this);
    dialog.setWindowTitle(tr("回退到上一个版本"));
    dialog.setFixedWidth(440);

    const QColor bg = style.getColor(Style::ColorPalette::GroundBase);
    const QColor panel = Style::themedInputBackground(bg);
    const QColor text = style.getColor(Style::ColorPalette::MainText);
    const QColor border = Style::themedBorder(bg);
    const QColor hoverFill = Style::isLightColor(bg) ? panel.darker(106) : panel.lighter(116);

    dialog.setStyleSheet(QStringLiteral(
        "QDialog { background-color: %1; }"
        "QLabel { color: %2; }"
        "QComboBox { background-color: %3; color: %2; border: 1px solid %4; border-radius: 6px; padding: 4px 30px 4px 10px; min-height: 24px; }"
        "QComboBox::drop-down { width: 0px; border: none; }"
        "QComboBox::down-arrow { image: none; width: 0px; height: 0px; }")
        .arg(bg.name(), text.name(), panel.name(), border.name()));

    auto* layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(16, 14, 16, 14);
    layout->setSpacing(10);

    auto* infoLabel = new QLabel(&dialog);
    infoLabel->setWordWrap(true);
    QString notice = tr("当前运行版本：%1\n\n"
                        "以下历史版本均已通过数字签名、完整性哈希及平台兼容性校验。"
                        "点击确认前将先自动备份您的账号配置与聊天记录，回退后将不再自动弹出当前问题版本更新。")
                         .arg(VersionInfo::gitDescribe());
#ifdef Q_OS_ANDROID
    notice += tr("\n\n提示：Android 系统禁止较低版本号直接覆盖安装，下载校验完成后需先卸载当前版本再安装旧版并导入备份。");
#endif
    infoLabel->setText(notice);
    layout->addWidget(infoLabel);

    auto* combo = new QComboBox(&dialog);
    for (const auto& candidate : candidates) {
        QString label = candidate.build.isEmpty()
            ? tr("v%1").arg(candidate.version)
            : tr("v%1（构建 %2）").arg(candidate.version, candidate.build);
        if (!candidate.publishedAt.isEmpty()) {
            label += tr(" · %1").arg(candidate.publishedAt.left(10));
        }
        combo->addItem(label);
    }
    ThemedComboArrow::apply(combo, style);
    ComboPopupLayout::apply(combo, style);
    layout->addWidget(combo);

    auto* btnRow = new QHBoxLayout();
    btnRow->addStretch();
    auto* cancelBtn = new QPushButton(tr("取消"), &dialog);
    auto* confirmBtn = new QPushButton(tr("备份并回退"), &dialog);
    cancelBtn->setCursor(Qt::PointingHandCursor);
    confirmBtn->setCursor(Qt::PointingHandCursor);
    cancelBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background-color: %1; color: %2; border: 1px solid %3; border-radius: 6px; padding: 5px 14px; }"
        "QPushButton:hover { background-color: %4; }")
        .arg(panel.name(), text.name(), border.name(), hoverFill.name()));
    style.applyCapsuleButton(confirmBtn, true);
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(confirmBtn);
    layout->addLayout(btnRow);

    connect(cancelBtn, &QPushButton::clicked, &dialog, &QDialog::reject);
    connect(confirmBtn, &QPushButton::clicked, &dialog, &QDialog::accept);

    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    const int index = combo->currentIndex();
    if (index < 0 || index >= candidates.size()) {
        return;
    }
    const UpdateRollbackCandidate selected = candidates.at(index);

    // 1. 回退前强制备份本地账号与聊天记录，备份失败则中止回退
    QString backupError;
    if (!updateCheck.backupDataForRollback(&backupError)) {
        QMessageBox::warning(
            this, tr("回退前备份失败"),
            tr("为保护您的聊天记录与账号配置，已取消本次回退：\n%1").arg(backupError));
        return;
    }
    qInfo() << "[UpdateRollback] 回退前本地数据已备份到:" << updateCheck.rollbackBackupDirectory();

    // 2. 检查当前更新组件能否自动应用所选完整安装包
    if (selected.installMode == QStringLiteral("package") && !updateCheck.canInstallPackage()) {
        QDesktopServices::openUrl(QUrl(selected.url));
        updateCheck.markRollbackApplied();
        QMessageBox::information(
            this, tr("请手动安装历史包"),
            tr("本地数据已备份至：\n%1\n\n已为您打开已验签历史安装包下载链接，请手动下载安装。")
                .arg(updateCheck.rollbackBackupDirectory()));
        return;
    }

    const QString downloadDir = UpdateCache::directory();
    if (!QDir().mkpath(downloadDir)) {
        QMessageBox::warning(this, tr("版本回退"), tr("无法创建更新缓存目录，请检查磁盘权限。"));
        return;
    }

    QString suffix = QFileInfo(QUrl(selected.url).path()).suffix();
    if (suffix.isEmpty()) {
#if defined(Q_OS_WIN)
        suffix = QStringLiteral("exe");
#elif defined(Q_OS_ANDROID)
        suffix = QStringLiteral("apk");
#else
        suffix = QStringLiteral("bin");
#endif
    }
    const QString fileName = selected.build.isEmpty()
        ? QStringLiteral("qtox-rollback-%1.%2").arg(selected.version, suffix)
        : QStringLiteral("qtox-rollback-%1-b%2.%3").arg(selected.version, selected.build, suffix);
    const QString targetPath = QDir(downloadDir).absoluteFilePath(fileName);

    isUpdatePending = false;
    isDownloading = true;
    downloadedUpdatePath.clear();
    resetDownloadDetails();
    checkUpdateButton->setEnabled(false);
    if (rollbackButton) rollbackButton->setEnabled(false);
    updateCheck.startRollbackDownload(selected, targetPath);
}

void AboutForm::applyExportButtonStyle()
{
    if (!exportLogButton) {
        return;
    }
    const QColor action = style.getColor(Style::ColorPalette::Action);
    const QColor ground = style.getColor(Style::ColorPalette::GroundBase);
    const bool light = Style::isLightColor(ground);
    const QColor gradStart = style.isTintedTheme() ? style.controlThemeColors()->accent : light ? action : action.lighter(130);
    const QColor gradEnd = style.isTintedTheme() ? style.controlThemeColors()->accent : light ? action.darker(120) : action.lighter(110);
    const QColor hoverStart = style.isTintedTheme() ? style.controlThemeColors()->accentHover : light ? action.lighter(110) : action.lighter(150);
    const QColor hoverEnd = style.isTintedTheme() ? style.controlThemeColors()->accentHover : light ? action.darker(110) : action.lighter(120);
    const QColor pressStart = style.isTintedTheme() ? style.controlThemeColors()->accentPressed : light ? action.darker(130) : action.lighter(90);
    const QColor pressEnd = style.isTintedTheme() ? style.controlThemeColors()->accentPressed : light ? action.darker(140) : action.lighter(80);
    exportLogButton->setStyleSheet(Style::scaleStyleSheet(QStringLiteral(
        "QPushButton#exportLogButton {"
        "  background: qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 %1,stop:1 %2);"
        "  color: #FFFFFF; border: none; border-radius: 12px;"
        "  min-height: 24px; max-height: 24px; font-size: 9pt; font-weight: bold; padding: 0 14px; }"
        "QPushButton#exportLogButton:hover {"
        "  background: qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 %3,stop:1 %4); }"
        "QPushButton#exportLogButton:pressed {"
        "  background: qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 %5,stop:1 %6); }")
        .arg(gradStart.name(), gradEnd.name(),
             hoverStart.name(), hoverEnd.name(),
             pressStart.name(), pressEnd.name()), Style::uiScaleFactor())
        + style.actionSurfaceStyleSheet(QStringLiteral("QPushButton#exportLogButton")));
}

// 【自定义】一键打包报错日志到桌面 zip 并弹出桌面窗口
void AboutForm::onExportLogClicked()
{
    QString error;
#ifdef Q_OS_ANDROID
    QTemporaryDir stage;
    const auto showResult = [this](const QString& message) {
        exportLogButton->setText(message);
        exportLogButton->setToolTip(message);
        auto* notice = new QMessageBox(QMessageBox::Information, tr("导出日志"), message, QMessageBox::Ok, this);
        notice->setAttribute(Qt::WA_DeleteOnClose);
        notice->open();
        QTimer::singleShot(6000, this, [this] {
            exportLogButton->setText(tr("导出报错日志"));
            exportLogButton->setToolTip(QString());
        });
    };
    if (!stage.isValid()) { showResult(tr("导出失败：无法创建临时目录")); return; }
    const QString zipPath = qtoxExportDiagnosticLogs(errorLogDir, stage.path(), &error);
    if (zipPath.isEmpty()) { showResult(tr("导出失败：%1").arg(error)); return; }
    const QJniObject context{QNativeInterface::QAndroidApplication::context()};
    const QJniObject source = QJniObject::fromString(zipPath);
    const QJniObject name = QJniObject::fromString(QFileInfo(zipPath).fileName());
    const QJniObject result = QJniObject::callStaticObjectMethod(
        "io/github/qtox/android/MobilePlatform", "saveLogToDownloads",
        "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;",
        context.object(), source.object<jstring>(), name.object<jstring>());
    if (!result.isValid()) { showResult(tr("导出失败，请重试")); return; }
    const QString failure = result.toString();
    showResult(failure.isEmpty() ? tr("日志已保存至 下载/qTox") : tr("导出失败：%1").arg(failure));
    return;
#else
    const QString zipPath = qtoxExportDiagnosticLogs(errorLogDir, QString(), &error);
#endif
    if (zipPath.isEmpty()) {
        qWarning() << "[ExportLog]" << error;
        QMessageBox::warning(this, tr("导出日志"), error);
        return;
    }
    const QString desktopDir = QFileInfo(zipPath).absolutePath();
    qInfo() << "[ExportLog] 诊断日志导出成功:" << zipPath;
    QMessageBox::information(this, tr("导出日志"),
                             tr("日志已导出到桌面：\n%1").arg(zipPath));

    // 弹出桌面窗口（Windows 直接定位到刚导出的 zip 文件）
    revealFileInFolder(zipPath);
}

void AboutForm::onUnstableVersion()
{
    bodyUI->unstableVersion->setVisible(true);
}

AboutForm::~AboutForm()
{
    Translator::unregister(this);
    delete bodyUI;
}

void AboutForm::retranslateUi()
{
    bodyUI->retranslateUi(this);
    exportLogGroup->setTitle(tr("导出日志"));
    if (rollbackButton) rollbackButton->setText(tr("回退版本"));
    replaceVersions();
}

void AboutForm::showEvent(QShowEvent* event)
{
    loadChangelog();
    GenericForm::showEvent(event);
}
