/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "generalform.h"

#include "ui_generalsettings.h"

#include "src/persistence/profile.h"
#include "src/persistence/settings.h"
#include "src/widget/form/settings/textcompose.h"
#include "src/widget/form/settingswidget.h"
#include "src/widget/popup.h"
#include "src/widget/style.h"
#include "src/widget/tool/recursivesignalblocker.h"
#include "src/widget/translator.h"
#include "src/widget/widget.h"

#include <QDate>
#include <QApplication>
#include <QEventLoop>
#include <QFileDialog>
#include <QAbstractItemView>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QStyleFactory>

#include <cmath>

/**
 * @class GeneralForm
 *
 * This form contains all settings that are not suited to other forms
 */
GeneralForm::GeneralForm(Settings& settings_, Style& style_, SettingsWidget* settingsWidget_)
    : GenericForm(QPixmap(":/img/settings/general.png"), style_)
    , bodyUI{new Ui::GeneralSettings}
    , settings{settings_}
    , style{style_}
    , settingsWidget{settingsWidget_}
{
    bodyUI->setupUi(this);

    // block all child signals during initialization
    const RecursiveSignalBlocker signalBlocker(this);

#ifndef SPELL_CHECKING
    bodyUI->cbSpellChecking->setVisible(false);
#endif

    bodyUI->cbAutorun->setChecked(settings.getAutorun());

    bodyUI->cbSpellChecking->setChecked(settings.getSpellCheckingEnabled());
    bodyUI->quitOnClose->setChecked(!settings.getMinimizeToTray());
    bodyUI->lightTrayIcon->setChecked(settings.getLightTrayIcon());
    bodyUI->checkUpdates->setChecked(settings.getCheckUpdates());


    bodyUI->autoAwaySpinBox->setValue(settings.getAutoAwayTime());
    bodyUI->autoSaveFilesDir->setCursor(Qt::PointingHandCursor);
    bodyUI->autoSaveFilesDir->setFixedHeight(32);
    bodyUI->autoSaveFilesDir->setText(settings.getFileReceiveDirectory());
    bodyUI->maxAutoAcceptSizeMB->setValue(static_cast<double>(settings.getMaxAutoAcceptSize())
                                          / 1024 / 1024);
    bodyUI->autoacceptFiles->setChecked(settings.getAutoSaveEnabled());

    bodyUI->autoAcceptImagesBox->setChecked(settings.getAutoAcceptImages());
    connect(bodyUI->autoAcceptImagesBox, &ToggleSwitch::toggled, this,
            [this](bool checked) { settings.setAutoAcceptImages(checked); });

    bodyUI->imageCompressionBox->setCurrentIndex(static_cast<int>(settings.getImageCompressionLevel()));

    // 主题颜色
    const auto themeNames = Style::getThemeColorNames();
    for (int id = 0; id < themeNames.size(); ++id) {
        if (Style::isThemeColorAvailable(id)) bodyUI->themeColorCBox->addItem(themeNames[id], id);
    }
    bodyUI->themeColorCBox->setCurrentIndex(bodyUI->themeColorCBox->findData(settings.getThemeColor()));

    // 时间戳 / 日期格式
    const QLocale ql;
    QStringList timeFormats;
    timeFormats << ql.timeFormat(QLocale::ShortFormat) << ql.timeFormat(QLocale::LongFormat)
                << "hh:mm AP"
                << "hh:mm:ss AP"
                << "hh:mm:ss";
    timeFormats.removeDuplicates();
    bodyUI->timestamp->addItems(timeFormats);

    const QRegularExpression re(QString("^[^\\n]{0,%0}$").arg(128));
    auto* validator = new QRegularExpressionValidator(re, this);
    QString timeFormat = settings.getTimestampFormat();

    if (!re.match(timeFormat).hasMatch())
        timeFormat = timeFormats[0];

    bodyUI->timestamp->setCurrentText(timeFormat);
    bodyUI->timestamp->setValidator(validator);
    on_timestamp_editTextChanged(timeFormat);

    QStringList dateFormats;
    dateFormats << QStringLiteral("yyyy-MM-dd")
                << ql.dateFormat(QLocale::LongFormat) << ql.dateFormat(QLocale::ShortFormat)
                << ql.dateFormat(QLocale::NarrowFormat) << "dd-MM-yyyy"
                << "d-MM-yyyy"
                << "dddd dd-MM-yyyy"
                << "dddd d-MM";

    dateFormats.removeDuplicates();
    bodyUI->dateFormats->addItems(dateFormats);

    QString dateFormat = settings.getDateFormat();
    if (!re.match(dateFormat).hasMatch())
        dateFormat = dateFormats[0];

    bodyUI->dateFormats->setCurrentText(dateFormat);
    bodyUI->dateFormats->setValidator(validator);
    on_dateFormats_editTextChanged(dateFormat);

    // 自动主题
    bodyUI->autoThemeEnabled->setChecked(settings.getAutoThemeEnabled());
    bodyUI->autoThemeFollowSystem->setChecked(settings.getAutoThemeFollowSystem());
    bodyUI->autoThemeDarkStart->setTime(QTime::fromString(settings.getAutoThemeDarkStart(), QStringLiteral("HH:mm")));
    bodyUI->autoThemeDarkEnd->setTime(QTime::fromString(settings.getAutoThemeDarkEnd(), QStringLiteral("HH:mm")));
    updateAutoThemeControls();


#ifndef QTOX_PLATFORM_EXT
    bodyUI->autoAwayLabel->setEnabled(false); // these don't seem to change the appearance of the widgets,
    bodyUI->autoAwaySpinBox->setEnabled(false); // though they are unusable
#endif

    eventsInit();
    Translator::registerHandler([this] { retranslateUi(); }, this);
    reloadTheme();
}

