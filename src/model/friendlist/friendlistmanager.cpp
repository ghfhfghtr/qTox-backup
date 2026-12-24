/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2021 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "friendlistmanager.h"

#include <QWidget>
#include <QTimer>

FriendListManager::FriendListManager(int countContacts_, QObject* parent)
    : QObject(parent)
{
    countContacts = countContacts_;
}

QVector<FriendListManager::IFriendListItemPtr> FriendListManager::getItems() const
{
    return items;
}

bool FriendListManager::needHideCircles() const
{
    return hideCircles;
}

bool FriendListManager::getPositionsChanged() const
{
    return positionsChanged;
}

bool FriendListManager::getConferencesOnTop() const
{
    return conferencesOnTop;
}

void FriendListManager::addFriendListItem(IFriendListItem* item)
{
    if (item->isConference() && item->getWidget() != nullptr) {
        items.push_back(IFriendListItemPtr(item, [](IFriendListItem* conferenceItem) {
            conferenceItem->getWidget()->deleteLater();
        }));
    } else {
        items.push_back(IFriendListItemPtr(item));
    }

    if (countContacts <= items.size()) {
        countContacts = 0;
        setSortRequired();
    }
}

void FriendListManager::removeFriendListItem(IFriendListItem* item)
{
    removeAll(item);
    setSortRequired();
}

void FriendListManager::sortByName()
{
    byName = true;
    updatePositions();
}

void FriendListManager::sortByActivity()
{
    byName = false;
    updatePositions();
}

void FriendListManager::resetParents()
{
    for (auto& item : items) {
        IFriendListItem* itemTmp = item.get();
        if (itemTmp != nullptr && itemTmp->getWidget() != nullptr) {
            itemTmp->getWidget()->setParent(nullptr);
        }
    }
}

void FriendListManager::setFilter(const QString& searchString, bool hideOnline, bool hideOffline,
                                  bool hideConferences, bool hideFriends)
{
    if (filterParams.searchString == searchString && filterParams.hideOnline == hideOnline
        && filterParams.hideOffline == hideOffline && filterParams.hideConferences == hideConferences
        && filterParams.hideFriends == hideFriends) {
        return;
    }
    filterParams.searchString = searchString;
    filterParams.hideOnline = hideOnline;
    filterParams.hideOffline = hideOffline;
    filterParams.hideConferences = hideConferences;
    filterParams.hideFriends = hideFriends;

    setSortRequired();
}

void FriendListManager::applyFilter()
{
    const QString searchString = filterParams.searchString;

    for (const IFriendListItemPtr& itemTmp : items) {
        // 一次计算最终状态，禁止先显示再隐藏造成布局和滚动范围往返变化。
        const bool visible = (searchString.isEmpty()
                              || itemTmp->getNameItem().contains(searchString, Qt::CaseInsensitive))
            && !(filterParams.hideOnline && itemTmp->isOnline() && itemTmp->isFriend())
            && !(filterParams.hideOffline && !itemTmp->isOnline())
            && !(filterParams.hideConferences && itemTmp->isConference())
            && !(filterParams.hideFriends && itemTmp->isFriend());
        itemTmp->setWidgetVisible(visible);
    }

    hideCircles = filterParams.hideOnline && filterParams.hideOffline;
}

void FriendListManager::updatePositions()
{
    positionsChanged = true;

    if (byName) {
        auto sortName = [&](const IFriendListItemPtr& a, const IFriendListItemPtr& b) {
            return cmpByName(a, b);
        };
        if (!needSort) {
            if (std::is_sorted(items.begin(), items.end(), sortName)) {
                positionsChanged = false;
                return;
            }
        }
        std::stable_sort(items.begin(), items.end(), sortName);

    } else {
        auto sortActivity = [&](const IFriendListItemPtr& a, const IFriendListItemPtr& b) {
            return cmpByActivity(a, b);
        };
        if (!needSort) {
            if (std::is_sorted(items.begin(), items.end(), sortActivity)) {
                positionsChanged = false;
                return;
            }
        }
        std::stable_sort(items.begin(), items.end(), sortActivity);
    }

    needSort = false;
}

void FriendListManager::setSortRequired()
{
    needSort = true;
    // 档案加载会连续创建大量联系人。逐条同步重排会重复销毁和重建整列布局，
    // 在 32 位设备上会让登录后的首帧长时间无响应；同一事件轮只需要最终状态。
    if (itemsChangedQueued) return;
    itemsChangedQueued = true;
    QTimer::singleShot(0, this, [this] {
        itemsChangedQueued = false;
        emit itemsChanged();
    });
}

void FriendListManager::setConferencesOnTop(bool v)
{
    conferencesOnTop = v;
}

void FriendListManager::removeAll(IFriendListItem* item)
{
    for (int i = 0; i < items.size(); ++i) {
        if (items[i].get() == item) {
            items.remove(i);
            --i;
        }
    }
}

bool FriendListManager::cmpByName(const IFriendListItemPtr& a, const IFriendListItemPtr& b) const
{
    if (a->isConference() && !b->isConference()) {
        if (conferencesOnTop) {
            return true;
        }
        return !b->isOnline();
    }

    if (!a->isConference() && b->isConference()) {
        if (conferencesOnTop) {
            return false;
        }
        return a->isOnline();
    }

    if (a->isOnline() && !b->isOnline()) {
        return true;
    }

    if (!a->isOnline() && b->isOnline()) {
        return false;
    }

    return a->getNameItem().toUpper() < b->getNameItem().toUpper();
}

bool FriendListManager::cmpByActivity(const IFriendListItemPtr& a, const IFriendListItemPtr& b)
{
    if (a->isConference() || b->isConference()) {
        if (a->isConference() && !b->isConference()) {
            return true;
        }

        if (!a->isConference() && b->isConference()) {
            return false;
        }
        return a->getNameItem().toUpper() < b->getNameItem().toUpper();
    }

    const QDateTime dateA = a->getLastActivity();
    const QDateTime dateB = b->getLastActivity();
    if (dateA.date() == dateB.date()) {
        if (a->isOnline() && !b->isOnline()) {
            return true;
        }

        if (!a->isOnline() && b->isOnline()) {
            return false;
        }
        return a->getNameItem().toUpper() < b->getNameItem().toUpper();
    }

    return a->getLastActivity() > b->getLastActivity();
}
