/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#pragma once

#include "forwardtypes.h"

class ConferenceList;
class FriendList;
class Profile;

namespace Forward {

/**
 * @brief 转发目标枚举
 *
 * 职责单一：**只负责把好友列表与群列表变成 Target 列表**（含头像、群名兜底），
 * 不管界面布局、不管发送。
 *
 * 群名兜底规则：优先用保存的群名（title），没有标题才回退到默认显示名，
 * 避免无标题的群显示成群主或某个成员的名字。
 */
class TargetBuilder
{
public:
    /**
     * @brief 枚举全部可转发目标
     *
     * @param friendList 好友列表
     * @param conferenceList 群列表
     * @param profile 用于读取好友头像
     * @param avatarSize 头像边长（像素）
     */
    [[nodiscard]] static TargetList collect(FriendList& friendList, ConferenceList& conferenceList,
                                            Profile& profile, int avatarSize);

    /**
     * @brief 把任意头像裁成圆形
     *
     * 不裁的话，setFixedSize 会把原图压成方形小图，头像无法正常显示。
     */
    [[nodiscard]] static QPixmap makeCircleAvatar(const QPixmap& src, int size);
};

} // namespace Forward