GeneralForm::~GeneralForm()
{
    Translator::unregister(this);
}

void GeneralForm::reloadTheme()
{
    style.applyToggleColors(this);
    applySpinBoxTheming(style);

    const QColor bg = style.getColor(Style::ColorPalette::GroundBase);
    const QColor text = Style::isLightColor(bg) ? QColor(30, 30, 30) : QColor(240, 240, 240);
    const QColor fill = Style::themedInputBackground(bg);
    const QColor border = Style::themedBorder(bg);
    const QColor action = style.getColor(Style::ColorPalette::Action);
    bodyUI->autoSaveFilesDir->setStyleSheet(
        QStringLiteral("QPushButton { background-color: %1; color: %2;"
                       " border: 1px solid %3; border-radius: 6px; padding: 0 12px;"
                       " min-height: 22px; }"
                       "QPushButton:hover { border: 2px solid %4; }")
            .arg(fill.name(), text.name(), border.name(), action.name()));
}


void GeneralForm::on_cbAutorun_stateChanged()
{
    settings.setAutorun(bodyUI->cbAutorun->isChecked());
}

void GeneralForm::on_cbSpellChecking_stateChanged()
{
    settings.setSpellCheckingEnabled(bodyUI->cbSpellChecking->isChecked());
}









void GeneralForm::on_quitOnClose_stateChanged()
{
    settings.setMinimizeToTray(!bodyUI->quitOnClose->isChecked());
    settings.saveGlobal();
}

void GeneralForm::on_lightTrayIcon_stateChanged()
{
    settings.setLightTrayIcon(bodyUI->lightTrayIcon->isChecked());
    settings.saveGlobal();
}

void GeneralForm::on_checkUpdates_stateChanged()
{
    settings.setCheckUpdates(bodyUI->checkUpdates->isChecked());
    settings.saveGlobal();
}

void GeneralForm::on_autoAwaySpinBox_editingFinished()
{
    const int minutes = bodyUI->autoAwaySpinBox->value();
    settings.setAutoAwayTime(minutes);
}

void GeneralForm::on_autoacceptFiles_stateChanged()
{
    settings.setAutoSaveEnabled(bodyUI->autoacceptFiles->isChecked());
}

