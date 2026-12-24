/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QTextEdit>

class Style;
class QMimeData;

class ChatTextEdit final : public QTextEdit
{
    Q_OBJECT
public:
    explicit ChatTextEdit(QWidget* parent = nullptr);
    ~ChatTextEdit() override;
    void setLastMessage(QString lm);     /* 保存上一条消息（方向键上下切换） */
    void sendKeyEvent(QKeyEvent* event); /* 转发按键事件到输入框 */
    void setCtrlEnterToSend(bool enabled); /* 发送键模式：true = 仅 Ctrl+Enter 发送 */
    void setChatStyle(Style& style);      /* 绑定主题样式（右键菜单取色） */
    void setMessageFont(const QFont& font); /* 同步草稿、新输入与自适应行高 */
    // 所有聊天输入框共用焦点规则，后台窗口和隐藏会话不得主动抢焦点。
    static bool canFocusInWindow(const QWidget* widget);
    bool requestInputFocus(bool preserveOtherEditor = false);
    void forceResizeToContent();          /* 强制重新评估内容高度（重置缓存后发射 contentHeightChanged） */

private slots:
    void resizeToContent();             /* 内容变化时自动增高（上限多行，内容减少缩回单行） */

signals:
    void enterPressed();                 /* 回车键按下 */
    void escapePressed();                /* ESC 键按下 */
    void tabPressed();                   /* Tab 键按下 */
    void keyPressed();                   /* 任意键按下 */
    void pasteImage(const QPixmap& pixmap);          /* Ctrl+V 粘贴图片 */
    void pasteFiles(const QStringList& filePaths);   /* Ctrl+V 粘贴文件 */
    void contentHeightChanged(int height);           /* 输入框自适应高度变化（随内容自动增减） */

protected:
    void keyPressEvent(QKeyEvent* event) final;
    void contextMenuEvent(QContextMenuEvent* event) final;
    void insertFromMimeData(const QMimeData* source) final;
    void resizeEvent(QResizeEvent* event) override;

private:
    void retranslateUi();
    bool pasteIfImage(QKeyEvent* event);  /* 检测并处理粘贴图片 */
    bool pasteIfFile(QKeyEvent* event);   /* 检测并处理粘贴文件 */

private:
    QString lastMessage;                 /* 上一条消息缓存 */
    bool ctrlEnterToSend = false;        /* 发送键模式：true = 仅 Ctrl+Enter 发送 */
    int minEditorHeight = 0;             /* 输入框最小（单行）高度 */
    int maxEditorHeight = 0;             /* 输入框最大（多行）高度 */
    Style* chatStyle = nullptr;          /* 主题样式引用（右键菜单取色） */
    int lastTargetHeight = -1;           /* 上次发出的目标高度（未变则跳过发射，避免每键触发 splitter 链） */

};
