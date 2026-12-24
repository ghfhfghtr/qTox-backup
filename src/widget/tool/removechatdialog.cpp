/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "removechatdialog.h"

#include "ui_removechatdialog.h"

#include "src/model/chat.h"

#include <QPushButton>

#include <memory>

RemoveChatDialog::RemoveChatDialog(QWidget* parent, const Chat& contact)
    : QDialog(parent)
    , ui(std::make_unique<Ui::RemoveChatDialog>())
{
    setWindowFlags(windowFlags() & ~Qt::WindowContextHelpButtonHint);
    setAttribute(Qt::WA_QuitOnClose, false);
    ui->setupUi(this);
    const QString name = contact.getDisplayedName().toHtmlEscaped();
    const QString text = tr("确定要将 %1 从联系人列表中移除吗？")
                             .arg(QString("<b>%1</b>").arg(name));

    ui->label->setText(text);
    auto* removeButton = ui->buttonBox->button(QDialogButtonBox::Ok);
    auto* cancelButton = ui->buttonBox->button(QDialogButtonBox::Cancel);
    removeButton->setText(tr("移除"));
    cancelButton->setDefault(true);
    adjustSize();
    connect(ui->buttonBox, &QDialogButtonBox::accepted, this, &RemoveChatDialog::onAccepted);
    connect(ui->buttonBox, &QDialogButtonBox::rejected, this, &RemoveChatDialog::close);
    setFocus();
}

RemoveChatDialog::~RemoveChatDialog() = default;

bool RemoveChatDialog::removeHistory() const
{
    return ui->removeHistory->isChecked();
}


void RemoveChatDialog::onAccepted()
{
    _accepted = true;
    close();
}
