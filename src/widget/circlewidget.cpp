/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2015-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "circlewidget.h"

#include "conferencewidget.h"
#include "contentdialog.h"
#include "friendlistwidget.h"
#include "friendwidget.h"
#include "src/widget/menu/contextmenu.h"
#include "widget.h"

#include "src/conferencelist.h"
#include "src/friendlist.h"
#include "src/model/friend.h"
#include "src/model/conference.h"
#include "src/persistence/settings.h"
#include "src/widget/form/chatform.h"
#include "tool/croppinglabel.h"

#include <QBoxLayout>
#include <QDragEnterEvent>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QVariant>
#include <QPointer>

#include <cassert>

QHash<int, CircleWidget*> CircleWidget::circleList;

CircleWidget::CircleWidget(const Core& core_, FriendListWidget* parent, int id_, Settings& settings_,
                           Style& style_, IMessageBoxManager& messageBoxManager_,
                           FriendList& friendList_, ConferenceList& conferenceList_, Profile& profile_)
    : CategoryWidget(settings_.getCompactLayout(), settings_, style_, parent)
    , id(id_)
    , core{core_}
    , settings{settings_}
    , style{style_}
    , messageBoxManager{messageBoxManager_}
    , friendList{friendList_}
    , conferenceList{conferenceList_}
    , profile{profile_}
{
    listOwner = parent;
    setName(settings.getCircleName(id), false);
    circleList[id] = this;

    connect(nameLabel, &CroppingLabel::editFinished, this, [this](const QString& newName) {
        if (!removing && !newName.isEmpty())
            emit renameRequested(this, newName);
    });

    connect(nameLabel, &CroppingLabel::editRemoved, this, [this]() {
        if (isCompact())
            nameLabel->minimizeMaximumWidth();
    });

    setExpanded(settings.getCircleExpanded(id), false);
    updateStatus();
}

CircleWidget::~CircleWidget()
{
    if (circleList.value(id) == this)
        circleList.remove(id);
}

void CircleWidget::editName()
{
    CategoryWidget::editName();
}

CircleWidget* CircleWidget::getFromID(int id)
{
    auto circleIt = circleList.find(id);

    if (circleIt != circleList.end())
        return circleIt.value();

    return nullptr;
}

void CircleWidget::contextMenuEvent(QContextMenuEvent* event)
{
    if (removing) return;
    const QPointer<CircleWidget> alive(this);
    QMenu menu;
    // 【右键菜单统一外观】统一由 ContextMenu 应用主题，避免外观不一致
    ContextMenu::applyTheme(&menu);
    QAction* renameAction = menu.addAction(tr("重命名分组"));
    QAction* removeAction = menu.addAction(tr("删除分组"));

    // 【自定义】分组名右键新增「加入分组」子菜单：把整个分组下的全部好友/群聊
    // 一起移入所选目标分组，实现整组搬家
    QMenu* circleMenu = menu.addMenu(QIcon(QStringLiteral(":/themes/default/chatForm/menuGroupPlus.svg")), tr("加入分组"));
    for (int i = 0; i < settings.getCircleCount(); ++i) {
        if (i == id || !settings.circleAcceptsScope(i, settings.getCircleScope(id))) {
            continue; // 目标不能是自己
        }
        CircleWidget* target = CircleWidget::getFromID(i);
        if (target == nullptr) {
            continue;
        }
        QAction* circleAction = circleMenu->addAction(QIcon(QStringLiteral(":/themes/default/fileTransferInstance/dir.svg")), settings.getCircleName(i));
        connect(circleAction, &QAction::triggered, this,
                [this, i] { moveMembersToCircle(i); });
    }
    circleMenu->setEnabled(circleMenu->actions().size() > 0);

    QAction* selectedItem = menu.exec(mapToGlobal(event->pos()));
    if (!alive || removing) return;

    if (selectedItem != nullptr) {
        if (selectedItem == renameAction) {
            editName();
        } else if (selectedItem == removeAction) {
            if (listOwner) listOwner->removeCircleWidget(this);
            return; // this 已调度删除，不能再访问任何成员
        }
    }

    setContainerAttribute(Qt::WA_UnderMouse, false);
}

void CircleWidget::dragEnterEvent(QDragEnterEvent* event)
{
    if (event->mimeData()->hasFormat("toxPk")) {
        const ToxPk toxPk(event->mimeData()->data("toxPk"));
        Friend* f = friendList.findFriend(toxPk);
        if (f != nullptr)
            event->acceptProposedAction();
    } else if (event->mimeData()->hasFormat("conferenceId")) {
        const QByteArray confId = event->mimeData()->data("conferenceId");
        Conference* c = conferenceList.findConference(ConferenceId(confId));
        if (c != nullptr)
            event->acceptProposedAction();
    }

    setContainerAttribute(Qt::WA_UnderMouse, true); // Simulate hover.
}

void CircleWidget::dragLeaveEvent(QDragLeaveEvent* event)
{
    std::ignore = event;
    setContainerAttribute(Qt::WA_UnderMouse, false);
}

