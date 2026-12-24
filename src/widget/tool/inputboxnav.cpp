/*
 * inputboxnav.cpp - 输入框光标导航实现
 *
 * 纯逻辑, 不依赖任何控件实例, 因此可被单聊/群聊/转发等所有输入框复用,
 * 也便于单独验证。
 */
#include "inputboxnav.h"

namespace InputBoxNav {

Action actionFor(int key, Qt::KeyboardModifiers modifiers, bool allowMultiline)
{
    // 带 Ctrl/Alt/Shift 的组合键有既定语义（如 Shift+上下选行），不要抢
    if (modifiers & (Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier)) {
        return Action::None;
    }
    if (!allowMultiline) {
        // 单行：保留"上下键翻历史消息"的既有行为，不拦截
        return Action::None;
    }
    if (key == Qt::Key_Up) {
        return Action::JumpStart;
    }
    if (key == Qt::Key_Down) {
        return Action::JumpEnd;
    }
    return Action::None;
}

} // namespace InputBoxNav