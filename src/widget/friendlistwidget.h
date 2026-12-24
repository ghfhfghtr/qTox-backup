/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "genericchatitemlayout.h"

#include "src/model/status.h"
#include "src/persistence/settings.h"

#include <QWidget>
#include <QHash>

class CategoryWidget;
class CircleWidget;
class Core;
class Friend;
class FriendList;
class FriendListManager;
class FriendWidget;
class GenericChatroomWidget;
class ConferenceList;
class ConferenceWidget;
class IFriendListItem;
class IMessageBoxManager;
class Profile;
class QGridLayout;
class QPixmap;
class QVBoxLayout;
class Settings;
class Style;
class Widget;

class FriendListWidget : public QWidget
{
    Q_OBJECT
public:
    using SortingMode = Settings::FriendListSortingMode;
    FriendListWidget(const Core& core, Widget* parent, Settings& settings, Style& style,
                     IMessageBoxManager& messageBoxManager, FriendList& friendList,
                     ConferenceList& conferenceList, Profile& profile, bool conferencesOnTop = true);
    ~FriendListWidget() override;
    void setMode(SortingMode mode);
    [[nodiscard]] SortingMode getMode() const;

    void addConferenceWidget(ConferenceWidget* widget);
    void addFriendWidget(FriendWidget* w);
    void setAvatarOnly(bool enabled);
    bool isAvatarOnly() const { return avatarOnly_; }
    void applyCircleSearch(CircleWidget& circle);
    void removeConferenceWidget(ConferenceWidget* w);
    void removeFriendWidget(FriendWidget* w);
    void addCircleWidget(int id);
    void addCircleWidget(FriendWidget* widget = nullptr);
    void removeCircleWidget(CircleWidget* widget);
    CircleWidget* circleForMember(int id, bool conference);
    void refreshCircles();
    void searchChatRooms(const QString& searchString, bool hideOnline = false,
                         bool hideOffline = false, bool hideConferences = false,
                         bool hideFriends = false);

    void cycleChats(GenericChatroomWidget* activeChatroomWidget, bool forward);

    void updateActivityTime(const QDateTime& time);

    // 【自定义修改】判断两次活动时间是否落在同一个"时间分类桶"内（供更新活动时跳过无需重建列表的情况）
    bool activityBucketChanged(const QDateTime& oldTime, const QDateTime& newTime) const;

signals:
    void onCompactChanged(bool compact);
    void connectCircleWidget(CircleWidget& circleWidget);
    void searchCircle(CircleWidget& circleWidget);

public slots:
    void renameConferenceWidget(ConferenceWidget* conferenceWidget, const QString& newName);
    void renameCircleWidget(CircleWidget* circleWidget, const QString& newName);
    void onConferencePositionChanged(bool top);
    void moveWidget(FriendWidget* w, Status::Status s, bool add = false);
    void itemsChanged();

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override; /* 【自定义修改】拖拽到上下边缘时自动滚动列表 */
    void dropEvent(QDropEvent* event) override;
    bool eventFilter(QObject* object, QEvent* event) override;

private slots:
    void dayTimeout();

private:
    [[nodiscard]] CircleWidget* createCircleWidget(int id = -1);
    [[nodiscard]] CategoryWidget* getTimeCategoryWidget(const Friend* frd) const;
    void sortByMode();
    void cleanMainLayout();
    [[nodiscard]] QWidget* getNextWidgetForName(IFriendListItem* currentPos, bool forward) const;
    [[nodiscard]] QVector<std::shared_ptr<IFriendListItem>> getItemsFromCircle(CircleWidget* circle) const;

    SortingMode mode;
    bool avatarOnly_ = false;
    QString searchText_;
    bool hideOnline_ = false, hideOffline_ = false, hideConferences_ = false, hideFriends_ = false;
    QVBoxLayout* listLayout = nullptr;
    QVBoxLayout* activityLayout = nullptr;
    QTimer* dayTimer;
    QTimer* diagnosticTimer = nullptr;
    quint64 diagnosticShow = 0, diagnosticHide = 0, diagnosticResize = 0, diagnosticParent = 0;
    quint64 diagnosticOutsideLayout = 0;
    quint64 diagnosticPaint = 0, diagnosticLayoutRequests = 0;
    const char* refreshReason = "通用刷新";
    const char* lastRefreshReason = "初始化";
    bool updatingLayout = false;
    FriendListManager* manager;
    QHash<const Friend*, quint64> unreadOrder;
    quint64 unreadSequence = 0;

    const Core& core;
    Settings& settings;
    Style& style;
    IMessageBoxManager& messageBoxManager;
    FriendList& friendList;
    ConferenceList& conferenceList;
    Profile& profile;
};
