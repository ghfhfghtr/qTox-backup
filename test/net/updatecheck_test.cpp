/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/net/updatecheck.h"
#include "src/net/updateartifact.h"
#include "src/net/betachannel.h"
#include "src/net/updateverify.h"
#include "src/version.h"
#include <QJsonArray>
#include "src/persistence/settings.h"
#include "src/widget/tool/messageboxmanager.h"

#include <QCryptographicHash>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>

class TestUpdateCheck : public QObject
{
    Q_OBJECT
private slots:
    void programRuntimeCompatibility();
    void incompatibleProgramNeverOffersDownload();
    void incompatibleOptionalProgramUsesPackage();
    void resumeResponse_data();
    void resumeResponse();
    void liveBetaRoundTrip();
    void verifiedBuildSelection_data();
    void verifiedBuildSelection();
    void rollbackCandidateSelection();
    void rollbackLimitsToTwoDistinctVersions();
    void rollbackSkipsProblematicBuildUntilNewerFix();
    void multiRollbackPreservesHigherCeilingAndSuppressesPrompts();
    void crossPlatformProgramAndDiffPatchSelection();
    void rollbackRejectsTamperedIndex();
    void rollbackBackupSavesProfileData();
};

void TestUpdateCheck::incompatibleOptionalProgramUsesPackage()
{
    QTemporaryDir directory;
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(directory.path());
    UpdateCheck updater(settings);
    updater.updateTimer.stop();
    QString version = VersionInfo::gitDescribe();
    if (version.startsWith(QLatin1Char('v'))) version.remove(0, 1);
    const QString build = QString::number(VersionInfo::buildId().toULongLong() + 1);
    const QJsonObject program{{"artifactType", "windows-program"}, {"installMode", "replace"},
        {"fullUrl", "https://updates.example.invalid/qtox.exe"}, {"fullHash", QString(64, QLatin1Char('b'))}};
    const QJsonObject package{{"fullUrl", "https://updates.example.invalid/setup.exe"},
        {"fullHash", QString(64, QLatin1Char('a'))}, {"installMode", "package"}, {"program", program}};
    const QJsonObject platforms{{"windows", package}, {"windows-portable", package},
        {"linux", package}, {"linux-deb", package}, {"linux-appimage", package}};
    const QJsonObject entry{{"to", version}, {"build", build}, {"platforms", platforms}};
    const QJsonObject payload{{"latest", version}, {"build", build}, {"channel", "stable"},
        {"releases", QJsonArray{entry}}};
    QSignalSpy available(&updater, &UpdateCheck::updateAvailable);
    updater.processVerifiedManifest(QJsonDocument(payload).toJson(), false);
    QCOMPARE(available.count(), 1);
    QCOMPARE(updater.installMode(), QStringLiteral("package"));
    QCOMPARE(updater.expectedSha256, QString(64, QLatin1Char('a')));
}

void TestUpdateCheck::incompatibleProgramNeverOffersDownload()
{
    for (bool beta : {false, true}) {
        QTemporaryDir directory;
        MessageBoxManager messages(nullptr);
        Settings settings(messages, Paths::Portable::Portable);
        settings.getPaths().setPortablePath(directory.path());
        UpdateCheck updater(settings);
        updater.updateTimer.stop();
        QString version = VersionInfo::gitDescribe();
        if (version.startsWith(QLatin1Char('v'))) version.remove(0, 1);
        const QString build = QString::number(VersionInfo::buildId().toULongLong() + 1);
        const QJsonObject program{{"artifactType", "windows-program"}, {"installMode", "replace"},
            {"fullUrl", "https://updates.example.invalid/qtox.exe"}, {"fullHash", QString(64, QLatin1Char('a'))}};
        const QJsonObject entry{{"to", version}, {"build", build},
            {"platforms", QJsonObject{{"windows", program}, {"windows-portable", program}}}};
        const QJsonObject payload{{"latest", version}, {"build", build}, {"binaryOnly", true},
            {"channel", beta ? "beta" : "stable"}, {"releases", QJsonArray{entry}}};
        QSignalSpy available(&updater, &UpdateCheck::updateAvailable);
        QSignalSpy blocked(&updater, &UpdateCheck::updateBlocked);
        QSignalSpy current(&updater, &UpdateCheck::upToDate);
        updater.processVerifiedManifest(QJsonDocument(payload).toJson(), beta);
        QCOMPARE(available.size(), 0);
#ifdef Q_OS_WIN
        QCOMPARE(blocked.size(), 1);
#else
        QCOMPARE(current.size(), 1);
#endif
    }
}

