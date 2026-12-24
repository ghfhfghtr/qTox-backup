/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#pragma once

#include "src/core/conferenceid.h"
#include "src/core/toxpk.h"

#include <QList>
#include <QPixmap>
#include <QString>

#include <cstdint>

namespace Forward {

/** 一次最多转发多少条消息，避免一次发太多把界面卡住 */
inline constexpr int kMaxForwardEntries = 50;

/**
 * @brief 待转发的一条消息
 *
 * 【设计要点】这里存的是**点击那一刻就已经取好的内容快照**，不是聊天记录索引。
 * 旧实现把索引（forwardTargetIdx）存在成员变量里，等用户点"转发"时才回聊天记录
 * 取内容；期间聊天区还在跑事件循环（分页装入、历史回收、新消息到达），
 * 索引与内容的对应关系已经不可靠，会出现"点的是 A、发出去的是 B"。
 * 快照在菜单构建时就固定下来，从根上消除这类错位。
 */
struct Entry {
    QString sender;   ///< 原发送者显示名
    QString time;     ///< 原发送时间（已格式化）
    QString content;  ///< 消息正文快照

    /**
     * @brief 判断这条消息是否值得转发
     *
     * 已撤回、空白内容的条目不转发。
     */
    [[nodiscard]] bool isValid() const;
};

/**
 * @brief 转发目标（好友或群聊）
 *
 * 【设计要点】好友目标必须带公钥（ToxPk），不能只带数字好友号：
 * 发送要走该好友自己的消息分发器才能产生本地回显，
 * 而分发器是按公钥查找的。旧实现只存了 uint32 好友号，
 * 导致转发好友时只能绕过分发器直连底层，发出去的消息自己这边看不到。
 */
struct Target {
    enum class Type {
        Friend,     ///< 好友
        Conference, ///< 群聊
    };

    Type type = Type::Friend;
    QString name;            ///< 显示名（好友为昵称，群聊为群名）
    ToxPk friendPk;          ///< 好友公钥（type == Friend 时有效）
    uint32_t friendNum = 0;  ///< 数字好友号
    uint32_t conferenceNum = 0; ///< 数字群号
    ConferenceId conferenceId;   ///< 群持久化 ID（type == Conference 时用于查分发器）
    QPixmap avatar;          ///< 圆形头像（群聊为首字色块）

    /**
     * @brief 判断目标是否可用
     */
    [[nodiscard]] bool isValid() const;
};

using EntryList = QList<Entry>;
using TargetList = QList<Target>;

} // namespace Forward