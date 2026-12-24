/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2017-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "chatformheader.h"
#ifdef Q_OS_ANDROID
#include "src/widget/mobile/mobilenavigationbutton.h"
#include "src/widget/mobilepalette.h"
#include "src/widget/widget.h"
#endif
#include "src/widget/tool/chatcontrolappearance.h"

#include "src/widget/maskablepixmapwidget.h"
#include "src/widget/style.h"
#include "src/widget/tool/callconfirmwidget.h"

#include <QPainter>
#include "src/widget/tool/croppinglabel.h"
#include "src/widget/translator.h"

#include <QDebug>
#include <QHBoxLayout>
#include <QPushButton>
#include <QStyle>
#include <QTextDocument>
#include <QToolButton>

#include <memory>

namespace {
const QSize AVATAR_SIZE{40, 40};
const short HEAD_LAYOUT_SPACING = 6;
const short MIC_BUTTONS_LAYOUT_SPACING = 4;
const short BUTTONS_LAYOUT_HOR_SPACING = 4;

const QString STYLE_PATH = QStringLiteral("chatForm/buttons.qss");

const QString STATE_NAME[] = {
    QStringLiteral("gray"),   //
    QStringLiteral("green"),  //
    QStringLiteral("red"),    //
    QStringLiteral("yellow"), //
    QStringLiteral("yellow"), //
};

template <class T, class Fun>
QPushButton* createButton(const QString& name, T* self, Fun onClickSlot, Settings& settings, Style& style)
{
    QPushButton* btn = (name == QStringLiteral("searchButton") || name == QStringLiteral("callButton")
                        || name == QStringLiteral("videoButton"))
        ? new ChatControlAppearance::OutlineButton() : new QPushButton();
    btn->setAttribute(Qt::WA_LayoutUsesWidgetRect);
    btn->setObjectName(name);
    btn->setStyleSheet(style.getStylesheet(STYLE_PATH, settings));
    QObject::connect(btn, &QPushButton::clicked, self, onClickSlot);
    return btn;
}

template <class State>
void setStateName(QAbstractButton* btn, State state)
{
    // 根据枚举序号设置按钮状态：0=Disabled(禁用+灰色), 1=Available(绿色), 2=InCall(红色)
    const int index = static_cast<int>(state);
    btn->setProperty("state", STATE_NAME[index]);
    btn->setEnabled(index != 0);
}

} // namespace

ChatFormHeader::ChatFormHeader(Settings& settings_, Style& style_, QWidget* parent)
    : QWidget(parent)
    , mode{Mode::AV}
    , callState{CallButtonState::Disabled}
    , videoState{CallButtonState::Disabled}
    , volState{ToolButtonState::Disabled}
    , micState{ToolButtonState::Disabled}
    , settings{settings_}
    , style{style_}
{
    auto* headLayout = new QHBoxLayout();
    headLayout->setSpacing(4);
    headLayout->setContentsMargins(4, 6, 16, 6);
    avatar = new MaskablePixmapWidget(this, AVATAR_SIZE, ":/img/avatar_mask.svg");
    avatar->setObjectName("avatar");
    avatar->setClickable(true);
    connect(avatar, &MaskablePixmapWidget::clicked, this, &ChatFormHeader::avatarClicked);

    nameLabel = new CroppingLabel();
    nameLabel->setObjectName("nameLabel");
    nameLabel->setMinimumHeight(Style::getFont(Style::Font::Medium).pixelSize() + 4);
    // 【自定义】头部名称只做展示，不再就地编辑；改名请进入好友/群组详情页
    nameLabel->setTextFormat(Qt::PlainText);

    nameLine = new QHBoxLayout();
    nameLine->setSpacing(3);
    nameLine->addWidget(nameLabel);
    nameLine->addStretch();

    headTextLayout = new QVBoxLayout();
    headTextLayout->setContentsMargins(0, 0, 0, 0);
    headTextLayout->setSpacing(6);
    headTextLayout->addLayout(nameLine);

    callButton = createButton("callButton", this, &ChatFormHeader::callTriggered, settings, style);
    videoButton =
        createButton("videoButton", this, &ChatFormHeader::videoCallTriggered, settings, style);
    micButton = createButton("micButton", this, &ChatFormHeader::micMuteToggle, settings, style);
    volButton = createButton("volButton", this, &ChatFormHeader::volMuteToggle, settings, style);
    micButton->hide();
    micButton->setFixedSize(0, 0);
    volButton->hide();
    volButton->setFixedSize(0, 0);

    searchButton = new ChatControlAppearance::OutlineButton();
    searchButton->setObjectName("searchButton");
    searchButton->setToolTip(tr("搜索"));
    searchButton->setFixedSize(28, 28);
    searchButton->setFlat(true);
    searchButton->setIcon(QIcon(style.getImagePath(QStringLiteral("chatForm/searchButton.svg"), settings)));
    searchButton->setIconSize(QSize(22, 22));
    searchButton->setAttribute(Qt::WA_LayoutUsesWidgetRect);
    connect(searchButton, &QPushButton::clicked, this, &ChatFormHeader::searchTriggered);

    auto* callBtnLayout = new QHBoxLayout();
    callBtnLayout->setSpacing(14);
    callBtnLayout->addWidget(callButton);
    callBtnLayout->addWidget(videoButton);

    auto* buttonsLayout = new QHBoxLayout();
    buttonsLayout->setSpacing(14);
    buttonsLayout->addWidget(searchButton);
    buttonsLayout->addLayout(callBtnLayout);

    #ifdef Q_OS_ANDROID
    auto* back = new MobileNavigationButton(this);
    back->setAccessibleName(tr("返回"));
    back->foreground = MobilePalette::palette(style).color(QPalette::Text);
    connect(back, &QPushButton::clicked, this, [] { if(auto* window=Widget::getInstance()) window->onMobileBackClicked(); });
    style.connectThemeReload(back, [back,this] {back->foreground=MobilePalette::palette(style).color(QPalette::Text);back->update();});
    headLayout->addWidget(back,0,Qt::AlignVCenter);
#endif
    headLayout->addWidget(avatar, 0, Qt::AlignVCenter);
    headLayout->addSpacing(HEAD_LAYOUT_SPACING);
    // 名称区占满剩余宽度：否则名字/改名输入框只得到裁剪后的最小宽度，长字被截断
    headLayout->addLayout(headTextLayout, 1);
    headLayout->addLayout(buttonsLayout);

    setLayout(headLayout);

    reloadTheme();
    Translator::registerHandler([this] { retranslateUi(); }, this);

    style.connectThemeReload(this, [this] { reloadTheme(); });
}

