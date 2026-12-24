/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2018-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "src/net/bootstrapnodeupdater.h"
#include "src/persistence/paths.h"

#include <QNetworkProxy>
#include <QFile>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QSignalSpy>
#include <QNetworkAccessManager>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QThreadPool>
#include <QtTest/QtTest>

// Needed to make this type known to Qt
Q_DECLARE_METATYPE(QList<DhtServer>)

class TestBootstrapNodesUpdater : public QObject
{
    Q_OBJECT
public:
    TestBootstrapNodesUpdater();
private slots:
    void testHttpResponse();
    void testLocal();
    void constructionDoesNotInitializeNetworkBackend();
};

TestBootstrapNodesUpdater::TestBootstrapNodesUpdater()
{
    if (qgetenv("HOME").isEmpty()) {
        qputenv("HOME", qgetenv("TEST_TMPDIR").append("/home"));
    }

    qRegisterMetaType<QList<DhtServer>>("QList<DhtServer>");
    // Contains the builtin nodes list
    Q_INIT_RESOURCE(res);
}

void TestBootstrapNodesUpdater::testHttpResponse()
{
    const QNetworkProxy proxy{QNetworkProxy::ProxyType::NoProxy};
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    Paths paths{Paths::Portable::Portable};
    paths.setPortablePath(temporary.path());
    QFile fixture(QStringLiteral(":/conf/nodes.json"));
    QVERIFY(fixture.open(QIODevice::ReadOnly));
    const QByteArray payload = fixture.readAll();
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    connect(&server, &QTcpServer::newConnection, &server, [&] {
        auto* socket = server.nextPendingConnection();
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        connect(socket, &QTcpSocket::readyRead, socket, [socket, payload] {
            socket->readAll();
            if (socket->property("sent").toBool()) return;
            socket->setProperty("sent", true);
            socket->write("HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(payload.size())
                          + "\r\nConnection: close\r\n\r\n" + payload);
            socket->disconnectFromHost();
        });
    });
    const QUrl source(QStringLiteral("http://127.0.0.1:%1/json").arg(server.serverPort()));
    BootstrapNodeUpdater updater{proxy, paths, nullptr, source};
    QSignalSpy spy(&updater, &BootstrapNodeUpdater::availableBootstrapNodes);

    updater.requestBootstrapNodes();

    QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 10000);
    QCOMPARE(spy.count(), 1); // make sure the signal was emitted exactly one time
    auto result = qvariant_cast<QList<DhtServer>>(spy.at(0).at(0));
    QVERIFY(!result.empty()); // HTTP 响应必须真实解析出节点
    QCOMPARE(result.size(), BootstrapNodeUpdater::loadDefaultBootstrapNodes().size());
    QCOMPARE(updater.findChildren<QNetworkAccessManager*>().size(), 1);
    updater.requestBootstrapNodes();
    QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 2, 10000);
    QTest::qWait(50);
    QCOMPARE(spy.count(), 2); // 多次请求不可重复连接完成信号。
    QCOMPARE(updater.findChildren<QNetworkAccessManager*>().size(), 1);
}

void TestBootstrapNodesUpdater::testLocal()
{
    const QList<DhtServer> defaultNodes = BootstrapNodeUpdater::loadDefaultBootstrapNodes();
    QVERIFY(!defaultNodes.empty());
}

void TestBootstrapNodesUpdater::constructionDoesNotInitializeNetworkBackend()
{
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    Paths paths{Paths::Portable::Portable};
    paths.setPortablePath(temporary.path());
    QElapsedTimer timer; timer.start();
    {
        BootstrapNodeUpdater updater{QNetworkProxy(QNetworkProxy::NoProxy), paths};
        QVERIFY2(timer.elapsed() < 500, "Creating a node provider must not initialize the network backend");
        QVERIFY(updater.findChildren<QNetworkAccessManager*>().isEmpty());
        QVERIFY(!updater.getBootstrapNodes().isEmpty());
        updater.setProxy(QNetworkProxy(QNetworkProxy::Socks5Proxy, QStringLiteral("127.0.0.1"), 9050));
        QVERIFY(updater.findChildren<QNetworkAccessManager*>().isEmpty());
    }
    // 销毁服务后后台示例任务仍安全完成，不捕获已销毁的服务或 Paths。
    QVERIFY(QThreadPool::globalInstance()->waitForDone(5000));
    QFile example(paths.getExampleNodesFilePath());
    QVERIFY(example.open(QIODevice::ReadOnly));
    QVERIFY(QJsonDocument::fromJson(example.readAll()).isObject());
}

QTEST_MAIN(TestBootstrapNodesUpdater)
#include "bsu_test.moc"
