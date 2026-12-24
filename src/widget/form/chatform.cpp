#ifdef __ANDROID__
#include "src/widget/mobile/mobilepermissions.h"
#endif
#include "src/persistence/messageeditmanager.h"
/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "chatform.h"
#include "src/persistence/errorlogpath.h"
#include "src/core/toxruntime.h"

#include "src/chatlog/chatmessage.h"
#include "src/chatlog/chatwidget.h"
#include "src/chatlog/content/filetransferwidget.h"
#include "src/chatlog/content/text.h"
#include "src/core/core.h"
#include "src/core/coreav.h"
#include "src/core/corefile.h"
#include "src/model/friend.h"
#include "src/model/status.h"
#include "src/net/friendcontrolprotocol.h"
#include "src/nexus.h"
#include "src/persistence/history.h"
#include "src/persistence/profile.h"
#include "src/persistence/settings.h"
#include "src/platform/screenshot.h"
#include "src/video/netcamview.h"
#include "src/video/videowindow.h"
#include "src/widget/widget.h"
#include "src/widget/chatformheader.h"
#include <QFile>
#include "src/widget/contentdialogmanager.h"
#include "src/widget/form/loadhistorydialog.h"
#include "src/widget/searchform.h"
#include "src/widget/style.h"
#include "src/widget/tool/abstractscreenshotgrabber.h"
#include "src/widget/tool/attachmenubutton.h"
#include "src/widget/tool/callconfirmwidget.h"
#include "src/widget/tool/chattextedit.h"
#include "src/widget/tool/croppinglabel.h"
#include "src/widget/tool/identicon.h"
#include "src/widget/tool/imessageboxmanager.h"
#include "src/widget/tool/screenshotgrabber.h"
#include "src/widget/translator.h"
#include "src/widget/widget.h"

#include <QApplication>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDragEnterEvent>
#include <QFileDialog>
#ifdef Q_OS_ANDROID
#include "src/widget/mobile/mobileattachmentpicker.h"
#endif
#include <QFileInfo>
#include <QLineEdit>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>

#include <QStyle>
#include <QScrollBar>
#include <QSplitter>
#include <QStringBuilder>
#include <QHBoxLayout>
#include <QVBoxLayout>

#include <cassert>
#include <memory>

/**
 * @brief ChatForm::incomingNotification Notify that we are called by someone.
 * @param friendId Friend that is calling us.
 *
 * @brief ChatForm::outgoingNotification Notify that we are calling someone.
 *
 * @brief stopNotification Tell others to stop notification of a call.
 */
namespace {
constexpr int CHAT_WIDGET_MIN_HEIGHT = 50;
constexpr int SCREENSHOT_GRABBER_OPENING_DELAY = 500;
constexpr int TYPING_NOTIFICATION_DURATION = 3000;
} // namespace

const QString ChatForm::ACTION_PREFIX = QStringLiteral("/me ");

namespace {
QString secondsToDHMS(quint32 duration)
{
    const QString res;
    const QString cD = ChatForm::tr("通话时长：");
    const quint32 seconds = duration % 60;
    duration /= 60;
    const quint32 minutes = duration % 60;
    duration /= 60;
    const quint32 hours = duration % 24;
    const quint32 days = duration / 24;

    // I assume no one will ever have call longer than a month
    if (days != 0u) {
        return cD + QString::asprintf("%ud%02uh %02um %02us", days, hours, minutes, seconds);
    }

    if (hours != 0u) {
        return cD + QString::asprintf("%02uh %02um %02us", hours, minutes, seconds);
    }

    if (minutes != 0u) {
        return cD + QString::asprintf("%02um %02us", minutes, seconds);
    }

    return cD + QString::asprintf("%02us", seconds);
}
} // namespace

