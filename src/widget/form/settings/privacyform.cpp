/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "privacyform.h"

#include "ui_privacysettings.h"

#include "src/core/core.h"
#include "src/nexus.h"
#include "src/persistence/databackupmanager.h"
#include "src/persistence/history.h"
#include "src/persistence/profile.h"
#include "src/persistence/settings.h"
#include "src/platform/folderopener.h"
#include "src/widget/form/settingswidget.h"
#include "src/widget/style.h"
#include "src/widget/tool/recursivesignalblocker.h"
#include "src/widget/translator.h"
#include "src/widget/widget.h"

#include <QDebug>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QMessageBox>
#include <QPushButton>
#include <QUrl>

#include <chrono>
#include <random>

PrivacyForm::PrivacyForm(Core* core_, Settings& settings_, Style& style, Profile& profile_)
    : GenericForm(QPixmap(":/img/settings/privacy.png"), style)
    , bodyUI(new Ui::PrivacySettings)
    , core{core_}
    , settings{settings_}
    , profile{profile_}
    , style{style}
{
    bodyUI->setupUi(this);

    // block all child signals during initialization
    const RecursiveSignalBlocker signalBlocker(this);

#ifndef Q_OS_WIN
    // 【自定义】截屏保护仅 Windows 支持（系统级 SetWindowDisplayAffinity，
    // 截屏/录屏中窗口自动消失）；Linux 桌面（GNOME 等）没有窗口排除截屏的
    // 系统机制，开关显示出来点了也不生效，非 Windows 平台直接隐藏，不留无效功能
    bodyUI->cbScreenshotProtection->setVisible(false);
#endif

    bodyUI->randomNospamButton->setCursor(Qt::PointingHandCursor);
    bodyUI->randomNospamButton->setFixedHeight(32);

    eventsInit();
    Translator::registerHandler([this] { retranslateUi(); }, this);
    reloadTheme();
}

PrivacyForm::~PrivacyForm()
{
    Translator::unregister(this);
    delete bodyUI;
}

void PrivacyForm::reloadTheme()
{
    applySpinBoxTheming(style);

    const QColor bg = style.getColor(Style::ColorPalette::GroundBase);
    const QColor text = Style::isLightColor(bg) ? QColor(30, 30, 30) : QColor(240, 240, 240);
    const QColor fill = Style::themedInputBackground(bg);
    const QColor border = Style::themedBorder(bg);
    const QColor action = style.getColor(Style::ColorPalette::Action);
    const QString btnStyle =
        QStringLiteral("QPushButton { background-color: %1; color: %2;"
                       " border: 1px solid %3; border-radius: 6px; padding: 0 12px;"
                       " min-height: 22px; }"
                       "QPushButton:hover { border: 2px solid %4; }")
            .arg(fill.name(), text.name(), border.name(), action.name());
    bodyUI->randomNospamButton->setStyleSheet(btnStyle);
}

void PrivacyForm::on_cbKeepHistory_stateChanged()
{
    settings.setEnableLogging(bodyUI->cbKeepHistory->isChecked());
    if (!bodyUI->cbKeepHistory->isChecked()) {
        emit clearAllReceipts();
        QMessageBox::StandardButton dialogDelHistory;
        dialogDelHistory =
            QMessageBox::question(this, tr("确认"),
                                  tr("您确定要永久删除所有聊天记录吗？"),
                                  QMessageBox::Yes | QMessageBox::No);
        if (dialogDelHistory == QMessageBox::Yes) {
            History* const history = profile.getHistory();
            if (history != nullptr) {
                history->eraseHistory();
            }
        }
    }
}

void PrivacyForm::on_cbTypingNotification_stateChanged()
{
    settings.setTypingNotification(bodyUI->cbTypingNotification->isChecked());
}

void PrivacyForm::on_cbAutoCleanup_stateChanged()
{
    settings.setAutoCleanupEnabled(bodyUI->cbAutoCleanup->isChecked());
    bodyUI->autoCleanupDaysSpin->setEnabled(bodyUI->cbAutoCleanup->isChecked());
}

void PrivacyForm::on_autoCleanupDaysSpin_valueChanged(int value)
{
    settings.setAutoCleanupDays(value);
}

void PrivacyForm::on_cbScreenshotProtection_stateChanged()
{
    settings.setScreenshotProtection(bodyUI->cbScreenshotProtection->isChecked());
}

// 【自定义】数据自动备份已迁移到"我的档案 → 档案管理"卡片（见 profileform.cpp）

void PrivacyForm::on_nospamLineEdit_editingFinished()
{
    const QString newNospam = bodyUI->nospamLineEdit->text();

    bool ok;
    const uint32_t nospam = newNospam.toLongLong(&ok, 16);
    if (ok) {
        core->setNospam(nospam);
    }
}

void PrivacyForm::showEvent(QShowEvent* event)
{
    std::ignore = event;
    // only block cbKeepHistory's signals to prevent the delete confirmation dialog from popping up on setChecked
    const bool oldBlock = bodyUI->cbKeepHistory->blockSignals(true);
    const Settings& s = settings;
    bodyUI->nospamLineEdit->setText(core->getSelfId().getNoSpamString());
    bodyUI->cbTypingNotification->setChecked(s.getTypingNotification());
    bodyUI->cbKeepHistory->setChecked(settings.getEnableLogging());
    bodyUI->cbAutoCleanup->setChecked(s.getAutoCleanupEnabled());
    bodyUI->autoCleanupDaysSpin->setValue(s.getAutoCleanupDays());
    bodyUI->autoCleanupDaysSpin->setEnabled(s.getAutoCleanupEnabled());
    bodyUI->cbScreenshotProtection->setChecked(s.getScreenshotProtection());
    bodyUI->blockListTextEdit->setText(s.getBlockList().join('\n'));
    bodyUI->cbKeepHistory->blockSignals(oldBlock);
}

void PrivacyForm::on_randomNospamButton_clicked()
{
    uint32_t newNospam{0};

    static std::mt19937 rng(std::chrono::high_resolution_clock::now().time_since_epoch().count());
    newNospam = rng();

    core->setNospam(newNospam);
    bodyUI->nospamLineEdit->setText(core->getSelfId().getNoSpamString());
}

void PrivacyForm::on_nospamLineEdit_textChanged()
{
    QString str = bodyUI->nospamLineEdit->text();
    const int curs = bodyUI->nospamLineEdit->cursorPosition();
    if (str.length() != 8) {
        str = QString("00000000").replace(0, str.length(), str);
        bodyUI->nospamLineEdit->setText(str);
        bodyUI->nospamLineEdit->setCursorPosition(curs);
    }
}

void PrivacyForm::on_blockListTextEdit_textChanged()
{
    const QStringList strlist = bodyUI->blockListTextEdit->toPlainText().split('\n');
    settings.setBlockList(strlist);
}

void PrivacyForm::retranslateUi()
{
    bodyUI->retranslateUi(this);
}
