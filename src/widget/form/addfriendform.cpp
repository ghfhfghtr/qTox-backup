/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "addfriendform.h"
#ifdef Q_OS_ANDROID
#include "src/widget/mobile/mobileqrscanner.h"
#endif

#include "src/core/core.h"
#include "src/nexus.h"
#include "src/persistence/settings.h"
#include "src/widget/contentlayout.h"
#include "src/widget/style.h"
#include "src/widget/tool/croppinglabel.h"
#include "src/widget/tool/imessageboxmanager.h"
#include "src/widget/translator.h"

#include <QApplication>
#include <QClipboard>
#include <QColor>
#include <QFont>
#include <QScrollArea>
#include <QScrollBar>
#include <QWindow>

namespace {
QString getToxId(const QString& id)
{
    const QString toxUriPrefix{"tox:"};
    QString strippedId = id.trimmed();
    if (strippedId.startsWith(toxUriPrefix)) {
        strippedId.remove(0, toxUriPrefix.length());
    }
    return strippedId;
}

bool checkIsValidId(const QString& id)
{
    return ToxId::isToxId(id);
}
} // namespace

/**
 * @var QString AddFriendForm::lastUsername
 * @brief Cached username so we can retranslate the invite message
 */

AddFriendForm::AddFriendForm(ToxId ownId_, Settings& settings_, Style& style_,
                             IMessageBoxManager& messageBoxManager_, Core& core_)
    : ownId{std::move(ownId_)}
    , settings{settings_}
    , style{style_}
    , messageBoxManager{messageBoxManager_}
    , core{core_}
{
    page = new QScrollArea;
    page->setWidgetResizable(true);
    page->setFrameShape(QFrame::NoFrame);
    main = new QWidget;
    page->setWidget(main);
    head = new QWidget();
    QFont bold;
    bold.setBold(true);
    headLabel.setFont(bold);
    toxIdLabel.setTextFormat(Qt::RichText);

    main->setLayout(&layout);
    sendButton.setObjectName(QStringLiteral("friendRequestSendButton"));
    toxId.setObjectName(QStringLiteral("friendRequestToxId"));
    message.setObjectName(QStringLiteral("friendRequestMessage"));
    layout.addWidget(&sendButton);
#ifdef Q_OS_ANDROID
    auto* scan=new QPushButton(tr("扫一扫"),main);layout.addWidget(scan);
    connect(scan,&QPushButton::clicked,this,&AddFriendForm::scanFriend);
#endif
    layout.addWidget(&toxIdLabel);
    layout.addWidget(&toxId);
    layout.addWidget(&messageLabel);
    message.setMinimumHeight(120);
    message.setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    layout.addWidget(&message, 1);
    requestsTitle = new QLabel(tr("好友请求"), main);
    requestsTitle->setObjectName("friendRequestsTitle");
    layout.addWidget(requestsTitle);
    requestWidget = new QWidget(main);
    requestWidget->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    requestsLayout = new QVBoxLayout(requestWidget);
    requestsLayout->setContentsMargins(0, 0, 0, 0);
    layout.addWidget(requestWidget);
    updateFriendRequestSection();

    head->setLayout(&headLayout);
    headLayout.addWidget(&headLabel);

#ifdef Q_OS_ANDROID
    applyMobileStyle();
#endif

    connect(&toxId, &QLineEdit::returnPressed, this, &AddFriendForm::onSendTriggered);
    connect(&toxId, &QLineEdit::textChanged, this, &AddFriendForm::onIdChanged);
    connect(&sendButton, &QPushButton::clicked, this, &AddFriendForm::onSendTriggered);
    connect(&core, &Core::usernameSet, this, &AddFriendForm::onUsernameSet);

    // accessibility stuff
    toxIdLabel.setAccessibleDescription(tr("Tox ID，76 位十六进制字符"));
    toxId.setAccessibleDescription(tr("输入好友的 Tox ID"));
    messageLabel.setAccessibleDescription(tr("好友请求消息"));
    message.setAccessibleDescription(
        tr("输入随好友请求发送的消息，或留空以发送默认消息"));
    message.setTabChangesFocus(true);

    retranslateUi();
    Translator::registerHandler([this] { retranslateUi(); }, this);
    reloadTheme();
    connect(&style, &Style::themeReload, this, &AddFriendForm::reloadTheme);

    const int size = settings.getFriendRequestSize();
    for (int i = 0; i < size; ++i) {
        const Settings::Request request = settings.getFriendRequest(i);
        addFriendRequestWidget(request.address, request.message);
    }
}

AddFriendForm::~AddFriendForm()
{
    Translator::unregister(this);
    head->deleteLater();
    page->deleteLater();
}

bool AddFriendForm::isShown() const
{
    if (head->isVisible()) {
        if (auto* handle = head->window()->windowHandle()) handle->alert(0);
        return true;
    }

    return false;
}

void AddFriendForm::show(ContentLayout* contentLayout)
{
    contentLayout->mainContent->layout()->addWidget(page);
    contentLayout->mainHead->layout()->addWidget(head);
    page->show();
    head->show();
    setIdFromClipboard();
    toxId.setFocus();

    // Fix #3421
    // Needed to update tab after opening window
    onCurrentChanged(FriendRequest);
}

