/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "src/persistence/settings.h"
#include "src/persistence/filereceivepath.h"
#include "src/persistence/settingsserializer.h"
#include "src/core/toxencrypt.h"
#include "src/core/toxpk.h"
#include "src/widget/style.h"

#include "src/persistence/paths.h"
#include "src/widget/tool/imessageboxmanager.h"

#include <QDebug>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <QProcess>
#include <QProcessEnvironment>

class MockMessageBoxManager : public IMessageBoxManager
{
public:
    ~MockMessageBoxManager() override;
    void showInfo(const QString& title, const QString& msg) override
    {
        std::ignore = title;
        std::ignore = msg;
    }
    void showWarning(const QString& title, const QString& msg) override
    {
        std::ignore = title;
        std::ignore = msg;
    }
    void showError(const QString& title, const QString& msg) override
    {
        std::ignore = title;
        std::ignore = msg;
    }
    bool askQuestion(const QString& title, const QString& msg, bool defaultAns, bool warning,
                     bool yesno) override
    {
        std::ignore = title;
        std::ignore = msg;
        std::ignore = defaultAns;
        std::ignore = warning;
        std::ignore = yesno;
        return true;
    }
    bool askQuestion(const QString& title, const QString& msg, const QString& button1,
                     const QString& button2, bool defaultAns, bool warning) override
    {
        std::ignore = title;
        std::ignore = msg;
        std::ignore = button1;
        std::ignore = button2;
        std::ignore = defaultAns;
        std::ignore = warning;
        return true;
    }
    void confirmExecutableOpen(const QFileInfo& file) override
    {
        std::ignore = file;
    }
};

MockMessageBoxManager::~MockMessageBoxManager() = default;

class TestSettings : public QObject
{
    Q_OBJECT

private slots:
    void testCoreLogLevelPersistenceAndBounds();
    void testUpdateChecksEnabledForLegacyConfiguration();
    void verifyUpdateChecksInFreshProcess();
    void fileReceivePolicyAndPaths();
    void circlesAreIndependentAcrossScopes();
    void deletingCirclesRemapsAllMembersSafely();
    void testAutoSaveGlobal();
    void testAutoSaveDebounce();
    void testUnifiedTraySwitchPersistence();
    void testUnifiedMessageNotifications();
    void testIncomingRingtoneAndOpenWindowPreferences();
    void testChatFontSurvivesFreshProcesses();
    void verifyChatFontInFreshProcess();
    void testFixedColorNamesAndJoinLeavePersistence();
    void testThemeCatalogMigrationSurvivesRepeatedLoads();
    void verifyThemeCatalogInFreshProcess();
    void testAutoCleanupRetentionBounds();
};

