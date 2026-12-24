/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "conferencelist.h"

#include "src/core/core.h"
#include "src/model/conference.h"

#include <QDebug>
#include <QHash>

Conference* ConferenceList::addConference(Core& core, int conferenceNum,
                                          const ConferenceId& conferenceId, const QString& name,
                                          const QString& selfName,
                                          FriendList& friendList)
{
    auto checker = conferenceList.find(conferenceId);
    if (checker != conferenceList.end()) {
        qWarning() << "addConference: conferenceId already taken";
    }

    auto* newConference = new Conference(conferenceNum, conferenceId, name,
                                         selfName, core, core, friendList);
    conferenceList[conferenceId] = newConference;
    id2key[conferenceNum] = conferenceId;
    return newConference;
}

Conference* ConferenceList::findConference(const ConferenceId& conferenceId)
{
    auto g_it = conferenceList.find(conferenceId);
    if (g_it != conferenceList.end())
        return *g_it;

    return nullptr;
}

const ConferenceId& ConferenceList::id2Key(uint32_t conferenceNum)
{
    static const ConferenceId emptyId;
    auto it = id2key.find(conferenceNum);
    return (it != id2key.end()) ? it.value() : emptyId;
}

void ConferenceList::rebindNumber(Conference* c, uint32_t newNum)
{
    if (c == nullptr) {
        return;
    }
    // 先摘掉旧编号的映射，避免旧编号继续指向本群（幽灵条目）
    for (auto it = id2key.begin(); it != id2key.end();) {
        if (it.key() != newNum && c->getId() == it.key()) {
            it = id2key.erase(it);
        } else {
            ++it;
        }
    }
    c->updateConferenceNumber(newNum);
    id2key[newNum] = c->getPersistentId();
    qDebug().nospace() << "[GrpLog] CONFERENCE_REBIND grp=" << newNum
                       << " conf=" << c->getPersistentId().toString().left(16);
}

Conference* ConferenceList::findByNumber(uint32_t conferenceNum)
{
    for (auto* c : conferenceList) {
        if (c != nullptr && c->getId() == conferenceNum) {
            return c;
        }
    }
    return nullptr;
}

void ConferenceList::removeConference(const ConferenceId& conferenceId, bool /*fake*/)
{
    auto g_it = conferenceList.find(conferenceId);
    if (g_it != conferenceList.end()) {
        Conference* conf = *g_it;
        // 清理 id2key 中对应的反向映射，避免幽灵条目
        if (conf) {
            for (auto it = id2key.begin(); it != id2key.end(); ) {
                if (it.value() == conferenceId) {
                    it = id2key.erase(it);
                } else {
                    ++it;
                }
            }
        }
        conferenceList.erase(g_it);
    }
}

QList<Conference*> ConferenceList::getAllConferences()
{
    QList<Conference*> res;

    for (auto* it : conferenceList)
        res.append(it);

    return res;
}

void ConferenceList::clear()
{
    for (auto* conferenceptr : conferenceList)
        delete conferenceptr;
    conferenceList.clear();
    id2key.clear();
}
