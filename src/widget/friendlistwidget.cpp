/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "friendlistwidget.h"

#include "circlewidget.h"
#include "conferencewidget.h"
#include "friendwidget.h"
#include "widget.h"

#include "src/core/core.h"
#include "src/friendlist.h"
#include "src/model/conference.h"
#include "src/model/friend.h"
#include "src/model/friendlist/friendlistmanager.h"
#include "src/model/status.h"
#include "src/persistence/settings.h"
#include "src/widget/categorywidget.h"

#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QGridLayout>
#include <QScrollBar>
#include <QMimeData>
#include <QScrollArea>
#include <QTimer>
#include <QSignalBlocker>
#include <QDebug>
#include <QScopeGuard>
#include <QElapsedTimer>
#include <QScopedValueRollback>
#include "src/persistence/errorlogpath.h"

#include <cassert>

namespace {
enum class Time
{
    Today,
    Yesterday,
    ThisWeek,
    ThisMonth,
    Month1Ago,
    Month2Ago,
    Month3Ago,
    Month4Ago,
    Month5Ago,
    LongAgo,
    Never
};

const int LAST_TIME = static_cast<int>(Time::Never);

Time getTimeBucket(const QDateTime& date)
{
    if (date == QDateTime()) {
        return Time::Never;
    }

    const QDate today = QDate::currentDate();
    // clang-format off
    const QMap<Time, QDate> dates {
        { Time::Today,     today.addDays(0)    },
        { Time::Yesterday, today.addDays(-1)   },
        { Time::ThisWeek,  today.addDays(-6)   },
        { Time::ThisMonth, today.addMonths(-1) },
        { Time::Month1Ago, today.addMonths(-2) },
        { Time::Month2Ago, today.addMonths(-3) },
        { Time::Month3Ago, today.addMonths(-4) },
        { Time::Month4Ago, today.addMonths(-5) },
        { Time::Month5Ago, today.addMonths(-6) },
    };
    // clang-format on

    for (const Time time : dates.keys()) {
        if (dates[time] <= date.date()) {
            return time;
        }
    }

    return Time::LongAgo;
}

QDateTime getActiveTimeFriend(const Friend* contact, Settings& settings)
{
    return settings.getFriendActivity(contact->getPublicKey());
}

qint64 timeUntilTomorrow()
{
    const QDateTime now = QDateTime::currentDateTime();
    QDateTime tomorrow = now.addDays(1); // Tomorrow.
    tomorrow.setTime(QTime());           // Midnight.
    return now.msecsTo(tomorrow);
}
} // namespace

FriendListWidget::FriendListWidget(const Core& core_, Widget* parent, Settings& settings_,
                                   Style& style_, IMessageBoxManager& messageBoxManager_,
                                   FriendList& friendList_, ConferenceList& conferenceList_,
                                   Profile& profile_, bool conferencesOnTop)
    : QWidget(parent)
    , core{core_}
    , settings{settings_}
    , style{style_}
    , messageBoxManager{messageBoxManager_}
    , friendList{friendList_}
    , conferenceList{conferenceList_}
    , profile{profile_}
{
    const int countContacts = core.getFriendList().size();
    manager = new FriendListManager(countContacts, this);
    manager->setConferencesOnTop(conferencesOnTop);
    connect(manager, &FriendListManager::itemsChanged, this, &FriendListWidget::itemsChanged);
    connect(&settings, &Settings::unreadFriendsOnTopChanged, this,
            [this](bool) { manager->setSortRequired(); });

    listLayout = new QVBoxLayout;
    setLayout(listLayout);
    setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
    listLayout->setSpacing(0);
    listLayout->setContentsMargins(0, 0, 0, 0);

    mode = settings.getFriendSortingMode();

    dayTimer = new QTimer(this);
    dayTimer->setObjectName("dayTimer");
    dayTimer->setTimerType(Qt::VeryCoarseTimer);
    connect(dayTimer, &QTimer::timeout, this, &FriendListWidget::dayTimeout);
    dayTimer->start(timeUntilTomorrow());

    setAcceptDrops(true);
    diagnosticTimer = new QTimer(this);
    diagnosticTimer->setSingleShot(true);
    diagnosticTimer->setInterval(1000);
    connect(diagnosticTimer, &QTimer::timeout, this, [this] {
        qtoxDiagnosticEvent("侧栏", "条目变化汇总", QStringLiteral(
            "列表=%1 最近原因=%2 条目=%3 显示=%4 隐藏=%5 尺寸变化=%6 换父窗口=%7 排序外显隐=%8 列表尺寸=%9x%10 重绘=%11 布局请求=%12")
            .arg(reinterpret_cast<quintptr>(this), 0, 16).arg(QString::fromUtf8(lastRefreshReason))
            .arg(manager->getItems().size()).arg(diagnosticShow).arg(diagnosticHide)
            .arg(diagnosticResize).arg(diagnosticParent).arg(diagnosticOutsideLayout).arg(width()).arg(height())
            .arg(diagnosticPaint).arg(diagnosticLayoutRequests), 5000);
        diagnosticShow = diagnosticHide = diagnosticResize = diagnosticParent = diagnosticOutsideLayout = 0;
        diagnosticPaint = diagnosticLayoutRequests = 0;
    });
    installEventFilter(this);
}

