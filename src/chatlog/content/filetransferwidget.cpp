/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "filetransferwidget.h"

#include "imagefiletype.h"
#include "mediafiletype.h"
#include "ui_filetransferwidget.h"

#include "src/core/corefile.h"
#include "src/persistence/settings.h"
#include "src/platform/folderopener.h"
#include "src/widget/commondialogs.h"
#include "src/widget/style.h"
#include "src/widget/tool/imageviewer.h"
#include "src/widget/tool/imessageboxmanager.h"
#include "src/widget/tool/svgiconbutton.h"
#include "src/widget/widget.h"
#include "util/display.h"

#ifdef QTOX_MULTIMEDIA
#include "src/widget/form/mediapreviewdialog.h"
#endif

#include <QImageReader>
#ifdef Q_OS_ANDROID
#include "src/widget/mobile/mobiledocumentlocation.h"
#include <QJniObject>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QInputMethod>
#endif

#include <QBuffer>
#include <QCursor>
#include <QDebug>
#include <QDesktopServices>
#include <QDir>
#include <QEnterEvent>
#include <QFile>
#include <QFileDialog>
#include <QIcon>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QVariantAnimation>
#include <QTimer>

#include <cassert>

namespace {
// 【自定义】气泡模式：图片与文件统一为 Signal 风格横向卡片尺寸
const int FILE_CARD_W = 210;
// 【自定义】文件卡片高度：文件名+大小+传输进度条+少量留白（4处紧凑）
const int FILE_CARD_H = 72;
// 【自定义】气泡内操作按钮边长（操作/取消两个按钮共用）
const int BUBBLE_BTN = 26;
// 【自定义】操作按钮右缘与卡片右边缘的间距，避免贴边
const int BUBBLE_PAD_R = 10;
} // namespace

// The leftButton is used to accept, pause, or resume a file transfer, as well as to open a
// received file.
// The rightButton is used to cancel a file transfer, or to open the directory a file was
// downloaded to.

FileTransferWidget::FileTransferWidget(QWidget* parent, CoreFile& _coreFile, ToxFile file,
                                       Settings& settings_, Style& style_,
                                       IMessageBoxManager& messageBoxManager_)
    : QWidget(parent)
    , coreFile{_coreFile}
    , ui(new Ui::FileTransferWidget)
    , fileInfo(file)
    , backgroundColor(style_.getColor(Style::ColorPalette::TransferMiddle))
    , buttonColor(style_.getColor(Style::ColorPalette::TransferWait))
    , buttonBackgroundColor(style_.getColor(Style::ColorPalette::GroundBase))
    , active(true)
    , settings(settings_)
    , style{style_}
    , messageBoxManager{messageBoxManager_}
{
    ui->setupUi(this);

    // hide the QWidget background (background-color: transparent doesn't seem to work)
    setAttribute(Qt::WA_TranslucentBackground, true);

    ui->previewButton->hide();
    ui->filenameLabel->setText(file.fileName);
    ui->progressBar->setValue(0);
    ui->fileSizeLabel->setText(getHumanReadableSize(file.progress.getFileSize()));
    ui->etaLabel->setText("");

    backgroundColorAnimation = new QVariantAnimation(this);
    backgroundColorAnimation->setDuration(500);
    backgroundColorAnimation->setEasingCurve(QEasingCurve::OutCubic);
    connect(backgroundColorAnimation, &QVariantAnimation::valueChanged, this,
            [this](const QVariant& val) {
                backgroundColor = val.value<QColor>();
                update();
            });

    buttonColorAnimation = new QVariantAnimation(this);
    buttonColorAnimation->setDuration(500);
    buttonColorAnimation->setEasingCurve(QEasingCurve::OutCubic);
    connect(buttonColorAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant& val) {
        buttonColor = val.value<QColor>();
        update();
    });

    connect(ui->leftButton, &QPushButton::clicked, this, &FileTransferWidget::onLeftButtonClicked);
    connect(ui->rightButton, &QPushButton::clicked, this, &FileTransferWidget::onRightButtonClicked);
    connect(ui->previewButton, &QPushButton::clicked, this,
            &FileTransferWidget::onPreviewButtonClicked);

    connect(&style, &Style::themeReload, this, &FileTransferWidget::reloadTheme);

    // Set lastStatus to anything but the file's current value, this forces an update
    lastStatus = file.status == ToxFile::FINISHED ? ToxFile::INITIALIZING : ToxFile::FINISHED;
    updateWidget(file);



    setFixedHeight(64);
}

FileTransferWidget::~FileTransferWidget()
{
    delete ui;
}

// TODO(sudden6): remove file IO from the UI
/**
 * @brief Dangerous way to find out if a path is writable.
 * @param filepath Path to file which should be deleted.
 * @return True, if file writeable, false otherwise.
 */
bool FileTransferWidget::tryRemoveFile(const QString& filepath)
{
    QFile tmp(filepath);
    const bool writable = tmp.open(QIODevice::WriteOnly);
    tmp.remove();
    return writable;
}

void FileTransferWidget::onFileTransferUpdate(ToxFile file)
{
    updateWidget(file);
}

bool FileTransferWidget::isActive() const
{
    return active;
}

// 【自定义】获取文件信息，用于复制到剪贴板
QString FileTransferWidget::getFilePath() const
{
    return fileInfo.filePath;
}

QString FileTransferWidget::getFileName() const
{
    return fileInfo.fileName;
}

bool FileTransferWidget::isImageFile() const
{
    return qtox::isImageFile(fileInfo.fileName);
}

void FileTransferWidget::acceptTransfer(const QString& filepath)
{
    if (filepath.isEmpty()) {
        return;
    }

    // Android SAF has already created the selected content URI. Never remove it
    // while probing writability; CoreFile opens it when the transfer is accepted.
#ifdef Q_OS_ANDROID
    const bool documentUri = filepath.startsWith(QStringLiteral("content://"));
#else
    const bool documentUri = false;
#endif
    if (!documentUri && !tryRemoveFile(filepath)) {
        const auto text = CommonDialogs::NoWritePermission();
        messageBoxManager.showWarning(text.first, text.second);
        return;
    }

    // everything ok!
    if (fileInfo.isConference) {
        coreFile.acceptConferenceFileRecvRequest(fileInfo.conferenceId, fileInfo.fileNum, filepath);
    } else {
        coreFile.acceptFileRecvRequest(fileInfo.friendId, fileInfo.fileNum, filepath);
    }
}

