/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "src/core/toxfile.h"
#include "src/core/toxpk.h"
#include "src/net/sharedfileprotocol.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QVector>

#include <functional>

class Core;
class CoreFile;
class Settings;

class SharedFileManager final : public QObject
{
    Q_OBJECT
public:
    using PacketSender = std::function<bool(uint32_t friendId, const QByteArray& packet)>;

    struct PeerShareState {
        bool online = false;
        bool remoteEnabled = false;
        bool remoteUploadEnabled = false;
        ToxPk friendPk;
        QList<SharedFile::ShareRootSummary> remoteRoots;
    };

    struct DownloadTask {
        uint32_t requestId = 0;
        uint32_t friendId = 0;
        QString shareId;
        QString relPath;
        QString fileName;
        QString savePath;
        QString passcode;
        qint64 totalBytes = 0;
        qint64 transferredBytes = 0;
        enum Status { Queued, WaitingAck, Downloading, Finished, Failed, Cancelled } status = Queued;
        QString errorReason;
    };

    SharedFileManager(Settings& settings, Core* core = nullptr, CoreFile* coreFile = nullptr,
                      QObject* parent = nullptr);
    ~SharedFileManager() override;

    void setPacketSender(PacketSender sender);
    void setFriendOnline(uint32_t friendId, const ToxPk& pk, bool online);
    void broadcastCapabilities(uint32_t friendId);
    void broadcastAllOnline();

    QHash<uint32_t, PeerShareState> availablePeers() const;
    PeerShareState peerState(uint32_t friendId) const;
    QList<DownloadTask> downloadTasks() const;

    uint32_t requestDirectory(uint32_t friendId, const QString& shareId, const QString& relPath,
                              const QString& passcode = QString());
    uint32_t enqueueDownload(uint32_t friendId, const QString& shareId, const QString& relPath,
                             const QString& savePath, const QString& passcode = QString());
    uint32_t uploadFile(uint32_t friendId, const QString& shareId, const QString& targetRelPath,
                        const QString& sourcePath, const QString& passcode = QString());
    void cancelDownload(uint32_t requestId);
    void clearFinishedDownloads();

public slots:
    void handleIncomingPacket(uint32_t friendId, const QByteArray& packet);

signals:
    void peersChanged();
    void directoryListed(uint32_t friendId, const QString& shareId, const QString& relPath,
                         bool accepted, const QList<SharedFile::DirEntry>& entries,
                         const QString& errorReason);
    void downloadTasksChanged();
    void uploadFinished(uint32_t friendId, const QString& fileName, bool succeeded,
                        const QString& errorReason);
    void uploadReceived(uint32_t friendId, const QString& fileName, bool succeeded,
                        const QString& errorReason);

private slots:
    void onSharedFileInfo(ToxFile file);
    void onSharedFileFinished(ToxFile file);
    void onSharedFileCancelled(ToxFile file);
    void onSharedFileSendFailed(uint32_t friendId, uint32_t requestId, const QString& fname,
                                bool isUpload);

private:
    struct PendingDirFetch {
        uint32_t friendId = 0;
        QString shareId;
        QString relPath;
        QString passcode;
        uint16_t nextPage = 0;
        QList<SharedFile::DirEntry> accumulated;
    };

    struct PendingUpload {
        uint32_t friendId = 0;
        QString fileName;
        QString filePath;
        QString tempPath;
        QString expectedParentPath;
        qint64 fileSize = 0;
        uint32_t remoteRequestId = 0;
        bool transferStarted = false;
    };

    bool transmit(uint32_t friendId, const QByteArray& packet) const;
    bool isFriendAllowed(const ToxPk& pk) const;
    void pumpDownloadQueue();
    void updateTaskByRequestId(uint32_t requestId, const std::function<void(DownloadTask&)>& mutator);

    Settings& settings_;
    QPointer<Core> core_;
    QPointer<CoreFile> coreFile_;
    PacketSender customSender_;
    QHash<uint32_t, PeerShareState> peers_;
    QHash<uint32_t, PendingDirFetch> pendingDirFetches_;
    QHash<uint32_t, PendingUpload> pendingUploads_;
    QHash<quint64, PendingUpload> incomingUploads_;
    QSet<quint64> incomingUploadRequests_;
    QVector<DownloadTask> tasks_;
    uint32_t nextRequestId_ = 1;
};
