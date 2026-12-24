/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2015-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "searchform.h"
#include "src/widget/tool/chatcontrolappearance.h"

#include "form/searchsettingsform.h"
#include "src/widget/style.h"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

#include <array>

namespace {
constexpr int MAX_RESULT_ROWS = 200;
}

static std::array<QString, 3> STATE_NAME = {
    QString{},
    QStringLiteral("green"),
    QStringLiteral("red"),
};

SearchForm::SearchForm(Settings& settings_, Style& style_, QWidget* parent)
    : QWidget(parent)
    , settings{settings_}
    , style{style_}
{
    setObjectName(QStringLiteral("chatSearchPanel"));
    setAttribute(Qt::WA_StyledBackground, true);
    auto* layout = new QVBoxLayout();
    auto* layoutNavigation = new QHBoxLayout();
    auto* layoutMessage = new QHBoxLayout();
    auto* lSpacer = new QSpacerItem(20, 20, QSizePolicy::Expanding, QSizePolicy::Ignored);
    auto* rSpacer = new QSpacerItem(20, 20, QSizePolicy::Expanding, QSizePolicy::Ignored);
    searchLine = new LineEdit();
    searchSettingsForm = new SearchSettingsForm(settings, style);
    messageLabel = new QLabel();
    resultCountLabel = new QLabel();
    resultCountLabel->setProperty("state", QStringLiteral("red"));
    resultCountLabel->setStyleSheet(style.getStylesheet(QStringLiteral("chatForm/labels.qss"), settings));
    resultCountLabel->setVisible(false);

    resultsList = new QListWidget();
    resultsList->setObjectName(QStringLiteral("searchResultsList"));
    resultsList->setMaximumHeight(160);
    resultsList->setVisible(false);
    connect(resultsList, &QListWidget::itemClicked, this, &SearchForm::onResultClicked);

    searchSettingsForm->setVisible(false);
    messageLabel->setProperty("state", QStringLiteral("red"));
    messageLabel->setStyleSheet(style.getStylesheet(QStringLiteral("chatForm/labels.qss"), settings));
    messageLabel->setText(tr("未找到该文本。"));
    messageLabel->setVisible(false);

    settingsButton = createButton("searchSettingsButton", "green");
    upButton = createButton("searchUpButton", "green");
    downButton = createButton("searchDownButton", "green");
    hideButton = createButton("searchHideButton", "red");
    startButton = createButton("startButton", "green");
    startButton->setText(tr("开始"));

    layoutNavigation->setContentsMargins(0, 0, 0, 0);
    layoutNavigation->addWidget(settingsButton);
    layoutNavigation->addWidget(searchLine);
    layoutNavigation->addWidget(startButton);
    layoutNavigation->addWidget(upButton);
    layoutNavigation->addWidget(downButton);
    layoutNavigation->addWidget(hideButton);

    layout->addLayout(layoutNavigation);
    layout->addWidget(searchSettingsForm);

    layoutMessage->addSpacerItem(lSpacer);
    layoutMessage->addWidget(messageLabel);
    layoutMessage->addSpacerItem(rSpacer);
    layout->addLayout(layoutMessage);

    auto* layoutResults = new QVBoxLayout();
    layoutResults->setContentsMargins(8, 0, 8, 0);
    layoutResults->addWidget(resultCountLabel);
    layoutResults->addWidget(resultsList);
    layout->addLayout(layoutResults);

    startButton->setHidden(true);

    setLayout(layout);

    connect(searchLine, &LineEdit::textChanged, this, &SearchForm::changedSearchPhrase);
    connect(searchLine, &LineEdit::clickEnter, this, &SearchForm::clickedUp);
    connect(searchLine, &LineEdit::clickShiftEnter, this, &SearchForm::clickedDown);
    connect(searchLine, &LineEdit::clickEsc, this, &SearchForm::clickedHide);

    connect(upButton, &QPushButton::clicked, this, &SearchForm::clickedUp);
    connect(downButton, &QPushButton::clicked, this, &SearchForm::clickedDown);
    connect(hideButton, &QPushButton::clicked, this, &SearchForm::clickedHide);
    connect(startButton, &QPushButton::clicked, this, &SearchForm::clickedStart);
    connect(settingsButton, &QPushButton::clicked, this, &SearchForm::clickedSearch);

    connect(searchSettingsForm, &SearchSettingsForm::updateSettings, this, &SearchForm::changedState);

    connect(&style, &Style::themeReload, this, &SearchForm::reloadTheme);
    reloadTheme();
}