void FileTransferWidget::setBackgroundColor(const QColor& c, bool whiteFont)
{
    if (c != backgroundColor) {
        backgroundColorAnimation->setStartValue(backgroundColor);
        backgroundColorAnimation->setEndValue(c);
        backgroundColorAnimation->start();
    }

    setProperty("fontColor", whiteFont ? "white" : "black");

    setStyleSheet(style.getStylesheet("fileTransferInstance/filetransferWidget.qss", settings));
    Style::repolish(this);

    update();
}

void FileTransferWidget::setButtonColor(const QColor& c)
{
    if (c != buttonColor) {
        buttonColorAnimation->setStartValue(buttonColor);
        buttonColorAnimation->setEndValue(c);
        buttonColorAnimation->start();
    }
}

bool FileTransferWidget::drawButtonAreaNeeded() const
{
    return (ui->rightButton->isVisible() || ui->leftButton->isVisible())
           && !(ui->leftButton->isVisible() && ui->leftButton->objectName() == "ok");
}

void FileTransferWidget::paintEvent(QPaintEvent* event)
{
    std::ignore = event;
    // required by Hi-DPI support as border-image doesn't work.
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);

    // 【自定义】气泡模式：图片=方形缩略图框，文件=Signal 式横向卡片；右下角进度/状态角标
    if (bubbleMode) {
        // 图片=整卡缩略图背景卡片；文件=Signal 式横向卡片；状态角标统一放卡片右上角
        bool imageCard = !ui->previewButton->isHidden();
        QPainterPath cardPath;
        if (imageCard) {
            cardPath.addRoundedRect(QRectF(0, 0, width(), height()), 14, 14);
        } else {
            cardPath.addRoundedRect(QRectF(0, bubbleNameHeight, bubbleCardW, FILE_CARD_H), 14, 14);
        }
        painter.fillPath(cardPath, QBrush(bubbleCardColor()));
        return;
    }

    const qreal ratio =
        static_cast<qreal>(geometry().height()) / static_cast<qreal>(geometry().width());
    const int r = 24;
    const int buttonFieldWidth = 32;
    const int lineWidth = 1;

    // Draw the widget background:
    painter.setClipRect(QRect(0, 0, width(), height()));
    painter.setBrush(QBrush(backgroundColor));
    painter.drawRoundedRect(rect(), r * ratio, r, Qt::RelativeSize);

    if (drawButtonAreaNeeded()) {
        // Draw the button background:
        QPainterPath buttonBackground;
        buttonBackground.addRoundedRect(width() - 2 * buttonFieldWidth - lineWidth * 2, 0,
                                        buttonFieldWidth, buttonFieldWidth + lineWidth, 50, 50,
                                        Qt::RelativeSize);
        buttonBackground.addRect(width() - 2 * buttonFieldWidth - lineWidth * 2, 0,
                                 buttonFieldWidth * 2, buttonFieldWidth / 2);
        buttonBackground.addRect(width() - 1.5 * buttonFieldWidth - lineWidth * 2, 0,
                                 buttonFieldWidth * 2, buttonFieldWidth + 1);
        buttonBackground.setFillRule(Qt::WindingFill);
        painter.setBrush(QBrush(buttonBackgroundColor));
        painter.drawPath(buttonBackground);

        // Draw the left button:
        QPainterPath leftButton;
        leftButton.addRoundedRect(QRect(width() - 2 * buttonFieldWidth - lineWidth, 0,
                                        buttonFieldWidth, buttonFieldWidth),
                                  50, 50, Qt::RelativeSize);
        leftButton.addRect(QRect(width() - 2 * buttonFieldWidth - lineWidth, 0,
                                 buttonFieldWidth / 2, buttonFieldWidth / 2));
        leftButton.addRect(QRect(width() - 1.5 * buttonFieldWidth - lineWidth, 0,
                                 buttonFieldWidth / 2, buttonFieldWidth));
        leftButton.setFillRule(Qt::WindingFill);
        painter.setBrush(QBrush(buttonColor));
        painter.drawPath(leftButton);

        // Draw the right button:
        painter.setBrush(QBrush(buttonColor));
        painter.setClipRect(QRect(width() - buttonFieldWidth, 0, buttonFieldWidth, buttonFieldWidth));
        painter.drawRoundedRect(rect(), r * ratio, r, Qt::RelativeSize);
    }
}

void FileTransferWidget::reloadTheme()
{
    buttonBackgroundColor = style.getColor(Style::ColorPalette::GroundBase);
    updateBackgroundColor(lastStatus);

    // Also refresh button color (button color does not go through animation, it follows the status directly)
    switch (lastStatus) {
    case ToxFile::TRANSMITTING:
        setButtonColor(style.controlAccent(Style::ColorPalette::TransferGood));
        break;
    case ToxFile::PAUSED:
        setButtonColor(style.getColor(Style::ColorPalette::TransferMiddle));
        break;
    default:
        break;
    }
    update();
}

void FileTransferWidget::updateWidgetColor(const ToxFile& file)
{
    if (lastStatus == file.status) {
        return;
    }

    updateBackgroundColor(file.status);
    // 【自定义】气泡模式下卡片底色随状态变化（成功绿/失败红），立即重绘并刷新文字色
    if (bubbleMode) {
        refreshBubbleTextColor();
        update();
    }
}

void FileTransferWidget::updateWidgetText(const ToxFile& file)
{
    if (lastStatus == file.status && file.status != ToxFile::PAUSED) {
        return;
    }

    switch (file.status) {
    case ToxFile::INITIALIZING:
        if (file.direction == ToxFile::SENDING) {
            ui->progressLabel->setText(tr("等待发送...", "file transfer widget"));
        } else {
            ui->progressLabel->setText(tr("接收此文件", "file transfer widget"));
        }
        break;
    case ToxFile::PAUSED:
        ui->etaLabel->setText("");
        if (file.pauseStatus.localPaused()) {
            ui->progressLabel->setText(tr("已暂停", "file transfer widget"));
        } else {
            ui->progressLabel->setText(tr("对方已暂停", "file transfer widget"));
        }
        break;
    case ToxFile::TRANSMITTING:
        ui->etaLabel->setText("");
        ui->progressLabel->setText(tr("恢复中...", "file transfer widget"));
        break;
    case ToxFile::BROKEN:
        ui->progressLabel->setText(tr("已中断", "file transfer widget"));
        ui->etaLabel->setText("");
        break;
    case ToxFile::CANCELED:
        break;
    case ToxFile::FINISHED:
        break;
    default:
        qCritical() << "Invalid file status";
        assert(false);
    }
}

