/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QDateTime>
#include <QRegularExpression>
#include <QString>

#include <vector>

class Friend;

// NOTE: This could be extended in the future to handle all text processing (see
// ChatMessage::createChatMessage)
enum class MessageMetadataType
{
    selfMention,
    reply,       // 引用回复：元数据中标记回复关系
    recall,      // 消息已被撤回标记
};

// May need to be extended in the future to have a more variant-like type (imagine
// if we wanted to add message replies and shoved a reply id in here)
struct MessageMetadata
{
    MessageMetadataType type;
    // Indicates start position within a Message::content
    size_t start{0};
    // Indicates end position within a Message::content
    size_t end{0};
};

struct Message
{
    bool isAction{false};
    QString content;
    QDateTime timestamp;
    QString messageId;                      // 全局唯一消息ID，用于撤回/回复/反应
    bool isRecalled{false};                 // 该消息是否已被撤回
    bool isEdited{false};                   // 该消息是否已被编辑
    bool isRead{false};                     // 出站消息：对方是否已读（收到已读回执后置位）
    QString replyToId;                      // 引用回复：被回复消息的ID（空字符串表示无回复）
    QString replyContent;                   // 引用回复：被回复消息的原文摘要
    QString replySenderName;                // 引用回复：被回复消息的发送者名称
    QStringList reactions;                  // 消息反应：表情列表（如 👍 ❤ 😂）
    std::vector<MessageMetadata> metadata;
};


class MessageProcessor
{

public:
    /**
     * Parameters needed by all message processors. Used to reduce duplication
     * of expensive data looked at by all message processors
     */
    class SharedParams
    {

    public:
        explicit SharedParams(uint64_t maxCoreMessageSize_)
            : maxCoreMessageSize(maxCoreMessageSize_)
        {
        }

        QRegularExpression getNameMention() const
        {
            return nameMention;
        }
        QRegularExpression getSanitizedNameMention() const
        {
            return sanitizedNameMention;
        }
        QRegularExpression getPublicKeyMention() const
        {
            return pubKeyMention;
        }
        void onUserNameSet(const QString& username);
        void setPublicKey(const QString& pk);

        uint64_t getMaxCoreMessageSize() const
        {
            return maxCoreMessageSize;
        }

    private:
        uint64_t maxCoreMessageSize;
        QRegularExpression nameMention;
        QRegularExpression sanitizedNameMention;
        QRegularExpression pubKeyMention;
    };

    explicit MessageProcessor(const SharedParams& sharedParams_);

    std::vector<Message> processOutgoingMessage(bool isAction, const QString& content);
    Message processIncomingCoreMessage(bool isAction, const QString& message);

    /**
     * @brief Enables mention detection in the processor
     */
    void enableMentions()
    {
        detectingMentions = true;
    }

    /**
     * @brief Disables mention detection in the processor
     */
    void disableMentions()
    {
        detectingMentions = false;
    }

private:
    bool detectingMentions = false;
    const SharedParams& sharedParams;
};
