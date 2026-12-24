/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "src/core/toxfile.h"
#include "src/core/toxpk.h"
#include "src/model/message.h"
#include "src/model/systemmessage.h"
#include "src/persistence/history.h"

#include <memory>

struct ChatLogMessage
{
    // 分页加载的占位 ChatLogItem 需要默认构造，故给 state 一个默认值。
    // 分页占位项的 contentType 为 unloaded，调用方不会读 state；
    // 这里的值只为让编译器接受默认构造，不承载语义。
    MessageState state = MessageState::complete;
    Message message;
};

struct ChatLogFile
{
    QDateTime timestamp;
    ToxFile file;
};

class ChatLogItem
{
private:
    using ContentPtr = std::unique_ptr<void, void (*)(void*)>;

public:
    enum class ContentType
    {
        message,
        fileTransfer,
        systemMessage,
        /// 分页加载：idx 落在内存窗口之外、消息仍在数据库时的占位类型。
        /// 各处 getContentType() == message 的判断会自然跳过它。
        unloaded,
    };

    ChatLogItem(ToxPk sender_, const QString& displayName_, ChatLogFile file_);
    ChatLogItem(ToxPk sender_, const QString& displayName_, ChatLogMessage message_);
    explicit ChatLogItem(SystemMessage message);
    /// 分页加载占位项：内容类型 unloaded，无实际数据。
    ChatLogItem();
    const ToxPk& getSender() const;
    ContentType getContentType() const;
    ChatLogFile& getContentAsFile();
    const ChatLogFile& getContentAsFile() const;
    ChatLogMessage& getContentAsMessage();
    const ChatLogMessage& getContentAsMessage() const;
    SystemMessage& getContentAsSystemMessage();
    const SystemMessage& getContentAsSystemMessage() const;
    QDateTime getTimestamp() const;
    void setDisplayName(QString name);
    const QString& getDisplayName() const;

private:
    ChatLogItem(ToxPk sender, QString displayName_, ContentType contentType, ContentPtr content);

    ToxPk sender;
    QString displayName;
    ContentType contentType;

    ContentPtr content;
};
