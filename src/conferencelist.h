/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "src/core/conferenceid.h"

class Core;
template <class A, class B>
class QHash;
template <class T>
class QList;
class Conference;
class QString;
class FriendList;

class ConferenceList
{
public:
    Conference* addConference(Core& core, int conferenceNum,
                              const ConferenceId& persistentConferenceId, const QString& name,
                              const QString& selfName, FriendList& friendList);
    Conference* findConference(const ConferenceId& conferenceId);
    const ConferenceId& id2Key(uint32_t conferenceNum);
    // 按 toxcore 本地 conference number 反查 Conference 对象（映射失效时兜底，不会插入空值）
    Conference* findByNumber(uint32_t conferenceNum);

    /**
     * @brief 群重新入组、编号变化后，同步对象内部编号与 id2Key 反向映射
     *
     * id2Key 是接收路由（onConferenceMessageReceived）依赖的映射，
     * 此前只在 addConference 新建对象时写入；重连复用旧对象时不会更新，
     * 会导致按编号反查落到空 id，进而整条消息被丢弃。
     */
    void rebindNumber(Conference* c, uint32_t newNum);
    void removeConference(const ConferenceId& conferenceId, bool fake = false);
    QList<Conference*> getAllConferences();
    void clear();

private:
    QHash<const ConferenceId, Conference*> conferenceList;
    QHash<uint32_t, ConferenceId> id2key;
};
