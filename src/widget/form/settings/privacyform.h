/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "genericsettings.h"

class Core;
class Settings;
class Style;
class Profile;

namespace Ui {
class PrivacySettings;
}

class PrivacyForm : public GenericForm
{
    Q_OBJECT
public:
    PrivacyForm(Core* core_, Settings& settings, Style& style, Profile& profile);
    ~PrivacyForm() override;
    QString getFormName() final
    {
        return tr("隐私");
    }
    void reloadTheme() override;

signals:
    void clearAllReceipts();

private slots:
    void on_cbKeepHistory_stateChanged();
    void on_cbTypingNotification_stateChanged();
    void on_cbAutoCleanup_stateChanged();
    void on_autoCleanupDaysSpin_valueChanged(int value);
    void on_cbScreenshotProtection_stateChanged();
    void on_nospamLineEdit_editingFinished();
    void on_randomNospamButton_clicked();
    void on_nospamLineEdit_textChanged();
    void on_blockListTextEdit_textChanged();
    void showEvent(QShowEvent* event) final;

private:
    void retranslateUi();

private:
    Ui::PrivacySettings* bodyUI;
    Core* core;
    Settings& settings;
    Profile& profile;
    Style& style;
};
