/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "conferencewidget.h"

#include "src/widget/menu/contextmenu.h"

#include "circlewidget.h"
#include "friendlistwidget.h"
#include "maskablepixmapwidget.h"

#include "form/conferenceform.h"
#include "src/conferencelist.h"
#include "src/friendlist.h"
#include "src/model/conference.h"
#include "src/persistence/profile.h"
#include "src/model/status.h"
#include "src/widget/friendwidget.h"
#include "src/widget/style.h"
#include "src/widget/translator.h"
#include "src/widget/widget.h"
#include "src/widget/tool/identicon.h"
#include "tool/croppinglabel.h"

#include <QApplication>
#include <QColor>
#include <QContextMenuEvent>
#include <QDebug>
#include <QDrag>
#include <QDragEnterEvent>
#include <QLabel>
#include <QMenu>
#include <QMimeData>
#include <QPalette>
#include <QPushButton>
#include <QResizeEvent>

ConferenceWidget::ConferenceWidget(std::shared_ptr<ConferenceRoom> chatroom_, bool compact_,
                                   Settings& settings_, Style& style_, QWidget* parent)
    : GenericChatroomWidget(compact_, settings_, style_, parent)
    , chatroom{std::move(chatroom_)}
    , hasActiveCallSession(false)
    , conferenceId{chatroom->getConference()->getPersistentId()}
{
    Conference* c = chatroom->getConference();
    connect(c, &Conference::typingChanged, this, &GenericChatroomWidget::setTypingIndicatorActive);
    setTypingIndicatorActive(c->isTyping());
    nameLabel->setText(c->getName());

    updateAvatar(false); // 【自定义修改】优先自定义头像
    setStatusDot(QColor(QStringLiteral("#6FC062"))); // 【自定义】群聊恒在线：启动即自绘绿色实心圆点

    updateUserCount(c->getPeersCount());
    setAcceptDrops(true);

    connect(c, &Conference::titleChanged, this, &ConferenceWidget::updateTitle);       // 网络广播改名
    connect(c, &Conference::displayedNameChanged, nameLabel, &CroppingLabel::setText); // 本地别名/远程广播都刷新侧栏标签
    connect(c, &Conference::displayedNameChanged, this, [this]() { updateAvatar(isActive()); }); // 别名变更刷新侧栏头像
    connect(c, &Conference::numPeersChanged, this, &ConferenceWidget::updateUserCount);
    connect(c, &Conference::peerOffline, this, [this](const ToxPk&, const QString&) { updateUserCount(chatroom->getConference()->getPeersCount()); });
    connect(c, &Conference::peerOnline, this, [this](const ToxPk&, const QString&) { updateUserCount(chatroom->getConference()->getPeersCount()); });
    // ④ 侧栏改名：广播真实群名（经 tox 原生群标题给所有成员），并落盘本地别名兜底
    connect(nameLabel, &CroppingLabel::editFinished, c, [c](const QString& text) {
        qDebug() << "[GrpLog] 侧栏触发改名 grp=" << c->getId() << " new=" << text.left(80);
        c->setName(text);      // 广播群名
        c->setAlias(text);     // 本地持久化显示名（重启兜底）
    });
    // 【自定义修改】群组自定义头像变更时刷新侧栏
    if (Widget* w = Widget::getInstance()) {
        connect(&w->getProfile(), &Profile::conferenceAvatarChanged, this,
                [this](const ConferenceId& id, const QPixmap&) {
                    if (id == conferenceId) {
                        updateAvatar(isActive());
                    }
                });
    }
    Translator::registerHandler([this] { retranslateUi(); }, this);

    // 群未读消息数字气泡：与该群聊天未查看时，在条目右侧显示红色气泡
    unreadLabel = new QLabel(this);
    unreadLabel->setObjectName("unreadBadge");
    unreadLabel->setAlignment(Qt::AlignCenter);
    unreadLabel->setFixedSize(18, 18);
    unreadLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
    unreadLabel->hide();
    connect(c, &Conference::unreadMessagesChanged, this, &ConferenceWidget::updateUnreadBadge);
    updateUnreadBadge(c->getUnreadMessages());
    connect(this, &GenericChatroomWidget::avatarOnlyChanged, this, [this, c](bool) {
        updateUnreadBadge(c->getUnreadMessages());
    });
}

ConferenceWidget::~ConferenceWidget()
{
    Translator::unregister(this);
}