FriendListWidget::~FriendListWidget()
{
    for (int i = 0; i < settings.getCircleCount(); ++i) {
        CircleWidget* circle = CircleWidget::getFromID(i);
        delete circle;
    }
}

void FriendListWidget::setMode(SortingMode mode_)
{
    const QScopedValueRollback<const char*> reason(refreshReason, "切换排序方式");
    if (mode == mode_)
        return;

    mode = mode_;
    settings.setFriendSortingMode(mode);

    manager->setSortRequired();
}

void FriendListWidget::sortByMode()
{
    lastRefreshReason = refreshReason;
    qtoxDiagnosticEvent("侧栏", "排序请求", QStringLiteral("原因=%1 条目=%2 排序模式=%3")
        .arg(QString::fromUtf8(refreshReason)).arg(manager->getItems().size()).arg(int(mode)), 5000);
    if (mode == SortingMode::Name) manager->sortByName();
    else manager->sortByActivity();
    if (!manager->getPositionsChanged()) {
        qtoxDiagnosticEvent("侧栏", "排序无需变化", QStringLiteral("原因=%1 条目=%2")
            .arg(QString::fromUtf8(refreshReason)).arg(manager->getItems().size()), 5000);
        return;
    }

    QScrollArea* scrollArea = nullptr;
    for (auto* ancestor = parentWidget(); ancestor; ancestor = ancestor->parentWidget()) {
        if ((scrollArea = qobject_cast<QScrollArea*>(ancestor))) break;
    }
    const int savedScrollValue = scrollArea ? scrollArea->verticalScrollBar()->value() : 0;
    const QSize oldSize = size();
    const int oldRange = scrollArea ? scrollArea->verticalScrollBar()->maximum() : 0;
    const QScopedValueRollback<bool> layoutGuard(updatingLayout, true);
    const bool updatesWereEnabled = updatesEnabled();
    QElapsedTimer elapsed;
    elapsed.start();
    setUpdatesEnabled(false);
    const auto finishUpdate = qScopeGuard([&] {
        listLayout->activate();
        if (scrollArea) scrollArea->verticalScrollBar()->setValue(savedScrollValue);
        setUpdatesEnabled(updatesWereEnabled);
        qtoxDiagnosticEvent("侧栏", "排序完成", QStringLiteral(
            "原因=%1 条目=%2 分组=%3 耗时毫秒=%4 滚动=%5->%6 范围=%7->%8 尺寸=%9x%10->%11x%12")
            .arg(QString::fromUtf8(refreshReason)).arg(manager->getItems().size()).arg(settings.getCircleCount())
            .arg(elapsed.elapsed()).arg(savedScrollValue).arg(scrollArea ? scrollArea->verticalScrollBar()->value() : 0)
            .arg(oldRange).arg(scrollArea ? scrollArea->verticalScrollBar()->maximum() : 0)
            .arg(oldSize.width()).arg(oldSize.height()).arg(width()).arg(height()), 5000, elapsed.elapsed() > 100);
    });

    QVector<FriendWidget*> unreadFriends;
    if (settings.getUnreadFriendsOnTop()) {
        for (const auto& item : manager->getItems()) {
            auto* friendWidget = item->isFriend() ? qobject_cast<FriendWidget*>(item->getWidget()) : nullptr;
            if (friendWidget && friendWidget->getFriend()->getUnreadMessages() > 0)
                unreadFriends.push_back(friendWidget);
        }
        std::stable_sort(unreadFriends.begin(), unreadFriends.end(), [this](FriendWidget* a, FriendWidget* b) {
            return unreadOrder.value(a->getFriend()) > unreadOrder.value(b->getFriend());
        });
    }

    if (mode == SortingMode::Name) {
        if (activityLayout) {
            cleanMainLayout();
        } else {
            // 同一列表内重排只移动布局项，不改变好友或分组的父窗口与可见状态。
            while (auto* item = listLayout->takeAt(0)) delete item;
        }

        for (int i = 0; i < settings.getCircleCount(); ++i) {
            addCircleWidget(i);
        }

        for (auto* friendWidget : unreadFriends) {
            const int circleId = settings.getFriendCircleID(friendWidget->getFriend()->getPublicKey());
            if (auto* circle = CircleWidget::getFromID(circleId))
                circle->removeFriendWidget(friendWidget, friendWidget->getFriend()->getStatus());
            listLayout->addWidget(friendWidget);
        }

        const QVector<std::shared_ptr<IFriendListItem>> itemsTmp = manager->getItems(); // Sorted items
        QVector<IFriendListItem*> friendItems; // Items that are not included in the circle
        int posByName = 0;                     // Needed for scroll contacts
        // Linking a friend with a circle and setting scroll position
        for (const auto& i : itemsTmp) {
            if (i->isFriend() && unreadFriends.contains(qobject_cast<FriendWidget*>(i->getWidget())))
                continue;
            const int circleId = i->getCircleId();
            if (circleId >= 0) {
                CircleWidget* circleWgt = CircleWidget::getFromID(circleId);
                if (circleWgt != nullptr) {
                    // 好友和群聊共用分组归属接口，统一放入各自分组。
                    if (i->isFriend()) {
                        auto* frndTmp = qobject_cast<FriendWidget*>(i->getWidget());
                        if (frndTmp != nullptr) {
                            circleWgt->addFriendWidget(frndTmp, frndTmp->getFriend()->getStatus());
                        }
                    } else if (auto* conference = qobject_cast<ConferenceWidget*>(i->getWidget())) {
                        circleWgt->addConferenceWidget(conference);
                    }
                    continue;
                }
            }
            // Place the item without the circle in the vector and set the position
            i->setNameSortedPos(posByName++);
            friendItems.push_back(i.get());
        }

        // Add conferences and friends without circles
        for (auto& friendItem : friendItems) {
            listLayout->addWidget(friendItem->getWidget());
        }

        // TODO: Try to remove
        manager->applyFilter();

        {
            // Sorts circles alphabetically and adds them to the layout
            QVector<CircleWidget*> circles;
            for (int i = 0; i < settings.getCircleCount(); ++i) {
                CircleWidget* c = CircleWidget::getFromID(i);
                if (c != nullptr) {
                    circles.push_back(c);
                }
            }

            std::sort(circles.begin(), circles.end(), [](CircleWidget* a, CircleWidget* b) {
                return a->getName().toUpper() < b->getName().toUpper();
            });

            for (auto* circle : circles) {
                if (circle == nullptr) continue;

                const QVector<std::shared_ptr<IFriendListItem>> itemsInCircle =
                    getItemsFromCircle(circle);
                for (const auto& j : itemsInCircle) {
                    j->setNameSortedPos(posByName++);
                }

                listLayout->addWidget(circle);
                applyCircleSearch(*circle);
            }
        }
    } else if (mode == SortingMode::Activity) {

        cleanMainLayout();

        const QLocale ql(settings.getTranslationInUse());
        const QDate today = QDate::currentDate();
#define COMMENT "Category for sorting friends by activity"
        // clang-format off
        const QMap<Time, QString> names {
            { Time::Today,     tr("今天",                      COMMENT) },
            { Time::Yesterday, tr("昨天",                  COMMENT) },
            { Time::ThisWeek,  tr("最近 7 天",                COMMENT) },
            { Time::ThisMonth, tr("本月",                 COMMENT) },
            { Time::LongAgo,   tr("6 个月以上",        COMMENT) },
            { Time::Never,     tr("从未",                      COMMENT) },
            { Time::Month1Ago, ql.monthName(today.addMonths(-1).month()) },
            { Time::Month2Ago, ql.monthName(today.addMonths(-2).month()) },
            { Time::Month3Ago, ql.monthName(today.addMonths(-3).month()) },
            { Time::Month4Ago, ql.monthName(today.addMonths(-4).month()) },
            { Time::Month5Ago, ql.monthName(today.addMonths(-5).month()) },
        };
// clang-format on
#undef COMMENT

        const QVector<std::shared_ptr<IFriendListItem>> itemsTmp = manager->getItems();

        for (auto* friendWidget : unreadFriends) listLayout->addWidget(friendWidget);

        for (const auto& i : itemsTmp) {
            if (i->isFriend() && unreadFriends.contains(qobject_cast<FriendWidget*>(i->getWidget())))
                continue;
            listLayout->addWidget(i->getWidget());
        }

        activityLayout = new QVBoxLayout();
        const bool compact = settings.getCompactLayout();
        for (const Time t : names.keys()) {
            auto* category = new CategoryWidget(compact, settings, style, this);
            category->setAvatarOnly(avatarOnly_);
            category->setName(names[t]);
            activityLayout->addWidget(category);
        }

        // TODO: Try to remove
        manager->applyFilter();

        // Insert widgets to CategoryWidget
        for (const auto& i : itemsTmp) {
            if (i->isFriend()) {
                if (unreadFriends.contains(qobject_cast<FriendWidget*>(i->getWidget()))) continue;
                const int timeIndex = static_cast<int>(getTimeBucket(i->getLastActivity()));
                QWidget* widget = activityLayout->itemAt(timeIndex)->widget();
                auto* categoryWidget = qobject_cast<CategoryWidget*>(widget);
                auto* frnd = qobject_cast<FriendWidget*>(i->getWidget());
                if (!isVisible() || (isVisible() && frnd->isVisible())) {
                    categoryWidget->addFriendWidget(frnd, frnd->getFriend()->getStatus());
                }
            }
        }

        // Hide empty categories
        for (int i = 0; i < activityLayout->count(); ++i) {
            QWidget* widget = activityLayout->itemAt(i)->widget();
            auto* categoryWidget = qobject_cast<CategoryWidget*>(widget);
            categoryWidget->setVisible(categoryWidget->hasChatRooms());
        }

        listLayout->addLayout(activityLayout);
    }

}

