/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/core/corefile.h"
#include "src/core/core.h"
#include "mock/mockbootstraplistgenerator.h"
#include "mock/mockcoresettings.h"
#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QUuid>
#include <QtTest/QtTest>

class TestCoreFile : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void cleanup();
    void avatarsNeverEnterResumeCache();
    void cancelIncludesGroupFriendRoutes();
    void legacyCachePreservesNamedFiles();
    void missingSourceDoesNotSendAnOffer();
    void resumeRejectsWrongIdAndPartialLength();
    void realAvatarsStaySilentAndSmallFilesStillTransfer();
};

void TestCoreFile::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setApplicationName("qtox-avatar-file-test-" + QUuid::createUuid().toString(QUuid::Id128));
    QVERIFY(QDir().mkpath(QFileInfo(CoreFile::pendingTransfersPath()).absolutePath()));
    qRegisterMetaType<ToxFile>();
    qRegisterMetaType<ToxPk>();
}

void TestCoreFile::cleanup()
{
    QFile::remove(CoreFile::pendingTransfersPath());
}

void TestCoreFile::cancelIncludesGroupFriendRoutes()
{
    Tox_Err_New error;
    std::unique_ptr<Tox,decltype(&tox_kill)> toxInstance(tox_new(nullptr,&error),tox_kill);
    QVERIFY(toxInstance);QCOMPARE(error,TOX_ERR_NEW_OK);
    QRecursiveMutex mutex;
    CoreFile files(toxInstance.get(),mutex);
    ToxFile group(4,"voice_test.opus",{},100,ToxFile::RECEIVING);
    group.fileNum=123;group.resumeFileId=QByteArray(32,'v');
    files.addConferenceFile(4,123,group);
    ToxFile route(9,1,"voice_test.opus",{},100,ToxFile::RECEIVING);
    route.isConference=true;route.conferenceId=4;route.resumeFileId=group.resumeFileId;
    files.addFile(1,9,route);
    auto other=group;other.conferenceId=5;
    files.addConferenceFile(5,123,other);
    QSignalSpy cancelled(&files,&CoreFile::fileTransferCancelled);
    QSignalSpy groupCancelled(&files,&CoreFile::conferenceFileTransferCancelled);
    files.cancelFileTransfer(route);
    QCOMPARE(cancelled.count(),1);QCOMPARE(groupCancelled.count(),1);
    QVERIFY(files.fileMap.isEmpty());
    QVERIFY(!files.findConferenceFile(4,123,false));
    QVERIFY(files.findConferenceFile(5,123,false));
}

void TestCoreFile::avatarsNeverEnterResumeCache()
{
    QRecursiveMutex mutex;
    CoreFile files(nullptr, mutex);
    QTemporaryFile source;
    QVERIFY(source.open());
    QCOMPARE(source.write(QByteArray(5120, 'x')), qint64(5120));
    source.close();
    ToxFile normal(1, 0, "normal.bin", source.fileName(), 5120, ToxFile::SENDING);
    normal.status = ToxFile::TRANSMITTING;
    ToxFile avatar(2, 0, {}, {}, 5120, ToxFile::SENDING);
    avatar.fileKind = TOX_FILE_KIND_AVATAR;
    avatar.status = ToxFile::TRANSMITTING;
    files.addFile(0, 1, normal);
    files.addFile(0, 2, avatar);
    files.savePendingTransfers();
    QFile saved(CoreFile::pendingTransfersPath());
    QVERIFY(saved.open(QIODevice::ReadOnly));
    const auto records = QJsonDocument::fromJson(saved.readAll()).array();
    saved.close();
    QCOMPARE(records.size(), 1);
    QCOMPARE(records.first().toObject()["fileName"].toString(), QString("normal.bin"));
    QCOMPARE(records.first().toObject()["fileKind"].toInt(), int(TOX_FILE_KIND_DATA));
    files.onConnectionStatusChanged(0, Status::Status::Offline);
    QCOMPARE(files.fileMap.size(), 1);
    QCOMPARE(files.findFile(0, 1)->status, ToxFile::BROKEN);
    avatar.status = ToxFile::BROKEN;
    files.addFile(0, 2, avatar);
    files.resumeFileSend(0, 2); // 不得调用 tox_file_send 将头像转换成普通文件。
    QCOMPARE(files.fileMap.size(), 1);
}

