/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "src/widget/qrwidget.h"

#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

class ContentLayout;
class CroppingLabel;
class IProfileInfo;
class MaskablePixmapWidget;
class Settings;
class Style;
class IMessageBoxManager;
class ToggleSwitch;

namespace Ui {
class IdentitySettings;
}
class ToxId;
class ClickableTE : public QLabel
{
    Q_OBJECT
public:
signals:
    void clicked();

protected:
    void mouseReleaseEvent(QMouseEvent* event) final
    {
        std::ignore = event;
        emit clicked();
    }
};

class ProfileForm : public QWidget
{
    Q_OBJECT
public:
    ProfileForm(IProfileInfo* profileInfo_, Settings& settings, Style& style,
                IMessageBoxManager& messageBoxManager, QWidget* parent = nullptr);
    ~ProfileForm() override;
    void show(ContentLayout* contentLayout);
    bool isShown() const;

public slots:
    void onSelfAvatarLoaded(const QPixmap& pic);
    void onLogoutClicked();
    void onExitAppClicked();
    void onSelfDestructClicked(); // 阅后自焚：清除聊天记录和缓存

private slots:
    void setPasswordButtonsText();
    void setToxId(const ToxId& id);
    void copyIdClicked();
    void onUserNameEdited();
    void onStatusMessageEdited();
    void onExportClicked();
    void onCopyQrClicked();
    void onSaveQrClicked();
    void onDeletePassClicked();
    void onChangePassClicked();
    void onCreateRecoveryCodeClicked();
    void onAvatarClicked();
    void showProfilePictureContextMenu(const QPoint& point);

    // 【自定义】数据自动备份（自"隐私"页迁移到"我的档案 → 档案管理"卡片）
    void onAutoBackupToggled(bool enabled);
    void onBackupNowClicked();
    void onChooseBackupDirClicked();
    void onOpenBackupDirClicked();

private:
    void retranslateUi();
    void prFileLabelUpdate();
    void reloadTheme();
    void updateResponsiveLayout();
    bool eventFilter(QObject* object, QEvent* event) override;
    void refreshProfiles();
    void updateBackupPathButton();
    static QString getSupportedImageFilter();

private:
    Ui::IdentitySettings* bodyUI;
    MaskablePixmapWidget* profilePicture;
    QTimer timer;
    bool hasCheck = false;
    QRWidget* qr;
    ClickableTE* toxId;
    IProfileInfo* profileInfo;
    Settings& settings;
    Style& style;
    IMessageBoxManager& messageBoxManager;

    // 新布局控件
    QPushButton* exportButton = nullptr;

    QPushButton* selfDestructButton = nullptr;
    QPushButton* changePassButton = nullptr;
    QPushButton* recoveryCodeButton = nullptr;
    QPushButton* logoutProfileButton = nullptr;
    QPushButton* exitAppButton = nullptr;

    QLabel* qrThumbnail = nullptr;
    QLabel* accountSectionLabel = nullptr;
    QLabel* toxIdSectionLabel = nullptr;
    QLabel* profileSectionLabel = nullptr;

    // 【自定义】数据自动备份控件（档案管理卡片内）
    ToggleSwitch* autoBackupToggle = nullptr;
    QPushButton* backupPathButton = nullptr;
    QPushButton* backupNowButton = nullptr;

};
