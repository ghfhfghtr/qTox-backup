/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#pragma once

#include <QAction>
#include <QAbstractTextDocumentLayout>

#include <functional>

class QLabel;
class QLineEdit;
class QMenu;
class QPlainTextEdit;
class QPoint;
class QString;
class QTextEdit;
class QWidget;

class Style;

namespace ContextMenu {

/**
 * @brief 文本控件的编辑操作接口
 *
 * 把 QLineEdit / QPlainTextEdit / QTextEdit 三者对"编辑动作"的调用差异
 * 收敛成一个接口，具体实现见 contextmenu.cpp。
 *
 * 【为什么需要这层抽象】三者都支持撤销/重做/剪切/复制/粘贴/全选，
 * 但三处 API 名字各不相同：
 *   - 撤销：QTextEdit::undo() / QLineEdit::undo()      （一致）
 *   - 删除：QLineEdit::del() vs QTextEdit 需自己操作 QTextCursor
 * 过去 main.cpp 里为了统一菜单项，硬写了**三份几乎逐字符相同**的菜单代码，
 * 差别仅在"删除"和"粘贴"的实现方式。
 */
class IEditable
{
public:
    virtual ~IEditable() = default;

    /// 文档是否可撤销 / 可重做
    virtual bool canUndo() const = 0;
    virtual bool canRedo() const = 0;

    /// 当前是否选中了文本
    virtual bool hasSelection() const = 0;

    /// 剪贴板里是否有可粘贴内容
    virtual bool canPaste() const = 0;

    /// 文档是否为空（空文档无"全选"可言）
    virtual bool isEmpty() const = 0;

    /// 是否只读
    virtual bool isReadOnly() const = 0;

    /// 执行各编辑动作
    virtual void undo() = 0;
    virtual void redo() = 0;
    virtual void cut() = 0;
    virtual void copy() = 0;
    virtual void paste() = 0;
    virtual void del() = 0;
    virtual void selectAll() = 0;
};

/// 构造 QLineEdit 的适配器（搜索框、SpinBox 内嵌输入框、可编辑 ComboBox 内嵌等）
IEditable* adapt(QLineEdit* edit);

/// 构造 QPlainTextEdit 的适配器
IEditable* adapt(QPlainTextEdit* edit);

/// 构造 QTextEdit 的适配器
IEditable* adapt(QTextEdit* edit);

/**
 * @brief 为文本控件弹出标准编辑菜单并执行用户所选动作
 *
 * 内部完成：按控件状态决定各项可用性 → 组装菜单 → 弹出 → 执行。
 * 调用方不需要再写一遍菜单项，也不需要处理各控件的 API 差异。
 *
 * 合并了原先散落在 main.cpp（3 份）、chattextedit.cpp、friendinfopage.cpp
 * 共 5 处的重复实现。
 *
 * @param editable 目标控件（由 adapt() 构造）
 * @param parent 菜单父对象
 * @param globalPos 弹出位置
 * @param style 主题；**省略或传 nullptr 时自动使用全局 Style**
 *        （见 setGlobalStyle），保证全应用右键菜单外观一致
 * @param pasteOverride 自定义粘贴实现；为空则走 editable->paste()。
 *        聊天输入框需要它来支持粘贴图片/文件。
 *
 * @note 不另设 4 参重载：有了默认参数再提供一个无 pasteOverride 的重载，
 *       调用点会因二义性编译失败（实测 main.cpp 三处全中）。
 */
void execEditableMenu(IEditable* editable, QWidget* parent, const QPoint& globalPos,
                      Style* style = nullptr, std::function<void()> pasteOverride = nullptr);

/**
 * @brief 可选中文本 QLabel 的菜单：复制 / 全选
 *
 * 合并了原先 main.cpp 与 friendinfopage.cpp 中的两份实现。
 *
 * 【顺带修掉的 bug】friendinfopage 原实现里 QLabel 的"全选"构造了一个局部
 * QTextDocument + QTextCursor 后立即析构，实际上什么都没选中。
 * 这里改为在 QLabel 上调用 selectAll()，真正生效。
 *
 * @param label 目标标签
 * @param parent 菜单父对象
 * @param globalPos 弹出位置
 * @param style 主题；**省略或传 nullptr 时自动使用全局 Style**
 *        （见 setGlobalStyle），保证全应用右键菜单外观一致
 */
void execSelectableLabelMenu(QLabel* label, QWidget* parent, const QPoint& globalPos,
                             Style* style = nullptr);

}  // namespace ContextMenu