void ConferenceWidget::updateTitle(const QString& author, const QString& newName)
{
    std::ignore = author;
    nameLabel->setText(newName);
}

void ConferenceWidget::contextMenuEvent(QContextMenuEvent* event)
{
    if (!active) {
        setBackgroundRole(QPalette::Highlight);
    }

    installEventFilter(this); // Disable leave event.

    QMenu menu(this);
    // 【右键菜单统一外观】统一由 ContextMenu 应用主题，避免外观不一致
    ContextMenu::applyTheme(&menu);

    QAction* removeChatWindow = nullptr;
    if (chatroom->canBeRemovedFromWindow()) {
        removeChatWindow = menu.addAction(QIcon(QStringLiteral(":/themes/default/chatForm/menuRemove.svg")), tr("从此窗口移除会话"));
    }

    menu.addSeparator();

    QAction* setTitle = menu.addAction(QIcon(QStringLiteral(":/themes/default/chatForm/menuEdit.svg")), tr("设置标题..."));
    QAction* quitConference = menu.addAction(QIcon(QStringLiteral(":/themes/default/chatForm/menuExit.svg")), tr("退出群聊"));

    /* 【已合并到 ContextMenu】与 friendwidget / circlewidget 三处逐行重复的
     * 「加入分组」子菜单，统一走 ContextMenu::buildCircleMenu。 */
    {
        const int myCircleId = settings.getConferenceCircleID(conferenceId.getByteArray());
        ContextMenu::buildCircleMenu(
            &menu, settings, myCircleId,
            /*excludeCircleId=*/-1,
            [this](int circleId) { moveToCircle(circleId); },
            [this] { moveToNewCircle(); },
            [this] { removeFromCircle(); },
            [this](int id) { return settings.circleAcceptsScope(id, Settings::CircleScope::Conferences); });
    }

    QAction* selectedItem = menu.exec(event->globalPos());

    removeEventFilter(this);

    if (!active) {
        setBackgroundRole(QPalette::Window);
    }

    if (selectedItem == nullptr) {
        return;
    }

    if (selectedItem == quitConference) {
        emit removeConference(conferenceId);
    } else if (selectedItem == removeChatWindow) {
        chatroom->removeConferenceFromDialogs();
    } else if (selectedItem == setTitle) {
        editName();
    }
}

void ConferenceWidget::mousePressEvent(QMouseEvent* ev)
{
    if (ev->button() == Qt::LeftButton) {
        dragStartPos = ev->pos();
    }

    GenericChatroomWidget::mousePressEvent(ev);
}

void ConferenceWidget::mouseMoveEvent(QMouseEvent* ev)
{
    if (!(ev->buttons() & Qt::LeftButton)) {
        return;
    }

    if ((dragStartPos - ev->pos()).manhattanLength() > QApplication::startDragDistance()) {
        auto* mdata = new QMimeData;
        const Conference* conference = getConference();
        mdata->setText(conference->getName());
        mdata->setData("conferenceId", conference->getPersistentId().getByteArray());

        auto* drag = new QDrag(this);
        drag->setMimeData(mdata);
        drag->setPixmap(avatar->getPixmap());
        drag->exec(Qt::CopyAction | Qt::MoveAction);
    }
}

void ConferenceWidget::updateUserCount(int numPeers)
{
    Q_UNUSED(numPeers);
    // 【自定义】在线/离线人数一律取权威状态（toxcore 连接状态），
    // 不再"总数 + 离线数"相加（旧写法把同一批离线成员重复计入，数字必然错）
    Conference* c = chatroom->getConference();
    const int onlineCount = c->getOnlinePeersCount();
    const int offlineCount = c->getOfflinePeersCount();
    setStatusMsg(tr("在线 %1 人，离线 %2 人").arg(onlineCount).arg(offlineCount));
}

void ConferenceWidget::setAsActiveChatroom()
{
    setActive(true);
    updateAvatar(true);
}

void ConferenceWidget::setAsInactiveChatroom()
{
    setActive(false);
    updateAvatar(false);
}

/* 【自定义修改】刷新侧栏群组头像：有自定义头像则用之，否则用群名首字文字头像 */
void ConferenceWidget::updateAvatar(bool activeState)
{
    QPixmap saved;
    if (Widget* w = Widget::getInstance()) {
        saved = w->getProfile().loadConferenceAvatar(conferenceId);
    }
    // 【自定义】经基类 setAvatarPixmap 设置：保存正常态底图，供头像闪动亮相/恢复
    if (!saved.isNull()) {
        setAvatarPixmap(
            saved.scaled(avatar->width(), avatar->height(), Qt::KeepAspectRatio,
                         Qt::SmoothTransformation));
    } else {
        const QString confName = chatroom->getConference()->getDisplayedName();
        setAvatarPixmap(generateLetterAvatar(confName, 96,
            conferenceId.getByteArray()));
    }
}