ChatFormHeader::~ChatFormHeader() = default;

void ChatFormHeader::setName(const QString& newName)
{
    if (!property("qtoxFriendStatus").isValid()) nameLabel->setText(newName);
    avatar->setToolTip(newName);
    // 【自定义】纯文本提示，交给全局折行过滤器 → 横排长条，避免无空格中文竖排窄条
    const QString tip = newName.simplified();
    nameLabel->setToolTip(property("qtoxFriendStatus").isValid()
        ? Status::getTitle(static_cast<Status::Status>(property("qtoxFriendStatus").toInt())) : tip);
}

void ChatFormHeader::setFriendStatus(Status::Status status)
{
    setProperty("qtoxFriendStatus", static_cast<int>(status));
    nameLabel->setText(Status::getTitle(status));
    nameLabel->setToolTip(Status::getTitle(status));
    avatar->setStatusIndicator(status);
}

void ChatFormHeader::setMode(ChatFormHeader::Mode mode_)
{
    mode = mode_;
    if (mode == Mode::None) {
        callButton->hide();
        videoButton->hide();
        volButton->hide();
        micButton->hide();
    }
    updateButtonsView();
}

void ChatFormHeader::setGroupChat(bool group)
{
    isGroupChat = group;
    if (!group) groupVoiceCallAvailable = false;
    updateButtonsView();
}

void ChatFormHeader::setGroupVoiceCallAvailable(bool available)
{
    isGroupChat = true;
    groupVoiceCallAvailable = available;
    callButtonsForcedDisabled = false;
    if (callState != CallButtonState::InCall) {
        callState = available ? CallButtonState::Available : CallButtonState::Disabled;
    }
    videoState = CallButtonState::Disabled;
    updateButtonsView();
}

void ChatFormHeader::setGroupVoiceCallActive(bool active)
{
    if (!isGroupChat || callButtonsForcedDisabled) return;
    callState = active ? CallButtonState::InCall
                       : (groupVoiceCallAvailable ? CallButtonState::Available : CallButtonState::Disabled);
    updateButtonsView();
}

