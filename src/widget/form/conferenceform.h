/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "genericchatform.h"
#include "src/core/group/grouptyping.h"
#include "src/model/typingstate.h"
#include "src/widget/tool/groupvoicecallpanel.h"
#include <QElapsedTimer>

#include "src/core/toxpk.h"

#include <QHash>
#include <QMap>
#include <QPixmap>
#include <QSet>

namespace Ui {
class MainWindow;
}
class Conference;
class QListWidget;
class TabCompleter;
class FlowLayout;
class QTimer;
class ConferenceId;
class IMessageDispatcher;
struct Message;
class Settings;
class DocumentCache;
class SmileyPack;
class Style;
class IMessageBoxManager;
class FriendList;
class ConferenceList;
class ConferenceMessageDispatcher;
class Profile;
class QCompleter;
class QStringListModel;

class ConferenceForm : public GenericChatForm
{
    Q_OBJECT
public:
    ConferenceForm(Core& core_, Conference* chatConference, IChatLog& chatLog_,
                   IMessageDispatcher& messageDispatcher_, Settings& settings_,
                   DocumentCache& documentCache, SmileyPack& smileyPack, Style& style,
                   IMessageBoxManager& messageBoxManager, FriendList& friendList,
                   ConferenceList& conferenceList, Profile& profile);
    ~ConferenceForm() override;

    // 【自定义】自己掉线后重连回群：重新触发离线消息补发（由 Widget 调用）
    void onConferenceRejoined(const ConferenceId& conferenceId);
    void startPrivateChat(const ToxPk& peer, const QString& name);

signals:
    void groupInfoRequested(Conference* conference);
    void groupVoiceCallInvitationReceived(Conference* conference);
    void groupVoiceCallInvitationFinished();

private slots:
    void onScreenshotClicked() override;
    void onAttachFilesClicked() override;
    void onAttachFolderClicked() override;
    void onFilesPasted(const QStringList& filePaths) override;
    void onActionButtonClicked() override;
    void onSendTriggered() override;
    void onUserJoined(const ToxPk& user, const QString& name);
    void onUserLeft(const ToxPk& user, const QString& name);
    void onPeerNameChanged(const ToxPk& peer, const QString& oldName, const QString& newName);
    void onTitleChanged(const QString& author, const QString& title);
        void applyAdminChange(const ToxPk& peerPk, bool isAdmin);  // 【自定义】设为/取消管理员（走协议层）
    void sendGroupPrivateMessageTo(const ToxPk& peerPk, uint32_t peerNumber,
                                  const QString& peerName);  // 【自定义】群内私聊发送
    void onGroupPrivateMessageReceived(uint32_t conferenceId, uint32_t peerNumber,
                                      const QString& content, bool isAction);  // 【自定义】群内私聊接收
    void onVoicePressed();
    void previewImage(const QPixmap& pixmap);
    void cancelImagePreview();
    void sendImageFromPreview();
    void doScreenshot();
    /* === 离线消息恢复 === */
    void onHistoryQuery(uint32_t conferenceId, uint32_t peerId, uint64_t lastTimestamp,
                        bool usePrivateReply = false);
    void onHistoryMessage(uint32_t conferenceId, uint32_t peerId,
                          const ToxPk& senderPk, uint64_t timestamp,
                          const QString& content, bool isAction);
    void onHistoryEnd(uint32_t conferenceId, uint32_t peerId, uint32_t totalCount);
    void doSendHistoryReply(uint32_t conferenceId, uint32_t peerId, uint64_t lastTimestamp,
                            bool usePrivateReply);  // 延迟回传缺口消息
    /* === @提及：输入 @ 弹出成员选择列表 === */
    void updateAtMentionPopup();
    void scheduleAtMentionPopupUpdate();   // 【性能优化】节流：合并同级 inner 多次触发，只真正计算一次
    void onAtMentionActivated(const QString& name);
    bool isAtPopupVisible() const;

protected:
    void keyPressEvent(QKeyEvent* ev) final;
    void keyReleaseEvent(QKeyEvent* ev) final;
    // drag & drop
    void dragEnterEvent(QDragEnterEvent* ev) final;
    void dragMoveEvent(QDragMoveEvent* ev) final;
    void dropEvent(QDropEvent* ev) final;
    void showEvent(QShowEvent* event) final;
    void hideEvent(QHideEvent* event) final;

private:
    void retranslateUi();
    void noteGroupTyping();
    void stopGroupTyping();
    void tickGroupTyping();
    void refreshGroupTyping();
    void clearGroupTyping();
    void updateConferenceAvatar(); /* 【自定义修改】刷新群组头像（自定义或默认） */
    void updateUserCount(int numPeers);
    void updateUserNames();
    /* === 离线消息恢复 === */
    void triggerHistoryQuery();  // 上线/重连时发起历史查询
    void scheduleHistoryQuery(int attempt = 0);  // 发送历史查询；未收到回复则定时重传
    void destroyReadOnceMessages(); /* 【自定义】单次查看：销毁会话内已读即焚消息 */
    void showGroupVoiceCallPanel(bool outgoing);
    QVector<GroupVoiceCallPanel::Participant> groupVoiceCallParticipants(bool outgoing) const;
    void finishGroupVoiceCall(bool notifyMembers);

private:
    TypingState groupTyping{Group::TypingPackets::ExpireMs};
    QElapsedTimer groupTypingClock;
    QTimer* groupTypingTimer = nullptr;
    bool localGroupTyping = false;
    qint64 lastTypingEdit = -1;
    qint64 lastTypingSent = -Group::TypingPackets::RefreshMs;
    quint32 groupVoiceCallId = 0;
    bool groupVoiceCallOwner = false;
    ToxPk groupVoiceCallInitiator;
    GroupVoiceCallPanel* groupVoiceCallPanel = nullptr;
    Core& core;
    Conference* conference;
    QLabel* nusersLabel;
    TabCompleter* tabber;
    QObject* atPopupEventFilter = nullptr; // 群窗口析构前主动撤销全局监听
    QListWidget* atPopup = nullptr;          // @提及：成员选择弹窗
    QTimer* atPopupDebounceTimer = nullptr;  // 【性能优化】@弹窗节流定时器（0ms，仅合并同批触发）
    QHash<QPair<QString, ToxPk>, QPixmap> atPopupAvatarCache; // 【性能优化】成员头像缓存，成员变动时清空
    Settings& settings;
    Style& style;
    FriendList& friendList;
    Profile& profile;
    QMap<ChatLogIdx, QTimer*> disappearingTimers;  // 阅后即焚：消息索引 → 定时器映射
    QSet<ChatLogIdx> processedDisappearingMsgs;    // 阅后即焚：已处理的消息索引，避免重复启动定时器