/*
 * @brief ConferenceWidget::startCall light up the on call indicator.
 */
void ConferenceWidget::startCall()
{
    hasActiveCallSession = true;
    updateStatusLight();
}

/*
 * @brief ConferenceWidget::stopCall shut down the on call indicator.
 */
void ConferenceWidget::stopCall()
{
    hasActiveCallSession = false;
    updateStatusLight();
}

void ConferenceWidget::updateStatusLight()
{
    Conference* c = chatroom->getConference();

    const bool event = c->getEventFlag();
    if (hasActiveCallSession) {
        // 通话中保持电话图标
        stopEventBlink();
        statusPic.setPixmap(QPixmap(":/img/status/on_call.svg"));
        statusPic.setMargin(event ? 1 : 3);
        repositionStatusOverlay();
    } else {
        if (event) {
            // 【自定义】群来消息时状态灯突兀闪：官方 event 通知黄 #CDBE41
            startEventBlink(QColor(QStringLiteral("#CDBE41")));
        } else {
            stopEventBlink();
            // 【自定义】群聊恒在线：自绘绿色实心圆点
            setStatusDot(QColor(QStringLiteral("#6FC062")));
        }
    }
}

void ConferenceWidget::updateUnreadBadge(int count)
{
    if (unreadLabel == nullptr) {
        qWarning() << "updateUnreadBadge: unreadLabel 为空";
        return;
    }
    if (count <= 0 || isAvatarOnly()) {
        unreadLabel->hide();
        refreshAvatarBlink(); // 【自定义】未读清零：停止头像闪动并恢复
        return;
    }

    const QString text = count > 99 ? QStringLiteral("99+") : QString::number(count);
    const int width = count > 99 ? 30 : (count > 9 ? 24 : 18);
    unreadLabel->setText(text);
    unreadLabel->setFixedSize(width, 18);
    unreadLabel->setStyleSheet(QStringLiteral(
        "QLabel#unreadBadge { background-color: #e81123; color: #ffffff;"
        " border-radius: 9px; font-size: 11px; font-weight: 700; padding: 0px; }"));
    unreadLabel->show();
    positionUnreadLabel();
    refreshAvatarBlink(); // 【自定义】有未读：按激活状态启动头像闪动
}

void ConferenceWidget::positionUnreadLabel()
{
    if (isAvatarOnly()) {
        if (unreadLabel) unreadLabel->hide();
        return;
    }
    if (unreadLabel == nullptr || unreadLabel->isHidden()) {
        return;
    }
    // 【自定义】取消非紧凑挪到头像右下角的做法：统一右侧垂直居中（同紧凑），状态灯仍留在头像右下角
    unreadLabel->move(width() - unreadLabel->width() - 4, (height() - unreadLabel->height()) / 2);
    unreadLabel->raise();
}

void ConferenceWidget::resizeEvent(QResizeEvent* ev)
{
    GenericChatroomWidget::resizeEvent(ev);
    positionUnreadLabel();
}

QString ConferenceWidget::getStatusString() const
{
    if (chatroom->hasNewMessage()) {
        return tr("新消息");
    }
    return tr("在线");
}

void ConferenceWidget::editName()
{
    nameLabel->editBegin();
}

bool ConferenceWidget::isFriend() const
{
    return false;
}

bool ConferenceWidget::isConference() const
{
    return true;
}

QString ConferenceWidget::getNameItem() const
{
    return nameLabel->fullText();
}

bool ConferenceWidget::isOnline() const
{
    return true;
}

bool ConferenceWidget::widgetIsVisible() const
{
    return isVisible();
}

QDateTime ConferenceWidget::getLastActivity() const
{
    return QDateTime::currentDateTime();
}

QWidget* ConferenceWidget::getWidget()
{
    return this;
}

void ConferenceWidget::setWidgetVisible(bool visible)
{
    setVisible(visible);
}

// TODO: Remove
Conference* ConferenceWidget::getConference() const
{
    return chatroom->getConference();
}

const Chat* ConferenceWidget::getChat() const
{
    return getConference();
}

