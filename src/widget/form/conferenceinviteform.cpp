/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2015-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "conferenceinviteform.h"
#include "src/widget/form/group/groupcreatedialog.h"

#include "src/core/core.h"
#include "src/model/conferenceinvite.h"
#include "src/persistence/settings.h"
#include "src/widget/contentlayout.h"
#include "src/widget/form/conferenceinvitewidget.h"
#include "src/widget/style.h"
#include "src/widget/translator.h"

#include <QColor>
#include <QDateTime>
#include <QDebug>
#include <QGroupBox>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalMapper>
#include <QVBoxLayout>
#include <QWindow>

#include <algorithm>
#include <tox/tox.h>

/**
 * @class ConferenceInviteForm
 *
 * @brief This form contains all conference invites you received
 */

ConferenceInviteForm::ConferenceInviteForm(Settings& settings_, Style& style_, Core& core_)
    : headWidget(new QWidget(this))
    , headLabel(new QLabel(this))
    , createButton(new QPushButton(this))
    , inviteBox(new QGroupBox(this))
    , scroll(new QScrollArea(this))
    , settings{settings_}
    , style{style_}
    , core{core_}
{
    auto* layout = new QVBoxLayout(this);
    connect(createButton, &QPushButton::clicked, this, [this]() {
        qDebug() << "[GrpLog] inviteWindow 发起创建群聊 (创建按钮)";
        /* 弹出建群对话框收集隐私类型/密码/人数上限，不再直接建公开群 */
        Group::CreateOptions options;
        if (!Group::NewGroupDialog::run(this, options)) {
            return;
        }
        emit conferenceCreate(options.privacy, options.password, options.peerLimit, options.name);
    });

    reloadTheme();
    connect(&style, &Style::themeReload, this, &ConferenceInviteForm::reloadTheme);

    auto* innerWidget = new QWidget(scroll);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setAutoFillBackground(false);
    scroll->viewport()->setAutoFillBackground(false);
    innerWidget->setAutoFillBackground(false);
    scroll->setStyleSheet(QStringLiteral("QScrollArea, QScrollArea > QWidget, QScrollArea > QWidget > QWidget { background: transparent; border: none; }"));
    innerWidget->setLayout(new QVBoxLayout());
    innerWidget->layout()->setAlignment(Qt::AlignTop);
    scroll->setWidget(innerWidget);
    scroll->setWidgetResizable(true);

    auto* inviteLayout = new QVBoxLayout(inviteBox);
    inviteLayout->addWidget(scroll);

    layout->addWidget(createButton);
    layout->addWidget(inviteBox);

    auto* headLayout = new QHBoxLayout(headWidget);
    headLayout->addWidget(headLabel);

    retranslateUi();
    Translator::registerHandler([this] { retranslateUi(); }, this);
}

ConferenceInviteForm::~ConferenceInviteForm()
{
    Translator::unregister(this);
}

/**
 * @brief Detects that form is shown
 * @return True if form is visible
 */
bool ConferenceInviteForm::isShown() const
{
    const bool result = isVisible();
    if (result) {
        headWidget->window()->windowHandle()->alert(0);
    }
    return result;
}

/**
 * @brief Shows the form
 * @param contentLayout Main layout that contains all components of the form
 */
void ConferenceInviteForm::show(ContentLayout* contentLayout)
{
    contentLayout->mainContent->layout()->addWidget(this);
    contentLayout->mainHead->layout()->addWidget(headWidget);
    QWidget::show();
    headWidget->show();
}

/**
 * @brief Adds conference invite
 * @param inviteInfo Object which contains info about conference invitation
 * @return true if notification is needed, false otherwise
 */
