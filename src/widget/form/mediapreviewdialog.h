/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QDialog>
#include <QString>

class QAudioOutput;
class QLabel;
class QMediaPlayer;
class QPushButton;
class QSlider;
class QVideoWidget;

#ifdef QTOX_PDF_PREVIEW
class QPdfDocument;
class QScrollArea;
#endif

/**
 * @brief 音视频/PDF 内嵌预览对话框
 *
 * 音视频使用 Qt Multimedia 播放（QMediaPlayer + QVideoWidget/QAudioOutput）；
 * PDF 使用 Qt Pdf 渲染为图片分页浏览。该功能由 CMake 检测到对应 Qt 组件后
 * 通过 QTOX_MULTIMEDIA / QTOX_PDF_PREVIEW 宏启用，组件缺失时保持系统打开。
 */
class MediaPreviewDialog : public QDialog
{
    Q_OBJECT

public:
    explicit MediaPreviewDialog(const QString& filePath, QWidget* parent = nullptr);
    ~MediaPreviewDialog() override;

private:
    void buildMedia();
    void buildPdfUi();
    void togglePlay();
    void updatePlayButtonIcon();
    void setSliderRange(qint64 duration);
    void updatePosition(qint64 position);
    void seekToSlider(int value);

    QMediaPlayer* player = nullptr;
    QAudioOutput* audioOutput = nullptr;
    QVideoWidget* videoWidget = nullptr;
    QPushButton* playButton = nullptr;
    QSlider* positionSlider = nullptr;
    QLabel* timeLabel = nullptr;

#ifdef QTOX_PDF_PREVIEW
    QPdfDocument* pdfDoc = nullptr;
    int pdfPage = 0;
    QScrollArea* pdfScroll = nullptr;
    QLabel* pdfPageLabel = nullptr;
    QPushButton* pdfPrevBtn = nullptr;
    QPushButton* pdfNextBtn = nullptr;
    QLabel* pdfPageLabelWidget = nullptr;
    void renderPdfPage();
#endif

    QString filePath_;
};
