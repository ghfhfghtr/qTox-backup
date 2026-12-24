/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2015-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "src/model/ichatlog.h"
#include "searchtypes.h"

#include <QLineEdit>
#include <QList>
#include <QWidget>

class QPushButton;
class QLabel;
class QListWidget;
class QListWidgetItem;
class LineEdit;
class SearchSettingsForm;
class Settings;
class Style;

struct SearchEntry
{
    ChatLogIdx idx;    // 消息在聊天记录中的索引
    QString text;      // 消息正文
};

class SearchForm final : public QWidget
{
    Q_OBJECT
public:
    enum class ToolButtonState
    {
        Disabled = 0, // Grey
        Common = 1,   // Green
        Active = 2,   // Red
    };

    SearchForm(Settings& settings, Style& style, QWidget* parent = nullptr);
    void removeSearchPhrase();
    QString getSearchPhrase() const;
    ParameterSearch getParameterSearch();
    void setFocusEditor();
    void insertEditor(const QString& text);

protected:
    void showEvent(QShowEvent* event) final;

private:
    // TODO: Merge with 'createButton' from chatformheader.cpp
    QPushButton* createButton(const QString& name, const QString& state);
    ParameterSearch getAndCheckParameterSearch();
    void setStateName(QPushButton* btn, ToolButtonState state);
    void useBeginState();

    QPushButton* settingsButton;
    QPushButton* upButton;
    QPushButton* downButton;
    QPushButton* hideButton;
    QPushButton* startButton;
    LineEdit* searchLine;
    SearchSettingsForm* searchSettingsForm;
    QLabel* messageLabel;
    QLabel* resultCountLabel;
    QListWidget* resultsList;
    QList<SearchEntry> currentEntries;

    QString searchPhrase;
    ParameterSearch parameter;

    bool isActiveSettings{false};
    bool isChangedPhrase{false};
    bool isSearchInBegin{true};
    bool isPrevSearch{false};
    Settings& settings;
    Style& style;

private slots:
    void changedSearchPhrase(const QString& text);
    void clickedUp();
    void clickedDown();
    void clickedHide();
    void clickedStart();
    void clickedSearch();
    void changedState(bool isUpdate);
    void onResultClicked(QListWidgetItem* item);

public slots:
    void showMessageNotFound(SearchDirection direction);
    void reloadTheme();
    void showSearchResults(const QList<SearchEntry>& entries);

signals:
    void searchInBegin(const QString& phrase, const ParameterSearch& parameter);
    void searchUp(const QString& phrase, const ParameterSearch& parameter);
    void searchDown(const QString& phrase, const ParameterSearch& parameter);
    void visibleChanged();
    void searchToIdx(ChatLogIdx idx);
};

class LineEdit : public QLineEdit
{
    Q_OBJECT

public:
    explicit LineEdit(QWidget* parent = nullptr);

protected:
    void keyPressEvent(QKeyEvent* event) final;

signals:
    void clickEnter();
    void clickShiftEnter();
    void clickEsc();
};
