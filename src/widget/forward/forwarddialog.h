/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#pragma once

#include "forwarddispatcher.h"
#include "forwardtargets.h"
#include "forwardtypes.h"

#include <QObject>

class ConferenceList;
class Core;
class EmoticonsWidget;
class FriendList;
class Profile;
class Settings;
class SmileyPack;
class Style;

namespace Forward {

/**
 * @brief 转发对话框
 *
 * 职责单一：**只负责"选目标 + 编辑内容 + 触发发送"这个界面流程**。
 * 单条转发、多选批量转发共用这一个对话框（旧实现存在三份几乎相同的界面代码，
 * 分别长在三个函数里，行为还不一致，已合并到本组件）。
 *
 * 界面两步：
 *   第一步 勾选好友/群（支持全选、取消全选）
 *   第二步 预览并编辑要发出去的内容，插入表情，发送
 */
class Dialog
{
public:
    /**
     * @brief 对话框所需的外部依赖
     *
     * 只传真正需要的，避免把整个会话对象都耦合进来。
     */
    struct Context {
        const Core& core;           ///< 底层核心（兜底通道；会话本身持有的是 const 引用）
        Settings& settings;         ///< 设置（表情面板需要）
        Style& style;               ///< 主题配色
        SmileyPack& smileyPack;     ///< 表情包
        FriendList& friendList;     ///< 好友列表
        ConferenceList& conferenceList; ///< 群列表
        Profile& profile;           ///< 头像读取
        QWidget* parent = nullptr;  ///< 父窗口
    };

    /**
     * @brief 弹出转发对话框
     *
     * @param ctx 外部依赖
     * @param entries 待转发条目（单条或多条），为空则不弹窗
     */
    static void exec(const Context& ctx, const EntryList& entries);
};

} // namespace Forward