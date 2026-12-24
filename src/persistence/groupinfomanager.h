/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "src/core/conferenceid.h"

#include <QMap>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QSet>
#include <QRecursiveMutex>

/* 群组信息本地管理：保存群简介等群设置，持久化为 JSON 文件。
 * 群简介由管理员编辑后通过自定义协议广播，各成员收到后同步到本地，
 * 保证离线/重开软件后依然可见最新简介。 */
class GroupInfoManager : public QObject
{
    Q_OBJECT
public:
    static GroupInfoManager& getInstance();
    static void init(const QString& settingsDir);

    QString getDescription(const ConferenceId& conferenceId) const;
    void setDescription(const ConferenceId& conferenceId, const QString& description);

    // NGC 群持久化：toxcore 可能无法可靠还原 NGC 群，这里本地记录群号与群名，
    // 启动时据此按 chat_id 重新加入（tox_group_join）。
    QString getRecordedConferenceName(const ConferenceId& conferenceId) const;
    QMap<QString, QString> getRecordedConferences() const;
    void recordConference(const ConferenceId& conferenceId, const QString& name);
    void removeConferenceRecord(const ConferenceId& conferenceId);

    // 【自定义】群成员名缓存：NGC 中离线成员 toxcore 不提供名字，
    // 这里缓存成员在线时出现过的名字，用于离线时仍显示用户名而非公钥 ID。
    QString getMemberName(const QString& memberPk) const;
    void setMemberName(const QString& memberPk, const QString& name);

    // 账号与群双重隔离；只持久化成员资格，在线状态始终由当前连接判断。
    QMap<QString, QString> getMemberRoster(const QString& account, const ConferenceId& group) const;
    // 历史名称不是成员资格；仅恢复有入群/身份凭据的离线成员。
    QMap<QString, QString> getRetainedMemberRoster(const QString& account, const ConferenceId& group) const;
    QString getMemberIdentity(const QString& account, const QString& peer) const;
    QSet<QString> getDepartedMembers(const QString& account, const ConferenceId& group) const;
    void rememberMemberRoster(const QString& account, const ConferenceId& group,
                              const QMap<QString, QString>& observed);
    void confirmMemberJoined(const QString& account, const ConferenceId& group,
                             const QString& peer, const QString& name);
    void confirmMemberLeft(const QString& account, const ConferenceId& group, const QString& peer);
    QStringList confirmMemberIdentity(const QString& account, const ConferenceId& group,
                                      const QString& peer, const QString& identity);
    void clearMemberRoster(const QString& account, const ConferenceId& group);

    // 【自定义】管理员列表持久化：重启后恢复群管理员身份
    QStringList getAdminList(const ConferenceId& conferenceId) const;
    void setAdminList(const ConferenceId& conferenceId, const QStringList& adminPks);

signals:
    void descriptionChanged(const ConferenceId& conferenceId, const QString& description);

private:
    explicit GroupInfoManager(QObject* parent = nullptr);
    GroupInfoManager(const GroupInfoManager&) = delete;
    GroupInfoManager& operator=(const GroupInfoManager&) = delete;

    QString filePath() const;
    void load();
    void save();

    mutable QRecursiveMutex mutex;
    QMap<QString, QMap<QString, QString>> memberRosters;
    QMap<QString, QMap<QString, QString>> memberIdentities;
    QMap<QString, QSet<QString>> departedMembers;
    QString settingsDir;
    QMap<QString, QString> descriptions;    // ConferenceId hex -> 简介文本
    QMap<QString, QString> conferences;     // ConferenceId hex -> NGC 群名
    QMap<QString, QString> memberNames;     // 群成员 pk hex -> 名字缓存
    QMap<QString, QStringList> adminLists;  // ConferenceId hex -> 管理员 pk hex 列表
};
