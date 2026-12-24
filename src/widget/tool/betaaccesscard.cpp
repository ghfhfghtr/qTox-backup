/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "betaaccesscard.h"
#include "src/net/updatecheck.h"
#include "src/net/betachannel.h"
#include "src/widget/style.h"
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QVBoxLayout>

BetaAccessCard::BetaAccessCard(UpdateCheck& updates_, Style& style_, QWidget* parent)
    : QGroupBox(tr("内测通道"), parent), updates(updates_), style(style_)
{
    setObjectName(QStringLiteral("betaAccessGroup"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(8);
    status = new QLabel(this);
    status->setWordWrap(true);
    status->setTextFormat(Qt::PlainText);
    layout->addWidget(status);
    entry = new QWidget(this);
    auto* row = new QHBoxLayout(entry);
    row->setContentsMargins(0, 0, 0, 0);
    code = new QLineEdit(entry);
    code->setObjectName(QStringLiteral("betaCodeInput"));
    code->setPlaceholderText(tr("请输入8位数字内测码"));
    code->setMaxLength(8);
    code->setInputMethodHints(Qt::ImhDigitsOnly);
    code->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("[0-9]{0,8}")), code));
    confirm = new QPushButton(tr("确定"), entry);
    row->addWidget(code, 1);
    row->addWidget(confirm);
    layout->addWidget(entry);
    leave = new QPushButton(tr("退出内测"), this);
    layout->addWidget(leave);
    connect(confirm, &QPushButton::clicked, this, [this] {
        status->setText(tr("正在验证内测资格…"));
        confirm->setEnabled(false);
        updates.joinBeta(code->text());
    });
    connect(code, &QLineEdit::returnPressed, confirm, &QPushButton::click);
    connect(leave, &QPushButton::clicked, this, [this] { updates.leaveBeta(); });
    connect(&updates.betaChannel(), &BetaChannel::stateChanged, this, [this] { code->clear(); refresh(); });
    connect(&updates.betaChannel(), &BetaChannel::busyChanged, this, &BetaAccessCard::refresh);
    connect(&updates.betaChannel(), &BetaChannel::error, this, [this](const QString& text) {
        refresh(); status->setText(text);
    });
    style.connectThemeReload(this, [this] { refresh(); });
    refresh();
}

void BetaAccessCard::refresh()
{
    const auto& beta = updates.betaChannel();
    status->setText(beta.enabled() ? tr("已加入内测：%1").arg(beta.campaignName())
                                  : tr("当前使用稳定通道"));
    entry->setVisible(!beta.enabled());
    leave->setVisible(beta.enabled());
    confirm->setEnabled(!beta.busy());
    leave->setEnabled(!beta.busy());
    style.applyCapsuleButton(confirm, true);
    style.applyCapsuleButton(leave, true, false);
    Style::scaleUiTree(this);
    Style::ensureReadableControls(this);
}