void TestSettings::fileReceivePolicyAndPaths()
{
    QTemporaryDir data;
    QVERIFY(data.isValid());
    MockMessageBoxManager messages;
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(data.path());
    settings.setGlobalAutoAcceptDir({});
    settings.setAutoSaveEnabled(true);
    settings.setAutoAcceptImages(false);
    settings.setMaxAutoAcceptSize(0);
    const QString expectedDefault = FileReceivePath::defaultDirectory(true);
    QCOMPARE(settings.getAutoAcceptFileDirectory("file.bin", 9000), expectedDefault);
    QVERIFY(QDir(expectedDefault).exists());
    const ToxPk alice(QByteArray(ToxPk::size, 'a')), bob(QByteArray(ToxPk::size, 'b'));
    const QString global = data.filePath("global"), personal = data.filePath("personal");
    settings.setGlobalAutoAcceptDir(global);
    settings.setAutoAcceptDir(alice, personal);
    for (const QString& name : {QString("photo.PNG"), QString("file.bin")}) {
        QCOMPARE(settings.getAutoAcceptFileDirectory(name, 10), global); // 群聊
        QCOMPARE(settings.getAutoAcceptFileDirectory(name, 10, bob), global);
        QCOMPARE(settings.getAutoAcceptFileDirectory(name, 10, alice), personal);
    }
    settings.setAutoSaveEnabled(false);
    QVERIFY(settings.getAutoAcceptFileDirectory("file.bin", 10, bob).isEmpty());
    QCOMPARE(settings.getAutoAcceptFileDirectory("file.bin", 10, alice), personal);
    settings.setAutoAcceptImages(true);
    QCOMPARE(settings.getAutoAcceptFileDirectory("photo.PNG", 10), global);
    settings.setMaxAutoAcceptSize(9);
    QVERIFY(settings.getAutoAcceptFileDirectory("photo.PNG", 10).isEmpty());
    QVERIFY(settings.getAutoAcceptFileDirectory("file.bin", 10, alice).isEmpty());
    QCOMPARE(settings.getAutoAcceptFileDirectory("file.bin", 9, alice), personal);
    settings.setAutoAcceptDir(alice, {});
    QCOMPARE(settings.getAutoAcceptFileDirectory("photo.PNG", 9, alice), global);
    settings.setAutoAcceptDir(alice, personal);
    settings.setAutoSaveEnabled(true);
    QString storedDirectory;
    bool storedEnabled = false;
    // 在设置线程连续保存和读取，避免测试读到另一轮自动保存清空后的中间状态。
    QVERIFY(QMetaObject::invokeMethod(&settings, [&] {
        settings.saveGlobal();
        QSettings stored(data.filePath("qtox.ini"), QSettings::IniFormat);
        storedDirectory = stored.value("General/globalAutoAcceptDir").toString();
        storedEnabled = stored.value("General/autoSaveEnabled").toBool();
    }, Qt::BlockingQueuedConnection));
    QCOMPARE(storedDirectory, global);
    QVERIFY(storedEnabled);
    QVERIFY(QMetaObject::invokeMethod(&settings, "savePersonal", Qt::BlockingQueuedConnection,
        Q_ARG(QString, QStringLiteral("file-policy")), Q_ARG(const ToxEncrypt*, nullptr)));
    SettingsSerializer personalSettings(data.filePath("file-policy.ini"));
    personalSettings.load();
    personalSettings.beginGroup("Friends");
    const int count = personalSettings.beginReadArray("Friend");
    bool found = false;
    for (int i = 0; i < count; ++i) {
        personalSettings.setArrayIndex(i);
        if (personalSettings.value("autoAcceptDir").toString() == personal) found = true;
    }
    QVERIFY(found);
    personalSettings.endArray();
    personalSettings.endGroup();

    const QString first = FileReceivePath::available(global, "../document.tar.gz");
    QCOMPARE(first, QDir(global).filePath("document.tar.gz"));
    QFile existing(first);
    QVERIFY(existing.open(QIODevice::WriteOnly));
    QCOMPARE(existing.write("keep"), qint64(4));
    existing.close();
    QCOMPARE(FileReceivePath::available(global, "C:\\remote\\document.tar.gz"),
             QDir(global).filePath("document (1).tar.gz"));
    QCOMPARE(FileReceivePath::available(global, "README"), QDir(global).filePath("README"));
    QVERIFY(FileReceivePath::available(global, "..").isEmpty());
    QVERIFY(existing.open(QIODevice::ReadOnly));
    QCOMPARE(existing.readAll(), QByteArray("keep"));
}

void TestSettings::deletingCirclesRemapsAllMembersSafely()
{
    QTemporaryDir data;
    MockMessageBoxManager messages;
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(data.path());
    while (settings.getCircleCount()) settings.removeCircle(0);
    for (int round = 0; round < 4; ++round) {
        for (int i = 0; i < 3; ++i) settings.addCircle(QString::number(i));
        const ToxPk removed(QByteArray(32, 'a')), moved(QByteArray(32, 'b')), kept(QByteArray(32, 'c'));
        settings.setFriendCircleID(removed, 0);
        settings.setFriendCircleID(moved, 2);
        settings.setFriendCircleID(kept, 1);
        settings.setConferenceCircleID("removed", 0);
        settings.setConferenceCircleID("moved", 2);
        settings.setConferenceCircleID("kept", 1);
        QCOMPARE(settings.removeCircle(0), 2);
        QCOMPARE(settings.getFriendCircleID(removed), -1);
        QCOMPARE(settings.getFriendCircleID(moved), 0);
        QCOMPARE(settings.getFriendCircleID(kept), 1);
        QCOMPARE(settings.getConferenceCircleID("removed"), -1);
        QCOMPARE(settings.getConferenceCircleID("moved"), 0);
        QCOMPARE(settings.getConferenceCircleID("kept"), 1);
        QCOMPARE(settings.removeCircle(-1), -1);
        QCOMPARE(settings.removeCircle(2), -1);
        QCOMPARE(settings.getCircleCount(), 2);
        QCOMPARE(settings.removeCircle(1), 1);
        QCOMPARE(settings.getFriendCircleID(kept), -1);
        QCOMPARE(settings.removeCircle(0), 0);
        QCOMPARE(settings.getFriendCircleID(moved), -1);
        QCOMPARE(settings.getConferenceCircleID("moved"), -1);
        QCOMPARE(settings.removeCircle(0), -1);
    }
}