void TestUpdateCheck::programRuntimeCompatibility()
{
    QTemporaryDir directory;
    QVERIFY(QDir(directory.path()).mkpath("platforms"));
    QJsonObject files;
    for (const QString& name : {QStringLiteral("libtoxcore.dll"), QStringLiteral("platforms/qwindows.dll")}) {
        QFile file(directory.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("known runtime"); file.close();
        files[name] = UpdateArtifact::hashFile(file.fileName());
    }
    const QString base(64, QLatin1Char('a'));
    QJsonObject artifact{{"artifactType", "windows-program"}, {"installMode", "replace"},
        {"baseExeHashes", QJsonArray{base}}, {"runtimeFiles", files}};
    QVERIFY(UpdateArtifact::compatibleProgram(artifact, directory.path(), base));
    QVERIFY(!UpdateArtifact::compatibleProgram(artifact, directory.path(), QString(64, QLatin1Char('b'))));
    auto invalid = artifact;
    auto escaped = files; escaped["../outside.dll"] = QString(64, QLatin1Char('c'));
    invalid["runtimeFiles"] = escaped;
    QVERIFY(!UpdateArtifact::compatibleProgram(invalid, directory.path(), base));
    QFile changed(directory.filePath("libtoxcore.dll"));
    QVERIFY(changed.open(QIODevice::WriteOnly)); changed.write("changed"); changed.close();
    QVERIFY(!UpdateArtifact::compatibleProgram(artifact, directory.path(), base));
    QVERIFY(QFile::remove(directory.filePath("libtoxcore.dll")));
    QVERIFY(!UpdateArtifact::compatibleProgram(artifact, directory.path(), base));
}

void TestUpdateCheck::verifiedBuildSelection_data()
{
    QTest::addColumn<bool>("beta");
    QTest::addColumn<bool>("misrouted");
    QTest::addColumn<bool>("downloading");
    QTest::newRow("正式同日新构建") << false << false << false;
    QTest::newRow("内测同日新构建") << true << false << false;
    QTest::newRow("正式入口拒绝误放的内测") << false << true << false;
    QTest::newRow("下载中不更换构建") << true << false << true;
}

void TestUpdateCheck::verifiedBuildSelection()
{
    QFETCH(bool, beta); QFETCH(bool, misrouted); QFETCH(bool, downloading);
    QTemporaryDir directory;
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(directory.path());
    UpdateCheck updater(settings);
    updater.updateTimer.stop();
    QString version = VersionInfo::gitDescribe();
    if (version.startsWith(QLatin1Char('v'))) version.remove(0, 1);
    const QString build = QString::number(VersionInfo::buildId().toULongLong() + 1);
    const QJsonObject package{{"fullUrl", "https://updates.example.invalid/package.exe"},
        {"fullHash", QString(64, QChar('a'))}, {"installMode", "package"}, {"updaterMin", "2609.26"}};
    const QJsonObject platforms{{"windows", package}, {"windows-portable", package}, {"linux", package},
        {"linux-deb", package}, {"linux-appimage", package}, {"macos", package}};
    const QJsonObject entry{{"to", version}, {"build", build}, {"platforms", platforms}};
    const QJsonObject payload{{"latest", version}, {"build", build},
        {"channel", beta || misrouted ? "beta" : "stable"}, {"releases", QJsonArray{entry}}};
    QSignalSpy available(&updater, &UpdateCheck::updateAvailable);
    QSignalSpy failed(&updater, &UpdateCheck::updateCheckFailed);
    updater.downloadActive = downloading;
    updater.expectedSha256 = QStringLiteral("previous-package-hash");
    // 测试内部已验签数据解析；不签署假新版，也不把测试清单上传到服务器。
    updater.processVerifiedManifest(QJsonDocument(payload).toJson(), beta);
    if (downloading) {
        QCOMPARE(available.count(), 0);
        QCOMPARE(updater.expectedSha256, QStringLiteral("previous-package-hash"));
    } else if (misrouted) {
        QCOMPARE(available.count(), 0);
        QCOMPARE(failed.count(), 1);
    } else {
        QCOMPARE(available.count(), 1);
        QCOMPARE(failed.count(), 0);
        QCOMPARE(updater.availableBuildId(), build);
        QVERIFY(updater.updateIdentity().endsWith(build));
        QCOMPARE(updater.expectedSha256, QString(64, QChar('a')));
        QCOMPARE(updater.installMode(), QStringLiteral("package"));
    }
}

void TestUpdateCheck::liveBetaRoundTrip()
{
    const QString credentialPath = qEnvironmentVariable("QTOX_LIVE_BETA_FILE");
    if (credentialPath.isEmpty()) QSKIP("仅在获授权的线上内测资格验收时运行");
    QFile credentials(credentialPath);
    QVERIFY(credentials.open(QIODevice::ReadOnly));
    const QString code = QJsonDocument::fromJson(credentials.readAll()).object()["code"].toString();
    QTemporaryDir directory;
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(directory.path());
    settings.setCheckUpdates(false); // 加入后即时检查不受后台检测开关阻断。
    const QUrl proxy(qEnvironmentVariable("HTTPS_PROXY"));
    if (!proxy.host().isEmpty()) {
        settings.setProxyType(ICoreSettings::ProxyType::ptHTTP);
        settings.setProxyAddr(proxy.host());
        settings.setProxyPort(proxy.port(80));
    } else settings.setProxyType(ICoreSettings::ProxyType::ptNone);
    UpdateCheck updater(settings);
    updater.updateTimer.stop();
    QSignalSpy joined(&updater.betaChannel(), &BetaChannel::joined);
    QSignalSpy failed(&updater.betaChannel(), &BetaChannel::error);
    QSignalSpy checked(&updater, &UpdateCheck::upToDate);
    QSignalSpy available(&updater, &UpdateCheck::updateAvailable);
    QSignalSpy checking(&updater, &UpdateCheck::checking);
    QSignalSpy manifests(&updater.betaChannel(), &BetaChannel::manifestReady);
    updater.joinBeta(code);
    QTRY_VERIFY_WITH_TIMEOUT(joined.count() || failed.count(), 60000);
    QCOMPARE(failed.count(), 0);
    QCOMPARE(joined.count(), 1);
    QVERIFY(updater.betaChannel().enabled());
    QTRY_COMPARE_WITH_TIMEOUT(checked.count(), 1, 60000);
    QTRY_COMPARE_WITH_TIMEOUT(manifests.count(), 1, 60000);
    QByteArray verified;
    QVERIFY(verifyUpdateManifest(manifests.first().first().toByteArray(), &verified));
    QCOMPARE(QJsonDocument::fromJson(verified).object()["channel"].toString(), QStringLiteral("beta"));
    QVERIFY(checking.count() >= 1);
    // 线上验收轮次只挂真实旧稳定包的签名清单，不发送虚假新版或下载安装包。
    QCOMPARE(available.count(), 0);
}

void TestUpdateCheck::resumeResponse_data()
{
    QTest::addColumn<int>("mode");
    QTest::newRow("正确续传") << 0;
    QTest::newRow("服务器忽略续传则覆盖") << 1;
    QTest::newRow("错误范围拒绝拼接并重试") << 2;
    QTest::newRow("哈希不符不得交给安装器") << 3;
    QTest::newRow("网络中断后保留并续传") << 4;
}

void TestUpdateCheck::resumeResponse()
{
    QFETCH(int, mode);
    QStandardPaths::setTestModeEnabled(true);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(directory.path());
    settings.setProxyType(ICoreSettings::ProxyType::ptNone);
    UpdateCheck updater(settings);
    updater.updateTimer.stop();
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const QByteArray payload("verified-package-contents-0123456789");
    const QString hash = QString::fromLatin1(QCryptographicHash::hash(payload, QCryptographicHash::Sha256).toHex());
    const QString url = QStringLiteral("http://127.0.0.1:%1/update.exe").arg(server.serverPort());
    const QString target = directory.filePath(QStringLiteral("update.exe"));
    updater.expectedSha256 = hash;
    if (mode != 4) {
        QFile part(target + ".part");
        QVERIFY(part.open(QIODevice::WriteOnly));
        QCOMPARE(part.write(payload.left(8)), qint64(8));
        part.close();
        QFile metadata(target + ".part.json");
        QVERIFY(metadata.open(QIODevice::WriteOnly));
        metadata.write(QJsonDocument(QJsonObject{{"url", url}, {"sha256", hash}}).toJson());
    }
    QList<QByteArray> requests;
    connect(&server, &QTcpServer::newConnection, &server, [&] {
        auto* socket = server.nextPendingConnection();
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
            QByteArray request = socket->property("request").toByteArray() + socket->readAll();
            socket->setProperty("request", request);
            if (!request.contains("\r\n\r\n") || socket->property("sent").toBool()) return;
            socket->setProperty("sent", true);
            requests << request;
            if (mode == 4 && requests.size() == 1) {
                socket->write("HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(payload.size())
                              + "\r\nConnection: close\r\n\r\n" + payload.left(8));
            } else if ((mode == 0 || mode == 2 || mode == 3 || mode == 4)
                       && request.toLower().contains("range: bytes=8-")) {
                const QByteArray start = mode == 2 ? "9" : "8";
                QByteArray body = payload.mid(8);
                if (mode == 3) body.fill('x');
                socket->write("HTTP/1.1 206 Partial Content\r\nContent-Range: bytes " + start + '-'
                              + QByteArray::number(payload.size() - 1) + '/' + QByteArray::number(payload.size())
                              + "\r\nContent-Length: " + QByteArray::number(body.size())
                              + "\r\nConnection: close\r\n\r\n" + body);
            } else {
                socket->write("HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(payload.size())
                              + "\r\nConnection: close\r\n\r\n" + payload);
            }
            socket->disconnectFromHost();
        });
    });
    QSignalSpy done(&updater, &UpdateCheck::downloadFinished);
    QSignalSpy failed(&updater, &UpdateCheck::downloadFailed);
    updater.downloadUpdate(url, target);
    QTRY_VERIFY_WITH_TIMEOUT(!done.isEmpty() || !failed.isEmpty(), 15000);
    if (mode == 3) {
        QCOMPARE(done.size(), 0);
        QCOMPARE(failed.size(), 1);
        QVERIFY(!QFile::exists(target));
    } else {
        QCOMPARE(failed.size(), 0);
        QCOMPARE(done.size(), 1);
        QFile file(target);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), payload);
        QVERIFY(!QFile::exists(target + ".part"));
        if (mode == 2 || mode == 4) QVERIFY(requests.size() >= 2);
        if (mode == 4) QVERIFY(requests.last().toLower().contains("range: bytes=8-"));
    }
}

