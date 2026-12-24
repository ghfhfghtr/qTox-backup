/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "chattextedit.h"

#include "inputboxnav.h"
#include "src/persistence/errorlogpath.h"
#include "src/widget/menu/texteditmenu.h"

#include "src/widget/style.h"
#include "src/widget/translator.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDir>
#include <QFileInfo>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QKeySequence>
#include <QMenu>
#include <QMimeData>
#include <QUrl>
#include <QTextCursor>
#include <QTextCharFormat>
#include <QTextDocument>
#include <QAbstractTextDocumentLayout>
#include <QResizeEvent>

ChatTextEdit::ChatTextEdit(QWidget* parent)
    : QTextEdit(parent)
{
    retranslateUi();
    setAcceptRichText(false);
    setAcceptDrops(false);
    if (viewport()) {
        viewport()->setAcceptDrops(false);
    }

    // 【自定义】输入框随内容自动增高：单行起步，最多 MAX_LINES 行，超出后滚动
    constexpr int MAX_LINES = 7;
    const int frameW = frameWidth() * 2;
    minEditorHeight =
        QFontMetrics(font()).height() + qCeil(document()->documentMargin()) * 2 + frameW;
    maxEditorHeight = minEditorHeight + QFontMetrics(font()).height() * (MAX_LINES - 1);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setMinimumHeight(minEditorHeight);
    // 仅在文档排版尺寸真正变化时重算高度，避免每次按键 contentsChanged 重复触发
    connect(document()->documentLayout(), &QAbstractTextDocumentLayout::documentSizeChanged,
            this, [this](const QSizeF&) { resizeToContent(); });

    Translator::registerHandler([this] { retranslateUi(); }, this);
}

void ChatTextEdit::setMessageFont(const QFont& messageFont)
{
    setFont(messageFont);
    document()->setDefaultFont(messageFont);
    // 统一草稿字体，保留原文和当前选区，不清空输入框。
    QTextCharFormat format;
    format.setFont(messageFont);
    QTextCursor draft(document());
    draft.select(QTextCursor::Document);
    draft.mergeCharFormat(format);
    const QTextCursor selection = textCursor();
    QTextCursor insertion = selection;
    insertion.clearSelection();
    setTextCursor(insertion);
    mergeCurrentCharFormat(format);
    setTextCursor(selection);

    constexpr int maxLines = 7;
    const int lineHeight = QFontMetrics(messageFont).height();
    minEditorHeight = lineHeight + qCeil(document()->documentMargin()) * 2 + frameWidth() * 2;
    maxEditorHeight = minEditorHeight + lineHeight * (maxLines - 1);
    setMinimumHeight(minEditorHeight);
    forceResizeToContent();
}

ChatTextEdit::~ChatTextEdit()
{
    Translator::unregister(this);
}

bool ChatTextEdit::canFocusInWindow(const QWidget* widget)
{
    if (!widget || !widget->isVisible() || !widget->isEnabled()) return false;
    const QWidget* owner = widget->window();
    if (!owner || !owner->isActiveWindow() || QApplication::activeWindow() != owner) return false;
    const QWidget* modal = QApplication::activeModalWidget();
    if (modal && modal != owner) return false;
    const QWidget* popup = QApplication::activePopupWidget();
    return !popup || popup == owner || owner->isAncestorOf(popup);
}

bool ChatTextEdit::requestInputFocus(bool preserveOtherEditor)
{
    if (!canFocusInWindow(this)) {
        qtoxDiagnosticTrace("[InputFocus]", "忽略后台聚焦 进程=%lld 请求=%p 当前窗口=%p 当前焦点=%p",
                            static_cast<long long>(QCoreApplication::applicationPid()),
                            static_cast<void*>(this), static_cast<void*>(QApplication::activeWindow()),
                            static_cast<void*>(QApplication::focusWidget()));
        return false;
    }
    QWidget* current = QApplication::focusWidget();
    if (preserveOtherEditor && current && current != this
        && (qobject_cast<QLineEdit*>(current) || qobject_cast<QTextEdit*>(current)
            || qobject_cast<QPlainTextEdit*>(current))) return false;
    if (!hasFocus()) setFocus(Qt::OtherFocusReason);
    return hasFocus();
}