void ChatFormHeader::retranslateUi()
{
    if (property("qtoxFriendStatus").isValid())
        setFriendStatus(static_cast<Status::Status>(property("qtoxFriendStatus").toInt()));
    // 【修复】tooltip 必须在运行时逐次调用 tr()：若用文件级静态数组，
    // 会在 main() 前（翻译加载前）被求值并永久锁定为英文
    const auto callTip = [this](CallButtonState s) -> QString {
        switch (s) {
        case CallButtonState::Disabled:
            return tr("无法开始音频通话");
        case CallButtonState::Available:
            return tr("开始音频通话");
        case CallButtonState::InCall:
            return tr("结束音频通话");
        case CallButtonState::Outgoing:
            return tr("取消音频通话");
        case CallButtonState::Incoming:
            return tr("接听音频通话");
        }
        return QString();
    };
    const auto videoTip = [this](CallButtonState s) -> QString {
        switch (s) {
        case CallButtonState::Disabled:
            return tr("无法开始视频通话");
        case CallButtonState::Available:
            return tr("开始视频通话");
        case CallButtonState::InCall:
            return tr("结束视频通话");
        case CallButtonState::Outgoing:
            return tr("取消视频通话");
        case CallButtonState::Incoming:
            return tr("接听视频通话");
        }
        return QString();
    };
    const auto volTip = [this](ToolButtonState s) -> QString {
        switch (s) {
        case ToolButtonState::Disabled:
            return tr("仅通话中可静音");
        case ToolButtonState::Off:
            return tr("静音通话");
        case ToolButtonState::On:
            return tr("取消静音");
        }
        return QString();
    };
    const auto micTip = [this](ToolButtonState s) -> QString {
        switch (s) {
        case ToolButtonState::Disabled:
            return tr("仅通话中可静音麦克风");
        case ToolButtonState::Off:
            return tr("静音麦克风");
        case ToolButtonState::On:
            return tr("取消静音麦克风");
        }
        return QString();
    };

    callButton->setToolTip(callTip(callState));
    videoButton->setToolTip(videoTip(videoState));
    micButton->setToolTip(micTip(micState));
    volButton->setToolTip(volTip(volState));
}

void ChatFormHeader::updateButtonsView()
{
    setStateName(callButton, callState);
    setStateName(videoButton, videoState);
    setStateName(micButton, micState);
    setStateName(volButton, volState);
    retranslateUi();
    // 强制每个按钮重新应用 stylesheet，确保 state 属性变化后样式立刻生效
    const QString qss = style.getStylesheet(STYLE_PATH, settings);
    micButton->setStyleSheet(qss);
    volButton->setStyleSheet(qss);

    const QColor normalColor = (isGroupChat || peerOnline)
        ? style.controlAccent(Style::ColorPalette::Action) : QColor("#888888");
    auto callColor = [&](CallButtonState state) {
        if(state == CallButtonState::InCall) return style.getColor(Style::ColorPalette::TransferBad);
        if(state == CallButtonState::Outgoing || state == CallButtonState::Incoming)
            return style.getColor(Style::ColorPalette::Yellow);
        return normalColor;
    };
    // 只绘制一份图标，清除所有状态及悬停状态的旧背景图，避免叠出双边。
    for(auto* button : {searchButton,callButton,videoButton}) {
        const QString selector=QStringLiteral("QAbstractButton#%1").arg(button->objectName());
        QString clear;
        for(const QString& state : {QString(),QStringLiteral(":hover"),QStringLiteral("[state=\"gray\"]"),
            QStringLiteral("[state=\"red\"]"),QStringLiteral("[state=\"yellow\"]")})
            clear += selector+state+QStringLiteral(" { background-image:none; border-image:none; border:none; padding:0px; }");
        button->setStyleSheet(qss+clear);
    }
    ChatControlAppearance::applyOutline(searchButton,ChatControlAppearance::OutlineIcon::Search,normalColor);
    ChatControlAppearance::applyOutline(callButton,ChatControlAppearance::OutlineIcon::Audio,callColor(callState));
    ChatControlAppearance::applyOutline(videoButton,ChatControlAppearance::OutlineIcon::Video,callColor(videoState));
    callButton->setVisible((mode & Mode::Audio) != 0);
    // 群组当前只实现共享语音房间，不展示尚未具备链路的群视频入口。
    videoButton->setVisible(!isGroupChat && (mode & Mode::Video) != 0);
}

void ChatFormHeader::showOutgoingCall(bool video)
{
    CallButtonState& state = video ? videoState : callState;
    state = CallButtonState::Outgoing;
    updateButtonsView();
}

void ChatFormHeader::createCallConfirm(bool video)
{
    QWidget* btn = video ? videoButton : callButton;
    callConfirm = std::make_unique<CallConfirmWidget>(settings, style, btn);
    connect(callConfirm.get(), &CallConfirmWidget::accepted, this, &ChatFormHeader::callAccepted);
    connect(callConfirm.get(), &CallConfirmWidget::rejected, this, &ChatFormHeader::callRejected);
}

void ChatFormHeader::showCallConfirm()
{
    if (callConfirm && !callConfirm->isVisible())
        callConfirm->show();
}

void ChatFormHeader::removeCallConfirm()
{
    callConfirm.reset(nullptr);
}