void TestUpdateCheck::rollbackCandidateSelection()
{
    QTemporaryDir directory;
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(directory.path());
    UpdateCheck updater(settings);
    updater.updateTimer.stop();

    QString curVer = VersionInfo::gitDescribe();
    if (curVer.startsWith(QLatin1Char('v'))) curVer.remove(0, 1);
    const QString prevOldBuild = QStringLiteral("2025010101");
    const QString prevNewBuild = QStringLiteral("2025020201");
    const QString futureBuild = QString::number(qMax<qulonglong>(VersionInfo::buildId().toULongLong(), 2026120301ULL) + 5);

    const QJsonObject validPkg{
        {"fullUrl", "https://updates.example.invalid/qtox-old.exe"},
        {"fullHash", QString(64, QLatin1Char('c'))},
        {"installMode", "package"},
        {"updaterMin", "2609.26"}
    };
    const QJsonObject validPkgNewer{
        {"fullUrl", "https://updates.example.invalid/qtox-prev.exe"},
        {"fullHash", QString(64, QLatin1Char('d'))},
        {"installMode", "package"},
        {"updaterMin", "2609.26"}
    };
    const QJsonObject binaryProgramPkg{
        {"artifactType", "windows-program"},
        {"installMode", "replace"},
        {"fullUrl", "https://updates.example.invalid/qtox.exe"},
        {"fullHash", QString(64, QLatin1Char('e'))}
    };
    const QJsonObject httpPkg{
        {"fullUrl", "http://updates.example.invalid/insecure.exe"},
        {"fullHash", QString(64, QLatin1Char('f'))},
        {"installMode", "package"}
    };

    const QJsonObject validPlats{{"windows", validPkg}, {"windows-portable", validPkg},
        {"linux", validPkg}, {"linux-deb", validPkg}, {"linux-appimage", validPkg}};
    const QJsonObject validPlatsNewer{{"windows", validPkgNewer}, {"windows-portable", validPkgNewer},
        {"linux", validPkgNewer}, {"linux-deb", validPkgNewer}, {"linux-appimage", validPkgNewer}};
    const QJsonObject binPlats{{"windows", binaryProgramPkg}, {"windows-portable", binaryProgramPkg},
        {"linux", binaryProgramPkg}, {"linux-deb", binaryProgramPkg}, {"linux-appimage", binaryProgramPkg}};
    const QJsonObject httpPlats{{"windows", httpPkg}, {"windows-portable", httpPkg},
        {"linux", httpPkg}, {"linux-deb", httpPkg}, {"linux-appimage", httpPkg}};

    const QJsonArray releases{
        QJsonObject{{"version", "2001.01"}, {"build", prevOldBuild}, {"platforms", validPlats}},
        QJsonObject{{"version", "2401.01"}, {"build", prevOldBuild}, {"platforms", validPlats}},
        QJsonObject{{"version", "2501.01"}, {"build", prevNewBuild}, {"platforms", validPlatsNewer}},
        QJsonObject{{"version", "2502.01"}, {"build", "2025020301"}, {"binary_only", true}, {"platforms", validPlats}},
        QJsonObject{{"version", "2503.01"}, {"build", "2025020401"}, {"platforms", binPlats}},
        QJsonObject{{"version", "2504.01"}, {"build", "2025020501"}, {"platforms", httpPlats}},
        QJsonObject{{"version", "2999.01"}, {"build", futureBuild}, {"platforms", validPlats}},
    };
    const QJsonObject indexPayload{
        {"schema", 2},
        {"minRollbackSupported", "2401.01"},
        {"releases", releases}
    };

    const QList<UpdateRollbackCandidate> list =
        updater.processVerifiedRollbackCandidates(QJsonDocument(indexPayload).toJson());
    QCOMPARE(list.size(), 2);
    QCOMPARE(list.at(0).version, QStringLiteral("2501.01"));
    QCOMPARE(list.at(0).build, prevNewBuild);
    QCOMPARE(list.at(0).sha256, QString(64, QLatin1Char('d')));
    QCOMPARE(list.at(1).version, QStringLiteral("2401.01"));

    // 包含 previousReleases 的新版 manifest 不影响已有正常向上升级选择逻辑
    const QJsonObject forwardManifest{
        {"latest", "2999.01"},
        {"build", futureBuild},
        {"channel", "stable"},
        {"minRollbackSupported", "2401.01"},
        {"previousReleases", QJsonArray{QJsonObject{{"version", "2501.01"}, {"build", prevNewBuild}, {"platforms", validPlatsNewer}}}},
        {"releases", QJsonArray{QJsonObject{{"to", "2999.01"}, {"build", futureBuild}, {"platforms", validPlats}}}}
    };
    QSignalSpy available(&updater, &UpdateCheck::updateAvailable);
    updater.processVerifiedManifest(QJsonDocument(forwardManifest).toJson(), false);
    QCOMPARE(available.count(), 1);
    QCOMPARE(available.first().first().toString(), QStringLiteral("2999.01"));
}

