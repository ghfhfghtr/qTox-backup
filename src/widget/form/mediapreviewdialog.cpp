/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#include "mediapreviewdialog.h"

#include "src/chatlog/content/mediafiletype.h"

#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QPixmap>
#include <QPushButton>
#include <QSlider>
#include <QVBoxLayout>

#ifdef QTOX_MULTIMEDIA
#include <QAudioOutput>
#include <QMediaPlayer>
#include <QStyle>
#include <QTime>
#include <QVideoWidget>
#endif

#ifdef QTOX_PDF_PREVIEW
#include <QPdfDocument>
#include <QScrollArea>
#endif

#ifdef QTOX_MULTIMEDIA
namespace {
QString formatDuration(qint64 ms)
{
    const qint64 seconds = ms / 1000;
    return QStringLiteral("%1:%2:%3")
        .arg(seconds / 3600, 2, 10, QLatin1Char('0'))
        .arg((seconds % 3600) / 60, 2, 10, QLatin1Char('0'))
        .arg(seconds % 60, 2, 10, QLatin1Char('0'));
}
} // namespace
#endif

MediaPreviewDialog::MediaPreviewDialog(const QString& filePath, QWidget* parent)
    : QDialog(parent)
    , filePath_(filePath)
{
    setWindowTitle(QFileInfo(filePath).fileName());
    resize(900, 640);

#ifdef QTOX_MULTIMEDIA
    if (qtox::isAudioFile(filePath_) || qtox::isVideoFile(filePath_)) {
        buildMedia();
        return;
    }
#endif
#ifdef QTOX_PDF_PREVIEW
    if (qtox::isPdfFile(filePath_)) {
        buildPdfUi();
        return;
    }
#endif

    // 无对应 Qt 组件时退化为一个简单信息框
    auto* placeholder = new QLabel(tr("此文件类型不支持内嵌预览，请使用系统程序打开。"), this);
    placeholder->setAlignment(Qt::AlignCenter);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(placeholder);
}

MediaPreviewDialog::~MediaPreviewDialog() = default;

#ifdef QTOX_MULTIMEDIA
void MediaPreviewDialog::buildMedia()
{
    player = new QMediaPlayer(this);
    audioOutput = new QAudioOutput(this);
    player->setAudioOutput(audioOutput);

    auto* central = new QWidget(this);
    if (qtox::isVideoFile(filePath_)) {
        videoWidget = new QVideoWidget(central);
        videoWidget->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    } else {
        videoWidget = nullptr;
    }

    auto* controlBar = new QWidget(this);
    playButton = new QPushButton(controlBar);
    playButton->setFixedSize(32, 32);
    playButton->setIcon(style()->standardIcon(QStyle::SP_MediaPlay));
    playButton->setEnabled(false);

    positionSlider = new QSlider(Qt::Horizontal, controlBar);
    positionSlider->setRange(0, 0);
    positionSlider->setEnabled(false);

    timeLabel = new QLabel(QStringLiteral("0:00:00 / 0:00:00"), controlBar);

    auto* controlLayout = new QHBoxLayout(controlBar);
    controlLayout->setContentsMargins(8, 4, 8, 4);
    controlLayout->addWidget(playButton);
    controlLayout->addWidget(positionSlider, 1);
    controlLayout->addWidget(timeLabel);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    if (videoWidget != nullptr) {
        layout->addWidget(videoWidget, 1);
    } else {
        auto* hint = new QLabel(QFileInfo(filePath_).fileName(), this);
        hint->setAlignment(Qt::AlignCenter);
        layout->addWidget(hint, 1);
    }
    layout->addWidget(controlBar);

    connect(player, &QMediaPlayer::playbackStateChanged, this,
            &MediaPreviewDialog::updatePlayButtonIcon);
    connect(playButton, &QPushButton::clicked, this, &MediaPreviewDialog::togglePlay);
    connect(player, &QMediaPlayer::durationChanged, this, &MediaPreviewDialog::setSliderRange);
    connect(player, &QMediaPlayer::positionChanged, this, &MediaPreviewDialog::updatePosition);
    connect(positionSlider, &QSlider::valueChanged, this, &MediaPreviewDialog::seekToSlider);

    connect(player, &QMediaPlayer::mediaStatusChanged, this,
            [this](QMediaPlayer::MediaStatus status) {
        if (status == QMediaPlayer::LoadedMedia) {
            playButton->setEnabled(true);
            positionSlider->setEnabled(true);
            player->play();
        }
    });
    connect(player, &QMediaPlayer::errorOccurred, this, [this](QMediaPlayer::Error error,
                                                               const QString& errorString) {
        if (error != QMediaPlayer::NoError) {
            setWindowTitle(tr("预览失败：%1").arg(errorString));
            playButton->setEnabled(false);
        }
    });

    player->setSource(QUrl::fromLocalFile(filePath_));
    if (videoWidget != nullptr) {
        player->setVideoOutput(videoWidget);
    }
}

