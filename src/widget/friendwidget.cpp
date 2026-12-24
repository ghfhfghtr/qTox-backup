/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "friendwidget.h"

#include "src/widget/tool/statusdotstyle.h"

#include "src/widget/menu/contextmenu.h"

#include "circlewidget.h"
#include "conferencewidget.h"
#include "friendlistwidget.h"
#include "maskablepixmapwidget.h"

#include "src/core/core.h"
#include "src/friendlist.h"
#include "src/model/chatroom/friendchatroom.h"
#include "src/model/conference.h"
#include "src/model/friend.h"
#include "src/model/networkqualitymonitor.h"
#include "src/model/status.h"
#include "src/persistence/settings.h"
#include "src/widget/form/chatform.h"
#include "src/widget/tool/identicon.h"
#include "src/widget/tool/signalbarswidget.h"
#include "src/widget/popup.h"
#include "src/widget/style.h"
#include "src/widget/tool/croppinglabel.h"
#include "src/widget/widget.h"

#include <QApplication>
#include <QBitmap>
#include <QColor>
#include <QContextMenuEvent>
#include <QDrag>
#include <QFileDialog>
#include <QHBoxLayout>  // 【自定义】信号格让位要读写基类 mainLayout 的边距
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QMimeData>
#include <QResizeEvent>

#include <utility>

/**
 * @class FriendWidget
 *
 * Widget, which displays brief information about friend.
 * For example, used on friend list.
 * When you click should open the chat with friend. Widget has a context menu.
 */
FriendWidget::FriendWidget(std::shared_ptr<FriendChatroom> chatroom_, bool compact_,
                           Settings& settings_, Style& style_,
                           IMessageBoxManager& messageBoxManager_, Profile& profile_, QWidget* parent)
    : GenericChatroomWidget(compact_, settings_, style_, parent)
    , chatroom{std::move(chatroom_)}
    , isDefaultAvatar{true}
    , settings{settings_}
    , style{style_}
    , messageBoxManager{messageBoxManager_}
    , profile{profile_}
    , hasActiveCallSession(false)
{
    auto* frnd = chatroom->getFriend();
    // 【自定义】经基类 setAvatarPixmap 设置：保存正常态底图，供头像闪动亮相/恢复
    setAvatarPixmap(generateLetterAvatar(frnd->getDisplayedName(), 96,
        frnd->getPublicKey().getByteArray()));
    setStatusDot(QColor(QStringLiteral("#808080"))); // 【自定义】启动即自绘灰色实心圆点（离线）

    nameLabel->setText(frnd->getDisplayedName());
    // update alias when edited
    connect(nameLabel, &CroppingLabel::editFinished, frnd, &Friend::setAlias);
    // update on changes of the displayed name
    connect(frnd, &Friend::displayedNameChanged, nameLabel, &CroppingLabel::setText);
    // 【修复】好友改名后刷新侧栏头像（无自定义头像时按新名字重新生成首字头像）
    connect(frnd, &Friend::displayedNameChanged, this, [this, frnd]() {
        if (isDefaultAvatar) {
            setAvatarPixmap(generateLetterAvatar(frnd->getDisplayedName(), 96,
                frnd->getPublicKey().getByteArray()));
        }
    });
    connect(chatroom.get(), &FriendChatroom::activeChanged, this, &FriendWidget::setActive);
    statusMessageLabel->setTextFormat(Qt::PlainText);
    connect(frnd, &Friend::typingChanged, this, [this](bool typing) {
        setTypingIndicatorActive(typing);
    });
    setTypingIndicatorActive(frnd->isTyping());

    // 未读消息数字气泡：好友发来新消息且未查看时，在条目右侧显示红色气泡
    unreadLabel = new QLabel(this);
    unreadLabel->setObjectName("unreadBadge");
    unreadLabel->setAlignment(Qt::AlignCenter);
    unreadLabel->setFixedSize(18, 18);
    unreadLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
    unreadLabel->hide();
    connect(frnd, &Friend::unreadMessagesChanged, this, &FriendWidget::updateUnreadBadge);
    updateUnreadBadge(frnd->getUnreadMessages());

    // 【自定义】右端网络信号格：订阅公用评估组件，档位/波动一变就刷新显示
    signalBars = new SignalBarsWidget(this);
    connect(this, &GenericChatroomWidget::avatarOnlyChanged, this, [this, frnd](bool only) {
        signalBars->setVisible(!only);
        updateUnreadBadge(frnd->getUnreadMessages());
        positionUnreadLabel();
    });
    NetworkQualityMonitor::instance().watch(frnd);
    const auto initQuality =
        NetworkQualityMonitor::instance().qualityFor(frnd->getPublicKey());
    signalBars->setBars(initQuality.first, initQuality.second);
    connect(&NetworkQualityMonitor::instance(), &NetworkQualityMonitor::qualityChanged, this,
            [this, pk = frnd->getPublicKey()](const ToxPk& changedPk, int bars_,
                                              bool fluctuating) {
                if (changedPk == pk && signalBars != nullptr) {
                    signalBars->setBars(bars_, fluctuating);
                }
            });
    positionUnreadLabel();  // 摆放信号格与未读气泡（顺带给布局右端让位）
    // 列表本身负责头像，不能等用户打开聊天窗口才加载或订阅变化。
    connect(&profile, &Profile::friendAvatarSet, this, &FriendWidget::onAvatarSet);
    connect(&profile, &Profile::friendAvatarRemoved, this, &FriendWidget::onAvatarRemoved);
    onAvatarSet(frnd->getPublicKey(), profile.loadAvatar(frnd->getPublicKey(), frnd->getDisplayedName()));
}

