/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#pragma once

#include "groupmoderation.h"

#include <QString>

#include <tox/tox.h>

#include <cstdint>

class Core;

namespace Group {

/**
 * @brief 群的隐私类型
 *
 * 注意：本项目所用的 toxcore 版本只提供两种隐私状态（公开 / 私密），
 * 没有"秘密"这一档。审查报告里提到的 SECRET 在当前依赖里并不存在，
 * 因此这里只暴露两档，避免写出编译不过或语义不明的枚举。
 *
 * 两种状态的差别很实际：
 * - 公开：群 ID 可被发现，拿到就能进
 * - 私密：只能由群内成员邀请加入
 */
enum class Privacy {
    Public,  ///< 公开：群 ID 可被发现，拿到就能进
    Private, ///< 私密：只能由群内成员邀请加入
};

/**
 * @brief 建群参数
 */
struct CreateOptions {
    QString name;                      ///< 创建时使用的群名称
    Privacy privacy = Privacy::Public; ///< 隐私类型
    QString password;                   ///< 群密码，空表示不设密码
    uint16_t peerLimit = 0;             ///< 人数上限，0 表示使用默认
};

/**
 * @brief 群隐私与限制设置
 *
 * 职责单一：**只做建群参数与群设置的落地**——隐私类型、密码、人数上限、话题锁定。
 * 成员管理（踢人、授权）不在此列，那是 groupmoderation 的事。
 */
class PrivacySettings
{
public:
    [[nodiscard]] static QString validateName(const QString& name);
    [[nodiscard]] static QString validatePassword(const QString& password);
    /**
     * @brief 把隐私类型翻译成建群接口需要的枚举
     */
    [[nodiscard]] static Tox_Group_Privacy_State toToxState(Privacy privacy);

    /**
     * @brief 隐私类型的中文名
     */
    [[nodiscard]] static QString displayName(Privacy privacy);

    /**
     * @brief 设置群密码（传空字符串表示取消密码）
     */
    [[nodiscard]] static ModerationResult applyPassword(Core& core, uint32_t groupId,
                                                        const QString& password);

    /**
     * @brief 设置人数上限（0 表示恢复默认上限）
     */
    [[nodiscard]] static ModerationResult applyPeerLimit(Core& core, uint32_t groupId,
                                                         uint16_t peerLimit);

    /**
     * @brief 锁定/解锁群名（锁定后仅管理员可改）
     */
    [[nodiscard]] static ModerationResult applyTopicLock(Core& core, uint32_t groupId,
                                                         bool enabled);
};

} // namespace Group
