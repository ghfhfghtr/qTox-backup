/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "grouppeerenumerator.h"

#include <tox/tox.h>

#include <vector>

namespace {

/// 单个 peerId 槽位的探测结果
enum class Slot
{
    Exists,   ///< 有成员
    Gap,      ///< 空槽（成员已退出/超时被移出）
    GroupGone ///< 群本身不存在
};

Slot probeSlot(const Tox* tox, uint32_t groupId, uint32_t peerId, size_t* nameSize)
{
    Tox_Err_Group_Peer_Query err = TOX_ERR_GROUP_PEER_QUERY_OK;
    const size_t size = tox_group_peer_get_name_size(tox, groupId, peerId, &err);

    switch (err) {
    case TOX_ERR_GROUP_PEER_QUERY_OK:
        if (nameSize != nullptr) {
            *nameSize = size;
        }
        return Slot::Exists;
    case TOX_ERR_GROUP_PEER_QUERY_PEER_NOT_FOUND:
        return Slot::Gap;
    case TOX_ERR_GROUP_PEER_QUERY_GROUP_NOT_FOUND:
        return Slot::GroupGone;
    }

    // 枚举值只会是上面三种，这里按"群已不可用"处理，避免死循环
    return Slot::GroupGone;
}

} // namespace

namespace Group {

PeerEnumerator::Status PeerEnumerator::forEach(const Tox* tox, uint32_t groupId,
                                               const std::function<void(const Peer&)>& visitor)
{
    if (tox == nullptr) {
        return Status::Failed;
    }
    Tox_Err_Group_Self_Query selfError = TOX_ERR_GROUP_SELF_QUERY_OK;
    const auto selfId = tox_group_self_get_peer_id(tox, groupId, &selfError);
    if (selfError != TOX_ERR_GROUP_SELF_QUERY_OK) return Status::GroupGone;

    uint32_t consecutiveGaps = 0;
    for (uint32_t peerId = 0; peerId < kAbsoluteScanLimit; ++peerId) {
        size_t nameSize = 0;
        const Slot slot = probeSlot(tox, groupId, peerId, &nameSize);

        if (slot == Slot::GroupGone) {
            return Status::GroupGone;
        }

        if (slot == Slot::Gap) {
            // 空洞不是表尾：成员退群后编号会留下缺口，继续往后找
            if (++consecutiveGaps >= kMaxConsecutiveGaps) {
                return Status::Ok;
            }
            continue;
        }

        consecutiveGaps = 0;

        Peer peer;
        peer.peerId = peerId;
        peer.nameSize = nameSize;

        std::vector<uint8_t> pkBuf(TOX_GROUP_PEER_PUBLIC_KEY_SIZE);
        Tox_Err_Group_Peer_Query pkErr = TOX_ERR_GROUP_PEER_QUERY_OK;
        if (tox_group_peer_get_public_key(tox, groupId, peerId, pkBuf.data(), &pkErr)
            && pkErr == TOX_ERR_GROUP_PEER_QUERY_OK) {
            peer.publicKey = ToxPk{pkBuf.data()};
            peer.hasPublicKey = !peer.publicKey.isEmpty()
                && peer.publicKey.getByteArray() != QByteArray(TOX_GROUP_PEER_PUBLIC_KEY_SIZE, char(0));
            if (peer.hasPublicKey && peerId == selfId) {
                uint8_t selfPk[TOX_PUBLIC_KEY_SIZE];
                tox_self_get_public_key(tox, selfPk);
                peer.publicKey = ToxPk(selfPk);
            }
        }

        if (visitor) {
            visitor(peer);
        }
    }

    return Status::Ok;
}

uint32_t PeerEnumerator::count(const Tox* tox, uint32_t groupId)
{
    uint32_t total = 0;
    const Status status = forEach(tox, groupId, [&total](const Peer&) { ++total; });
    if (status != Status::Ok) {
        return UINT32_MAX;
    }
    return total;
}

bool PeerEnumerator::contains(const Tox* tox, uint32_t groupId, const ToxPk& pk)
{
    bool found = false;
    forEach(tox, groupId, [&found, &pk](const Peer& peer) {
        if (peer.hasPublicKey && peer.publicKey == pk) {
            found = true;
        }
    });
    return found;
}

PeerEnumerator::Status PeerEnumerator::snapshot(const Tox* tox, uint32_t groupId,
                                                QHash<uint32_t, ToxPk>& out)
{
    out.clear();
    return forEach(tox, groupId, [&out](const Peer& peer) {
        if (peer.hasPublicKey) {
            out.insert(peer.peerId, peer.publicKey);
        }
    });
}

} // namespace Group