bool ConferenceInviteForm::addConferenceInvite(const ConferenceInvite& inviteInfo)
{
    // 【自定义】邀请接收打点：谁的邀请、群 cookie、是新收到还是重复替换
    const bool isRepeat = std::any_of(invites.begin(), invites.end(),
                                      [&inviteInfo](const ConferenceInviteWidget* w) {
                                          return w->getInviteInfo().getInvite()
                                                     == inviteInfo.getInvite()
                                              && w->getInviteInfo().getFriendId()
                                                     == inviteInfo.getFriendId();
                                      });
    qDebug().nospace() << "[GrpLog] inviteWindow 收到群邀请 friendID="
                       << inviteInfo.getFriendId()
                       << " isRepeat=" << (isRepeat ? "替换旧邀请" : "新邀请");
    // 【自定义修复】同一群的 invite cookie 对同一好友永远相同（=chatId），
    // 原"相同 inviteData 则丢弃"逻辑会导致第二次邀请被静默吞掉。
    // 改为：有旧 widget 则替换更新（显示最新邀请时间戳），允许重复邀请直到好友入群。
    for (int i = 0; i < invites.size(); ++i) {
        ConferenceInviteWidget* existing = invites[i];
        if (existing->getInviteInfo().getInvite() == inviteInfo.getInvite()
            && existing->getInviteInfo().getFriendId() == inviteInfo.getFriendId()) {
            // 移除旧 widget，下方会新建
            existing->deleteLater();
            scroll->widget()->layout()->removeWidget(existing);
            invites.removeAt(i);
            break;
        }
    }

    auto* widget = new ConferenceInviteWidget(this, inviteInfo, settings, core);
    scroll->widget()->layout()->addWidget(widget);
    invites.append(widget);
    connect(widget, &ConferenceInviteWidget::accepted, this,
            [this](const ConferenceInvite& inviteInfo_) {
                qDebug() << "[GrpLog] inviteWindow 接受邀请 friendID=" << inviteInfo_.getFriendId();
                deleteInviteWidget(inviteInfo_);
                emit conferenceInviteAccepted(inviteInfo_);
            });

    connect(widget, &ConferenceInviteWidget::rejected, this,
            [this](const ConferenceInvite& inviteInfo_) {
                qDebug() << "[GrpLog] inviteWindow 拒绝邀请 friendID=" << inviteInfo_.getFriendId();
                deleteInviteWidget(inviteInfo_);
            });
    if (isVisible()) {
        emit conferenceInvitesSeen();
        return false;
    }
    return true;
}

void ConferenceInviteForm::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    emit conferenceInvitesSeen();
}

/**
 * @brief Deletes accepted/declined conference invite widget
 * @param inviteInfo Invite information of accepted/declined widget
 */
void ConferenceInviteForm::deleteInviteWidget(const ConferenceInvite& inviteInfo)
{
    auto deletingWidget =
        std::find_if(invites.begin(), invites.end(), [=](const ConferenceInviteWidget* widget) {
            return inviteInfo == widget->getInviteInfo();
        });
    if (deletingWidget == invites.end()) return;
    (*deletingWidget)->deleteLater();
    scroll->widget()->layout()->removeWidget(*deletingWidget);
    invites.erase(deletingWidget);
}

void ConferenceInviteForm::retranslateUi()
{
    headLabel->setText(tr("群聊"));
    if (createButton != nullptr) {
        createButton->setText(tr("创建新群聊"));
    }
    inviteBox->setTitle(tr("群聊邀请"));
    for (ConferenceInviteWidget* invite : invites) {
        invite->retranslateUi();
    }
}

void ConferenceInviteForm::reloadTheme()
{
    Style::setPageHeadingFont(headLabel);
    Style::setScaledFont(inviteBox, Style::getFont(Style::Font::MediumBold));
    // 深色主题：「创建新群聊」按钮用设置页开关按钮同款蓝；浅色主题保持原来的绿
    const QColor green = style.accentOrOriginal(Style::ColorPalette::TransferGood);
    const QColor hover = green.lighter(112);
    const QColor pressed = green.darker(145);
    createButton->setStyleSheet(QStringLiteral(
        "QPushButton {"
        "  background-color: %1; color: #ffffff; border: none; border-radius: 6px;"
        "  padding: 4px 32px; font-size: 14px; font-weight: bold;"
        "}"
        "QPushButton:hover { background-color: %2; }"
        "QPushButton:pressed { background-color: %3; }"
    ).arg(green.name(), hover.name(), pressed.name()));
    if (layout()) Style::scaleUiTree(this);
    Style::setPageHeadingFont(inviteBox);
}