ChatForm::ChatForm(Profile& profile_, Friend* chatFriend, IChatLog& chatLog_,
                   IMessageDispatcher& messageDispatcher_, DocumentCache& documentCache_,
                   SmileyPack& smileyPack_, CameraSource& cameraSource_, Settings& settings_,
                   Style& style_, IMessageBoxManager& messageBoxManager,
                   ContentDialogManager& contentDialogManager_, FriendList& friendList_,
                   ConferenceList& conferenceList_, QWidget* parent_)
    : GenericChatForm(profile_.getCore(), chatFriend, chatLog_, messageDispatcher_, documentCache_,
                      smileyPack_, settings_, style_, messageBoxManager, friendList_,
                      conferenceList_, profile_, parent_)
    , core{profile_.getCore()}
    , f(chatFriend)
    , isTyping{false}
    , lastCallIsVideo{false}
    , cameraSource{cameraSource_}
    , settings{settings_}
    , style{style_}
    , contentDialogManager{contentDialogManager_}
    , profile{profile_}
{
    setName(f->getDisplayedName());

    headWidget->setAvatar(generateLetterAvatar(f->getDisplayedName(), 96,
        f->getPublicKey().getByteArray()));

    statusMessageLabel = new CroppingLabel();
    statusMessageLabel->setObjectName("statusLabel");
    Style::setScaledFont(statusMessageLabel, Style::getFont(Style::Font::Medium));
    statusMessageLabel->setMinimumHeight(Style::getFont(Style::Font::Medium).pixelSize());
    statusMessageLabel->setTextFormat(Qt::PlainText);
    statusMessageLabel->setContextMenuPolicy(Qt::CustomContextMenu);

    typingTimer.setSingleShot(true);

    callDurationTimer = nullptr;

    chatWidget->setMinimumHeight(CHAT_WIDGET_MIN_HEIGHT);

    callDuration = new QLabel();
    // 单聊头部仅展示实时状态，自定义状态保留在好友资料中。
    statusMessageLabel->setParent(this);
    statusMessageLabel->hide();
    headWidget->setFriendStatus(f->getStatus());
    headWidget->addStretch();
    headWidget->addWidget(callDuration, 1, Qt::AlignCenter);
    callDuration->hide();

    copyStatusAction = statusMessageMenu.addAction(QString(), this, &ChatForm::onCopyStatusMessage);

    const CoreFile* coreFile = core.getCoreFile();
    connect(&profile, &Profile::friendAvatarChanged, this, &ChatForm::onAvatarChanged);
    connect(coreFile, &CoreFile::fileReceiveRequested, this, &ChatForm::updateFriendActivityForFile);
    connect(coreFile, &CoreFile::fileSendStarted, this, &ChatForm::updateFriendActivityForFile);
    connect(f, &Friend::typingChanged, this, &ChatForm::setFriendTyping);
    setFriendTyping(f->isTyping());
    connect(coreFile, &CoreFile::fileNameChanged, this, &ChatForm::onFileNameChanged);
    connect(chatFriend, &Friend::statusChanged, this, &ChatForm::onFriendStatusChanged);
    // 【修复】好友改名/改备注后刷新聊天头部头像与气泡头像（此前该信号从未连接，头像一直是死的）
    connect(chatFriend, &Friend::displayedNameChanged, this, &ChatForm::onFriendNameChanged);

    const CoreAV* av = core.getAv();
    // 【自定义修改】avInvite 不再每个窗口各自直连，统一由 Widget::onRouteAvInvite 路由：
    // 窗口未建时（懒加载）先 ensureFriendForm 现建再转发，避免丢失来电。
    connect(av, &CoreAV::avStart, this, &ChatForm::onAvStart);
    connect(av, &CoreAV::avEnd, this, &ChatForm::onAvEnd);

    connect(headWidget, &ChatFormHeader::callTriggered, this, &ChatForm::onCallTriggered);
    connect(headWidget, &ChatFormHeader::videoCallTriggered, this, &ChatForm::onVideoCallTriggered);
    connect(headWidget, &ChatFormHeader::micMuteToggle, this, &ChatForm::onMicMuteToggle);
    connect(headWidget, &ChatFormHeader::volMuteToggle, this, &ChatForm::onVolMuteToggle);
    connect(headWidget, &ChatFormHeader::searchTriggered, this, &ChatForm::searchFormShow);
    // 头像点击：请求打开好友信息整页（由 Widget 在右侧聊天区域铺满展示）
    connect(headWidget, &ChatFormHeader::avatarClicked, this,
            [this] { emit friendInfoRequested(f); });
    connect(actionButton, &QPushButton::pressed, this, &ChatForm::callUpdateFriendActivity);
    connect(msgEdit, &ChatTextEdit::enterPressed, this, &ChatForm::callUpdateFriendActivity);
    connect(msgEdit, &ChatTextEdit::textChanged, this, &ChatForm::onTextEditChanged);
    connect(msgEdit, &ChatTextEdit::pasteImage, this, &ChatForm::previewImage);
    connect(msgEdit, &ChatTextEdit::pasteFiles, this, &ChatForm::onFilesPasted);
    connect(statusMessageLabel, &CroppingLabel::customContextMenuRequested, this,
            [&](const QPoint& pos) {
                if (!statusMessageLabel->text().isEmpty()) {
                    auto* sender_ = static_cast<QWidget*>(sender());
                    statusMessageMenu.exec(sender_->mapToGlobal(pos));
                }
            });

    connect(&typingTimer, &QTimer::timeout, this, [&] {
        core.sendTyping(f->getId(), false);
        isTyping = false;
    });

    // 【自定义】头部已不可编辑，好友别名统一走详情页修改，此处无需回写
    connect(headWidget, &ChatFormHeader::callAccepted, this,
            [this] { onAnswerCallTriggered(lastCallIsVideo); });
    connect(headWidget, &ChatFormHeader::callRejected, this, &ChatForm::onRejectCallTriggered);

    connect(bodySplitter, &QSplitter::splitterMoved, this, &ChatForm::onSplitterMoved);

    // 录音 UI 按钮连接
    /* 【录音诊断】垃圾桶（取消录音）按钮。
     * 这一段是崩溃现场，逐步打点即可看出崩在哪一行之后。
     * 每步都带对象身份与索引值，便于比对删除前后状态有无异常。 */
    connect(recordingDiscardButton, &QPushButton::clicked, this, [this]{cancelOwnedVoiceRecording();});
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
        // 刷新样式，让 QSS 根据动态属性切换图标
        recordingPauseButton->style()->unpolish(recordingPauseButton);
        recordingPauseButton->style()->polish(recordingPauseButton);
    });

    // 阅后即焚：新消息到达时，根据设置调度删除（覆盖文字/语音/图片/文件/系统消息）
    connect(&chatLog, &IChatLog::itemUpdated, this, [this](ChatLogIdx idx) {
        if (processedDisappearingMsgs.contains(idx))
            return;
        processedDisappearingMsgs.insert(idx);

        handleDisappearingMessage(idx);

        // 阅读后即焚：若会话正处于打开状态，我收到的新消息立即销毁（补全"打开时新到"缺口）
        const auto& ds = settings.getDisappearingMsgSettings(f->getId());
        if (ds.enabled && ds.afterRead && isVisible()) {
            const ToxPk selfPk = core.getSelfPublicKey();
            if (chatLog.at(idx).getSender() != selfPk) {
                chatLog.removeMessage(idx);
            }
        }
    });

    // 撤回消息：用户点击"撤回"时发送网络撤回指令
    connect(this, &GenericChatForm::recallMessageRequested, this,
            [this](const QString& messageId) {
        MessageEditManager::getInstance().rememberOutgoingVoiceRecall(
            core.getSelfPublicKey().toString() + f->getPublicKey().toString(), messageId);
        core.sendFriendRecall(f->getId(), messageId);
    });
    // 收到好友撤回指令：限定匹配对方发出的消息，避免同内容误撤回本端消息
    connect(&core, &Core::friendMessageRecalled, this,
            [this](uint32_t friendId, const QString& messageId) {
        if (friendId == f->getId()) {
            handleIncomingRecall(messageId, f->getPublicKey());
        }
    });
    // 置顶消息双向同步
    connect(this, &GenericChatForm::pinMessageRequested, this,
            [this](const QString& messageId, const QString& preview) {
        core.sendFriendPin(f->getId(), messageId, preview);
    });
    connect(this, &GenericChatForm::unpinMessageRequested, this,
            [this](const QString& messageId) {
        core.sendFriendUnpin(f->getId(), messageId);
    });
    connect(&core, &Core::friendMessagePinned, this,
            [this](uint32_t friendId, const QString& messageId, const QString& preview) {
        if (friendId == f->getId()) {
            handleIncomingPin(messageId, f->getPublicKey(), preview);
        }
    });
    connect(&core, &Core::friendMessageUnpinned, this,
            [this](uint32_t friendId, const QString& messageId) {
        if (friendId == f->getId()) {
            handleIncomingUnpin(messageId);
        }
    });
    // 编辑消息：用户编辑后发送网络编辑指令
    connect(this, &GenericChatForm::editMessageRequested, this,
            [this](const QString& messageId, const QString& newContent) {
        core.sendFriendEdit(f->getId(), messageId, newContent);
    });
    // 收到好友编辑指令：限定匹配对方发出的消息
    connect(&core, &Core::friendMessageEdited, this,
            [this](uint32_t friendId, const QString& messageId, const QString& newContent) {
        if (friendId == f->getId()) {
            handleIncomingEdit(messageId, newContent, f->getPublicKey());
        }
    });

    // 收到好友已读回执：限定匹配我发出的最近一条消息；若开启阅读后即焚则同时销毁
    connect(&core, &Core::friendMessageRead, this,
            [this](uint32_t friendId, const QString& messageId) {
        if (friendId != f->getId()) return;
        const ChatLogIdx idx = findMatchingMessageIdx(messageId, core.getSelfPublicKey());
        if (idx == kNoChatTarget) {
            return;
        }
        const auto& ds = settings.getDisappearingMsgSettings(f->getId());
        const bool burnOnRead = ds.enabled && ds.afterRead;
        if (burnOnRead) {
            // 阅读后即焚：对方读过，销毁我发出的这条消息（内存+数据库彻底删除）
            chatLog.removeMessage(idx);
        } else {
            ChatLogItem& mutableItem = const_cast<ChatLogItem&>(chatLog.at(idx));
            ChatLogMessage& msg = mutableItem.getContentAsMessage();
            if (!msg.message.isRead) {
                msg.message.isRead = true;
                emit chatLog.itemUpdated(idx);
            }
        }
    });
    connect(this, &GenericChatForm::reactRequested, this,
            [this](const QString& id, const QString& reaction) {
        core.sendFriendReaction(f->getId(), id, reaction);
    });
    // 收到好友消息反应：统一交由公用反应处理器（非空追加、空载荷清空）
    connect(&core, &Core::friendMessageReacted, this,
            [this](uint32_t friendId, const QString& id, const QString& reaction) {
        if (friendId == f->getId()) handleIncomingReaction(id, reaction);
    });
    // 好友引用回复由发送调度器与正文同一路径发送并注入消息模型。

    updateCallButtons();
    updateButtonOnlineStatus(Status::isOnline(f->getStatus()));

    setAcceptDrops(true);
    retranslateUi();
    Translator::registerHandler([this] { retranslateUi(); }, this);

    buildLockOverlay(); /* 【自定义】聊天锁解锁覆盖层 */
}