FriendWidget::~FriendWidget()
{
    // 退订网络质量监测（好友对象可能已先销毁，unwatch 只比对指针值不解引用，安全）
    if (chatroom != nullptr) {
        NetworkQualityMonitor::instance().unwatch(chatroom->getFriend());
    }
}

/**
 * @brief FriendWidget::contextMenuEvent
 * @param event Describe a context menu event
 *
 * Default context menu event handler.
 * Redirect all event information to the signal.
 */
void FriendWidget::contextMenuEvent(QContextMenuEvent* event)
{
    emit contextMenuCalled(event);
}

/**
 * @brief FriendWidget::onContextMenuCalled
 * @param event Redirected from native contextMenuEvent
 *
 * Context menu handler. Always should be called to FriendWidget from FriendList
 */
void FriendWidget::onContextMenuCalled(QContextMenuEvent* event)
{
    if (!active) {
        setBackgroundRole(QPalette::Highlight);
    }

    installEventFilter(this); // Disable leave event.

    /* 【右键菜单统一外观】原先这里是栈上局部 QMenu 且无父对象，
     * Widget::applyMenuPalette() 的 findChildren 扫不到，外观是 Qt 默认样式，
     * 与已上主题的其他菜单看起来不一样。现统一走 ContextMenu 组件上色。 */
    QMenu menu;
    ContextMenu::applyTheme(&menu);

    if (chatroom->canBeRemovedFromWindow()) {
        auto* const removeChatWindow = menu.addAction(QIcon(QStringLiteral(":/themes/default/chatForm/menuRemove.svg")), tr("从此窗口移除会话"));
        connect(removeChatWindow, &QAction::triggered, this, &FriendWidget::removeChatWindow);
    }

    menu.addSeparator();
    auto* const createCircle = menu.addAction(
        QIcon(QStringLiteral(":/themes/default/chatForm/menuGroupPlus.svg")), tr("创建新分组..."));
    connect(createCircle, &QAction::triggered, this, [this] {
        for (QWidget* parent = parentWidget(); parent; parent = parent->parentWidget()) {
            if (auto* list = qobject_cast<FriendListWidget*>(parent)) {
                list->addCircleWidget();
                return;
            }
        }
    });
    QMenu* inviteMenu = menu.addMenu(QIcon(QStringLiteral(":/themes/default/chatForm/menuGroupPlus.svg")), tr("邀请到群聊"));
    inviteMenu->setEnabled(chatroom->canBeInvited());
    auto* const newConferenceAction = inviteMenu->addAction(tr("创建新群聊"));
    connect(newConferenceAction, &QAction::triggered, chatroom.get(),
            &FriendChatroom::inviteToNewConference);
    inviteMenu->addSeparator();

    for (const auto& conference : chatroom->getConferences()) {
        const bool canInvite = conference.conference->canInvite(conference.conference->getSelfPk());
        auto* const conferenceAction =
            inviteMenu->addAction(tr("邀请到群聊「%1」").arg(conference.name));
        conferenceAction->setEnabled(canInvite);
        if (!canInvite) {
            conferenceAction->setToolTip(tr("你没有权限邀请到这个群聊"));
        }
        connect(conferenceAction, &QAction::triggered, this,
                [this, conference] { chatroom->inviteFriend(conference.conference); });
    }

    /* 【已合并到 ContextMenu】「加入分组」子菜单原先在 friendwidget /
     * conferencewidget / circlewidget 三处逐行重复，现统一走
     * ContextMenu::moveToCircleMenu，由组件负责列举分组、勾选态、
     * 「新建分组」与「从分组移除」的分隔与可用性。 */
    if (chatroom->getFriend() != nullptr) {
        const auto pk = chatroom->getFriend()->getPublicKey();
        QStringList circleNames;
        std::vector<int> circleIds;
        for (int i = 0; i < settings.getCircleCount(); ++i) {
            if (!settings.circleAcceptsScope(i, Settings::CircleScope::Friends) || CircleWidget::getFromID(i) == nullptr) {
                continue;
            }
            circleNames.append(settings.getCircleName(i));
            circleIds.push_back(i);
        }
        const int myCircleId = settings.getFriendCircleID(pk);
        const ContextMenu::MenuDesc circleDesc =
            ContextMenu::moveToCircleMenu(circleNames, circleIds, myCircleId, /*excludeCircleId=*/-1,
                                          /*hasCircles=*/!circleNames.isEmpty(),
                                          /*canRemoveFromCircle=*/myCircleId >= 0, QString());
        for (const auto& item : circleDesc.items) {
            QMenu* circleMenu = menu.addMenu(
                QIcon(QStringLiteral(":/themes/default/chatForm/menuGroupPlus.svg")), item.text);
            for (const auto& sub : item.subItems) {
                if (sub.text.isEmpty()) {
                    circleMenu->addSeparator();
                    continue;
                }
                QAction* a = circleMenu->addAction(
                    QIcon(QStringLiteral(":/themes/default/fileTransferInstance/dir.svg")), sub.text);
                a->setCheckable(sub.checkable);
                a->setChecked(sub.checked);
                const int circleId = sub.payload;
                if (sub.action == ContextMenu::Action::AddToCircle) {
                    connect(a, &QAction::triggered, this, [this, circleId] { moveToCircle(circleId); });
                }
            }
            if (item.subItems.empty()) {
                circleMenu->setEnabled(false);
            }
        }
    }

    auto* const setAlias = menu.addAction(QIcon(QStringLiteral(":/themes/default/chatForm/menuEdit.svg")), tr("设置别名..."));
    connect(setAlias, &QAction::triggered, nameLabel, &CroppingLabel::editBegin);

    menu.addSeparator();
    auto* autoAccept = menu.addAction(QIcon(QStringLiteral(":/themes/default/chatForm/menuDownload.svg")), tr("自动接收文件"));
    autoAccept->setCheckable(true);
    autoAccept->setChecked(!chatroom->autoAcceptEnabled());
    connect(autoAccept, &QAction::triggered, this, &FriendWidget::changeAutoAccept);
    menu.addSeparator();

    if (chatroom->friendCanBeRemoved()) {
        const auto friendPk = chatroom->getFriend()->getPublicKey();
        auto* const removeAction = menu.addAction(QIcon(QStringLiteral(":/themes/default/chatForm/menuTrash.svg")), tr("删除好友"));
        connect(
            removeAction, &QAction::triggered, this,
            [this, friendPk] { emit removeFriend(friendPk); }, Qt::QueuedConnection);
    }

    const auto pos = event->globalPos();
    menu.exec(pos);

    removeEventFilter(this);

    if (!active) {
        setBackgroundRole(QPalette::Window);
    }
}

