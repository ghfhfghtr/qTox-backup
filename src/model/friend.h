/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "chat.h"

#include "src/core/chatid.h"
#include "src/core/toxpk.h"
#include "src/model/status.h"

#include <QObject>
#include <QString>

class Friend : public Chat
{
    Q_OBJECT
public:
    Friend(uint32_t friendId_, ToxPk friendPk_, QString userAlias_ = {}, QString userName_ = {});
    Friend(const Friend& other) = delete;
    Friend& operator=(const Friend& other) = delete;
    ~Friend() override;  // 【自定义】兜底：销毁时从网络质量监测组件退订（正常路径由好友条目先退）

    void setName(const QString& name) override;
    void setAlias(const QString& alias);
    QString getDisplayedName() const override;
    QString getDisplayedName(const ToxPk& contact) const override;
    bool hasAlias() const;
    QString getUserName() const;
    void setStatusMessage(const QString& message);
    QString getStatusMessage() const;
    void setTyping(bool typing);
    bool isTyping() const { return remoteTyping; }

    void setEventFlag(bool f) override;
    bool getEventFlag() const override;

    // 未读消息计数（侧栏好友标签上的数字气泡）
    int getUnreadMessages() const;
    void addUnreadMessage();
    void resetUnreadMessages();

    const ToxPk& getPublicKey() const;
    uint32_t getId() const override;
    const ChatId& getPersistentId() const override;

    void setStatus(Status::Status s);
    Status::Status getStatus() const;

    // 【自定义】连接方式（0=未连接 1=TCP中继 2=UDP直连），侧栏信号格的评估数据源
    void setConnectionType(int type);
    int getConnectionType() const;

signals:
    void nameChanged(const ToxPk& friendId, const QString& name);
    void aliasChanged(const ToxPk& friendId, QString alias);
    void statusChanged(const ToxPk& friendId, Status::Status status);
    void onlineOfflineChanged(const ToxPk& friendId, bool isOnline);
    void statusMessageChanged(const ToxPk& friendId, const QString& message);
    void typingChanged(bool typing);
    void unreadMessagesChanged(int count);
    void eventFlagChanged(bool hasNewEvents);
    void loadChatHistory();
    // 【自定义】连接方式变化（含上下线、中继↔直连切换），网络质量监测组件据此记录"翻转"判定波动
    void connectionTypeChanged(int connectionType);

private:
    QString userName;
    QString userAlias;
    QString statusMessage;
    bool remoteTyping = false;
    ToxPk friendPk;
    uint32_t friendId;
    bool hasNewEvents;
    int unreadMessages = 0;
    Status::Status friendStatus;
    int connectionType = 0;  // 【自定义】连接方式，默认未连接
};
