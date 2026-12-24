#ifdef __ANDROID__
#include "src/widget/mobile/mobilepermissions.h"
#endif
#include "src/persistence/messageeditmanager.h"
/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "conferenceform.h"
#include "src/widget/tool/chattextedit.h"
#include "src/persistence/errorlogpath.h"
#include "src/widget/menu/contextmenu.h"
#include "src/core/group/groupmoderation.h"
#include "src/core/group/groupprivatemessage.h"
#include "src/core/group/groupprivatechat.h"
#include "src/core/group/groupsynctransport.h"

#include "tabcompleter.h"

#include "src/chatlog/chatwidget.h"
#include "src/widget/maskablepixmapwidget.h"
#include "src/widget/tool/identicon.h"
#include "src/widget/tool/groupvoicecallpanel.h"
#include "src/chatlog/content/text.h"
#include "src/core/core.h"
#include "src/core/group/groupmoderation.h"
#include "src/core/coreav.h"
#include "src/core/corefile.h"
#include "src/friendlist.h"
#include "src/model/conference.h"
#include "src/model/chathistory.h"
#include "src/model/conferencemessagedispatcher.h"
#include "src/model/message.h"
#include "src/model/friend.h"
#include "src/persistence/groupinfomanager.h"
#include "src/persistence/profile.h"
#include "src/persistence/history.h"
#include "src/persistence/settings.h"
#include "src/widget/chatformheader.h"
#include "src/widget/conferencewidget.h"
#include "src/widget/flowlayout.h"
#include "src/widget/form/chatform.h"
#include "src/widget/style.h"
#include "src/widget/tool/abstractscreenshotgrabber.h"
#include "src/widget/tool/attachmenubutton.h"
#include "src/widget/tool/identicon.h"
#include "src/widget/tool/screenshotgrabber.h"
#include "src/widget/translator.h"
#include "src/widget/widget.h"
#include "src/platform/screenshot.h"

#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QDragEnterEvent>
#include <QFile>
#include <QFileDialog>
#ifdef Q_OS_ANDROID
#include "src/widget/mobile/mobileattachmentpicker.h"
#endif
#include <QFileInfo>
#include <QInputDialog>

#include <limits>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QMimeData>
#include <QTextCursor>
#include <QUrl>
#include <QMessageBox>
#include <QPushButton>
#include <QPointer>
#include <QRegularExpression>
#include <QRandomGenerator>
#include <QTimer>
#include <QToolButton>
#include <QToolButton>

namespace {
const auto LABEL_PEER_TYPE_OUR = QVariant(QStringLiteral("our"));
/// 群内其他成员。样式表 chatHead.qss 按 peerType 属性区分自己/对方的配色
const auto LABEL_PEER_TYPE_OTHER = QVariant(QStringLiteral("other"));
const auto LABEL_PEER_TYPE_MUTED = QVariant(QStringLiteral("muted"));
const auto LABEL_PEER_PLAYING_AUDIO = QVariant(QStringLiteral("true"));
const auto LABEL_PEER_NOT_PLAYING_AUDIO = QVariant(QStringLiteral("false"));
const auto PEER_LABEL_STYLE_SHEET_PATH = QStringLiteral("chatArea/chatHead.qss");

/// 群成员列表里单个头像标签的边长
const int MEMBER_AVATAR_SIZE = 32;

/**
 * @brief Edit name for correct representation if it is needed
 * @param name Editing string
 * @return Source name if it does not contain any newline character, otherwise it chops characters
 * starting with first newline character and appends "..."
 */
QString editName(const QString& name)
{
    const int pos = name.indexOf(QRegularExpression(QStringLiteral("[\n\r]")));
    if (pos == -1) {
        return name;
    }

    QString result = name;
    const int len = result.length();
    result.chop(len - pos);
    result.append(QStringLiteral("…")); // \u2026 Unicode symbol, not just three separate dots
    return result;
}

/**
 * @brief 从光标位置向前定位有效的 "@" 前缀起始位置
 * @return "@" 的索引，若光标前没有有效的 "@名字" 前缀则返回 -1
 */
int findAtPrefixStart(const QString& text, int pos)
{
    int i = pos - 1;
    while (i >= 0) {
        const QChar ch = text[i];
        if (ch == '@') {
            if (i == 0 || !(text[i - 1].isLetterOrNumber() || text[i - 1] == '_')) {
                return i;
            }
            return -1;
        }
        if (!(ch.isLetterOrNumber() || ch == '_')) {
            return -1;
        }
        --i;
    }
    return -1;
}

class AtPopupFilter : public QObject {
public:
    AtPopupFilter(QListWidget* popup, ChatTextEdit* editor, std::function<void(const QString&)> onActivate,
                  std::function<void()> onHide, QObject* parent)
        : QObject(parent), mPopup(popup), mEditor(editor), mOnActivate(onActivate), mOnHide(onHide)
    {
        // 弹窗也可能先于群窗口销毁，届时立即停止全局事件监听。
        connect(popup, &QObject::destroyed, this, [this] {
            mPopup.clear();
            if (qApp) qApp->removeEventFilter(this);
        });
    }
    bool eventFilter(QObject* obj, QEvent* ev) override {
        if (!mPopup || !mPopup->isVisible()) return false;
        if (mEditor && obj == mEditor->window() && ev->type() == QEvent::WindowDeactivate) {
            mOnHide();
            return false;
        }
        if (ev->type() == QEvent::MouseButtonPress) {
            if (obj == mPopup || mPopup->isAncestorOf(qobject_cast<QWidget*>(obj))) {
                return false;
            }
            mOnHide();
            return false;
        }
        if (ev->type() == QEvent::ShortcutOverride || ev->type() == QEvent::KeyPress) {
            const auto* target = qobject_cast<QWidget*>(obj);
            const bool insideEditorOrPopup = mEditor && (obj == mEditor || mEditor->isAncestorOf(target)
                || obj == mPopup || mPopup->isAncestorOf(target));
            if (!insideEditorOrPopup && (!mEditor || !mEditor->hasFocus())) {
                if (ev->type() == QEvent::KeyPress) {
                    mOnHide();
                }
                return false;
            }
            QKeyEvent* ke = static_cast<QKeyEvent*>(ev);
            const int key = ke->key();
            const bool isNavKey = (key == Qt::Key_Escape || key == Qt::Key_Return
                || key == Qt::Key_Enter || key == Qt::Key_Tab
                || key == Qt::Key_Up || key == Qt::Key_Down);
            if (!isNavKey) {
                return false;
            }
            if (ev->type() == QEvent::ShortcutOverride) {
                ke->accept();
                return true;
            }
            if (key == Qt::Key_Escape) {
                mOnHide();
                return true;
            }
            if (key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Tab) {
                QListWidgetItem* item = mPopup->currentItem();
                if (!item && mPopup->count() > 0) {
                    item = mPopup->item(0);
                }
                if (item) {
                    mOnActivate(item->text());
                    return true;
                }
            }
            if (key == Qt::Key_Up || key == Qt::Key_Down) {
                const int count = mPopup->count();
                if (count > 0) {
                    int row = mPopup->currentRow();
                    if (key == Qt::Key_Up) {
                        row = (row > 0) ? row - 1 : count - 1;
                    } else {
                        row = (row >= 0 && row < count - 1) ? row + 1 : 0;
                    }
                    mPopup->setCurrentRow(row);
                    if (auto* item = mPopup->item(row)) {
                        mPopup->scrollToItem(item);
                    }
                }
                return true;
            }
        }
        return false;
    }
private:
    QPointer<QListWidget> mPopup;
    QPointer<ChatTextEdit> mEditor;
    std::function<void(const QString&)> mOnActivate;
    std::function<void()> mOnHide;
};

} // namespace