void TestSettings::circlesAreIndependentAcrossScopes()
{
    using Scope = Settings::CircleScope;
    QTemporaryDir data;
    MockMessageBoxManager messages;
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(data.path());
    while (settings.getCircleCount()) settings.removeCircle(0);
    const int friends = settings.addCircle("same", Scope::Friends);
    const int groups = settings.addCircle("same", Scope::Conferences);
    QVERIFY(settings.circleVisibleInView(friends, false, true));
    QVERIFY(!settings.circleVisibleInView(friends, true, false));
    QVERIFY(settings.circleVisibleInView(groups, true, false));
    QVERIFY(!settings.circleVisibleInView(groups, false, true));
    settings.setCircleName(friends, "renamed");
    settings.setCircleExpanded(friends, true);
    QCOMPARE(settings.getCircleName(groups), QString("same"));
    QVERIFY(!settings.getCircleExpanded(groups));
    const int pending = settings.addCircle("pending");
    QVERIFY(settings.circleVisibleInView(pending, false, false));
    QVERIFY(!settings.circleVisibleInView(pending, false, true));
    QCOMPARE(settings.resolveCircleForScope(pending, Scope::Friends), pending);
    const int counterpart = settings.resolveCircleForScope(pending, Scope::Conferences);
    QVERIFY(counterpart != pending && counterpart != groups);
    QCOMPARE(settings.getCircleScope(counterpart), Scope::Conferences);
    QCOMPARE(settings.resolveCircleForScope(pending, Scope::Conferences), counterpart);
    const ToxPk pk(QByteArray(32, 'p'));
    settings.setFriendCircleID(pk, pending);
    settings.setConferenceCircleID("group", counterpart);
    settings.removeCircle(pending);
    QCOMPARE(settings.getFriendCircleID(pk), -1);
    QCOMPARE(settings.getConferenceCircleID("group"), pending); // Tail replacement remains a separate group.
    QCOMPARE(settings.getCircleScope(pending), Scope::Conferences);
    QCOMPARE(settings.getCircleName(groups), QString("same"));
    // Legacy mixed folders split once and normalization stays stable across repeated loads.
    const int groupFirst = settings.addCircle("group-first");
    QCOMPARE(settings.resolveCircleForScope(groupFirst, Scope::Conferences), groupFirst);
    const int friendSecond = settings.resolveCircleForScope(groupFirst, Scope::Friends);
    QVERIFY(friendSecond != groupFirst);
    QCOMPARE(settings.resolveCircleForScope(groupFirst, Scope::Friends), friendSecond);
    QVERIFY(settings.circleVisibleInView(friendSecond, false, true));
    QVERIFY(!settings.circleVisibleInView(friendSecond, true, false));
    QCOMPARE(settings.resolveCircleForScope(-1, Scope::Friends), -1);
    const int legacy = settings.addCircle("legacy");
    settings.setFriendCircleID(pk, legacy);
    settings.setConferenceCircleID("legacy-group", legacy);
    settings.normalizeCircleScopes();
    const int migrated = settings.getConferenceCircleID("legacy-group");
    QVERIFY(migrated != legacy);
    QCOMPARE(settings.getCircleScope(legacy), Scope::Friends);
    QCOMPARE(settings.getCircleScope(migrated), Scope::Conferences);
    const int count = settings.getCircleCount();
    settings.normalizeCircleScopes();
    QCOMPARE(settings.getCircleCount(), count);
    QCOMPARE(settings.getConferenceCircleID("legacy-group"), migrated);
    QVERIFY(QMetaObject::invokeMethod(&settings, "savePersonal", Qt::BlockingQueuedConnection,
        Q_ARG(QString, QStringLiteral("scope-test")), Q_ARG(const ToxEncrypt*, nullptr)));
    SettingsSerializer saved(data.filePath("scope-test.ini"));
    saved.load();
    saved.beginGroup("Circles");
    QCOMPARE(saved.beginReadArray("Circle"), count);
    saved.setArrayIndex(legacy);
    QCOMPARE(saved.value("scope").toInt(), static_cast<int>(Scope::Friends));
    const QString family = saved.value("family").toString();
    QVERIFY(!family.isEmpty());
    saved.setArrayIndex(migrated);
    QCOMPARE(saved.value("scope").toInt(), static_cast<int>(Scope::Conferences));
    QCOMPARE(saved.value("family").toString(), family);
    saved.endArray();
    saved.endGroup();
}

