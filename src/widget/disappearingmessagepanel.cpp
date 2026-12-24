/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */
#include "disappearingmessagepanel.h"

#include "src/persistence/settings.h"
#include "src/widget/form/settings/toggleswitch.h"
#include "src/widget/style.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QRadioButton>
#include <QVBoxLayout>

namespace {
const int TIMER_5MIN = 5;
const int TIMER_1HOUR = 60;
const int TIMER_12HOURS = 720;
const int TIMER_1DAY = 1440;
const int TIMER_1WEEK = 10080;
const int TIMER_2WEEKS = 20160;

int scaleFont(int base, float ratio)
{
    return qMax(10, static_cast<int>(base * ratio));
}
} // namespace

DisappearingMessagePanel::DisappearingMessagePanel(Settings& settings, Style& style, QWidget* parent)
    : QWidget(parent)
    , m_settings(settings)
    , m_style(style)
{
    setupUi();
    connect(&m_style, &Style::themeReload, this, &DisappearingMessagePanel::reloadTheme);
}

void DisappearingMessagePanel::setFriendId(std::uint32_t friendId)
{
    m_friendId = friendId;
    loadSettings();
}

void DisappearingMessagePanel::reloadTheme()
{
    const QFont baseFont = Style::getFont(Style::Font::Medium);
    const int baseSize = qRound(baseFont.pixelSize() / Style::uiScaleFactor());

    const QColor cardColor = m_style.getColor(Style::ColorPalette::CardBackground);
    const QColor surfaceColor = cardColor.isValid() ? cardColor : m_style.getColor(Style::ColorPalette::GroundBase);
    const QColor textColor = m_style.getColor(Style::ColorPalette::MainText);
    const QColor inkColor = Style::readableTextColor(surfaceColor, textColor);
    const QColor accentColor = m_style.controlAccent(Style::ColorPalette::TransferGood);
    const QColor borderColor = Style::themedBorder(surfaceColor);
    const QColor disabledBg = Style::themedInputBackground(surfaceColor);
    const QColor enabledBtnText = Style::readableTextColor(accentColor, textColor);
    const QColor disabledBtnText = Style::contrastRatio(disabledBg, inkColor) >= 4.5
        ? inkColor
        : Style::readableTextColor(disabledBg, textColor);

    // 单聊、群聊共用此面板，开关、计时器标签和选框统一基于卡片实际底色计算对比度。
    for (auto* toggle : {m_masterToggle, m_afterReadToggle, m_afterSendToggle}) {
        toggle->setThemeColors(surfaceColor, inkColor, accentColor);
    }

    if (m_separator != nullptr) {
        m_separator->setStyleSheet(QStringLiteral("color: %1; max-height: 1px;").arg(borderColor.name()));
    }
    if (m_timerLabel != nullptr) {
        m_timerLabel->setStyleSheet(QStringLiteral(
            "font-size: %1px; font-weight: bold; color: %2; padding-top: 4px;"
        ).arg(scaleFont(baseSize, 1.1f)).arg(inkColor.name()));
    }

    const QString radioStyle = Style::timerRadioStyle(scaleFont(baseSize, 1.0f),
        surfaceColor, textColor, accentColor);
    for (auto* radio : {m_timerNone, m_timer5min, m_timer1hour, m_timer12hours,
                        m_timer1day, m_timer1week, m_timer2weeks}) {
        radio->setStyleSheet(radioStyle);
    }

    m_saveBtn->setStyleSheet(QStringLiteral(
        "QPushButton {"
        "  background-color: %1; color: %2;"
        "  border-radius: 6px; padding: 4px 16px;"
        "  font-size: %3px; font-weight: bold;"
        "}"
        "QPushButton:hover { background-color: %4; }"
        "QPushButton:disabled { background-color: %5; color: %6; border: 1px solid %7; }"
    ).arg(accentColor.name(), enabledBtnText.name())
     .arg(scaleFont(baseSize, 1.0f))
     .arg(accentColor.lighter(112).name(), disabledBg.name(), disabledBtnText.name(), borderColor.name()));
    Style::scaleUiTree(this);
}