void FileTransferWidget::updatePreview(const ToxFile& file)
{
    if (lastStatus == file.status) {
        return;
    }

    switch (file.status) {
    case ToxFile::INITIALIZING:
    case ToxFile::PAUSED:
    case ToxFile::TRANSMITTING:
    case ToxFile::BROKEN:
    case ToxFile::CANCELED:
        if (file.direction == ToxFile::SENDING) {
            showPreview(file.filePath);
        }
        break;
    case ToxFile::FINISHED:
        showPreview(file.filePath);
        break;
    default:
        qCritical() << "Invalid file status";
        assert(false);
    }
}

void FileTransferWidget::updateFileProgress(const ToxFile& file)
{
    switch (file.status) {
    case ToxFile::INITIALIZING:
    case ToxFile::PAUSED:
        break;
    case ToxFile::TRANSMITTING: {
        auto speed = file.progress.getSpeed();
        auto progress = file.progress.getProgress();
        auto remainingTime = file.progress.getTimeLeftSeconds();

        ui->progressBar->setValue(static_cast<int>(progress * 100.0));

        // update UI
        if (speed > 0) {
            // ETA
            const QTime toGo = QTime(0, 0).addSecs(remainingTime);
            const QString format =
                toGo.hour() > 0 ? QStringLiteral("hh:mm:ss") : QStringLiteral("mm:ss");
            ui->etaLabel->setText(toGo.toString(format));
        } else {
            ui->etaLabel->setText("");
        }

        ui->progressLabel->setText(getHumanReadableSize(speed) + "/s");
        break;
    }
    case ToxFile::BROKEN:
        ui->progressBar->setValue(static_cast<int>(file.progress.getProgress() * 100.0));
        break;
    case ToxFile::CANCELED:
    case ToxFile::FINISHED: {
        ui->progressBar->hide();
        ui->progressLabel->hide();
        ui->etaLabel->hide();
        break;
    }
    default:
        qCritical() << "Invalid file status";
        assert(false);
    }
}

void FileTransferWidget::updateSignals(const ToxFile& file)
{
    if (lastStatus == file.status) {
        return;
    }

    switch (file.status) {
    case ToxFile::CANCELED:
    case ToxFile::FINISHED:
        active = false;
        disconnect(&coreFile, nullptr, this, nullptr);
        break;
    case ToxFile::BROKEN:
        // Do not disconnect signals, keep resume and cancel capabilities
        active = true;
        break;
    case ToxFile::INITIALIZING:
    case ToxFile::PAUSED:
    case ToxFile::TRANSMITTING:
        break;
    default:
        qCritical() << "Invalid file status";
        assert(false);
    }
}

void FileTransferWidget::setupButtons(const ToxFile& file)
{
    if (bubbleMode) {
        updateBubbleActionButton();
        return;
    }

    if (lastStatus == file.status && file.status != ToxFile::PAUSED) {
        return;
    }

    switch (file.status) {
    case ToxFile::TRANSMITTING:
        ui->leftButton->setIcon(QIcon(style.getImagePath("fileTransferInstance/pause.svg", settings)));
        ui->leftButton->setObjectName("pause");
        ui->leftButton->setToolTip(tr("暂停传输"));

        ui->rightButton->setIcon(QIcon(style.getImagePath("fileTransferInstance/no.svg", settings)));
        ui->rightButton->setObjectName("cancel");
        ui->rightButton->setToolTip(tr("取消传输"));

        setButtonColor(style.controlAccent(Style::ColorPalette::TransferGood));
        break;

    case ToxFile::PAUSED:
        if (file.pauseStatus.localPaused()) {
            ui->leftButton->setIcon(
                QIcon(style.getImagePath("fileTransferInstance/arrow_white.svg", settings)));
            ui->leftButton->setObjectName("resume");
            ui->leftButton->setToolTip(tr("恢复传输"));
        } else {
            ui->leftButton->setIcon(
                QIcon(style.getImagePath("fileTransferInstance/pause.svg", settings)));
            ui->leftButton->setObjectName("pause");
            ui->leftButton->setToolTip(tr("暂停传输"));
        }

        ui->rightButton->setIcon(QIcon(style.getImagePath("fileTransferInstance/no.svg", settings)));
        ui->rightButton->setObjectName("cancel");
        ui->rightButton->setToolTip(tr("取消传输"));

        setButtonColor(style.getColor(Style::ColorPalette::TransferMiddle));
        break;

    case ToxFile::INITIALIZING:
        ui->rightButton->setIcon(QIcon(style.getImagePath("fileTransferInstance/no.svg", settings)));
        ui->rightButton->setObjectName("cancel");
        ui->rightButton->setToolTip(tr("取消传输"));

        if (file.direction == ToxFile::SENDING) {
            ui->leftButton->setIcon(
                QIcon(style.getImagePath("fileTransferInstance/pause.svg", settings)));
            ui->leftButton->setObjectName("pause");
            ui->leftButton->setToolTip(tr("暂停传输"));
        } else {
            ui->leftButton->setIcon(
                QIcon(style.getImagePath("fileTransferInstance/yes.svg", settings)));
            ui->leftButton->setObjectName("accept");
            ui->leftButton->setToolTip(tr("接受传输"));
        }
        break;
    case ToxFile::CANCELED:
        ui->leftButton->hide();
        ui->rightButton->setIcon(QIcon(style.getImagePath("fileTransferInstance/no.svg", settings)));
        ui->rightButton->setObjectName("dismiss");
        ui->rightButton->setToolTip(tr("清除历史"));   // canceled state: shows the "Clear history" button, click to remove from chat
        ui->rightButton->show();
        break;
    case ToxFile::BROKEN:
        ui->leftButton->hide();
        ui->rightButton->setIcon(QIcon(style.getImagePath("fileTransferInstance/no.svg", settings)));
        ui->rightButton->setObjectName("dismiss");   // 【自定义】失败/中断后可直接把这条记录从聊天中删除，不再一直挂着
        ui->rightButton->setToolTip(tr("删除记录"));
        ui->rightButton->show();
        break;
    case ToxFile::FINISHED:
        ui->leftButton->setIcon(QIcon(style.getImagePath("fileTransferInstance/yes.svg", settings)));
        ui->leftButton->setObjectName("ok");
        ui->leftButton->setToolTip(tr("打开文件"));
        ui->leftButton->show();

        ui->rightButton->setIcon(QIcon(style.getImagePath("fileTransferInstance/dir.svg", settings)));
        ui->rightButton->setObjectName("dir");
        ui->rightButton->setToolTip(tr("打开文件所在文件夹"));
        ui->rightButton->show();

        break;
    default:
        qCritical() << "Invalid file status";
        assert(false);
    }
}

