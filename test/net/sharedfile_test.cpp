/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "src/core/sharedfilemanager.h"
#include "src/core/toxpk.h"
#include "src/net/sharedfileprotocol.h"
#include "src/persistence/paths.h"
#include "src/persistence/settings.h"
#include "src/widget/tool/imessageboxmanager.h"

#include <QDir>
#include <QFile>
#include <QPointer>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

namespace {
class MockMessages final : public IMessageBoxManager
{
public:
    void showInfo(const QString&, const QString&) override {}
    void showWarning(const QString&, const QString&) override {}
    void showError(const QString&, const QString&) override {}
    bool askQuestion(const QString&, const QString&, bool, bool, bool) override { return true; }
    bool askQuestion(const QString&, const QString&, const QString&, const QString&, bool, bool) override
    {
        return true;
    }
    void confirmExecutableOpen(const QFileInfo&) override {}
};
} // namespace

class TestSharedFile : public QObject
{
    Q_OBJECT
private slots:
    void protocolRoundTripAndSandbox();
    void managerLoopbackPermissionsAndListing();
};

void TestSharedFile::protocolRoundTripAndSandbox()
{
    using namespace SharedFile;

    QByteArray otherProto;
    otherProto.append(static_cast<char>(0xBD));
    otherProto.append("QTRC1\x01");
    QVERIFY(!isSharedFilePacket(otherProto));

    Capabilities cap;
    cap.enabled = true;
    cap.allowUploads = true;
    cap.roots.append({QStringLiteral("root1"), QStringLiteral("共享资料"), true, true});
    const auto capDec = decodeCapability(encodeCapability(cap));
    QVERIFY(capDec.has_value());
    QCOMPARE(capDec->enabled, true);
    QCOMPARE(capDec->allowUploads, true);
    QCOMPARE(capDec->roots.size(), 1);
    QCOMPARE(capDec->roots.first().alias, QStringLiteral("共享资料"));
    QCOMPARE(capDec->roots.first().requiresPasscode, true);

    ListDirResp resp;
    resp.requestId = 42;
    resp.accepted = true;
    resp.totalPages = 2;
    resp.pageIndex = 0;
    resp.entries.append({QStringLiteral("movie.mp4"), false, 1048576, 1700000000});
    resp.entries.append({QStringLiteral("archive.zip"), false, 204800, 1700000100});
    const auto respDec = decodeListDirResp(encodeListDirResp(resp));
    QVERIFY(respDec.has_value());
    QCOMPARE(respDec->requestId, 42u);
    QCOMPARE(respDec->entries.size(), 2);
    QCOMPARE(respDec->entries.at(0).name, QStringLiteral("movie.mp4"));

    UploadReq uploadReq;
    uploadReq.requestId = 83;
    uploadReq.fileSize = 4096;
    uploadReq.shareId = QStringLiteral("root1");
    uploadReq.targetRelPath = QStringLiteral("资料/2026");
    uploadReq.fileName = QStringLiteral("报告.pdf");
    uploadReq.passcode = QStringLiteral("1234");
    const auto uploadReqDec = decodeUploadReq(encodeUploadReq(uploadReq));
    QVERIFY(uploadReqDec.has_value());
    QCOMPARE(uploadReqDec->requestId, uploadReq.requestId);
    QCOMPARE(uploadReqDec->fileSize, uploadReq.fileSize);
    QCOMPARE(uploadReqDec->targetRelPath, uploadReq.targetRelPath);
    QCOMPARE(uploadReqDec->fileName, uploadReq.fileName);

    UploadAck uploadAck;
    uploadAck.requestId = uploadReq.requestId;
    uploadAck.accepted = true;
    uploadAck.fileSize = uploadReq.fileSize;
    uploadAck.fileName = uploadReq.fileName;
    uploadAck.transferName = QStringLiteral("qtox-upload-unique");
    const auto uploadAckDec = decodeUploadAck(encodeUploadAck(uploadAck));
    QVERIFY(uploadAckDec.has_value());
    QCOMPARE(uploadAckDec->accepted, true);
    QCOMPARE(uploadAckDec->transferName, uploadAck.transferName);

    QTemporaryDir tempRoot;
    QVERIFY(tempRoot.isValid());
    QDir rootDir(tempRoot.path());
    QVERIFY(rootDir.mkpath(QStringLiteral("sub")));
    {
        QFile f(rootDir.filePath(QStringLiteral("sub/demo.zip")));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("zipdata");
    }
    {
        QFile secret(rootDir.filePath(QStringLiteral("qtox.ini")));
        QVERIFY(secret.open(QIODevice::WriteOnly));
        secret.write("secret");
    }
    QVERIFY(!resolveSafePath(tempRoot.path(), QStringLiteral("sub/demo.zip")).isEmpty());
    QVERIFY(resolveSafePath(tempRoot.path(), QStringLiteral("../outside")).isEmpty());
    QVERIFY(resolveSafePath(tempRoot.path(), QStringLiteral("sub/../../outside")).isEmpty());
    QVERIFY(resolveSafePath(tempRoot.path(), QStringLiteral("C:/Windows")).isEmpty());
    QVERIFY(resolveSafePath(tempRoot.path(), QStringLiteral("qtox.ini")).isEmpty());
}

