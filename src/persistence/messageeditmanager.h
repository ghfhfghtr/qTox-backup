/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QDateTime>
#include <QMap>
#include <QObject>
#include <QString>
#include <QStringList>

struct Message;
enum class MessageState;

/* 消息编辑/撤回/表情回应持久化管理：
 * 记录每个会话中被编辑、撤回或添加表情回应的消息（消息ID → 状态），
 * 持久化为 JSON 文件，确保群聊离线补发、软件重启后历史消息仍可应用编辑/撤回/回应状态。
 *
 * 消息ID 算法：SHA256(senderPk.toString() + 原始内容).toHex().left(16)
 * —— 编辑指令中使用的 ID 即此值，历史消息加载后也可据此匹配。
 *
 * 说明：同一发送者、同一内容的多条消息会得到相同 ID。为避免"撤回/编辑记录"
 * 误伤后续同内容的新消息，每条记录都附带目标消息的原始时间戳；仅当新消息的
 * 时间戳不晚于目标时间戳时才应用。 */
class MessageEditManager
{
public:
    static MessageEditManager& getInstance();
    static void init(const QString& settingsDir);

    void recordEdit(const QString& msgId, const QString& newContent, const QDateTime& targetTime);
    void recordRecall(const QString& msgId, const QDateTime& targetTime);
    void recordReaction(const QString& msgId, const QString& reaction, const QDateTime& targetTime);
    void removeByMsgId(const QString& msgId);
    void rememberOutgoingVoiceRecall(const QString& scope, const QString& messageId);
    QStringList outgoingVoiceRecalls(const QString& scope) const;

    struct EditState {
        bool found = false;
        bool remembered = false;    // 目标时间戳是否有效（旧记录无时间戳视作失效）
        bool recalled = false;
        QString matchedId;
        QString newContent;
        QStringList reactions;
        QDateTime targetTime;       // 目标消息的原始时间戳
    };
    EditState get(const QString& msgId) const;
    EditState getAny(const QStringList& candidateIds) const;

    static bool matchesTargetTime(const QDateTime& messageTime, const EditState& state);
    static void applyToMessage(const EditState& state, Message& msg, MessageState& msgState);

private:
    MessageEditManager() = default;
    void load();
    void save();

    QString settingsDir;
    // msgId (hex16) → 编辑/撤回/回应状态
    struct Entry {
        bool recalled = false;
        QString newContent;   // 空 = 未编辑或已撤回
        QStringList reactions;
        QDateTime targetTime; // 目标消息原始时间戳（无效 = 旧数据/未知目标）
    };
    QMap<QString, Entry> entries;
};