void TestCoreFile::legacyCachePreservesNamedFiles()
{
    QTemporaryFile source;
    QVERIFY(source.open());
    const QByteArray contents(5120, 'p');
    QCOMPARE(source.write(contents), qint64(contents.size()));
    source.close();
    QJsonObject legacy{{"direction", int(ToxFile::SENDING)}, {"friendId", 0},
                       {"fileName", ""}, {"filePath", ""}, {"fileSize", 5120}, {"bytesSent", 0}};
    QJsonObject typed = legacy;
    typed["fileKind"] = int(TOX_FILE_KIND_AVATAR);
    typed["fileName"] = "avatar.png";
    typed["filePath"] = source.fileName();
    QJsonObject send = legacy;
    send["fileName"] = "real-5kb.bin";
    send["filePath"] = source.fileName();
    send["bytesSent"] = 128;
    QJsonObject receive = send;
    receive["direction"] = int(ToxFile::RECEIVING);
    receive["fileName"] = "received.bin";
    QFile saved(CoreFile::pendingTransfersPath());
    QVERIFY(saved.open(QIODevice::WriteOnly));
    saved.write(QJsonDocument(QJsonArray{legacy, typed, send, receive}).toJson());
    saved.close();
    QRecursiveMutex mutex;
    CoreFile files(nullptr, mutex);
    QSignalSpy restored(&files, &CoreFile::fileTransferBrokenUnbroken);
    files.loadPendingTransfers();
    QCOMPARE(files.fileMap.size(), 2);
    QCOMPARE(restored.count(), 2);
    for (const auto& file : files.fileMap) {
        QVERIFY(file.canResume());
        QCOMPARE(file.fileKind, uint8_t(TOX_FILE_KIND_DATA));
        QCOMPARE(file.progress.getBytesSent(), uint64_t(128));
    }
    QVERIFY(source.open());
    QCOMPARE(source.readAll(), contents); // 清缓存不能删除或改写真实附件。
}

void TestCoreFile::missingSourceDoesNotSendAnOffer()
{
    QTemporaryDir directory;
    QRecursiveMutex mutex;
    CoreFile files(nullptr, mutex);
    ToxFile missing(1, 0, "missing.bin", directory.filePath("missing.bin"), 5120, ToxFile::SENDING);
    missing.status = ToxFile::BROKEN;
    files.addFile(0, 1, missing);
    QSignalSpy changed(&files, &CoreFile::fileTransferInfo);
    files.resumeFileSend(0, 1); // 无文件内容时必须在调用底层发送前退出。
    QCOMPARE(changed.count(), 0);
    QCOMPARE(files.findFile(0, 1)->status, ToxFile::BROKEN);
}

void TestCoreFile::resumeRejectsWrongIdAndPartialLength()
{
    QTemporaryDir directory;
    const QString path = directory.filePath(QStringLiteral("partial.bin"));
    QFile partial(path);
    QVERIFY(partial.open(QIODevice::WriteOnly));
    QCOMPARE(partial.write("old", 3), qint64(3));
    partial.close();
    QRecursiveMutex mutex;
    CoreFile files(nullptr, mutex);
    ToxFile oldFile(1, 0, "same.bin", path, 8, ToxFile::RECEIVING);
    oldFile.status = ToxFile::BROKEN;
    oldFile.progress.addSample(2);
    oldFile.resumeFileId = QByteArray(32, 'a');
    ToxFile offered(2, 0, "same.bin", {}, 8, ToxFile::RECEIVING);
    offered.resumeFileId = QByteArray(32, 'b');
    files.addFile(0, 1, oldFile);
    files.addFile(0, 2, offered);
    QVERIFY(!files.tryAutoResumeRecv(0, 2, "same.bin", 8));
    QVERIFY(files.findFile(0, 1));
    files.findFile(0, 2)->resumeFileId = oldFile.resumeFileId;
    QVERIFY(!files.tryAutoResumeRecv(0, 2, "same.bin", 8));
    QVERIFY(files.findFile(0, 1));
    QVERIFY(partial.open(QIODevice::ReadOnly));
    QCOMPARE(partial.readAll(), QByteArray("old"));
}

