/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "passwordedit.h"

#include "src/platform/capslock.h"

#include <QCoreApplication>

std::unique_ptr<PasswordEdit::EventHandler> PasswordEdit::eventHandler{nullptr};

PasswordEdit::PasswordEdit(QWidget* parent)
    : QLineEdit(parent)
    , action(new QAction(this))
    , revealAction(new QAction(this))
{
    setEchoMode(QLineEdit::Password);

#ifdef QTOX_PLATFORM_EXT
    action->setIcon(QIcon(":/img/caps_lock.svg"));
    action->setToolTip(tr("已开启大写锁定"));
    addAction(action, QLineEdit::TrailingPosition);
#endif

    // 【自定义修改】眼睛按钮：仅在有输入时显示，点击切换明文/密文
    revealAction->setIcon(QIcon(":img/eye_hide.svg"));
    revealAction->setToolTip(tr("显示密码"));
    revealAction->setVisible(false);
    addAction(revealAction, QLineEdit::TrailingPosition);
    connect(revealAction, &QAction::triggered, this, &PasswordEdit::toggleReveal);
    connect(this, &QLineEdit::textChanged, this, &PasswordEdit::onTextChanged);
}

void PasswordEdit::toggleReveal()
{
    revealed = !revealed;
    setEchoMode(revealed ? QLineEdit::Normal : QLineEdit::Password);
    revealAction->setIcon(QIcon(revealed ? ":/img/eye_show.svg" : ":/img/eye_hide.svg"));
    revealAction->setToolTip(revealed ? tr("隐藏密码") : tr("显示密码"));
}

void PasswordEdit::onTextChanged(const QString& text)
{
    // 无输入时隐藏眼睛按钮；有输入才显示
    const bool hasText = !text.isEmpty();
    revealAction->setVisible(hasText);
    if (!hasText && revealed) {
        // 清空后复位为密文状态
        revealed = false;
        setEchoMode(QLineEdit::Password);
    revealAction->setIcon(QIcon(":/img/eye_hide.svg"));
    revealAction->setToolTip(tr("显示密码"));
    }
}

PasswordEdit::~PasswordEdit()
{
    unregisterHandler();
}

void PasswordEdit::registerHandler()
{
#ifdef QTOX_PLATFORM_EXT
    if (!eventHandler)
        eventHandler = std::make_unique<EventHandler>();
    if (!eventHandler->actions.contains(action))
        eventHandler->actions.append(action);
#endif
}

void PasswordEdit::unregisterHandler()
{
#ifdef QTOX_PLATFORM_EXT
    int idx;

    if (eventHandler && (idx = eventHandler->actions.indexOf(action)) >= 0) {
        eventHandler->actions.remove(idx);
        if (eventHandler->actions.isEmpty()) {
            eventHandler = nullptr;
        }
    }
#endif
}

void PasswordEdit::showEvent(QShowEvent* event)
{
    std::ignore = event;
#ifdef QTOX_PLATFORM_EXT
    action->setVisible(Platform::capsLockEnabled());
#endif
    registerHandler();
}

void PasswordEdit::hideEvent(QHideEvent* event)
{
    std::ignore = event;
    unregisterHandler();
}

PasswordEdit::EventHandler::EventHandler()
{
    QCoreApplication::instance()->installEventFilter(this);
}

PasswordEdit::EventHandler::~EventHandler()
{
    QCoreApplication::instance()->removeEventFilter(this);
}

void PasswordEdit::EventHandler::updateActions()
{
#ifdef QTOX_PLATFORM_EXT
    const bool caps = Platform::capsLockEnabled();

    for (QAction* actionIt : actions)
        actionIt->setVisible(caps);
#endif // QTOX_PLATFORM_EXT
}

bool PasswordEdit::EventHandler::eventFilter(QObject* obj, QEvent* event)
{
    switch (event->type()) {
    case QEvent::WindowActivate:
    case QEvent::KeyRelease:
        updateActions();
        break;
    default:
        break;
    }

    return QObject::eventFilter(obj, event);
}
