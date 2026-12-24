/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sharedfilemanager.h"

#include "src/core/core.h"
#include "src/core/corefile.h"
#include "src/persistence/paths.h"
#include "src/persistence/settings.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTimer>
#include <QUuid>

#include <algorithm>

using namespace SharedFile;

namespace {
bool isSafeUploadName(const QString& name)
{
    return !name.isEmpty() && name != QStringLiteral(".") && name != QStringLiteral("..")
        && name.toUtf8().size() <= 200 && !name.contains(QLatin1Char('/'))
        && !name.contains(QLatin1Char('\\')) && !name.contains(QChar::Null)
        && !name.contains(QLatin1Char(':'));
}

quint64 incomingUploadKey(uint32_t friendId, uint32_t requestId)
{
    return (static_cast<quint64>(friendId) << 32) | requestId;
}
} // namespace

SharedFileManager::SharedFileManager(Settings& settings, Core* core, CoreFile* coreFile, QObject* parent)
    : QObject(parent)
    , settings_(settings)
    , core_(core)
    , coreFile_(coreFile)
{
    if (core_) {
        connect(core_, &Core::friendSharedFilePacket,
                this, &SharedFileManager::handleIncomingPacket);
    }
    if (coreFile_) {
        connect(coreFile_, &CoreFile::sharedFileTransferInfo,
                this, &SharedFileManager::onSharedFileInfo);
        connect(coreFile_, &CoreFile::sharedFileTransferFinished,
                this, &SharedFileManager::onSharedFileFinished);
        connect(coreFile_, &CoreFile::sharedFileTransferCancelled,
                this, &SharedFileManager::onSharedFileCancelled);
        connect(coreFile_, &CoreFile::sharedFileSendFailed,
                this, &SharedFileManager::onSharedFileSendFailed);
    }
    connect(&settings_, &Settings::sharedCabinetChanged, this, &SharedFileManager::broadcastAllOnline);
}

SharedFileManager::~SharedFileManager() = default;

void SharedFileManager::setPacketSender(PacketSender sender)
{
    customSender_ = std::move(sender);
}

bool SharedFileManager::transmit(uint32_t friendId, const QByteArray& packet) const
{
    if (customSender_) {
        return customSender_(friendId, packet);
    }
    return core_ ? core_->sendSharedFilePacket(friendId, packet) : false;
}

bool SharedFileManager::isFriendAllowed(const ToxPk& pk) const
{
    if (!settings_.getSharedCabinetEnabled()) {
        return false;
    }
    if (settings_.getSharedCabinetAllowAllFriends()) {
        return true;
    }
    return !pk.isEmpty() && settings_.getSharedCabinetAllowed(pk);
}

void SharedFileManager::setFriendOnline(uint32_t friendId, const ToxPk& pk, bool online)
{
    auto& st = peers_[friendId];
    if (!pk.isEmpty()) {
        st.friendPk = pk;
    }
    st.online = online;
    if (!online) {
        st.remoteEnabled = false;
        st.remoteUploadEnabled = false;
        st.remoteRoots.clear();
        emit peersChanged();
        return;
    }
    broadcastCapabilities(friendId);
    emit peersChanged();
}

void SharedFileManager::broadcastCapabilities(uint32_t friendId)
{
    const auto it = peers_.constFind(friendId);
    if (it == peers_.constEnd() || !it->online) {
        return;
    }
    Capabilities cap;
    cap.enabled = isFriendAllowed(it->friendPk);
    cap.allowUploads = cap.enabled && settings_.getSharedCabinetAllowUploads();
    if (cap.enabled) {
        const auto entries = settings_.getSharedCabinetEntries();
        for (const auto& e : entries) {
            const QFileInfo fi(e.path);
            if (!fi.exists()) {
                continue;
            }
            ShareRootSummary sum;
            sum.shareId = e.id;
            sum.alias = e.alias.isEmpty() ? fi.fileName() : e.alias;
            if (sum.alias.isEmpty()) {
                sum.alias = e.path;
            }
            sum.isDir = fi.isDir();
            sum.requiresPasscode = !e.passcode.isEmpty();
            cap.roots.append(sum);
            if (cap.roots.size() >= kMaxSharedRoots) {
                break;
            }
        }
    }
    transmit(friendId, encodeCapability(cap));
}