void TestSettings::testUpdateChecksEnabledForLegacyConfiguration()
{
    QTemporaryDir data;
    QVERIFY(data.isValid());
    const QString executable = data.filePath(QFileInfo(QCoreApplication::applicationFilePath()).fileName());
    QVERIFY(QFile::copy(QCoreApplication::applicationFilePath(), executable));
    {
        QSettings old(data.filePath("qtox.ini"), QSettings::IniFormat);
        old.setValue("Advanced/makeToxPortable", true);
        old.setValue("General/checkUpdates", false);
        old.sync();
    }
    for (int restart = 0; restart < 3; ++restart) {
        QProcess child;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("QTOX_VERIFY_UPDATES", "1");
        child.setProcessEnvironment(environment);
        child.setWorkingDirectory(data.path());
        child.setProcessChannelMode(QProcess::MergedChannels);
        child.start(executable, {QStringLiteral("verifyUpdateChecksInFreshProcess")});
        QVERIFY(child.waitForFinished(20000));
        const auto output = child.readAll();
        QVERIFY2(child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0, output.constData());
        QSettings saved(data.filePath("qtox.ini"), QSettings::IniFormat);
        QVERIFY(saved.value("General/checkUpdates").toBool());
    }
}

void TestSettings::verifyUpdateChecksInFreshProcess()
{
    if (!qEnvironmentVariableIsSet("QTOX_VERIFY_UPDATES")) QSKIP("仅供隔离的更新设置重启验证调用");
    MockMessageBoxManager messages;
    Settings settings(messages, Paths::Portable::Portable);
    QVERIFY(settings.getCheckUpdates());
    QMetaObject::invokeMethod(&settings, "saveGlobal", Qt::BlockingQueuedConnection);
    settings.sync();
}

void TestSettings::testThemeCatalogMigrationSurvivesRepeatedLoads()
{
    QTemporaryDir data;
    QVERIFY(data.isValid());
    const QString executable = data.filePath(QFileInfo(QCoreApplication::applicationFilePath()).fileName());
    QVERIFY(QFile::copy(QCoreApplication::applicationFilePath(), executable));
    const QList<int> migrated{0, 1, 0, 0, 2, 3, 4, 5, 0};
    for (int version : {0, 1}) {
        const int count = version == 0 ? migrated.size() : Style::getThemeColorNames().size();
        for (int old = 0; old < count; ++old) {
            {
                QSettings stored(data.filePath("qtox.ini"), QSettings::IniFormat);
                stored.clear();
                stored.setValue("Advanced/makeToxPortable", true);
                stored.setValue("GUI/themeColor", old);
                if (version != 0) stored.setValue("GUI/themeCatalogVersion", version);
                stored.sync();
            }
            const int mapped = version == 0 ? migrated[old] : old;
            const int expected = Style::isThemeColorAvailable(mapped) ? mapped : 0;
            for (int restart = 0; restart < 3; ++restart) {
                auto environment = QProcessEnvironment::systemEnvironment();
                environment.insert("PATH", QCoreApplication::applicationDirPath() + QDir::listSeparator()
                    + environment.value("PATH"));
                environment.insert("QTOX_THEME_EXPECTED", QString::number(expected));
                QProcess child;
                child.setProcessEnvironment(environment);
                child.setWorkingDirectory(data.path());
                child.setProcessChannelMode(QProcess::MergedChannels);
                child.start(executable, {QStringLiteral("verifyThemeCatalogInFreshProcess")});
                QVERIFY(child.waitForFinished(20000));
                const QByteArray output = child.readAll();
                QVERIFY2(child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0, output.constData());
                QSettings saved(data.filePath("qtox.ini"), QSettings::IniFormat);
                QCOMPARE(saved.value("GUI/themeColor").toInt(), expected);
                QCOMPARE(saved.value("GUI/themeCatalogVersion").toInt(), 1);
            }
        }
    }
}

