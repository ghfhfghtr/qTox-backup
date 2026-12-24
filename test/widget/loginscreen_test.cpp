/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "src/widget/loginscreen.h"

#include "src/persistence/paths.h"
#include "src/widget/style.h"

#include <QDebug>
#include <QFile>
#include <QLineEdit>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QtTest/QtTest>

namespace {
std::pair<QImage, QImage> compareScreenshot(QWidget* widget, const QString& path)
{
    const QPixmap actualPixmap = widget->grab();
    const auto env = QProcessEnvironment::systemEnvironment();
    if (env.contains("BUILD_WORKSPACE_DIRECTORY")) {
        const QString actualPath = QStringLiteral("%1/qtox/test/resources/images/%2")
                                       .arg(env.value("BUILD_WORKSPACE_DIRECTORY"), path);
        qDebug() << "Saving actual image to" << actualPath;
        actualPixmap.save(actualPath);
    }
    QImage actual = actualPixmap.toImage();
    QImage expected = QPixmap(QStringLiteral(":/test/images/%1").arg(path)).toImage();
    return {std::move(actual), std::move(expected)};
}

#define COMPARE_GRAB(widget, path)                                                 \
    do {                                                                           \
        const auto [actual, expected] = compareScreenshot(widget, path);           \
        if (!QTest::qCompare(actual, expected, #widget, path, __FILE__, __LINE__)) \
            return;                                                                \
    } while (false)

} // namespace

class TestLoginScreen : public QObject
{
    Q_OBJECT

private slots:
    void testLoginScreen();
    void testCreateProfile();
    void testCreateProfileBadPassword();
    void testDefaultFitsAndManualResizeScrolls();
    void testLegacyLoginGeometryKeepsPasswordVisible();

private:
    Paths paths{Paths::Portable::Portable};
    Style style;
    int themeColor = 0; // Default
    QString profileName = "test-user";
};

void TestLoginScreen::testDefaultFitsAndManualResizeScrolls()
{
#ifndef Q_OS_UNIX
    QSKIP("This regression uses an isolated Linux data directory");
#else
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    struct EnvironmentRestore {
        QByteArray oldValue = qgetenv("XDG_DATA_HOME");
        bool hadValue = qEnvironmentVariableIsSet("XDG_DATA_HOME");
        ~EnvironmentRestore() {
            if (hadValue) qputenv("XDG_DATA_HOME", oldValue);
            else qunsetenv("XDG_DATA_HOME");
        }
    } environmentRestore;
    qputenv("XDG_DATA_HOME", directory.path().toUtf8());
    struct ScaleRestore {
        Style& style;
        int previous;
        ~ScaleRestore() { style.setUiScale(previous); }
    } scaleRestore{style, Style::getUiScale()};
    style.setUiScale(3);
    QCoreApplication::processEvents();
    Paths isolatedPaths(Paths::Portable::NonPortable);
    isolatedPaths.setPortablePath(directory.path());
    QVERIFY(isolatedPaths.getAppDataDirPath().startsWith(directory.path()));
    LoginScreen login(isolatedPaths, style, themeColor);
    login.show();
    QTest::qWait(100);
    auto* scroll = login.findChild<QScrollArea*>();
    QVERIFY(scroll);
    QTRY_COMPARE(scroll->verticalScrollBar()->maximum(), 0);
    QTRY_COMPARE(scroll->horizontalScrollBar()->maximum(), 0);
    login.findChild<QPushButton*>(QStringLiteral("tabLogin"))->click();
    QTRY_COMPARE(scroll->verticalScrollBar()->maximum(), 0);
    login.findChild<QPushButton*>(QStringLiteral("tabRegister"))->click();
    QTRY_COMPARE(scroll->verticalScrollBar()->maximum(), 0);
    login.resize(320, 240);
    QTRY_VERIFY(scroll->verticalScrollBar()->maximum() > 0);
#endif
}

void TestLoginScreen::testLegacyLoginGeometryKeepsPasswordVisible()
{
#ifdef Q_OS_ANDROID
    QSKIP("Android does not restore a desktop login window geometry");
#else
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    Paths isolatedPaths(Paths::Portable::Portable);
    isolatedPaths.setPortablePath(directory.path());
    QFile profile(directory.filePath(QStringLiteral("saved-profile.tox")));
    QVERIFY(profile.open(QIODevice::WriteOnly));
    profile.close();

    QSettings position(directory.filePath(QStringLiteral("loginpos.ini")), QSettings::IniFormat);
    position.setValue(QStringLiteral("windowGeometry"), QStringLiteral("20,20,640,360"));
    position.sync();

    LoginScreen login(isolatedPaths, style, themeColor);
    login.show();
    QTest::qWait(50);
    auto* password = login.findChild<QLineEdit*>(QStringLiteral("loginPassword"));
    QVERIFY(password);
    QVERIFY(password->isVisible());
    const QRect passwordRect(password->mapTo(&login, QPoint(0, 0)), password->size());
    QVERIFY(login.rect().intersects(passwordRect));
    QVERIFY(login.height() >= 480);
#endif
}

void TestLoginScreen::testLoginScreen()
{
    LoginScreen loginScreen(paths, style, themeColor, profileName); // NOLINT(misc-const-correctness)

    COMPARE_GRAB(&loginScreen, "loginscreen_empty.png");
}

void TestLoginScreen::testCreateProfile()
{
    LoginScreen loginScreen(paths, style, themeColor, profileName); // NOLINT(misc-const-correctness)

    bool created = false;
    QObject::connect(&loginScreen, &LoginScreen::createNewProfile, this,
                     [&created]() { created = true; });

    loginScreen.findChild<QLineEdit*>("newUsername")->setText("test-user");
    loginScreen.findChild<QLineEdit*>("newPass")->setText("password");
    loginScreen.findChild<QLineEdit*>("newPassConfirm")->setText("password");
    loginScreen.findChild<QPushButton*>("createAccountButton")->click();

    QVERIFY(created);
    COMPARE_GRAB(&loginScreen, "loginscreen_ok.png");
}

void TestLoginScreen::testCreateProfileBadPassword()
{
    LoginScreen loginScreen(paths, style, themeColor, profileName); // NOLINT(misc-const-correctness)

    bool created = false;
    connect(&loginScreen, &LoginScreen::createNewProfile, this, [&created]() { created = true; });

    QString error;
    connect(&loginScreen, &LoginScreen::failure, this,
            [&error](const QString& title, const QString& message) {
                std::ignore = title;
                error = message;
            });

    loginScreen.findChild<QLineEdit*>("newUsername")->setText("test-user");
    loginScreen.findChild<QLineEdit*>("newPass")->setText("password");
    loginScreen.findChild<QLineEdit*>("newPassConfirm")->setText("password2");
    loginScreen.findChild<QPushButton*>("createAccountButton")->click();

    QVERIFY(!created);
    QVERIFY(error.contains("different"));
}

QTEST_MAIN(TestLoginScreen)
#include "loginscreen_test.moc"