void SharedFileManager::broadcastAllOnline()
{
    const auto ids = peers_.keys();
    for (uint32_t friendId : ids) {
        if (peers_.value(friendId).online) {
            broadcastCapabilities(friendId);
        }
    }
}

QHash<uint32_t, SharedFileManager::PeerShareState> SharedFileManager::availablePeers() const
{
    QHash<uint32_t, PeerShareState> out;
    for (auto it = peers_.constBegin(); it != peers_.constEnd(); ++it) {
        if (it->online && it->remoteEnabled && !it->remoteRoots.isEmpty()) {
            out.insert(it.key(), it.value());
        }
    }
    return out;
}

SharedFileManager::PeerShareState SharedFileManager::peerState(uint32_t friendId) const
{
    return peers_.value(friendId);
}

QList<SharedFileManager::DownloadTask> SharedFileManager::downloadTasks() const
{
    return QList<DownloadTask>(tasks_.begin(), tasks_.end());
}

uint32_t SharedFileManager::requestDirectory(uint32_t friendId, const QString& shareId,
                                             const QString& relPath, const QString& passcode)
{
    const uint32_t reqId = nextRequestId_++;
    PendingDirFetch fetch;
    fetch.friendId = friendId;
    fetch.shareId = shareId;
    fetch.relPath = relPath;
    fetch.passcode = passcode;
    fetch.nextPage = 0;
    pendingDirFetches_.insert(reqId, fetch);
    transmit(friendId, encodeListDirReq({reqId, shareId, relPath, 0, passcode}));
    return reqId;
}

uint32_t SharedFileManager::enqueueDownload(uint32_t friendId, const QString& shareId,
                                            const QString& relPath, const QString& savePath,
                                            const QString& passcode)
{
    const uint32_t reqId = nextRequestId_++;
    DownloadTask task;
    task.requestId = reqId;
    task.friendId = friendId;
    task.shareId = shareId;
    task.relPath = relPath;
    task.fileName = QFileInfo(relPath).fileName();
    task.savePath = savePath;
    task.passcode = passcode;
    task.status = DownloadTask::Queued;
    tasks_.append(task);
    emit downloadTasksChanged();
    pumpDownloadQueue();
    return reqId;
}

uint32_t SharedFileManager::uploadFile(uint32_t friendId, const QString& shareId,
                                       const QString& targetRelPath, const QString& sourcePath,
                                       const QString& passcode)
{
    const QFileInfo source(sourcePath);
    const QString fileName = source.fileName();
    const auto peer = peerState(friendId);
    const bool rootIsDirectory = std::any_of(
        peer.remoteRoots.cbegin(), peer.remoteRoots.cend(),
        [&](const ShareRootSummary& root) { return root.shareId == shareId && root.isDir; });
    const bool requestFitsProtocol = shareId.toUtf8().size() <= 48
        && targetRelPath.toUtf8().size() <= 512 && passcode.toUtf8().size() <= 128;
    if (!coreFile_ || !peer.online || !peer.remoteEnabled || !peer.remoteUploadEnabled
        || !rootIsDirectory || !source.isFile() || !source.isReadable() || source.size() <= 0
        || !isSafeUploadName(fileName) || !requestFitsProtocol) {
        emit uploadFinished(friendId, fileName, false,
                            tr("无法上传：对方未开放权限，或文件及路径无效。"));
        return 0;
    }

    const uint32_t requestId = nextRequestId_++;
    PendingUpload pending;
    pending.friendId = friendId;
    pending.fileName = fileName;
    pending.filePath = source.absoluteFilePath();
    pending.fileSize = source.size();
    pendingUploads_.insert(requestId, pending);

    UploadReq request;
    request.requestId = requestId;
    request.fileSize = pending.fileSize;
    request.shareId = shareId;
    request.targetRelPath = targetRelPath;
    request.fileName = fileName;
    request.passcode = passcode;
    if (!transmit(friendId, encodeUploadReq(request))) {
        pendingUploads_.remove(requestId);
        emit uploadFinished(friendId, fileName, false, tr("无法连接对方的共享文件柜。"));
        return 0;
    }
    QTimer::singleShot(30000, this, [this, friendId, requestId] {
        auto it = pendingUploads_.find(requestId);
        if (it == pendingUploads_.end() || it->friendId != friendId || it->transferStarted) {
            return;
        }
        const PendingUpload pending = it.value();
        pendingUploads_.erase(it);
        emit uploadFinished(friendId, pending.fileName, false, tr("对方未响应上传请求。"));
    });
    return requestId;
}