void GeneralForm::on_autoSaveFilesDir_clicked()
{
    const QString directory = Popup::getAutoAcceptDir(this, settings.getFileReceiveDirectory());
    if (directory.isEmpty()) {
        return;
    }

    settings.setGlobalAutoAcceptDir(directory);
    settings.setAutoSaveEnabled(true);
    bodyUI->autoacceptFiles->setChecked(true);
    bodyUI->autoSaveFilesDir->setText(directory);
}

void GeneralForm::on_maxAutoAcceptSizeMB_editingFinished()
{
    auto newMaxSizeMB = bodyUI->maxAutoAcceptSizeMB->value();
    auto newMaxSizeB = std::lround(newMaxSizeMB * 1024 * 1024);

    settings.setMaxAutoAcceptSize(newMaxSizeB);
}






void GeneralForm::on_imageCompressionBox_currentIndexChanged(int index)
{
    settings.setImageCompressionLevel(static_cast<Settings::ImageCompressionLevel>(index));
}

void GeneralForm::on_themeColorCBox_currentIndexChanged(int index)
{
    const int id = bodyUI->themeColorCBox->itemData(index).toInt();
    settings.setThemeColor(id);
    style.setThemeColor(settings.getThemeColor(), id);
    // 【性能优化】调色板已同步更新，先把事件队列里排队的重绘做掉（排除用户输入，防重入），
    // 用户能立刻看到配色变了，再去做耗时的全量样式重建
    QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    style.applyTheme();
}

void GeneralForm::on_timestamp_editTextChanged(const QString& format)
{
    const QString timeExample = QTime::currentTime().toString(format);
    bodyUI->timeExample->setText(timeExample);

    settings.setTimestampFormat(format);
    const QString locale = settings.getTranslationInUse();
    Translator::translate(locale);
}

void GeneralForm::on_dateFormats_editTextChanged(const QString& format)
{
    const QString dateExample = QDate::currentDate().toString(format);
    bodyUI->dateExample->setText(dateExample);

    settings.setDateFormat(format);
    const QString locale = settings.getTranslationInUse();
    Translator::translate(locale);
}

void GeneralForm::on_autoThemeEnabled_toggled(bool checked)
{
    settings.setAutoThemeEnabled(checked);
    updateAutoThemeControls();
}

void GeneralForm::on_autoThemeFollowSystem_toggled(bool checked)
{
    settings.setAutoThemeFollowSystem(checked);
    updateAutoThemeControls();
}

void GeneralForm::on_autoThemeDarkStart_timeChanged(QTime time)
{
    settings.setAutoThemeDarkStart(time.toString(QStringLiteral("HH:mm")));
}

void GeneralForm::on_autoThemeDarkEnd_timeChanged(QTime time)
{
    settings.setAutoThemeDarkEnd(time.toString(QStringLiteral("HH:mm")));
}

void GeneralForm::updateAutoThemeControls()
{
    const bool enabled = bodyUI->autoThemeEnabled->isChecked();
    bodyUI->autoThemeFollowSystem->setEnabled(enabled);
    const bool timeMode = enabled && !bodyUI->autoThemeFollowSystem->isChecked();
    bodyUI->autoThemeDarkStart->setEnabled(timeMode);
    bodyUI->autoThemeDarkEnd->setEnabled(timeMode);
    bodyUI->autoThemeDarkStartLabel->setEnabled(timeMode);
    bodyUI->autoThemeDarkEndLabel->setEnabled(timeMode);
}

/**
 * @brief Retranslate all elements in the form.
 */
void GeneralForm::retranslateUi()
{
    bodyUI->retranslateUi(this);

    // 主题颜色：切换语言后刷新
    QStringList colorThemes(Style::getThemeColorNames());
    for (int i = 0; i < bodyUI->themeColorCBox->count(); ++i) {
        bodyUI->themeColorCBox->setItemText(i, colorThemes.value(bodyUI->themeColorCBox->itemData(i).toInt()));
    }
}