void ConferenceWidget::resetEventFlags()
{
    chatroom->resetEventFlags();
}

void ConferenceWidget::dragEnterEvent(QDragEnterEvent* ev)
{
    if (!ev->mimeData()->hasFormat("toxPk")) {
        return;
    }
    const ToxPk pk{ev->mimeData()->data("toxPk")};
    // === 管理员权限检查：非管理员不显示拖放高亮 ===
    Conference* c = getConference();
    if (c != nullptr && c->canInvite(c->getSelfPk()) && chatroom->friendExists(pk)) {
        ev->acceptProposedAction();
    }

    if (!active) {
        setBackgroundRole(QPalette::Highlight);
    }
}

void ConferenceWidget::dragLeaveEvent(QDragLeaveEvent* event)
{
    std::ignore = event;
    if (!active) {
        setBackgroundRole(QPalette::Window);
    }
}

void ConferenceWidget::dropEvent(QDropEvent* ev)
{
    if (!ev->mimeData()->hasFormat("toxPk")) {
        return;
    }
    const ToxPk pk{ev->mimeData()->data("toxPk")};
    if (!chatroom->friendExists(pk)) {
        return;
    }

    // === 管理员权限检查 ===
    Conference* c = getConference();
    if (c == nullptr || !c->canInvite(c->getSelfPk())) {
        return; // 非管理员，拖放邀请被静默拒绝
    }

    chatroom->inviteFriend(pk);

    if (!active) {
        setBackgroundRole(QPalette::Window);
    }
}

/* 将群组移入新建的分组 */
void ConferenceWidget::moveToNewCircle()
{
    auto* w = parentWidget();
    const QByteArray confId = conferenceId.getByteArray();
    const int oldCircleId = settings.getConferenceCircleID(confId);
    auto* oldCircle = CircleWidget::getFromID(oldCircleId);

    // 先清除旧关联（如果有）
    if (oldCircleId >= 0) {
        if (oldCircle != nullptr)
            oldCircle->removeConferenceWidget(this);
        settings.setConferenceCircleID(confId, -1);
    }

    // 新建分组
    while (w != nullptr) {
        auto* flw = qobject_cast<FriendListWidget*>(w);
        if (flw != nullptr) {
            settings.setConferenceCircleID(confId, settings.addCircle({}, Settings::CircleScope::Conferences));
            flw->refreshCircles();
            break;
        }
        w = w->parentWidget();
    }

    if (oldCircle != nullptr)
        oldCircle->updateStatus();
}

int ConferenceWidget::getCircleId() const
{
    return settings.getConferenceCircleID(conferenceId.getByteArray());
}

/* 从当前分组移除群组 */
void ConferenceWidget::removeFromCircle()
{
    auto* w = parentWidget();
    const QByteArray confId = conferenceId.getByteArray();
    const int oldCircleId = settings.getConferenceCircleID(confId);
    auto* oldCircle = CircleWidget::getFromID(oldCircleId);

    settings.setConferenceCircleID(confId, -1);

    if (oldCircle != nullptr) {
        oldCircle->removeConferenceWidget(this);
        oldCircle->updateStatus();
    }

    // 触发重排，将群组移回主列表
    while (w != nullptr) {
        auto* flw = qobject_cast<FriendListWidget*>(w);
        if (flw != nullptr) {
            flw->refreshCircles();
            break;
        }
        w = w->parentWidget();
    }
}

/* 将群组移至指定的现有分组 */
void ConferenceWidget::moveToCircle(int newCircleId)
{
    const QByteArray confId = conferenceId.getByteArray();
    const int oldCircleId = settings.getConferenceCircleID(confId);
    auto* oldCircle = CircleWidget::getFromID(oldCircleId);
    auto* newCircle = CircleWidget::getFromID(newCircleId);

    // 从旧分组移除
    if (oldCircle != nullptr) {
        oldCircle->removeConferenceWidget(this);
        oldCircle->updateStatus();
    }

    // 加入新分组
    if (newCircle != nullptr) {
        newCircle->addConferenceWidget(this);
        newCircle->setExpanded(true);
        settings.savePersonal();
    } else {
        settings.setConferenceCircleID(confId, newCircleId);
    }
}

void ConferenceWidget::setName(const QString& name)
{
    nameLabel->setText(name);
}

void ConferenceWidget::retranslateUi()
{
    const Conference* conference = chatroom->getConference();
    updateUserCount(conference->getPeersCount());
}
