/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "favoritesmanager.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>

FavoritesManager& FavoritesManager::getInstance()
{
    static FavoritesManager instance;
    return instance;
}

void FavoritesManager::init(const QString& settingsDir)
{
    FavoritesManager& self = getInstance();
    if (self.settingsDir == settingsDir) {
        return;
    }
    self.settingsDir = settingsDir;
    self.load();
}

FavoritesManager::FavoritesManager(QObject* parent)
    : QObject(parent)
{
}

QString FavoritesManager::filePath() const
{
    return settingsDir + QStringLiteral("favorites.json");
}

bool FavoritesManager::addFavorite(const FavoriteMessage& fav)
{
    if (fav.messageId.isEmpty()) {
        return false;
    }
    for (const FavoriteMessage& existing : favorites) {
        if (existing.messageId == fav.messageId && existing.chatKey == fav.chatKey) {
            return false;
        }
    }
    favorites.append(fav);
    save();
    emit favoritesChanged();
    return true;
}

bool FavoritesManager::removeFavorite(const QString& messageId, const QString& chatKey)
{
    bool removed = false;
    for (auto it = favorites.begin(); it != favorites.end();) {
        if (it->messageId == messageId && it->chatKey == chatKey) {
            it = favorites.erase(it);
            removed = true;
        } else {
            ++it;
        }
    }
    if (removed) {
        save();
        emit favoritesChanged();
    }
    return removed;
}

bool FavoritesManager::isFavorite(const QString& messageId, const QString& chatKey) const
{
    for (const FavoriteMessage& existing : favorites) {
        if (existing.messageId == messageId && existing.chatKey == chatKey) {
            return true;
        }
    }
    return false;
}

QList<FavoriteMessage> FavoritesManager::getFavorites() const
{
    return favorites;
}

void FavoritesManager::clear()
{
    if (favorites.isEmpty()) {
        return;
    }
    favorites.clear();
    save();
    emit favoritesChanged();
}

void FavoritesManager::load()
{
    favorites.clear();
    if (settingsDir.isEmpty()) {
        return;
    }
    QFile file(filePath());
    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    const QJsonArray arr = doc.object()[QStringLiteral("favorites")].toArray();
    for (const QJsonValue& val : arr) {
        const QJsonObject obj = val.toObject();
        FavoriteMessage fav;
        fav.chatKey = obj[QStringLiteral("chatKey")].toString();
        fav.isConference = obj[QStringLiteral("isConference")].toBool(false);
        fav.chatName = obj[QStringLiteral("chatName")].toString();
        fav.messageId = obj[QStringLiteral("messageId")].toString();
        fav.senderName = obj[QStringLiteral("senderName")].toString();
        fav.content = obj[QStringLiteral("content")].toString();
        fav.timestamp = QDateTime::fromString(obj[QStringLiteral("timestamp")].toString(), Qt::ISODate);
        if (!fav.messageId.isEmpty()) {
            favorites.append(fav);
        }
    }
}

void FavoritesManager::save()
{
    if (settingsDir.isEmpty()) {
        return;
    }
    QFile file(filePath());
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return;
    }
    QJsonArray arr;
    for (const FavoriteMessage& fav : favorites) {
        QJsonObject obj;
        obj[QStringLiteral("chatKey")] = fav.chatKey;
        obj[QStringLiteral("isConference")] = fav.isConference;
        obj[QStringLiteral("chatName")] = fav.chatName;
        obj[QStringLiteral("messageId")] = fav.messageId;
        obj[QStringLiteral("senderName")] = fav.senderName;
        obj[QStringLiteral("content")] = fav.content;
        obj[QStringLiteral("timestamp")] = fav.timestamp.toString(Qt::ISODate);
        arr.append(obj);
    }
    QJsonObject root;
    root[QStringLiteral("favorites")] = arr;
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
}