void TestUpdateCheck::rollbackSkipsProblematicBuildUntilNewerFix()
{
    QTemporaryDir directory;
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(directory.path());

    QString curVer = VersionInfo::gitDescribe();
    if (curVer.startsWith(QLatin1Char('v'))) curVer.remove(0, 1);
    const QString problemBuild = VersionInfo::buildId();
    const QString newerBuild = QString::number(qMax<qulonglong>(problemBuild.toULongLong(), 2026120301ULL) + 10);

    {
        UpdateCheck updater(settings);
        updater.updateTimer.stop();
        updater.rollbackTargetVersion_ = QStringLiteral("2501.01");
        updater.rollbackTargetBuild_ = QStringLiteral("2025020201");
        updater.pendingRollback_ = true;
        updater.markRollbackApplied();
        QVERIFY(updater.isUpdateVersionSkipped(curVer, problemBuild, false));
        QVERIFY(!updater.isUpdateVersionSkipped(QStringLiteral("2999.02"), newerBuild, false));
    }

    // 模拟当前运行版已回退自一个更高的问题版本（2999.01/2026120901），重启加载状态
    UpdateCheck restored(settings);
    restored.updateTimer.stop();
    restored.skippedStableVersion_ = QStringLiteral("2999.01");
    restored.skippedStableBuild_ = QStringLiteral("2026120901");
    QVERIFY(restored.saveRollbackState());

    UpdateCheck reloaded(settings);
    reloaded.updateTimer.stop();
    QVERIFY(reloaded.isUpdateVersionSkipped(QStringLiteral("2999.01"), QStringLiteral("2026120901"), false));
    QVERIFY(!reloaded.isUpdateVersionSkipped(QStringLiteral("2999.02"), newerBuild, false));

    const QJsonObject pkg{
        {"fullUrl", "https://updates.example.invalid/fix.exe"},
        {"fullHash", QString(64, QLatin1Char('a'))},
        {"installMode", "package"},
        {"updaterMin", "2609.26"}
    };
    const QJsonObject plats{{"windows", pkg}, {"windows-portable", pkg},
        {"linux", pkg}, {"linux-deb", pkg}, {"linux-appimage", pkg}};

    // 线上仍是已回退放弃的 2999.01 时：后台静默检查跳过，手动检查仍允许更新
    const QJsonObject skippedManifest{
        {"latest", "2999.01"},
        {"build", "2026120901"},
        {"channel", "stable"},
        {"releases", QJsonArray{QJsonObject{{"to", "2999.01"}, {"build", "2026120901"}, {"platforms", plats}}}}
    };
    QSignalSpy suppressed(&reloaded, &UpdateCheck::updateAvailable);
    QSignalSpy quietUpToDate(&reloaded, &UpdateCheck::upToDate);
    reloaded.silentlyCheck = true;
    reloaded.processVerifiedManifest(QJsonDocument(skippedManifest).toJson(), false);
    QCOMPARE(suppressed.count(), 0);
    QCOMPARE(quietUpToDate.count(), 1);

    reloaded.silentlyCheck = false;
    reloaded.processVerifiedManifest(QJsonDocument(skippedManifest).toJson(), false);
    QCOMPARE(suppressed.count(), 1);

    // 当线上发布严格高于已跳过版本的修复版 2999.02 时，后台静默检查恢复通知
    const QJsonObject fixManifest{
        {"latest", "2999.02"},
        {"build", newerBuild},
        {"channel", "stable"},
        {"releases", QJsonArray{QJsonObject{{"to", "2999.02"}, {"build", newerBuild}, {"platforms", plats}}}}
    };
    reloaded.silentlyCheck = true;
    reloaded.processVerifiedManifest(QJsonDocument(fixManifest).toJson(), false);
    QCOMPARE(suppressed.count(), 2);
    QCOMPARE(suppressed.last().first().toString(), QStringLiteral("2999.02"));
}