void FriendWidget::removeChatWindow()
{
    chatroom->removeFriendFromDialogs();
}

namespace {

std::tuple<CircleWidget*, FriendListWidget*>
getCircleAndFriendList(const Friend* frnd, FriendWidget* fw, Settings& settings)
{
    const auto pk = frnd->getPublicKey();
    const auto circleId = settings.getFriendCircleID(pk);
    auto* circleWidget = CircleWidget::getFromID(circleId);
    auto* w =
        circleWidget != nullptr ? static_cast<QWidget*>(circleWidget) : static_cast<QWidget*>(fw);
    auto* friendList = qobject_cast<FriendListWidget*>(w->parentWidget());
    return std::make_tuple(circleWidget, friendList);
}

} // namespace

void FriendWidget::moveToNewCircle()
{
    auto* const frnd = chatroom->getFriend();
    CircleWidget* circleWidget;
    FriendListWidget* friendList;
    std::tie(circleWidget, friendList) = getCircleAndFriendList(frnd, this, settings);

    if (circleWidget != nullptr) {
        circleWidget->updateStatus();
    }

    if (friendList != nullptr) {
        friendList->addCircleWidget(this);
    } else {
        const auto pk = frnd->getPublicKey();
        auto& s = settings;
        auto circleId = s.addCircle({}, Settings::CircleScope::Friends);
        s.setFriendCircleID(pk, circleId);
    }
}