/**
 * @brief Clears the listLayout by performing the creation and ownership inverse of sortByMode.
 */
void FriendListWidget::cleanMainLayout()
{
    // 切换排序分类时先把聊天条目迁回本列表，不能临时变成顶层窗口。
    for (const auto& item : manager->getItems()) {
        if (auto* widget = item->getWidget(); widget && widget->parentWidget() != this)
            widget->setParent(this);
    }

    QLayoutItem* itemForDel;
    while ((itemForDel = listLayout->takeAt(0)) != nullptr) {
        listLayout->removeWidget(itemForDel->widget());
        QWidget* wgt = itemForDel->widget();
        if (wgt != nullptr) {
            wgt->hide();
        } else if (itemForDel->layout() != nullptr) {
            QLayout* layout = itemForDel->layout();
            QLayoutItem* itemTmp;
            while ((itemTmp = layout->takeAt(0)) != nullptr) {
                wgt = itemTmp->widget();
                delete wgt;
                delete itemTmp;
            }
        }
        delete itemForDel;
    }
    activityLayout = nullptr;
}

QWidget* FriendListWidget::getNextWidgetForName(IFriendListItem* currentPos, bool forward) const
{
    const int pos = currentPos->getNameSortedPos();
    int nextPos = forward ? pos + 1 : pos - 1;
    if (nextPos >= manager->getItems().size()) {
        nextPos = 0;
    } else if (nextPos < 0) {
        nextPos = manager->getItems().size() - 1;
    }

    for (int i = 0; i < manager->getItems().size(); ++i) {
        if (manager->getItems().at(i)->getNameSortedPos() == nextPos) {
            return manager->getItems().at(i)->getWidget();
        }
    }
    return nullptr;
}