void SharedFileManager::cancelDownload(uint32_t requestId)
{
    for (auto& task : tasks_) {
        if (task.requestId == requestId) {
            if (coreFile_) {
                coreFile_->unregisterSharedDownloadRoute(task.friendId, requestId);
            }
            if (task.status == DownloadTask::Queued || task.status == DownloadTask::WaitingAck
                || task.status == DownloadTask::Downloading) {
                task.status = DownloadTask::Cancelled;
            }
        }
    }
    emit downloadTasksChanged();
    pumpDownloadQueue();
}

void SharedFileManager::clearFinishedDownloads()
{
    tasks_.erase(std::remove_if(tasks_.begin(), tasks_.end(),
                                [](const DownloadTask& t) {
                                    return t.status == DownloadTask::Finished
                                        || t.status == DownloadTask::Failed
                                        || t.status == DownloadTask::Cancelled;
                                }),
                 tasks_.end());
    emit downloadTasksChanged();
}

void SharedFileManager::pumpDownloadQueue()
{
    int active = 0;
    for (const auto& t : tasks_) {
        if (t.status == DownloadTask::WaitingAck || t.status == DownloadTask::Downloading) {
            ++active;
        }
    }
    const int limit = settings_.getSharedCabinetMaxConcurrent();
    for (auto& t : tasks_) {
        if (active >= limit) {
            break;
        }
        if (t.status == DownloadTask::Queued) {
            t.status = DownloadTask::WaitingAck;
            ++active;
            if (coreFile_) {
                coreFile_->registerSharedDownloadRoute(t.friendId, t.requestId, t.fileName,
                                                       -1, t.savePath);
            }
            transmit(t.friendId, encodeDownloadReq({t.requestId, t.shareId, t.relPath, t.passcode}));
        }
    }
    emit downloadTasksChanged();
}

void SharedFileManager::updateTaskByRequestId(uint32_t requestId,
                                              const std::function<void(DownloadTask&)>& mutator)
{
    for (auto& t : tasks_) {
        if (t.requestId == requestId) {
            mutator(t);
            emit downloadTasksChanged();
            return;
        }
    }
}