void FriendWidget::removeFromCircle()
{
    auto* const frnd = chatroom->getFriend();
    CircleWidget* circleWidget;
    FriendListWidget* friendList;
    std::tie(circleWidget, friendList) = getCircleAndFriendList(frnd, this, settings);

    if (friendList != nullptr) {
        friendList->moveWidget(this, frnd->getStatus(), true);
    } else {
        const auto pk = frnd->getPublicKey();
        auto& s = settings;
        s.setFriendCircleID(pk, -1);
    }

    if (circleWidget != nullptr) {
        circleWidget->updateStatus();
    }
}

void FriendWidget::moveToCircle(int newCircleId)
{
    auto* const frnd = chatroom->getFriend();
    const auto pk = frnd->getPublicKey();
    const auto oldCircleId = settings.getFriendCircleID(pk);
    auto& s = settings;
    auto* oldCircleWidget = CircleWidget::getFromID(oldCircleId);
    auto* newCircleWidget = CircleWidget::getFromID(newCircleId);

    if (newCircleWidget != nullptr) {
        newCircleWidget->addFriendWidget(this, frnd->getStatus());
        newCircleWidget->setExpanded(true);
        s.savePersonal();
    } else {
        s.setFriendCircleID(pk, newCircleId);
    }

    if (oldCircleWidget != nullptr) {
        oldCircleWidget->updateStatus();
    }
}

void FriendWidget::changeAutoAccept(bool enable)
{
    if (enable) {
        const auto oldDir = chatroom->getAutoAcceptDir();
        const auto newDir = Popup::getAutoAcceptDir(this, oldDir);
        chatroom->setAutoAcceptDir(newDir);
    } else {
        chatroom->disableAutoAccept();
    }
}

void FriendWidget::setAsActiveChatroom()
{
    setActive(true);
}

void FriendWidget::setAsInactiveChatroom()
{
    setActive(false);
}

void FriendWidget::setActive(bool active_)
{
    GenericChatroomWidget::setActive(active_);
}

/*
 * @brief FriendWidget::startCall light up the on call indicator.
 */
void FriendWidget::startCall()
{
    hasActiveCallSession = true;
    updateStatusLight();
}

/*
 * @brief FriendWidget::stopCall shut down the on call indicator.
 */
void FriendWidget::stopCall()
{
    hasActiveCallSession = false;
    updateStatusLight();
}

void FriendWidget::updateStatusLight()
{
    auto* const frnd = chatroom->getFriend();
    const bool event = frnd->getEventFlag();
    const Status::Status st = frnd->getStatus();
    // 【自定义】状态灯统一用自绘实心圆点：在线绿 / 离开黄 / 忙碌红 / 离线红
    if (st == Status::Status::Blocked) {
        // 屏蔽保持原红叉图标
        stopEventBlink();
        statusPic.setPixmap(QPixmap(Status::getIconPath(st, event)));
        statusPic.setMargin(event ? 1 : 3);
        repositionStatusOverlay();
    } else {
        /* 【自定义】按状态绘制：忙碌与离线都是红色，仅靠颜色无法区分，
         * 故交由 StatusDot 组件同时决定颜色与形状
         * （忙碌 = 红点加中间横杠，离线 = 纯红实心）。
         * 规则集中在一处，好友列表/分组/联系人弹窗共用同一份定义。 */
        const QColor color = StatusDot::colorFor(st);
        if (event) {
            // 【自定义】来消息时状态灯突兀闪：官方 event 通知黄 #CDBE41，0.6s 亮/暗脉冲
            startEventBlink(QColor(QStringLiteral("#FFFF00")));
        } else {
            stopEventBlink();
            /* 走按状态的入口：基类据此决定要不要在红点中间画横杠 */
            setStatusDotForStatus(st);
        }
    }

    if (event) {
        const Settings& s = settings;
        const uint32_t circleId = s.getFriendCircleID(frnd->getPublicKey());
        CircleWidget* circleWidget = CircleWidget::getFromID(circleId);
        if (circleWidget != nullptr) {
            circleWidget->setExpanded(true);
        }

        emit updateFriendActivity(*frnd);
    }
}

