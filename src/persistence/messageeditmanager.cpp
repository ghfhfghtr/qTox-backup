/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#include "messageeditmanager.h"

#include "src/model/message.h"
#include "src/model/ichatlog.h"

#include <QFile>
#include <QSaveFile>
#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>

MessageEditManager& MessageEditManager::getInstance()
{
    static MessageEditManager instance;
    return instance;
}

void MessageEditManager::init(const QString& settingsDir)
{
    MessageEditManager& self = getInstance();
    if (self.settingsDir == settingsDir) {
        return;
    }
    self.settingsDir = settingsDir;
    self.load();
}

QString messageEditFilePath(const QString& settingsDir)
{
    return settingsDir + QStringLiteral("messageedits.json");
}

void MessageEditManager::recordEdit(const QString& msgId, const QString& newContent,
                                    const QDateTime& targetTime)
{
    if (msgId.isEmpty()) return;
    Entry& e = entries[msgId];
    e.recalled = false;
    e.newContent = newContent;
    if (targetTime.isValid()) {
        e.targetTime = targetTime;
    }
    save();
}

void MessageEditManager::recordRecall(const QString& msgId, const QDateTime& targetTime)
{
    if (msgId.isEmpty()) return;
    Entry& e = entries[msgId];
    e.recalled = true;
    e.newContent.clear();
    if (targetTime.isValid()) {
        e.targetTime = targetTime;
    }
    save();
}

void MessageEditManager::recordReaction(const QString& msgId, const QString& reaction,
                                        const QDateTime& targetTime)
{
    if (msgId.isEmpty() || reaction.isEmpty()) return;
    Entry& e = entries[msgId];
    if (!e.reactions.contains(reaction)) {
        e.reactions.append(reaction);
    }
    if (targetTime.isValid() && !e.targetTime.isValid()) {
        e.targetTime = targetTime;
    }
    save();
}

void MessageEditManager::removeByMsgId(const QString& msgId)
{
    if (entries.remove(msgId) > 0) {
        save();
    }
}

void MessageEditManager::rememberOutgoingVoiceRecall(const QString& scope, const QString& messageId)
{
    if (!messageId.startsWith(QStringLiteral("f17e"))) return;
    recordRecall(QStringLiteral("voice-out:") + scope + QLatin1Char(':') + messageId,
                 QDateTime::currentDateTimeUtc());
}

QStringList MessageEditManager::outgoingVoiceRecalls(const QString& scope) const
{
    const auto prefix = QStringLiteral("voice-out:") + scope + QLatin1Char(':');
    QStringList ids;
    for (auto it = entries.cbegin(); it != entries.cend(); ++it)
        if (it.key().startsWith(prefix) && it->recalled) ids.append(it.key().mid(prefix.size()));
    return ids;
}

MessageEditManager::EditState MessageEditManager::get(const QString& msgId) const
{
    QString key = msgId;
    auto it = entries.constFind(key);
    if (it == entries.constEnd()) {
        const QString lower = msgId.toLower();
        if (lower != msgId) {
            key = lower;
            it = entries.constFind(key);
        }
    }
    if (it == entries.constEnd()) {
        return EditState{};
    }
    return EditState{true, it->targetTime.isValid(), it->recalled, key,
                     it->newContent, it->reactions, it->targetTime};
}

MessageEditManager::EditState MessageEditManager::getAny(const QStringList& candidateIds) const
{
    for (const QString& id : candidateIds) {
        if (id.isEmpty()) {
            continue;
        }
        const EditState state = get(id);
        if (state.found) {
            return state;
        }
    }
    return EditState{};
}

bool MessageEditManager::matchesTargetTime(const QDateTime& messageTime, const EditState& state)
{
    if (!state.found || !state.remembered || !messageTime.isValid() || !state.targetTime.isValid()) {
        return false;
    }
    // 兼容旧版 Qt::ISODate 截断毫秒的历史记录：毫秒为 0 时放宽到同秒末（+999ms）
    const qint64 tolerance = (state.targetTime.time().msec() == 0) ? 999 : 0;
    return messageTime.toMSecsSinceEpoch() <= state.targetTime.toMSecsSinceEpoch() + tolerance;
}

void MessageEditManager::applyToMessage(const EditState& state, Message& msg, MessageState& msgState)
{
    if (!matchesTargetTime(msg.timestamp, state)) {
        return;
    }
    if (!state.matchedId.isEmpty() && msg.messageId.isEmpty()) {
        msg.messageId = state.matchedId;
    }
    if (state.recalled) {
        msg.isRecalled = true;
        msgState = MessageState::recalled;
        return;
    }
    if (!state.newContent.isEmpty()) {
        msg.content = state.newContent;
        msg.isEdited = true;
    }
    for (const QString& reaction : state.reactions) {
        if (!reaction.isEmpty() && !msg.reactions.contains(reaction)) {
            msg.reactions.append(reaction);
        }
    }
}

void MessageEditManager::load()
{
    entries.clear();
    if (settingsDir.isEmpty()) return;
    QFile file(messageEditFilePath(settingsDir));
    if (!file.open(QIODevice::ReadOnly)) return;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    const QJsonObject root = doc.object();
    const QJsonArray arr = root[QStringLiteral("entries")].toArray();
    for (const QJsonValue& val : arr) {
        const QJsonObject obj = val.toObject();
        const QString msgId = obj[QStringLiteral("msgId")].toString();
        if (msgId.isEmpty()) continue;
        Entry e;
        e.recalled = obj[QStringLiteral("recalled")].toBool(false);
        e.newContent = obj[QStringLiteral("content")].toString();
        const QJsonArray reactArr = obj[QStringLiteral("reactions")].toArray();
        for (const QJsonValue& r : reactArr) {
            const QString rs = r.toString();
            if (!rs.isEmpty() && !e.reactions.contains(rs)) {
                e.reactions.append(rs);
            }
        }
        const QString timeStr = obj[QStringLiteral("time")].toString();
        e.targetTime = QDateTime::fromString(timeStr, Qt::ISODateWithMs);
        if (!e.targetTime.isValid() && !timeStr.isEmpty()) {
            e.targetTime = QDateTime::fromString(timeStr, Qt::ISODate);
        }
        entries[msgId] = e;
    }
}

void MessageEditManager::save()
{
    if (settingsDir.isEmpty()) return;
    QSaveFile file(messageEditFilePath(settingsDir));
    if (!file.open(QIODevice::WriteOnly)) {
        qWarning() << "Unable to persist message edits:" << file.errorString();
        return;
    }
    QJsonArray arr;
    for (auto it = entries.constBegin(); it != entries.constEnd(); ++it) {
        QJsonObject obj;
        obj[QStringLiteral("msgId")] = it.key();
        obj[QStringLiteral("recalled")] = it->recalled;
        obj[QStringLiteral("content")] = it->newContent;
        if (!it->reactions.isEmpty()) {
            QJsonArray reactArr;
            for (const QString& r : it->reactions) {
                reactArr.append(r);
            }
            obj[QStringLiteral("reactions")] = reactArr;
        }
        obj[QStringLiteral("time")] =
            it->targetTime.isValid() ? it->targetTime.toString(Qt::ISODateWithMs) : QString();
        arr.append(obj);
    }
    QJsonObject root;
    root[QStringLiteral("entries")] = arr;
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!file.commit()) qWarning() << "Unable to commit message edits:" << file.errorString();
}