ConferenceForm::ConferenceForm(Core& core_, Conference* chatConference, IChatLog& chatLog_,
                               IMessageDispatcher& messageDispatcher_, Settings& settings_,
                               DocumentCache& documentCache_, SmileyPack& smileyPack_,
                               Style& style_, IMessageBoxManager& messageBoxManager,
                               FriendList& friendList_, ConferenceList& conferenceList_,
                               Profile& profile_)
    : GenericChatForm(core_, chatConference, chatLog_, messageDispatcher_, documentCache_,
                      smileyPack_, settings_, style_, messageBoxManager, friendList_, conferenceList_,
                      profile_)
    , core{core_}
    , conference(chatConference)
    , settings(settings_)
    , style{style_}
    , friendList{friendList_}
    , profile{profile_}
    , confMsgDispatcher(static_cast<ConferenceMessageDispatcher&>(messageDispatcher_))
{
    nusersLabel = new QLabel();

    tabber = new TabCompleter(msgEdit, conference);

    headWidget->setMode(ChatFormHeader::Mode::Audio);
    headWidget->setGroupChat(true);
    headWidget->setGroupVoiceCallAvailable(core.getAv() != nullptr);
    chatWidget->setGroupChat(true);
    if (!settings.getEnableLogging()) {
        lastLiveMessageTimestampSec = static_cast<uint64_t>(QDateTime::currentSecsSinceEpoch());
    }
    // The call surface belongs over the message viewport, matching the direct-call experience.
    groupVoiceCallPanel = new GroupVoiceCallPanel(style, chatWidget);
    connect(groupVoiceCallPanel, &GroupVoiceCallPanel::leaveRequested, this,
            [this] { finishGroupVoiceCall(true); });
    connect(groupVoiceCallPanel, &GroupVoiceCallPanel::microphoneToggleRequested, this, [this] {
        if (core.getAv() && groupVoiceCallId != 0) {
            groupVoiceCallPanel->setMicrophoneMuted(core.getAv()->toggleGroupVoiceInput(conference->getId()));
        }
    });
    connect(groupVoiceCallPanel, &GroupVoiceCallPanel::speakerToggleRequested, this, [this] {
        if (core.getAv() && groupVoiceCallId != 0) {
            groupVoiceCallPanel->setSpeakerMuted(core.getAv()->toggleGroupVoiceOutput(conference->getId()));
        }
    });
    groupTypingClock.start();
    groupTypingTimer = new QTimer(this);
    groupTypingTimer->setInterval(500);
    connect(groupTypingTimer, &QTimer::timeout, this, &ConferenceForm::tickGroupTyping);
    connect(msgEdit, &ChatTextEdit::textChanged, this, &ConferenceForm::noteGroupTyping);
    connect(&core, &Core::conferencePeerTyping, this,
            [this](uint32_t group, const ToxPk& peer, bool active) {
        if (group != conference->getId() || peer == conference->getSelfPk()) return;
        if (active && (!conference->getPeerList().contains(peer)
                       || !conference->isPeerOnline(peer) || settings.getBlockList().contains(peer.toString()))) return;
        if (groupTyping.update(peer, active, groupTypingClock.elapsed())) refreshGroupTyping();
        if (!groupTyping.participants().isEmpty() && !groupTypingTimer->isActive()) groupTypingTimer->start();
    }, Qt::QueuedConnection);
    connect(&core, &Core::conferenceMessageReceived, this,
            [this](uint32_t group, uint32_t, const QString&, bool, const QString&, const ToxPk& peer) {
        if (group == conference->getId() && groupTyping.remove(peer)) refreshGroupTyping();
    }, Qt::QueuedConnection);
    connect(&core, &Core::disconnected, this, &ConferenceForm::clearGroupTyping, Qt::QueuedConnection);
    connect(conference, &Conference::peerOffline, this, [this](const ToxPk& peer, const QString&) {
        if (groupTyping.remove(peer)) refreshGroupTyping();
    });
    connect(&settings, &Settings::typingNotificationChanged, this, [this](bool enabled) {
        if (!enabled) stopGroupTyping(); // 既有开关只控制发送，不屏蔽对方的输入提示。
    });
    setName(conference->getName());

    Style::setScaledFont(nusersLabel, Style::getFont(Style::Font::Medium));
    nusersLabel->setObjectName("statusLabel");
    retranslateUi();

    connect(&profile, &Profile::friendAvatarChanged, this, [this] { atPopupAvatarCache.clear(); });
    connect(&profile, &Profile::friendAvatarRemoved, this, [this] { atPopupAvatarCache.clear(); });
    // 【自定义修改】优先使用已保存的群组自定义头像
    updateConferenceAvatar();
    // 【自定义修改】进群/打开群窗口即向群主请求最新群头像，
    // 确保「关闭软件重开」「新成员入群」等场景都能重新拿到并持久化头像。
    if (CoreFile* cf = core.getCoreFile()) {
        cf->sendConferenceAvatarRequest(conference->getId());
    }
    connect(&profile, &Profile::conferenceAvatarChanged, this,
            [this](const ConferenceId& id, const QPixmap&) {
                if (id == conference->getPersistentId()) {
                    updateConferenceAvatar();
                }
            });

/* 【2026-10-10 移除】聊天窗口顶部原本挂着一片成员头像标签，挤在群名旁边，
     * 视觉上很难看，且与群资料页的成员列表功能重复。现整体移除，
     * 人数统计（nusersLabel）保留在顶部，
     * 成员头像与全部成员操作统一收敛到群资料页 —— 那里点一下成员头像即可私聊。
     */
    headWidget->addWidget(nusersLabel);
    headWidget->addStretch();

    // nameLabel->setMinimumHeight(12);
    nusersLabel->setMinimumHeight(12);

    connect(msgEdit, &ChatTextEdit::tabPressed, tabber, &TabCompleter::complete);
    connect(msgEdit, &ChatTextEdit::keyPressed, tabber, &TabCompleter::reset);
    connect(msgEdit, &ChatTextEdit::pasteImage, this, &ConferenceForm::previewImage);

    // 【自定义修改】@提及：输入 @ 弹出成员选择列表（显示在输入框上方）
    atPopup = new QListWidget(msgEdit);
    atPopup->setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint
                            | Qt::WindowDoesNotAcceptFocus);
    atPopup->setAttribute(Qt::WA_ShowWithoutActivating, true);
    atPopup->setFocusPolicy(Qt::NoFocus);
    atPopup->setMaximumHeight(240);
    atPopup->setMinimumWidth(200);
    // 【性能优化】节流：textChanged 与 cursorPositionChanged 常在同一次按键内连续触发，
    // 合并为 0ms 定时器延时统一计算一次，避免每个信号都全量遍历成员、生成头像。
    atPopupDebounceTimer = new QTimer(this);
    atPopupDebounceTimer->setSingleShot(true);
    atPopupDebounceTimer->setInterval(0);
    QObject::connect(&core, &Core::conferenceGroupPrivateMessage, this,
                     &ConferenceForm::onGroupPrivateMessageReceived);
    connect(atPopupDebounceTimer, &QTimer::timeout, this, &ConferenceForm::updateAtMentionPopup);
    connect(msgEdit, &QTextEdit::textChanged, this, &ConferenceForm::scheduleAtMentionPopupUpdate);
    connect(msgEdit, &QTextEdit::cursorPositionChanged, this, &ConferenceForm::scheduleAtMentionPopupUpdate);
    connect(atPopup, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        if (item) onAtMentionActivated(item->text());
    });
    atPopupEventFilter = new AtPopupFilter(atPopup, msgEdit,
        [this](const QString& name) { onAtMentionActivated(name); },
        [this]() { atPopup->hide(); },
        this);
    qApp->installEventFilter(atPopupEventFilter);
    msgEdit->installEventFilter(atPopupEventFilter);
    atPopup->installEventFilter(atPopupEventFilter);

    connect(msgEdit, &ChatTextEdit::pasteFiles, this, &ConferenceForm::onFilesPasted);
    connect(headWidget, &ChatFormHeader::searchTriggered, this, &ConferenceForm::searchFormShow);
    connect(headWidget, &ChatFormHeader::callTriggered, this, [this] {
        if (!core.getAv()) return;
        if (groupVoiceCallId != 0) {
            finishGroupVoiceCall(true);
            return;
        }
        groupVoiceCallId = qMax<quint32>(1, QRandomGenerator::global()->generate());
        groupVoiceCallInitiator = conference->getSelfPk();
        groupVoiceCallOwner = core.getAv()->startGroupVoiceCall(conference->getId(), groupVoiceCallId);
        if (!groupVoiceCallOwner) {
            groupVoiceCallId = 0;
            QMessageBox::warning(this, tr("群组语音通话"),
                                 tr("无法启动音频设备。请在“设置 - 音视频”中选择可用的麦克风和扬声器后重试。"));
            return;
        }
        headWidget->setGroupVoiceCallActive(true);
        showGroupVoiceCallPanel(true);
    });
    connect(&core, &Core::conferenceVoicePacket, this,
            [this](uint32_t group, const ToxPk& sender, Group::VoicePacket packet) {
        if (group != conference->getId() || packet.type != Group::VoicePacket::Type::Invite
            || sender == conference->getSelfPk() || groupVoiceCallId != 0 || !core.getAv()) return;
        emit groupVoiceCallInvitationReceived(conference);
        if (QMessageBox::question(this, tr("群组语音通话"), tr("群组正在邀请你加入语音通话。是否加入？"))
            != QMessageBox::Yes) {
            emit groupVoiceCallInvitationFinished();
            return;
        }
        groupVoiceCallId = packet.callId;
        groupVoiceCallOwner = false;
        groupVoiceCallInitiator = sender;
        if (!core.getAv()->joinGroupVoiceCall(group, groupVoiceCallId)) {
            groupVoiceCallId = 0;
        } else {
            headWidget->setGroupVoiceCallActive(true);
            showGroupVoiceCallPanel(false);
        }
        emit groupVoiceCallInvitationFinished();
    }, Qt::QueuedConnection);
    connect(&core, &Core::conferenceVoicePacket, this,
            [this](uint32_t group, const ToxPk&, Group::VoicePacket packet) {
        if (group != conference->getId() || packet.type != Group::VoicePacket::Type::End
            || packet.callId != groupVoiceCallId || !core.getAv()) return;
        finishGroupVoiceCall(false);
    }, Qt::QueuedConnection);
    // 头部名称不再就地编辑，群名请在群组详情页修改
    connect(conference, &Conference::titleChanged, this, &ConferenceForm::onTitleChanged);
    connect(conference, &Conference::displayedNameChanged, this, [this]() { updateConferenceAvatar(); }); // 别名变更刷新聊天窗口头像
    connect(conference, &Conference::userJoined, this, &ConferenceForm::onUserJoined);
    connect(conference, &Conference::userLeft, this, &ConferenceForm::onUserLeft);
    // 【自定义】成员掉线/重新上线：刷新成员名单与人数（灰显保留）
    connect(conference, &Conference::peerOffline, this,
            [this](const ToxPk&, const QString&) {
                atPopupAvatarCache.clear();  // 【性能优化】成员变动时清除头像缓存
                updateAtMentionPopup();
                updateUserNames();
            });
    connect(conference, &Conference::peerOnline, this,
            [this](const ToxPk&, const QString&) {
                atPopupAvatarCache.clear();  // 【性能优化】成员变动时清除头像缓存
                updateAtMentionPopup();
                updateUserNames();
            });
    connect(conference, &Conference::peerNameChanged, this, &ConferenceForm::onPeerNameChanged);
    connect(conference, &Conference::numPeersChanged, this, &ConferenceForm::updateUserCount);

    // 有人加入群聊时（包括自己重连），延迟发起历史查询补齐离线消息
    connect(conference, &Conference::userJoined, this, [this](const ToxPk&) {
        QTimer::singleShot(3000, this, [this]() {
            triggerHistoryQuery();
        });
    }, Qt::QueuedConnection);

    settings.connectTo_blockListChanged(this, [this](const QStringList&) { updateUserNames(); });

    if (settings.getShowConferenceJoinLeaveMessages()) {
        addSystemInfoMessage(QDateTime::currentDateTime(), SystemMessageType::selfJoinedConference, {});
    }

    // 群组头像可点击：请求打开群信息整页
    headWidget->getAvatar()->setClickable(true);
    connect(headWidget->getAvatar(), &MaskablePixmapWidget::clicked, this,
            [this] {
        // 先隐藏可能打开的菜单
        hideFileMenu();
        emit groupInfoRequested(conference);
    });

    // 阅后即焚：新消息到达时，根据设置调度删除（覆盖文字/语音/图片/文件/系统消息）
    connect(&chatLog, &IChatLog::itemUpdated, this, [this](ChatLogIdx idx) {
        const ChatLogItem& updatedItem = chatLog.at(idx);
        if (updatedItem.getContentType() == ChatLogItem::ContentType::message) {
            const QDateTime itemTs = updatedItem.getTimestamp();
            if (itemTs.isValid()) {
                const uint64_t sec =
                    static_cast<uint64_t>(qMax<qint64>(0, itemTs.toSecsSinceEpoch()));
                if (sec > lastLiveMessageTimestampSec) {
                    lastLiveMessageTimestampSec = sec;
                }
            }
        }
        if (processedDisappearingMsgs.contains(idx))
            return;
        processedDisappearingMsgs.insert(idx);

        const auto& ds = settings.getDisappearingMsgSettings(conference->getId());
        if (!ds.enabled)
            return;

        // 阅读后即焚：会话可见即销毁我收到的消息（覆盖所有类型）；不可见则留待打开会话时销毁
        if (ds.afterRead) {
            if (isVisible()) {
                const ChatLogItem& item = chatLog.at(idx);
                if (item.getSender() != core.getSelfPublicKey())
                    chatLog.removeMessage(idx);
            }
            return;
        }

        if (disappearingTimers.contains(idx))
            return;

        const bool isMine = chatLog.at(idx).getSender() == core.getSelfPublicKey();

        int delayMs = 0;
        if (ds.afterSend && isMine) {
            // 发送后即焚：发出后短暂延时再销毁
            delayMs = 2000;
        } else if (ds.timerMinutes > 0) {
            // 定时销毁：对所有消息类型统一计时
            delayMs = ds.timerMinutes * 60000;
        } else {
            return;
        }

        auto* timer = new QTimer(this);
        timer->setSingleShot(true);
        connect(timer, &QTimer::timeout, this, [this, idx]() {
            chatLog.removeMessage(idx);
            disappearingTimers.remove(idx);
        });
        timer->start(delayMs);
        disappearingTimers.insert(idx, timer);
    });

    // === 离线消息恢复信号连接 ===
    {
        CoreFile* cf = core.getCoreFile();
        if (cf != nullptr) {
            connect(cf, &CoreFile::conferenceHistoryQuery, this,
                    [this](uint32_t conferenceId, uint32_t peerId, uint64_t lastTimestamp,
                           bool usePrivateReply) {
                if (conferenceId != conference->getId()) return;
                onHistoryQuery(conferenceId, peerId, lastTimestamp, usePrivateReply);
            }, Qt::QueuedConnection);
            connect(cf, &CoreFile::conferenceHistoryMessage, this,
                    [this](uint32_t conferenceId, uint32_t peerId,
                           const ToxPk& senderPk, uint64_t timestamp,
                           const QString& content, bool isAction) {
                if (conferenceId != conference->getId()) return;
                onHistoryMessage(conferenceId, peerId, senderPk, timestamp, content, isAction);
            }, Qt::QueuedConnection);
            connect(cf, &CoreFile::conferenceHistoryEnd, this,
                    [this](uint32_t conferenceId, uint32_t peerId, uint32_t totalCount) {
                if (conferenceId != conference->getId()) return;
                onHistoryEnd(conferenceId, peerId, totalCount);
            }, Qt::QueuedConnection);
            // ③ 新成员请求管理员列表时，群主广播当前管理员列表快照
            


            // ⑥ 群头像同步：请求→群主广播；完整数据→刷新本机头像
            connect(cf, &CoreFile::conferenceAvatarSynced, this,
                    [this](uint32_t conferenceId, const QByteArray& pngData) {
                if (conferenceId != conference->getId()) return;
                if (pngData.isEmpty()) {
                    const ToxPk selfPk = conference->getSelfPk();
                    if (!conference->isAdmin(selfPk)) return;  // 仅群主回应
                    const QByteArray av = profile.loadConferenceAvatarData(conference->getPersistentId());
                    if (!av.isEmpty()) {
                        CoreFile* cf2 = core.getCoreFile();
                        if (cf2 != nullptr) cf2->sendConferenceAvatar(conferenceId, av);
                    }
                    return;
                }
                profile.setConferenceAvatar(conference->getPersistentId(), pngData);
            }, Qt::QueuedConnection);
            // ⑦ 群简介同步：请求→仅群主回发当前简介；内容→本地持久化
            connect(cf, &CoreFile::conferenceDescriptionSynced, this,
                    [this](uint32_t conferenceId, const QString& text) {
                if (conferenceId != conference->getId()) return;
                if (text.isEmpty()) {
                    const ToxPk selfPk = conference->getSelfPk();
                    if (!conference->isAdmin(selfPk)) return;  // 仅群主回应
                    CoreFile* cf2 = core.getCoreFile();
                    if (cf2 == nullptr) return;
                    cf2->sendConferenceDescription(
                        conferenceId,
                        GroupInfoManager::getInstance().getDescription(
                            conference->getPersistentId()));
                    return;
                }
                GroupInfoManager::getInstance().setDescription(conference->getPersistentId(), text);
            }, Qt::QueuedConnection);
        }
    }

    // ③ 群主在任意成员加入时主动广播管理员列表，确保新成员立即可见群主/管理员身份
    connect(conference, &Conference::userJoined, this, [this](const ToxPk&) {
        const ToxPk selfPk = conference->getSelfPk();
        if (!conference->isAdmin(selfPk)) return;  // 仅群主广播
        /* 同上：管理员角色以协议层为准，无需广播名单，刷新一次成员表即可 */
        core.emitPeerlistRefresh(conference->getId());
    }, Qt::QueuedConnection);

    // 加入群聊后延迟发送历史查询（等待连接稳定）
    QTimer::singleShot(2000, this, [this]() {
        triggerHistoryQuery();
    });

    // ③ 新成员入群后延迟请求管理员列表快照（等待连接稳定，群主会广播回应）
    QTimer::singleShot(2000, this, [this]() {
        const ToxPk selfPk = conference->getSelfPk();
        if (conference->isAdmin(selfPk)) return;  // 群主无需请求
        CoreFile* cf = core.getCoreFile();
        if (cf != nullptr) {
            // ⑥ 同时请求群头像
            cf->sendConferenceAvatarRequest(conference->getId());
            // ⑦ 同时请求群简介，新成员入群即可看到（群主/管理员会回发当前简介）
            cf->sendConferenceDescriptionRequest(conference->getId());
        }
    });

    // 消息收发由 ChatHistory 自动入库，无需额外缓存

    // 录音：点击丢弃按钮取消录制
    connect(recordingDiscardButton, &QPushButton::clicked, this, [this]{cancelOwnedVoiceRecording();});
    // 录音：暂停/继续按钮
    connect(recordingPauseButton, &QPushButton::clicked, this, [this]() {
        if (recordingTimer->isActive()) {
            recordingTimer->stop();
            recordingPauseButton->setProperty("paused", true);
            recordingPauseButton->setToolTip(tr("播放"));
        } else {
            recordingTimer->start();
            recordingPauseButton->setProperty("paused", false);
            recordingPauseButton->setToolTip(tr("暂停"));
        }
        recordingPauseButton->style()->unpolish(recordingPauseButton);
        recordingPauseButton->style()->polish(recordingPauseButton);
    });
    updateUserNames();
    // 撤回消息：用户点击"撤回"时发送网络撤回指令
    // 【自定义修复】只使用二进制自定义包通道（opcode 0x05）发送撤回。
    // 移除文本指令通道（\x1FRECALL\x1F<id>）：该帧经 tox_group_send_message 会进入 NGC 历史，
    // 掉线补发/重开时会以"撤回帧原文"形式显示乱码。二进制通道不会进历史，更可靠。
    connect(this, &GenericChatForm::recallMessageRequested, this,
            [this](const QString& messageId) {
        MessageEditManager::getInstance().rememberOutgoingVoiceRecall(
            core.getSelfPublicKey().toString() + conference->getPersistentId().toString(), messageId);
        core.getCoreFile()->sendConferenceRecall(conference->getId(), messageId);
    });
    const auto replayVoiceRecalls = [this] {
        const auto ids = MessageEditManager::getInstance().outgoingVoiceRecalls(
            core.getSelfPublicKey().toString() + conference->getPersistentId().toString());
        for (const auto& id : ids) core.getCoreFile()->sendConferenceRecall(conference->getId(), id);
    };
    connect(conference, &Conference::peerOnline, this, replayVoiceRecalls);
    connect(conference, &Conference::userJoined, this, replayVoiceRecalls);
    // 引用回复：用户发送回复时通过网络发送
    connect(this, &GenericChatForm::replyRequested, this,
            [this](const QString& replyToId, const QString& replyContent, const QString& message) {
        core.getCoreFile()->sendConferenceReply(conference->getId(), replyToId, replyContent, message);
    });
    // 消息反应：用户添加反应时通过网络发送
    connect(this, &GenericChatForm::reactRequested, this,
            [this](const QString& messageId, const QString& reaction) {
        core.getCoreFile()->sendConferenceReaction(conference->getId(), messageId, reaction);
    });
    // 消息编辑：用户编辑后通过网络发送编辑指令（对方直接替换气泡内容+标记已编辑）
    connect(this, &GenericChatForm::editMessageRequested, this,
            [this](const QString& messageId, const QString& newContent) {
        core.getCoreFile()->sendConferenceEdit(conference->getId(), messageId, newContent);
    });
    // 收到群聊编辑指令：替换消息内容并标记已编辑
    connect(core.getCoreFile(), &CoreFile::conferenceMessageEdited, this,
            [this](uint32_t conferenceId, uint32_t peerId, const QString& messageId,
                   const QString& newContent) {
        std::ignore = peerId;
        if (conferenceId == conference->getId()) {
            handleIncomingEdit(messageId, newContent);
        }
    });
    // 收到踢出成员指令：将目标加入黑名单
    connect(core.getCoreFile(), &CoreFile::conferencePeerKicked, this,
            [this](uint32_t conferenceId, uint32_t peerId, const ToxPk& targetPk) {
        std::ignore = peerId;
        if (conferenceId != conference->getId()) return;
        QStringList blockList = settings.getBlockList();
        if (!blockList.contains(targetPk.toString())) {
            blockList.append(targetPk.toString());
            settings.setBlockList(blockList);
        }
        addSystemInfoMessage(QDateTime::currentDateTime(),
                             SystemMessageType::peerStateChange,
                              {conference->resolveToxPk(targetPk),
                              QStringLiteral(" %1").arg(tr("已被踢出群聊"))});
    });

    // 收到群聊撤回指令：查找并标记对应消息
    connect(core.getCoreFile(), &CoreFile::conferenceMessageRecalled, this,
            [this](uint32_t conferenceId, uint32_t peerId, const QString& messageId) {
        if (conferenceId == conference->getId()) {
            handleIncomingRecall(messageId, core.getConferencePeerPk(conferenceId, peerId));
        }
    });
    // 收到文本通道撤回指令（\x1FRECALL\x1F 前缀的群消息，见 Core::onGroupMessage）
    connect(&core, &Core::conferenceMessageRecalled, this,
            [this](uint32_t conferenceId, uint32_t peerId, const QString& messageId) {
        if (conferenceId == conference->getId()) {
            handleIncomingRecall(messageId, core.getConferencePeerPk(conferenceId, peerId));
        }
    });
    // 群聊置顶消息双向同步
    connect(this, &GenericChatForm::pinMessageRequested, this,
            [this](const QString& messageId, const QString& preview) {
        core.getCoreFile()->sendConferencePin(conference->getId(), messageId, preview);
    });
    connect(this, &GenericChatForm::unpinMessageRequested, this,
            [this](const QString& messageId) {
        core.getCoreFile()->sendConferenceUnpin(conference->getId(), messageId);
    });
    connect(core.getCoreFile(), &CoreFile::conferenceMessagePinned, this,
            [this](uint32_t conferenceId, uint32_t peerId, const QString& messageId,
                   const QString& preview) {
        if (conferenceId == conference->getId()) {
            handleIncomingPin(messageId, core.getConferencePeerPk(conferenceId, peerId), preview);
        }
    });
    connect(core.getCoreFile(), &CoreFile::conferenceMessageUnpinned, this,
            [this](uint32_t conferenceId, uint32_t peerId, const QString& messageId) {
        std::ignore = peerId;
        if (conferenceId == conference->getId()) {
            handleIncomingUnpin(messageId);
        }
    });
    // 【自定义修复】群聊引用回复现已通过 conferencemessagedispatcher 配对到正文本体，
    // 以引用卡片形式显示（原消息与回复聚合连续），不再单独插入系统提示消息。
    // 收到群聊消息反应：在聊天记录中显示反应提示
    connect(core.getCoreFile(), &CoreFile::conferenceMessageReacted, this,
            [this](uint32_t conferenceId, uint32_t peerId, const QString& messageId,
                   const QString& reaction) {
        std::ignore = peerId;
        if (conferenceId == conference->getId()) {
            applyMessageReaction(messageId, reaction);
        }
    });
    connect(&core, &Core::conferenceMessageReacted, this,
            [this](uint32_t conferenceId, uint32_t, const QString& id, const QString& reaction) {
        if (conferenceId == conference->getId()) applyMessageReaction(id, reaction);
    });

    setAcceptDrops(true);
    Translator::registerHandler([this] { retranslateUi(); }, this);

    // 群聊共用输入工具外观，保留可输入状态。
    actionButton->setProperty("online", "true");
    updateActionButtonIcon();
}