void ChatTextEdit::keyPressEvent(QKeyEvent* event)
{
    const int key = event->key();
    if (key == Qt::Key_Enter || key == Qt::Key_Return) {
        const bool ctrl = (event->modifiers() & Qt::ControlModifier) != 0;
        const bool shift = (event->modifiers() & Qt::ShiftModifier) != 0;
        // 【自定义】发送键模式：ctrlEnterToSend=true 时仅 Ctrl+Enter 发送（Enter 换行）；
        // 否则 Enter 发送（Ctrl+Enter 也发送，保持兼容）
        if (ctrlEnterToSend) {
            if (ctrl && !shift) {
                emit enterPressed();
                return;
            }
        } else if (!ctrl && !shift) {
            emit enterPressed();
            return;
        }
    }
    if (key == Qt::Key_Escape) {
        emit escapePressed();
        return;
    }
    if (key == Qt::Key_Tab) {
        if (event->modifiers() != 0u)
            event->ignore();
        else {
            emit tabPressed();
            event->ignore();
        }
        return;
    }
    if (key == Qt::Key_Up && toPlainText().isEmpty()) {
        setPlainText(lastMessage);
        requestInputFocus();
        moveCursor(QTextCursor::MoveOperation::End, QTextCursor::MoveMode::MoveAnchor);
        return;
    }

    /* 【输入框导航】上下键跳到开头/结尾，便于高效修改长句。
     *
     * 判定规则集中在 InputBoxNav 组件里，单聊/群聊/转发共用同一套，
     * 避免每个输入框各写一遍、行为互相不一致。
     * 单行输入框不拦截，保留"按上下键翻历史消息"的既有行为。 */
    if (const auto nav = InputBoxNav::actionFor(key, event->modifiers(), true);
        nav != InputBoxNav::Action::None) {
        const QTextCursor::MoveOperation op
            = (nav == InputBoxNav::Action::JumpStart) ? QTextCursor::MoveOperation::Start
                                                      : QTextCursor::MoveOperation::End;
        moveCursor(op, QTextCursor::MoveMode::MoveAnchor);
        /* 必须拦下默认处理：否则 Qt 会先按行移动，光标又被我们移回去 */
        return;
    }

    /* Ctrl+V 粘贴：优先匹配图片，其次匹配文件路径 */
    if (event->matches(QKeySequence::Paste)) {
        if (pasteIfImage(event)) {
            return;
        }
        if (pasteIfFile(event)) {
            return;
        }
    }
    emit keyPressed();
    QTextEdit::keyPressEvent(event);
}

void ChatTextEdit::setLastMessage(QString lm)
{
    lastMessage = lm;
}

void ChatTextEdit::setCtrlEnterToSend(bool enabled)
{
    ctrlEnterToSend = enabled;
}

void ChatTextEdit::setChatStyle(Style& style)
{
    chatStyle = &style;
}

void ChatTextEdit::retranslateUi()
{
    setPlaceholderText(tr("在此输入消息..."));
}

/* 【已合并到 ContextMenu】原本这里手写了整套编辑菜单（撤销/重做/剪切/复制/
 * 粘贴/删除/全选），与 main.cpp 里的两份几乎逐字符相同。
 *
 * 本控件有两个专属行为，通过组件的回调保留：
 *   1. 粘贴：剪贴板里有图片/文件 URL 时也要启用，并走自定义的
 *      pasteIfImage / pasteIfFile 流程，而不是 QTextEdit::paste()。
 *   2. 样式：原先用 constructMenuStyleSheet() 手写样式表；现已统一走
 *      Style::applyThemeToMenu，各处菜单不再各写一套配色。
 */
void ChatTextEdit::contextMenuEvent(QContextMenuEvent* event)
{
    // 组件按 QTextEdit 的 canPaste()（只认纯文本）判断，这里额外放宽：
    // 剪贴板里有图片或文件 URL 时同样允许粘贴。
    // canPaste 覆写为"文本/图片/URL 任一存在"
    struct PasteAware : public ContextMenu::IEditable {
        ChatTextEdit* self = nullptr;
        bool canPaste() const override
        {
            if (self->canPaste()) {
                return true;
            }
            if (self->isReadOnly()) {
                return false;
            }
            const QClipboard* cb = QApplication::clipboard();
            if (cb == nullptr) {
                return false;
            }
            const QMimeData* md = cb->mimeData();
            return md != nullptr && (md->hasImage() || md->hasUrls());
        }
        // 其余接口直接转发给 self
        bool canUndo() const override { return self->document()->isUndoAvailable(); }
        bool canRedo() const override { return self->document()->isRedoAvailable(); }
        bool hasSelection() const override { return self->textCursor().hasSelection(); }
        bool isEmpty() const override { return self->document()->isEmpty(); }
        bool isReadOnly() const override { return self->isReadOnly(); }
        void undo() override { self->undo(); }
        void redo() override { self->redo(); }
        void cut() override { self->cut(); }
        void copy() override { self->copy(); }
        void paste() override { self->paste(); }
        void del() override
        {
            QTextCursor c = self->textCursor();
            if (c.hasSelection()) {
                c.removeSelectedText();
            }
        }
        void selectAll() override { self->selectAll(); }
    };

    PasteAware wrapper;
    wrapper.self = this;

    // 【自定义修改】输入框右键菜单跟随主题
    ContextMenu::execEditableMenu(&wrapper, this, event->globalPos(), chatStyle,
                                  [this]() {
                                      // 【自定义】右键粘贴：优先图片/文件 URL
                                      QKeyEvent ev(QEvent::KeyPress, Qt::Key_V,
                                                   Qt::ControlModifier);
                                      if (pasteIfImage(&ev) || pasteIfFile(&ev)) {
                                          return;
                                      }
                                      QTextEdit::paste();
                                  });

}

