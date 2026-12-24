/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "genericchatroomwidget.h"

#include "src/core/toxpk.h"
#include "src/model/friendlist/ifriendlistitem.h"

#include <memory>

class FriendChatroom;
class QPixmap;
class MaskablePixmapWidget;
class CircleWidget;
class Settings;
class Style;
class IMessageBoxManager;
class Profile;
class QLabel;
class QResizeEvent;
class SignalBarsWidget;

class FriendWidget : public GenericChatroomWidget, public IFriendListItem
{
    Q_OBJECT
public:
    FriendWidget(std::shared_ptr<FriendChatroom> chatroom, bool compact_, Settings& settings,
                 Style& style, IMessageBoxManager& messageBoxManager, Profile& profile,
                 QWidget* parent);
    ~FriendWidget() override;  // 【自定义】销毁时从网络质量监测组件退订

    void contextMenuEvent(QContextMenuEvent* event) final;
    void setAsActiveChatroom() final;
    void setAsInactiveChatroom() final;
    void updateStatusLight() final;
    void resetEventFlags() final;
    QString getStatusString() const final;
    const Friend* getFriend() const final;
    const Chat* getChat() const final;

    bool isFriend() const final;
    bool isConference() const final;
    bool isOnline() const final;
    void startCall() final;
    void stopCall() final;
    bool widgetIsVisible() const final;
    QString getNameItem() const final;
    QDateTime getLastActivity() const final;
    int getCircleId() const final;
    QWidget* getWidget() final;
    void setWidgetVisible(bool visible) final;

signals:
    void friendWidgetClicked(FriendWidget* widget);
    void removeFriend(const ToxPk& friendPk);
    void copyFriendIdToClipboard(const ToxPk& friendPk);
    void contextMenuCalled(QContextMenuEvent* event);
    void updateFriendActivity(Friend& frnd);

public slots:
    void onAvatarSet(const ToxPk& friendPk, const QPixmap& pic);
    void onAvatarRemoved(const ToxPk& friendPk);
    void onContextMenuCalled(QContextMenuEvent* event);
    void setActive(bool active_);
    void updateUnreadBadge(int count);

    void moveToNewCircle();
    void removeFromCircle();
    void moveToCircle(int circleId);

protected:
    void mousePressEvent(QMouseEvent* ev) override;
    void mouseMoveEvent(QMouseEvent* ev) override;
    void resizeEvent(QResizeEvent* ev) override;
    void setFriendAlias();

private slots:
    void removeChatWindow();
    void changeAutoAccept(bool enable);

public:
    std::shared_ptr<FriendChatroom> chatroom;
    bool isDefaultAvatar;
    Settings& settings;
    Style& style;
    IMessageBoxManager& messageBoxManager;
    Profile& profile;

private:
    bool hasActiveCallSession;
    QLabel* unreadLabel = nullptr;
    SignalBarsWidget* signalBars = nullptr;  // 【自定义】右端网络信号格（常驻）
    void positionUnreadLabel();  // 摆放信号格与未读气泡，并保证布局右端让位（见 cpp）
};
