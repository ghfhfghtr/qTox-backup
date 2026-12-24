/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2013 by Maxim Biro <nurupo.contributions@gmail.com>
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "conferenceid.h"
#include "toxpk.h"

#include <QString>
#include <QStringList>
#include <QPair>
#include <QVector>

#include <cstdint>
#include <tuple>

class ICoreConferenceQuery
{
public:
    ICoreConferenceQuery() = default;
    virtual ~ICoreConferenceQuery();
    ICoreConferenceQuery(const ICoreConferenceQuery&) = default;
    ICoreConferenceQuery& operator=(const ICoreConferenceQuery&) = default;
    ICoreConferenceQuery(ICoreConferenceQuery&&) = default;
    ICoreConferenceQuery& operator=(ICoreConferenceQuery&&) = default;

    virtual ConferenceId getConferencePersistentId(uint32_t conferenceNumber) const = 0;
    virtual uint32_t getConferenceNumberPeers(int conferenceId) const = 0;
    virtual QString getConferencePeerName(int conferenceId, int peerId) const = 0;
    virtual ToxPk getConferencePeerPk(int conferenceId, int peerId) const = 0;
    // 群内公钥与账号公钥不同；历史消息恢复必须保留自己的群内身份。
    virtual ToxPk getConferenceSelfPublicKey(uint32_t conferenceId) const
    {
        (void)conferenceId;
        return {};
    }
    virtual QStringList getConferencePeerNames(int conferenceId) const = 0;
    // 【自定义修复】原子查询：一次循环同时取 pk + name，彻底消除两次独立查询间的 peerId 漂移
    virtual QVector<QPair<ToxPk,QString>> getConferencePeerPkAndNames(int conferenceId) const = 0;
    // 【自定义】原子查询：一次循环同时取 pk + name + 是否在线（以 peer 连接状态为准）。
    // 成员归属、名字、在线状态三件事在同一个 peerId 快照里取齐，避免相互错位；
    // 在线状态是"人数统计"与"离线灰显"的唯一权威来源。
    virtual QVector<std::tuple<ToxPk, QString, bool>> getConferencePeerPkNameAndOnline(int conferenceId) const = 0;
    virtual ToxPk resolveGroupMemberIdentity(const ToxPk& peer) const { return peer; }
};
