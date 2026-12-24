/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "chatline.h"

#include "src/core/toxfile.h"
#include "src/persistence/history.h"

#include <QDateTime>
#include <QPixmap>
#include <QPointer>

class CoreFile;
class QGraphicsScene;
class DocumentCache;
class SmileyPack;
class Settings;
class Style;
class IMessageBoxManager;
class Image;

class ChatMessage : public ChatLine
{
public:
    using Ptr = std::shared_ptr<ChatMessage>;

    enum SystemMessageType
    {
        INFO,
        ERROR,
        TYPING,
    };

    enum MessageType
    {
        NORMAL,
        ACTION,
        ALERT,
    };

    ChatMessage(DocumentCache& documentCache, Settings& settings, Style& style);
    ~ChatMessage() override;
    ChatMessage(const ChatMessage&) = default;
    ChatMessage(ChatMessage&&) = default;

    static ChatMessage::Ptr createChatMessage(const QString& sender, const QString& rawMessage,
                                              MessageType type, bool isMe, MessageState state,
                                              const QDateTime& date, DocumentCache& documentCache,
                                              SmileyPack& smileyPack, Settings& settings,
                                              Style& style, bool colorizeName = false,
                                              QPixmap senderAvatar = QPixmap(),
                                              bool isRead = false,
                                              const QString& replyContent = {},
                                              const QString& replySenderName = {},
                                              const QString& replyToId = {},
                                              bool showSenderInfo = true,
                                              bool bubbleTopLabel = true,
                                              bool reserveAvatarSpace = false,
                                              const QStringList& reactions = {}); /* 出站消息对方已读标记；气泡上方名字标签是否显示；群聊折叠消息是否按头像同宽留空位 */
    static ChatMessage::Ptr createChatInfoMessage(const QString& rawMessage, SystemMessageType type,
                                                  const QDateTime& date, DocumentCache& documentCache,
                                                  Settings& settings, Style& style);
    static ChatMessage::Ptr createFileTransferMessage(const QString& sender, CoreFile& coreFile,
                                                        ToxFile file, bool isMe, const QDateTime& date,
                                                        DocumentCache& documentCache,
                                                        Settings& settings, Style& style,
                                                        IMessageBoxManager& messageBoxManager,
                                                        QPixmap senderAvatar = QPixmap(),
                                                        bool showSenderInfo = true);
    static ChatMessage::Ptr createVoiceMessage(const QString& sender, const ToxFile& file,
                                                const QDateTime& date, DocumentCache& documentCache,
                                                Settings& settings, Style& style, bool isMe,
                                                QPixmap senderAvatar = QPixmap());
    static ChatMessage::Ptr createTypingNotification(DocumentCache& documentCache,
                                                     Settings& settings, Style& style);
    static ChatMessage::Ptr createBusyNotification(DocumentCache& documentCache, Settings& settings,
                                                   Style& style);

    void markAsDelivered(const QDateTime& time);
    void markAsBroken();
    void markAsRecalled(const QString& sender, bool isSelf);  // 标记消息已被撤回，显示为气泡提示（自己靠右/对方靠左）
    void markAsEdited();                          // 标记消息已被编辑，追加「已编辑」标记
    void markAsRead();                            // 【自定义】标记消息已读（气泡模式显示 ✓✓）
    QString toString() const;
    bool isAction() const;
    void setAsAction();
    void hideSender();
    void hideDate();
    void setSenderAvatar(const QPixmap& avatar);
    bool hasSenderAvatar() const;
    void setColumnAlignment(int col, ColumnFormat::Align hAlign); // 调整内容列水平对齐（撤回提示用）

    // 【自定义】气泡模式相关：内容所在列索引（供其它模块定位内容/代理）
    int getContentColumn() const;
    QString copySenderName() const { return senderForCopy; }
    void setCopySenderName(const QString& name) { senderForCopy=name; }
    bool isBubbleMode() const;
    QDateTime getMessageDate() const { return msgTime; }  /* 【自定义】消息时间（气泡模式时间戳列隐藏时供顶部日期条使用） */
    void setMessageDate(const QDateTime& t) { msgTime = t; }
    const QStringList& getReactions() const { return renderedReactions; }
    void setReactions(const QStringList& reactions) { renderedReactions = reactions; }
    /* 【自定义】当前已渲染送达状态。用于判断"发送中->已送达"是否已处理过，
       避免同一状态重复通知触发整行重建（重建会让长文本气泡闪一下）。 */
    MessageState getMessageState() const { return renderedState; }
    void setMessageState(MessageState s) { renderedState = s; }

protected:
    static QString detectQuotes(const QString& str, MessageType type);
    static QString wrapDiv(const QString& str, const QString& div);

private:
    Image* createSenderAvatar(const QPixmap& avatar, bool centered = true);
    QPointer<Image> senderAvatarImage;
    QString senderForCopy;
    bool action = false;
    QDateTime msgTime;              /* 【自定义】消息时间戳 */
    int contentColumn = 1;   /* 【自定义】内容/气泡所在列索引 */
    int timeColumn = 2;      /* 【自定义】时间戳所在列索引（-1 = 不显示） */
    bool bubbleMode = false; /* 【自定义】气泡模式 */
    MessageState renderedState = MessageState::pending; /* 【自定义】已渲染的送达状态 */
    QStringList renderedReactions;
    DocumentCache& documentCache;
    Settings& settings;
    Style& style;
};