void FileTransferWidget::handleButton(QPushButton* btn)
{
    if (fileInfo.direction == ToxFile::SENDING) {
        if (btn->objectName() == "cancel") {
            if (fileInfo.isConference) {
                coreFile.cancelConferenceFileSend(fileInfo.conferenceId, fileInfo.fileNum);
            } else {
                coreFile.cancelFileSend(fileInfo.friendId, fileInfo.fileNum);
            }
        } else if (btn->objectName() == "pause") {
            if (!fileInfo.isConference) {
                coreFile.pauseResumeFile(fileInfo.friendId, fileInfo.fileNum);
            }
        } else if (btn->objectName() == "resume") {
            if (!fileInfo.isConference) {
                coreFile.pauseResumeFile(fileInfo.friendId, fileInfo.fileNum);
            }
        }
    } else // receiving or paused
    {
        if (btn->objectName() == "cancel") {
            if (fileInfo.isConference) {
                coreFile.cancelConferenceFileRecv(fileInfo.conferenceId, fileInfo.fileNum);
            } else {
                coreFile.cancelFileRecv(fileInfo.friendId, fileInfo.fileNum);
            }
        } else if (btn->objectName() == "pause") {
            if (!fileInfo.isConference) {
                coreFile.pauseResumeFile(fileInfo.friendId, fileInfo.fileNum);
            }
        } else if (btn->objectName() == "resume") {
            if (!fileInfo.isConference) {
                coreFile.pauseResumeFile(fileInfo.friendId, fileInfo.fileNum);
            }
        } else if (btn->objectName() == "accept") {
#ifdef Q_OS_ANDROID
            auto* dialog = new QFileDialog(this, tr("保存文件"));
            dialog->setAttribute(Qt::WA_DeleteOnClose);
            dialog->setAcceptMode(QFileDialog::AcceptSave);
            dialog->selectFile(fileInfo.fileName);
            connect(dialog, &QFileDialog::urlSelected, this, [this](const QUrl& destination) {
                if (!destination.isEmpty())
                    acceptTransfer(destination.isLocalFile() ? destination.toLocalFile()
                        : destination.toString(QUrl::FullyEncoded));
            }, Qt::QueuedConnection);
            QGuiApplication::inputMethod()->hide();
            QTimer::singleShot(200, dialog, [dialog] { dialog->open(); });
#else
            const QString path =
                QFileDialog::getSaveFileName(Q_NULLPTR,
                                             tr("保存文件", "Title of the file saving dialog"),
                                             QDir(settings.getFileReceiveDirectory())
                                                 .filePath(fileInfo.fileName));
            acceptTransfer(path);
#endif
        }
    }

    if (btn->objectName() == "dismiss") {
        hide();
        emit dismissRequested();
        return;
    }

    if (btn->objectName() == "ok" || btn->objectName() == "previewButton") {
        if (fileInfo.status != ToxFile::FINISHED) {
            messageBoxManager.showInfo(tr("文件正在传输中"),
                                       tr("该文件尚未接收完成，请等待传输完成后再打开预览。"));
            return;
        }
        // Custom modification: received completed image files open with the built-in ImageViewer dialog,
        // instead of opening with the system default program; non-image files still use native open logic.
        if (qtox::isImageFile(fileInfo.fileName) && QFile::exists(fileInfo.filePath)) {
            // Custom modification: pass nullptr as parent so ImageViewer becomes an independent top-level window,
            // instead of being embedded inside the chat area (previously using this as parent limited the dialog to the chat area).
#ifdef Q_OS_ANDROID
            auto* host = Widget::getInstance();
            auto* viewer = new ImageViewer(fileInfo.filePath, host ? host->window() : nullptr);
#else
            auto* viewer = new ImageViewer(fileInfo.filePath, nullptr);
#endif
            if (!viewer->isLoaded()) {
                viewer->deleteLater();
                messageBoxManager.showWarning(tr("无法预览图片"),
                                              tr("图片文件尚未完整或格式不受支持，无法打开预览。"));
                return;
            }
            viewer->setAttribute(Qt::WA_DeleteOnClose);
            viewer->show();
            viewer->raise();
            viewer->activateWindow();
#ifdef QTOX_MULTIMEDIA
        } else if ((qtox::isAudioFile(fileInfo.fileName) || qtox::isVideoFile(fileInfo.fileName))
                   && QFile::exists(fileInfo.filePath)) {
            // Custom modification: audio/video use the embedded preview dialog, no longer the system default program
            auto* preview = new MediaPreviewDialog(fileInfo.filePath, nullptr);
            preview->setAttribute(Qt::WA_DeleteOnClose);
            preview->show();
            preview->raise();
            preview->activateWindow();
#endif
#ifdef QTOX_PDF_PREVIEW
        } else if (qtox::isPdfFile(fileInfo.fileName) && QFile::exists(fileInfo.filePath)) {
            // Custom modification: PDF uses the embedded preview dialog
            auto* preview = new MediaPreviewDialog(fileInfo.filePath, nullptr);
            preview->setAttribute(Qt::WA_DeleteOnClose);
            preview->show();
            preview->raise();
            preview->activateWindow();
#endif
        } else {
            messageBoxManager.confirmExecutableOpen(QFileInfo(fileInfo.filePath));
        }
    } else if (btn->objectName() == "dir") {
#ifdef Q_OS_ANDROID
        MobileDocumentLocation::open(fileInfo.filePath);
        return;
#endif
        const QString dirPath = QFileInfo(fileInfo.filePath).dir().path();
        // 【自定义】打开所在文件夹统一走公用组件，Linux/debian 多后端兜底
        Platform::openFolder(dirPath);
    }
}

void FileTransferWidget::showPreview(const QString& filename)
{
    if (bubbleMode) {
        // 【自定义修改】图片气泡只显示图，不受"图片预览"设置影响
        const bool showThumb = qtox::isImageFile(fileInfo.fileName) && QFile::exists(filename);
        if (showThumb != bubbleShowThumb) {
            bubbleShowThumb = showThumb;
            setupBubbleLayout(bubbleSenderName);
        }
        if (showThumb) {
            ui->previewButton->setIconFromFile(filename);
            ui->previewButton->show();
        } else {
            ui->previewButton->hide();
        }
        if (bubbleTypeIconLabel != nullptr) {
            bubbleTypeIconLabel->setVisible(!showThumb);
        }
        return;
    }

    if (settings.getImagePreview()) {
        ui->previewButton->setIconFromFile(filename);
        ui->previewButton->show();
    } else {
        ui->previewButton->hide();
    }
}

void FileTransferWidget::onLeftButtonClicked()
{
    handleButton(ui->leftButton);
}

void FileTransferWidget::onRightButtonClicked()
{
    handleButton(ui->rightButton);
}

