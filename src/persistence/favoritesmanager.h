/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QDateTime>
#include <QJsonArray>
#include <QList>
#include <QObject>
#include <QString>

struct FavoriteMessage
{
    QString chatKey;      // 会话持久ID的十六进制串（好友=ToxPk，群=ConferenceId）
    bool isConference = false; // 是否为群聊会话
    QString chatName;     // 会话显示名（快照）
    QString messageId;    // 消息确定性ID
    QString senderName;   // 发送者显示名（快照）
    QString content;      // 消息正文（快照）
    QDateTime timestamp;  // 消息时间
};

/* 消息收藏/书签管理：把重要消息收藏到本地独立列表，持久化为 JSON 文件 */
class FavoritesManager : public QObject
{
    Q_OBJECT
public:
    static FavoritesManager& getInstance();
    static void init(const QString& settingsDir);

    bool addFavorite(const FavoriteMessage& fav);
    bool removeFavorite(const QString& messageId, const QString& chatKey);
    bool isFavorite(const QString& messageId, const QString& chatKey) const;
    QList<FavoriteMessage> getFavorites() const;
    void clear();

signals:
    void favoritesChanged();

private:
    explicit FavoritesManager(QObject* parent = nullptr);
    FavoritesManager(const FavoritesManager&) = delete;
    FavoritesManager& operator=(const FavoritesManager&) = delete;

    QString filePath() const;
    void load();
    void save();

    QString settingsDir;
    QList<FavoriteMessage> favorites;
};