ConferenceForm::~ConferenceForm()
{
    QtoxDiagnosticScope diagnostic("销毁群聊天窗口", conference ? static_cast<qint64>(conference->getId()) : -1, this);
    // 必须在基类和子控件开始析构前撤销全局监听，不能等待 QObject 自动删除子对象。
    qInfo() << "[GroupLifecycle] 开始清理群窗口，群编号=" << conference->getId();
    diagnostic.stage("撤销全局成员弹窗监听");
    if (atPopupEventFilter) {
        if (qApp) qApp->removeEventFilter(atPopupEventFilter);
        delete atPopupEventFilter;
        atPopupEventFilter = nullptr;
    }
    atPopupDebounceTimer->stop();
    disconnect(msgEdit, nullptr, this, nullptr);
    atPopup->hide();
    groupTypingTimer->stop();
    conference->setTyping(false);
    qInfo() << "[GroupLifecycle] 已撤销成员弹窗监听并停止群窗口定时器";
    if (settings.getShowConferenceJoinLeaveMessages()) {
        addSystemInfoMessage(QDateTime::currentDateTime(), SystemMessageType::selfLeftConference, {});
    }
    // 阅后即焚：清理所有未到期的定时器
    for (auto* timer : disappearingTimers) {
        timer->stop();
        delete timer;
    }
    disappearingTimers.clear();
    diagnostic.stage("群窗口定时器已清理");
    Translator::unregister(this);
}