QVector<std::shared_ptr<IFriendListItem>> FriendListWidget::getItemsFromCircle(CircleWidget* circle) const
{
    const QVector<std::shared_ptr<IFriendListItem>> itemsTmp = manager->getItems();
    QVector<std::shared_ptr<IFriendListItem>> itemsInCircle;
    for (const auto& i : itemsTmp) {
        const int circleId = i->getCircleId();
        if (CircleWidget::getFromID(circleId) == circle) {
            itemsInCircle.push_back(i);
        }
    }
    return itemsInCircle;
}

CategoryWidget* FriendListWidget::getTimeCategoryWidget(const Friend* frd) const
{
    const auto activityTime = getActiveTimeFriend(frd, settings);
    const int timeIndex = static_cast<int>(getTimeBucket(activityTime));
    QWidget* widget = activityLayout->itemAt(timeIndex)->widget();
    return qobject_cast<CategoryWidget*>(widget);
}

FriendListWidget::SortingMode FriendListWidget::getMode() const
{
    return mode;
}

void FriendListWidget::addConferenceWidget(ConferenceWidget* widget)
{
    const QScopedValueRollback<const char*> reason(refreshReason, "新增群聊条目");
    widget->installEventFilter(this);
    widget->setAvatarOnly(avatarOnly_);
    Conference* c = widget->getConference();
    connect(c, &Conference::titleChanged, this,
            [this, widget](const QString& author, const QString& name) {
                std::ignore = author;
                renameConferenceWidget(widget, name);  // 网络广播改名 → 更新标签+排序
            });
    connect(c, &Conference::displayedNameChanged, this,
            [this, widget](const QString& name) {
                renameConferenceWidget(widget, name);  // 本地别名修改 → 更新标签+排序
            });

    manager->addFriendListItem(widget);
}