void TestSettings::verifyThemeCatalogInFreshProcess()
{
    if (!qEnvironmentVariableIsSet("QTOX_THEME_EXPECTED")) QSKIP("仅供隔离的主题迁移重启验证调用");
    MockMessageBoxManager messages;
    Settings settings(messages, Paths::Portable::Portable);
    QCOMPARE(settings.getThemeColor(), qEnvironmentVariableIntValue("QTOX_THEME_EXPECTED"));
    QMetaObject::invokeMethod(&settings, "saveGlobal", Qt::BlockingQueuedConnection);
    settings.sync();
}

void TestSettings::testFixedColorNamesAndJoinLeavePersistence()
{
    QTemporaryDir data;
    MockMessageBoxManager messages;
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(data.path());
    {
        QSettings old(data.filePath("qtox.ini"), QSettings::IniFormat);
        old.setValue("GUI/nameColors", false);
    }
    settings.loadGlobal();
    QVERIFY(settings.getEnableConferencesColor());
    settings.setEnableConferencesColor(false);
    QVERIFY(settings.getEnableConferencesColor());
    settings.setShowConferenceJoinLeaveMessages(true);
    QMetaObject::invokeMethod(&settings, "saveGlobal", Qt::BlockingQueuedConnection);
    settings.sync();
    QSettings saved(data.filePath("qtox.ini"), QSettings::IniFormat);
    QVERIFY(saved.value("GUI/nameColors").toBool());
    QVERIFY(saved.value("GUI/showConferenceJoinLeaveMessages").toBool());
}

void TestSettings::testChatFontSurvivesFreshProcesses()
{
    QTemporaryDir data;
    QVERIFY(data.isValid());
    const QString executable = data.filePath(QFileInfo(QCoreApplication::applicationFilePath()).fileName());
    QVERIFY(QFile::copy(QCoreApplication::applicationFilePath(), executable));
    for (int level : {1, 4, 6}) {
        {
            QSettings stored(data.filePath("qtox.ini"), QSettings::IniFormat);
            stored.clear();
            stored.setValue("Advanced/makeToxPortable", true);
            stored.setValue("GUI/uiScale", level);
            stored.setValue("Chat/chatMessageFontSize", 11 + level * 2);
            stored.setValue("GUI/imagePreview", false);
            stored.setValue("Chat/chatMessageFont", QFont("Sans Serif", 32));
            stored.setValue("General/chatMessageFont", QFont("Sans Serif", 8));
        }
        for (int restart = 0; restart < 3; ++restart) {
            auto environment = QProcessEnvironment::systemEnvironment();
            environment.insert("PATH", QCoreApplication::applicationDirPath() + QDir::listSeparator() + environment.value("PATH"));
            environment.insert("QTOX_CHAT_FONT_EXPECTED", QString::number(level));
            QProcess child;
            child.setProcessEnvironment(environment);
            child.setWorkingDirectory(data.path());
            child.setProcessChannelMode(QProcess::MergedChannels);
            child.start(executable, {QStringLiteral("verifyChatFontInFreshProcess")});
            QVERIFY(child.waitForFinished(20000));
            const QByteArray output = child.readAll();
            QVERIFY2(child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0, output.constData());
            QSettings stored(data.filePath("qtox.ini"), QSettings::IniFormat);
            QVERIFY(!stored.contains("Chat/chatMessageFont"));
            QVERIFY(!stored.contains("General/chatMessageFont"));
            QCOMPARE(stored.value("Chat/chatMessageFontSize").toInt(), 11 + level * 2);
            QVERIFY(!stored.contains("GUI/imagePreview"));
        }
    }
}

void TestSettings::verifyChatFontInFreshProcess()
{
    if (!qEnvironmentVariableIsSet("QTOX_CHAT_FONT_EXPECTED")) QSKIP("仅供全局缩放重启检查");
    MockMessageBoxManager messages;
    Settings settings(messages, Paths::Portable::Portable);
    QCOMPARE(settings.getUiScale(), qEnvironmentVariableIntValue("QTOX_CHAT_FONT_EXPECTED"));
    Style style;
    style.setUiScale(settings.getUiScale());
    const int baseSize = 11 + settings.getUiScale() * 2;
    QCOMPARE(settings.getChatMessageFontSize(), baseSize);
    QCOMPARE(settings.getChatMessageFont().pixelSize(), qRound(baseSize * Style::uiScaleFactor()));
    QVERIFY(settings.getImagePreview());
    QMetaObject::invokeMethod(&settings, "saveGlobal", Qt::BlockingQueuedConnection);
    settings.sync();
}

