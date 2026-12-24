/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "texteditmenu.h"

#include "src/widget/menu/contextmenu.h"
#include "src/widget/style.h"

#include <QApplication>
#include <QClipboard>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QLabel>
#include <QMouseEvent>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QTextCursor>
#include <QTextEdit>

namespace ContextMenu {

namespace {

// ---------------------------------------------------------------- QLineEdit
class LineEditAdapter final : public IEditable
{
public:
    explicit LineEditAdapter(QLineEdit* edit)
        : edit_(edit)
    {
    }

    bool canUndo() const override { return edit_->isUndoAvailable(); }
    bool canRedo() const override { return edit_->isRedoAvailable(); }
    bool hasSelection() const override { return edit_->hasSelectedText(); }
    // QLineEdit 本身没有 canPaste()（那是 QTextEdit 系列才有的），
    // 沿用旧实现的判定方式：看剪贴板里有没有文本。
    bool canPaste() const override
    {
        const QClipboard* board = QGuiApplication::clipboard();
        return board != nullptr && !board->text().isEmpty();
    }
    bool isEmpty() const override { return edit_->text().isEmpty(); }
    bool isReadOnly() const override { return edit_->isReadOnly(); }

    void undo() override { edit_->undo(); }
    void redo() override { edit_->redo(); }
    void cut() override { edit_->cut(); }
    void copy() override { edit_->copy(); }
    void paste() override { edit_->paste(); }
    void del() override { edit_->del(); }
    void selectAll() override { edit_->selectAll(); }

private:
    QLineEdit* edit_;
};

// ------------------------------------------------- QPlainTextEdit / QTextEdit
//
// 两者的编辑 API 完全一致（都基于 QTextDocument + QTextCursor），
// 因此共用一个适配器，只用模板参数区分具体类型。
template <typename TEdit>
class TextEditAdapter final : public IEditable
{
public:
    explicit TextEditAdapter(TEdit* edit)
        : edit_(edit)
    {
    }

    bool canUndo() const override { return edit_->document()->isUndoAvailable(); }
    bool canRedo() const override { return edit_->document()->isRedoAvailable(); }
    bool hasSelection() const override { return edit_->textCursor().hasSelection(); }
    bool canPaste() const override { return edit_->canPaste(); }
    bool isEmpty() const override { return edit_->document()->isEmpty(); }
    bool isReadOnly() const override { return edit_->isReadOnly(); }

    void undo() override { edit_->undo(); }
    void redo() override { edit_->redo(); }
    void cut() override { edit_->cut(); }
    void copy() override { edit_->copy(); }
    void paste() override { edit_->paste(); }

    // QLineEdit 有现成的 del()，而 QTextEdit 系列必须自己动 QTextCursor。
    // 这正是过去要写三份几乎相同代码的根源。
    void del() override
    {
        QTextCursor cursor = edit_->textCursor();
        if (cursor.hasSelection()) {
            cursor.removeSelectedText();
        }
    }

