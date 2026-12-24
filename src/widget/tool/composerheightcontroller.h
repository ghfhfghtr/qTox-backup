/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QObject>
#include <QPointer>
#include <QTimer>

class ChatTextEdit;
class Style;
class QSplitter;
class QPushButton;
class QWidget;
class ToxPk;
class ChatId;

// 单聊和群聊共用：内容增高、悬停展开、回复栏补偿和展开状态记忆。
class ComposerHeightController final : public QObject
{
    Q_OBJECT
public:
    ComposerHeightController(QWidget* host, QSplitter* splitter, QWidget* container,
                             ChatTextEdit* editor, QWidget* replyBar, Style& style,
                             const QString& appDataDirectory, const ToxPk& account,
                             const ChatId& conversation);
    ~ComposerHeightController() override;
    void refresh();
    bool isExpanded() const { return expanded; }
protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
private:
    void queueRefresh();
    void updateHover();
    void toggleExpanded();
    QPointer<QWidget> host, container, replyBar;
    QPointer<QSplitter> splitter;
    QPointer<ChatTextEdit> editor;
    QPointer<QPushButton> button;
    Style& style;
    QString preferencesPath;
    QString preferenceKey;
    QTimer hoverTimer;
    bool expanded = false;
    bool queued = false;
    bool updating = false;
    int contentHeight = 0;
};