void TestSettings::testAutoSaveGlobal()
{
    const QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    MockMessageBoxManager messageBoxManager;
    Settings settings(messageBoxManager, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(tempDir.path());

    settings.setSaveTimerInterval(0);
    // 翻转当前值：Settings::setVal 对"值没变化"会直接返回，不触发落盘，
    // 写死 true 可能与默认值相同而导致本用例空跑（ini 根本不会被创建）。
    const bool expected = !settings.getUseEmoticons();
    settings.setUseEmoticons(expected);

    // Wait for the event loop to process the QTimer event in Settings::setVal
    QTest::qWait(250);

    // Block until the background QThread finishes writing to disk
    settings.sync();

    const QString filePath = settings.getPaths().getSettingsDirPath() + "qtox.ini";
    QVERIFY(QFile::exists(filePath));

    QSettings s(filePath, QSettings::IniFormat);
    s.beginGroup("GUI");
    QCOMPARE(s.value("useEmoticons", !expected).toBool(), expected);
}

void TestSettings::testAutoSaveDebounce()
{
    const QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    MockMessageBoxManager messageBoxManager;
    Settings settings(messageBoxManager, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(tempDir.path());

    // Use a small but measurable interval
    settings.setSaveTimerInterval(500);

    const QString filePath = settings.getPaths().getSettingsDirPath() + "qtox.ini";
    QFile::remove(filePath); // Ensure clean state
    QVERIFY(!QFile::exists(filePath));

    // First change starts the timer (500ms)

    // Wait 250ms - timer shouldn't have fired yet
    QTest::qWait(250);
    settings.sync();                   // Wait for any *potential* I/O to finish
    QVERIFY(!QFile::exists(filePath)); // Verify no save happened yet

    // Second change should reset the timer back to 500ms
    settings.setEnableIPv6(false);

    // Wait another 250ms - a total of 500ms since the first change,
    // but only 250ms since the second change.
    // If it didn't reset, it would have fired by now.
    QTest::qWait(250);
    settings.sync();
    QVERIFY(!QFile::exists(filePath)); // Still shouldn't exist because it was reset

    // Wait 300ms more - now it has been 550ms since the *second* change,
    // so the timer must have fired and saved the file.
    QTest::qWait(300);
    settings.sync();
    QVERIFY(QFile::exists(filePath));
}

void TestSettings::testUnifiedTraySwitchPersistence()
{
    const QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    MockMessageBoxManager messageBoxManager;
    Settings settings(messageBoxManager, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(tempDir.path());

    // 旧属性只作为兼容入口，两种调用都必须改变同一个开关。
    settings.setShowSystemTray(false);
    QVERIFY(!settings.getMinimizeToTray());
    settings.setMinimizeToTray(true);
    QVERIFY(settings.getShowSystemTray());
    settings.setMinimizeToTray(false);
    QVERIFY(!settings.getShowSystemTray());

    QMetaObject::invokeMethod(&settings, "saveGlobal", Qt::BlockingQueuedConnection);
    settings.sync();
    QSettings saved(settings.getPaths().getSettingsDirPath() + "qtox.ini", QSettings::IniFormat);
    saved.beginGroup("GUI");
    QVERIFY(!saved.value("minimizeToTray", true).toBool());
    QCOMPARE(saved.value("traySettingsVersion", 0).toInt(), 2);
    QVERIFY(!saved.contains("minimizeOnClose"));
    QCOMPARE(saved.value("lightTrayIcon", false).toBool(), settings.getLightTrayIcon());
    saved.endGroup();
    saved.beginGroup("General");
    QVERIFY(!saved.contains("showSystemTray"));
    QVERIFY(!saved.contains("autostartInTray"));
    QVERIFY(!saved.contains("closeToTray"));
}

void TestSettings::testUnifiedMessageNotifications()
{
    const QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    MockMessageBoxManager messageBoxManager;
    Settings settings(messageBoxManager, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(tempDir.path());
    settings.setNotify(false);
    QVERIFY(!settings.getNotifySound());
    QVERIFY(!settings.getDesktopNotify());
    settings.setNotify(true);
    QVERIFY(settings.getNotifySound());
    QVERIFY(settings.getDesktopNotify());
    QVERIFY(settings.getConferenceAlwaysNotify());
    QVERIFY(settings.getBusySound());
    QVERIFY(settings.getNotifySystemBackend());
    settings.setShowWindow(false);
    QVERIFY(!settings.getShowWindow());

    settings.setNotify(false);
    QMetaObject::invokeMethod(&settings, "saveGlobal", Qt::BlockingQueuedConnection);
    settings.sync();
    QSettings saved(settings.getPaths().getSettingsDirPath() + "qtox.ini", QSettings::IniFormat);
    saved.beginGroup("GUI");
    QVERIFY(!saved.value("notify", true).toBool());
    QCOMPARE(saved.value("messageNotificationVersion", 0).toInt(), 1);
    QVERIFY(!saved.contains("desktopNotify"));
    QVERIFY(!saved.contains("conferenceAlwaysNotify"));
    saved.endGroup();
    saved.beginGroup("General");
    QVERIFY(!saved.contains("notifySound"));
    QVERIFY(!saved.contains("busySound"));
}

void TestSettings::testIncomingRingtoneAndOpenWindowPreferences()
{
    const QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    MockMessageBoxManager messageBoxManager;
    Settings settings(messageBoxManager, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(tempDir.path());
    settings.setNotify(false);
    settings.setIncomingCallSound(true);
    QSignalSpy ringtoneChanges(&settings, &Settings::incomingCallSoundChanged);
    QVERIFY(settings.getIncomingCallSound());
    QVERIFY(!settings.getNotify());
    settings.setIncomingCallSound(false);
    QCOMPARE(ringtoneChanges.count(), 1);
    QCOMPARE(ringtoneChanges.at(0).at(0).toBool(), false);
    settings.setShowWindow(true);
    QVERIFY(!settings.getIncomingCallSound());
    QVERIFY(settings.getShowWindow());
    QVERIFY(!settings.getNotify());
    QMetaObject::invokeMethod(&settings, "saveGlobal", Qt::BlockingQueuedConnection);
    settings.sync();
    QSettings saved(settings.getPaths().getSettingsDirPath() + "qtox.ini", QSettings::IniFormat);
    saved.beginGroup("GUI");
    QVERIFY(!saved.value("incomingCallSound", true).toBool());
    QVERIFY(saved.value("openWindowOnMessage", false).toBool());
    QVERIFY(!saved.value("notify", true).toBool());
}

void TestSettings::testCoreLogLevelPersistenceAndBounds()
{
    QTemporaryDir temp;
    MockMessageBoxManager messages;
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(temp.path());
    settings.setSaveTimerInterval(0);
    QCOMPARE(settings.getToxcoreLogLevel(), 1);
    settings.setToxcoreLogLevel(100);
    QCOMPARE(settings.getToxcoreLogLevel(), 4);
    settings.setToxcoreLogLevel(-1);
    QCOMPARE(settings.getToxcoreLogLevel(), 0);
    settings.setToxcoreLogLevel(3);
    QTest::qWait(300);
    settings.sync();
    QSettings saved(settings.getPaths().getSettingsDirPath() + "qtox.ini", QSettings::IniFormat);
    QCOMPARE(saved.value("Diagnostics/toxcoreLogLevel").toInt(), 3);
}

void TestSettings::testAutoCleanupRetentionBounds()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());

    MockMessageBoxManager messages;
    Settings settings{messages, Paths::Portable::Portable};
    settings.getPaths().setPortablePath(temp.path());

    QCOMPARE(settings.getAutoCleanupDays(), 30);

    settings.setAutoCleanupDays(-1);
    QCOMPARE(settings.getAutoCleanupDays(), 1);

    settings.setAutoCleanupDays(15);
    QCOMPARE(settings.getAutoCleanupDays(), 15);

    settings.setAutoCleanupDays(99999);
    QCOMPARE(settings.getAutoCleanupDays(), 3650);
}

QTEST_MAIN(TestSettings)
#include "settings_test.moc"