void ConferenceForm::showGroupVoiceCallPanel(bool outgoing)
{
    if (groupVoiceCallPanel) {
        groupVoiceCallPanel->showCall(conference->getDisplayedName(), outgoing,
                                      groupVoiceCallParticipants(outgoing));
    }
}

QVector<GroupVoiceCallPanel::Participant> ConferenceForm::groupVoiceCallParticipants(bool outgoing) const
{
    QVector<GroupVoiceCallPanel::Participant> participants;
    const auto appendParticipant = [this, &participants](const ToxPk& pk, const QString& name) {
        QPixmap avatar = profile.loadAvatar(pk, name);
        if (avatar.isNull()) {
            avatar = generateLetterAvatar(name, 128, pk.getByteArray());
        }
        participants.append({name, avatar});
    };

    if (outgoing) {
        for (auto it = conference->getPeerList().cbegin(); it != conference->getPeerList().cend(); ++it) {
            appendParticipant(it.key(), it.value());
        }
    } else {
        const QString name = conference->getPeerList().value(groupVoiceCallInitiator, tr("群成员"));
        appendParticipant(groupVoiceCallInitiator, name);
    }
    return participants;
}

void ConferenceForm::finishGroupVoiceCall(bool notifyMembers)
{
    if (groupVoiceCallId == 0) return;
    const quint32 callId = groupVoiceCallId;
    const bool owner = groupVoiceCallOwner;
    if (core.getAv()) core.getAv()->stopGroupVoiceCall(conference->getId());
    if (notifyMembers) {
        core.sendGroupVoicePacket(conference->getId(),
            Group::VoicePacket::encode(owner ? Group::VoicePacket::Type::End
                                             : Group::VoicePacket::Type::Leave,
                                      callId, 0, {}), true);
    }
    groupVoiceCallId = 0;
    groupVoiceCallOwner = false;
    groupVoiceCallInitiator = {};
    headWidget->setGroupVoiceCallActive(false);
    if (groupVoiceCallPanel) groupVoiceCallPanel->hideCall();
}

void ConferenceForm::onTitleChanged(const QString& author, const QString& title)
{
    if (author.isEmpty()) {
        return;
    }

    const QDateTime curTime = QDateTime::currentDateTime();
    addSystemInfoMessage(curTime, SystemMessageType::titleChanged, {author, title});
}

namespace {
void showGroupFileSendDisabledNotice(QWidget* parent)
{
    QMessageBox::information(
        parent, QObject::tr("群组已禁用发送文件"),
        QObject::tr("群组暂不支持发送文件或图片，请改用单聊或共享文件柜发送（语音消息可正常发送）。"));
}
} // namespace

void ConferenceForm::onScreenshotClicked()
{
    showGroupFileSendDisabledNotice(this);
    hideFileMenu();
    return;
    doScreenshot();
    // 给窗口管理器一点时间打开全屏截图窗口
    QTimer::singleShot(500, this, &ConferenceForm::hideFileMenu);
}