    bool historyRecoveryInProgress = false;  // 正在恢复历史消息
    uint32_t historyMessageCount = 0;        // 已恢复的历史消息计数
    // 【自定义修复】历史消息持久去重键：senderPk+timestamp+content，跨次重连常驻，每次掉线重连只渲染一次
    QSet<QPair<QPair<ToxPk, uint64_t>, QString>> historyDedup;
    QSet<QPair<QPair<ToxPk, uint64_t>, QString>> historyDedupOld; // 容量保护：前一代归档
    uint64_t historyQueryTimestamp = 0;      // 当前历史查询起点（重传用）
    uint64_t lastLiveMessageTimestampSec = 0; // 最近已显示/入群时间（未开本地历史库时防重拉 2 小时旧消息）
    int historyQueryRetryCount = 0;          // 历史查询已重传次数
    QHash<QPair<QPair<uint32_t, uint32_t>, uint64_t>, qint64> historyReplySentMs;  // (会议,peer,时间戳)->最近回传时刻
    qint64 historyGotDataAtMs = 0;           // 最近一次成功补回历史消息的时刻（用于抑制抖动期重复触发）
    // 【自定义修复】掉线重连触发历史恢复时，记录"我最后显示的那条消息"（senderPk+timestamp+content）。
    // 广播回传 historyQuery 时，各在线 peer 会把 cutoff(=最后一条时间戳) 那条一并回传，
    // 导致"重发上一条消息"扰民。命中本黑名单的消息在恢复补发时直接跳过、不再重放显示。
    bool historyLastSeenValid = false;
    ToxPk historyLastSeenSender;
    uint64_t historyLastSeenTimestamp = 0;
    QString historyLastSeenContent;
    ConferenceMessageDispatcher& confMsgDispatcher; // 用于插入历史消息
};