void TestUpdateCheck::rollbackRejectsTamperedIndex()
{
    QTemporaryDir directory;
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(directory.path());
    UpdateCheck updater(settings);
    updater.updateTimer.stop();

    QSignalSpy unavailable(&updater, &UpdateCheck::rollbackUnavailable);
    QSignalSpy available(&updater, &UpdateCheck::rollbackOptionsAvailable);
    updater.processRollbackIndexResponse(QByteArrayLiteral("{\"schema\":2,\"payload\":\"e30=\",\"signature\":\"bad\"}"), false);
    QCOMPARE(available.count(), 0);
    QCOMPARE(unavailable.count(), 1);
}

void TestUpdateCheck::rollbackBackupSavesProfileData()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(directory.path());

    QFile toxFile(QDir(settings.getPaths().getSettingsDirPath()).filePath(QStringLiteral("testuser.tox")));
    QVERIFY(toxFile.open(QIODevice::WriteOnly));
    toxFile.write("tox-profile-data");
    toxFile.close();

    UpdateCheck updater(settings);
    updater.updateTimer.stop();
    QString err;
    QVERIFY2(updater.backupDataForRollback(&err), qPrintable(err));
    const QString dirName = QFileInfo(QDir::cleanPath(settings.getPaths().getSettingsDirPath())).fileName();
    QVERIFY(QFile::exists(QDir(updater.rollbackBackupDirectory()).filePath(dirName + QStringLiteral("/testuser.tox"))));
}