void ConferenceForm::doScreenshot()
{
    // Note: grabber 会自动释放
    AbstractScreenshotGrabber* grabber = Platform::createScreenshotGrabber(this);
    if (grabber == nullptr) {
        grabber = new ScreenshotGrabber(this);
    }
    connect(grabber, &AbstractScreenshotGrabber::screenshotTaken, this, &ConferenceForm::previewImage);
    grabber->showGrabber();
}

void ConferenceForm::previewImage(const QPixmap& pixmap)
{
    Q_UNUSED(pixmap);
    showGroupFileSendDisabledNotice(this);
    return;
    // 保存截图/粘贴图片到临时文件，加入待发送列表统一管理
    QDir(settings.getPaths().getAppDataDirPath()).mkpath("images");
    const QString filepath =
        QString("%1images%2qTox_Image_%3.png")
            .arg(settings.getPaths().getAppDataDirPath())
            .arg(QDir::separator())
            .arg(QDateTime::currentDateTime().toString("yyyy-MM-dd HH-mm-ss.zzz"));
    QFile file(filepath);
    if (file.open(QFile::ReadWrite)) {
        pixmap.save(&file, "PNG");
        file.close();
        onFilesPasted({filepath});
    }
}

void ConferenceForm::cancelImagePreview()
{
    // 不再使用浮动缩略图，所有文件由预览面板统一管理
}

void ConferenceForm::sendImageFromPreview()
{
    // 不再使用浮动缩略图，所有文件在 onSendTriggered 中统一发送
}

void ConferenceForm::onActionButtonClicked()
{
    GenericChatForm::onActionButtonClicked();
}

// 【附件菜单】发送文件：不限类型，音视频/压缩包等全部可选
void ConferenceForm::onAttachFilesClicked()
{
    showGroupFileSendDisabledNotice(this);
    return;
#ifdef Q_OS_ANDROID
    MobileAttachmentPicker::open(this, [this](const QStringList& paths) { onFilesPasted(paths); });
    return;
#endif
    const QStringList paths = QFileDialog::getOpenFileNames(Q_NULLPTR, tr("选择要发送的文件"),
                                                            QDir::homePath(), QString(), nullptr);

    if (paths.isEmpty()) {
        return;
    }

    // 与单聊、拖放和图片共用待发送队列，支持一次选择多个文件或音频。
    onFilesPasted(paths);
}

// 【附件菜单】发送文件夹：打包为 zip 后进入待发送列表
void ConferenceForm::onAttachFolderClicked()
{
    showGroupFileSendDisabledNotice(this);
    return;
    const QString dir = QFileDialog::getExistingDirectory(Q_NULLPTR, tr("选择要发送的文件夹"),
                                                          QDir::homePath());
    if (!dir.isEmpty()) {
        onFilesPasted({dir});
    }
}

void ConferenceForm::onFilesPasted(const QStringList& filePaths)
{
    if (!filePaths.isEmpty()) {
        showGroupFileSendDisabledNotice(this);
    }
    return;
}

/* 发送按钮逻辑：先发录音文件，再发粘贴文件，最后发文本 */
void ConferenceForm::onSendTriggered()
{
    // @提及弹窗可见时，Enter 选择当前项而非发送消息
    if (isAtPopupVisible()) {
        QListWidgetItem* item = atPopup->currentItem();
        if (item) {
            onAtMentionActivated(item->text());
        }
        return;
    }
    // 发送录音文件（如果有）
    if (!m_pendingVoiceFile.isEmpty()) {
        QFileInfo fi(m_pendingVoiceFile);
        core.getCoreFile()->sendConferenceFile(conference->getId(), fi.fileName(), m_pendingVoiceFile, fi.size());
        m_pendingVoiceFile.clear();
    }
    // 从输入框中移除语音标记文字（"🎤 录音文件名"），避免当作文本发送
    if (!m_voiceMarkerText.isEmpty()) {
        QString text = msgEdit->toPlainText();
        text.remove(m_voiceMarkerText);
        msgEdit->setPlainText(text);
        m_voiceMarkerText.clear();
    }
    // 群组已禁用普通文件发送（仅保留语音消息 m_pendingVoiceFile），清空任何残留待发文件列表
    if (!m_pendingPastedFiles.isEmpty()) {
        m_pendingPastedFiles.clear();
        updatePasteFilesPreview();
        updateActionButtonMode();
    }
    GenericChatForm::onSendTriggered();
    stopGroupTyping();
    return;
    // 发送粘贴待发送的文件（图片按设置压缩）
    const QStringList filesToSend = compressImagesForSend(m_pendingPastedFiles);
    for (const QString& filePath : filesToSend) {
        QFileInfo fi(filePath);
        core.getCoreFile()->sendConferenceFile(conference->getId(), fi.fileName(), filePath, fi.size());
    }
    m_pendingPastedFiles.clear();
    updatePasteFilesPreview();
    updateActionButtonMode();
    GenericChatForm::onSendTriggered();
    stopGroupTyping();
}

/* 按住/点击录音按钮：开始/停止录音 */
void ConferenceForm::onVoicePressed()
{
    Widget* w = Widget::getInstance();
    if (w == nullptr) {
        return;
    }

#ifdef Q_OS_ANDROID
    if(!w->isRecording() && !MobilePermissions::ensure(this,true,false,[this]{if(mobileHoldControl && mobileHoldControl->isDown())onVoicePressed();}))return;
#endif
    if (!canHandleVoiceRecording(*w)) return;
    if (w->isRecording()) {
        finishOwnedVoiceRecording(*w);
    } else {
        // 无论麦克风是否可用，先显示录音 UI（时间、暂停、删除按钮）
        startRecordingUI();
        // 强制刷新 UI，让用户至少看到录音界面闪一下
#ifndef Q_OS_ANDROID
        QApplication::processEvents();
#endif
        SystemMessage sysMsg;
        sysMsg.timestamp = QDateTime::currentDateTime();
        if (startOwnedVoiceRecording(*w)) {
            // 麦克风启动成功
            sysMsg.messageType = SystemMessageType::voiceRecordStarted;
            m_voiceFailConnection =
                connect(&w->getVoiceRecorder(), &VoiceRecorder::failed, this,
                        [this]() {
                            if (isRecording) {
                                stopRecordingUI();
                            }
                            SystemMessage failMsg;
                            failMsg.messageType = SystemMessageType::voiceRecordFailed;
                            failMsg.args = {};
                            failMsg.timestamp = QDateTime::currentDateTime();
                            chatLog.addSystemMessage(failMsg);
                        });
        } else {
            // 麦克风不可用，UI 已显示过，再关闭
            sysMsg.messageType = SystemMessageType::voiceRecordFailed;
            stopRecordingUI();
            QMessageBox msgBox(this);
            msgBox.setWindowTitle(tr("麦克风不可用"));
            msgBox.setIcon(QMessageBox::Warning);
            msgBox.setText(tr("未检测到可用的麦克风设备，请检查："));
            msgBox.setInformativeText(
                tr("1. Windows 设置 \u2192 隐私和安全性 \u2192 麦克风 \u2192 开启 \"麦克风访问\"\n"
                   "2. 请确认麦克风/耳机已正确连接\n"
                   "3. 检查驱动程序是否正常工作")
            );
            style.applyThemeToMessageBox(&msgBox);
            msgBox.exec();
        }
        sysMsg.args = {};
        if (sysMsg.messageType == SystemMessageType::voiceRecordStarted) {
            // 【修复】记录"录音中..."索引，取消时据此移除，避免残留
            lastVoiceRecordStartIdx = chatLog.getNextIdx();
        }
        chatLog.addSystemMessage(sysMsg);
    }
}



/**
 * @brief Updates user names' labels at the top of conference
 */
/**
 * @brief 更新顶部的成员人数统计
 *
 * 【2026-10-10】原先这里还会重建"成员头像标签区"（往 namesListLayout 里 addWidget），
 * 但该布局已随顶部成员区一并移除，构造它的代码也一并删掉了 ——
 * 于是这里对**未初始化的指针**调用 takeAt/addWidget，虚函数解空指针，程序启动即崩
 * （现场：异常码 0xC0000005，崩溃于 updateUserNames）。
 *
 * 现在只负责人数统计。成员头像与成员操作统一在群资料页。
 */
void ConferenceForm::updateUserNames()
{
    atPopupAvatarCache.clear();
    updateUserCount(conference->getPeersCount());
}

void ConferenceForm::onUserJoined(const ToxPk& user, const QString& name)
{
    if (settings.getShowConferenceJoinLeaveMessages() && user != conference->getSelfPk())
        addSystemInfoMessage(QDateTime::currentDateTime(), SystemMessageType::userJoinedConference,
                             {name});
    atPopupAvatarCache.clear();  // 【性能优化】成员变动时清除头像缓存
    updateUserNames();
}

void ConferenceForm::onUserLeft(const ToxPk& user, const QString& name)
{
    if (groupTyping.remove(user)) refreshGroupTyping();
    if (settings.getShowConferenceJoinLeaveMessages() && user != conference->getSelfPk())
        addSystemInfoMessage(QDateTime::currentDateTime(), SystemMessageType::userLeftConference,
                             {name});
    atPopupAvatarCache.clear();  // 【性能优化】成员变动时清除头像缓存
    updateUserNames();
}

void ConferenceForm::onPeerNameChanged(const ToxPk& peer, const QString& oldName, const QString& newName)
{
    refreshGroupTyping();
    std::ignore = peer;
    std::ignore = oldName;
    std::ignore = newName;
    // 【自定义】屏蔽"XX 现在被称为 XX"系统播报
    atPopupAvatarCache.clear();  // 【性能优化】成员改名时清除头像缓存
    updateUserNames();
}

