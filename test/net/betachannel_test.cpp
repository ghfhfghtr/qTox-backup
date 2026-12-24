/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/net/betachannel.h"
#include "src/persistence/settings.h"
#include "src/widget/tool/messageboxmanager.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>

class TestBetaChannel : public QObject
{
    Q_OBJECT
private slots:
    void joinedStatePersistsWithoutSavingCode();
    void manifestFailures_data();
    void manifestFailures();
    void malformedCodeDoesNotSendRequest();
    void cancelDoesNotChangeEligibility();
};

void TestBetaChannel::cancelDoesNotChangeEligibility()
{
    QTemporaryDir directory;
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(directory.path());
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    BetaChannel beta(settings);
    beta.service = QUrl(QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort()));
    beta.network.setProxy(QNetworkProxy::NoProxy);
    beta.token = QString(64, QChar('a'));
    beta.pending = true;
    QSignalSpy state(&beta, &BetaChannel::stateChanged);
    QSignalSpy manifests(&beta, &BetaChannel::manifestReady);
    beta.request("manifest");
    beta.cancelPending();
    QTest::qWait(30);
    QVERIFY(!beta.busy());
    QVERIFY(beta.enabled());
    QCOMPARE(state.count(), 0);
    QCOMPARE(manifests.count(), 0);
}

void TestBetaChannel::joinedStatePersistsWithoutSavingCode()
{
    QTemporaryDir directory;
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(directory.path());
    settings.setProxyType(ICoreSettings::ProxyType::ptNone);
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    connect(&server, &QTcpServer::newConnection, &server, [&] {
        auto* socket = server.nextPendingConnection();
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        connect(socket, &QTcpSocket::readyRead, socket, [socket] {
            const auto request = socket->readAll();
            if (!request.contains("\r\n\r\n")) return;
            const QByteArray body = QJsonDocument(QJsonObject{{"token", QString(64, QChar('a'))},
                {"campaign", QStringLiteral("持续修复")}}).toJson();
            socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " + QByteArray::number(body.size())
                + "\r\n\r\n" + body);
            socket->disconnectFromHost();
        });
    });
    QString device;
    {
        BetaChannel beta(settings);
        beta.service = QUrl(QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort()));
        beta.network.setProxy(QNetworkProxy::NoProxy);
        beta.pending = true;
        QSignalSpy joined(&beta, &BetaChannel::joined);
        beta.request("join", "12345678");
        QTRY_COMPARE(joined.count(), 1);
        QVERIFY(beta.enabled());
        device = beta.device;
        QFile file(beta.preferencesPath);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(!QJsonDocument::fromJson(file.readAll()).object().contains("code"));
    }
    BetaChannel restarted(settings);
    QVERIFY(restarted.enabled());
    QCOMPARE(restarted.device, device);
    QCOMPARE(restarted.campaignName(), QStringLiteral("持续修复"));
    restarted.leave();
    QVERIFY(!restarted.enabled());
    BetaChannel stable(settings);
    QVERIFY(!stable.enabled());
}

void TestBetaChannel::manifestFailures_data()
{
    QTest::addColumn<int>("status");
    QTest::addColumn<bool>("retain");
    QTest::newRow("撤销资格") << 403 << false;
    QTest::newRow("过期凭据") << 401 << false;
    QTest::newRow("暂时故障") << 503 << true;
    QTest::newRow("尚未发布内测包") << 404 << true;
    QTest::newRow("不跟随携带凭据的重定向") << 302 << true;
}

void TestBetaChannel::manifestFailures()
{
    QFETCH(int, status); QFETCH(bool, retain);
    QTemporaryDir directory;
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(directory.path());
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    int requests = 0;
    connect(&server, &QTcpServer::newConnection, &server, [&] {
        auto* socket = server.nextPendingConnection();
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
            if (!socket->readAll().contains("\r\n\r\n")) return;
            requests++;
            socket->write("HTTP/1.1 " + QByteArray::number(status) + " Result\r\nLocation: http://127.0.0.1:1/forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
            socket->disconnectFromHost();
        });
    });
    BetaChannel beta(settings);
    beta.service = QUrl(QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort()));
    beta.network.setProxy(QNetworkProxy::NoProxy);
    beta.token = QString(64, QChar('a'));
    beta.pending = true;
    QSignalSpy unavailable(&beta, &BetaChannel::unavailable);
    beta.request("manifest");
    QTRY_COMPARE(unavailable.count(), 1);
    QCOMPARE(beta.enabled(), retain);
    QCOMPARE(requests, 1);
}

void TestBetaChannel::malformedCodeDoesNotSendRequest()
{
    QTemporaryDir directory;
    MessageBoxManager messages(nullptr);
    Settings settings(messages, Paths::Portable::Portable);
    settings.getPaths().setPortablePath(directory.path());
    BetaChannel beta(settings);
    QSignalSpy errors(&beta, &BetaChannel::error);
    for (const QString& value : {QString("1234567"), QString("123456789"), QString("abcdefgh"), QString("1234 567")}) beta.join(value);
    QCOMPARE(errors.count(), 4);
    QVERIFY(!beta.enabled());
    QVERIFY(!beta.busy());
}

QTEST_MAIN(TestBetaChannel)
#include "betachannel_test.moc"
