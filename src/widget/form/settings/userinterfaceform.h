/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "genericsettings.h"

#include "src/widget/form/settingswidget.h"

#include <QTime>
#include <QTimer>
#include <memory>

namespace Ui {
class UserInterfaceSettings;
}
class Settings;
class SmileyPack;
class Style;
class QPushButton;
class QComboBox;
class ChatBackgroundSelector;

class UserInterfaceForm : public GenericForm
{
    Q_OBJECT
public:
    UserInterfaceForm(SmileyPack& smileyPack, Settings& settings, Style& style,
                      SettingsWidget* myParent);
    ~UserInterfaceForm() override;
    QString getFormName() final
    {
        return tr("用户界面");
    }
    void reloadTheme() override;

private slots:
    void on_smileyPackBrowser_currentIndexChanged(int index);
    void on_emoticonSize_editingFinished();
    void on_textStyleComboBox_currentTextChanged();
    void on_chatDisplayStyleBox_currentIndexChanged(int index);
    void on_useBubbleMessagesBox_toggled(bool checked);
    void on_useEmoticons_stateChanged();
    void on_notify_stateChanged();
    void on_incomingCallSound_stateChanged();
    void on_showWindow_stateChanged();
    void on_cbCompactLayout_stateChanged();
    void on_cbSeparateWindow_stateChanged();
    void on_cbDontGroupWindows_stateChanged();
    void on_cbConferencePosition_stateChanged();
    void on_cbShowIdenticons_stateChanged();
    // 【自定义】全局界面大小档位
    void on_uiScaleSlider_valueChanged(int value);
    void on_cbHidePostNullSuffix_stateChanged();
    void on_chatLogMaxTxt_valueChanged(int value);
    void on_chatLogChunkTxt_valueChanged(int value);

    // 【自定义】气泡背景色
    void on_bubbleIncomingColorBtn_clicked();
    void on_bubbleOutgoingColorBtn_clicked();
    void on_bubbleIncomingTextColorBtn_clicked();
    void on_bubbleOutgoingTextColorBtn_clicked();
    void on_bubbleResetBtn_clicked();

private:
    void retranslateUi();
    void reloadSmileys();
    void setupBubbleColorControls();
    void setupGlobalChatBackgroundControls();
    void refreshGlobalChatBackgroundSelection();
    void updateBubbleColorButtons();
    void applyUiScaleSliderColor();
    void scheduleScaleApply(int value);
    void updateUiScaleTooltip();
    /// 统一基础字体下拉菜单的行高，消除因各字体行高差异造成的上下留白与尺寸跳变

private:
    QList<QLabel*> smileLabels;
    QList<std::shared_ptr<QIcon>> emoticonsIcons;
    SettingsWidget* parent;
    Ui::UserInterfaceSettings* bodyUI;
    const int MAX_FORMAT_LENGTH = 128;
    SmileyPack& smileyPack;
    Settings& settings;
    Style& style;
    // 【自定义】气泡背景色
    QPushButton* bubbleIncomingColorBtn = nullptr;
    QPushButton* bubbleOutgoingColorBtn = nullptr;
    QPushButton* bubbleResetBtn = nullptr;
    QLabel* bubbleIncomingColorLabel = nullptr;
    QLabel* bubbleOutgoingColorLabel = nullptr;
    // 【自定义】气泡文字颜色
    QPushButton* bubbleIncomingTextColorBtn = nullptr;
    QPushButton* bubbleOutgoingTextColorBtn = nullptr;
    QLabel* bubbleIncomingTextColorLabel = nullptr;
    QLabel* bubbleOutgoingTextColorLabel = nullptr;
    QComboBox* globalChatBackgroundScope = nullptr;
    ChatBackgroundSelector* globalChatBackgroundSelector = nullptr;
    QTimer* m_scaleApplyTimer = nullptr;
    int m_pendingScaleValue = -2;
};
