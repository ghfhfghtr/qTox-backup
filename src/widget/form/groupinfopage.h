/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "src/core/conferenceid.h"
#include "src/core/toxpk.h"

#include <QMap>
#include <QPointer>
#include <QWidget>

class QFrame;
class QTimer;

class QLabel;
class QPushButton;
class QVBoxLayout;
class QLayout;
class QScrollArea;
class QLineEdit;
class QPlainTextEdit;
class Conference;
class Core;
class CoreFile;
class Settings;
class Style;
class ChatBackgroundSelector;
class Profile;
class FriendList;
class MaskablePixmapWidget;
class ContentLayout;
class DisappearingMessagePanel;

/* 群组信息整页：点击群头像后在右侧聊天区域铺满显示（不再弹窗），
 * 左上角返回按钮回到聊天窗口；参考 Signal 群组功能：
 * 群名/头像编辑、群简介广播、成员搜索、邀请成员、单群免打扰、退出/解散。 */
class GroupInfoPage : public QWidget
{
    Q_OBJECT
public:
    GroupInfoPage(Core& core_, Settings& settings_, Style& style_, Profile& profile_,
                  FriendList& friendList_, QWidget* parent = nullptr);
    ~GroupInfoPage() override;

    void setConference(Conference* conference_);
    Conference* getConference() const;
    ConferenceId getConferenceId() const;
    bool isShown() const;
    void show(ContentLayout* contentLayout);

signals:
    void backRequested();
    void leaveConferenceRequested();
    void privateChatRequested(const ToxPk& peer, const QString& name);

protected:
    bool eventFilter(QObject* obj, QEvent* event) override;

private slots:
    void onPeerListChanged();
    void onAdminListChanged();
    void onTitleChanged(const QString& author, const QString& title);
    void reloadTheme();

private:
    void buildUi();
    void refreshAll();
    void refreshPeerList();
    void applyPeerFilter(const QString& text);
    void refreshDescription();
    void refreshMuteState();
    void showPeerContextMenu(const ToxPk& peerPk, const QString& peerName);
    void showOperationFailed(const QString& reason);
    void editGroupPassword();
    void toggleTopicLock();
    void buildOwnerActions(QWidget* parent, QLayout* targetLayout);
    void refreshOwnerActions();
    void kickPeer(const ToxPk& peerPk);

    /* 群内私聊：取该成员的群内编号后交给 Group::startPrivateChat 统一处理 */
    void startGroupPrivateChat(const ToxPk& peerPk, const QString& peerName);
    void setAdminPeer(const ToxPk& peerPk, bool isAdmin);
    void saveConferenceAvatar(const QPixmap& pixmap);
    void leaveOrDismissGroup();
    void editGroupName();
    void editDescription();
    void toggleMute();
    void inviteMembers();
    void pruneInvitedFriends();

    void refreshCustomization(); /* 【自定义】按设置刷新聊天背景显示（选择或清除后调用） */

    QPointer<Conference> m_conference;
    QTimer* m_peerRefreshTimer = nullptr;
    void onMemberAvatarChanged(const ToxPk& owner);
    Core& m_core;
    ChatBackgroundSelector* m_backgroundSelector = nullptr;
    Settings& m_settings;
    Style& m_style;
    Profile& m_profile;
    FriendList& m_friendList;
    bool m_menuActive = false;

    QPushButton* m_backButton = nullptr;       /* ← 返回聊天 */
    MaskablePixmapWidget* m_avatarWidget = nullptr;
    QLabel* m_titleLabel = nullptr;            /* 群名称（点击改名） */
    QLabel* m_peersCountLabel = nullptr;       /* "成员 (N)" */
    QLineEdit* m_searchEdit = nullptr;         /* 成员搜索 */
    QPushButton* m_muteButton = nullptr;       /* 单群免打扰开关 */
    QLabel* m_descPlaceholder = nullptr;       /* 无简介占位 */
    QLabel* m_descLabel = nullptr;             /* 简介只读显示 */
    QPlainTextEdit* m_descEdit = nullptr;      /* 简介编辑（管理员） */
    QPushButton* m_descSaveBtn = nullptr;      /* 简介保存 */
    QPushButton* m_inviteBtn = nullptr;        /* 邀请成员（管理员） */
    DisappearingMessagePanel* m_selfDestructPanel = nullptr; /* 阅后即焚设置面板（内嵌，无弹窗） */
    QPushButton* m_leaveBtn = nullptr;         /* 退出/解散群组 */
    QWidget* m_peerListContainer = nullptr;
    QVBoxLayout* m_peerListLayout = nullptr;
    QScrollArea* m_peerScrollArea = nullptr;

    QPushButton* m_passwordBtn = nullptr;    // 【自定义】修改群密码
    QPushButton* m_topicLockBtn = nullptr;   // 【自定义】锁定/解锁群名

    struct PeerEntry {
        QWidget* row = nullptr;
        QLabel* roleBadge = nullptr;
        QPushButton* actionBtn = nullptr;
    };
    QMap<ToxPk, PeerEntry> m_peerEntries;
    QList<ToxPk> m_peerOrder;  /* 排序后的成员公钥顺序，供搜索过滤使用 */
};