void FileTransferWidget::onPreviewButtonClicked()
{
    handleButton(ui->previewButton);
}

void FileTransferWidget::updateWidget(const ToxFile& file)
{
    // Allow fileNum to change on resume, but reject updates for a different file identity.
    if (file.friendId != fileInfo.friendId || file.direction != fileInfo.direction
        || file.fileName != fileInfo.fileName
        || file.progress.getFileSize() != fileInfo.progress.getFileSize()
        || (!file.resumeFileId.isEmpty() && !fileInfo.resumeFileId.isEmpty()
            && file.resumeFileId != fileInfo.resumeFileId)) {
        qWarning() << "FileTransferWidget: received update for non-matching file";
        return;
    }

    fileInfo = file;

    // Custom modification: progress refresh throttling now uses the current time (previously it used
    // progress.lastSampleTime(), but sample timestamps only switch every 4 seconds, causing the progress
    // bar of small transfers to barely refresh and jump from 0 to done, especially visible on the sender
    // side). Now it refreshes whenever more than ~150ms has elapsed, so the bar moves smoothly.
    const bool shouldUpdateFileProgress =
        file.status != ToxFile::TRANSMITTING || lastTransmissionUpdate == QTime()
        || lastTransmissionUpdate.msecsTo(QTime::currentTime()) > 150;

    updatePreview(file);
    if (shouldUpdateFileProgress)
        updateFileProgress(file);
    updateWidgetText(file);
    updateWidgetColor(file);
    setupButtons(file);
    updateSignals(file);

    lastStatus = file.status;

    // 【自定义】气泡模式：并入 150ms 节流统一刷新进度角标、底部进度条与悬停按钮状态
    // （性能加固：不再让每个数据包都触发刷新）
    if (bubbleMode && shouldUpdateFileProgress) {
        const double oldProg = bubbleProgress;
        bubbleProgress = file.progress.getProgress();
        const bool progChanged = qAbs(oldProg - bubbleProgress) > 1e-9;
        updateBubbleProgress();
        updateBubbleActionButton();
        if (bubbleProgressBar != nullptr && bubbleProgressBar->isVisible() && progChanged) {
            bubbleProgressBar->update();
        }
    }

    if (shouldUpdateFileProgress) {
        lastTransmissionUpdate = QTime::currentTime();
        if (!bubbleMode) {
            update();
        }
        // 气泡模式下避免调用 update()，仅更新子控件，减少重绘范围
    }
}

void FileTransferWidget::updateBackgroundColor(const ToxFile::FileStatus status)
{
    switch (status) {
    case ToxFile::INITIALIZING:
    case ToxFile::PAUSED:
    case ToxFile::TRANSMITTING:
        setBackgroundColor(style.getColor(Style::ColorPalette::TransferMiddle), false);
        break;
    case ToxFile::BROKEN:
    case ToxFile::CANCELED:
        setBackgroundColor(style.getColor(Style::ColorPalette::TransferBad), true);
        break;
    case ToxFile::FINISHED:
        setBackgroundColor(style.getColor(Style::ColorPalette::TransferGood), true);
        break;
    default:
        qCritical() << "Invalid file status";
        assert(false);
    }
}

/* 【自定义】气泡右下角发送时间（Signal 风格小字） */
void FileTransferWidget::setBubbleTime(const QString& time)
{
    bubbleTime = time;
    if (!bubbleMode) {
        return;
    }
    if (bubbleShowThumb) {
        if (bubbleTimeLabel != nullptr) {
            bubbleTimeLabel->setText(bubbleTime);
        }
    } else if (bubbleFileSizeLabel != nullptr) {
        bubbleFileSizeLabel->setText(getHumanReadableSize(fileInfo.progress.getFileSize())
                                     + (bubbleTime.isEmpty() ? QString()
                                                             : QStringLiteral(" · ") + bubbleTime));
    }
}

void FileTransferWidget::setBubbleActionButtonVisible(bool visible)
{
    if (bubbleActionButton != nullptr) {
        visible = visible || fileInfo.status == ToxFile::FINISHED
            || fileInfo.status == ToxFile::BROKEN || fileInfo.status == ToxFile::CANCELED;
        const bool wasVisible = bubbleActionButton->isVisible();
        if (wasVisible == visible) {
            return;
        }
        bubbleActionButton->setVisible(visible);
    }
}

/* 【自定义】气泡模式：图片与文件统一为 Signal 风格横向小卡片 */
void FileTransferWidget::setBubbleMode(bool bubble, const QString& senderName)
{
    setProperty("qtoxBubbleScaling", bubble);
    bubbleMode = bubble;
    if (!bubble) {
        return;
    }

    bubbleSenderName = senderName;
    // 【自定义修改】图片气泡一律走缩略图（不再受"图片预览"设置影响，确保只显示图不显示文件名）
    bubbleShowThumb = qtox::isImageFile(fileInfo.fileName) && QFile::exists(fileInfo.filePath);
    setupBubbleLayout(senderName);
    bubbleProgress = fileInfo.progress.getProgress();
    updateBubbleActionButton();
    updateBubbleProgress();
    showPreview(fileInfo.filePath);
    update();
}