QString AddFriendForm::getMessage() const
{
    const QString msg = message.toPlainText();
    return !msg.isEmpty() ? msg : message.placeholderText();
}

void AddFriendForm::setMode(Mode mode)
{
    if (mode == FriendRequest) page->ensureWidgetVisible(requestWidget);
    else page->verticalScrollBar()->setValue(0);
    if (isShown()) onCurrentChanged(FriendRequest);
}

bool AddFriendForm::addFriendRequest(const QString& friendAddress, const QString& message_)
{
    if (settings.addFriendRequest(friendAddress, message_)) {
        addFriendRequestWidget(friendAddress, message_);
        if (isShown()) {
            onCurrentChanged(FriendRequest);
        }

        return true;
    }
    return false;
}

void AddFriendForm::onUsernameSet(const QString& username)
{
    lastUsername = username;
    retranslateUi();
}

void AddFriendForm::addFriend(const QString& idText)
{
    const ToxId friendId(idText);

    if (!friendId.isValid()) {
        messageBoxManager.showWarning(tr("无法添加好友"),
                                      tr("%1 Tox ID 无效", "Tox address error").arg(idText));
        return;
    }

    deleteFriendRequest(friendId.getPublicKey());
    if (friendId == ownId) {
        messageBoxManager.showWarning(tr("无法添加好友"),
                                      //: When trying to add your own Tox ID as friend
                                      tr("你不能添加自己为好友！"));
    } else {
        emit friendRequested(friendId, getMessage());
    }
}

void AddFriendForm::onSendTriggered()
{
    const QString id = getToxId(toxId.text());
    addFriend(id);

 #ifndef Q_OS_ANDROID
    toxId.clear();
    message.clear();
 #endif
}

void AddFriendForm::onIdChanged(const QString& id)
{
    const QString strippedId = getToxId(id);

    const bool isValidId = checkIsValidId(strippedId);
    const bool isValidOrEmpty = strippedId.isEmpty() || isValidId;

    //: Tox ID of the person you're sending a friend request to
    const QString toxIdText(tr("Tox ID"));
    //: Tox ID format description
    const QString toxIdComment(tr("76 位十六进制字符"));

    const QString labelText =
        isValidId ? QStringLiteral("%1 (%2)") : QStringLiteral("%1 <font color='red'>(%2)</font>");
    toxIdLabel.setText(labelText.arg(toxIdText, toxIdComment));
    toxId.setStyleSheet(isValidOrEmpty ? QStringLiteral("")
                                       : style.getStylesheet("addFriendForm/toxId.qss", settings));
    toxId.setToolTip(isValidOrEmpty ? QStringLiteral("") : tr("Tox ID 格式无效"));

    sendButton.setEnabled(isValidId);

}

void AddFriendForm::setIdFromClipboard()
{
    const QClipboard* clipboard = QApplication::clipboard();
    const QString trimmedId = clipboard->text().trimmed();
    const QString strippedId = getToxId(trimmedId);
    const bool isSelf = ToxId::isToxId(strippedId) && ToxId(strippedId) != ownId;
    if (!strippedId.isEmpty() && ToxId::isToxId(strippedId) && isSelf) {
        toxId.setText(trimmedId);
    }
}

void AddFriendForm::deleteFriendRequest(const ToxPk& key)
{
    for (int i = 0; i < settings.getFriendRequestSize(); ++i) {
        if (key != ToxPk(settings.getFriendRequest(i).address)) continue;
        settings.removeFriendRequest(i);
        break;
    }
    for (int i = requestsLayout->count() - 1; i >= 0; --i) {
        auto* widget = requestsLayout->itemAt(i)->widget();
        if (widget && ToxPk(widget->property("requestAddress").toString()) == key)
            removeFriendRequestWidget(widget);
    }
    settings.savePersonal();
}

void AddFriendForm::onFriendRequestAccepted()
{
    auto* button = qobject_cast<QPushButton*>(sender());
    if (!button || !button->parentWidget()) return;
    const QString address = button->parentWidget()->property("requestAddress").toString();
    deleteFriendRequest(ToxPk(address));
    emit friendRequestAccepted(ToxPk(address));
}

void AddFriendForm::onFriendRequestRejected()
{
    auto* button = qobject_cast<QPushButton*>(sender());
    if (button && button->parentWidget())
        deleteFriendRequest(ToxPk(button->parentWidget()->property("requestAddress").toString()));
}

void AddFriendForm::onCurrentChanged(int index)
{
    if (index == FriendRequest && settings.getUnreadFriendRequests() != 0) {
        settings.clearUnreadFriendRequests();
        settings.savePersonal();
        emit friendRequestsSeen();
    }
}

#ifdef Q_OS_ANDROID
void AddFriendForm::applyMobileStyle()
{
    toxId.setMinimumHeight(48);
    message.setMinimumHeight(120);
    sendButton.setMinimumHeight(48);
}
#endif

