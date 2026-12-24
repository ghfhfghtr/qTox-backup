/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#include "updatedialog.h"

#include "src/widget/style.h"

#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QFrame>
#include <QGraphicsDropShadowEffect>

UpdateDialog::UpdateDialog(Style& style_, QWidget* parent)
    : QDialog(parent)
    , style(style_)
{
    setupUi();
    applyStyle();
    connect(&style, &Style::themeReload, this, &UpdateDialog::reloadTheme);
}

UpdateDialog::~UpdateDialog() = default;

void UpdateDialog::setupUi()
{
    // 无边框 + 窗口居中
    setWindowFlags(Qt::FramelessWindowHint | Qt::Dialog);
    setAttribute(Qt::WA_TranslucentBackground);

    // 主容器
    QFrame* mainContainer = new QFrame(this);
    mainContainer->setObjectName("updateDialogContainer");

    // 布局
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(0, 0, 0, 0);
    mainLayout->addWidget(mainContainer);

    QVBoxLayout* containerLayout = new QVBoxLayout(mainContainer);
    containerLayout->setContentsMargins(16, 12, 16, 12);
    containerLayout->setSpacing(10);

    // 标题栏
    QHBoxLayout* titleLayout = new QHBoxLayout();
    titleLayout->setContentsMargins(0, 0, 0, 0);

    titleLabel = new QLabel(tr("发现新版本"), mainContainer);
    titleLabel->setObjectName("updateDialogTitle");

    QPushButton* closeButton = new QPushButton("×", mainContainer);
    closeButton->setObjectName("updateDialogCloseBtn");
    closeButton->setFixedSize(20, 20);
    connect(closeButton, &QPushButton::clicked, this, &UpdateDialog::onSkipClicked);

    titleLayout->addWidget(titleLabel);
    titleLayout->addStretch();
    titleLayout->addWidget(closeButton);

    containerLayout->addLayout(titleLayout);

    // 分隔线
    QFrame* separator = new QFrame(mainContainer);
    separator->setFrameShape(QFrame::HLine);
    separator->setObjectName("updateDialogSeparator");
    containerLayout->addWidget(separator);

    // 版本信息
    QHBoxLayout* currentVersionLayout = new QHBoxLayout();
    QLabel* currentLabel = new QLabel(tr("当前版本"), mainContainer);
    currentLabel->setObjectName("updateDialogVersionLabel");
    currentVersionLabel = new QLabel(mainContainer);
    currentVersionLabel->setObjectName("updateDialogVersionValue");
    currentVersionLayout->addWidget(currentLabel);
    currentVersionLayout->addStretch();
    currentVersionLayout->addWidget(currentVersionLabel);

    containerLayout->addLayout(currentVersionLayout);

    QHBoxLayout* latestVersionLayout = new QHBoxLayout();
    QLabel* latestLabel = new QLabel(tr("最新版本"), mainContainer);
    latestLabel->setObjectName("updateDialogVersionLabel");
    latestVersionLabel = new QLabel(mainContainer);
    latestVersionLabel->setObjectName("updateDialogLatestVersion");
    latestVersionLayout->addWidget(latestLabel);
    latestVersionLayout->addStretch();
    latestVersionLayout->addWidget(latestVersionLabel);

    containerLayout->addLayout(latestVersionLayout);

    // 下载按钮
    downloadButton = new QPushButton(tr("下载更新"), mainContainer);
    downloadButton->setObjectName("updateDialogDownloadBtn");
    connect(downloadButton, &QPushButton::clicked, this, &UpdateDialog::onDownloadClicked);
    containerLayout->addWidget(downloadButton);

    // 底部按钮
    QHBoxLayout* bottomLayout = new QHBoxLayout();
    bottomLayout->setContentsMargins(0, 0, 0, 0);

    remindLaterButton = new QPushButton(tr("稍后提醒"), mainContainer);
    remindLaterButton->setObjectName("updateDialogRemindLaterBtn");
    connect(remindLaterButton, &QPushButton::clicked, this, &UpdateDialog::onRemindLaterClicked);

    skipButton = new QPushButton(tr("跳过"), mainContainer);
    skipButton->setObjectName("updateDialogSkipBtn");
    connect(skipButton, &QPushButton::clicked, this, &UpdateDialog::onSkipClicked);

    bottomLayout->addStretch();
    bottomLayout->addWidget(remindLaterButton);
    bottomLayout->addWidget(skipButton);

    containerLayout->addLayout(bottomLayout);

    // 阴影效果
    QGraphicsDropShadowEffect* shadow = new QGraphicsDropShadowEffect(this);
    shadow->setBlurRadius(20);
    shadow->setOffset(0, 4);
    shadow->setColor(QColor(0, 0, 0, 80));
    mainContainer->setGraphicsEffect(shadow);
}