void FileTransferWidget::setupBubbleLayout(const QString& senderName)
{
    ui->filenameLabel->hide();
    ui->progressBar->hide();
    ui->statusWidget->hide();
    ui->buttonWidget->hide();

    // previewButton 移出布局，改为手动定位
    ui->gridLayout_3->removeWidget(ui->previewButton);
    ui->previewButton->setStyleSheet(
        QStringLiteral("QPushButton { border: none; border-radius: 14px; }"));
    ui->previewButton->setFlat(true);

    // 名字标签（气泡内部顶部，小号灰字，Signal 风格）
    if (!senderName.isEmpty()) {
        if (bubbleNameLabel == nullptr) {
            bubbleNameLabel = new QLabel(this);
            bubbleNameLabel->setStyleSheet(
                QStringLiteral("font-size: 11px; font-weight: bold; color: #909090;"
                               " background: transparent; border: none;"));
            bubbleNameLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        }
        bubbleNameLabel->setText(senderName);
        bubbleNameLabel->show();
        bubbleNameHeight = 20;
    } else if (bubbleNameLabel != nullptr) {
        bubbleNameLabel->hide();
        bubbleNameHeight = 0;
    }

    if (bubbleActionButton == nullptr) {
        bubbleActionButton = new SvgIconButton(this);
        bubbleActionButton->setFixedSize(26, 26);
        bubbleActionButton->setCursor(Qt::PointingHandCursor);
        bubbleActionButton->setIconSize(QSize(15, 15));
        // 【自定义】现代化操作按钮：毛玻璃半透明胶囊 + 白图标 + 细描边，悬停提亮
        bubbleActionButton->setStyleSheet(
            QStringLiteral("QPushButton { background: rgba(20,20,24,150); border: 1px solid"
                           " rgba(255,255,255,70); border-radius: 13px; }"
                           "QPushButton:hover { background: rgba(20,20,24,215);"
                           " border-color: rgba(255,255,255,150); }"
                           "QPushButton:pressed { background: rgba(0,0,0,200); }"));
        connect(bubbleActionButton, &QPushButton::clicked, this,
                [this]() { handleButton(bubbleActionButton); });
    }
    bubbleActionButton->hide();

    // 【自定义】气泡取消按钮：传输中/暂停时显示，与操作按钮并排
    if (bubbleCancelButton == nullptr) {
        bubbleCancelButton = new SvgIconButton(this);
        bubbleCancelButton->setFixedSize(26, 26);
        bubbleCancelButton->setCursor(Qt::PointingHandCursor);
        bubbleCancelButton->setIconSize(QSize(15, 15));
        bubbleCancelButton->setStyleSheet(
            QStringLiteral("QPushButton { background: rgba(180,40,40,180); border: 1px solid"
                           " rgba(255,80,80,100); border-radius: 13px; }"
                           "QPushButton:hover { background: rgba(200,50,50,230);"
                           " border-color: rgba(255,100,100,180); }"
                           "QPushButton:pressed { background: rgba(140,30,30,220); }"));
        connect(bubbleCancelButton, &QPushButton::clicked, this,
                [this]() { handleButton(bubbleCancelButton); });
    }
    bubbleCancelButton->hide();

    {
        // 图片与文件统一为横向卡片：左侧图标/缩略图，右侧文件名+大小
        // 【自定义修改】只要文件名是图片格式就走缩略图分支，绝不显示文件名/大小
        const bool imageFile = qtox::isImageFile(fileInfo.fileName);
        if (imageFile) {
            if (bubbleTypeIconLabel) bubbleTypeIconLabel->hide();
            if (bubbleFileNameLabel) bubbleFileNameLabel->hide();
        } else {

            // 文件：Signal 式横向小卡片（左=类型图标，右=文件名+大小）
            ui->previewButton->hide();
            if (bubbleTypeIconLabel == nullptr) {
                bubbleTypeIconLabel = new QLabel(this);
                bubbleTypeIconLabel->setAlignment(Qt::AlignCenter);
                bubbleTypeIconLabel->setStyleSheet(
                    QStringLiteral("background: transparent; border: none;"));
            }
            const qreal iconDpr = devicePixelRatioF() * Style::uiScaleFactor();
            QPixmap typeIcon = QIcon(QStringLiteral(":/img/file_type.svg")).pixmap(
                QSize(qRound(36 * iconDpr), qRound(36 * iconDpr)));
            typeIcon.setDevicePixelRatio(iconDpr);
            bubbleTypeIconLabel->setPixmap(typeIcon);
            bubbleTypeIconLabel->show();
            bubbleTypeIconLabel->setGeometry(10, bubbleNameHeight + 14, 36, 40);
        }

        if (bubbleNameLabel != nullptr) {
            bubbleNameLabel->setGeometry(4, 0, bubbleCardW - 8, 20);
        }

        const QString sizeText = getHumanReadableSize(fileInfo.progress.getFileSize())
                                 + (bubbleTime.isEmpty() ? QString()
                                                         : QStringLiteral(" · ") + bubbleTime);
        const QFontMetrics nameMetrics(QFont(QStringLiteral("Arial"), 12, QFont::Bold));
        const QFontMetrics sizeMetrics(QFont(QStringLiteral("Arial"), 10, QFont::Normal));
        // 【自定义】右侧文本区宽度=文件名与大小文本的最大者；
        // 卡片宽度=文本区+右下按钮（18px）及间距，随内容自适应（右侧不留大空白），封顶 FILE_CARD_W
        bubbleTextW = qMax(nameMetrics.horizontalAdvance(fileInfo.fileName),
                           sizeMetrics.horizontalAdvance(sizeText));
        // 右侧为操作按钮预留实际宽度 BUBBLE_BTN + 两个按钮间距 + 右侧内边距，
        // 此前误按 18px 预留而按钮实际 26px，导致长文件名时按钮溢出卡片右缘 4px
        bubbleCardW = qBound(170, 70 + bubbleTextW + 4 + BUBBLE_BTN + 6 + BUBBLE_PAD_R, FILE_CARD_W);

        if (bubbleFileNameLabel == nullptr) {
            bubbleFileNameLabel = new QLabel(this);
            bubbleFileNameLabel->setStyleSheet(
                QStringLiteral("font-size: 12px; font-weight: bold; color: %1;"
                               " background: transparent; border: none;")
                    .arg(bubbleTextColor().name()));
            bubbleFileNameLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        }
        // 文件名可用宽度 = 卡片内扣除左侧文本起点与右侧按钮区；文件名太长时在卡片内省略号截断
        const int nameAvail = qMax(40, bubbleCardW - 70 - 4 - BUBBLE_BTN - 6 - BUBBLE_PAD_R);
        bubbleFileNameLabel->setText(nameMetrics.elidedText(fileInfo.fileName, Qt::ElideMiddle,
                                                            qMin(bubbleTextW, nameAvail)));
        bubbleFileNameLabel->setVisible(!imageFile);
        bubbleFileNameLabel->setGeometry(70, bubbleNameHeight + 6, qMin(bubbleTextW, nameAvail),
                                         20);

        if (bubbleFileSizeLabel == nullptr) {
            bubbleFileSizeLabel = new QLabel(this);
            bubbleFileSizeLabel->setStyleSheet(
                QStringLiteral("font-size: 10px; color: %1;"
                               " background: transparent; border: none;")
                    .arg(bubbleTextColor().name()));
            bubbleFileSizeLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        }
        bubbleFileSizeLabel->setText(sizeText);
        bubbleFileSizeLabel->show();
        bubbleFileSizeLabel->setGeometry(70, bubbleNameHeight + 26, bubbleTextW, 16);

        if (bubbleTimeLabel != nullptr) {
            bubbleTimeLabel->hide();
        }
        // 【自定义】操作按钮与可见文件名文本右端对齐、垂直居中卡片（不再单独占右下角一列）
        // 操作按钮靠右对齐：右缘距卡片右边缘 BUBBLE_PAD_R，
        // 并夹紧到卡片内，避免长文件名时按钮越出卡片
        const int fActionX = qMin(70 + qMin(bubbleTextW, nameAvail) + 6,
                                  bubbleCardW - BUBBLE_BTN - BUBBLE_PAD_R);
        bubbleActionButton->setGeometry(
            fActionX, bubbleNameHeight + (FILE_CARD_H - BUBBLE_BTN) / 2, BUBBLE_BTN, BUBBLE_BTN);
        bubbleCancelButton->setGeometry(
            fActionX - BUBBLE_BTN - 4,
            bubbleNameHeight + (FILE_CARD_H - BUBBLE_BTN) / 2, BUBBLE_BTN, BUBBLE_BTN);
        bubbleActionButton->raise();
        bubbleCancelButton->raise();
        if (imageFile) {
            // 保留原有卡片尺寸与右侧操作按钮，左侧腾出文件名区域用于大图。
            const int thumbnailWidth = qMax(56, bubbleCardW - 98);
            ui->previewButton->setFixedSize(thumbnailWidth, FILE_CARD_H - 12);
            ui->previewButton->setGeometry(6, bubbleNameHeight + 6,
                                           thumbnailWidth, FILE_CARD_H - 12);
            ui->previewButton->setIconSize(ui->previewButton->size());
            const int detailsX = thumbnailWidth + 12;
            bubbleFileSizeLabel->setGeometry(detailsX, bubbleNameHeight + 47,
                                             bubbleCardW - detailsX - BUBBLE_PAD_R, 18);
            bubbleFileSizeLabel->setToolTip(sizeText);
        }
        setFixedSize(bubbleCardW, bubbleNameHeight + FILE_CARD_H);
    }
}