void AddFriendForm::retranslateUi()
{
    headLabel.setText(tr("添加好友"));
    //: The message you send in friend requests
    static const QString messageLabelText = tr("消息");
    messageLabel.setText(messageLabelText);
    sendButton.setText(tr("发送好友请求"));
    //: Default message in friend requests if the field is left blank. Write something appropriate!
    message.setPlaceholderText(tr("%1 你好！来用 Tox 找我吧？").arg(lastUsername));

    onIdChanged(toxId.text());


    for (QPushButton* acceptButton : acceptButtons) {
        retranslateAcceptButton(acceptButton);
    }

    for (QPushButton* rejectButton : rejectButtons) {
        retranslateRejectButton(rejectButton);
    }
}

void AddFriendForm::addFriendRequestWidget(const QString& friendAddress_, const QString& message_)
{
    auto* friendWidget = new QWidget(requestWidget);
    friendWidget->setProperty("requestAddress", friendAddress_);
    auto* friendLayout = new QHBoxLayout(friendWidget);
    auto* horLayout = new QVBoxLayout();
    horLayout->setContentsMargins(0, 0, 0, 0);
    friendLayout->addLayout(horLayout);

    auto* friendLabel = new CroppingLabel(friendWidget);
    friendLabel->setTextInteractionFlags(Qt::TextBrowserInteraction);
    friendLabel->setTextFormat(Qt::PlainText);
    friendLabel->setText(friendAddress_);
    horLayout->addWidget(friendLabel);

    auto* messageLabel_ = new QLabel(message_);
    // allow to select text, but treat links as plaintext to prevent phishing
    messageLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    messageLabel_->setTextFormat(Qt::PlainText);
    messageLabel_->setWordWrap(true);
    horLayout->addWidget(messageLabel_, 1);

    auto* acceptButton = new QPushButton(friendWidget);
    acceptButtons.append(acceptButton);
    connect(acceptButton, &QPushButton::released, this, &AddFriendForm::onFriendRequestAccepted);
    friendLayout->addWidget(acceptButton);
    retranslateAcceptButton(acceptButton);

    auto* rejectButton = new QPushButton(friendWidget);
    rejectButtons.append(rejectButton);
    connect(rejectButton, &QPushButton::released, this, &AddFriendForm::onFriendRequestRejected);
    friendLayout->addWidget(rejectButton);
    retranslateRejectButton(rejectButton);

    requestsLayout->insertWidget(0, friendWidget);
    Style::scaleUiTree(friendWidget);
    updateFriendRequestSection();
}

void AddFriendForm::removeFriendRequestWidget(QWidget* friendWidget)
{
    requestsLayout->removeWidget(friendWidget);
    for (auto* button : friendWidget->findChildren<QPushButton*>()) {
        acceptButtons.removeAll(button);
        rejectButtons.removeAll(button);
    }
    friendWidget->deleteLater();
    updateFriendRequestSection();
}

void AddFriendForm::updateFriendRequestSection()
{
    const bool hasRequests = !acceptButtons.isEmpty();
    requestsTitle->setVisible(hasRequests);
    requestWidget->setVisible(hasRequests);
}

void AddFriendForm::retranslateAcceptButton(QPushButton* acceptButton)
{
    acceptButton->setText(tr("接受"));
}

void AddFriendForm::retranslateRejectButton(QPushButton* rejectButton)
{
    rejectButton->setText(tr("拒绝"));
}

void AddFriendForm::reloadTheme()
{
    Style::setPageHeadingFont(&headLabel);
    const QColor bg = style.getColor(Style::ColorPalette::GroundBase);
    const QString text = style.getColor(Style::ColorPalette::MainText).name();
    const QString accent = style.accentOrOriginal(Style::ColorPalette::TransferGood).name();
    page->setStyleSheet(QStringLiteral(
        "QScrollArea, QScrollArea > QWidget > QWidget { background: %1; border: none; }"
        "QLabel { color: %2; background: transparent; }"
        "QLineEdit, QTextEdit { background: %3; color: %2; border: 1px solid %4; border-radius: 8px; padding: 6px; }"
        "QPushButton { background: %3; color: %2; border: 1px solid %4; border-radius: 14px; padding: 5px 16px; min-height: 18px; }"
        "QPushButton:hover { border-color: %5; }"
        "QPushButton:disabled { color: %4; }"
    ).arg(bg.name(), text, Style::themedInputBackground(bg).name(), Style::themedBorder(bg).name(), accent));
    sendButton.setStyleSheet(style.themeControlStyleSheet(QStringLiteral("primaryButton")));
    Style::scaleUiTree(page);
}

#ifdef Q_OS_ANDROID
void AddFriendForm::scanFriend(){
 MobileQrScanner::start(this,[this](const QString& id){
  if(!ToxId::isToxId(id)||!ToxId(id).isValid()||ToxId(id)==ownId){QMessageBox::warning(page,tr("扫一扫"),tr("二维码不是有效的好友 ID，或属于你自己"));return;}
  toxId.setText(id);toxId.setFocus();
 });
}
#endif

#ifdef Q_OS_ANDROID
void AddFriendForm::finishMobileRequest(){toxId.clear();message.clear();}
#endif