void SharedFileManager::handleIncomingPacket(uint32_t friendId, const QByteArray& packet)
{
    const auto type = parsePacketType(packet);
    if (!type) {
        return;
    }

    auto& st = peers_[friendId];
    switch (*type) {
    case PacketType::Capability: {
        const auto cap = decodeCapability(packet);
        if (!cap) {
            return;
        }
        st.online = true;
        st.remoteEnabled = cap->enabled;
        st.remoteUploadEnabled = cap->enabled && cap->allowUploads;
        st.remoteRoots = cap->roots;
        emit peersChanged();
        return;
    }
    case PacketType::ShareRevoked: {
        st.remoteEnabled = false;
        st.remoteUploadEnabled = false;
        st.remoteRoots.clear();
        emit peersChanged();
        return;
    }
    case PacketType::ListDirReq: {
        const auto req = decodeListDirReq(packet);
        if (!req) {
            return;
        }
        ListDirResp resp;
        resp.requestId = req->requestId;
        resp.pageIndex = req->pageIndex;
        if (!isFriendAllowed(st.friendPk)) {
            resp.accepted = false;
            resp.errorReason = tr("对方未开启共享或未授权访问");
            transmit(friendId, encodeListDirResp(resp));
            return;
        }
        const auto entries = settings_.getSharedCabinetEntries();
        const auto found = std::find_if(entries.cbegin(), entries.cend(),
                                        [&](const Settings::SharedCabinetEntry& e) {
                                            return e.id == req->shareId;
                                        });
        if (found == entries.cend()) {
            resp.accepted = false;
            resp.errorReason = tr("共享目录不存在或已移除");
            transmit(friendId, encodeListDirResp(resp));
            return;
        }
        if (!found->passcode.isEmpty() && !constantTimeEqual(found->passcode, req->passcode)) {
            resp.accepted = false;
            resp.errorReason = tr("提取口令错误");
            transmit(friendId, encodeListDirResp(resp));
            return;
        }
        const QString appData = settings_.getPaths().getAppDataDirPath();
        const QString safeTarget = resolveSafePath(found->path, req->relPath, appData);
        if (safeTarget.isEmpty()) {
            resp.accepted = false;
            resp.errorReason = tr("路径无效或受保护");
            transmit(friendId, encodeListDirResp(resp));
            return;
        }

        QList<DirEntry> allEntries;
        const QFileInfo targetInfo(safeTarget);
        if (targetInfo.isDir()) {
            QDir dir(safeTarget);
            const QFileInfoList children = dir.entryInfoList(
                QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Readable,
                QDir::DirsFirst | QDir::Name | QDir::IgnoreCase);
            for (const QFileInfo& fi : children) {
                if (fi.fileName().startsWith(QStringLiteral(".qtox-shared-upload-"))
                    && fi.fileName().endsWith(QStringLiteral(".part"))) {
                    continue;
                }
                if (isSensitiveOrSystemEntry(fi.fileName(), fi.absoluteFilePath(), appData)) {
                    continue;
                }
                DirEntry item;
                item.name = fi.fileName();
                item.isDir = fi.isDir();
                item.size = fi.isDir() ? 0 : fi.size();
                item.mtimeSec = fi.lastModified().toSecsSinceEpoch();
                allEntries.append(item);
                if (allEntries.size() >= 5000) {
                    break;
                }
            }
        } else {
            DirEntry item;
            item.name = targetInfo.fileName();
            item.isDir = false;
            item.size = targetInfo.size();
            item.mtimeSec = targetInfo.lastModified().toSecsSinceEpoch();
            allEntries.append(item);
        }

        const int totalPages = qMax(1, (allEntries.size() + kMaxDirEntriesPerPage - 1) / kMaxDirEntriesPerPage);
        resp.accepted = true;
        resp.totalPages = static_cast<uint16_t>(totalPages);
        if (req->pageIndex < totalPages) {
            resp.entries = allEntries.mid(req->pageIndex * kMaxDirEntriesPerPage, kMaxDirEntriesPerPage);
        }
        transmit(friendId, encodeListDirResp(resp));
        return;
    }
    case PacketType::ListDirResp: {
        const auto resp = decodeListDirResp(packet);
        if (!resp) {
            return;
        }
        auto it = pendingDirFetches_.find(resp->requestId);
        if (it == pendingDirFetches_.end() || it->friendId != friendId) {
            return;
        }
        if (!resp->accepted) {
            const PendingDirFetch done = pendingDirFetches_.take(resp->requestId);
            emit directoryListed(done.friendId, done.shareId, done.relPath, false, {}, resp->errorReason);
            return;
        }
        it->accumulated.append(resp->entries);
        const uint16_t nextPage = static_cast<uint16_t>(resp->pageIndex + 1);
        if (nextPage < resp->totalPages) {
            it->nextPage = nextPage;
            transmit(friendId, encodeListDirReq({resp->requestId, it->shareId, it->relPath,
                                                 nextPage, it->passcode}));
            return;
        }
        const PendingDirFetch done = pendingDirFetches_.take(resp->requestId);
        emit directoryListed(done.friendId, done.shareId, done.relPath, true, done.accumulated, QString());
        return;
    }
    case PacketType::DownloadReq: {
        const auto req = decodeDownloadReq(packet);
        if (!req) {
            return;
        }
        DownloadAck ack;
        ack.requestId = req->requestId;
        if (!isFriendAllowed(st.friendPk)) {
            ack.accepted = false;
            ack.errorReason = tr("对方未开启共享或未授权访问");
            transmit(friendId, encodeDownloadAck(ack));
            return;
        }
        const auto entries = settings_.getSharedCabinetEntries();
        const auto found = std::find_if(entries.cbegin(), entries.cend(),
                                        [&](const Settings::SharedCabinetEntry& e) {
                                            return e.id == req->shareId;
                                        });
        if (found == entries.cend()) {
            ack.accepted = false;
            ack.errorReason = tr("共享项不存在");
            transmit(friendId, encodeDownloadAck(ack));
            return;
        }
        if (!found->passcode.isEmpty() && !constantTimeEqual(found->passcode, req->passcode)) {
            ack.accepted = false;
            ack.errorReason = tr("提取口令错误");
            transmit(friendId, encodeDownloadAck(ack));
            return;
        }
        const QString appData = settings_.getPaths().getAppDataDirPath();
        const QString safeFile = resolveSafePath(found->path, req->relPath, appData);
        const QFileInfo fi(safeFile);
        if (safeFile.isEmpty() || !fi.exists() || !fi.isFile()) {
            ack.accepted = false;
            ack.errorReason = tr("文件不存在或不可读取");
            transmit(friendId, encodeDownloadAck(ack));
            return;
        }
        ack.accepted = true;
        ack.fileName = fi.fileName();
        ack.fileSize = fi.size();
        transmit(friendId, encodeDownloadAck(ack));
        if (coreFile_) {
            coreFile_->sendSharedFile(friendId, req->requestId, fi.fileName(), safeFile, fi.size());
        }
        return;
    }
    case PacketType::DownloadAck: {
        const auto ack = decodeDownloadAck(packet);
        if (!ack) {
            return;
        }
        for (auto& t : tasks_) {
            if (t.requestId == ack->requestId && t.friendId == friendId) {
                if (!ack->accepted) {
                    if (coreFile_) {
                        coreFile_->unregisterSharedDownloadRoute(friendId, t.requestId);
                    }
                    t.status = DownloadTask::Failed;
                    t.errorReason = ack->errorReason;
                    emit downloadTasksChanged();
                    pumpDownloadQueue();
                    return;
                }
                t.fileName = ack->fileName;
                t.totalBytes = ack->fileSize;
                if (t.status == DownloadTask::WaitingAck) {
                    t.status = DownloadTask::Downloading;
                }
                emit downloadTasksChanged();
                return;
            }
        }
        return;
    }
    case PacketType::UploadReq: {
        const auto req = decodeUploadReq(packet);
        if (!req) {
            return;
        }
        UploadAck ack;
        ack.requestId = req->requestId;
        ack.fileName = req->fileName;
        ack.fileSize = req->fileSize;
        const auto reject = [&](const QString& reason) {
            ack.accepted = false;
            ack.errorReason = reason;
            transmit(friendId, encodeUploadAck(ack));
        };
        if (req->requestId == 0 || req->fileSize <= 0) {
            reject(tr("上传请求无效，空文件不支持上传。"));
            return;
        }
        if (!settings_.getSharedCabinetAllowUploads() || !isFriendAllowed(st.friendPk)) {
            reject(tr("对方未开启上传权限或未授权访问。"));
            return;
        }
        const auto entries = settings_.getSharedCabinetEntries();
        const auto found = std::find_if(entries.cbegin(), entries.cend(),
                                        [&](const Settings::SharedCabinetEntry& entry) {
                                            return entry.id == req->shareId;
                                        });
        if (found == entries.cend() || !QFileInfo(found->path).isDir()) {
            reject(tr("目标共享目录不存在或不支持上传。"));
            return;
        }
        if (!found->passcode.isEmpty() && !constantTimeEqual(found->passcode, req->passcode)) {
            reject(tr("提取口令错误。"));
            return;
        }
        if (!isSafeUploadName(req->fileName)) {
            reject(tr("文件名无效。"));
            return;
        }
        const QString appData = settings_.getPaths().getAppDataDirPath();
        const QString safeDir = resolveSafePath(found->path, req->targetRelPath, appData);
        if (safeDir.isEmpty() || !QFileInfo(safeDir).isDir()) {
            reject(tr("目标目录无效或受保护。"));
            return;
        }
        const QString destination = QDir(safeDir).filePath(req->fileName);
        const QFileInfo destinationInfo(destination);
        if (destinationInfo.exists() || destinationInfo.isSymLink()
            || isSensitiveOrSystemEntry(req->fileName, destination, appData)) {
            reject(tr("目标文件已存在或不可写，为防止覆盖已拒绝上传。"));
            return;
        }
        if (!coreFile_) {
            reject(tr("本地文件传输组件不可用。"));
            return;
        }
        const quint64 remoteRequestKey = incomingUploadKey(friendId, req->requestId);
        if (incomingUploadRequests_.contains(remoteRequestKey)) {
            reject(tr("重复的上传请求。"));
            return;
        }
        const uint32_t routeId = nextRequestId_++;
        const QString transferToken =
            QUuid::createUuid().toString(QUuid::WithoutBraces).remove(QLatin1Char('-'));
        ack.transferName = QStringLiteral("qtox-upload-%1").arg(transferToken);
        const QString tempPath = QDir(safeDir).filePath(
            QStringLiteral(".qtox-shared-upload-%1.part").arg(transferToken));
        coreFile_->registerSharedUploadRoute(friendId, routeId, ack.transferName,
                                             req->fileSize, tempPath, safeDir);
        PendingUpload incoming;
        incoming.friendId = friendId;
        incoming.fileName = req->fileName;
        incoming.fileSize = req->fileSize;
        incoming.filePath = destination;
        incoming.tempPath = tempPath;
        incoming.expectedParentPath = safeDir;
        incoming.remoteRequestId = req->requestId;
        const quint64 routeKey = incomingUploadKey(friendId, routeId);
        incomingUploads_.insert(routeKey, incoming);
        incomingUploadRequests_.insert(remoteRequestKey);
        ack.accepted = true;
        if (!transmit(friendId, encodeUploadAck(ack))) {
            coreFile_->unregisterSharedDownloadRoute(friendId, routeId);
            incomingUploads_.remove(routeKey);
            incomingUploadRequests_.remove(remoteRequestKey);
            return;
        }
        QTimer::singleShot(120000, this, [this, friendId, routeId, routeKey, remoteRequestKey] {
            auto pending = incomingUploads_.find(routeKey);
            if (pending == incomingUploads_.end() || pending->transferStarted) {
                return;
            }
            const PendingUpload upload = pending.value();
            incomingUploads_.erase(pending);
            incomingUploadRequests_.remove(remoteRequestKey);
            if (coreFile_) {
                coreFile_->unregisterSharedDownloadRoute(friendId, routeId);
            }
            emit uploadReceived(friendId, upload.fileName, false, tr("上传请求已超时。"));
        });
        return;
    }
    case PacketType::UploadAck: {
        const auto ack = decodeUploadAck(packet);
        if (!ack) {
            return;
        }
        auto it = pendingUploads_.find(ack->requestId);
        if (it == pendingUploads_.end() || it->friendId != friendId) {
            return;
        }
        const PendingUpload pending = it.value();
        if (!ack->accepted) {
            pendingUploads_.erase(it);
            emit uploadFinished(friendId, pending.fileName, false, ack->errorReason);
            return;
        }
        const QFileInfo source(pending.filePath);
        if (!coreFile_) {
            pendingUploads_.erase(it);
            emit uploadFinished(friendId, pending.fileName, false,
                                tr("本地文件传输组件不可用。"));
            return;
        }
        if (ack->fileName != pending.fileName || ack->fileSize != pending.fileSize
            || !isSafeUploadName(ack->transferName)
            || !source.isFile() || source.size() != pending.fileSize) {
            pendingUploads_.erase(it);
            emit uploadFinished(friendId, pending.fileName, false,
                                tr("上传文件在传输前发生变化，请重新选择。"));
            return;
        }
        it->transferStarted = true;
        coreFile_->sendSharedFile(friendId, ack->requestId, ack->transferName,
                                  pending.filePath, pending.fileSize, true);
        return;
    }
    }
}

