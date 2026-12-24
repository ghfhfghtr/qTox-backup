/*
 * inputboxnav.h - 输入框光标导航（独立组件）
 *
 * 多行文本上下键快速跳转，单行保留历史消息回填。
 *
 * 职责边界:
 *   - 只提供"算出该怎么做"的纯逻辑, 不持有控件, 不发信号
 *   - 由调用方(ChatTextEdit)在自己的 keyPressEvent / 高度计算里取用
 *   这样同一套规则可被单聊、群聊、转发等所有输入框复用, 不必各写一遍
 */
#ifndef INPUTBOXNAV_H
#define INPUTBOXNAV_H

#include <QString>

namespace InputBoxNav {

/*
 * @brief 上/下方向键的行为
 */
enum class Action {
    None,   /* 不拦截, 交给 QTextEdit 默认处理 */
    JumpStart, /* 跳到文本开头 */
    JumpEnd    /* 跳到文本结尾 */
};

/*
 * @brief 判断一次按键是否应当被导航组件拦截
 *
 * @param key        按键码 (Qt::Key_Up / Qt::Key_Down)
 * @param modifiers  修饰键
 * @param allowMultiline 是否允许多行跳转
 *
 * 约定:
 *   - 单行输入框(allowMultiline=false)上下键不拦截, 交给历史消息回填,
 *     保留"按上箭头翻上一条消息"的既有行为
 *   - 多行时上下键跳到开头/结尾, 提高长句修改效率
 *
 * @return 该按键对应的动作
 */
Action actionFor(int key, Qt::KeyboardModifiers modifiers, bool allowMultiline);

} // namespace InputBoxNav

#endif // INPUTBOXNAV_H