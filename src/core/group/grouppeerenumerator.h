/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#pragma once

#include "src/core/toxpk.h"

#include <QHash>

#include <cstdint>
#include <functional>

struct Tox;

namespace Group {

/**
 * @brief 群成员枚举（全项目唯一实现）
 *
 * 【为什么需要它】NGC 的成员表是按 peerId 槽位索引的，而 toxcore 分配
 * 新成员时取的是**当前最低空闲编号**。成员退群、断线超时后，成员表里
 * 就会留下空洞；重新入群的成员又可能拿到更大的编号。原实现一律用
 * `for (peerId = 0; ; ++peerId)` 遍历，并在**第一次**查询失败时 break，
 * 于是碰到第一个空洞就提前收工 —— 表现是群成员只显示一部分、
 * 有人明明在群里却收不到他的消息。
 *
 * 本组件把"遍历成员"这件事收在一处：遇到空洞继续往后扫，
 * 连续空洞超过群成员上限才认定已到表尾，只有群本身不存在才真正停止。
 * 所有需要"看一遍群里有谁"的地方都必须走这里，不许再各写一份裸循环。
 */
class PeerEnumerator
{
public:
    /// 单个成员的查询结果（尽可能一次取齐，避免调用方重复查询）
    struct Peer
    {
        uint32_t peerId = 0;
        /// 名字长度，0 表示该成员尚未公布名字
        size_t nameSize = 0;
        /// 是否成功取到公钥
        bool hasPublicKey = false;
        ToxPk publicKey;
    };

    /// 遍历结果
    enum class Status
    {
        Ok,        ///< 正常扫到表尾
        GroupGone, ///< 群编号无效或已不在该群
        Failed,    ///< 入参无效
    };

    /**
     * @brief 逐个枚举群内真实存在的成员
     *
     * 调用方必须已持有核心锁（本组件不做加锁，避免与调用方互相等待）。
     */
    static Status forEach(const Tox* tox, uint32_t groupId,
                          const std::function<void(const Peer&)>& visitor);

    /**
     * @brief 统计群成员数量（容错稀疏编号）
     * @return 成员数；群不存在或入参无效时返回 UINT32_MAX
     */
    static uint32_t count(const Tox* tox, uint32_t groupId);

    /**
     * @brief 指定公钥是否在群内
     */
    static bool contains(const Tox* tox, uint32_t groupId, const ToxPk& pk);

    /**
     * @brief 建立"peerId → 公钥"快照
     *
     * 退出回调触发时成员已被移出成员表、编号失效，
     * 提前留下的快照是识别退出者的唯一依据。
     */
    static Status snapshot(const Tox* tox, uint32_t groupId,
                           QHash<uint32_t, ToxPk>& out);

private:
    /// 连续多少个空槽就可以认定后面没有成员了（群成员上限为 100）
    static constexpr uint32_t kMaxConsecutiveGaps = 128;
    /// 防御性扫描上限，避免异常编号导致长时间空转
    static constexpr uint32_t kAbsoluteScanLimit = 65536;
};

} // namespace Group