void FileTransferWidget::updateBubbleActionButton()
{
    qDebug() << "[BubbleBtn] called, bubbleMode=" << bubbleMode
             << "status=" << fileInfo.status << "dir=" << fileInfo.direction;
    if (bubbleActionButton == nullptr) {
        qDebug() << "[BubbleBtn] bubbleActionButton is null, returning";
        return;
    }
    const bool terminal = fileInfo.status == ToxFile::FINISHED
        || fileInfo.status == ToxFile::CANCELED || fileInfo.status == ToxFile::BROKEN;
    if (terminal) {
        bubbleActionButton->move(bubbleCardW - BUBBLE_BTN - 5, bubbleNameHeight + 4);
    } else {
        const int nameAvail = qMax(40, bubbleCardW - 70 - 4 - BUBBLE_BTN - 6 - BUBBLE_PAD_R);
        const int x = qMin(70 + qMin(bubbleTextW, nameAvail) + 6,
                           bubbleCardW - BUBBLE_BTN - BUBBLE_PAD_R);
        bubbleActionButton->move(x, bubbleNameHeight + (FILE_CARD_H - BUBBLE_BTN) / 2);
    }

    // 【自定义】性能加固：仅当状态/图标切换时才重建按钮，避免每次数据包都解析 SVG
    QString wantImg;
    QString wantName;
    QString wantTip;
    switch (fileInfo.status) {
    case ToxFile::INITIALIZING:
        if (fileInfo.direction == ToxFile::SENDING) {
            wantImg = QStringLiteral("no.svg");
            wantName = QStringLiteral("cancel");
            wantTip = tr("取消传输");
        } else {
            wantImg = QStringLiteral("yes.svg");
            wantName = QStringLiteral("accept");
            wantTip = tr("保存到…");
        }
        break;
    case ToxFile::TRANSMITTING:
        wantImg = QStringLiteral("pause.svg");
        wantName = QStringLiteral("pause");
        wantTip = tr("暂停传输");
        break;
    case ToxFile::PAUSED:
        if (fileInfo.pauseStatus.localPaused()) {
            wantImg = QStringLiteral("arrow_white.svg");
            wantName = QStringLiteral("resume");
            wantTip = tr("恢复传输");
        } else {
            wantImg = QStringLiteral("pause.svg");
            wantName = QStringLiteral("pause");
            wantTip = tr("暂停传输");
        }
        break;
    case ToxFile::BROKEN:
        wantImg = QStringLiteral("no.svg");
        wantName = QStringLiteral("dismiss");   // 【自定义】失败/中断后可直接从聊天删除该记录
        wantTip = tr("删除记录");
        break;
    case ToxFile::CANCELED:
        wantImg = QStringLiteral("no.svg");
        wantName = QStringLiteral("dismiss");
        wantTip = tr("清除历史");
        break;
    case ToxFile::FINISHED:
        wantImg = QStringLiteral("dir.svg");
        wantName = QStringLiteral("dir");
        wantTip = tr("打开文件所在文件夹");
        break;
    default:
        return;
    }

    // 【自定义】气泡取消按钮：传输中/暂停/等待接受时显示红色X取消按钮，其他状态隐藏
    if (bubbleCancelButton != nullptr) {
        const bool showCancel = (fileInfo.status == ToxFile::TRANSMITTING
                                 || fileInfo.status == ToxFile::PAUSED
                                 || fileInfo.status == ToxFile::INITIALIZING);
        qDebug() << "[BubbleCancel] showCancel=" << showCancel
                 << "status=" << fileInfo.status;
        if (showCancel) {
            bubbleCancelButton->setSvgIcon(
                style.getImagePath(QStringLiteral("fileTransferInstance/no.svg"), settings));
            bubbleCancelButton->setObjectName(QStringLiteral("cancel"));
            bubbleCancelButton->setToolTip(tr("取消传输"));
            bubbleCancelButton->show();
        } else {
    bubbleCancelButton->hide();
        }
    }

    if (wantName == lastBubbleBtnName) {
        return;
    }
    lastBubbleBtnName = wantName;

    bubbleActionButton->setSvgIcon(
        style.getImagePath(QStringLiteral("fileTransferInstance/") + wantImg, settings));
    bubbleActionButton->setObjectName(wantName);
    bubbleActionButton->setToolTip(wantTip);
    bubbleActionButton->show();
}

// 【自定义】气泡模式下卡片底色随传输状态变化：
// 成功=纯绿色底，失败/取消/中断=纯红色底，其余进行中/等待=默认浅灰底
QColor FileTransferWidget::bubbleCardColor() const
{
    switch (fileInfo.status) {
    case ToxFile::FINISHED:
        return style.getColor(Style::ColorPalette::TransferGood);
    case ToxFile::BROKEN:
    case ToxFile::CANCELED:
        return style.getColor(Style::ColorPalette::TransferBad);
    default:
        return style.getColor(Style::ColorPalette::TransferMiddle);
    }
}