void TestUpdateCheck::rollbackLimitsToTwoDistinctVersions()
{
    QTemporaryDir directory;
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(directory.path());
    UpdateCheck updater(settings);
    updater.updateTimer.stop();

    const QJsonObject validPkg{
        {"fullUrl", "https://updates.example.invalid/qtox.exe"},
        {"fullHash", QString(64, QLatin1Char('a'))},
        {"installMode", "package"},
        {"updaterMin", "2609.26"}
    };
    auto makeEntry = [&](const QString& version, const QString& build, const QString& hashChar) {
        QJsonObject pkg = validPkg;
        pkg["fullHash"] = QString(64, hashChar.at(0));
        const QJsonObject plats{{"windows", pkg}, {"windows-portable", pkg},
            {"windows-x86", pkg}, {"linux", pkg}, {"linux-deb", pkg}, {"linux-appimage", pkg}};
        return QJsonObject{{"version", version}, {"build", build}, {"platforms", plats}};
    };

    updater.cachedPreviousReleases_ = updater.parseRollbackEntries(QJsonArray{
        makeEntry("2401.01", "2024010101", "a"),
        makeEntry("2501.01", "2025010101", "b"),
        makeEntry("2502.01", "2025020101", "c"),
        makeEntry("2502.01", "2025020102", "d"),
        makeEntry("2503.01", "2025030101", "e"),
        makeEntry("2503.01", "2025030102", "f"),
    }, QStringLiteral("2401.01"));

    QSignalSpy options(&updater, &UpdateCheck::rollbackOptionsAvailable);
    updater.processRollbackIndexResponse(QByteArray(), true);
    QCOMPARE(options.count(), 1);
    const auto list = options.first().first().value<QList<UpdateRollbackCandidate>>();
    QCOMPARE(list.size(), 2);
    QCOMPARE(list.at(0).version, QStringLiteral("2503.01"));
    QCOMPARE(list.at(0).build, QStringLiteral("2025030102"));
    QCOMPARE(list.at(1).version, QStringLiteral("2502.01"));
    QCOMPARE(list.at(1).build, QStringLiteral("2025020102"));
}