void SearchForm::removeSearchPhrase()
{
    searchLine->setText("");
}

QString SearchForm::getSearchPhrase() const
{
    return searchPhrase;
}

ParameterSearch SearchForm::getParameterSearch()
{
    return parameter;
}

void SearchForm::setFocusEditor()
{
    searchLine->setFocus();
}

void SearchForm::insertEditor(const QString& text)
{
    searchLine->insert(text);
}

void SearchForm::reloadTheme()
{
    // 聊天背景的祖先容器使用透明样式；搜索面板独立绘制实色底，不能透出图片。
    const QColor background = style.controlThemeColors() ? style.controlThemeColors()->input
        : style.getColor(Style::ColorPalette::GroundBase);
    const QColor text = style.getColor(Style::ColorPalette::MainText);
    const QString input = Style::themedInputBackground(background).name();
    setStyleSheet(Style::scaleStyleSheet(QStringLiteral(
        "QWidget#chatSearchPanel { background: %1; color: %2; border: none; }"
        "QLabel, QCheckBox, QRadioButton { color: %2; background: transparent; }"
        "QLineEdit, QComboBox, QListWidget, QListWidget QWidget, QComboBox QAbstractItemView {"
        " background: %3; color: %2; selection-background-color: %5;"
        " selection-color: %6; border: 1px solid %4; border-radius: 6px; }"
    ).arg(background.name(), text.name(), input, Style::themedBorder(background).name(),
          style.getColor(Style::ColorPalette::HighlightActive).name(),
          Style::isLightColor(style.getColor(Style::ColorPalette::HighlightActive))
              ? QStringLiteral("#202020") : QStringLiteral("#ffffff")), Style::uiScaleFactor()));
    const auto buttons = style.getStylesheet(QStringLiteral("chatForm/buttons.qss"), settings);
    for (auto* button : {settingsButton, upButton, downButton, hideButton}) {
        button->setStyleSheet(buttons);
        ChatControlAppearance::applyIcon(button, style, settings, button->objectName() + QStringLiteral(".svg"), 20);
    }
    startButton->setStyleSheet(buttons);

    searchSettingsForm->reloadTheme();
}

void SearchForm::showSearchResults(const QList<SearchEntry>& entries)
{
    currentEntries = entries;
    resultsList->clear();
    if (entries.isEmpty()) {
        resultCountLabel->setVisible(false);
        resultsList->setVisible(false);
        return;
    }

    const int total = static_cast<int>(entries.size());
    resultCountLabel->setVisible(true);
    resultCountLabel->setText(total > MAX_RESULT_ROWS
                                  ? tr("找到 %1 个结果，显示前 %2 个").arg(total).arg(MAX_RESULT_ROWS)
                                  : tr("找到 %1 个结果").arg(total));
    resultsList->setVisible(true);

    const int count = qMin(total, MAX_RESULT_ROWS);
    for (int i = 0; i < count; ++i) {
        const SearchEntry& entry = entries.at(i);
        QString line = entry.text.simplified();
        if (line.length() > 60) {
            line = line.left(60) + QStringLiteral("…");
        }
        auto* item = new QListWidgetItem(line);
        item->setToolTip(entry.text);
        item->setData(Qt::UserRole, i);
        resultsList->addItem(item);
    }
}

void SearchForm::onResultClicked(QListWidgetItem* item)
{
    if (item == nullptr) {
        return;
    }
    const int idx = item->data(Qt::UserRole).toInt();
    if (idx < 0 || idx >= currentEntries.size()) {
        return;
    }
    emit searchToIdx(currentEntries.at(idx).idx);
}

void SearchForm::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    emit visibleChanged();
}

QPushButton* SearchForm::createButton(const QString& name, const QString& state)
{
    auto* btn = new QPushButton();
    btn->setAttribute(Qt::WA_LayoutUsesWidgetRect);
    btn->setObjectName(name);
    btn->setProperty("state", state);
    btn->setStyleSheet(style.getStylesheet(QStringLiteral("chatForm/buttons.qss"), settings));

    return btn;
}

ParameterSearch SearchForm::getAndCheckParameterSearch()
{
    if (isActiveSettings) {
        auto sendParam = searchSettingsForm->getParameterSearch();
        if (!isChangedPhrase && !sendParam.isUpdate) {
            sendParam.period = PeriodSearch::None;
        }

        isChangedPhrase = false;
        parameter = sendParam;

        return sendParam;
    }

    return {};
}