void SharedFileManager::onSharedFileInfo(ToxFile file)
{
    if (file.direction != ToxFile::RECEIVING || file.sharedRequestId == 0) {
        return;
    }
    auto incoming = incomingUploads_.find(incomingUploadKey(file.friendId, file.sharedRequestId));
    if (incoming != incomingUploads_.end()) {
        incoming->transferStarted = true;
        return;
    }
    updateTaskByRequestId(file.sharedRequestId, [&](DownloadTask& t) {
        t.totalBytes = static_cast<qint64>(file.progress.getFileSize());
        t.transferredBytes = static_cast<qint64>(file.progress.getBytesSent());
        t.status = DownloadTask::Downloading;
    });
}

void SharedFileManager::onSharedFileFinished(ToxFile file)
{
    if (file.sharedRequestId == 0) {
        return;
    }
    if (file.direction == ToxFile::SENDING) {
        if (!file.sharedUploadSender) {
            return;
        }
        auto it = pendingUploads_.find(file.sharedRequestId);
        if (it != pendingUploads_.end() && it->friendId == file.friendId) {
            const PendingUpload upload = it.value();
            pendingUploads_.erase(it);
            emit uploadFinished(file.friendId, upload.fileName, true, QString());
        }
        return;
    }
    const quint64 uploadKey = incomingUploadKey(file.friendId, file.sharedRequestId);
    auto incoming = incomingUploads_.find(uploadKey);
    if (incoming != incomingUploads_.end()) {
        const PendingUpload upload = incoming.value();
        incomingUploads_.erase(incoming);
        incomingUploadRequests_.remove(incomingUploadKey(file.friendId, upload.remoteRequestId));
        const bool sameParent =
            QDir(QFileInfo(upload.filePath).absolutePath()).canonicalPath() == upload.expectedParentPath;
        const bool moved = sameParent && !QFileInfo::exists(upload.filePath)
            && QFile::rename(upload.tempPath, upload.filePath);
        if (!moved) {
            QFile::remove(upload.tempPath);
        }
        emit uploadReceived(file.friendId, upload.fileName, moved,
                            moved ? QString() : tr("目标目录已变化或文件已存在，未覆盖原文件。"));
        return;
    }
    updateTaskByRequestId(file.sharedRequestId, [&](DownloadTask& t) {
        t.totalBytes = static_cast<qint64>(file.progress.getFileSize());
        t.transferredBytes = t.totalBytes;
        t.status = DownloadTask::Finished;
    });
    pumpDownloadQueue();
}