void FriendListWidget::addFriendWidget(FriendWidget* w)
{
    const QScopedValueRollback<const char*> reason(refreshReason, "新增好友条目");
    w->installEventFilter(this);
    w->setAvatarOnly(avatarOnly_);
    const Friend* contact = w->getFriend();
    connect(contact, &Friend::unreadMessagesChanged, this, [this, contact](int count) {
        if (count > 0) unreadOrder[contact] = ++unreadSequence;
        else unreadOrder.remove(contact);
        if (settings.getUnreadFriendsOnTop()) manager->setSortRequired();
    });
    manager->addFriendListItem(w);
}

void FriendListWidget::removeConferenceWidget(ConferenceWidget* w)
{
    const QScopedValueRollback<const char*> reason(refreshReason, "移除群聊条目");
    // 从所属分组中移除群组
    const QByteArray confId = w->getConference()->getPersistentId().getByteArray();
    const int circleId = settings.getConferenceCircleID(confId);
    CircleWidget* circleWidget = CircleWidget::getFromID(circleId);
    if (circleWidget != nullptr) {
        circleWidget->removeConferenceWidget(w);
        emit searchCircle(*circleWidget);
    }
    settings.setConferenceCircleID(confId, -1);

    manager->removeFriendListItem(w);
}

void FriendListWidget::removeFriendWidget(FriendWidget* w)
{
    unreadOrder.remove(w->getFriend());
    const QScopedValueRollback<const char*> reason(refreshReason, "移除好友条目");
    const Friend* contact = w->getFriend();
    const int id = settings.getFriendCircleID(contact->getPublicKey());
    CircleWidget* circleWidget = CircleWidget::getFromID(id);
    if (circleWidget != nullptr) {
        circleWidget->removeFriendWidget(w, contact->getStatus());
        emit searchCircle(*circleWidget);
    }

    manager->removeFriendListItem(w);
}

void FriendListWidget::addCircleWidget(int id)
{
    std::ignore = createCircleWidget(id);
}

void FriendListWidget::addCircleWidget(FriendWidget* friendWidget)
{
    CircleWidget* circleWidget = createCircleWidget();
    if (circleWidget != nullptr) {
        if (friendWidget != nullptr) {
            const Friend* f = friendWidget->getFriend();
            circleWidget->addFriendWidget(friendWidget, f->getStatus());
            circleWidget->setExpanded(true);
        }

        if (window()->isActiveWindow())
            circleWidget->editName();

        manager->setSortRequired();
    }
}

CircleWidget* FriendListWidget::circleForMember(int id, bool conference)
{
    const auto previous = settings.getCircleScope(id);
    const int count = settings.getCircleCount();
    const int target = settings.resolveCircleForScope(id, conference ? Settings::CircleScope::Conferences : Settings::CircleScope::Friends);
    if (count != settings.getCircleCount() || previous != settings.getCircleScope(id))
        QTimer::singleShot(0, this, [this] { refreshCircles(); });
    return target >= 0 ? createCircleWidget(target) : nullptr;
}

void FriendListWidget::refreshCircles()
{
    manager->setSortRequired();
    searchChatRooms(searchText_, hideOnline_, hideOffline_, hideConferences_, hideFriends_);
}

void FriendListWidget::removeCircleWidget(CircleWidget* widget)
{
    const QScopedValueRollback<const char*> reason(refreshReason, "删除侧栏分组");
    if (!widget || widget->listOwner != this || widget->removing) return;
    const int id = widget->id;
    if (id < 0 || id >= settings.getCircleCount() || CircleWidget::getFromID(id) != widget) {
        qWarning() << "[CircleRemoval] invalid circle" << id;
        return;
    }
    qInfo() << "[CircleRemoval] begin" << id << "count" << settings.getCircleCount();
    widget->removing = true;
    {
        // 编号和所有权更新期间禁止同步重排；完成后只发布一次刷新。
        const QSignalBlocker guard(manager);
        widget->releaseChatroomWidgets(this);
        const int replaced = settings.removeCircle(id);
        auto* replacement = CircleWidget::getFromID(replaced);
        CircleWidget::circleList.remove(id);
        if (replaced != id && replacement) replacement->updateID(id);
        CircleWidget::circleList.remove(replaced);
        listLayout->removeWidget(widget);
        widget->hide();
        widget->deleteLater();
    }
    manager->setSortRequired();
    searchChatRooms(searchText_, hideOnline_, hideOffline_, hideConferences_, hideFriends_);
    qInfo() << "[CircleRemoval] complete" << id << "remaining" << settings.getCircleCount();
}