void TestUpdateCheck::multiRollbackPreservesHigherCeilingAndSuppressesPrompts()
{
    QTemporaryDir directory;
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(directory.path());

    UpdateCheck updater(settings);
    updater.updateTimer.stop();
    updater.skippedStableVersion_ = QStringLiteral("2999.05");
    updater.skippedStableBuild_ = QStringLiteral("2026121501");
    updater.rollbackTargetVersion_ = QStringLiteral("2501.01");
    updater.rollbackTargetBuild_ = QStringLiteral("2025010101");
    updater.pendingRollback_ = true;

    // 从更低的当前版本继续二次回退时，仍保留曾跳过的最高上限 2999.05
    updater.markRollbackApplied();
    QCOMPARE(updater.skippedStableVersion_, QStringLiteral("2999.05"));
    QCOMPARE(updater.skippedStableBuild_, QStringLiteral("2026121501"));

    const QJsonObject pkg{
        {"fullUrl", "https://updates.example.invalid/fix.exe"},
        {"fullHash", QString(64, QLatin1Char('a'))},
        {"installMode", "package"},
        {"updaterMin", "2609.26"}
    };
    const QJsonObject plats{{"windows", pkg}, {"windows-portable", pkg},
        {"windows-x86", pkg}, {"linux", pkg}, {"linux-deb", pkg}, {"linux-appimage", pkg}};
    const QJsonObject sameCeilingManifest{
        {"latest", "2999.05"},
        {"build", "2026121501"},
        {"channel", "stable"},
        {"releases", QJsonArray{QJsonObject{{"to", "2999.05"}, {"build", "2026121501"}, {"platforms", plats}}}}
    };
    QSignalSpy available(&updater, &UpdateCheck::updateAvailable);
    updater.silentlyCheck = false;
    updater.processVerifiedManifest(QJsonDocument(sameCeilingManifest).toJson(), false);
    QCOMPARE(available.count(), 1);
    QVERIFY(updater.isPendingUpdateSkipped());

    const QJsonObject newerManifest{
        {"latest", "2999.06"},
        {"build", "2026121601"},
        {"channel", "stable"},
        {"releases", QJsonArray{QJsonObject{{"to", "2999.06"}, {"build", "2026121601"}, {"platforms", plats}}}}
    };
    updater.processVerifiedManifest(QJsonDocument(newerManifest).toJson(), false);
    QCOMPARE(available.count(), 2);
    QVERIFY(!updater.isPendingUpdateSkipped());
}