void CircleWidget::dropEvent(QDropEvent* event)
{
    if (removing) { event->ignore(); return; }
    setExpanded(true, false);

    QObject* o = event->source();

    if (event->mimeData()->hasFormat("toxPk")) {
        // 拖放好友
        auto* widget = qobject_cast<FriendWidget*>(o);
        if (widget == nullptr)
            return;

        const ToxPk toxPk{event->mimeData()->data("toxPk")};
        Friend* f = friendList.findFriend(toxPk);
        if (f == nullptr)
            return;

        const int circleId = settings.getFriendCircleID(toxPk);
        CircleWidget* circleWidget = getFromID(circleId);

        addFriendWidget(widget, f->getStatus());
        settings.savePersonal();

        if (circleWidget != nullptr)
            circleWidget->updateStatus();

    } else if (event->mimeData()->hasFormat("conferenceId")) {
        // 拖放群组
        auto* confWgt = qobject_cast<ConferenceWidget*>(o);
        if (confWgt == nullptr)
            return;

        const QByteArray confId = event->mimeData()->data("conferenceId");
        Conference* c = conferenceList.findConference(ConferenceId(confId));
        if (c == nullptr)
            return;

        const int oldCircleId = settings.getConferenceCircleID(confId);
        CircleWidget* oldCircle = getFromID(oldCircleId);

        addConferenceWidget(confWgt);
        settings.savePersonal();

        if (oldCircle != nullptr)
            oldCircle->updateStatus();
    }

    event->acceptProposedAction();
    setContainerAttribute(Qt::WA_UnderMouse, false);
    if (listOwner) listOwner->refreshCircles();
}

void CircleWidget::onSetName()
{
    if (removing) return;
    settings.setCircleName(id, getName());
}

void CircleWidget::onExpand()
{
    if (removing) return;
    settings.setCircleExpanded(id, isExpanded());
    settings.savePersonal();
}

void CircleWidget::onAddFriendWidget(FriendWidget* w)
{
    const Friend* f = w->getFriend();
    const ToxPk toxId = f->getPublicKey();
    settings.setFriendCircleID(toxId, id);
}

void CircleWidget::onAddConferenceWidget(ConferenceWidget* w)
{
    // 将群组关联到当前分组
    settings.setConferenceCircleID(w->getConference()->getPersistentId().getByteArray(), id);
}

void CircleWidget::addFriendWidget(FriendWidget* widget, Status::Status status)
{
    auto* target = listOwner ? listOwner->circleForMember(id, false) : nullptr;
    if (!target) return;
    if (target != this) { target->addFriendWidget(widget, status); target->setExpanded(true); return; }
    CategoryWidget::addFriendWidget(widget, status);
}

void CircleWidget::addConferenceWidget(ConferenceWidget* w)
{
    auto* target = listOwner ? listOwner->circleForMember(id, true) : nullptr;
    if (!target) return;
    if (target != this) { target->addConferenceWidget(w); target->setExpanded(true); return; }
    CategoryWidget::addConferenceWidget(w);
}

void CircleWidget::removeConferenceWidget(ConferenceWidget* w)
{
    // 移除群组时清除分圈关联
    settings.setConferenceCircleID(w->getConference()->getPersistentId().getByteArray(), -1);
    CategoryWidget::removeConferenceWidget(w);
}

void CircleWidget::updateID(int index)
{
    // For when a circle gets destroyed, another takes its id.
    // This function updates all friends widgets for this new id.

    if (id == index) {
        return;
    }

    id = index;
    circleList[id] = this;

    for (int i = 0; i < friendOnlineLayout()->count(); ++i) {
        const QWidget* w = friendOnlineLayout()->itemAt(i)->widget();
        const auto* friendWidget = qobject_cast<const FriendWidget*>(w);

        if (friendWidget != nullptr) {
            const Friend* f = friendWidget->getFriend();
            settings.setFriendCircleID(f->getPublicKey(), id);
        }
    }

    for (int i = 0; i < friendOfflineLayout()->count(); ++i) {
        const QWidget* w = friendOfflineLayout()->itemAt(i)->widget();
        const auto* friendWidget = qobject_cast<const FriendWidget*>(w);

        if (friendWidget != nullptr) {
            const Friend* f = friendWidget->getFriend();
            settings.setFriendCircleID(f->getPublicKey(), id);
        }
    }

    // 更新分圈内所有群组的 circleID
    for (int i = 0; i < conferenceLayout()->count(); ++i) {
        const QWidget* w = conferenceLayout()->itemAt(i)->widget();
        const auto* confWidget = qobject_cast<const ConferenceWidget*>(w);
        if (confWidget != nullptr) {
            settings.setConferenceCircleID(
                confWidget->getConference()->getPersistentId().getByteArray(), id);
        }
    }
}

void CircleWidget::moveMembersToCircle(int targetId)
{
    // 先收集全部成员，再逐个迁移（moveToCircle 会改变布局，不能在遍历中删除）
    QVector<FriendWidget*> friends;
    QVector<ConferenceWidget*> conferences;

    auto collectFriendsFrom = [&friends](const QLayout* layout) {
        for (int i = 0; i < layout->count(); ++i) {
            auto* w = layout->itemAt(i)->widget();
            auto* friendWidget = qobject_cast<FriendWidget*>(w);
            if (friendWidget != nullptr) {
                friends.append(friendWidget);
            }
        }
    };
    collectFriendsFrom(friendOnlineLayout());
    collectFriendsFrom(friendOfflineLayout());

    for (int i = 0; i < conferenceLayout()->count(); ++i) {
        auto* w = conferenceLayout()->itemAt(i)->widget();
        auto* confWidget = qobject_cast<ConferenceWidget*>(w);
        if (confWidget != nullptr) {
            conferences.append(confWidget);
        }
    }

    for (FriendWidget* friendWidget : friends) {
        friendWidget->moveToCircle(targetId);
    }
    for (ConferenceWidget* confWidget : conferences) {
        confWidget->moveToCircle(targetId);
    }
}