void SearchForm::setStateName(QPushButton* btn, ToolButtonState state)
{
    const auto index = static_cast<unsigned long>(state);
    btn->setProperty("state", STATE_NAME[index]);
    btn->setStyleSheet(style.getStylesheet(QStringLiteral("chatForm/buttons.qss"), settings));
    btn->setEnabled(index != 0);
}

void SearchForm::useBeginState()
{
    setStateName(upButton, ToolButtonState::Common);
    setStateName(downButton, ToolButtonState::Common);
    messageLabel->setVisible(false);
    isPrevSearch = false;
}

void SearchForm::changedSearchPhrase(const QString& text)
{
    useBeginState();

    if (searchPhrase == text) {
        return;
    }

    QString l = text.right(1);
    if (!l.isEmpty() && l != " " && l[0].isSpace()) {
        searchLine->setText(searchPhrase);
        return;
    }

    searchPhrase = text;
    isChangedPhrase = true;
    if (isActiveSettings) {
        if (startButton->isHidden()) {
            changedState(true);
        }
    } else {
        isSearchInBegin = true;
        emit searchInBegin(searchPhrase, getAndCheckParameterSearch());
    }
}

void SearchForm::clickedUp()
{
    if (downButton->isEnabled()) {
        isPrevSearch = false;
    } else {
        isPrevSearch = true;
        setStateName(downButton, ToolButtonState::Common);
        messageLabel->setVisible(false);
    }

    if (startButton->isHidden()) {
        isSearchInBegin = false;
        emit searchUp(searchPhrase, getAndCheckParameterSearch());
    } else {
        clickedStart();
    }
}

void SearchForm::clickedDown()
{
    if (upButton->isEnabled()) {
        isPrevSearch = false;
    } else {
        isPrevSearch = true;
        setStateName(upButton, ToolButtonState::Common);
        messageLabel->setVisible(false);
    }

    if (startButton->isHidden()) {
        isSearchInBegin = false;
        emit searchDown(searchPhrase, getAndCheckParameterSearch());
    } else {
        clickedStart();
    }
}

void SearchForm::clickedHide()
{
    hide();
    emit visibleChanged();
}

void SearchForm::clickedStart()
{
    changedState(false);
    isSearchInBegin = true;
    emit searchInBegin(searchPhrase, getAndCheckParameterSearch());
}

void SearchForm::clickedSearch()
{
    isActiveSettings = !isActiveSettings;
    searchSettingsForm->setVisible(isActiveSettings);
    useBeginState();

    if (isActiveSettings) {
        setStateName(settingsButton, ToolButtonState::Active);
    } else {
        setStateName(settingsButton, ToolButtonState::Common);
        changedState(false);
    }
}

void SearchForm::changedState(bool isUpdate)
{
    if (isUpdate) {
        startButton->setHidden(false);
        upButton->setHidden(true);
        downButton->setHidden(true);
    } else {
        startButton->setHidden(true);
        upButton->setHidden(false);
        downButton->setHidden(false);
    }

    useBeginState();
}

void SearchForm::showMessageNotFound(SearchDirection direction)
{
    if (isSearchInBegin) {
        if (parameter.period == PeriodSearch::AfterDate) {
            setStateName(downButton, ToolButtonState::Disabled);
        } else if (parameter.period == PeriodSearch::BeforeDate) {
            setStateName(upButton, ToolButtonState::Disabled);
        } else {
            setStateName(upButton, ToolButtonState::Disabled);
            setStateName(downButton, ToolButtonState::Disabled);
        }
    } else if (isPrevSearch) {
        setStateName(upButton, ToolButtonState::Disabled);
        setStateName(downButton, ToolButtonState::Disabled);
    } else if (direction == SearchDirection::Up) {
        setStateName(upButton, ToolButtonState::Disabled);
    } else {
        setStateName(downButton, ToolButtonState::Disabled);
    }
    messageLabel->setVisible(true);
}

LineEdit::LineEdit(QWidget* parent)
    : QLineEdit(parent)
{
}

void LineEdit::keyPressEvent(QKeyEvent* event)
{
    const int key = event->key();

    if ((key == Qt::Key_Enter || key == Qt::Key_Return)) {
        if ((event->modifiers() & Qt::ShiftModifier) != 0u) {
            emit clickShiftEnter();
        } else {
            emit clickEnter();
        }
    } else if (key == Qt::Key_Escape) {
        emit clickEsc();
    }

    QLineEdit::keyPressEvent(event);
}
