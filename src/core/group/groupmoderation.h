/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#pragma once

#include "grouppermissions.h"

#include <QString>

#include <cstdint>

class Core;

namespace Group {

/**
 * @brief 一次群管理操作的结果
 */
struct ModerationResult {
    bool success = false;    ///< 是否成功
    QString message;         ///< 失败原因（成功时为空），可直接展示给用户

    /**
     * @brief 成功
     */
    [[nodiscard]] static ModerationResult ok()
    {
        return ModerationResult{true, QString()};
    }

    /**
     * @brief 失败并带原因
     */
    [[nodiscard]] static ModerationResult fail(const QString& why)
    {
        return ModerationResult{false, why};
    }
};

/**
 * @brief 群管理执行器
 *
 * 职责单一：**把管理操作真正执行掉**——先查权限，再调 NGC 原生接口。
 *
 * 【本组件修掉的关键缺陷】
 * 此前踢人与授权都只是往群里广播一个自定义包，接收端仅弹个信号，
 * 从头到尾没调用过 NGC 原生接口：
 *   - 踢人：被踢者其实仍在群里，还能继续发言；
 *   - 授权：协议层角色从未改变，界面上"管理员"是假的；
 *   - 且接收端零校验，任何普通成员都能伪造这两个包。
 *
 * 现在统一走 toxcore 原生接口，由**协议层**保证权限与同步，
 * 本组件负责"调用前的权限判定 + 公钥转成员编号 + 失败原因翻译"。
 */
class Moderation
{
public:
    /**
     * @brief 移出群成员
     *
     * @param core 核心
     * @param groupId 群编号
     * @param targetPk 被移出者的公钥
     */
    [[nodiscard]] static ModerationResult kickPeer(Core& core, uint32_t groupId,
                                                    const ToxPk& targetPk);

    /**
     * @brief 设置/取消管理员
     *
     * @param core 核心
     * @param groupId 群编号
     * @param targetPk 目标成员公钥
     * @param isAdmin true 设为管理员，false 取消
     */
    [[nodiscard]] static ModerationResult setModerator(Core& core, uint32_t groupId,
                                                        const ToxPk& targetPk, bool isAdmin);

    /**
     * @brief 校验"收到的"自定义管理包发送者是否有权限
     *
     * 老客户端仍在广播 OPCODE_KICK_PEER / OPCODE_ADMIN_SET，
     * 这里在接收端做一次身份校验，防止伪造。
     *
     * @param core 核心
     * @param groupId 群编号
     * @param senderPeerNumber 发送者的群内编号（来自协议回调）
     * @param action 操作类型
     */
    [[nodiscard]] static ModerationResult verifyRemoteSender(Core& core, uint32_t groupId,
                                                              uint32_t senderPeerNumber,
                                                              Action action);
};

} // namespace Group