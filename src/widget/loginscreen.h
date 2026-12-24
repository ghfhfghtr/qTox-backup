/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2015-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

class QScrollArea;

#include <QDialog>
#include <QShortcut>
#include <QStackedWidget>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QProgressBar>
#include <QComboBox>
#include <QElapsedTimer>
#include <QHBoxLayout>
#include <QVBoxLayout>

#ifdef Q_OS_ANDROID
#include <QFormLayout>
#include <QCheckBox>
#include <QScrollArea>
#endif

class PasswordEdit;
class ToggleSwitch;
class Paths;
class Profile;
class Style;

namespace Ui {
class LoginScreen;
}

class LoginScreen : public QDialog
{
    Q_OBJECT

public:
    LoginScreen(Paths& paths, Style& style, int themeColor,
                const QString& initialProfileName = QString(), QWidget* parent = nullptr);
    ~LoginScreen() override;
    bool event(QEvent* event) final;
    void showEvent(QShowEvent* event) final;
    void hideEvent(QHideEvent* event) final;
    void moveEvent(QMoveEvent* event) final;

    void selectProfile(const QString& name);
    void initAutoLoginState(bool enabled);

signals:
    void windowStateChanged(Qt::WindowStates states);
    void autoLoginChanged(bool state);
    void createNewProfile(QString name, const QString& pass);
    void failure(const QString& title, const QString& message);
    void loadProfile(QString name, const QString& pass, bool recoveryLogin = false);

public slots:
    void onProfileLoaded();
    void onProfileLoadFailed();
    void onAutoLoginChanged(bool state);

private slots:
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
    void onAutoLoginCheckboxChanged(Qt::CheckState state);
#else
    void onAutoLoginCheckboxChanged(int state);
#endif
    void onLoginUsernameSelected(const QString& name);
    void onPasswordEdited();
    void onNewProfilePageClicked();
    void onLoginPageClicked();
    void onCreateNewProfile();
    void onLogin();
    void onImportProfile();
    void onForgotPassword();

private:
#ifdef Q_OS_ANDROID
    void keyPressEvent(QKeyEvent* event) override;
#endif
    void reset(const QString& initialProfileName = QString());
    void retranslateUi();
    void reloadTheme();
    void setupDesktopUi();
    // 【自定义修复】按界面缩放档位统一刷新桌面登录界面各控件的固定尺寸与间距，
    // 使布局与字体同步缩放，避免放大后文字溢出输入框、被裁切。
    void applyDesktopScale();
    void centerOnScreen();
    void restoreLoginPosition();
    void saveLoginPosition();

private:
    Ui::LoginScreen* ui = nullptr;
    QShortcut quitShortcut;
    Paths& paths;
    Style& style;
    int themeColor;
    bool loginPending = false;
    bool loginSucceeded = false;
    QPoint lastLoggedMovePos{INT_MIN, INT_MIN};

    // ── 桌面端新布局控件（左右分栏） ──
    QScrollArea* desktopScroll = nullptr;
    QWidget* desktopContent = nullptr;
    QWidget* leftPanel = nullptr;
    QLabel* logoLabel = nullptr;
    QWidget* rightPanel = nullptr;
    QStackedWidget* formStack = nullptr;
    QPushButton* tabLogin = nullptr;
    QPushButton* tabRegister = nullptr;

    // 【自定义修复】需随界面缩放调整尺寸/间距的布局与控件（仅桌面端使用）
    QVBoxLayout* leftLayout = nullptr;
    QVBoxLayout* loginFormLayout = nullptr;
    QVBoxLayout* regFormLayout = nullptr;
    QWidget* tabBar = nullptr;
    ToggleSwitch* remBtn = nullptr;
    ToggleSwitch* autoBtn = nullptr;
    QLabel* taglineLabel = nullptr;

    // 登录页
    QComboBox* loginUsernames = nullptr;
    QLineEdit* loginPassword = nullptr;
    QLabel* loginPasswordLabel = nullptr;
    QWidget* rememberToggle = nullptr;
    QWidget* autoLoginToggle = nullptr;
    QPushButton* loginButton = nullptr;
    QPushButton* importLinkBtn = nullptr;
    QPushButton* forgotPassBtn = nullptr;

    // 注册页
    QLineEdit* newUsername = nullptr;
    QLineEdit* newPass = nullptr;
    QLineEdit* newPassConfirm = nullptr;
    QPushButton* createAccountButton = nullptr;

#ifdef Q_OS_ANDROID
    QStackedWidget* androidStacked = nullptr;
    QComboBox* androidUsernames = nullptr;
    QLineEdit* androidLoginPass = nullptr;
    QCheckBox* androidAutoLogin = nullptr;
    QPushButton* androidLoginBtn = nullptr;
    QPushButton* androidImportBtn = nullptr;
    QPushButton* androidGoLoginBtn = nullptr;
    QPushButton* androidGoNewBtn = nullptr;
    QLineEdit* androidNewUser = nullptr;
    QLineEdit* androidNewPass = nullptr;
    QLineEdit* androidNewPassConfirm = nullptr;
    QProgressBar* androidPassStrength = nullptr;
    QPushButton* androidCreateBtn = nullptr;
    void setupAndroidUi();
#endif
};
