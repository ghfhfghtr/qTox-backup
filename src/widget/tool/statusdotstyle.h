/*
 * statusdotstyle.h - 联系人状态灯绘制样式（独立组件）
 *
 * 要解决的问题:
 *   忙碌(Busy) 与 离线(Offline) 原本都是纯红色实心圆，两者视觉上完全一样，
 *   用户无法分辨"人还在但不接事"和"人根本不在"。
 *
 * 本组件负责一件事: 给定状态，画出彼此可区分的圆点。
 *   - 在线   实心绿
 *   - 离开   实心黄
 *   - 忙碌   红色圆点 + 中间一道横杠（暂停符号的变体）
 *   - 离线   实心红
 *
 * 之所以抽成独立组件，而不是在 FriendWidget 里加个 if:
 *   好友列表、分组展开列表、联系人弹窗等处都画同一个状态灯，
 *   规则只应有一份定义，否则改一处必漏另一处。
 */
#pragma once

#include <QColor>
#include <QImage>

#include "src/model/status.h"

namespace StatusDot {

/**
 * @brief 状态对应的圆点颜色
 */
QColor colorFor(Status::Status status);

/**
 * @brief 绘制状态圆点
 *
 * @param size   圆点直径（像素）
 * @param status 要表达的状态
 * @return 透明背景的圆点图，可直接交给 QLabel 显示
 */
QImage render(int size, Status::Status status);

/**
 * @brief 是否需要在圆点内画横杠（忙碌）
 *
 * 单独暴露出来，便于调用方在别处复用同一判定。
 */
bool needsBar(Status::Status status);

} // namespace StatusDot