/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QPointer>
#include <QHBoxLayout>
#include <QPushButton>
#include <QStyleFactory>

#include <array>
#include <functional>
#include <memory>

class QComboBox;
class Camera;
class Core;
class GenericForm;
class GeneralForm;
class IAudioControl;
class PrivacyForm;
class AVForm;
class QLabel;
class QTabWidget;
class ContentLayout;
class UpdateCheck;
class Widget;
class SmileyPack;
class CameraSource;
class Settings;
class Style;
class IMessageBoxManager;
class Profile;

class SettingsWidget : public QWidget
{
    Q_OBJECT
public:
    SettingsWidget(UpdateCheck& updateCheck, IAudioControl& audio, Core* core, SmileyPack& smileyPack,
                   CameraSource& cameraSource, Settings& settings, Style& style,
                   IMessageBoxManager& messageBoxManager, Profile& profile, Widget* parent = nullptr);
    ~SettingsWidget() override;

    bool isShown() const;
    void show(ContentLayout* contentLayout);
    void setBodyHeadStyle(QString style);

    void showAbout();

    /**
     * @brief 转发到关于页：若确有可用更新则立即开始下载
     * @return true 已触发下载；false 无待下载更新
     */
    bool startPendingUpdateDownload();
    void showAdvanced();

signals:
    // 用户点下载更新后发出，通知主界面解除齿轮爆红
    void updateDownloadStarted();
    // 下载完成后发出，通知主界面齿轮恢复爆红（"已下载待重启安装"）
    void updateDownloadFinished();

public slots:
    void onUpdateAvailable();

    void updateRelayStatus(int type);

private:
    void ensurePage(int index);
    void retranslateUi();
    void reloadTheme();

private:
    std::unique_ptr<QVBoxLayout> bodyLayout;
    std::unique_ptr<QTabWidget> settingsWidgets;
    std::array<std::unique_ptr<GenericForm>, 6> cfgForms;
    std::array<std::function<std::unique_ptr<GenericForm>()>, 6> pageFactories;
#ifdef Q_OS_ANDROID
    QPointer<QComboBox> mobileCategory;
#endif
    int relayStatus = 0;
    Style& style;
    Settings& settings;
    class AdvancedForm* advancedForm = nullptr;
};