void DisappearingMessagePanel::setupUi()
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);

    m_masterToggle = new ToggleSwitch(tr("启用阅后即焚消息"), this);
    layout->addWidget(m_masterToggle);

    m_afterReadToggle = new ToggleSwitch(
        tr("单次查看（打开会话时燃烧，查看一次后消失）"), this);
    layout->addWidget(m_afterReadToggle);

    m_afterSendToggle = new ToggleSwitch(tr("发送后即焚（消息发送后将燃烧）"), this);
    layout->addWidget(m_afterSendToggle);

    m_separator = new QFrame(this);
    m_separator->setFrameShape(QFrame::HLine);
    layout->addWidget(m_separator);

    m_timerLabel = new QLabel(tr("计时器"), this);
    layout->addWidget(m_timerLabel);

    m_timerNone = new QRadioButton(tr("禁用"), this);
    m_timer5min = new QRadioButton(tr("5 分钟"), this);
    m_timer1hour = new QRadioButton(tr("1 小时"), this);
    m_timer12hours = new QRadioButton(tr("12 小时"), this);
    m_timer1day = new QRadioButton(tr("1 天"), this);
    m_timer1week = new QRadioButton(tr("1 周"), this);
    m_timer2weeks = new QRadioButton(tr("2 周"), this);

    auto* timerRow = new QHBoxLayout;
    timerRow->setSpacing(16);
    auto* timerLeft = new QVBoxLayout;
    timerLeft->setSpacing(6);
    timerLeft->addWidget(m_timerNone);
    timerLeft->addWidget(m_timer5min);
    timerLeft->addWidget(m_timer1hour);
    timerLeft->addWidget(m_timer12hours);
    timerRow->addLayout(timerLeft);
    auto* timerRight = new QVBoxLayout;
    timerRight->setSpacing(6);
    timerRight->addWidget(m_timer1day);
    timerRight->addWidget(m_timer1week);
    timerRight->addWidget(m_timer2weeks);
    timerRight->addStretch();
    timerRow->addLayout(timerRight);
    layout->addLayout(timerRow);

    m_saveBtn = new QPushButton(tr("确定"), this);
    m_saveBtn->setCursor(Qt::PointingHandCursor);
    connect(m_saveBtn, &QPushButton::clicked, this, [this]() { saveSettings(); });
    layout->addWidget(m_saveBtn, 0, Qt::AlignRight);

    connect(m_masterToggle, &QCheckBox::toggled, this, [this](bool) { updateEnabledStates(); });
    reloadTheme();
}

void DisappearingMessagePanel::updateEnabledStates()
{
    const bool enabled = m_masterToggle->isChecked();
    m_afterReadToggle->setEnabled(enabled);
    m_afterSendToggle->setEnabled(enabled);
    m_timerNone->setEnabled(enabled);
    m_timer5min->setEnabled(enabled);
    m_timer1hour->setEnabled(enabled);
    m_timer12hours->setEnabled(enabled);
    m_timer1day->setEnabled(enabled);
    m_timer1week->setEnabled(enabled);
    m_timer2weeks->setEnabled(enabled);
    m_saveBtn->setEnabled(enabled);
}

void DisappearingMessagePanel::loadSettings()
{
    if (m_friendId == 0) {
        return;
    }
    Settings::DisappearingMsgSettings s = m_settings.getDisappearingMsgSettings(m_friendId);
    m_masterToggle->setChecked(s.enabled);
    m_afterReadToggle->setChecked(s.afterRead);
    m_afterSendToggle->setChecked(s.afterSend);

    m_timerNone->setChecked(s.timerMinutes == 0 || s.timerMinutes < 0);
    m_timer5min->setChecked(s.timerMinutes == TIMER_5MIN);
    m_timer1hour->setChecked(s.timerMinutes == TIMER_1HOUR);
    m_timer12hours->setChecked(s.timerMinutes == TIMER_12HOURS);
    m_timer1day->setChecked(s.timerMinutes == TIMER_1DAY);
    m_timer1week->setChecked(s.timerMinutes == TIMER_1WEEK);
    m_timer2weeks->setChecked(s.timerMinutes == TIMER_2WEEKS);

    updateEnabledStates();
}

void DisappearingMessagePanel::saveSettings()
{
    if (m_friendId == 0) {
        return;
    }
    int timer = 0;
    if (m_timer5min->isChecked()) {
        timer = TIMER_5MIN;
    } else if (m_timer1hour->isChecked()) {
        timer = TIMER_1HOUR;
    } else if (m_timer12hours->isChecked()) {
        timer = TIMER_12HOURS;
    } else if (m_timer1day->isChecked()) {
        timer = TIMER_1DAY;
    } else if (m_timer1week->isChecked()) {
        timer = TIMER_1WEEK;
    } else if (m_timer2weeks->isChecked()) {
        timer = TIMER_2WEEKS;
    }

    Settings::DisappearingMsgSettings s;
    s.enabled = m_masterToggle->isChecked();
    s.afterRead = m_afterReadToggle->isChecked();
    s.afterSend = m_afterSendToggle->isChecked();
    s.timerMinutes = timer;

    m_settings.setDisappearingMsgSettings(m_friendId, s);
}