ChatForm::~ChatForm()
{
    hideNetcam();
    Translator::unregister(this);
    // 阅后即焚：清理所有未到期的定时器
    const auto& constTimers = disappearingTimers;
    for (auto* timer : constTimers) {
        timer->stop();
        delete timer;
    }
    disappearingTimers.clear();
}

void ChatForm::setStatusMessage(const QString& newMessage)
{
    statusMessageLabel->setText(newMessage);
    // 【自定义】纯文本提示，交给全局折行过滤器 → 横排长条，避免无空格中文竖排窄条
    statusMessageLabel->setToolTip(newMessage.simplified());
}

void ChatForm::callUpdateFriendActivity()
{
    emit updateFriendActivity(*f);
}

void ChatForm::updateFriendActivityForFile(const ToxFile& file)
{
    if (file.friendId != f->getId()) {
        return;
    }
    emit updateFriendActivity(*f);
}

void ChatForm::onFileNameChanged(const ToxPk& friendPk)
{
    if (friendPk != f->getPublicKey()) {
        return;
    }

    QMessageBox::warning(this, tr("文件名包含非法字符"),
                         tr("非法字符已更改为 _\n"
                            "以便你能在 Windows 上保存文件。"));
}

void ChatForm::onTextEditChanged()
{
    if (!settings.getTypingNotification()) {
        if (isTyping) {
            isTyping = false;
            core.sendTyping(f->getId(), false);
        }

        return;
    }
    const bool isTypingNow = !msgEdit->toPlainText().isEmpty();
    if (isTyping != isTypingNow) {
        core.sendTyping(f->getId(), isTypingNow);
        if (isTypingNow) {
            typingTimer.start(TYPING_NOTIFICATION_DURATION);
        }

        isTyping = isTypingNow;
    }
}

// 【附件菜单】发送文件：不限类型，音视频/压缩包等全部可选
void ChatForm::onAttachFilesClicked()
{
#ifdef Q_OS_ANDROID
    MobileAttachmentPicker::open(this, [this](const QStringList& paths) { onFilesPasted(paths); });
    return;
#endif
    const QStringList paths = QFileDialog::getOpenFileNames(Q_NULLPTR, tr("选择要发送的文件"),
                                                            QDir::homePath(), QString(), nullptr);

    if (paths.isEmpty()) {
        return;
    }

    // 文件、音频与图片使用同一待发送队列，允许多选并检查后统一发送。
    onFilesPasted(paths);
}