void SharedFileManager::onSharedFileCancelled(ToxFile file)
{
    if (file.sharedRequestId == 0) {
        return;
    }
    if (file.direction == ToxFile::SENDING) {
        if (!file.sharedUploadSender) {
            return;
        }
        auto it = pendingUploads_.find(file.sharedRequestId);
        if (it != pendingUploads_.end() && it->friendId == file.friendId) {
            const PendingUpload upload = it.value();
            pendingUploads_.erase(it);
            emit uploadFinished(file.friendId, upload.fileName, false,
                                tr("上传已取消或中断。"));
        }
        return;
    }
    const quint64 uploadKey = incomingUploadKey(file.friendId, file.sharedRequestId);
    auto incoming = incomingUploads_.find(uploadKey);
    if (incoming != incomingUploads_.end()) {
        const PendingUpload upload = incoming.value();
        incomingUploads_.erase(incoming);
        incomingUploadRequests_.remove(incomingUploadKey(file.friendId, upload.remoteRequestId));
        if (file.sharedUpload) {
            QFile::remove(upload.tempPath);
        }
        emit uploadReceived(file.friendId, upload.fileName, false,
                            tr("上传已取消或中断。"));
        return;
    }
    updateTaskByRequestId(file.sharedRequestId, [&](DownloadTask& t) {
        if (t.status != DownloadTask::Cancelled) {
            t.status = DownloadTask::Failed;
            t.errorReason = tr("传输已取消或中断");
        }
    });
    pumpDownloadQueue();
}

void SharedFileManager::onSharedFileSendFailed(uint32_t friendId, uint32_t requestId,
                                               const QString&, bool isUpload)
{
    if (!isUpload) {
        return;
    }
    auto upload = pendingUploads_.find(requestId);
    if (upload != pendingUploads_.end() && upload->friendId == friendId) {
        const PendingUpload pending = upload.value();
        pendingUploads_.erase(upload);
        emit uploadFinished(friendId, pending.fileName, false, tr("发送端无法读取文件。"));
    }
}
