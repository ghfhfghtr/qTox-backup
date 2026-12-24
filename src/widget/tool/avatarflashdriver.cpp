/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "avatarflashdriver.h"

#include <QTimer>

AvatarFlashDriver::AvatarFlashDriver()
{
    timer_ = new QTimer(this);
    timer_->setInterval(600);
    connect(timer_, &QTimer::timeout, this, [this] { onTick(); });
}

AvatarFlashDriver& AvatarFlashDriver::instance()
{
    static AvatarFlashDriver driver;
    return driver;
}

/* 加入订阅：第一个订阅者到来时启动共用定时器，相位从"亮"开始 */
void AvatarFlashDriver::retain()
{
    ++watchers_;
    if (watchers_ == 1) {
        bright_ = true;
        timer_->start();
    }
}

/* 移除订阅：最后一个订阅者离开时停止定时器并复位相位 */
void AvatarFlashDriver::release()
{
    if (watchers_ <= 0) {
        watchers_ = 0;
        return;
    }

    --watchers_;
    if (watchers_ == 0) {
        timer_->stop();
        bright_ = true;
    }
}

bool AvatarFlashDriver::bright() const
{
    return bright_;
}

/* 定时器回调：切换亮/暗相位并广播给全部订阅者 */
void AvatarFlashDriver::onTick()
{
    bright_ = !bright_;
    emit phaseChanged(bright_);
}