void ConferenceForm::dragEnterEvent(QDragEnterEvent* ev)
{
    if (ev->mimeData()->hasUrls()) {
        ev->acceptProposedAction();
        return;
    }
    if (!ev->mimeData()->hasFormat("toxPk")) {
        return;
    }
    const ToxPk toxPk{ev->mimeData()->data("toxPk")};
    Friend* frnd = friendList.findFriend(toxPk);
    if (frnd != nullptr)
        ev->acceptProposedAction();
}

void ConferenceForm::dragMoveEvent(QDragMoveEvent* ev)
{
    if (ev->mimeData()->hasUrls()) {
        ev->acceptProposedAction();
        return;
    }
    if (ev->mimeData()->hasFormat("toxPk")) {
        const ToxPk toxPk{ev->mimeData()->data("toxPk")};
        if (friendList.findFriend(toxPk) != nullptr) {
            ev->acceptProposedAction();
        }
    }
}

void ConferenceForm::dropEvent(QDropEvent* ev)
{
    // 拖拽联系人 → 邀请入群
    if (ev->mimeData()->hasFormat("toxPk")) {
        const ToxPk toxPk{ev->mimeData()->data("toxPk")};
        Friend* frnd = friendList.findFriend(toxPk);
        if (frnd == nullptr)
            return;

        const int friendId = frnd->getId();
        const int conferenceId = conference->getId();
        if (Status::isOnline(frnd->getStatus())) {
            core.conferenceInviteFriend(friendId, conferenceId);
        }
        return;
    }

    // 拖拽文件/图片 → 群组已禁用发送文件
    if (ev->mimeData()->hasUrls()) {
        ev->ignore();
        showGroupFileSendDisabledNotice(this);
        return;
        onFilesPasted(collectLocalDropFiles(ev->mimeData()->urls()));
        ev->acceptProposedAction();
    }
}



void ConferenceForm::keyPressEvent(QKeyEvent* ev)
{
    // TODO(iphydf): This does nothing. Also, this whole function is never called.
    // It should prevent tabbing out of the editor widget when tab-completing, but it doesn't.
    if (msgEdit->hasFocus())
        return;
}

void ConferenceForm::keyReleaseEvent(QKeyEvent* ev)
{
    if (msgEdit->hasFocus())
        return;
}

/**
 * @brief Updates users' count label text
 */
void ConferenceForm::updateUserCount(int numPeers)
{
    Q_UNUSED(numPeers);
    // 【自定义】在线/离线人数一律取权威状态（toxcore 连接状态），两个数字实时显示
    const int onlineCount = conference->getOnlinePeersCount();
    const int offlineCount = conference->getOfflinePeersCount();
    nusersLabel->setText(tr("%n 人在线", "Number of users online", onlineCount)
                         + QStringLiteral("，")
                         + tr("%n 人离线", "Number of users offline", offlineCount));
}

void ConferenceForm::retranslateUi()
{
    updateUserCount(conference->getPeersCount());
}

/* 【自定义】单次查看：会话可见时销毁已读即焚消息 */
void ConferenceForm::showEvent(QShowEvent* event)
{
    GenericChatForm::showEvent(event);
    destroyReadOnceMessages();
}

void ConferenceForm::destroyReadOnceMessages()
{
    const auto& ds = settings.getDisappearingMsgSettings(conference->getId());
    if (!ds.enabled || !ds.afterRead)
        return;
    const ToxPk selfPk = core.getSelfPublicKey();
    QList<ChatLogIdx> toDestroy;
    ChatLogIdx idx = chatLog.getFirstIdx();
    const ChatLogIdx end = chatLog.getNextIdx();
    while (idx < end) {
        // 阅读后即焚：销毁我收到的所有类型消息（文字/语音/图片/文件/系统消息）
        const ChatLogItem& item = chatLog.at(idx);
        if (item.getSender() != selfPk)
            toDestroy.append(idx);
        idx = ChatLogIdx(idx + 1);
    }
    for (ChatLogIdx ridx : toDestroy) {
        auto* timer = disappearingTimers.take(ridx);
        if (timer != nullptr) {
            timer->stop();
            delete timer;
        }
        chatLog.removeMessage(ridx);
    }
}

