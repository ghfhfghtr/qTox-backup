/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "src/core/toxpk.h"

#include <QWidget>

class QLabel;
class QPushButton;
class QComboBox;
class QScrollArea;
class QLineEdit;
class QFrame;
class Friend;
class Core;
class Settings;
class Style;
class ChatBackgroundSelector;
class Profile;
class MaskablePixmapWidget;
class ContentLayout;
class DisappearingMessagePanel;
class ToggleSwitch;

/* 单用户（好友）信息整页：点击聊天窗口头像后在右侧聊天区域铺满显示（不再弹窗），
 * 左上角返回按钮回到聊天窗口；参考 Signal 单用户功能：
 * 头像/名称、单好友免打扰、自动接受文件/通话、自动加入会议、
 * 清空聊天记录、删除好友。 */
class FriendInfoPage : public QWidget
{
    Q_OBJECT
public:
    FriendInfoPage(Core& core_, Settings& settings_, Style& style_, Profile& profile_,
                   QWidget* parent = nullptr);
    ~FriendInfoPage() override;

    void setFriend(Friend* friend_);
    Friend* getFriend() const { return m_friend; }
    ToxPk getFriendId() const;
    bool isShown() const;
    void show(ContentLayout* contentLayout);

signals:
    void backRequested();
    void removeFriendRequested();
    void historyCleared();

protected:
    bool eventFilter(QObject* obj, QEvent* event) override;

private slots:
    void reloadTheme();

private:
    void buildUi();
    void refreshAll();
    void refreshFriendInfo();
    void refreshMuteState();
    void refreshAutoAccept();
    void editAlias();
    void toggleMute();
    void onAutoAcceptCallChanged(int index);
    void onAutoConferenceInviteChanged(bool checked);
    void onRemoteControlTrustedChanged(bool checked);
    void onSharedCabinetAllowedChanged(bool checked);
    void selectSaveDir();
    void clearHistory();
    void confirmRemoveFriend();
    void refreshCustomization();
    void toggleChatLock(bool enabled);
    void changeChatLockPassword();
    void refreshChatLock();


    Friend* m_friend = nullptr;
    ChatBackgroundSelector* m_backgroundSelector = nullptr;
    Settings& m_settings;
    Style& m_style;
    Profile& m_profile;


    QPushButton* m_backButton = nullptr;      /* ← 返回聊天窗口 */
    MaskablePixmapWidget* m_avatarWidget = nullptr;
    QLabel* m_titleLabel = nullptr;           /* 好友名称（点击改名） */
    QPushButton* m_muteButton = nullptr;      /* 单好友免打扰开关 */
    QPushButton* m_autoAcceptFileBtn = nullptr;   /* 自动接受文件开关 */
    QLabel* m_autoAcceptDirLabel = nullptr;   /* 当前自动保存目录 */
    QComboBox* m_autoAcceptCallBox = nullptr;     /* 自动接受通话 */
    ToggleSwitch* m_autoConferenceInviteBtn = nullptr; /* 自动加入会议开关 */
    ToggleSwitch* m_remoteControlTrustBtn = nullptr;   /* 允许远程控制免确认开关 */
    ToggleSwitch* m_sharedCabinetAllowBtn = nullptr;   /* 允许访问共享文件柜开关 */
    QPushButton* m_chatLockBtn = nullptr;         /* 聊天锁开关（【自定义】） */
    QLabel* m_chatLockStatusLabel = nullptr;      /* 聊天锁状态 */
    QPushButton* m_chatLockChangeBtn = nullptr;   /* 修改聊天锁密码 */
    DisappearingMessagePanel* m_selfDestructPanel = nullptr; /* 阅后即焚设置面板（内嵌，无弹窗） */
    QPushButton* m_clearHistoryBtn = nullptr; /* 清空聊天记录 */
    QPushButton* m_removeFriendBtn = nullptr; /* 删除好友 */
};
