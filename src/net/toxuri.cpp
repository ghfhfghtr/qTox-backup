/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "toxuri.h"

#include "src/core/core.h"
#include "src/widget/tool/imessageboxmanager.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QString>
#include <QThread>
#include <QVBoxLayout>

/**
 * @brief Shows a dialog asking whether or not to add this tox address as a friend.
 * @note Will wait until the core is ready first.
 * @param toxURI Tox URI to try to add.
 * @return True, if tox URI is correct, false otherwise.
 */
bool ToxURIDialog::handleToxURI(const QString& toxURI)
{
    const QString toxAddress = toxURI.mid(4);

    const ToxId toxId(toxAddress);
    QString error = QString();
    if (!toxId.isValid()) {
        qWarning() << "无效的 Tox 地址:" << toxAddress;
        error = QMessageBox::tr("%1 不是有效的 Tox 地址。").arg(toxAddress);
    } else if (toxId == core.getSelfId()) {
        error = QMessageBox::tr("您不能添加自己为好友！",
                                "尝试将您自己的 Tox ID 添加为好友时");
    }

    if (!error.isEmpty()) {
        messageBoxManager.showWarning(QMessageBox::tr("无法添加好友"), error);
        return false;
    }

    setUserId(toxURI);

    const int result = exec();
    if (result == QDialog::Accepted) {
        core.requestFriendship(toxId, getRequestMessage());
    }

    return true;
}

void ToxURIDialog::setUserId(const QString& userId)
{
    friendsLabel->setText(tr("是否将 %1 添加为好友？").arg(userId));
    userIdEdit->setText(userId);
}

ToxURIDialog::ToxURIDialog(QWidget* parent, Core& core_, IMessageBoxManager& messageBoxManager_)
    : QDialog(parent)
    , core{core_}
    , messageBoxManager{messageBoxManager_}
{
    const QString defaultMessage =
        QObject::tr("%1 你好！来用 Tox 找我吧？",
                    "Default message in Tox URI friend requests. Write something appropriate!");
    const QString username = core.getUsername();
    const QString message = defaultMessage.arg(username);

    setWindowFlags(windowFlags() & ~Qt::WindowContextHelpButtonHint);
    setWindowTitle(tr("添加好友", "Title of the window to add a friend through Tox URI"));

    friendsLabel = new QLabel("", this);
    userIdEdit = new QLineEdit("", this);
    userIdEdit->setCursorPosition(0);
    userIdEdit->setReadOnly(true);

    auto* userIdLabel = new QLabel(tr("用户ID："), this);
    auto* messageLabel = new QLabel(tr("好友请求消息："), this);
    messageEdit = new QPlainTextEdit(message, this);

    auto* buttonBox = new QDialogButtonBox(Qt::Horizontal, this);

    buttonBox->addButton(tr("发送", "Send a friend request"), QDialogButtonBox::AcceptRole);
    buttonBox->addButton(tr("取消", "Don't send a friend request"), QDialogButtonBox::RejectRole);

    connect(buttonBox, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto* layout = new QVBoxLayout(this);

    layout->addWidget(friendsLabel);
    layout->addSpacing(12);
    layout->addWidget(userIdLabel);
    layout->addWidget(userIdEdit);
    layout->addWidget(messageLabel);
    layout->addWidget(messageEdit);
    layout->addWidget(buttonBox);

    resize(300, 200);
}

QString ToxURIDialog::getRequestMessage()
{
    return messageEdit->toPlainText();
}