void ChatTextEdit::insertFromMimeData(const QMimeData* source)
{
    // Qt 6.4.2 inspects formats().first() before inserting text.  Clipboard
    // providers are allowed to expose an empty format list, so handle this
    // plain-text editor directly instead of entering that unsafe path.
    if (source == nullptr || isReadOnly()) {
        return;
    }

    const QString text = source->text();
    if (!text.isEmpty()) {
        insertPlainText(text);
    }
}

void ChatTextEdit::sendKeyEvent(QKeyEvent* event)
{
    emit keyPressEvent(event);
}

// 文字换行、窗口宽度和字体变化均按文档的真实排版高度计算，最多七行。
void ChatTextEdit::resizeToContent()
{
    // 单行在默认输入区内居中；多行和展开模式保留顶部排版，不把空白计入内容高度。
    const int lineArea = qMin(height(), qRound(44 * Style::uiScaleFactor()));
    const int top = qMax(0, (lineArea - qCeil(document()->size().height()) - frameWidth() * 2) / 2);
    if (viewportMargins().top() != top) {
        setViewportMargins(0, top, 0, 0);
    }
    const int target = qBound(minEditorHeight,
        qCeil(document()->size().height()) + frameWidth() * 2 + 2, maxEditorHeight);
    if (target == lastTargetHeight) return;
    lastTargetHeight = target;
    emit contentHeightChanged(target);
}

void ChatTextEdit::resizeEvent(QResizeEvent* event)
{
    QTextEdit::resizeEvent(event);
    resizeToContent();
}

/* 强制重新评估内容高度：重置 lastTargetHeight 缓存后调用 resizeToContent，
 * 确保即使内容高度未变也能发射 contentHeightChanged。
 * 用于 cancelReply() 等场景——回复栏隐藏后 minFoot 变化需要重新计算 splitter 高度。 */
void ChatTextEdit::forceResizeToContent()
{
    lastTargetHeight = -1;
    resizeToContent();
}

/* 检测剪贴板是否包含图片，若有则发射 pasteImage 信号 */
bool ChatTextEdit::pasteIfImage(QKeyEvent* event)
{
    std::ignore = event;
    const QClipboard* const clipboard = QApplication::clipboard();
    if (clipboard == nullptr) {
        return false;
    }

    const QMimeData* const mimeData = clipboard->mimeData();
    if ((mimeData == nullptr) || !mimeData->hasImage()) {
        return false;
    }

    const QPixmap pixmap(clipboard->pixmap());
    if (pixmap.isNull()) {
        return false;
    }

    emit pasteImage(pixmap);
    return true;
}

/* 检测剪贴板是否包含本地文件 URL，若有则发射 pasteFiles 信号 */
bool ChatTextEdit::pasteIfFile(QKeyEvent* event)
{
    std::ignore = event;
    const QClipboard* const clipboard = QApplication::clipboard();
    if (clipboard == nullptr) {
        return false;
    }

    const QMimeData* const mimeData = clipboard->mimeData();
    if (mimeData == nullptr) {
        return false;
    }

    /* 只处理文件管理器复制的本地文件 URL */
    if (!mimeData->hasUrls()) {
        return false;
    }

    const QList<QUrl> urls = mimeData->urls();
    QStringList filePaths;
    for (const QUrl& url : urls) {
        if (!url.isLocalFile()) {
            continue;
        }
        const QString path = url.toLocalFile();
        QFileInfo fi(path);
        if (fi.exists() && (fi.isFile() || fi.isDir())) {
            filePaths.append(path);
        }
    }

    if (filePaths.isEmpty()) {
        return false;
    }

    emit pasteFiles(filePaths);
    return true;
}

/* 【已合并到 ContextMenu】输入框右键菜单的配色与尺寸统一由
 * Style::applyThemeToMenu 提供，本类不再维护自己的菜单样式表，
 * 避免出现"菜单样式写了两份、主题改了却不生效"的情况。 */