void FriendWidget::updateUnreadBadge(int count)
{
    if (unreadLabel == nullptr) {
        qWarning() << "updateUnreadBadge: unreadLabel 为空";
        return;
    }
    if (count <= 0 || isAvatarOnly()) {
        unreadLabel->hide();
        positionUnreadLabel();
        refreshAvatarBlink(); // 【自定义】未读清零：停止头像闪动并恢复
        return;
    }

    const QString text = count > 99 ? QStringLiteral("99+") : QString::number(count);
    const qreal scale = Style::uiScaleFactor();
    const int width = qRound((count > 99 ? 30 : (count > 9 ? 24 : 18)) * scale);
    unreadLabel->setText(text);
    unreadLabel->setFixedSize(width, qRound(18 * scale));
    unreadLabel->setStyleSheet(Style::scaleStyleSheet(QStringLiteral(
        "QLabel#unreadBadge { background-color: #e81123; color: #ffffff;"
        " border-radius: 9px; font-size: 11px; font-weight: 700; padding: 0px; }"), scale));
    unreadLabel->show();
    positionUnreadLabel();
    refreshAvatarBlink(); // 【自定义】有未读：按激活状态启动头像闪动
}

void FriendWidget::positionUnreadLabel()
{
    if (isAvatarOnly()) {
        if (signalBars) signalBars->hide();
        if (unreadLabel) unreadLabel->hide();
        return;
    }
    // 【自定义】布局右端给信号格让位：选中胶囊自绘时左右各留 8px（见
    // GenericChatroomWidget::paintEvent），为了让右端信号格落在胶囊**内部**
    // 而不是泡在胶囊外面，文本区右缘留白取 36px（信号格 20 + 右侧内缩 12 +
    // 中间 4 间隙），长名字不会被常驻信号格压住。compactChange 会整体重建布局
    // 把边距清零，那次重建伴随高度变化必触发 resizeEvent 回到本函数，故在此幂等恢复。
    const qreal scale = Style::uiScaleFactor();
    if (unreadLabel && !unreadLabel->isHidden()) {
        const int logicalWidth = unreadLabel->text().size() > 2 ? 30 : (unreadLabel->text().size() > 1 ? 24 : 18);
        const QSize badgeSize(qRound(logicalWidth * scale), qRound(18 * scale));
        if (unreadLabel->size() != badgeSize) {
            unreadLabel->setFixedSize(badgeSize);
            unreadLabel->setStyleSheet(Style::scaleStyleSheet(QStringLiteral(
                "QLabel#unreadBadge { background-color: #e81123; color: #fff; border-radius: 9px; font-size: 11px; font-weight: 700; padding: 0px; }"), scale));
        }
    }
    // 【自定义】信号格在非紧凑行内的右侧内缩：胶囊右缘在 width()-8，这里再往内
    // 收 4px，使信号格完全包在胶囊高亮里（此前贴在 width()-4，正好落在胶囊外）。
    const int kSignalBarsRightInset = qRound(12 * scale);
    if (signalBars != nullptr && mainLayout != nullptr) {
        signalBars->applyUiScale();
        const int gap = qRound(6 * scale);
        const int badgeWidth = unreadLabel && !unreadLabel->isHidden() ? unreadLabel->width() + gap : 0;
        const int kSignalBarsRightPad = kSignalBarsRightInset + signalBars->width() + gap + badgeWidth;
        const QMargins m = mainLayout->contentsMargins();
        if (m.right() != kSignalBarsRightPad) {
            mainLayout->setContentsMargins(m.left(), m.top(), kSignalBarsRightPad, m.bottom());
        }
        // 信号格常驻条目最右端（垂直居中，与未读气泡并排不重叠）
        signalBars->move(width() - signalBars->width() - kSignalBarsRightInset,
                         (height() - signalBars->height()) / 2);
        signalBars->raise();
    }

    if (unreadLabel == nullptr || unreadLabel->isHidden()) {
        return;
    }
    // 【自定义】取消非紧凑挪到头像右下角的做法：统一右侧垂直居中（同紧凑），状态灯仍留在头像右下角。
    // 有信号格时未读气泡贴其左侧，没有时保持原来的贴右边缘。
    int rightEdge = width() - qRound(4 * scale);
    if (signalBars != nullptr) {
        rightEdge = signalBars->x() - qRound(6 * scale);
    }
    unreadLabel->move(rightEdge - unreadLabel->width(), (height() - unreadLabel->height()) / 2);
    unreadLabel->raise();
}

