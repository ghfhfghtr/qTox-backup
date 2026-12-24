/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "src/core/toxid.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSet>
#include <QTextEdit>
#include <QVBoxLayout>

class QScrollArea;

class ContentLayout;
class Settings;
class Style;
class IMessageBoxManager;
class Core;

class AddFriendForm : public QObject
{
    Q_OBJECT
public:
    enum Mode
    {
        AddFriend = 0,
        FriendRequest = 2
    };

    AddFriendForm(ToxId ownId_, Settings& settings, Style& style,
                  IMessageBoxManager& messageBoxManager, Core& core);
    AddFriendForm(const AddFriendForm&) = delete;
    AddFriendForm& operator=(const AddFriendForm&) = delete;
    ~AddFriendForm() override;

    bool isShown() const;
    void show(ContentLayout* contentLayout);
    void setMode(Mode mode);
#ifdef Q_OS_ANDROID
    void scanFriend();
    void finishMobileRequest();
#endif

    bool addFriendRequest(const QString& friendAddress, const QString& message_);

signals:
    void friendRequested(const ToxId& friendAddress, const QString& message);
    void friendRequestAccepted(const ToxPk& friendAddress);
    void friendRequestsSeen();

public slots:
    void onUsernameSet(const QString& userName);

private slots:
    void onSendTriggered();
    void onIdChanged(const QString& id);
    void onFriendRequestAccepted();
    void onFriendRequestRejected();
    void onCurrentChanged(int index);
    void reloadTheme();

private:
    void addFriend(const QString& idText);
    void retranslateUi();
    void addFriendRequestWidget(const QString& friendAddress_, const QString& message_);
    void removeFriendRequestWidget(QWidget* friendWidget);
    void updateFriendRequestSection();
    static void retranslateAcceptButton(QPushButton* acceptButton);
    static void retranslateRejectButton(QPushButton* rejectButton);
    void deleteFriendRequest(const ToxPk& key);
    void setIdFromClipboard();
    QString getMessage() const;

private:
    QLabel headLabel;
    QLabel toxIdLabel;
    QLabel messageLabel;

    QPushButton sendButton;
    QLineEdit toxId;
    QTextEdit message;
    QVBoxLayout layout;
    QVBoxLayout headLayout;
    QWidget* head;
    QWidget* main;
    QString lastUsername;
    QScrollArea* page;
    QWidget* requestWidget;
    QLabel* requestsTitle;
    QVBoxLayout* requestsLayout;
    QList<QPushButton*> acceptButtons;
    QList<QPushButton*> rejectButtons;

#ifdef Q_OS_ANDROID
    void applyMobileStyle();    // Android：应用触摸友好样式
#endif

    ToxId ownId;
    Settings& settings;
    Style& style;
    IMessageBoxManager& messageBoxManager;
    Core& core;
};