void UpdateDialog::applyStyle()
{
    // 使用 Style 主题色与全局缩放因子，确保所有浅色/深色主题及全局放大比例下均一致。
    const QColor bg = style.getColor(Style::ColorPalette::GroundBase);
    const QColor txt = Style::readableTextColor(bg, style.getColor(Style::ColorPalette::MainText));
    const QColor border = Style::themedBorder(bg);
    const QColor muted = Style::isLightColor(bg) ? txt.lighter(160) : txt.darker(140);
    const QColor hl = style.accentOrOriginal(Style::ColorPalette::Action);
    const QColor hlText = Style::readableTextColor(hl);
    const QColor hlHover = Style::isLightColor(hl) ? hl.darker(110) : hl.lighter(112);

    const qreal scale = Style::uiScaleFactor();
    QString styleSheet = Style::scaleStyleSheet(QStringLiteral(R"(
        #updateDialogContainer {
            background-color: %1;
            border: 1px solid %5;
            border-radius: 10px;
        }
        #updateDialogTitle {
            font-size: 13px;
            font-weight: bold;
            color: %2;
        }
        #updateDialogSeparator {
            color: %5;
        }
        #updateDialogVersionLabel {
            color: %7;
            font-size: 11px;
        }
        #updateDialogVersionValue {
            color: %2;
            font-size: 12px;
        }
        #updateDialogLatestVersion {
            color: %3;
            font-size: 12px;
            font-weight: bold;
        }
        #updateDialogDownloadBtn {
            background-color: %3;
            color: %4;
            border: none;
            border-radius: 6px;
            padding: 8px 16px;
            font-size: 13px;
            font-weight: bold;
        }
        #updateDialogDownloadBtn:hover {
            background-color: %6;
        }
        #updateDialogRemindLaterBtn, #updateDialogSkipBtn {
            background: transparent;
            border: none;
            color: %7;
            font-size: 11px;
            padding: 4px 8px;
        }
        #updateDialogRemindLaterBtn:hover, #updateDialogSkipBtn:hover {
            color: %2;
        }
    )").arg(bg.name(), txt.name(), hl.name(),
            hlText.name(), border.name(), hlHover.name(), muted.name()), scale);

    setStyleSheet(styleSheet);
    Style::scaleUiTree(this);
    setFixedSize(qRound(320 * scale), qRound(215 * scale));
}

void UpdateDialog::showUpdateDialog(const QString& currentVersion, const QString& latestVersion)
{
    currentVersion_ = currentVersion;
    latestVersion_ = latestVersion;

    currentVersionLabel->setText(currentVersion);
    latestVersionLabel->setText(latestVersion);
    applyStyle();

    // 居中显示
    if (parentWidget()) {
        const QPoint parentCenter = parentWidget()->mapToGlobal(parentWidget()->rect().center());
        move(parentCenter - rect().center());
    }

    show();
    raise();
    activateWindow();
}

void UpdateDialog::reloadTheme()
{
    applyStyle();
}

void UpdateDialog::onDownloadClicked()
{
    emit downloadUpdateRequested();
    accept();
}

void UpdateDialog::onRemindLaterClicked()
{
    emit remindLaterRequested();
    accept();
}

void UpdateDialog::onSkipClicked()
{
    emit skipRequested();
    accept();
}
