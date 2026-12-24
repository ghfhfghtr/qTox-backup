/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#pragma once

#include "forwardtypes.h"

class Core;

namespace Forward {

/**
 * @brief 转发发送结果
 */
struct SendReport {
    int  successCount = 0;      ///< 成功发出的条数
    int  failureCount = 0;      ///< 发出失败的条数
    bool allSkipped = false;    ///< 因内容为空等原因一条都没发

    /**
     * @brief 本次是否至少发出了一条
     */
    [[nodiscard]] bool hasSent() const
    {
        return successCount > 0;
    }
};

/**
 * @brief 转发发送器
 *
 * 职责单一：**只负责把已确定的内容发给目标**，并保证自己这边能回显。
 *
 * 【本组件修掉的关键缺陷】
 * 旧实现给好友转发时直接调底层 core.sendMessage()，绕开了消息分发器，
 * 结果消息发得出去、对方也收得到，但**自己这边既不显示、历史里也不落库**。
 * （群转发早年修过同一个问题，好友这条路一直漏着。）
 *
 * 现在统一走各自会话的消息分发器：
 *   - 好友 -> 该好友的 FriendMessageDispatcher
 *   - 群聊 -> 该群的 ConferenceMessageDispatcher
 * 分发器会负责本地回显气泡、写入聊天历史、带上引用关系。
 * 分发器取不到时才退回底层直连（此时至少保证内容送达），并计为失败以便排查。
 */
class Dispatcher
{
public:
    /**
     * @brief 发送一批内容到一批目标
     *
     * @param core 底层核心（分发器缺失时的兜底通道）
     * @param targets 勾选的目标
     * @param contents 要发出去的内容（对应 targets × contents 的笛卡尔积）
     * @return 发送统计
     */
    static SendReport send(const Core& core, const TargetList& targets,
                             const QStringList& contents);

    /**
     * @brief 发送单条内容到单个目标
     */
    static SendReport sendTo(const Core& core, const Target& target, const QString& content);
};

} // namespace Forward