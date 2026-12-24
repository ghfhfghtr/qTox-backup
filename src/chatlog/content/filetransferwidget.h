/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "src/core/toxfile.h"

#include <QLabel>
#include <QTime>
#include <QWidget>

class CoreFile;

namespace Ui {
class FileTransferWidget;
}

class QVariantAnimation;
class QPushButton;
class Settings;
class Style;
class IMessageBoxManager;
class SvgIconButton;

class FileTransferWidget : public QWidget
{
    Q_OBJECT

public:
    FileTransferWidget(QWidget* parent, CoreFile& _coreFile, ToxFile file, Settings& settings,
                       Style& style, IMessageBoxManager& messageBoxManager);
    ~FileTransferWidget() override;
    bool isActive() const;
    void onFileTransferUpdate(ToxFile file);
    // 【自定义】获取文件路径/文件名，用于复制到剪贴板
    QString getFilePath() const;
    QString getFileName() const;
    bool isImageFile() const;

    // 【自定义】气泡模式：图片=方形缩略图，文件=Signal 式横向小卡片
    void setBubbleMode(bool bubble, const QString& senderName = QString());
    // 【自定义】气泡右下角发送时间（Signal 风格小字）
    void setBubbleTime(const QString& time);
    // 【自定义】悬停操作按钮（右下角），由消息行悬停统一控制显示，与三点按钮一致
    void setBubbleActionButtonVisible(bool visible);

signals:
    void dismissRequested();

protected:
    void updateWidgetColor(const ToxFile& file);
    void updateWidgetText(const ToxFile& file);
    void updateFileProgress(const ToxFile& file);
    void updateSignals(const ToxFile& file);
    void updatePreview(const ToxFile& file);
    void setupButtons(const ToxFile& file);
    void handleButton(QPushButton* btn);
    void showPreview(const QString& filename);
    void acceptTransfer(const QString& filepath);
    void setBackgroundColor(const QColor& c, bool whiteFont);
    void setButtonColor(const QColor& c);

    bool drawButtonAreaNeeded() const;

    void paintEvent(QPaintEvent* event) final;
    void enterEvent(QEnterEvent* event) final;
    void leaveEvent(QEvent* event) final;

public slots:
    void reloadTheme();

private slots:
    void onLeftButtonClicked();
    void onRightButtonClicked();
    void onPreviewButtonClicked();

private:
    static bool tryRemoveFile(const QString& filepath);

    void updateWidget(const ToxFile& file);
    void updateBackgroundColor(ToxFile::FileStatus status);

    // 【自定义】气泡模式辅助
    void setupBubbleLayout(const QString& senderName);
    void updateBubbleActionButton();
    void updateBubbleProgress();
    QColor bubbleCardColor() const;
    QColor bubbleTextColor() const;
    void refreshBubbleTextColor();

private:
    CoreFile& coreFile;
    Ui::FileTransferWidget* ui;
    ToxFile fileInfo;
    QVariantAnimation* backgroundColorAnimation = nullptr;
    QVariantAnimation* buttonColorAnimation = nullptr;
    QColor backgroundColor;
    QColor buttonColor;
    QColor buttonBackgroundColor;

    bool active;
    QTime lastTransmissionUpdate;
    ToxFile::FileStatus lastStatus = ToxFile::INITIALIZING;
    Settings& settings;
    Style& style;
    IMessageBoxManager& messageBoxManager;

    // 【自定义】气泡模式成员
    bool bubbleMode = false;
    bool bubbleShowThumb = false;
    int bubbleNameHeight = 0;
    // 【自定义】卡片实际宽度（按文件名等内容自适应，封顶 220）与右侧文本区宽度
    int bubbleCardW = 220;
    int bubbleTextW = 0;
    QString bubbleSenderName;
    QString bubbleTime;
    QLabel* bubbleNameLabel = nullptr;
    SvgIconButton* bubbleActionButton = nullptr;
    SvgIconButton* bubbleCancelButton = nullptr;
    QLabel* bubbleTypeIconLabel = nullptr;
    QLabel* bubbleFileNameLabel = nullptr;
    QLabel* bubbleFileSizeLabel = nullptr;
    QLabel* bubbleTimeLabel = nullptr;
    double bubbleProgress = 0.0;
    class QProgressBar* bubbleProgressBar = nullptr; // 【自定义】图片气泡底部传输进度条

    // 【自定义】性能加固：图标与进度条状态缓存，避免每个数据包都重建 SVG 图标/文本
    QString lastBubbleBtnName;
    QString lastBubbleBarText;
    int lastBubblePct = -1;
    bool lastBubbleImageCard = false;
    /* 【诊断】上一次打点时的进度值，用于只在进度变化时输出，避免刷屏 */
    double lastDiagBubbleProgress = -1.0;
};
