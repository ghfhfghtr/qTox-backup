/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2015-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "audio/iaudiocontrol.h"

#include <QObject>
#include <QStackedWidget>
#include <QVector>

#include <memory>
#include <vector>

class Widget;
class Profile;
class Settings;
class LoginScreen;
class Core;
class QCommandLineParser;
class CameraSource;
class Style;
class IMessageBoxManager;
class IPC;

#ifdef Q_OS_MAC
class QMenuBar;
class QMenu;
class QAction;
class QWindow;
class QActionGroup;
class QSignalMapper;
#endif

class Nexus : public QObject
{
    Q_OBJECT
public:
    Nexus(Settings& settings, IMessageBoxManager& messageBoxManager, CameraSource& cameraSource,
          IPC& ipc, QObject* parent = nullptr);
    ~Nexus() override;
    void start();
    void showMainGUI();
    void setParser(QCommandLineParser* parser_);
    Profile* getProfile();
    void registerIpcHandlers();
    bool handleToxSave(const QString& path);

    void screenshot();

#ifdef Q_OS_ANDROID
    void addNewSession(const QString& profileName = QString());
    void switchToSession(int index);
    void switchAccount();
    void syncMobileAccounts();
    int sessionCount() const { return sessions.size(); }
    int currentSession() const { return currentSessionIndex; }
#endif

#ifdef Q_OS_MAC
public:
    QMenuBar* globalMenuBar;
    QMenu* viewMenu;
    QMenu* windowMenu;
    QAction* minimizeAction;
    QAction* fullScreenAction;
    QAction* frontAction;
    QMenu* dockMenu;

public slots:
    void retranslateUi() const;
    void onWindowStateChanged(Qt::WindowStates state);
    void updateWindows();
    void updateWindowsClosed();
    void updateWindowsStates() const;
    void onOpenWindow(QObject* object);
    void toggleFullScreen();
    void bringAllToFront();

private:
    void updateWindowsArg(QWindow* closedWindow);

    QActionGroup* windowActions = nullptr;
#endif
signals:
    void currentProfileChanged(Profile* Profile);
    void profileLoaded();
    void profileLoadFailed();
    void saveGlobal();

public slots:
    void onCreateNewProfile(const QString& name, const QString& pass);
    void onLoadProfile(const QString& name, const QString& pass, bool recoveryLogin = false);
    int showLogin(const QString& profileName = QString());
    void bootstrapWithProfile(Profile* p);

private:
    void connectLoginScreen(const LoginScreen& loginScreen);
#ifdef Q_OS_ANDROID
    void ensureAccountStack();
    bool eventFilter(QObject* watched,QEvent* event) override;
#endif
    void setProfile(std::unique_ptr<Profile> p);

private:
    std::unique_ptr<Profile> profile;
    Settings& settings;
    std::unique_ptr<Widget> widget;
    std::unique_ptr<IAudioControl> audioControl;
    QCommandLineParser* parser = nullptr;
    CameraSource& cameraSource;
    std::unique_ptr<Style> style;
    IMessageBoxManager& messageBoxManager;
    IPC& ipc;

#ifdef Q_OS_ANDROID
    struct AccountSession {
        std::unique_ptr<Settings> settings;
        std::unique_ptr<Profile> profile;
        std::unique_ptr<Widget> widget;
        QString name;
        AccountSession() = default;
        AccountSession(AccountSession&&) = default;
        AccountSession& operator=(AccountSession&&) = default;
    };
    std::vector<std::unique_ptr<AccountSession>> sessions;
    int currentSessionIndex = -1;
    QStackedWidget* accountStack = nullptr;
    bool sessionLoginActive = false;
    std::unique_ptr<Settings> pendingSessionSettings;
    std::unique_ptr<Profile> pendingProfile;
#endif
};
