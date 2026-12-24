/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#pragma once

#include "src/core/toxpk.h"

#include <QString>

#include <cstdint>

class Core;

namespace Group {

/**
 * @brief 群内管理操作类型
 */
enum class Action {
    KickPeer,        ///< 移出成员
    GrantModerator,  ///< 设为管理员
    RevokeModerator, ///< 取消管理员
    SetPassword,     ///< 设置群密码
    SetPeerLimit,    ///< 设置人数上限
    SetTopicLock,    ///< 锁定群名
};

/**
 * @brief 一次权限判定的结果
 */
struct Decision {
    bool allowed = false;   ///< 是否允许
    QString reason;         ///< 不允许的原因（allowed 为 true 时为空）

    /**
     * @brief 允许通过
     */
    [[nodiscard]] static Decision allow()
    {
        return Decision{true, QString()};
    }

    /**
     * @brief 拒绝，并给出原因
     */
    [[nodiscard]] static Decision deny(const QString& why)
    {
        return Decision{false, why};
    }
};

/**
 * @brief 群权限判定
 *
 * 职责单一：**只回答"能不能做"**，不执行任何操作、不碰界面。
 *
 * 【为什么需要它】此前踢人与授权都只发自定义包、接收端零校验，
 * 任何普通成员都能伪造管理指令。现在改为走 NGC 原生接口，
 * 协议层会自行校验权限；本组件负责在调用前给出**明确的拒绝理由**，
 * 让界面能弹出可读的提示，而不是"操作失败"四个字。
 *
 * 判定规则（与 NGC 协议一致）：
 * - 移出成员：群主或管理员
 * - 设为/取消管理员：仅群主
 * - 群密码 / 人数上限 / 锁定群名：仅群主
 */
class Permissions
{
public:
    /**
     * @brief 自己是否对该操作有权限
     *
     * @param core 核心
     * @param groupId 群编号
     * @param action 操作类型
     */
    [[nodiscard]] static Decision checkOwnAction(Core& core, uint32_t groupId, Action action);

    /**
     * @brief 指定成员（以 peer 编号给出）是否有权限执行某操作
     *
     * 用于校验**收到的**自定义管理包发送者身份，防止老客户端伪造指令。
     *
     * @param core 核心
     * @param groupId 群编号
     * @param senderPeerNumber 发送者的群内编号（来自协议回调，天然可信）
     * @param action 操作类型
     */
    [[nodiscard]] static Decision checkPeerAction(Core& core, uint32_t groupId,
                                                  uint32_t senderPeerNumber, Action action);

    /**
     * @brief 自己是否在群内拥有管理权限（群主或管理员）
     */
    [[nodiscard]] static bool canModerate(Core& core, uint32_t groupId);

    /**
     * @brief 自己是否为群主
     */
    [[nodiscard]] static bool isFounder(Core& core, uint32_t groupId);

    /**
     * @brief 某个 peer 是否为群主
     */
    [[nodiscard]] static bool isPeerFounder(Core& core, uint32_t groupId, uint32_t peerNumber);
};

} // namespace Group