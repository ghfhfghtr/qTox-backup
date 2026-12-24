/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QDialog>
#include <QTimer>
class QLabel;
class QProgressBar;
class QPushButton;
class QCloseEvent;

// 独立更新进程使用，不创建账号、核心或主聊天窗口。
class InstallProgressDialog final : public QDialog
{
public:
    explicit InstallProgressDialog(const QString& statusFile, QWidget* parent = nullptr);
    void setStage(const QString& stage, const QString& detail = {});
protected:
    void closeEvent(QCloseEvent* event) override;
private:
    void readStatus();
    QString path;
    QString currentStage;
    QLabel* stageLabel;
    QLabel* detailLabel;
    QProgressBar* progress;
    QPushButton* closeButton;
    QTimer timer;
    bool terminal = false;
};

// 只有新版登录/主窗口真正显示后才确认启动，供独立助手结束安装提示。
void watchUpdateStartupReady(const QString& readyFile);