/* 【自定义修改】刷新群组头像：优先自定义头像，否则群名首字文字头像 */
void ConferenceForm::updateConferenceAvatar()
{
    const QSize& size = headWidget->getAvatarSize();
    const QPixmap saved = profile.loadConferenceAvatar(conference->getPersistentId());
    if (!saved.isNull()) {
        headWidget->setAvatar(saved.scaled(size, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    } else {
        headWidget->setAvatar(generateLetterAvatar(
            conference->getDisplayedName(), 96,
            conference->getPersistentId().getByteArray()));
    }
}



/* === 离线消息恢复：自己掉线后重连回群，重新发起历史查询 === */
void ConferenceForm::onConferenceRejoined(const ConferenceId& conferenceId)
{
    if (conferenceId != conference->getPersistentId()) {
        return;
    }
    clearGroupTyping();
    qDebug() << "Conference reconnected, re-syncing offline history";
    qDebug().nospace() << "[GrpLog] RECONNECT_REJOIN grp=" << conference->getId();
    // 稍迟重发，等待重连后的群状态稳定（管理员列表/头像等同步完成）
    QTimer::singleShot(1500, this, [this]() {
        if (historyRecoveryInProgress) {
            qDebug() << "History recovery already in progress, skip";
            return;
        }
        triggerHistoryQuery();
    });
}

/* === 离线消息恢复：发起历史查询（查询自己 DB 中最后一条消息的时间戳） === */
void ConferenceForm::triggerHistoryQuery()
{
    if (historyRecoveryInProgress) {
        return;  // 已在恢复中，避免重复发起
    }

    // 【自定义修复】连接抖动会让 onConnectionStatusChanged 反复触发本函数：
    // 若 8 秒内刚成功补回过历史消息，直接跳过，避免再次广播查询"上一条"。
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (historyGotDataAtMs > 0 && nowMs - historyGotDataAtMs < 8000) {
        return;
    }

    CoreFile* cf = core.getCoreFile();
    if (cf == nullptr) return;

    History* history = profile.getHistory();
    if (history == nullptr) return;

    const ConferenceId& confId = conference->getPersistentId();
    size_t totalMessages = history->getNumMessagesForChat(confId);

    uint64_t lastTimestamp = lastLiveMessageTimestampSec;
    historyLastSeenValid = false;
    if (totalMessages > 0) {
        // 取最后一条消息的时间戳作为查询起点
        QList<History::HistMessage> lastMsg =
            history->getMessagesForChat(confId, totalMessages - 1, totalMessages);
        if (!lastMsg.isEmpty()) {
            const uint64_t dbTs = lastMsg.first().timestamp.toSecsSinceEpoch();
            if (dbTs >= lastTimestamp) {
                lastTimestamp = dbTs;
                if (lastMsg.first().content.getType() == HistMessageContentType::message) {
                    historyLastSeenValid = true;
                    historyLastSeenSender = lastMsg.first().sender;
                    historyLastSeenTimestamp = dbTs;
                    historyLastSeenContent = lastMsg.first().content.asMessage();
                }
            }
        }
    }

    historyRecoveryInProgress = true;
    historyMessageCount = 0;
    // 【自定义修复】不再清空 historyDedup：常驻跨会话，避免每次重连把已见旧消息重播一遍
    historyQueryTimestamp = lastTimestamp;
    historyQueryRetryCount = 0;
    scheduleHistoryQuery(0);

    // 14秒后自动结束恢复窗口（覆盖查询重传与回传握手时间）
    QTimer::singleShot(14000, this, [this]() {
        if (historyRecoveryInProgress) {
            historyRecoveryInProgress = false;
        }
    });
}

/* === 离线消息恢复：发送/重传历史查询 ===
 * NGC 的 lossless custom 包只投递给 confirmed peer，刚回群握手未完成时
 * send_gc_lossless_packet_all_peers 对未确认 peer 静默丢弃且返回"假成功"，
 * 单次查询极易整包丢失 → 离线消息一条都补不回来。这里在未收到任何回复前
 * 按 0ms/1.2s/3s/6s/9s 重传查询，直到首次收到历史消息即停；接收端幂等去重，重复无害。 */
void ConferenceForm::scheduleHistoryQuery(int attempt)
{
    if (!historyRecoveryInProgress) {
        return;
    }
    CoreFile* cf = core.getCoreFile();
    if (cf == nullptr) return;

    cf->sendHistoryQuery(conference->getId(), historyQueryTimestamp);

    // 已收到历史回复，停止重传；否则最多重传 4 次（共 5 次发送）
    const int maxAttempt = 4;
    if (historyMessageCount > 0 || attempt >= maxAttempt) {
        return;
    }

    const int delays[] = {1200, 1800, 3000, 3000};
    QTimer::singleShot(delays[attempt], this, [this, attempt]() {
        if (historyRecoveryInProgress) {
            historyQueryRetryCount = attempt + 1;
            scheduleHistoryQuery(attempt + 1);
        }
    });
}

/* === 离线消息恢复：收到历史查询请求，延迟后从 DB 查询 lastTimestamp 之后的消息回传 === */
void ConferenceForm::onHistoryQuery(uint32_t conferenceId, uint32_t peerId,
                                    uint64_t lastTimestamp, bool usePrivateReply)
{
    QTimer::singleShot(1200, this, [this, conferenceId, peerId, lastTimestamp, usePrivateReply]() {
        doSendHistoryReply(conferenceId, peerId, lastTimestamp, usePrivateReply);
    });
}

void ConferenceForm::doSendHistoryReply(uint32_t conferenceId, uint32_t peerId,
                                        uint64_t lastTimestamp, bool usePrivateReply)
{
    CoreFile* cf = core.getCoreFile();
    if (cf == nullptr) return;

    History* history = profile.getHistory();
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const ConferenceId& persistentId = conference->getPersistentId();
    if (!usePrivateReply && history != nullptr
        && history->wasConferenceHistoryReplied(persistentId, lastTimestamp, 3600000)) {
        cf->sendHistoryEnd(conferenceId, 0, false, peerId);
        return;
    }

    const auto key =
        Group::HistorySync::buildReplyRateKey(conferenceId, peerId, usePrivateReply, lastTimestamp);
    if (historyReplySentMs.contains(key)
        && (nowMs - historyReplySentMs.value(key) < Group::HistorySync::ReplyThrottleMs)) {
        cf->sendHistoryEnd(conferenceId, 0, usePrivateReply, peerId);
        return;
    }
    historyReplySentMs.insert(key, nowMs);
    if (historyReplySentMs.size() > 128) {
        historyReplySentMs.clear();
    }
    if (!usePrivateReply && history != nullptr) {
        history->markConferenceHistoryReplied(persistentId, lastTimestamp, nowMs);
    }

    if (history == nullptr) return;

    const ConferenceId& confId = conference->getPersistentId();
    const ToxPk selfPk = conference->getSelfPk();

    // 离线补发截止窗口统一走公用历史同步策略（最多回溯 2 小时）
    const QDateTime cutoff =
        Group::HistorySync::computeHistoryCutoff(lastTimestamp, QDateTime::currentDateTime());

    size_t totalMessages = history->getNumMessagesForChat(confId);
    if (totalMessages == 0) {
        cf->sendHistoryEnd(conferenceId, 0, usePrivateReply, peerId);
        return;
    }

    size_t startIdx = 0;
    if (!cutoff.isNull()) {
        startIdx = history->getNumMessagesForChatBeforeDate(confId, cutoff);
    }
    if (startIdx >= totalMessages) {
        cf->sendHistoryEnd(conferenceId, 0, usePrivateReply, peerId);
        return;
    }

    const QList<History::HistMessage> messages =
        history->getMessagesForChat(confId, startIdx, totalMessages);

    uint32_t sentCount = 0;
    for (auto msg : messages) {
        if (msg.content.getType() != HistMessageContentType::message) continue;
        if (msg.sender == selfPk) continue;

        const uint64_t ts = msg.timestamp.toSecsSinceEpoch();
        if (lastTimestamp > 0 && ts < lastTimestamp) continue;
        const QString& content = msg.content.asMessage();
        if (content.isEmpty()) continue;

        cf->sendHistoryMessage(conferenceId, msg.sender, ts, content, false,
                               usePrivateReply, peerId);
        sentCount++;
    }

    cf->sendHistoryEnd(conferenceId, sentCount, usePrivateReply, peerId);
}

/* === 离线消息恢复：收到单条历史消息 === */
void ConferenceForm::onHistoryMessage(uint32_t conferenceId, uint32_t peerId,
                                       const ToxPk& originalSender, uint64_t timestamp,
                                       const QString& content, bool isAction)
{
    std::ignore = conferenceId;
    std::ignore = peerId;

    if (!historyRecoveryInProgress) {
        return;
    }

    if (timestamp > uint64_t(std::numeric_limits<qint64>::max())) return;
    if (!Group::HistorySync::shouldAcceptRecoveredTimestamp(historyQueryTimestamp, timestamp)) {
        return;
    }
    const auto originalTime = QDateTime::fromSecsSinceEpoch(static_cast<qint64>(timestamp));
    if (!originalTime.isValid()) return;

    const auto* localLog = qobject_cast<ChatHistory*>(&chatLog);
    const ToxPk senderPk = localLog ? localLog->resolveMessageSender(originalSender)
                                    : originalSender;

    // 控制帧不进入消息正文，群内身份只能由本机协议接口确认。
    if (content.startsWith(QChar(0x1F))) {
        return;
    }

    // 【自定义修复】黑名单命中：这就是掉线重连前"我最后显示的那条消息"，
    // 各在线 peer 广播回传时会把 cutoff(最后一条时间戳) 那条重复发来，这里直接跳过，
    // 避免"重发上一条消息"扰民。仅当发送者+时间戳+内容三者完全一致时才判为同一条。
    if (historyLastSeenValid && historyLastSeenTimestamp == timestamp
        && historyLastSeenSender == senderPk && historyLastSeenContent == content) {
        return;
    }

    // 【自定义修复】发送者是自己 → 本地聊天记录里必有这条，其他端回传只是旧消息
    // 回声，直接丢弃，杜绝"上线后把我的上一条消息又发一遍"。
    if (senderPk == conference->getSelfPk()) {
        qtoxDiagnosticTrace("[GroupHistory]", "过滤本机历史回声 群=%u", conferenceId);
        return;
    }

    // 其他成员发相同文字仍是独立消息，不按内容猜测发送者。
    if (auto* localHistory = profile.getHistory()) {
        const QString storedContent = isAction ? ChatForm::ACTION_PREFIX + content : content;
        if (localHistory->hasConferenceMessage(conference->getPersistentId(), senderPk,
                                               storedContent, timestamp)) return;
    }

    // 去重：同一发送者+同一时间戳+相同内容视为用户已见过的重复消息，跨多次重连常驻记忆，
    // 掉线补发只渲染一次，杜绝"上线就把上一条重播一遍"。容量保护：超过 600 条时把当代滚到
    // 归档代、当代重建，归档代在下次滚动时丢弃（近似时间最久优先淘汰）。
    const auto key = qMakePair(qMakePair(senderPk, timestamp), content);
    if (historyDedup.contains(key) || historyDedupOld.contains(key)) {
        return;  // 已显示过的旧消息，静默丢弃（防重播，不打日志）
    }
    historyDedup.insert(key);
    if (historyDedup.size() > 600) {
        historyDedupOld = historyDedup;
        historyDedup.clear();
    }

    // 【自定义修复】持久判重（重启后仍有效）：同一群+发送者+内容，若其真实"内容时间戳"
    // 不比已见过的更新，就是重连/重启后的重复投递（实时或历史通道），一律丢弃。
    History* hist = profile.getHistory();
    if (hist != nullptr) {
        if (hist->isConferenceMessageSeen(conference->getPersistentId(), senderPk, isAction,
                                          content, timestamp)) {
            return;
        }
        hist->markConferenceMessageSeen(conference->getPersistentId(), senderPk, isAction,
                                        content, timestamp);
    }

    // 通过消息分发器插入到聊天日志，确保会走正常消息处理流程
    confMsgDispatcher.onMessageReceived(senderPk, isAction, content, {}, {}, {}, {}, originalTime);

    historyMessageCount++;
    // 成功补回过历史消息：记录时刻，用于抑制连接抖动期的重复触发
    historyGotDataAtMs = QDateTime::currentMSecsSinceEpoch();
}

/* === 离线消息恢复：历史同步结束 === */
void ConferenceForm::onHistoryEnd(uint32_t conferenceId, uint32_t peerId, uint32_t totalCount)
{
    std::ignore = conferenceId;
    std::ignore = peerId;
    std::ignore = totalCount;
    // 现在靠超时关闭恢复窗口，HISTORY_END 仅用作日志统计参考
    qDebug() << "History end from peer" << peerId << "with" << totalCount << "total messages";
}

/* === @提及：输入 @ 弹出成员选择列表 === */
bool ConferenceForm::isAtPopupVisible() const
{
    return atPopup && atPopup->isVisible();
}

// 【性能优化】节流：textChanged / cursorPositionChanged 常在同一次按键内连续触发，
// 0ms 定时器把重复触发合并为一次真正计算，弹窗交互体验不变，输入更跟手。
void ConferenceForm::scheduleAtMentionPopupUpdate()
{
    if (atPopupDebounceTimer == nullptr) {
        return;
    }
    // 弹窗未显示时合并高频按键/输入法组合事件，已显示时 0ms 即时刷新过滤结果
    atPopupDebounceTimer->start(isAtPopupVisible() ? 0 : 40);
}

void ConferenceForm::updateAtMentionPopup()
{
    // 延迟刷新不能在用户切到其它账号后弹出工具窗口并抢走键盘焦点。
    if (!msgEdit->hasFocus() || !ChatTextEdit::canFocusInWindow(msgEdit)) {
        atPopup->hide();
        return;
    }
    const QString text = msgEdit->toPlainText();
    const int pos = msgEdit->textCursor().position();
    const int atIdx = findAtPrefixStart(text, pos);
    if (atIdx < 0) {
        atPopup->hide();
        return;
    }
    const QString prefix = text.mid(atIdx + 1, pos - atIdx - 1).toLower();

    // 【性能优化】一次性取成员容器引用（避免循环内反复 getPeerList() 拷贝），头像从缓存取，没生成过才现画
    // 【自定义】成员容器本身就是"在线+离线"全集，离线成员直接带"（离线）"后缀展示（下面统一灰显）
    const QMap<ToxPk, QString>& peerMap = conference->getPeerList();
    QList<QPair<QString, ToxPk>> members;
    members.reserve(peerMap.size());
    const QString offlineSuffix = tr("（离线）");
    for (const auto& [pk, name] : peerMap.toStdMap()) {
        if (pk == conference->getSelfPk()) continue;
        const QString listName = conference->isPeerOnline(pk) ? name : name + offlineSuffix;
        if (!members.contains({listName, pk})) members.append({listName, pk});
    }

    atPopup->clear();
    for (const auto& [name, pk] : members) {
        if (prefix.isEmpty() || name.toLower().contains(prefix)) {
            auto* item = new QListWidgetItem();
            item->setText(name);
            const bool online = conference->isPeerOnline(pk);
            const auto cacheKey = qMakePair(name, pk);
            auto it = atPopupAvatarCache.constFind(cacheKey);
            if (it == atPopupAvatarCache.cend()) {
                QPixmap pm = profile.loadAvatar(pk, conference->getPeerList().value(pk));
                if (!online) {
                    pm = makeGrayscaleAvatar(pm);  // 【自定义】离线成员头像灰显
                }
                atPopupAvatarCache.insert(cacheKey, pm);
                item->setIcon(QIcon(pm));
            } else {
                item->setIcon(QIcon(it.value()));
            }
            item->setData(Qt::UserRole, name);
            item->setSizeHint(QSize(0, 36));
            if (!online) {
                item->setForeground(QBrush(QColor(150, 150, 150)));
            }
            atPopup->addItem(item);
        }
    }

    if (atPopup->count() == 0) {
        atPopup->hide();
        return;
    }

    // 跟随主题色设置弹窗样式，深色主题下提亮背景确保可读
    QColor bgColor = style.getColor(Style::ColorPalette::GroundBase);
    if (bgColor.lightness() < 80) {
        bgColor = bgColor.lighter(180);
    }
    QColor borderColor = style.getColor(Style::ColorPalette::ThemeMedium);
    if (borderColor.lightness() < 80) {
        borderColor = borderColor.lighter(150);
    }
    const QColor textColor = style.getColor(Style::ColorPalette::MainText);
    QColor selectedBg = style.getColor(Style::ColorPalette::Action);
    atPopup->setStyleSheet(
        QStringLiteral(
            "QListWidget { background: %1; border: 1px solid %2; border-radius: 8px; padding: 4px; outline: none; }"
            "QListWidget::item { padding: 4px 8px; border-radius: 6px; color: %3; }"
            "QListWidget::item:selected { background: %4; }")
            .arg(bgColor.name(), borderColor.name(), textColor.name(), selectedBg.name()));

    QRect cursorRect = msgEdit->cursorRect();
    QPoint globalTopLeft = msgEdit->mapToGlobal(cursorRect.topLeft());
    atPopup->setMinimumWidth(qMax(200, cursorRect.width()));
    atPopup->setIconSize(QSize(28, 28));
    atPopup->adjustSize();
    int popupH = atPopup->sizeHint().height();
    QPoint popupPos(globalTopLeft.x(), globalTopLeft.y() - popupH - 4);
    atPopup->move(popupPos);
    atPopup->show();
    atPopup->setCurrentRow(0);
}

void ConferenceForm::onAtMentionActivated(const QString& name)
{
    QTextCursor cursor = msgEdit->textCursor();
    const QString text = msgEdit->toPlainText();
    const int pos = cursor.position();
    const int atIdx = findAtPrefixStart(text, pos);
    if (atIdx >= 0) {
        cursor.setPosition(atIdx);
        cursor.setPosition(pos, QTextCursor::KeepAnchor);
        cursor.removeSelectedText();
        cursor.insertText(QStringLiteral("@%1 ").arg(name));
        msgEdit->setTextCursor(cursor);
    }
    atPopup->hide();
    msgEdit->requestInputFocus();
}

/**
 * @brief 【自定义】设为/取消管理员（走协议层）
 *
 * 原实现只是广播一个自定义包，协议层角色从未改变，界面上显示的"管理员"
 * 其实没有任何权限；且接收端零校验，任何成员都能伪造这个包。
 * 现统一交给 Group::Moderation，由 NGC 原生接口生效并同步给所有成员。
 */
void ConferenceForm::applyAdminChange(const ToxPk& peerPk, bool isAdmin)
{
    const Group::ModerationResult result =
        Group::Moderation::setModerator(core, conference->getId(), peerPk, isAdmin);

    if (!result.success) {
        QMessageBox::warning(this, tr("操作未完成"),
                             result.message.isEmpty() ? tr("操作失败，请重试。") : result.message);
        return;
    }

    conference->setAdmin(peerPk, isAdmin);
    addSystemInfoMessage(QDateTime::currentDateTime(), SystemMessageType::peerStateChange,
                         {conference->resolveToxPk(peerPk),
                          isAdmin ? tr("已被设为管理员") : tr("已被移除管理员身份")});
}


/**
 * @brief 【自定义】向群内某成员发私聊
 *
 * 走 NGC 原生私聊通道，协议层保证只有目标成员收得到；
 * 本端以系统提示形式回显一条，便于在群聊窗口里看到"发出去了什么"。
 */
void ConferenceForm::startPrivateChat(const ToxPk& peer, const QString& name)
{
    sendGroupPrivateMessageTo(peer, core.getConferencePeerNumber(conference->getId(), peer), name);
}

void ConferenceForm::sendGroupPrivateMessageTo(const ToxPk& peerPk, uint32_t peerNumber,
                                               const QString& peerName)
{
    QString content;
    if (!Group::startPrivateChat(this, core, conference->getId(), peerNumber, peerName, peerPk,
                                 &content)) {
        return;
    }

    qDebug().nospace() << "[GrpLog] 群内私聊发出 grp=" << conference->getId()
                       << " peer=" << peerNumber << " len=" << content.size();
    addSystemInfoMessage(QDateTime::currentDateTime(), SystemMessageType::groupPrivateMessage,
                         {tr("发出"), peerName, content});
}

/**
 * @brief 【自定义】收到群内私聊：投递到本群窗口
 *
 * 用群成员编号反查公钥以显示发送者昵称；查不到就退化为"群成员"。
 */
void ConferenceForm::onGroupPrivateMessageReceived(uint32_t conferenceId, uint32_t peerNumber,
                                                   const QString& content, bool isAction)
{
    if (conferenceId != conference->getId() || content.isEmpty()) {
        return;
    }

    // peerNumber 换回公钥，好在窗口里显示对方昵称
    QString peerName = tr("群成员");
    for (uint32_t i = 0; i < core.getConferenceNumberPeers(conferenceId); ++i) {
        const ToxPk pk = core.getConferencePeerPk(conferenceId, i);
        if (pk.isEmpty()) {
            continue;
        }
        if (core.getConferencePeerNumber(conferenceId, pk) == peerNumber) {
            const QString name = conference->resolveToxPk(pk);
            if (!name.isEmpty()) {
                peerName = name;
            }
            break;
        }
    }

    qDebug().nospace() << "[GrpLog] 群内私聊收到 grp=" << conferenceId
                       << " peer=" << peerNumber << " len=" << content.size()
                       << " isAction=" << isAction;

    addSystemInfoMessage(QDateTime::currentDateTime(), SystemMessageType::groupPrivateMessage,
                         {tr("收到"), peerName, content});
}


void ConferenceForm::noteGroupTyping()
{
    if (!settings.getTypingNotification() || msgEdit->toPlainText().isEmpty()
        || !msgEdit->hasFocus() || !isVisible() || !window()->isActiveWindow()) {
        stopGroupTyping();
        return;
    }
    lastTypingEdit = groupTypingClock.elapsed();
    if (lastTypingEdit - lastTypingSent >= Group::TypingPackets::RefreshMs) {
        localGroupTyping = core.sendConferenceTyping(conference->getId(), true);
        lastTypingSent = lastTypingEdit;
    }
    if (!groupTypingTimer->isActive()) groupTypingTimer->start();
}

void ConferenceForm::stopGroupTyping()
{
    if (localGroupTyping) core.sendConferenceTyping(conference->getId(), false);
    localGroupTyping = false;
    lastTypingEdit = -1;
    lastTypingSent = -Group::TypingPackets::RefreshMs;
    if (groupTyping.participants().isEmpty()) groupTypingTimer->stop();
}

void ConferenceForm::clearGroupTyping()
{
    groupTyping.clear();
    localGroupTyping = false;
    lastTypingEdit = -1;
    lastTypingSent = -Group::TypingPackets::RefreshMs;
    groupTypingTimer->stop();
    refreshGroupTyping();
}

void ConferenceForm::tickGroupTyping()
{
    if (!core.isGroupConnected(conference->getId())) {
        clearGroupTyping();
        return;
    }
    const qint64 now = groupTypingClock.elapsed();
    if (!settings.getTypingNotification()) stopGroupTyping();
    if (localGroupTyping) {
        if (now - lastTypingEdit >= Group::TypingPackets::IdleMs || !isVisible()
            || !msgEdit->hasFocus() || !window()->isActiveWindow() || msgEdit->toPlainText().isEmpty()) {
            stopGroupTyping();
        } else if (now - lastTypingSent >= Group::TypingPackets::RefreshMs) {
            core.sendConferenceTyping(conference->getId(), true);
            lastTypingSent = now;
        }
    }
    bool changed = groupTyping.expire(now);
    const auto peers = groupTyping.participants();
    for (const auto& peer : peers) {
        if (!conference->getPeerList().contains(peer) || !conference->isPeerOnline(peer)
            || settings.getBlockList().contains(peer.toString()))
            changed = groupTyping.remove(peer) || changed;
    }
    if (changed) refreshGroupTyping();
    if (!localGroupTyping && groupTyping.participants().isEmpty()) groupTypingTimer->stop();
}

void ConferenceForm::refreshGroupTyping()
{
    QVector<QPair<ToxPk, QString>> peers;
    for (const auto& peer : groupTyping.participants())
        peers.append({peer, conference->getPeerList().value(peer)});
    chatWidget->setTypingNotificationParticipants(peers);
    conference->setTyping(!peers.isEmpty());
}

void ConferenceForm::hideEvent(QHideEvent* event)
{
    stopGroupTyping();
    GenericChatForm::hideEvent(event);
}