// 【附件菜单】发送文件夹：打包为 zip 后进入待发送列表
void ChatForm::onAttachFolderClicked()
{
    const QString dir = QFileDialog::getExistingDirectory(Q_NULLPTR, tr("选择要发送的文件夹"),
                                                          QDir::homePath());
    if (!dir.isEmpty()) {
        onFilesPasted({dir});
    }
}

void ChatForm::onActionButtonClicked()
{
    GenericChatForm::onActionButtonClicked();
}

void ChatForm::onVoicePressed()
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
        // 强制刷新 UI，让用户至少看到录音界面闪一下，而不是完全无反应
#ifndef Q_OS_ANDROID
        QApplication::processEvents();
#endif
        SystemMessage sysMsg;
        sysMsg.timestamp = QDateTime::currentDateTime();
        bool startOk = startOwnedVoiceRecording(*w);
        if (startOk) {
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
            // 麦克风不可用，UI 已通过 processEvents 显示过，再关闭
            sysMsg.messageType = SystemMessageType::voiceRecordFailed;
            stopRecordingUI();
            // 弹窗提醒用户检查系统麦克风权限
            QMessageBox msgBox(this);
            msgBox.setWindowTitle(tr("麦克风不可用"));
            msgBox.setIcon(QMessageBox::Warning);
            msgBox.setText(tr("未检测到可用的麦克风设备，请检查："));
            msgBox.setInformativeText(
                QStringLiteral(
                    "1. Windows 设置 \u2192 隐私和安全性 \u2192 麦克风 \u2192 开启 \"麦克风访问\"\n"
                    "2. 请确认麦克风/耳机已正确连接\n"
                    "3. 检查驱动程序是否正常工作\n"
                )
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

void ChatForm::onSendTriggered()
{
    // 【自定义】有粘贴/拖入的待发文件时，发送前先做网络质量确认（公用守卫）。
    // 用户选"暂不发送"则整个发送动作取消，待发列表保留，等网络好转再点发送。
    if (!m_pendingPastedFiles.isEmpty()) {
        if (!confirmPoorNetworkBeforeSendFile(f->getPublicKey())) {
            return;
        }
    }

    // 发送录音：若好友在线直接发，离线则排队等待上线
    if (!m_pendingVoiceFile.isEmpty()) {
        if (Status::isOnline(f->getStatus())) {
            QFileInfo fi(m_pendingVoiceFile);
            core.getCoreFile()->sendFile(f->getId(), fi.fileName(), m_pendingVoiceFile, fi.size());
            m_pendingVoiceFile.clear();
        } else {
            // 好友离线：排队等待上线后自动发送
            m_queuedVoiceFile = m_pendingVoiceFile;
            m_pendingVoiceFile.clear();
            addSystemInfoMessage(QDateTime::currentDateTime(), SystemMessageType::fileSendFailed,
                                 {tr("录音已排队，将在好友上线时自动发送")});
        }
    }
    if (!m_voiceMarkerText.isEmpty()) {
        QString text = msgEdit->toPlainText();
        text.remove(m_voiceMarkerText);
        msgEdit->setPlainText(text);
        m_voiceMarkerText.clear();
    }
    // 发送粘贴的待发送文件（图片按设置压缩）
    const QStringList filesToSend = compressImagesForSend(m_pendingPastedFiles);
    for (const QString& filePath : filesToSend) {
        QFileInfo fi(filePath);
        core.getCoreFile()->sendFile(f->getId(), fi.fileName(), filePath, fi.size());
    }
    m_pendingPastedFiles.clear();
    updatePasteFilesPreview();
    updateActionButtonMode();
    GenericChatForm::onSendTriggered();
}

void ChatForm::onAvInvite(uint32_t friendId, bool video)
{
    if (friendId != f->getId()) {
        return;
    }

    const QString displayedName = f->getDisplayedName();

    SystemMessage systemMessage;
    systemMessage.messageType = SystemMessageType::incomingCall;
    systemMessage.args = {displayedName};
    systemMessage.timestamp = QDateTime::currentDateTime();
    chatLog.addSystemMessage(systemMessage);

    auto testedFlag = video ? Settings::AutoAcceptCall::Video : Settings::AutoAcceptCall::Audio;
    // AutoAcceptCall is set for this friend
#ifdef Q_OS_ANDROID
    // Incoming media permission must be requested before acquiring devices.
    if (false && settings.getAutoAcceptCall(f->getPublicKey()).testFlag(testedFlag)) {
#else
    if (settings.getAutoAcceptCall(f->getPublicKey()).testFlag(testedFlag)) {
#endif
        qDebug() << "automatic call answer";
        CoreAV* coreAv = core.getAv();
        QMetaObject::invokeMethod(coreAv, "answerCall", Qt::QueuedConnection,
                                  Q_ARG(uint32_t, friendId), Q_ARG(bool, video));
        onAvStart(friendId, video);
    } else {
        headWidget->createCallConfirm(video);
        headWidget->showCallConfirm();
        lastCallIsVideo = video;
        emit incomingNotification(friendId);
    }
}

void ChatForm::onAvStart(uint32_t friendId, bool video)
{
    if (friendId != f->getId()) {
        return;
    }

    showNetcam(video);
    netcam->setCallStatus(tr("通话中 · 00:00"));

    emit stopNotification();
    emit startCallNotification(friendId);
    updateCallButtons();
    startCounter();
}

void ChatForm::onAvEnd(uint32_t friendId, bool error)
{
    if (friendId != f->getId()) {
        return;
    }

    headWidget->removeCallConfirm();
    // Fixes an macOS bug with ending a call while in full screen
    if (netcam && netcam->isFullScreen()) {
        netcam->showNormal();
    }

    emit stopNotification();
    emit endCallNotification(friendId);
    // 【修复】通话结束（含对方拒接/取消/超时）时先复位黄色呼叫中状态，
    // 再按当前实际通话状态刷新，避免按钮卡在黄色不回绿色
    headWidget->resetCallButtons();
    updateCallButtons();
    stopCounter(error);
    hideNetcam();
}

void ChatForm::showOutgoingCall(bool video)
{
    showNetcam(video);
    netcam->setCallStatus(tr("正在呼叫…"));
    headWidget->showOutgoingCall(video);
    addSystemInfoMessage(QDateTime::currentDateTime(), SystemMessageType::outgoingCall,
                         {f->getDisplayedName()});
    emit outgoingNotification();
    emit updateFriendActivity(*f);
}

void ChatForm::onAnswerCallTriggered(bool video)
{
#ifdef Q_OS_ANDROID
    if(!MobilePermissions::ensure(this,true,video,[this,video]{onAnswerCallTriggered(video);}))return;
#endif
    headWidget->removeCallConfirm();
    const uint32_t friendId = f->getId();
    emit stopNotification();
    emit acceptCall(friendId);

    updateCallButtons();
    CoreAV* av = core.getAv();
    if (!av->answerCall(friendId, video)) {
        updateCallButtons();
        stopCounter();
        hideNetcam();
        return;
    }

    onAvStart(friendId, av->isCallVideoEnabled(f));
}

void ChatForm::onRejectCallTriggered()
{
    headWidget->removeCallConfirm();
    emit rejectCall(f->getId());
}

void ChatForm::onCallTriggered()
{
#ifdef Q_OS_ANDROID
    if(!core.getAv()->isCallStarted(f) && !MobilePermissions::ensure(this,true,false,[this]{onCallTriggered();}))return;
#endif
    CoreAV* av = core.getAv();
    const uint32_t friendId = f->getId();
    if (av->isCallStarted(f)) {
        av->cancelCall(friendId);
    } else if (av->startCall(friendId, false)) {
        showOutgoingCall(false);
    }
}

void ChatForm::onVideoCallTriggered()
{
#ifdef Q_OS_ANDROID
    if(!core.getAv()->isCallStarted(f) && !MobilePermissions::ensure(this,true,true,[this]{onVideoCallTriggered();}))return;
#endif
    CoreAV* av = core.getAv();
    const uint32_t friendId = f->getId();
    if (av->isCallStarted(f)) {
        // TODO: We want to activate video on the active call.
        if (av->isCallVideoEnabled(f)) {
            av->cancelCall(friendId);
        }
    } else if (av->startCall(friendId, true)) {
        showOutgoingCall(true);
    }
}

void ChatForm::updateCallButtons()
{
    // 刷新通话按钮状态：离线→禁用(灰色)，在线&空闲→可用(绿色)，通话中→红色/禁用
    CoreAV* av = core.getAv();
    const bool audio = av->isCallActive(f);
    const bool video = av->isCallVideoEnabled(f);
    const bool online = Status::isOnline(f->getStatus());
    headWidget->updateCallButtons(online, audio, video);
    updateMuteMicButton();
    updateMuteVolButton();
}

void ChatForm::onMicMuteToggle()
{
    CoreAV* av = core.getAv();
    av->toggleMuteCallInput(f);
    updateMuteMicButton();
}

void ChatForm::onVolMuteToggle()
{
    CoreAV* av = core.getAv();
    av->toggleMuteCallOutput(f);
    updateMuteVolButton();
}

void ChatForm::updateButtonOnlineStatus(bool online)
{
    actionButton->setProperty("online", online ? "true" : "false");
    updateActionButtonIcon();
}

void ChatForm::onFriendStatusChanged(const ToxPk& friendPk, Status::Status status)
{
    // Disable call buttons if friend is offline
    assert(friendPk == f->getPublicKey());
    std::ignore = friendPk;

    headWidget->setFriendStatus(status);
    const bool online = Status::isOnline(f->getStatus());
    if (online) {
        const auto ids = MessageEditManager::getInstance().outgoingVoiceRecalls(
            core.getSelfPublicKey().toString() + f->getPublicKey().toString());
        for (const auto& id : ids) core.sendFriendRecall(f->getId(), id);
    }

    // 好友上线时，若有排队录音则自动发送
    if (online && !m_queuedVoiceFile.isEmpty()) {
        QFileInfo fi(m_queuedVoiceFile);
        if (fi.exists()) {
            core.getCoreFile()->sendFile(f->getId(), fi.fileName(), m_queuedVoiceFile, fi.size());
        }
        m_queuedVoiceFile.clear();
    }

    if (!online) {
        // Hide the "is typing" message when a friend goes offline
        setFriendTyping(false);
        // Handle the edge case when we are calling friend, who is going offline.
        CoreAV* av = core.getAv();
        if (av->isCallStarted(f)) {
            qtoxDiagnosticEvent(QStringLiteral("音视频通话"), QStringLiteral("对端离线终止"),
                QStringLiteral("通话已接通=%1，持续毫秒=%2")
                    .arg(av->isCallActive(f))
                    .arg(timeElapsed.isValid() ? timeElapsed.elapsed() : 0), 2000);
            av->cancelCall(f->getId());
            emit stopNotification();
            // 【自定义】去掉离线提示消息
            // addSystemInfoMessage(QDateTime::currentDateTime(), SystemMessageType::userWentOffline,
            //                      {f->getDisplayedName()});
        }
    }

    updateCallButtons();
    updateButtonOnlineStatus(online);

    if (settings.getStatusChangeNotificationEnabled()) {
        // 【自定义】去掉上下线提示消息，保持聊天界面干净
        // const QString fStatus = Status::getTitle(status);
        // addSystemInfoMessage(QDateTime::currentDateTime(), SystemMessageType::peerStateChange,
        //                      {f->getDisplayedName(), fStatus});
    }
}

void ChatForm::onFriendNameChanged(const QString& name)
{
    if (sender() == f) {
        setName(name);
        // 刷新头部与聊天气泡头像：无自定义头像时按新名字生成首字头像；
        // 有自定义头像则刷新真实头像。改名时如果直接换字母头像会覆盖自定义头像。
        const ToxPk& pk = f->getPublicKey();
        if (profile.loadAvatarData(pk).isEmpty()) {
            headWidget->setAvatar(generateLetterAvatar(f->getDisplayedName(), 96,
                pk.getByteArray()));
        } else {
            headWidget->setAvatar(profile.loadAvatar(pk, f->getDisplayedName()));
        }
        chatWidget->reloadMessages();
        if (f->isTyping()) setFriendTyping(true);
    }
}

void ChatForm::onStatusMessage(const QString& message)
{
    if (sender() == f) {
        setStatusMessage(message);
    }
}

void ChatForm::onAvatarChanged(const ToxPk& friendPk, const QPixmap& pic)
{
    if (friendPk != f->getPublicKey()) {
        return;
    }

    headWidget->setAvatar(pic);
    // 气泡头像由公共头像信号刷新，此处只更新聊天头部，避免重复刷新。
}

std::unique_ptr<NetCamView> ChatForm::createNetcam(bool video)
{
    qDebug() << "creating netcam";
    const uint32_t friendId = f->getId();
    std::unique_ptr<NetCamView> view =
        std::make_unique<NetCamView>(f->getPublicKey(), cameraSource, settings, style, profile, this);
    CoreAV* av = core.getAv();
    VideoSource* source = video ? av->getVideoSourceFromCall(friendId) : nullptr;
    view->setVideoEnabled(video);
    view->show(video ? source : nullptr, f->getDisplayedName());
    if (auto* owner = Widget::getInstance()) {
        view->setFriendId(friendId, owner->getRemoteControlManager());
    }
    connect(view.get(), &NetCamView::videoCallEnd, this, [this] {
        if (core.getAv()->isCallStarted(f)) core.getAv()->cancelCall(f->getId());
    });
    connect(view.get(), &NetCamView::volMuteToggle, this, &ChatForm::onVolMuteToggle);
    connect(view.get(), &NetCamView::micMuteToggle, this, &ChatForm::onMicMuteToggle);
    return view;
}

void ChatForm::dragEnterEvent(QDragEnterEvent* ev)
{
    if (ev->mimeData()->hasUrls()) {
        ev->acceptProposedAction();
    }
}

void ChatForm::dragMoveEvent(QDragMoveEvent* ev)
{
    if (ev->mimeData()->hasUrls()) {
        ev->acceptProposedAction();
    }
}

void ChatForm::dropEvent(QDropEvent* ev)
{
    if (!ev->mimeData()->hasUrls()) {
        return;
    }

    for (const QUrl& url : ev->mimeData()->urls()) {
        const QString urlString = url.toString();
        if (url.isValid() && !url.isLocalFile()
            && urlString.length() < static_cast<int>(tox_max_message_length())) {
            messageDispatcher.sendMessage(false, urlString);
        }
    }

    // Local files, including images, always wait in the shared attachment queue.
    onFilesPasted(collectLocalDropFiles(ev->mimeData()->urls()));
    ev->acceptProposedAction();
}

void ChatForm::onScreenshotClicked()
{
    doScreenshot();
    // Give the window manager a moment to open the full-screen grabber window
    QTimer::singleShot(SCREENSHOT_GRABBER_OPENING_DELAY, this, &ChatForm::hideFileMenu);
}

void ChatForm::doScreenshot()
{
    // Note: grabber is self-managed and will destroy itself when done.
    AbstractScreenshotGrabber* grabber = Platform::createScreenshotGrabber(this);
    if (grabber == nullptr) {
        grabber = new ScreenshotGrabber(this);
    }
    connect(grabber, &AbstractScreenshotGrabber::screenshotTaken, this, &ChatForm::previewImage);
    grabber->showGrabber();
}

void ChatForm::previewImage(const QPixmap& pixmap)
{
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

void ChatForm::cancelImagePreview()
{
    // 不再使用浮动缩略图，所有文件由预览面板统一管理
}

void ChatForm::sendImageFromPreview()
{
    // 不再使用浮动缩略图，所有文件在 onSendTriggered 中统一发送
}

void ChatForm::onCopyStatusMessage()
{
    // make sure to copy not truncated text directly from the friend
    const QString text = f->getStatusMessage();
    QClipboard* clipboard = QApplication::clipboard();
    if (clipboard != nullptr) {
        clipboard->setText(text, QClipboard::Clipboard);
    }
}

void ChatForm::updateMuteMicButton()
{
    const CoreAV* av = core.getAv();
    const bool active = av->isCallActive(f);
    const bool inputMuted = av->isCallInputMuted(f);
    headWidget->updateMuteMicButton(active, inputMuted);
    if (netcam) {
        netcam->updateMuteMicButton(inputMuted);
    }
}

void ChatForm::updateMuteVolButton()
{
    const CoreAV* av = core.getAv();
    const bool active = av->isCallActive(f);
    const bool outputMuted = av->isCallOutputMuted(f);
    headWidget->updateMuteVolButton(active, outputMuted);
    if (netcam) {
        netcam->updateMuteVolButton(outputMuted);
    }
}

void ChatForm::startCounter()
{
    if (callDurationTimer != nullptr) {
        return;
    }
    callDurationTimer = new QTimer();
    connect(callDurationTimer, &QTimer::timeout, this, &ChatForm::onUpdateTime);
    callDurationTimer->start(1000);
    timeElapsed.start();
    callDuration->show();
}

void ChatForm::stopCounter(bool error)
{
    if (callDurationTimer == nullptr) {
        return;
    }
    const QString dhms = secondsToDHMS(timeElapsed.elapsed() / 1000);
    const QString name = f->getDisplayedName();
    auto messageType = error ? SystemMessageType::unexpectedCallEnd : SystemMessageType::callEnd;
    // TODO: add notification once notifications are implemented

    addSystemInfoMessage(QDateTime::currentDateTime(), messageType, {name, dhms});
    callDurationTimer->stop();
    callDuration->setText("");
    callDuration->hide();

    delete callDurationTimer;
    callDurationTimer = nullptr;
}

void ChatForm::onUpdateTime()
{
    callDuration->setText(secondsToDHMS(timeElapsed.elapsed() / 1000));
    if (netcam) netcam->setCallStatus(tr("通话中 · %1").arg(callDuration->text()));
}

void ChatForm::setFriendTyping(bool isTyping_)
{
    chatWidget->setTypingNotificationSender(f->getPublicKey(), f->getDisplayedName());
    chatWidget->setTypingNotificationVisible(isTyping_);
}

void ChatForm::show(ContentLayout* contentLayout_)
{
    GenericChatForm::show(contentLayout_);
}

void ChatForm::reloadTheme()
{
    GenericChatForm::reloadTheme();
}

void ChatForm::showEvent(QShowEvent* event)
{
    GenericChatForm::showEvent(event);
    sendReadReceipts(); /* 【自定义】打开会话即已读 */
    applyChatLock();    /* 【自定义】聊天锁：重新显示时按需要求验证 */
}

void ChatForm::handleDisappearingMessage(ChatLogIdx idx)
{
    const auto& ds = settings.getDisappearingMsgSettings(f->getId());
    if (!ds.enabled)
        return;

    // 阅读后即焚：走"阅读即焚"路径（发送回执 / 对方已读 / 会话打开），不在此定时
    if (ds.afterRead)
        return;

    if (disappearingTimers.contains(idx))
        return;

    const ToxPk selfPk = core.getSelfPublicKey();
    const bool isMine = chatLog.at(idx).getSender() == selfPk;

    int delayMs = 0;
    if (ds.afterSend && isMine) {
        // 发送后即焚：发出后短暂延时再销毁，让用户看到"已发送"
        delayMs = 2000;
    } else if (ds.timerMinutes > 0) {
        // 定时销毁：对所有消息类型（文字/语音/图片/文件/系统消息）统一计时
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
}

void ChatForm::sendReadReceipts()
{
    ToxRuntime::traceControl("打开会话准备已读扫描", f->getId(),
                             int(FriendControlProtocol::kPacketId), 0, 0);

    const ToxPk friendPk = f->getPublicKey();
    const auto& ds = settings.getDisappearingMsgSettings(f->getId());
    const bool readOnceBurn = ds.enabled && ds.afterRead;
    QList<ChatLogIdx> readOnceIdx;
    const ChatLogIdx end = chatLog.getNextIdx();
    // 【自定义优化】只扫描上次结束之后的新消息，避免每次打开聊天全量遍历
    ChatLogIdx idx = lastScanEndIdx < end ? lastScanEndIdx : chatLog.getFirstIdx();
    if (idx < chatLog.getFirstIdx()) {
        idx = chatLog.getFirstIdx();
    }
    while (idx < end) {
        const ChatLogItem& item = chatLog.at(idx);
        if (item.getSender() == friendPk) {
            if (item.getContentType() == ChatLogItem::ContentType::message) {
                const QString messageId = computeMessageId(item);
                if (!sentReadReceiptIds.contains(messageId)) {
                    sentReadReceiptIds.insert(messageId);
                    core.sendFriendReadReceipt(f->getId(), messageId);
                    if (readOnceBurn && !readOnceIdx.contains(idx))
                        readOnceIdx.append(idx);
                }
            } else if (readOnceBurn && !readOnceIdx.contains(idx)) {
                readOnceIdx.append(idx);
            }
        }
        idx = ChatLogIdx(idx + 1);
    }
    lastScanEndIdx = end;
    for (ChatLogIdx ridx : readOnceIdx) {
        auto* timer = disappearingTimers.take(ridx);
        if (timer != nullptr) {
            timer->stop();
            delete timer;
        }
        chatLog.removeMessage(ridx);
    }
}

void ChatForm::hideEvent(QHideEvent* event)
{
    // 离开会话即重新锁定，下次打开需再次验证（【自定义】聊天锁）
    chatUnlocked = false;
    if (lockOverlay != nullptr) {
        lockOverlay->hide();
    }
    GenericChatForm::hideEvent(event);
}

void ChatForm::resizeEvent(QResizeEvent* event)
{
    GenericChatForm::resizeEvent(event);
    if (lockOverlay != nullptr && lockOverlay->isVisible()) {
        lockOverlay->setGeometry(rect());
        lockOverlay->raise();
    }
}

void ChatForm::buildLockOverlay()
{
    if (lockOverlay != nullptr) {
        return;
    }
    lockOverlay = new QWidget(this);
    lockOverlay->setObjectName(QStringLiteral("chatLockOverlay"));
    const QColor overlayBase = style.getColor(Style::ColorPalette::GroundBase);
    lockOverlay->setStyleSheet(QStringLiteral(
        "#chatLockOverlay { background-color: %1; }"
    ).arg(overlayBase.name()));
    auto* outerLayout = new QVBoxLayout(lockOverlay);
    outerLayout->addStretch(1);

    auto* card = new QWidget(lockOverlay);
    card->setObjectName(QStringLiteral("chatLockCard"));
    card->setStyleSheet(QStringLiteral(
        "#chatLockCard { background-color: #2b2b2b; border: 1px solid #3c3c3c; border-radius: 12px; }"
    ));
    auto* cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(40, 32, 40, 32);
    cardLayout->setSpacing(12);

    auto* lockIcon = new QLabel(QStringLiteral("\xF0\x9F\x94\x92"), card);
    lockIcon->setAlignment(Qt::AlignCenter);
    lockIcon->setStyleSheet(QStringLiteral("font-size: 44px; background: transparent;"));
    cardLayout->addWidget(lockIcon);

    auto* lockTitle = new QLabel(tr("会话已锁定"), card);
    lockTitle->setAlignment(Qt::AlignCenter);
    lockTitle->setStyleSheet(QStringLiteral(
        "font-size: 20px; font-weight: bold; color: #ffffff; background: transparent;"));
    cardLayout->addWidget(lockTitle);

    lockHintLabel = new QLabel(card);
    lockHintLabel->setAlignment(Qt::AlignCenter);
    lockHintLabel->setWordWrap(true);
    lockHintLabel->setStyleSheet(QStringLiteral(
        "font-size: 13px; color: #b0b0b0; background: transparent;"));
    cardLayout->addWidget(lockHintLabel);

    lockPasswordEdit = new QLineEdit(card);
    lockPasswordEdit->setEchoMode(QLineEdit::Password);
    lockPasswordEdit->setPlaceholderText(tr("输入会话锁密码"));
    lockPasswordEdit->setFixedWidth(280);
    lockPasswordEdit->setStyleSheet(QStringLiteral(
        "QLineEdit {"
        "  background-color: #1c1c1c; border: 1px solid #3c3c3c; border-radius: 8px;"
        "  padding: 8px 12px; color: #ffffff; font-size: 14px;"
        "}"));
    cardLayout->addWidget(lockPasswordEdit, 0, Qt::AlignHCenter);

    lockUnlockBtn = new QPushButton(tr("解锁"), card);
    lockUnlockBtn->setCursor(Qt::PointingHandCursor);
    lockUnlockBtn->setFixedWidth(280);
    lockUnlockBtn->setStyleSheet(QStringLiteral(
        "QPushButton {"
        "  background-color: #5aa0ff; color: #ffffff; border: none; border-radius: 8px;"
        "  padding: 8px 12px; font-size: 14px; font-weight: bold;"
        "}"
        "QPushButton:hover { background-color: #6faeff; }"
    ));
    cardLayout->addWidget(lockUnlockBtn, 0, Qt::AlignHCenter);

    auto unlockFunctor = [this] {
        const QString password = lockPasswordEdit->text();
        if (settings.checkChatLockPassword(f->getPublicKey(), password)) {
            chatUnlocked = true;
            lockPasswordEdit->clear();
            lockOverlay->hide();
            msgEdit->requestInputFocus();
        } else {
            lockPasswordEdit->clear();
            if (ChatTextEdit::canFocusInWindow(lockPasswordEdit)) lockPasswordEdit->setFocus();
            lockHintLabel->setText(tr("密码错误，请重试。"));
        }
    };
    connect(lockUnlockBtn, &QPushButton::clicked, this, unlockFunctor);
    connect(lockPasswordEdit, &QLineEdit::returnPressed, this, unlockFunctor);

    outerLayout->addWidget(card, 0, Qt::AlignHCenter);
    outerLayout->addStretch(2);

    lockOverlay->hide();
}

void ChatForm::applyChatLock()
{
    if (lockOverlay == nullptr) {
        return;
    }
    const bool needLock =
        settings.getChatLockEnabled(f->getPublicKey()) && !chatUnlocked;
    if (needLock) {
            lockHintLabel->setText(tr(
                "输入密码以查看此会话的内容。"));
        lockPasswordEdit->clear();
        lockOverlay->setGeometry(rect());
        lockOverlay->show();
        lockOverlay->raise();
        if (ChatTextEdit::canFocusInWindow(lockPasswordEdit)) lockPasswordEdit->setFocus();
    } else {
        lockOverlay->hide();
    }
}

void ChatForm::retranslateUi()
{
    copyStatusAction->setText(tr("复制"));

    updateMuteMicButton();
    updateMuteVolButton();

    if (netcam) {
        netcam->setShowMessages(chatWidget->isVisible());
    }
}

void ChatForm::showNetcam(bool video)
{
    if (!netcam) {
        netcam = createNetcam(video);
        connect(netcam.get(), &NetCamView::detachRequested, this, &ChatForm::onDetachRequested);
    }
    netcam->setVideoEnabled(video);
    netcam->setSource(video ? core.getAv()->getVideoSourceFromCall(f->getId()) : nullptr);
    if (!videoWindow) netcam->attachToChat(contentLayout->parentWidget());
}

void ChatForm::hideNetcam()
{
    if (videoWindow) {
        videoWindow->disconnect();
        if (netcam) netcam->setParent(this);
        videoWindow.reset();
    }

    if (!netcam) {
        return;
    }

    netcam->close();
    netcam->hide();
    netcam.reset();
}

void ChatForm::onDetachRequested()
{
    if (!netcam || videoWindow)
        return;


    // 由 VideoWindow 构造时自动接管 netcam（layout->addWidget 会触发 reparent）
    QWidget* mainWin = Widget::getInstance();
    videoWindow = std::make_unique<VideoWindow>(netcam.get(), mainWin, nullptr);
    connect(videoWindow.get(), &VideoWindow::mergeBackRequested, this, &ChatForm::onMergeBackRequested, Qt::QueuedConnection);

    // reparent 触发了 hide() → setSource(nullptr)，重新连上视频源
    CoreAV* av = core.getAv();
    VideoSource* source = av->getVideoSourceFromCall(f->getId());
    if (source) {
        netcam->setSource(source);
    }

    videoWindow->show();
}

void ChatForm::onMergeBackRequested()
{
    if (!videoWindow)
        return;

    netcam->setDetached(false);
    netcam->setParent(this);  // reparent 会触发 hide() → 清掉视频源
    videoWindow->disconnect();  // 断开信号，防止 closeEvent 递归回调
    videoWindow->close();
    videoWindow.reset();

    netcam->attachToChat(contentLayout->parentWidget());

    // 重新连接视频源
    CoreAV* av = core.getAv();
    VideoSource* source = av->getVideoSourceFromCall(f->getId());
    if (source) {
        netcam->setSource(source);
        netcam->setTitle(f->getDisplayedName());
    }
    netcam->QWidget::show();


}

void ChatForm::onSplitterMoved(int pos, int index)
{
    std::ignore = pos;
    std::ignore = index;
}

bool ChatForm::validateEditContentLength(const QString& newContent)
{
    if (Core::canSendFriendEdit(newContent)) {
        return true;
    }
    messageBoxManager.showWarning(
        tr("无法编辑消息"),
        tr("编辑后的内容超出单条控制包上限（%1 字节），请精简后再发送。")
            .arg(Core::maxFriendEditBytes()));
    return false;
}