// 【自定义】气泡卡片上的文字色：纯色绿/红底上用白色，浅灰底上用深灰
QColor FileTransferWidget::bubbleTextColor() const
{
    switch (fileInfo.status) {
    case ToxFile::FINISHED:
    case ToxFile::BROKEN:
    case ToxFile::CANCELED:
        return QColor(255, 255, 255);
    default:
        return QColor(64, 64, 64);
    }
}

// 【自定义】状态改变时刷新卡片上已有的文件名/大小标签颜色
void FileTransferWidget::refreshBubbleTextColor()
{
    const QColor c = bubbleTextColor();
    if (bubbleFileNameLabel != nullptr) {
        bubbleFileNameLabel->setStyleSheet(
            QStringLiteral("font-size: 12px; font-weight: bold; color: %1;"
                           " background: transparent; border: none;")
                .arg(c.name()));
    }
    if (bubbleFileSizeLabel != nullptr) {
        bubbleFileSizeLabel->setStyleSheet(
            QStringLiteral("font-size: 10px; color: %1;"
                           " background: transparent; border: none;")
                .arg(c.name()));
    }
}

void FileTransferWidget::updateBubbleProgress()
{
    bubbleProgress = fileInfo.progress.getProgress();
    // 【自定义】气泡模式必须显示传输进度条：发送/接收/暂停中均显示，现代化胶囊样式
    if (bubbleProgressBar == nullptr) {
        bubbleProgressBar = new QProgressBar(this);
        bubbleProgressBar->setObjectName(QStringLiteral("bubbleTransferProgress"));
        bubbleProgressBar->setTextVisible(true);
        bubbleProgressBar->setStyleSheet(
            QStringLiteral("QProgressBar { background: rgba(0,0,0,85); border: none;"
                           " border-radius: 6px; text-align: center; color: white;"
                           " font-size: 9px; font-weight: bold; }"
                           "QProgressBar::chunk { background: #3fb950;"
                           " border-radius: 6px; }"));
        bubbleProgressBar->hide();
    }
    const bool active = fileInfo.status == ToxFile::INITIALIZING
                        || fileInfo.status == ToxFile::TRANSMITTING
                        || fileInfo.status == ToxFile::PAUSED;
    // 【自定义】性能加固：仅状态/数值/文本变化才刷新，避免每个数据包都重排重绘
    const bool isImageCard = !ui->previewButton->isHidden();

    /* 【诊断·气泡图片进度】只在"有变化"时打一行，便于定位进度条不出现的原因。
     * 需要区分三种可能：
     *   - active 为假      → 根本没进入传输中状态，进度条按设计不显示
     *   - 进度恒为 0        → getProgress() 没拿到值（分母缺失或节流吞掉）
     *   - 进度正常但看不到   → 几何位置算错，控件画到可视区之外
     * 三种情况的表面现象都是"没进度条"，只靠肉眼看无法区分。 */
    {
        const bool pctChanged = bubbleProgress != lastDiagBubbleProgress;
        if (pctChanged || isImageCard != lastBubbleImageCard) {
            qDebug().nospace() << "[ImgProg]"
                              << "status=" << static_cast<int>(fileInfo.status)
                              << "active=" << (active ? 1 : 0)
                              << "pct=" << qRound(bubbleProgress * 100)
                              << "size=" << fileInfo.progress.getFileSize()
                              << "isImage=" << (qtox::isImageFile(fileInfo.fileName) ? 1 : 0)
                              << "isImageCard=" << (isImageCard ? 1 : 0)
                              << "barHidden=" << (bubbleProgressBar->isHidden() ? 1 : 0);
            lastDiagBubbleProgress = bubbleProgress;
        }
    }

    if (active) {
        if (bubbleProgressBar->property("completionShown").toBool())
            bubbleProgressBar->setProperty("completionShown", false);
        const int pct = qBound(0, static_cast<int>(bubbleProgress * 100.0), 100);
        QString text;
        if (fileInfo.status == ToxFile::INITIALIZING) {
            text = fileInfo.direction == ToxFile::SENDING ? tr("等待发送") : tr("等待接收");
        } else if (fileInfo.status == ToxFile::PAUSED) {
            text = tr("已暂停 %1%").arg(pct);
        } else {
            const double speed = fileInfo.progress.getSpeed();
            text = speed > 0
                ? QStringLiteral("%1% · %2/s").arg(pct).arg(getHumanReadableSize(speed))
                : QStringLiteral("%1%").arg(pct);
        }
        const bool changed = pct != lastBubblePct || text != lastBubbleBarText
                             || isImageCard != lastBubbleImageCard
                             || bubbleProgressBar->isHidden();
        if (changed) {
            bubbleProgressBar->setValue(pct);
            bubbleProgressBar->setFormat(text);
            // 图片：进度条浮在缩略图底部（贴卡片底）；文件：进度条位于大小文本下方
            if (isImageCard) {
                const QRect g(9, bubbleNameHeight + FILE_CARD_H - 17, qMax(1, bubbleCardW - 18), 12);
                if (bubbleProgressBar->geometry() != g) {
                    bubbleProgressBar->setGeometry(g);
                }
            } else {
                const QRect g(70, bubbleNameHeight + 50, bubbleCardW - 70 - 4, 12);
                if (bubbleProgressBar->geometry() != g) {
                    bubbleProgressBar->setGeometry(g);
                }
            }
            lastBubblePct = pct;
            lastBubbleBarText = text;
            lastBubbleImageCard = isImageCard;
            if (bubbleProgressBar->isHidden()) {
                bubbleProgressBar->show();
                bubbleProgressBar->raise();
            }
            // 避免触发全局重绘导致消息区跳动
        } else if (bubbleProgressBar->isVisible()) {
            bubbleProgressBar->update();
        }
    } else if (fileInfo.status == ToxFile::FINISHED && lastBubblePct >= 0
               && !bubbleProgressBar->property("completionShown").toBool()) {
        // 极快的小文件也保留真实完成状态一小段时间，不虚构传输百分比。
        bubbleProgressBar->setProperty("completionShown", true);
        bubbleProgressBar->setValue(100);
        bubbleProgressBar->setFormat(tr("已完成"));
        bubbleProgressBar->show();
        bubbleProgressBar->raise();
        QTimer::singleShot(500, this, [this] {
            if (bubbleProgressBar && fileInfo.status == ToxFile::FINISHED)
                bubbleProgressBar->hide();
        });
    } else if (fileInfo.status != ToxFile::FINISHED && !bubbleProgressBar->isHidden()) {
        bubbleProgressBar->hide();
    }
}

void FileTransferWidget::enterEvent(QEnterEvent* event)
{
    QWidget::enterEvent(event);
}

void FileTransferWidget::leaveEvent(QEvent* event)
{
    QWidget::leaveEvent(event);
}