void FriendListWidget::searchChatRooms(const QString& searchString, bool hideOnline,
                                       bool hideOffline, bool hideConferences, bool hideFriends)
{
    const QScopedValueRollback<const char*> reason(refreshReason, "搜索或分类筛选");
    qtoxDiagnosticEvent("侧栏", "筛选请求", QStringLiteral("搜索长度=%1 隐藏在线=%2 隐藏离线=%3 隐藏群=%4 隐藏好友=%5 头像模式=%6")
        .arg(searchString.size()).arg(hideOnline).arg(hideOffline).arg(hideConferences).arg(hideFriends).arg(avatarOnly_), 2000);
    searchText_ = searchString;
    hideOnline_ = hideOnline;
    hideOffline_ = hideOffline;
    hideConferences_ = hideConferences;
    hideFriends_ = hideFriends;
    if (avatarOnly_) manager->setFilter({}, false, false, false, false);
    else manager->setFilter(searchString, hideOnline, hideOffline, hideConferences, hideFriends);
    if (mode == SortingMode::Name) {
        for (int id = 0; id < settings.getCircleCount(); ++id)
            if (auto* circle = CircleWidget::getFromID(id)) applyCircleSearch(*circle);
        manager->applyFilter();
    }
}

void FriendListWidget::setAvatarOnly(bool enabled)
{
    if (avatarOnly_ == enabled) return;
    avatarOnly_ = enabled;
    for (const auto& item : manager->getItems()) {
        if (auto* row = qobject_cast<GenericChatroomWidget*>(item->getWidget())) row->setAvatarOnly(enabled);
    }
    for (auto* category : findChildren<CategoryWidget*>()) category->setAvatarOnly(enabled);
    searchChatRooms(searchText_, hideOnline_, hideOffline_, hideConferences_, hideFriends_);
}

void FriendListWidget::applyCircleSearch(CircleWidget& circle)
{
    if (!avatarOnly_ && !settings.circleVisibleInView(circle.getID(), hideFriends_, hideConferences_)) {
        circle.hide();
        return;
    }
    if (mode == SortingMode::Name)
        circle.search(avatarOnly_ ? QString{} : searchText_, true,
                      !avatarOnly_ && hideOnline_, !avatarOnly_ && hideOffline_,
                      !avatarOnly_ && hideConferences_, !avatarOnly_ && hideFriends_);
}

void FriendListWidget::renameConferenceWidget(ConferenceWidget* conferenceWidget, const QString& newName)
{
    const QScopedValueRollback<const char*> reason(refreshReason, "群聊名称变化");
    conferenceWidget->setName(newName);  // 更新侧栏群组标签
    if (mode == SortingMode::Name) {
        manager->setSortRequired();                      // 按名字排序时触发重排
    }
}

void FriendListWidget::renameCircleWidget(CircleWidget* circleWidget, const QString& newName)
{
    const QScopedValueRollback<const char*> reason(refreshReason, "侧栏分组改名");
    circleWidget->setName(newName);

    if (mode == SortingMode::Name) {
        manager->setSortRequired();
    }
}

void FriendListWidget::onConferencePositionChanged(bool top)
{
    manager->setConferencesOnTop(top);

    if (mode != SortingMode::Name)
        return;

    itemsChanged();
}

