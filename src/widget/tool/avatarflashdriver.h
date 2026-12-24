/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#pragma once

#include <QObject>

class QTimer;

/* 【自定义·公用组件】未读闪动驱动器：
 * 全应用只维护一个 600ms 闪动定时器，按订阅者计数自动启停。
 * 系统托盘未读头像闪动与联系人列表头像闪动都订阅这里的相位信号，
 * 同一功能只保留这一份实现，避免各处再写自己的定时器。 */
class AvatarFlashDriver : public QObject
{
    Q_OBJECT
public:
    static AvatarFlashDriver& instance();  // 全局唯一实例

    void retain();        // 多一个闪动订阅者（会话产生未读）
    void release();       // 少一个订阅者（未读清零/条目销毁）
    bool bright() const;  // 当前相位：true=亮（正常头像），false=暗

signals:
    void phaseChanged(bool bright);  // 相位切换广播：亮/暗交替（600ms 一次）

private:
    AvatarFlashDriver();
    void onTick();  // 定时器回调：切换相位并广播

    QTimer* timer_ = nullptr;  // 共用闪动定时器
    bool bright_ = true;       // 当前相位
    int watchers_ = 0;         // 订阅者计数
};