void TestSharedFile::managerLoopbackPermissionsAndListing()
{
    QTemporaryDir dirHost;
    QTemporaryDir dirClient;
    QTemporaryDir shareDir;
    QVERIFY(dirHost.isValid());
    QVERIFY(dirClient.isValid());
    QVERIFY(shareDir.isValid());

    {
        QFile f1(QDir(shareDir.path()).filePath(QStringLiteral("video.mp4")));
        QVERIFY(f1.open(QIODevice::WriteOnly));
        f1.write("mp4");
        QFile f2(QDir(shareDir.path()).filePath(QStringLiteral("pack.7z")));
        QVERIFY(f2.open(QIODevice::WriteOnly));
        f2.write("7z");
    }

    MockMessages msgs;
    auto hostSettings = std::make_unique<Settings>(msgs, Paths::Portable::Portable);
    hostSettings->getPaths().setPortablePath(dirHost.path());
    auto clientSettings = std::make_unique<Settings>(msgs, Paths::Portable::Portable);
    clientSettings->getPaths().setPortablePath(dirClient.path());

    const ToxPk clientPk(QByteArray(ToxPk::size, 'a'));
    const ToxPk hostPk(QByteArray(ToxPk::size, 'b'));
    constexpr uint32_t kClientIdOnHost = 10;
    constexpr uint32_t kHostIdOnClient = 20;

    auto hostMgr = std::make_unique<SharedFileManager>(*hostSettings);
    auto clientMgr = std::make_unique<SharedFileManager>(*clientSettings);
    const QPointer<SharedFileManager> hostPtr(hostMgr.get());
    const QPointer<SharedFileManager> clientPtr(clientMgr.get());

    hostMgr->setPacketSender([clientPtr, kHostIdOnClient](uint32_t, const QByteArray& pkt) {
        QTimer::singleShot(0, clientPtr.data(), [clientPtr, kHostIdOnClient, pkt] {
            if (clientPtr) {
                clientPtr->handleIncomingPacket(kHostIdOnClient, pkt);
            }
        });
        return true;
    });
    clientMgr->setPacketSender([hostPtr, kClientIdOnHost](uint32_t, const QByteArray& pkt) {
        QTimer::singleShot(0, hostPtr.data(), [hostPtr, kClientIdOnHost, pkt] {
            if (hostPtr) {
                hostPtr->handleIncomingPacket(kClientIdOnHost, pkt);
            }
        });
        return true;
    });

    hostSettings->setSharedCabinetEntries(
        {{QStringLiteral("s1"), QStringLiteral("共享盘"), shareDir.path(), QStringLiteral("8888")}});
    hostMgr->setFriendOnline(kClientIdOnHost, clientPk, true);
    clientMgr->setFriendOnline(kHostIdOnClient, hostPk, true);
    QTest::qWait(40);
    QCOMPARE(clientMgr->availablePeers().size(), 0); // 默认关闭

    hostSettings->setSharedCabinetEnabled(true);
    hostSettings->setSharedCabinetAllowed(clientPk, true);
    QTest::qWait(40);
    QCOMPARE(clientMgr->availablePeers().size(), 1);
    QCOMPARE(clientMgr->peerState(kHostIdOnClient).remoteUploadEnabled, false);
    hostSettings->setSharedCabinetAllowUploads(true);
    QTest::qWait(40);
    QCOMPARE(clientMgr->peerState(kHostIdOnClient).remoteUploadEnabled, true);
    hostSettings->setSharedCabinetAllowUploads(false);
    QTest::qWait(40);
    QCOMPARE(clientMgr->peerState(kHostIdOnClient).remoteUploadEnabled, false);

    QSignalSpy listSpy(clientMgr.get(), &SharedFileManager::directoryListed);
    clientMgr->requestDirectory(kHostIdOnClient, QStringLiteral("s1"), QString(), QStringLiteral("wrong"));
    QTest::qWait(40);
    QCOMPARE(listSpy.count(), 1);
    QCOMPARE(listSpy.at(0).at(3).toBool(), false);

    clientMgr->requestDirectory(kHostIdOnClient, QStringLiteral("s1"), QString(), QStringLiteral("8888"));
    QTest::qWait(40);
    QCOMPARE(listSpy.count(), 2);
    QCOMPARE(listSpy.at(1).at(3).toBool(), true);
    const auto entries = listSpy.at(1).at(4).value<QList<SharedFile::DirEntry>>();
    QCOMPARE(entries.size(), 2);
}

QTEST_MAIN(TestSharedFile)
#include "sharedfile_test.moc"
