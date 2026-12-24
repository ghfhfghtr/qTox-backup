/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2017-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QWidget>
#include "src/model/status.h"

#include <memory>

class MaskablePixmapWidget;
class QVBoxLayout;
class QHBoxLayout;
class CroppingLabel;
class QPushButton;
class QToolButton;
class CallConfirmWidget;
class QLabel;
class Settings;
class Style;

class ChatFormHeader : public QWidget
{
    Q_OBJECT
public:
    enum class CallButtonState
    {
        Disabled = 0,  // Grey
        Available = 1, // Green
        InCall = 2,    // Red
        Outgoing = 3,  // Yellow
        Incoming = 4,  // Yellow
    };
    enum class ToolButtonState
    {
        Disabled = 0, // Grey
        Off = 1,      // Green
        On = 2,       // Red
    };
    enum Mode
    {
        None = 0,
        Audio = 1,
        Video = 2,
        AV = Audio | Video
    };

    ChatFormHeader(Settings& settings, Style& style, QWidget* parent = nullptr);
    ~ChatFormHeader() override;

    void setName(const QString& newName);
    void setFriendStatus(Status::Status status);
    void setMode(Mode mode_);

    void showOutgoingCall(bool video);
    void createCallConfirm(bool video);
    void showCallConfirm();
    void removeCallConfirm();

    void updateCallButtons(bool online, bool audio, bool video = false);
    void updateMuteMicButton(bool active, bool inputMuted);
    void updateMuteVolButton(bool active, bool outputMuted);
    // 【修复】通话结束（拒接/取消/超时/挂断）后复位 Outgoing/Incoming 黄色状态为 Available 绿色，
    // 避免按钮在从未接通的呼叫结束后卡在黄色。
    void resetCallButtons();
    // 【自定义修改】强制将通话/麦克风/音量按钮置为灰色禁用态（用于群组不支持通话时），
    // 置位后所有 updateCallButtons/updateMute* 调用都不会再把按钮变回绿色。
    void forceCallButtonsDisabled();
    void setGroupChat(bool group);
    void setGroupVoiceCallAvailable(bool available);
    // 群组通话没有单个对端在线状态：空闲保持主题色，本机加入后才显示挂断色。
    void setGroupVoiceCallActive(bool active);

    void setAvatar(const QPixmap& img);
    QSize getAvatarSize() const;
    MaskablePixmapWidget* getAvatar() const;

    // TODO: Remove
    void addWidget(QWidget* widget, int stretch = 0, Qt::Alignment alignment = Qt::Alignment());
    void addLayout(QLayout* layout);
    void addStretch();

public slots:
    void reloadTheme();

signals:
    void callTriggered();
    void videoCallTriggered();
    void micMuteToggle();
    void volMuteToggle();

    void avatarClicked();  // 头像点击信号
    void searchTriggered();  // 搜索按钮点击

    void callAccepted();
    void callRejected();

private slots:
    void retranslateUi();
    void updateButtonsView();

private:
    Mode mode;
    MaskablePixmapWidget* avatar;
    QVBoxLayout* headTextLayout;
    QHBoxLayout* nameLine;
    CroppingLabel* nameLabel;

    QPushButton* callButton;
    QPushButton* videoButton;
    QPushButton* volButton;
    QPushButton* micButton;
    QPushButton* searchButton;

    CallButtonState callState;
    CallButtonState videoState;
    ToolButtonState volState;
    ToolButtonState micState;
    bool callButtonsForcedDisabled = false; // 【自定义修改】true 时通话按钮恒为灰色禁用
    bool isGroupChat = false;
    bool groupVoiceCallAvailable = false;
    bool peerOnline = false; // 好友在线状态独立于通话按钮是否可用

    std::unique_ptr<CallConfirmWidget> callConfirm;
    Settings& settings;
    Style& style;
};