void TestUpdateCheck::crossPlatformProgramAndDiffPatchSelection()
{
    QTemporaryDir runtimeRoot;
    QVERIFY(runtimeRoot.isValid());
    QDir rootDir(runtimeRoot.path());
    QVERIFY(rootDir.mkpath(QStringLiteral("lib")));
    QVERIFY(rootDir.mkpath(QStringLiteral("plugins/platforms")));
    QVERIFY(rootDir.mkpath(QStringLiteral("platforms")));

    auto writeAndHash = [](const QString& path, const QByteArray& content) {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly)) {
            return QString();
        }
        file.write(content);
        file.close();
        return UpdateArtifact::hashFile(path);
    };

    const QString x86CoreHash = writeAndHash(rootDir.filePath(QStringLiteral("libtoxcore.dll")), "x86-core");
    const QString x86PlatHash = writeAndHash(rootDir.filePath(QStringLiteral("platforms/qwindows.dll")), "x86-qt");
    const QString debCoreHash = writeAndHash(rootDir.filePath(QStringLiteral("lib/libtoxcore.so.2")), "deb-core");
    const QString debPlatHash = writeAndHash(rootDir.filePath(QStringLiteral("plugins/platforms/libqxcb.so")), "deb-qt");
    QVERIFY(!x86CoreHash.isEmpty() && !x86PlatHash.isEmpty() && !debCoreHash.isEmpty() && !debPlatHash.isEmpty());

    const QString baseHash = QString(64, QLatin1Char('1'));
    const QString fullHash = QString(64, QLatin1Char('2'));
    const QString patchHash = QString(64, QLatin1Char('3'));
    const QString futureBuild = QString::number(qMax<qulonglong>(VersionInfo::buildId().toULongLong(), 2026120401ULL) + 5);

    QTemporaryDir settingsDir;
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(settingsDir.path());

    // 1) Linux Debian 个人副本支持 linux-deb-program + .patch 增量包
    {
        UpdateCheck updater(settings);
        updater.updateTimer.stop();
        updater.platformOverride_ = QStringLiteral("linux-deb");
        updater.runtimeDirOverride_ = runtimeRoot.path();
        updater.installedExeHashOverride_ = baseHash;

        const QJsonObject debProgram{
            {"artifactType", "linux-deb-program"},
            {"installMode", "replace"},
            {"updaterMin", "2612.04"},
            {"fullUrl", "https://updates.example.invalid/qtox-deb"},
            {"fullHash", fullHash},
            {"diffUrl", "https://updates.example.invalid/qtox-deb.patch"},
            {"diffHash", patchHash},
            {"diffBaseHash", baseHash},
            {"baseExeHashes", QJsonArray{baseHash}},
            {"runtimeFiles", QJsonObject{
                {"lib/libtoxcore.so.2", debCoreHash},
                {"plugins/platforms/libqxcb.so", debPlatHash}
            }}
        };
        const QJsonObject payload{
            {"schema", 3},
            {"latest", "2999.01"},
            {"build", futureBuild},
            {"binaryOnly", true},
            {"channel", "stable"},
            {"releases", QJsonArray{QJsonObject{
                {"to", "2999.01"},
                {"build", futureBuild},
                {"platforms", QJsonObject{{"linux-deb", debProgram}}}
            }}}
        };
        QSignalSpy available(&updater, &UpdateCheck::updateAvailable);
        updater.processVerifiedManifest(QJsonDocument(payload).toJson(), false);
        QCOMPARE(available.count(), 1);
        QVERIFY(updater.isProgramUpdate());
        QVERIFY(updater.isDiffPatchUpdate());
        QCOMPARE(updater.expectedSha256, patchHash);
        QCOMPARE(updater.fallbackHash, fullHash);
        QCOMPARE(available.first().at(1).toUrl().toString(), QStringLiteral("https://updates.example.invalid/qtox-deb.patch"));
        QVERIFY(updater.programStillCompatible());
    }

    // 2) Windows 32 位支持 windows-x86-program（无 patch 时直接走全量单文件，库变动时被安全拦截）
    {
        UpdateCheck updater(settings);
        updater.updateTimer.stop();
        updater.platformOverride_ = QStringLiteral("windows-x86");
        updater.runtimeDirOverride_ = runtimeRoot.path();
        updater.installedExeHashOverride_ = baseHash;

        const QJsonObject x86Program{
            {"artifactType", "windows-x86-program"},
            {"installMode", "replace"},
            {"updaterMin", "2612.04"},
            {"fullUrl", "https://updates.example.invalid/qtox-x86.exe"},
            {"fullHash", fullHash},
            {"baseExeHashes", QJsonArray{baseHash}},
            {"runtimeFiles", QJsonObject{
                {"libtoxcore.dll", x86CoreHash},
                {"platforms/qwindows.dll", x86PlatHash}
            }}
        };
        const QJsonObject payload{
            {"schema", 3},
            {"latest", "2999.01"},
            {"build", futureBuild},
            {"binaryOnly", true},
            {"channel", "stable"},
            {"releases", QJsonArray{QJsonObject{
                {"to", "2999.01"},
                {"build", futureBuild},
                {"platforms", QJsonObject{{"windows-x86", x86Program}, {"windows-x86-portable", x86Program}}}
            }}}
        };
        QSignalSpy available(&updater, &UpdateCheck::updateAvailable);
        updater.processVerifiedManifest(QJsonDocument(payload).toJson(), false);
        QCOMPARE(available.count(), 1);
        QVERIFY(updater.isProgramUpdate());
        QVERIFY(!updater.isDiffPatchUpdate());
        QCOMPARE(updater.expectedSha256, fullHash);

        // 运行库一旦改动，programStillCompatible() 与再次检查都会安全拒绝
        QVERIFY(writeAndHash(rootDir.filePath(QStringLiteral("libtoxcore.dll")), "changed-x86-core") != x86CoreHash);
        QVERIFY(!updater.programStillCompatible());
        QSignalSpy blocked(&updater, &UpdateCheck::updateBlocked);
        updater.processVerifiedManifest(QJsonDocument(payload).toJson(), false);
        QCOMPARE(blocked.count(), 1);
    }
}

QTEST_MAIN(TestUpdateCheck)
#include "updatecheck_test.moc"
