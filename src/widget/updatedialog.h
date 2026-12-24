/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QDialog>
#include <QLabel>
#include <QPushButton>
#include <QTimer>

class Style;

/**
 * @brief 更新提醒弹窗 - 检测到新版本时居中显示
 *
 * 弹窗功能：
 * 1. 显示当前版本和最新版本
 * 2. 用户点击"下载更新"后关闭弹窗，跳转到关于页自动下载
 * 3. 支持"稍后提醒"和"跳过"选项
 */
class UpdateDialog : public QDialog
{
    Q_OBJECT

public:
    explicit UpdateDialog(Style& style, QWidget* parent = nullptr);
    ~UpdateDialog() override;

    /// 显示更新弹窗
    void showUpdateDialog(const QString& currentVersion, const QString& latestVersion);

    /// 重新加载主题样式
    void reloadTheme();

signals:
    /// 用户点击"下载更新" - 关闭弹窗并跳转到关于页
    void downloadUpdateRequested();

    /// 用户点击"稍后提醒" - 关闭弹窗，2小时后再提醒
    void remindLaterRequested();

    /// 用户点击"跳过"或关闭 - 本次启动不再提醒
    void skipRequested();

private slots:
    void onDownloadClicked();
    void onRemindLaterClicked();
    void onSkipClicked();

private:
    void setupUi();
    void applyStyle();

    Style& style;
    QLabel* titleLabel = nullptr;
    QLabel* currentVersionLabel = nullptr;
    QLabel* latestVersionLabel = nullptr;
    QPushButton* downloadButton = nullptr;
    QPushButton* remindLaterButton = nullptr;
    QPushButton* skipButton = nullptr;

    QString currentVersion_;
    QString latestVersion_;
};