    void selectAll() override { edit_->selectAll(); }

private:
    TEdit* edit_;
};

}  // namespace

namespace {

/**
 * @brief 让 QLabel 选中全部文本
 *
 * QLabel 没有 selectAll()，但它在 TextSelectableByMouse 下，
 * 左键点击定位光标、Shift+左键扩展选区。这些行为都在 QWidget 的事件处理里，
 * 我们用合成事件复用它们，而不是去构造临时 QTextDocument
 * （旧实现那么做过，光标随即析构，什么都没选中）。
 */
void selectAllLabelText(QLabel* label)
{
    const QRect rect = label->rect();

    // 先确保可选中，否则 QWidget 不会处理选择事件
    const Qt::TextInteractionFlags wantFlags =
        label->textInteractionFlags() | Qt::TextSelectableByMouse;
    if (label->textInteractionFlags() != wantFlags) {
        label->setTextInteractionFlags(wantFlags);
    }

    // 点击末尾定位光标
    QMouseEvent press(QEvent::MouseButtonPress, QPointF(rect.right(), rect.center().y()),
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(label, &press);

    // Shift + 左键：把选区从末尾扩展到开头
    QMouseEvent shiftPress(QEvent::MouseButtonPress, QPointF(rect.left(), rect.center().y()),
                           Qt::LeftButton, Qt::LeftButton, Qt::ShiftModifier);
    QApplication::sendEvent(label, &shiftPress);

    QMouseEvent release(QEvent::MouseButtonRelease, QPointF(rect.left(), rect.center().y()),
                        Qt::LeftButton, Qt::NoButton, Qt::ShiftModifier);
    QApplication::sendEvent(label, &release);
}

}  // namespace

IEditable* adapt(QLineEdit* edit) { return new LineEditAdapter(edit); }
IEditable* adapt(QPlainTextEdit* edit) { return new TextEditAdapter<QPlainTextEdit>(edit); }
IEditable* adapt(QTextEdit* edit) { return new TextEditAdapter<QTextEdit>(edit); }

void execEditableMenu(IEditable* editable, QWidget* parent, const QPoint& globalPos, Style* style,
                      std::function<void()> pasteOverride)
{
    if (editable == nullptr) {
        return;
    }

    const bool readOnly = editable->isReadOnly();
    const bool hasSelection = editable->hasSelection();
    const bool hasText = !editable->isEmpty();

    MenuDesc desc;

    // 撤销/重做：只读控件即使有历史也不允许执行
    if (editable->canUndo() && !readOnly) {
        Item item(Action::Undo, QCoreApplication::translate("ContextMenu", "撤销"));
        item.shortcut = QKeySequence(QKeySequence::Undo);
        desc.addItem(item);
    }
    if (editable->canRedo() && !readOnly) {
        Item item(Action::Redo, QCoreApplication::translate("ContextMenu", "重做"));
        item.shortcut = QKeySequence(QKeySequence::Redo);
        desc.addItem(item);
    }
    if (!desc.items.empty()) {
        desc.addSeparator();
    }

    if (hasSelection) {
        Item cut(Action::Cut, QCoreApplication::translate("ContextMenu", "剪切"));
        cut.shortcut = QKeySequence(QKeySequence::Cut);
        cut.enabled = !readOnly;
        desc.addItem(cut);
    }
    if (hasSelection) {
        Item copy(Action::Copy, QCoreApplication::translate("ContextMenu", "复制"));
        copy.shortcut = QKeySequence(QKeySequence::Copy);
        desc.addItem(copy);
    }
    if (editable->canPaste()) {
        Item paste(Action::Paste, QCoreApplication::translate("ContextMenu", "粘贴"));
        paste.shortcut = QKeySequence(QKeySequence::Paste);
        paste.enabled = !readOnly;
        desc.addItem(paste);
    }
    if (hasSelection) {
        Item del(Action::Delete, QCoreApplication::translate("ContextMenu", "删除"));
        del.shortcut = QKeySequence(QKeySequence::Delete);
        del.enabled = !readOnly;
        desc.addItem(del);
    }
    if (hasSelection || editable->canPaste()) {
        desc.addSeparator();
    }

    if (hasText) {
        Item selectAll(Action::SelectAll, QCoreApplication::translate("ContextMenu", "全选"));
        selectAll.shortcut = QKeySequence(QKeySequence::SelectAll);
        desc.addItem(selectAll);
    }

    Style* effective = style != nullptr ? style : globalStyle();
    switch (exec(desc, parent, globalPos, effective)) {
    case Action::Undo:
        editable->undo();
        break;
    case Action::Redo:
        editable->redo();
        break;
    case Action::Cut:
        editable->cut();
        break;
    case Action::Copy:
        editable->copy();
        break;
    case Action::Paste:
        if (pasteOverride) {
            pasteOverride();
        } else {
            editable->paste();
        }
        break;
    case Action::Delete:
        editable->del();
        break;
    case Action::SelectAll:
        editable->selectAll();
        break;
    default:
        break;
    }
}

void execSelectableLabelMenu(QLabel* label, QWidget* parent, const QPoint& globalPos, Style* style)
{
    if (label == nullptr) {
        return;
    }

    const bool hasSelection = !label->selectedText().isEmpty();

    Item copy(Action::Copy, QCoreApplication::translate("ContextMenu", "复制"));
    copy.enabled = hasSelection;

    Item selectAll(Action::SelectAll, QCoreApplication::translate("ContextMenu", "全选"));

    MenuDesc desc;
    desc.addItem(copy);
    if (hasSelection) {
        desc.addItem(selectAll);
    }

    Style* effective = style != nullptr ? style : globalStyle();
    switch (exec(desc, parent, globalPos, effective)) {
    case Action::Copy:
        // QLabel 没有 copy()，复制选中文字要走剪贴板
        if (hasSelection) {
            QApplication::clipboard()->setText(label->selectedText(), QClipboard::Clipboard);
        }
        break;
    case Action::SelectAll:
        /* 【修复】旧实现（friendinfopage.cpp）构造了一个局部 QTextDocument +
         * QTextCursor 后立即析构，实际什么都没选中，等于"全选"是假的。
         *
         * QLabel 自身也没有 selectAll()。可行的做法是先用鼠标事件选中全段：
         * QLabel 的可选中能力内部就是靠 QWidget::mousePressEvent +
         * TextInteractionFlags 实现的，我们直接复用这条路径 ——
         * 把光标移到末尾后按住 Shift 触发"选中到开头"。 */
        selectAllLabelText(label);
        break;
    default:
        break;
    }
}

}  // namespace ContextMenu