void FriendListWidget::cycleChats(GenericChatroomWidget* activeChatroomWidget, bool forward)
{
    if (activeChatroomWidget == nullptr) {
        return;
    }

    int index = -1;
    auto* friendWidget = qobject_cast<FriendWidget*>(activeChatroomWidget);

    if (mode == SortingMode::Activity) {
        if (friendWidget == nullptr) {
            return;
        }

        const auto activityTime = getActiveTimeFriend(friendWidget->getFriend(), settings);
        index = static_cast<int>(getTimeBucket(activityTime));
        QWidget* widget_ = activityLayout->itemAt(index)->widget();
        auto* categoryWidget = qobject_cast<CategoryWidget*>(widget_);

        if (categoryWidget == nullptr || categoryWidget->cycleChats(friendWidget, forward)) {
            return;
        }

        index += forward ? 1 : -1;

        for (;;) {
            // Bounds checking.
            if (index < 0) {
                index = LAST_TIME;
                continue;
            }
            if (index > LAST_TIME) {
                index = 0;
                continue;
            }

            auto* widget = activityLayout->itemAt(index)->widget();
            categoryWidget = qobject_cast<CategoryWidget*>(widget);

            if (categoryWidget != nullptr) {
                if (!categoryWidget->cycleChats(forward)) {
                    // Skip empty or finished categories.
                    index += forward ? 1 : -1;
                    continue;
                }
            }

            break;
        }

        return;
    }

    QWidget* wgt = nullptr;

    if (friendWidget != nullptr) {
        wgt = getNextWidgetForName(friendWidget, forward);
    } else {
        auto* conferenceWidget = qobject_cast<ConferenceWidget*>(activeChatroomWidget);
        wgt = getNextWidgetForName(conferenceWidget, forward);
    }

    auto* friendTmp = qobject_cast<FriendWidget*>(wgt);
    if (friendTmp != nullptr) {
        CircleWidget* circleWidget = CircleWidget::getFromID(friendTmp->getCircleId());
        if (circleWidget != nullptr) {
            circleWidget->setExpanded(true);
        }
    }

    auto* chatWidget = qobject_cast<GenericChatroomWidget*>(wgt);
    if (chatWidget != nullptr)
        emit chatWidget->chatroomWidgetClicked(chatWidget);
}

void FriendListWidget::dragEnterEvent(QDragEnterEvent* event)
{
    if (!event->mimeData()->hasFormat("toxPk")) {
        return;
    }
    const ToxPk toxPk(event->mimeData()->data("toxPk"));
    Friend* frnd = friendList.findFriend(toxPk);
    if (frnd != nullptr)
        event->acceptProposedAction();
}

void FriendListWidget::dragMoveEvent(QDragMoveEvent* event)
{
    if (!event->mimeData()->hasFormat("toxPk")) {
        return;
    }
    const ToxPk toxPk(event->mimeData()->data("toxPk"));
    Friend* frnd = friendList.findFriend(toxPk);
    if (frnd == nullptr) {
        return;
    }
    event->acceptProposedAction();

    // 【自定义修改】拖拽到上下边缘时自动滚动好友列表，便于放入上方/下方分组
    auto* scrollArea = qobject_cast<QScrollArea*>(parentWidget());
    // 通过 setWidget 挂载时，直接父级是滚动区内部的 viewport，需向上再找一级
    if (scrollArea == nullptr) {
        scrollArea = qobject_cast<QScrollArea*>(parentWidget()->parentWidget());
    }
    if (scrollArea != nullptr) {
        auto* scrollBar = scrollArea->verticalScrollBar();
        if (scrollBar == nullptr) {
            return;
        }
        const int y = static_cast<int>(event->position().y());
        const int viewportHeight = scrollArea->viewport()->height();
        constexpr int edgeMargin = 40;
        constexpr int scrollStep = 30;
        if (y < edgeMargin) {
            scrollBar->setValue(scrollBar->value() - scrollStep);
        } else if (y > viewportHeight - edgeMargin) {
            scrollBar->setValue(scrollBar->value() + scrollStep);
        }
    }
}

void FriendListWidget::dropEvent(QDropEvent* event)
{
    // Check, that the element is dropped from qTox
    QObject* o = event->source();
    auto* widget = qobject_cast<FriendWidget*>(o);
    if (widget == nullptr)
        return;

    // Check, that the user has a friend with the same ToxPk
    assert(event->mimeData()->hasFormat("toxPk"));
    const ToxPk toxPk{event->mimeData()->data("toxPk")};
    Friend* f = friendList.findFriend(toxPk);
    if (f == nullptr)
        return;

    // Save CircleWidget before changing the Id
    const int circleId = settings.getFriendCircleID(f->getPublicKey());
    CircleWidget* circleWidget = CircleWidget::getFromID(circleId);

    moveWidget(widget, f->getStatus(), true);

    if (circleWidget != nullptr)
        circleWidget->updateStatus();
}

void FriendListWidget::dayTimeout()
{
    const QScopedValueRollback<const char*> reason(refreshReason, "日期分类切换");
    if (mode == SortingMode::Activity) {
        itemsChanged();
    }

    dayTimer->start(timeUntilTomorrow());
}