void MediaPreviewDialog::togglePlay()
{
    if (player == nullptr) {
        return;
    }
    if (player->playbackState() == QMediaPlayer::PlayingState) {
        player->pause();
    } else {
        player->play();
    }
}

void MediaPreviewDialog::updatePlayButtonIcon()
{
    if (playButton == nullptr) {
        return;
    }
    const QStyle::StandardPixmap pix = player != nullptr
        && player->playbackState() == QMediaPlayer::PlayingState
        ? QStyle::SP_MediaPause
        : QStyle::SP_MediaPlay;
    playButton->setIcon(style()->standardIcon(pix));
}

void MediaPreviewDialog::setSliderRange(qint64 duration)
{
    if (positionSlider == nullptr) {
        return;
    }
    positionSlider->setRange(0, static_cast<int>(duration));
    if (timeLabel != nullptr) {
        timeLabel->setText(QStringLiteral("%1 / %2").arg(QStringLiteral("0:00:00"),
                                                         formatDuration(duration)));
    }
}

void MediaPreviewDialog::updatePosition(qint64 position)
{
    if (positionSlider == nullptr || timeLabel == nullptr) {
        return;
    }
    // 用户拖拽滑块时不主动回写，避免拖动时跳动
    if (!positionSlider->isSliderDown()) {
        positionSlider->setValue(static_cast<int>(position));
    }
    timeLabel->setText(QStringLiteral("%1 / %2").arg(formatDuration(position),
                                                     formatDuration(player->duration())));
}

void MediaPreviewDialog::seekToSlider(int value)
{
    if (player != nullptr) {
        player->setPosition(value);
    }
}
#endif // QTOX_MULTIMEDIA

#ifdef QTOX_PDF_PREVIEW
void MediaPreviewDialog::buildPdfUi()
{
    pdfDoc = new QPdfDocument(this);
    if (pdfDoc->load(filePath_) != QPdfDocument::Error::None) {
        delete pdfDoc;
        pdfDoc = nullptr;
        auto* errLabel = new QLabel(tr("无法打开 PDF 文件。"), this);
        errLabel->setAlignment(Qt::AlignCenter);
        auto* layout = new QVBoxLayout(this);
        layout->addWidget(errLabel);
        return;
    }

    pdfScroll = new QScrollArea(this);
    pdfScroll->setWidgetResizable(true);
    auto* pageLabel = new QLabel(pdfScroll);
    pageLabel->setAlignment(Qt::AlignCenter);
    pdfScroll->setWidget(pageLabel);
    pdfPageLabelWidget = pageLabel;

    pdfPrevBtn = new QPushButton(tr("上一页"), this);
    pdfNextBtn = new QPushButton(tr("下一页"), this);
    pdfPageLabel = new QLabel(this);
    pdfPageLabel->setAlignment(Qt::AlignCenter);

    auto* navBar = new QWidget(this);
    auto* navLayout = new QHBoxLayout(navBar);
    navLayout->setContentsMargins(8, 4, 8, 4);
    navLayout->addWidget(pdfPrevBtn);
    navLayout->addStretch(1);
    navLayout->addWidget(pdfPageLabel);
    navLayout->addStretch(1);
    navLayout->addWidget(pdfNextBtn);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(pdfScroll, 1);
    layout->addWidget(navBar);

    connect(pdfPrevBtn, &QPushButton::clicked, this, [this]() {
        if (pdfPage > 0) {
            --pdfPage;
            renderPdfPage();
        }
    });
    connect(pdfNextBtn, &QPushButton::clicked, this, [this]() {
        if (pdfDoc && pdfPage < pdfDoc->pageCount() - 1) {
            ++pdfPage;
            renderPdfPage();
        }
    });
    renderPdfPage();
}

void MediaPreviewDialog::renderPdfPage()
{
    if (pdfDoc == nullptr || pdfPageLabelWidget == nullptr || pdfDoc->pageCount() == 0) {
        return;
    }
    const int page = pdfPage;
    const int count = pdfDoc->pageCount();
    pdfPageLabel->setText(tr("第 %1 / %2 页").arg(page + 1).arg(count));
    pdfPrevBtn->setEnabled(page > 0);
    pdfNextBtn->setEnabled(page < count - 1);

    const QSizeF pageSize = pdfDoc->pagePointSize(page);
    constexpr qreal zoom = 1.0;
    const QSize renderSize(qMax(1, static_cast<int>(pageSize.width() * zoom)),
                           qMax(1, static_cast<int>(pageSize.height() * zoom)));
    const QImage image = pdfDoc->render(page, renderSize);
    if (!image.isNull()) {
        pdfPageLabelWidget->setPixmap(QPixmap::fromImage(image));
        pdfPageLabelWidget->adjustSize();
    }
}
#endif // QTOX_PDF_PREVIEW