void FriendWidget::resizeEvent(QResizeEvent* ev)
{
    GenericChatroomWidget::resizeEvent(ev);
    positionUnreadLabel();
}

QString FriendWidget::getStatusString() const
{
    auto* const frnd = chatroom->getFriend();
    const int status = static_cast<int>(frnd->getStatus());
    const bool event = frnd->getEventFlag();

    static const QVector<QString> names = {
        tr("在线"), tr("离开"), tr("忙碌"), tr("离线"), tr("已屏蔽"),
    };

    return event ? tr("新消息") : names.value(status);
}

const Friend* FriendWidget::getFriend() const
{
    return chatroom->getFriend();
}

const Chat* FriendWidget::getChat() const
{
    return getFriend();
}

bool FriendWidget::isFriend() const
{
    return true;
}

bool FriendWidget::isConference() const
{
    return false;
}

bool FriendWidget::isOnline() const
{
    const auto* const frnd = getFriend();
    return Status::isOnline(frnd->getStatus());
}

bool FriendWidget::widgetIsVisible() const
{
    return isVisible();
}

QString FriendWidget::getNameItem() const
{
    return nameLabel->fullText();
}

QDateTime FriendWidget::getLastActivity() const
{
    auto* const frnd = chatroom->getFriend();
    return settings.getFriendActivity(frnd->getPublicKey());
}

QWidget* FriendWidget::getWidget()
{
    return this;
}

void FriendWidget::setWidgetVisible(bool visible)
{
    setVisible(visible);
}

int FriendWidget::getCircleId() const
{
    return chatroom->getCircleId();
}

void FriendWidget::resetEventFlags()
{
    chatroom->resetEventFlags();
}

void FriendWidget::onAvatarSet(const ToxPk& friendPk, const QPixmap& pic)
{
    auto* const frnd = chatroom->getFriend();
    if (friendPk != frnd->getPublicKey()) {
        return;
    }

    // 【修复】pic 可能只是 loadAvatar 兜底生成的文字头像（好友无自定义头像时）。
    // 不能据此就把 isDefaultAvatar 置 false，否则好友改名后 displayedNameChanged 里
    // `if (isDefaultAvatar)` 门控会把侧栏头像刷新整个堵死，头像永远是"死的"。
    // 只有好友确实拥有自定义头像时才视为非默认头像（不再需要按名字重新生成）。
    isDefaultAvatar = profile.loadAvatarData(friendPk).isEmpty();
    setAvatarPixmap(pic);
}

void FriendWidget::onAvatarRemoved(const ToxPk& friendPk)
{
    auto* const frnd = chatroom->getFriend();
    if (friendPk != frnd->getPublicKey()) {
        return;
    }

    isDefaultAvatar = true;
    setAvatarPixmap(generateLetterAvatar(frnd->getDisplayedName(), 96,
        frnd->getPublicKey().getByteArray()));
}

void FriendWidget::mousePressEvent(QMouseEvent* ev)
{
    if (ev->button() == Qt::LeftButton) {
        dragStartPos = ev->pos();
    }

    GenericChatroomWidget::mousePressEvent(ev);
}

void FriendWidget::mouseMoveEvent(QMouseEvent* ev)
{
    if (!(ev->buttons() & Qt::LeftButton)) {
        return;
    }

    const int distance = (dragStartPos - ev->pos()).manhattanLength();
    if (distance > QApplication::startDragDistance()) {
        auto* mdata = new QMimeData;
        const Friend* frnd = getFriend();
        mdata->setText(frnd->getDisplayedName());
        mdata->setData("toxPk", frnd->getPublicKey().getByteArray());

        auto* drag = new QDrag(this);
        drag->setMimeData(mdata);
        drag->setPixmap(avatar->getPixmap());
        drag->exec(Qt::CopyAction | Qt::MoveAction);
    }
}