void FriendListWidget::itemsChanged()
{
    sortByMode();
}

bool FriendListWidget::eventFilter(QObject* object, QEvent* event)
{
    const auto type = event->type();
    if (type == QEvent::Show) ++diagnosticShow;
    else if (type == QEvent::Hide) ++diagnosticHide;
    else if (type == QEvent::Resize) ++diagnosticResize;
    else if (type == QEvent::ParentChange) ++diagnosticParent;
    else if (type == QEvent::Paint) ++diagnosticPaint;
    else if (type == QEvent::LayoutRequest) ++diagnosticLayoutRequests;
    else return QWidget::eventFilter(object, event);
    if (type == QEvent::Show || type == QEvent::Hide || type == QEvent::ParentChange) {
        if (!updatingLayout) ++diagnosticOutsideLayout;
        qtoxDiagnosticEvent("侧栏", "条目显隐或迁移", QStringLiteral("条目对象=%1 事件=%2 排序中=%3 最近原因=%4")
            .arg(reinterpret_cast<quintptr>(object), 0, 16).arg(int(type)).arg(updatingLayout)
            .arg(QString::fromUtf8(lastRefreshReason)), 5000);
    }
    if (diagnosticTimer && !diagnosticTimer->isActive()) diagnosticTimer->start();
    return QWidget::eventFilter(object, event);
}

void FriendListWidget::moveWidget(FriendWidget* widget, Status::Status s, bool add)
{
    if (!add && settings.getUnreadFriendsOnTop() && widget->getFriend()->getUnreadMessages() > 0) {
        manager->setSortRequired();
        return;
    }
    const QScopedValueRollback<const char*> reason(refreshReason, "好友状态或分组移动");
    qtoxDiagnosticEvent("侧栏", "好友状态或归属更新", QStringLiteral("条目对象=%1 状态=%2 分组=%3 移出分组=%4")
        .arg(reinterpret_cast<quintptr>(widget), 0, 16).arg(int(s))
        .arg(widget->getCircleId()).arg(add), 5000);
    if (mode == SortingMode::Name) {
        const Friend* f = widget->getFriend();
        const int circleId = settings.getFriendCircleID(f->getPublicKey());
        CircleWidget* circleWidget = CircleWidget::getFromID(circleId);

        if (circleWidget == nullptr || add) {
            if (circleId != -1) {
                settings.setFriendCircleID(f->getPublicKey(), -1);
                manager->setSortRequired();
            } else {
                itemsChanged();
            }
            return;
        }

        circleWidget->addFriendWidget(widget, s);
    } else {
        const Friend* contact = widget->getFriend();
        auto* categoryWidget = getTimeCategoryWidget(contact);
        categoryWidget->addFriendWidget(widget, contact->getStatus());
        categoryWidget->show();
    }
    itemsChanged();
}

bool FriendListWidget::activityBucketChanged(const QDateTime& oldTime, const QDateTime& newTime) const
{
    return getTimeBucket(oldTime) != getTimeBucket(newTime);
}

void FriendListWidget::updateActivityTime(const QDateTime& time)
{
    if (mode != SortingMode::Activity)
        return;

    const int timeIndex = static_cast<int>(getTimeBucket(time));
    QWidget* widget = activityLayout->itemAt(timeIndex)->widget();
    auto* categoryWidget = static_cast<CategoryWidget*>(widget);
    categoryWidget->updateStatus();

    categoryWidget->setVisible(categoryWidget->hasChatRooms());
}

CircleWidget* FriendListWidget::createCircleWidget(int id)
{
    if (id == -1)
        id = settings.addCircle({}, hideFriends_ ? Settings::CircleScope::Conferences
                             : hideConferences_ ? Settings::CircleScope::Friends : Settings::CircleScope::Unassigned);

    if (CircleWidget::getFromID(id) != nullptr) {
        CircleWidget::getFromID(id)->setAvatarOnly(avatarOnly_);
        return CircleWidget::getFromID(id);
    }

    auto* circleWidget = new CircleWidget(core, this, id, settings, style, messageBoxManager,
                                          friendList, conferenceList, profile);
    emit connectCircleWidget(*circleWidget);
    circleWidget->setAvatarOnly(avatarOnly_);
    connect(this, &FriendListWidget::onCompactChanged, circleWidget, &CircleWidget::onCompactChanged);
    connect(circleWidget, &CircleWidget::renameRequested, this, &FriendListWidget::renameCircleWidget);

    return circleWidget;
}
