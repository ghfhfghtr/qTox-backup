/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "genericchatform.h"

#include "src/model/ichatlog.h"
#include "src/model/imessagedispatcher.h"
#include "src/model/status.h"
#include "src/persistence/history.h"
#include "src/video/netcamview.h"
#include "src/video/videowindow.h"

#include <QElapsedTimer>
#include <QLabel>
#include <QMetaObject>
#include <QSet>
#include <QTimer>

class CallConfirmWidget;
class ContentDialogManager;
class Core;
class DocumentCache;
class FileTransferInstance;
class Friend;
class FriendList;
class ConferenceList;
class History;
class IMessageBoxManager;
class OfflineMsgEngine;
class Profile;
class QHideEvent;
class QMoveEvent;
class QPixmap;
class QLineEdit;
class QPushButton;
class QResizeEvent;
class Settings;
class SmileyPack;
class Style;

class ChatForm : public GenericChatForm
{
    Q_OBJECT
public:
    ChatForm(Profile& profile, Friend* chatFriend, IChatLog& chatLog_,
             IMessageDispatcher& messageDispatcher_, DocumentCache& documentCache,
             SmileyPack& smileyPack, CameraSource& cameraSource, Settings& settings, Style& style,
             IMessageBoxManager& messageBoxManager, ContentDialogManager& contentDialogManager,
             FriendList& friendList, ConferenceList& conferenceList, QWidget* parent = nullptr);
    ~ChatForm() override;
    void setStatusMessage(const QString& newMessage);

    void setFriendTyping(bool isTyping_);

    void show(ContentLayout* contentLayout_) final;

    static const QString ACTION_PREFIX;

signals:

    void incomingNotification(uint32_t friendId);
    void outgoingNotification();
    void stopNotification();
    void startCallNotification(uint32_t friendId);
    void endCallNotification(uint32_t friendId);
    void rejectCall(uint32_t friendId);
    void acceptCall(uint32_t friendId);
    void updateFriendActivity(Friend& frnd);
    void friendInfoRequested(Friend* friendInfo);  // 头像点击：请求打开好友信息整页

public slots:
    void onAvInvite(uint32_t friendId, bool video);
    void onAvStart(uint32_t friendId, bool video);
    void onAvEnd(uint32_t friendId, bool error);
    void onAvatarChanged(const ToxPk& friendPk, const QPixmap& pic);
    void onFileNameChanged(const ToxPk& friendPk);
    void onSplitterMoved(int pos, int index);
    void reloadTheme() final;

private slots:
    void updateFriendActivityForFile(const ToxFile& file);
    void onAttachFilesClicked() override;
    void onAttachFolderClicked() override;
    void onScreenshotClicked() override;
    void onActionButtonClicked() override;
    void onVoicePressed() override;
    void onSendTriggered() override;

    void onTextEditChanged();
    void onCallTriggered();
    void onVideoCallTriggered();
    void onAnswerCallTriggered(bool video);
    void onRejectCallTriggered();
    void onMicMuteToggle();
    void onVolMuteToggle();

    void onFriendStatusChanged(const ToxPk& friendPk, Status::Status status);
    void onFriendNameChanged(const QString& name);
    void onStatusMessage(const QString& message);
    void onUpdateTime();
    void previewImage(const QPixmap& pixmap);
    void cancelImagePreview();
    void sendImageFromPreview();
    void doScreenshot();
    void onCopyStatusMessage();

    void callUpdateFriendActivity();

private:
    void updateMuteMicButton();
    void updateMuteVolButton();
    void retranslateUi();
    void showOutgoingCall(bool video);
    void startCounter();
    void stopCounter(bool error = false);
    void updateCallButtons();
    void updateButtonOnlineStatus(bool online);
    void showNetcam(bool video);
    void hideNetcam();
    void onDetachRequested();
    void onMergeBackRequested();
    void sendReadReceipts(); /* 【自定义】打开会话时向好友发送已读回执 */
    void handleDisappearingMessage(ChatLogIdx idx); /* 【自定义】阅后即焚：按当前开关调度销毁 */
    void buildLockOverlay(); /* 【自定义】构建聊天锁解锁覆盖层 */
    void applyChatLock();    /* 【自定义】按聊天锁状态显示/隐藏解锁覆盖层 */

protected:
    std::unique_ptr<NetCamView> createNetcam(bool video);
    void dragEnterEvent(QDragEnterEvent* ev) final;
    void dragMoveEvent(QDragMoveEvent* ev) final;
    void dropEvent(QDropEvent* ev) final;
    void hideEvent(QHideEvent* event) final;
    void showEvent(QShowEvent* event) final;
    void resizeEvent(QResizeEvent* event) final;
    bool validateEditContentLength(const QString& newContent) override;

private:
    Core& core;
    Friend* f;
    QSet<QString> sentReadReceiptIds; /* 【自定义】已发送过已读回执的消息ID集合 */
    ChatLogIdx lastScanEndIdx = ChatLogIdx(0); /* 【自定义优化】上次 sendReadReceipts 扫描到的结束位置 */
    CroppingLabel* statusMessageLabel;
    QMenu statusMessageMenu;
    QLabel* callDuration;
    QTimer* callDurationTimer;
    QTimer typingTimer;
    QElapsedTimer timeElapsed;
    QAction* copyStatusAction;
    bool isTyping;
    bool lastCallIsVideo;
    std::unique_ptr<NetCamView> netcam;
    std::unique_ptr<VideoWindow> videoWindow;
    CameraSource& cameraSource;
    Settings& settings;
    Style& style;
    ContentDialogManager& contentDialogManager;
    Profile& profile;
    QMap<ChatLogIdx, QTimer*> disappearingTimers;  // 阅后即焚：消息索引 → 定时器映射
    QSet<ChatLogIdx> processedDisappearingMsgs;    // 阅后即焚：已处理的消息索引，避免重复启动定时器
    QString m_queuedVoiceFile;                     // 离线待发送的录音文件路径
    QWidget* lockOverlay = nullptr;                /* 聊天锁解锁覆盖层（【自定义】） */
    QLineEdit* lockPasswordEdit = nullptr;         /* 聊天锁密码输入框 */
    QPushButton* lockUnlockBtn = nullptr;          /* 聊天锁解锁按钮 */
    QLabel* lockHintLabel = nullptr;               /* 聊天锁提示文本 */
    bool chatUnlocked = false;                     /* 本次会话内是否已解锁 */
};