void ChatFormHeader::forceCallButtonsDisabled()
{
    // 【自定义修改】群组不支持通话：把三个按钮固定为灰色禁用态，并置位阻止后续变绿
    callButtonsForcedDisabled = true;
    callState = CallButtonState::Disabled;
    videoState = CallButtonState::Disabled;
    micState = ToolButtonState::Disabled;
    volState = ToolButtonState::Disabled;
    updateButtonsView();
}

void ChatFormHeader::updateCallButtons(bool online, bool audio, bool video)
{
    peerOnline = online;
    // 【自定义修改】被强制禁用后忽略一切状态刷新，保持灰色
    if (callButtonsForcedDisabled) {
        updateButtonsView();
        return;
    }
    if (isGroupChat) {
        if (callState != CallButtonState::InCall) {
            callState = groupVoiceCallAvailable ? CallButtonState::Available : CallButtonState::Disabled;
        }
        videoState = CallButtonState::Disabled;
        updateButtonsView();
        return;
    }
    // 通话按钮状态机：离线→灰色禁用，在线空闲→绿色可用，通话中→红色
    // Outgoing（黄色/呼叫中）/ Incoming（黄色/被呼叫）仅在通话未建立时保留，通话建立后允许覆盖
    const bool audioAvailable = online && ((mode & Mode::Audio) != 0);
    const bool videoAvailable = online && ((mode & Mode::Video) != 0);

    // 音频按钮：视频通话中→绿色可用，音频通话中→红色，否则→绿色
    if (video) {
        callState = CallButtonState::Available;
    } else if (audio) {
        callState = CallButtonState::InCall;
    } else if (!audioAvailable) {
        callState = CallButtonState::Disabled;
    } else if (callState != CallButtonState::Outgoing && callState != CallButtonState::Incoming) {
        callState = CallButtonState::Available;
    }

    // 视频按钮：视频通话中→红色，否则→绿色/灰色
    if (video) {
        videoState = CallButtonState::InCall;
    } else if (!videoAvailable) {
        videoState = CallButtonState::Disabled;
    } else if (videoState != CallButtonState::Outgoing && videoState != CallButtonState::Incoming) {
        videoState = CallButtonState::Available;
    }

    updateButtonsView();
}

void ChatFormHeader::resetCallButtons()
{
    // 【修复】通话结束（拒接/取消/超时/挂断）后复位黄色呼叫中状态，使按钮恢复绿色
    if (callButtonsForcedDisabled) {
        return;
    }
    if (callState == CallButtonState::Outgoing || callState == CallButtonState::Incoming) {
        callState = CallButtonState::Available;
    }
    if (videoState == CallButtonState::Outgoing || videoState == CallButtonState::Incoming) {
        videoState = CallButtonState::Available;
    }
    updateButtonsView();
}

void ChatFormHeader::updateMuteMicButton(bool active, bool inputMuted)
{
    if (callButtonsForcedDisabled) {
        return;
    }
    micButton->setEnabled(active);
    if (active) {
        micState = inputMuted ? ToolButtonState::On : ToolButtonState::Off;
    } else {
        micState = ToolButtonState::Disabled;
    }

    updateButtonsView();
}

void ChatFormHeader::updateMuteVolButton(bool active, bool outputMuted)
{
    if (callButtonsForcedDisabled) {
        return;
    }
    volButton->setEnabled(active);
    if (active) {
        volState = outputMuted ? ToolButtonState::On : ToolButtonState::Off;
    } else {
        volState = ToolButtonState::Disabled;
    }

    updateButtonsView();
}

void ChatFormHeader::setAvatar(const QPixmap& img)
{
    avatar->setPixmap(img);
}

QSize ChatFormHeader::getAvatarSize() const
{
    return QSize{avatar->width(), avatar->height()};
}

MaskablePixmapWidget* ChatFormHeader::getAvatar() const
{
    return avatar;
}

void ChatFormHeader::reloadTheme()
{
    setStyleSheet(style.getStylesheet("chatArea/chatHead.qss", settings)
                  + "\n" + style.getStylesheet(STYLE_PATH, settings));
    const qreal scale = Style::uiScaleFactor();
    avatar->setSize(QSize(qRound(AVATAR_SIZE.width() * scale), qRound(AVATAR_SIZE.height() * scale)));
    nameLabel->setMinimumHeight(Style::getFont(Style::Font::Medium).pixelSize() + qRound(4 * scale));
    Style::ensureReadableControls(this);
    updateButtonsView();
}

void ChatFormHeader::addWidget(QWidget* widget, int stretch, Qt::Alignment alignment)
{
    headTextLayout->addWidget(widget, stretch, alignment);
}

void ChatFormHeader::addLayout(QLayout* layout)
{
    headTextLayout->addLayout(layout);
}

void ChatFormHeader::addStretch()
{
    headTextLayout->addStretch();
}
