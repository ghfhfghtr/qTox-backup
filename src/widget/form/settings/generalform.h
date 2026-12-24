/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "genericsettings.h"

#include <QTime>

namespace Ui {
class GeneralSettings;
}

class SettingsWidget;
class Settings;
class Style;

class GeneralForm final : public GenericForm
{
    Q_OBJECT
public:
    GeneralForm(Settings& settings, Style& style, SettingsWidget* settingsWidget);
    ~GeneralForm() override;
    QString getFormName() final
    {
        return tr("通用");
    }
    void reloadTheme() override;

signals:
    void updateIcons();

private slots:
    void on_cbAutorun_stateChanged();
    void on_cbSpellChecking_stateChanged();
    void on_autoAwaySpinBox_editingFinished();
    void on_quitOnClose_stateChanged();
    void on_lightTrayIcon_stateChanged();
    void on_checkUpdates_stateChanged();
    void on_autoacceptFiles_stateChanged();
    void on_maxAutoAcceptSizeMB_editingFinished();
    void on_autoSaveFilesDir_clicked();
    void on_imageCompressionBox_currentIndexChanged(int index);

    void on_themeColorCBox_currentIndexChanged(int index);
    void on_timestamp_editTextChanged(const QString& format);
    void on_dateFormats_editTextChanged(const QString& format);
    void on_autoThemeEnabled_toggled(bool checked);
    void on_autoThemeFollowSystem_toggled(bool checked);
    void on_autoThemeDarkStart_timeChanged(QTime time);
    void on_autoThemeDarkEnd_timeChanged(QTime time);

private:
    void retranslateUi();
    void updateAutoThemeControls();

private:
    const std::unique_ptr<Ui::GeneralSettings> bodyUI;
    Settings& settings;
    Style& style;
    SettingsWidget* settingsWidget;
};
