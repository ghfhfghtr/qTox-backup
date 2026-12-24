/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QAction>
#include <QLineEdit>

#include <memory>

class PasswordEdit : public QLineEdit
{
    Q_OBJECT
public:
    explicit PasswordEdit(QWidget* parent);
    ~PasswordEdit() override;

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    class EventHandler : QObject
    {
    public:
        QVector<QAction*> actions;

        EventHandler();
        ~EventHandler() override;
        void updateActions();
        bool eventFilter(QObject* obj, QEvent* event) override;
    };

    void registerHandler();
    void unregisterHandler();

private slots:
    // 【自定义修改】切换密码明文/密文显示
    void toggleReveal();
    // 【自定义修改】根据输入内容显示/隐藏眼睛按钮
    void onTextChanged(const QString& text);

private:
    QAction* action;
    // 【自定义修改】显示密码的眼睛按钮
    QAction* revealAction;
    bool revealed = false;

    static std::unique_ptr<EventHandler> eventHandler;
};