void TestCoreFile::realAvatarsStaySilentAndSmallFilesStillTransfer()
{
    MockSettings settings;
    settings.setProxyType(ICoreSettings::ProxyType::ptNone);
    settings.setProxyAddr({});
    settings.setProxyPort(0);
    MockBootstrapListGenerator leftNodes, rightNodes;
    auto [left, leftError] = Core::makeToxCore({}, settings, leftNodes);
    auto [right, rightError] = Core::makeToxCore({}, settings, rightNodes);
    QCOMPARE(leftError, Core::ToxCoreErrors::OK);
    QCOMPARE(rightError, Core::ToxCoreErrors::OK);
    QVERIFY(left && right);
    Tox_Err_Friend_Add error;
    const auto rightPk = right->getSelfPublicKey().getByteArray();
    const auto leftPk = left->getSelfPublicKey().getByteArray();
    const auto toRight = tox_friend_add_norequest(left->getTox(), reinterpret_cast<const uint8_t*>(rightPk.constData()), &error);
    QCOMPARE(error, TOX_ERR_FRIEND_ADD_OK);
    const auto toLeft = tox_friend_add_norequest(right->getTox(), reinterpret_cast<const uint8_t*>(leftPk.constData()), &error);
    QCOMPARE(error, TOX_ERR_FRIEND_ADD_OK);
    leftNodes.setBootstrapNodes(MockBootstrapListGenerator::makeListFromSelf(*right));
    rightNodes.setBootstrapNodes(MockBootstrapListGenerator::makeListFromSelf(*left));
    left->start(); right->start();
    QTRY_VERIFY_WITH_TIMEOUT(left->isFriendOnline(toRight) && right->isFriendOnline(toLeft), 30000);
    auto* leftFiles = left->getCoreFile();
    auto* rightFiles = right->getCoreFile();
    QSignalSpy leftAvatar(left.get(), &Core::friendAvatarChanged);
    QSignalSpy rightAvatar(right.get(), &Core::friendAvatarChanged);
    QSignalSpy leftCards(leftFiles, &CoreFile::fileReceiveRequested);
    QSignalSpy rightCards(rightFiles, &CoreFile::fileReceiveRequested);
    QSignalSpy leftInfo(leftFiles, &CoreFile::fileTransferInfo);
    QSignalSpy rightInfo(rightFiles, &CoreFile::fileTransferInfo);
    QTemporaryDir received;
    QObject intake;
    connect(left.get(), &Core::fileAvatarOfferReceived, &intake,
        [leftFiles](uint32_t peer, uint32_t id, const QByteArray&, uint64_t size) { leftFiles->handleAvatarOffer(peer, id, true, size); });
    connect(right.get(), &Core::fileAvatarOfferReceived, &intake,
        [rightFiles](uint32_t peer, uint32_t id, const QByteArray&, uint64_t size) { rightFiles->handleAvatarOffer(peer, id, true, size); });
    QImage image(32, 32, QImage::Format_ARGB32);
    image.fill(Qt::green);
    QByteArray png;
    QBuffer buffer(&png);
    QVERIFY(buffer.open(QIODevice::WriteOnly));
    QVERIFY(image.save(&buffer, "PNG"));
    buffer.close();
    QVERIFY(png.size() < 5120);
    png.append(QByteArray(5120 - png.size(), '\0'));
    for (int cycle = 0; cycle < 3; ++cycle) {
        QVERIFY(leftFiles->sendAvatarFile(toRight, png));
        QVERIFY(rightFiles->sendAvatarFile(toLeft, png));
        QTRY_COMPARE_WITH_TIMEOUT(leftAvatar.count(), cycle + 1, 10000);
        QTRY_COMPARE_WITH_TIMEOUT(rightAvatar.count(), cycle + 1, 10000);
        QCOMPARE(leftAvatar.last().at(1).toByteArray(), png);
        QCOMPARE(rightAvatar.last().at(1).toByteArray(), png);
        QCOMPARE(leftCards.count(), 0);
        QCOMPARE(rightCards.count(), 0);
        QCOMPARE(leftInfo.count(), 0);
        QCOMPARE(rightInfo.count(), 0);
    }
    // 模拟旧端把头像误标成无名 DATA，新端不得接收为文件消息。
    Tox_Err_File_Send sendError;
    {
        const QMutexLocker<QRecursiveMutex> guard(leftFiles->coreLoopLock);
        tox_file_send(left->getTox(), toRight, TOX_FILE_KIND_DATA, 5120, nullptr, nullptr, 0, &sendError);
    }
    QCOMPARE(sendError, TOX_ERR_FILE_SEND_OK);
    QTest::qWait(400);
    QCOMPARE(rightCards.count(), 0);
    const QString destination = received.filePath("real-5kb.bin");
    connect(rightFiles, &CoreFile::fileReceiveRequested, &intake,
        [rightFiles, destination](const ToxFile& file) { rightFiles->acceptFileRecvRequest(file.friendId, file.fileNum, destination); });
    QTemporaryFile normal;
    QVERIFY(normal.open());
    const QByteArray contents(5120, 'f');
    QCOMPARE(normal.write(contents), qint64(contents.size()));
    normal.close();
    QSignalSpy completed(rightFiles, &CoreFile::fileTransferFinished);
    leftFiles->sendFile(toRight, "real-5kb.bin", normal.fileName(), contents.size());
    QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 10000);
    QCOMPARE(rightCards.count(), 1);
    QFile actual(destination);
    QVERIFY(actual.open(QIODevice::ReadOnly));
    QCOMPARE(actual.readAll(), contents);
    actual.close();

    // 真实普通文件仍能从磁盘已有的部分继续收完，不重复创建接收卡片。
    const QString resumedPath = received.filePath("resumed-5kb.bin");
    QFile partial(resumedPath);
    QVERIFY(partial.open(QIODevice::WriteOnly));
    QCOMPARE(partial.write(contents.left(1024)), qint64(1024));
    partial.close();
    ToxFile outgoing(UINT32_MAX - 2, toRight, "resumed-5kb.bin", normal.fileName(), contents.size(), ToxFile::SENDING);
    outgoing.status = ToxFile::BROKEN;
    outgoing.progress.addSample(1024);
    ToxFile incoming(UINT32_MAX - 1, toLeft, "resumed-5kb.bin", resumedPath, contents.size(), ToxFile::RECEIVING);
    incoming.status = ToxFile::BROKEN;
    incoming.progress.addSample(1024);
    rightFiles->addFile(toLeft, incoming.fileNum, incoming);
    leftFiles->addFile(toRight, outgoing.fileNum, outgoing);
    leftFiles->resumeFileSend(toRight, outgoing.fileNum);
    QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 2, 10000);
    QCOMPARE(rightCards.count(), 1);
    QVERIFY(partial.open(QIODevice::ReadOnly));
    QCOMPARE(partial.readAll(), contents);
}

QTEST_MAIN(TestCoreFile)
#include "corefile_test.moc"
