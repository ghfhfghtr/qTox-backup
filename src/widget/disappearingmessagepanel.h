/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */
#pragma once

#include <QWidget>

#include <cstdint>

class ToggleSwitch;
class QFrame;
class QLabel;
class QPushButton;
class QRadioButton;
class Settings;
class Style;

// 阅后即焚设置面板：内嵌在好友/群组详情页中，取代原来的弹窗设置。
class DisappearingMessagePanel : public QWidget
{
    Q_OBJECT
public:
    DisappearingMessagePanel(Settings& settings, Style& style, QWidget* parent = nullptr);

    void setFriendId(std::uint32_t friendId);

private slots:
    void reloadTheme();

private:
    void setupUi();
    void loadSettings();
    void saveSettings();
    void updateEnabledStates();

    std::uint32_t m_friendId = 0;
    Settings& m_settings;
    Style& m_style;

    ToggleSwitch* m_masterToggle = nullptr;
    ToggleSwitch* m_afterReadToggle = nullptr;
    ToggleSwitch* m_afterSendToggle = nullptr;
    QFrame* m_separator = nullptr;
    QLabel* m_timerLabel = nullptr;
    QRadioButton* m_timerNone = nullptr;
    QRadioButton* m_timer5min = nullptr;
    QRadioButton* m_timer1hour = nullptr;
    QRadioButton* m_timer12hours = nullptr;
    QRadioButton* m_timer1day = nullptr;
    QRadioButton* m_timer1week = nullptr;
    QRadioButton* m_timer2weeks = nullptr;
    QPushButton* m_saveBtn = nullptr;
};
