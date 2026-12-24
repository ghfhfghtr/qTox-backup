/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2015-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */


#include "src/core/untrustedimage.h"
#include "corefile.h"

#include "core.h"
#include "src/core/group/groupmoderation.h"
#include "src/core/group/groupsynctransport.h"
#include "toxfile.h"
#include "toxstring.h"

#include "src/model/status.h"
#include "src/model/toxclientstandards.h"
#include "src/persistence/errorlogpath.h"
#include "util/toxcoreerrorparser.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDebug>
#include <QtEndian>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QStandardPaths>
#include <QVector>
#include <QRegularExpression>
#include <QThread>
#include <QTimer>
#include <QImage>

#include <cassert>
#include <memory>
#include <utility>
#include <tox/tox.h>

namespace {
void discardSharedUpload(ToxFile& file)
{
    if (!file.sharedUpload) {
        return;
    }
    if (file.file && file.file->isOpen()) {
        file.file->close();
    }
    if (!file.filePath.isEmpty()) {
        QFile::remove(file.filePath);
    }
}
} // namespace

/**
 * @class CoreFile
 * @brief Manages the file transfer service of toxcore
 */

CoreFilePtr CoreFile::makeCoreFile(Core* core, Tox* tox, QRecursiveMutex& coreLoopLock)
{
    assert(core != nullptr);
    assert(tox != nullptr);
    connectCallbacks(*tox);
    CoreFilePtr result = CoreFilePtr{new CoreFile{tox, coreLoopLock}};
    result->core = core;
    connect(core, &Core::friendStatusChanged, result.get(), &CoreFile::onConnectionStatusChanged);
    connect(core, &Core::conferenceJoined, result.get(), &CoreFile::onConferenceJoined);
    result->loadPendingTransfers();

    return result;
}

CoreFile::CoreFile(Tox* core_, QRecursiveMutex& coreLoopLock_)
    : tox{core_}
    , coreLoopLock{&coreLoopLock_}
{
}

uint32_t CoreFile::allocateConferenceFileId(uint32_t conferenceId)
{
    // Group control packets are broadcast to every member. A process-local
    // counter can therefore collide when two members start a transfer at once.
    for (int attempt = 0; attempt < 32; ++attempt) {
        const uint32_t candidate = QRandomGenerator::global()->generate();
        if (candidate != 0 && !conferenceFileMap.contains(getConferenceKey(conferenceId, candidate))
            && !conferenceSendStates.contains(candidate)) {
            return candidate;
        }
    }

    do {
        ++nextConferenceFileId;
        if (nextConferenceFileId == 0) {
            ++nextConferenceFileId;
        }
    } while (conferenceFileMap.contains(getConferenceKey(conferenceId, nextConferenceFileId))
             || conferenceSendStates.contains(nextConferenceFileId));

    return nextConferenceFileId;
}

/**
 * @brief 更换底层 Tox 实例
 * @param newTox 新的 Tox 实例
 * @note 文件传输回调是注册在具体 Tox 实例上的，换实例后必须重新注册，
 *       否则新实例收不到任何文件传输事件。
 */
void CoreFile::setTox(Tox* newTox)
{
    assert(newTox != nullptr);
    tox = newTox;
    connectCallbacks(*tox);
}

/**
 * @brief Get corefile iteration interval.
 *
 * tox_iterate calls to get good file transfer performances
 * @return The maximum amount of time in ms that Core should wait between two tox_iterate() calls.
 */
unsigned CoreFile::corefileIterationInterval()
{
    /*
       Sleep at most 1000ms if we have no FT, 2ms for active user/shared FTs, 5ms for active group FTs.
       Keep CPU usage low when idle, and wake rapidly while file chunks/ACKs flow.
    */
    constexpr unsigned conferenceInterval = 5;
    constexpr unsigned fileInterval = 2;
    constexpr unsigned idleInterval = 1000;

    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};
    for (const ConferenceFileSendState& state : conferenceSendStates) {
        if (state.active && state.file.status == ToxFile::TRANSMITTING) {
            return conferenceInterval;
        }
    }
    for (const ToxFile& file : conferenceFileMap) {
        if (file.status == ToxFile::TRANSMITTING) {
            return conferenceInterval;
        }
    }
    for (const ToxFile& file : fileMap) {
        if (file.status == ToxFile::TRANSMITTING) {
            return fileInterval;
        }
    }
    return idleInterval;
}

void CoreFile::connectCallbacks(Tox& tox)
{
    // be careful not to to reconnect already used callbacks here
    tox_callback_file_chunk_request(&tox, CoreFile::onFileDataCallback);
    tox_callback_file_recv(&tox, CoreFile::onFileReceiveCallback);
    tox_callback_file_recv_chunk(&tox, CoreFile::onFileRecvChunkCallback);
    tox_callback_file_recv_control(&tox, CoreFile::onFileControlCallback);
}

bool CoreFile::sendAvatarFile(uint32_t friendId, const QByteArray& data)
{
    // 【自定义修改】彻底禁用0字节头像握手包，防止上线时互发空文件
    if (data.isEmpty()) {
        return false;
    }

    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};

    uint32_t fileNum;
    uint64_t filesize = 0;
    std::vector<uint8_t> avatarHash(tox_hash_length());
    Q_ASSERT(tox_hash_length() <= tox_file_id_length());
    tox_hash(avatarHash.data(), reinterpret_cast<const uint8_t*>(data.data()), data.size());
    filesize = data.size();

    Tox_Err_File_Send error;
    fileNum = tox_file_send(tox, friendId, TOX_FILE_KIND_AVATAR, filesize, avatarHash.data(),
                            avatarHash.data(), avatarHash.size(), &error);
    qtoxDiagnosticEvent("头像同步", "发送头像报价返回", QStringLiteral("好友=%1 字节数=%2 错误码=%3")
        .arg(friendId).arg(data.size()).arg(int(error)), 5000, error != TOX_ERR_FILE_SEND_OK);
    if (!PARSE_ERR(error)) {
        return false;
    }

    ToxFile file{fileNum, friendId, "", "", filesize, ToxFile::SENDING};
    file.fileKind = TOX_FILE_KIND_AVATAR;
    file.avatarData = data;
    file.resumeFileId.resize(tox_file_id_length());
    Tox_Err_File_Get fileGetErr;
    tox_file_get_file_id(tox, friendId, fileNum,
                         reinterpret_cast<uint8_t*>(file.resumeFileId.data()), &fileGetErr);
    if (!PARSE_ERR(fileGetErr)) {
        Tox_Err_File_Control cancelled;
        tox_file_control(tox, friendId, fileNum, TOX_FILE_CONTROL_CANCEL, &cancelled);
        return false;
    }
    addFile(friendId, fileNum, file);
    return true;
}

void CoreFile::sendFile(uint32_t friendId, QString filename, QString filePath, long long filesize)
{
    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};

    const ToxString fileName(filename);
    Tox_Err_File_Send sendErr;
    const uint32_t fileNum = tox_file_send(tox, friendId, TOX_FILE_KIND_DATA, filesize, nullptr,
                                           fileName.data(), fileName.size(), &sendErr);

    if (!PARSE_ERR(sendErr)) {
        emit fileSendFailed(friendId, fileName.getQString());
        return;
    }
    qDebug("sendFile: Created file sender %u with friend %u", fileNum, friendId);

    ToxFile file{fileNum,
                 friendId,
                 fileName.getQString(),
                 filePath,
                 static_cast<uint64_t>(filesize),
                 ToxFile::SENDING};
    file.resumeFileId.resize(tox_file_id_length());
    Tox_Err_File_Get fileGetErr;
    tox_file_get_file_id(tox, friendId, fileNum,
                         reinterpret_cast<uint8_t*>(file.resumeFileId.data()), &fileGetErr);
    if (!PARSE_ERR(fileGetErr)) {
        return;
    }
    if (!file.open(false)) {
        qWarning() << "sendFile: Can't open file, error:" << file.file->errorString();
        emit fileSendFailed(friendId, fileName.getQString());
        return;
    }

    addFile(friendId, fileNum, file);

    emit fileSendStarted(file);
}

void CoreFile::sendSharedFile(uint32_t friendId, uint32_t requestId, QString filename,
                              QString filePath, long long filesize, bool isUpload)
{
    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};
    if (!tox || requestId == 0) {
        emit sharedFileSendFailed(friendId, requestId, filename, isUpload);
        return;
    }

    const ToxString fileName(filename);
    Tox_Err_File_Send sendErr;
    const uint32_t fileNum = tox_file_send(tox, friendId, TOX_FILE_KIND_DATA, filesize, nullptr,
                                           fileName.data(), fileName.size(), &sendErr);
    if (!PARSE_ERR(sendErr)) {
        emit sharedFileSendFailed(friendId, requestId, fileName.getQString(), isUpload);
        return;
    }

    ToxFile file{fileNum,
                 friendId,
                 fileName.getQString(),
                 filePath,
                 static_cast<uint64_t>(filesize),
                 ToxFile::SENDING};
    file.sharedRequestId = requestId;
    file.sharedUploadSender = isUpload;
    file.resumeFileId.resize(tox_file_id_length());
    Tox_Err_File_Get fileGetErr;
    tox_file_get_file_id(tox, friendId, fileNum,
                         reinterpret_cast<uint8_t*>(file.resumeFileId.data()), &fileGetErr);
    if (!PARSE_ERR(fileGetErr)) {
        Tox_Err_File_Control cancelErr;
        tox_file_control(tox, friendId, fileNum, TOX_FILE_CONTROL_CANCEL, &cancelErr);
        PARSE_ERR(cancelErr);
        emit sharedFileSendFailed(friendId, requestId, fileName.getQString(), isUpload);
        return;
    }
    if (!file.open(false)) {
        qWarning() << "sendSharedFile: Can't open file, error:" << file.file->errorString();
        Tox_Err_File_Control cancelErr;
        tox_file_control(tox, friendId, fileNum, TOX_FILE_CONTROL_CANCEL, &cancelErr);
        PARSE_ERR(cancelErr);
        emit sharedFileSendFailed(friendId, requestId, fileName.getQString(), isUpload);
        return;
    }

    addFile(friendId, fileNum, file);
    emit sharedFileTransferInfo(file);
}

void CoreFile::registerSharedDownloadRoute(uint32_t friendId, uint32_t requestId, QString fileName,
                                           qint64 fileSize, QString savePath)
{
    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};
    unregisterSharedDownloadRoute(friendId, requestId);
    sharedRouteReceives.append(SharedRouteReceive{friendId, requestId, fileName, fileSize, savePath});
}

void CoreFile::registerSharedUploadRoute(uint32_t friendId, uint32_t requestId, QString fileName,
                                         qint64 fileSize, QString savePath,
                                         QString expectedParentPath)
{
    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};
    unregisterSharedDownloadRoute(friendId, requestId);
    SharedRouteReceive route{friendId, requestId, std::move(fileName), fileSize, std::move(savePath)};
    route.exclusiveCreate = true;
    route.expectedParentPath = std::move(expectedParentPath);
    route.expiresAtMs = QDateTime::currentMSecsSinceEpoch() + 120000;
    sharedRouteReceives.append(std::move(route));
}

void CoreFile::unregisterSharedDownloadRoute(uint32_t friendId, uint32_t requestId)
{
    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};
    for (int i = sharedRouteReceives.size() - 1; i >= 0; --i) {
        if (sharedRouteReceives[i].friendId == friendId
            && sharedRouteReceives[i].requestId == requestId) {
            sharedRouteReceives.removeAt(i);
        }
    }
}

void CoreFile::pauseResumeFile(uint32_t friendId, uint32_t fileId)
{
    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};

    ToxFile* file = findFile(friendId, fileId);
    if (file == nullptr) {
        qWarning("pauseResumeFileSend: No such file in queue");
        return;
    }

    if (file->status != ToxFile::TRANSMITTING && file->status != ToxFile::PAUSED) {
        qWarning() << "pauseResumeFileSend: File is stopped";
        return;
    }

    file->pauseStatus.localPauseToggle();

    if (file->pauseStatus.paused()) {
        file->status = ToxFile::PAUSED;
        file->progress.resetSpeed();
        if (file->sharedRequestId != 0) {
            emit sharedFileTransferInfo(*file);
        } else {
            emit fileTransferPaused(*file);
        }
    } else {
        file->status = ToxFile::TRANSMITTING;
        if (file->sharedRequestId != 0) {
            emit sharedFileTransferInfo(*file);
        } else {
            emit fileTransferAccepted(*file);
        }
    }

    Tox_Err_File_Control err;
    if (file->pauseStatus.localPaused()) {
        tox_file_control(tox, file->friendId, file->fileNum, TOX_FILE_CONTROL_PAUSE, &err);
    } else {
        tox_file_control(tox, file->friendId, file->fileNum, TOX_FILE_CONTROL_RESUME, &err);
    }
    PARSE_ERR(err);
}

void CoreFile::cancelFileSend(uint32_t friendId, uint32_t fileId)
{
    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};

    ToxFile* file = findFile(friendId, fileId);
    if (file == nullptr) {
        qWarning("cancelFileSend: No such file in queue");
        return;
    }

    Tox_Err_File_Control err;
    tox_file_control(tox, file->friendId, file->fileNum, TOX_FILE_CONTROL_CANCEL, &err);
    if (err != TOX_ERR_FILE_CONTROL_OK)
        qWarning("cancelFileSend: tox_file_control(CANCEL) error code %d", err);
    // 即使 tox 调用失败（对方离线），也要本地标记为已取消
    file->status = ToxFile::CANCELED;
    if (file->sharedRequestId != 0) {
        emit sharedFileTransferCancelled(*file);
    } else {
        emit fileTransferCancelled(*file);
    }
    removeFile(friendId, fileId);
}

void CoreFile::cancelFileTransfer(const ToxFile& target)
{
    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};
    const auto matches = [&target](const ToxFile& file) {
        return file.direction == target.direction && file.isConference == target.isConference
            && (file.isConference ? file.conferenceId == target.conferenceId : file.friendId == target.friendId)
            && (!target.resumeFileId.isEmpty() ? file.resumeFileId == target.resumeFileId
                                              : file.fileNum == target.fileNum);
    };
    // Group transfers can also have active friend routes with different local file numbers.
    // Snapshot before emitting cancellation signals, which can reenter the dispatcher.
    std::vector<ToxFile> friends, conferences;
    for (const auto& file : fileMap) if (matches(file)) friends.push_back(file);
    for (const auto& file : conferenceFileMap) if (matches(file)) conferences.push_back(file);
    for (const auto& file : friends) {
        if (file.direction == ToxFile::SENDING) cancelFileSend(file.friendId, file.fileNum);
        else cancelFileRecv(file.friendId, file.fileNum);
    }
    for (const auto& file : conferences) {
        if (file.direction == ToxFile::SENDING) cancelConferenceFileSend(file.conferenceId, file.fileNum);
        else cancelConferenceFileRecv(file.conferenceId, file.fileNum);
    }
}

void CoreFile::cancelFileRecv(uint32_t friendId, uint32_t fileId)
{
    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};

    ToxFile* file = findFile(friendId, fileId);
    if (file == nullptr) {
        qWarning("cancelFileRecv: No such file in queue");
        return;
    }
    Tox_Err_File_Control err;
    tox_file_control(tox, file->friendId, file->fileNum, TOX_FILE_CONTROL_CANCEL, &err);
    if (err != TOX_ERR_FILE_CONTROL_OK)
        qWarning("cancelFileRecv: tox_file_control(CANCEL) error code %d", err);
    // 即使 tox 调用失败（对方离线），也要本地标记为已取消
    file->status = ToxFile::CANCELED;
    if (file->sharedRequestId != 0) {
        unregisterSharedDownloadRoute(file->friendId, file->sharedRequestId);
        emit sharedFileTransferCancelled(*file);
    } else {
        emit fileTransferCancelled(*file);
    }
    removeFile(friendId, fileId);
}

void CoreFile::rejectFileRecvRequest(uint32_t friendId, uint32_t fileId)
{
    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};

    ToxFile* file = findFile(friendId, fileId);
    if (file == nullptr) {
        qWarning("rejectFileRecvRequest: No such file in queue");
        return;
    }
    Tox_Err_File_Control err;
    tox_file_control(tox, file->friendId, file->fileNum, TOX_FILE_CONTROL_CANCEL, &err);
    if (!PARSE_ERR(err)) {
        return;
    }
    file->status = ToxFile::CANCELED;
    emit fileTransferCancelled(*file);
    removeFile(friendId, fileId);
}

void CoreFile::acceptFileRecvRequest(uint32_t friendId, uint32_t fileId, QString path)
{
    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};

    ToxFile* file = findFile(friendId, fileId);
    if (file == nullptr) {
        qWarning("acceptFileRecvRequest: No such file in queue");
        return;
    }
    file->setFilePath(path);
    if (!file->open(true)) {
        qWarning() << "acceptFileRecvRequest: Unable to open file";
        return;
    }
    Tox_Err_File_Control err;
    tox_file_control(tox, file->friendId, file->fileNum, TOX_FILE_CONTROL_RESUME, &err);
    if (!PARSE_ERR(err)) {
        return;
    }
    file->status = ToxFile::TRANSMITTING;
    emit fileTransferAccepted(*file);
}

ToxFile* CoreFile::findFile(uint32_t friendId, uint32_t fileId)
{
    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};

    const uint64_t key = getFriendKey(friendId, fileId);
    if (fileMap.contains(key)) {
        return &fileMap[key];
    }

    qWarning() << "findFile: File transfer with ID" << friendId << ':' << fileId << "doesn't exist";
    return nullptr;
}

void CoreFile::addFile(uint32_t friendId, uint32_t fileId, const ToxFile& file)
{
    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};
    const uint64_t key = getFriendKey(friendId, fileId);

    if (fileMap.contains(key)) {
        qWarning() << "addFile: Overwriting existing file transfer with same ID" << friendId << ':'
                   << fileId;
    }

    fileMap.insert(key, file);
}

void CoreFile::removeFile(uint32_t friendId, uint32_t fileId)
{
    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};
    const uint64_t key = getFriendKey(friendId, fileId);
    if (!fileMap.contains(key)) {
        qWarning() << "removeFile: No such file in queue";
        return;
    }
    const bool savedTransferChanged = fileMap[key].canResume();
    fileMap[key].file->close();
    fileMap.remove(key);
    if (savedTransferChanged) savePendingTransfers();
}

QString CoreFile::getCleanFileName(QString filename)
{
    // First, strip any path information from the filename to prevent path traversal
    filename = QFileInfo(filename).fileName();
    // Now, replace characters that are invalid in filenames on some systems
    const QRegularExpression regex{QStringLiteral(R"([<>:"/\\|?*])")};
    filename.replace(regex, "_");

    return filename;
}

void CoreFile::onFileReceiveCallback(Tox* tox, uint32_t friendId, uint32_t fileId, uint32_t kind,
                                     uint64_t filesize, const uint8_t* fname, size_t fnameLen,
                                     void* vCore)
{
    Core* core = static_cast<Core*>(vCore);
    CoreFile* coreFile = core->getCoreFile();
    auto filename = ToxString(fname, fnameLen);
    const ToxPk friendPk = core->getFriendPublicKey(friendId);

    if (kind == TOX_FILE_KIND_AVATAR) {
        // 【自定义修改】彻底禁用空头像握手包，不接收、不显示、不触发头像移除
        if (filesize == 0u) {
            qDebug("Received empty avatar request %u:%u, ignoring (disabled)", friendId, fileId);
            Tox_Err_File_Control err;
            tox_file_control(tox, friendId, fileId, TOX_FILE_CONTROL_CANCEL, &err);
            PARSE_ERR(err);
            return;
        }
        if (!ToxClientStandards::IsValidAvatarSize(filesize)) {
            qWarning("Received avatar request from %u with size %lu."
                     " The max size allowed for avatars is %lu. Cancelling transfer.",
                     friendId, static_cast<unsigned long>(filesize),
                     static_cast<unsigned long>(ToxClientStandards::MaxAvatarSize));
            Tox_Err_File_Control err;
            tox_file_control(tox, friendId, fileId, TOX_FILE_CONTROL_CANCEL, &err);
            PARSE_ERR(err);
            return;
        }
        Q_ASSERT(tox_hash_length() <= tox_file_id_length());
        std::vector<uint8_t> avatarHash(tox_file_id_length());
        Tox_Err_File_Get fileGetErr;
        tox_file_get_file_id(tox, friendId, fileId, avatarHash.data(), &fileGetErr);
        if (!PARSE_ERR(fileGetErr)) {
            return;
        }
        const QByteArray avatarBytes(reinterpret_cast<const char*>(avatarHash.data()),
                                     tox_hash_length());
        // 必须先登记再通知 Profile 决定是否接受，后续分片只进入头像内存缓冲。
        ToxFile avatar{fileId, friendId, {}, {}, filesize, ToxFile::RECEIVING};
        avatar.fileKind = TOX_FILE_KIND_AVATAR;
        avatar.resumeFileId = QByteArray(reinterpret_cast<const char*>(avatarHash.data()), avatarHash.size());
        coreFile->addFile(friendId, fileId, avatar);
        emit core->fileAvatarOfferReceived(friendId, fileId, avatarBytes, filesize);
        return;
    }
    const auto cleanFileName = CoreFile::getCleanFileName(filename.getQString());
    if (cleanFileName != filename.getQString()) {
        qDebug() << "Cleaned invalid incoming filename";
        filename = ToxString(cleanFileName);
        emit coreFile->fileNameChanged(friendPk);
    }

    // 过滤 0 字节的非头像文件请求：这类请求通常是误发的空文件（如头像同步的空请求
    // 漏过 AVATAR 判定），不应在聊天窗口中显示为打不开的 0kb 文件，直接取消
    if (filesize == 0u && kind != TOX_FILE_KIND_AVATAR) {
        qDebug("Received 0-byte data file request %u:%u, ignoring.", friendId, fileId);
        Tox_Err_File_Control err;
        tox_file_control(tox, friendId, fileId, TOX_FILE_CONTROL_CANCEL, &err);
        PARSE_ERR(err);
        return;
    }

    qDebug("Received file request %u:%u kind %u", friendId, fileId, kind);

    ToxFile file{fileId, friendId, filename.getQString(), "", filesize, ToxFile::RECEIVING};
    file.fileKind = kind;
    if (!file.isChatFile()) {
        // 兼容旧版误续传的无名头像：拒绝无名/内部传输，不按大小屏蔽真实文件。
        Tox_Err_File_Control err;
        tox_file_control(tox, friendId, fileId, TOX_FILE_CONTROL_CANCEL, &err);
        PARSE_ERR(err);
        return;
    }
    file.resumeFileId.resize(tox_file_id_length());
    Tox_Err_File_Get fileGetErr;
    tox_file_get_file_id(tox, friendId, fileId,
                         reinterpret_cast<uint8_t*>(file.resumeFileId.data()), &fileGetErr);
    if (!PARSE_ERR(fileGetErr)) {
        return;
    }

    // 方案 A：若该 fileId 命中群聊大文件好友直传映射，直接归位到原群聊卡片，不进入单聊窗口
    if (coreFile->friendRouteReceives.contains(file.resumeFileId)) {
        const FriendRouteReceive route = coreFile->friendRouteReceives.value(file.resumeFileId);
        uint64_t seekOffset = 0;
        if (ToxFile* confFile = coreFile->findConferenceFile(route.conferenceId, route.confFileId, false)) {
            seekOffset = confFile->conferenceContiguousBytes;
            if (confFile->file && confFile->file->isOpen()) {
                confFile->file->close();
            }
        }
        file.isConference = true;
        file.conferenceId = route.conferenceId;
        file.conferenceSenderPk = route.senderPk;
        file.conferenceSenderPeerId = route.senderPeerId;
        file.conferenceUsePrivateAck = route.usePrivateAck;
        file.setFilePath(route.savePath);
        if (!file.open(true)) {
            qWarning() << "onFileReceiveCallback: Unable to open friend-routed group file"
                       << route.savePath;
            Tox_Err_File_Control cancelErr;
            tox_file_control(tox, friendId, fileId, TOX_FILE_CONTROL_CANCEL, &cancelErr);
            PARSE_ERR(cancelErr);
            return;
        }
        if (seekOffset > 0 && seekOffset < filesize) {
            Tox_Err_File_Seek seekErr;
            if (tox_file_seek(tox, friendId, fileId, seekOffset, &seekErr) && PARSE_ERR(seekErr)) {
                file.file->seek(static_cast<qint64>(seekOffset));
                file.progress.addSample(seekOffset);
            }
        }
        coreFile->addFile(friendId, fileId, file);
        Tox_Err_File_Control resumeErr;
        if (!tox_file_control(tox, friendId, fileId, TOX_FILE_CONTROL_RESUME, &resumeErr)
            || !PARSE_ERR(resumeErr)) {
            coreFile->removeFile(friendId, fileId);
            return;
        }
        file.status = ToxFile::TRANSMITTING;
        if (ToxFile* tracked = coreFile->findFile(friendId, fileId)) {
            tracked->status = ToxFile::TRANSMITTING;
        }
        qInfo().nospace() << "[ConfTransfer] 接收启用好友直传通道 grp=" << route.conferenceId
                          << " confFileId=" << route.confFileId << " friend=" << friendId
                          << " 大小=" << filesize << "字节";
        emit coreFile->fileTransferInfo(file);
        return;
    }

    if (kind == TOX_FILE_KIND_DATA) {
        const QString recvName = filename.getQString();
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        bool expiredSharedRoute = false;
        for (int i = coreFile->sharedRouteReceives.size() - 1; i >= 0; --i) {
            const auto& route = coreFile->sharedRouteReceives.at(i);
            if (route.expiresAtMs > 0 && route.expiresAtMs <= nowMs) {
                expiredSharedRoute |= route.friendId == friendId && route.fileName == recvName;
                coreFile->sharedRouteReceives.removeAt(i);
            }
        }
        if (expiredSharedRoute) {
            Tox_Err_File_Control cancelErr;
            tox_file_control(tox, friendId, fileId, TOX_FILE_CONTROL_CANCEL, &cancelErr);
            PARSE_ERR(cancelErr);
            return;
        }
        for (int i = 0; i < coreFile->sharedRouteReceives.size(); ++i) {
            const auto& route = coreFile->sharedRouteReceives.at(i);
            if (route.friendId == friendId && route.fileName == recvName) {
                const SharedRouteReceive matched = coreFile->sharedRouteReceives.takeAt(i);
                file.sharedRequestId = matched.requestId;
                if (matched.fileSize >= 0 && matched.fileSize != static_cast<qint64>(filesize)) {
                    Tox_Err_File_Control cancelErr;
                    tox_file_control(tox, friendId, fileId, TOX_FILE_CONTROL_CANCEL, &cancelErr);
                    PARSE_ERR(cancelErr);
                    emit coreFile->sharedFileTransferCancelled(file);
                    return;
                }
                if (matched.exclusiveCreate
                    && QDir(QFileInfo(matched.savePath).absolutePath()).canonicalPath()
                        != matched.expectedParentPath) {
                    Tox_Err_File_Control cancelErr;
                    tox_file_control(tox, friendId, fileId, TOX_FILE_CONTROL_CANCEL, &cancelErr);
                    PARSE_ERR(cancelErr);
                    emit coreFile->sharedFileTransferCancelled(file);
                    return;
                }
                if (!matched.exclusiveCreate) {
                    QDir().mkpath(QFileInfo(matched.savePath).absolutePath());
                }
                file.setFilePath(matched.savePath);
                if (!file.open(true, matched.exclusiveCreate)) {
                    qWarning() << "onFileReceiveCallback: Unable to open shared cabinet savePath"
                               << matched.savePath;
                    Tox_Err_File_Control cancelErr;
                    tox_file_control(tox, friendId, fileId, TOX_FILE_CONTROL_CANCEL, &cancelErr);
                    PARSE_ERR(cancelErr);
                    emit coreFile->sharedFileTransferCancelled(file);
                    return;
                }
                file.sharedUpload = matched.exclusiveCreate;
                coreFile->addFile(friendId, fileId, file);
                Tox_Err_File_Control resumeErr;
                if (!tox_file_control(tox, friendId, fileId, TOX_FILE_CONTROL_RESUME, &resumeErr)
                    || !PARSE_ERR(resumeErr)) {
                    discardSharedUpload(file);
                    coreFile->removeFile(friendId, fileId);
                    emit coreFile->sharedFileTransferCancelled(file);
                    return;
                }
                file.status = ToxFile::TRANSMITTING;
                if (ToxFile* tracked = coreFile->findFile(friendId, fileId)) {
                    tracked->status = ToxFile::TRANSMITTING;
                }
                emit coreFile->sharedFileTransferInfo(file);
                return;
            }
        }
    }

    coreFile->addFile(friendId, fileId, file);
    // 检查是否匹配已断线的接收文件，若是则自动接受续传
    const bool resumed =
        kind != TOX_FILE_KIND_AVATAR
        && coreFile->tryAutoResumeRecv(friendId, fileId, filename.getQString(), filesize);
    if (kind != TOX_FILE_KIND_AVATAR && !resumed) {
        emit coreFile->fileReceiveRequested(file);
    }
}

// TODO(sudden6): This whole method is a mess but needed to get stuff working for now
/* 【头像诊断】这是"接受头像传输"的真正开关。
 *
 * 若这行出现且跟着一条 Warning（RESUME 失败），说明协议层拒绝了传输，
 * 错误码会直接说明原因（例如好友已离线、文件号失效）。
 * 若这行出现后没有 Warning，但始终收不到"收完"——
 * 说明传输发起了却没数据到达，要查网络或对方是否真的发了。 */
void CoreFile::handleAvatarOffer(uint32_t friendId, uint32_t fileId, bool accept, uint64_t filesize)
{
    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};
    ToxFile* file = findFile(friendId, fileId);
    if (!file || file->fileKind != TOX_FILE_KIND_AVATAR
        || file->direction != ToxFile::RECEIVING
        || file->progress.getFileSize() != filesize) {
        return;
    }

    if (!accept) {
        // If it's an avatar but we already have it cached, cancel
        qDebug().nospace() << "[AvatarDiag] 控制: 好友" << friendId
                          << " 的头像报价被拒(本地已有相同头像)";
    Tox_Err_File_Control err;
        tox_file_control(tox, friendId, fileId, TOX_FILE_CONTROL_CANCEL, &err);
        PARSE_ERR(err);
        removeFile(friendId, fileId);
    return;
    }

    Tox_Err_File_Control err;
    tox_file_control(tox, friendId, fileId, TOX_FILE_CONTROL_RESUME, &err);
    if (!PARSE_ERR(err)) {
     qWarning().nospace() << "[AvatarDiag] 控制: 接受头像传输失败! 好友=" << friendId
    << " 文件号=" << fileId << " 错误码=" << static_cast<int>(err)
 << " (" << tox_err_file_control_to_string(err) << ")";
        removeFile(friendId, fileId);
        return;
    }
    file->status = ToxFile::TRANSMITTING;

    qDebug().nospace() << "[AvatarDiag] 控制: 已接受好友" << friendId
       << " 的头像传输, 等待数据到达";
}

void CoreFile::onFileControlCallback(Tox* tox, uint32_t friendId, uint32_t fileId,
                                     Tox_File_Control control, void* vCore)
{
    std::ignore = tox;
    Core* core = static_cast<Core*>(vCore);
    CoreFile* coreFile = core->getCoreFile();
    ToxFile* file = coreFile->findFile(friendId, fileId);
    if (file == nullptr) {
        qWarning("onFileControlCallback: No such file in queue");
        return;
    }

    if (control == TOX_FILE_CONTROL_CANCEL) {
        if (file->fileKind != TOX_FILE_KIND_AVATAR)
            qDebug() << "File transfer" << friendId << ":" << fileId << "cancelled by friend";
        file->status = ToxFile::CANCELED;
        discardSharedUpload(*file);
        if (file->sharedRequestId != 0) {
            emit coreFile->sharedFileTransferCancelled(*file);
        } else if (file->isChatFile()) {
            emit coreFile->fileTransferCancelled(*file);
        }
        coreFile->removeFile(friendId, fileId);
    } else if (control == TOX_FILE_CONTROL_PAUSE) {
        qDebug() << "onFileControlCallback: Received pause for file" << friendId << ":" << fileId;
        file->pauseStatus.remotePause();
        file->status = ToxFile::PAUSED;
        if (file->isChatFile()) emit coreFile->fileTransferRemotePausedUnpaused(*file, true);
    } else if (control == TOX_FILE_CONTROL_RESUME) {
        if (file->direction == ToxFile::SENDING && file->fileKind == TOX_FILE_KIND_AVATAR)
            qDebug() << "Avatar transfer" << fileId << "to friend" << friendId << "accepted";
        else
            qDebug() << "onFileControlCallback: Received resume for file" << friendId << ":" << fileId;
        file->pauseStatus.remoteResume();
        file->status = file->pauseStatus.paused() ? ToxFile::PAUSED : ToxFile::TRANSMITTING;
        if (file->isChatFile()) emit coreFile->fileTransferRemotePausedUnpaused(*file, false);
    } else {
        qWarning() << "Unhandled file control" << control << " for file" << friendId << ':' << fileId;
    }
}

void CoreFile::onFileDataCallback(Tox* tox, uint32_t friendId, uint32_t fileId, uint64_t pos,
                                  size_t length, void* vCore)
{

    Core* core = static_cast<Core*>(vCore);
    CoreFile* coreFile = core->getCoreFile();
    ToxFile* file = coreFile->findFile(friendId, fileId);
    if (file == nullptr) {
        qWarning("onFileDataCallback: No such file in queue");
        return;
    }

    // 偏移由接收端在接受传输前指定，发送端严格响应本次分片请求的位置。

    // If we reached EOF, ack and cleanup the transfer
    if (length == 0u) {
        file->status = ToxFile::FINISHED;
        if (file->isConference && coreFile->friendRouteSends.contains(file->resumeFileId)) {
            const FriendRouteSend route = coreFile->friendRouteSends.take(file->resumeFileId);
            auto stIt = coreFile->conferenceSendStates.find(route.confFileId);
            if (stIt != coreFile->conferenceSendStates.end() && stIt->active) {
                stIt->donePeers.insert(route.peerId);
                if (stIt->firstDoneAtMs == 0) {
                    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
                    stIt->firstDoneAtMs = nowMs;
                    const qint64 elapsedMs = qMax<qint64>(1, nowMs - stIt->startedAtMs);
                    const uint64_t totalBytes = stIt->file.progress.getFileSize();
                    const double rateKBps = (static_cast<double>(totalBytes) * 1000.0)
                                          / (static_cast<double>(elapsedMs) * 1024.0);
                    qInfo().nospace() << "[ConfTransfer] 发送完成(好友直传) fileId=" << route.confFileId
                                      << " 大小=" << totalBytes << "字节"
                                      << " 耗时=" << elapsedMs << "ms"
                                      << " 平均速率=" << QString::number(rateKBps, 'f', 1) << "KB/s";
                    ToxFile finished = stIt->file;
                    finished.status = ToxFile::FINISHED;
                    emit coreFile->conferenceFileTransferFinished(finished);
                }
            }
        } else if (file->sharedRequestId != 0) {
            emit coreFile->sharedFileTransferFinished(*file);
        } else if (file->fileKind != TOX_FILE_KIND_AVATAR) {
            emit coreFile->fileTransferFinished(*file);
        }
        coreFile->removeFile(friendId, fileId);
        return;
    }

    const std::unique_ptr<uint8_t[]> data(new uint8_t[length]);
    int64_t nread;

    if (file->fileKind == TOX_FILE_KIND_AVATAR) {
        QByteArray chunk = file->avatarData.mid(pos, length);
        nread = chunk.size();
        memcpy(data.get(), chunk.data(), nread);
    } else {
        file->file->seek(pos);
        nread = file->file->read(reinterpret_cast<char*>(data.get()), length);
        if (nread <= 0) {
            qWarning("onFileDataCallback: Failed to read from file");
            file->status = ToxFile::CANCELED;
            if (file->sharedRequestId != 0) {
                emit coreFile->sharedFileTransferCancelled(*file);
            } else {
                emit coreFile->fileTransferCancelled(*file);
            }
            Tox_Err_File_Send_Chunk err;
            tox_file_send_chunk(tox, friendId, fileId, pos, nullptr, 0, &err);
            PARSE_ERR(err);
            coreFile->removeFile(friendId, fileId);
            return;
        }
        file->progress.addSample(pos + static_cast<uint64_t>(nread));
#if QT_VERSION >= QT_VERSION_CHECK(6, 3, 0)
        file->hashGenerator->addData(QByteArrayView{data.get(), static_cast<qsizetype>(length)});
#else
        file->hashGenerator->addData(
            QByteArray{reinterpret_cast<const char*>(data.get()), static_cast<qsizetype>(length)});
#endif
    }

    Tox_Err_File_Send_Chunk err;
    tox_file_send_chunk(tox, friendId, fileId, pos, data.get(), nread, &err);
    if (!PARSE_ERR(err)) {
        return;
    }
    if (file->sharedRequestId != 0) {
        emit coreFile->sharedFileTransferInfo(*file);
    } else if (file->fileKind != TOX_FILE_KIND_AVATAR) {
        emit coreFile->fileTransferInfo(*file);
    }
}

void CoreFile::onFileRecvChunkCallback(Tox* tox, uint32_t friendId, uint32_t fileId, uint64_t position,
                                       const uint8_t* data, size_t length, void* vCore)
{
    Core* core = static_cast<Core*>(vCore);
    CoreFile* coreFile = core->getCoreFile();
    ToxFile* file = coreFile->findFile(friendId, fileId);
    if (file == nullptr) {
        qWarning("onFileRecvChunkCallback: No such file in queue");
        Tox_Err_File_Control err;
        tox_file_control(tox, friendId, fileId, TOX_FILE_CONTROL_CANCEL, &err);
        PARSE_ERR(err);
        return;
    }

    if (file->progress.getBytesSent() != position) {
        qWarning("onFileRecvChunkCallback: Received a chunk out-of-order, aborting transfer");
        if (file->sharedRequestId != 0) {
            file->status = ToxFile::CANCELED;
            discardSharedUpload(*file);
            emit coreFile->sharedFileTransferCancelled(*file);
        } else if (file->fileKind != TOX_FILE_KIND_AVATAR) {
            file->status = ToxFile::CANCELED;
            emit coreFile->fileTransferCancelled(*file);
        }
        Tox_Err_File_Control err;
        tox_file_control(tox, friendId, fileId, TOX_FILE_CONTROL_CANCEL, &err);
        PARSE_ERR(err);
        coreFile->removeFile(friendId, fileId);
        return;
    }

    if (length == 0u) {
        if (file->sharedUpload) {
            if (file->progress.getBytesSent() != file->progress.getFileSize()
                || !file->file->flush()) {
                file->status = ToxFile::CANCELED;
                discardSharedUpload(*file);
                emit coreFile->sharedFileTransferCancelled(*file);
                Tox_Err_File_Control err;
                tox_file_control(tox, friendId, fileId, TOX_FILE_CONTROL_CANCEL, &err);
                PARSE_ERR(err);
                coreFile->removeFile(friendId, fileId);
                return;
            }
            file->file->close();
        }
        file->status = ToxFile::FINISHED;
        if (file->fileKind == TOX_FILE_KIND_AVATAR) {
            QByteArray digest(tox_hash_length(), 0);
            tox_hash(reinterpret_cast<uint8_t*>(digest.data()),
                     reinterpret_cast<const uint8_t*>(file->avatarData.constData()), file->avatarData.size());
            const bool complete = qulonglong(file->avatarData.size()) == file->progress.getFileSize()
                && digest == file->resumeFileId;
            const QImage pic = complete ? UntrustedImage::decode(file->avatarData) : QImage();
            qtoxDiagnosticEvent("头像同步", "头像接收完成", QStringLiteral("好友=%1 文件=%2 字节数=%3 完整且哈希一致=%4 可解码=%5")
                .arg(friendId).arg(fileId).arg(file->avatarData.size()).arg(complete).arg(!pic.isNull()), 2000, pic.isNull());
            if (!pic.isNull())
                emit core->friendAvatarChanged(core->getFriendPublicKey(friendId), file->avatarData);
        } else if (file->isConference && coreFile->friendRouteReceives.contains(file->resumeFileId)) {
            const FriendRouteReceive route = coreFile->friendRouteReceives.take(file->resumeFileId);
            if (file->file && file->file->isOpen()) {
                file->file->flush();
                file->file->close();
            }
            const uint64_t totalBytes = file->progress.getFileSize();
            qInfo().nospace() << "[ConfTransfer] 接收完成(好友直传) fileId=" << route.confFileId
                              << " 大小=" << totalBytes << "字节";
            const uint64_t confKey = coreFile->getConferenceKey(route.conferenceId, route.confFileId);
            coreFile->recentlyCompletedConferenceFiles.insert(
                confKey, {route.senderPeerId, route.usePrivateAck,
                          QDateTime::currentMSecsSinceEpoch(), file->fileName, totalBytes});
            coreFile->sendConferenceFileDone(route.conferenceId, route.confFileId, true,
                                             route.senderPeerId, route.usePrivateAck);
            QTimer::singleShot(350, coreFile, [coreFile, route]() {
                coreFile->sendConferenceFileDone(route.conferenceId, route.confFileId, true,
                                                 route.senderPeerId, route.usePrivateAck);
            });
            emit coreFile->fileTransferFinished(*file);
            if (coreFile->findConferenceFile(route.conferenceId, route.confFileId, false) != nullptr) {
                coreFile->removeConferenceFile(route.conferenceId, route.confFileId);
            }
            coreFile->scheduleSavePendingTransfers();
        } else if (file->sharedRequestId != 0) {
            emit coreFile->sharedFileTransferFinished(*file);
        } else {
            emit coreFile->fileTransferFinished(*file);
        }
      coreFile->removeFile(friendId, fileId);
        return;
    }

    if (file->fileKind == TOX_FILE_KIND_AVATAR) {
        if (length > ToxClientStandards::MaxAvatarSize - qulonglong(file->avatarData.size())
            || qulonglong(file->avatarData.size()) + length > file->progress.getFileSize()) {
            qtoxDiagnosticEvent("头像同步", "头像分片超出声明长度", QStringLiteral("好友=%1 文件=%2")
                .arg(friendId).arg(fileId), 2000, true);
            Tox_Err_File_Control cancelled;
            tox_file_control(tox, friendId, fileId, TOX_FILE_CONTROL_CANCEL, &cancelled);
            coreFile->removeFile(friendId, fileId);
            return;
        }
        file->avatarData.append(reinterpret_cast<const char*>(data), length);
    } else {
        const qint64 written = file->file->write(reinterpret_cast<const char*>(data), length);
        if (written != static_cast<qint64>(length)) {
            qWarning() << "receiveFileData: short write" << written << "of" << length;
            if (file->sharedUpload) {
                file->status = ToxFile::CANCELED;
                discardSharedUpload(*file);
                emit coreFile->sharedFileTransferCancelled(*file);
                Tox_Err_File_Control err;
                tox_file_control(tox, friendId, fileId, TOX_FILE_CONTROL_CANCEL, &err);
                PARSE_ERR(err);
                coreFile->removeFile(friendId, fileId);
                return;
            }
        }
    }
    file->progress.addSample(file->progress.getBytesSent() + length);
#if QT_VERSION >= QT_VERSION_CHECK(6, 3, 0)
    file->hashGenerator->addData(QByteArrayView{data, static_cast<qsizetype>(length)});
#else
    file->hashGenerator->addData(
        QByteArray{reinterpret_cast<const char*>(data), static_cast<qsizetype>(length)});
#endif

    if (file->sharedRequestId != 0) {
        emit coreFile->sharedFileTransferInfo(*file);
    } else if (file->fileKind != TOX_FILE_KIND_AVATAR) {
        emit coreFile->fileTransferInfo(*file);
    }
}

bool CoreFile::tryAutoResumeRecv(uint32_t friendId, uint32_t newFileId, const QString& fileName,
                                  uint64_t fileSize)
{
    const ToxFile* offered = findFile(friendId, newFileId);
    if (!offered) return false;
    const QByteArray offeredId = offered->resumeFileId;
    // 在 fileMap 中查找匹配的 BROKEN 接收文件
    for (const uint64_t key : fileMap.keys()) {
        if (key >> 32 != friendId)
            continue;
        ToxFile& oldFile = fileMap[key];
        if (!oldFile.canResume()) continue;
        if (oldFile.status != ToxFile::BROKEN || oldFile.direction != ToxFile::RECEIVING
            || oldFile.fileName != fileName || oldFile.progress.getFileSize() != fileSize
            || (!oldFile.resumeFileId.isEmpty() && !offeredId.isEmpty()
                && oldFile.resumeFileId != offeredId)) {
            continue;
        }
        // 部分文件须与已保存的偏移一致，避免把同名文件拼接到错误内容上。
        const QString savedPath = oldFile.filePath;
        const uint64_t bytesReceived = oldFile.progress.getBytesSent();
        const uint32_t oldFileNum = oldFile.fileNum;
        const QFileInfo partial(savedPath);
        if (!partial.isFile() || partial.size() < 0 || static_cast<uint64_t>(partial.size()) != bytesReceived
            || bytesReceived > fileSize) {
            qWarning() << "tryAutoResumeRecv: partial file missing or inconsistent";
            continue;
        }

        // 获取新文件条目（已由 onFileReceiveCallback 添加）
        ToxFile* newFile = findFile(friendId, newFileId);
        if (newFile == nullptr) {
            return false;
        }

        // 设置保存路径并打开文件
        newFile->setFilePath(savedPath);
        if (!newFile->open(true)) {
            qWarning() << "tryAutoResumeRecv: Cannot open file" << savedPath;
            newFile->setFilePath(QString());
            return false;
        }
        const auto abandonOffer = [newFile, fileSize] {
            newFile->file->close();
            newFile->setFilePath(QString());
            newFile->progress = ToxFileProgress(fileSize);
            return false;
        };

        // 跳转到已接收位置
        if (bytesReceived > 0 && !newFile->file->seek(bytesReceived)) return abandonOffer();

        // 恢复进度
        newFile->progress = ToxFileProgress(fileSize);
        newFile->progress.addSample(bytesReceived);

        // 必须在接收端、RESUME 之前告知核心已有偏移；发送端无权调用 seek。
        if (bytesReceived > 0) {
            Tox_Err_File_Seek seekErr;
            tox_file_seek(tox, friendId, newFileId, bytesReceived, &seekErr);
            if (!PARSE_ERR(seekErr)) return abandonOffer();
        }
        // 接受传输
        Tox_Err_File_Control err;
        tox_file_control(tox, friendId, newFileId, TOX_FILE_CONTROL_RESUME, &err);
        if (!PARSE_ERR(err)) {
            return abandonOffer();
        }

        // 只有协议确认继续后才丢弃旧记录，失败时允许稍后重试。
        removeFile(friendId, oldFileNum);
        newFile = findFile(friendId, newFileId);
        if (!newFile) return false;
        newFile->status = ToxFile::TRANSMITTING;
        emit fileTransferInfo(*newFile);
        qDebug() << "tryAutoResumeRecv: Auto-resumed receive file" << fileName << "from friend"
                 << friendId;
        return true;
    }
    return false;
}

void CoreFile::resumeBrokenFiles(uint32_t friendId)
{
    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};

    QVector<uint32_t> brokenFiles;
    for (const uint64_t key : fileMap.keys()) {
        if (key >> 32 != friendId)
            continue;
        if (fileMap[key].status == ToxFile::BROKEN
            && fileMap[key].direction == ToxFile::SENDING
            && fileMap[key].canResume()) {
            brokenFiles.append(fileMap[key].fileNum);
        }
    }
    for (const uint32_t fileNum : brokenFiles) {
        if (findFile(friendId, fileNum) != nullptr) {
            resumeFileSend(friendId, fileNum);
        }
    }
}

void CoreFile::onConnectionStatusChanged(uint32_t friendId, Status::Status state)
{
    if (state != Status::Status::Offline) {
        return;
    }

    // 收集需关闭的文件 key
    QVector<uint64_t> toClose;
    {
        const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};
        for (const uint64_t key : fileMap.keys()) {
            if (key >> 32 != friendId)
                continue;
            ToxFile& file = fileMap[key];
            if (!file.isChatFile()) {
                // 断线后的头像握手由头像广播链路处理，不持久化或作为普通文件重发。
                fileMap.remove(key);
                continue;
            }
            file.status = ToxFile::BROKEN;
            if (file.file && file.file->isOpen()) {
                toClose.append(key);
            }
        }
    }

    // 不持锁关闭文件、发射信号、写磁盘，避免阻塞核心线程
    for (const uint64_t key : toClose) {
        const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};
        if (fileMap.contains(key)) {
            ToxFile& file = fileMap[key];
            if (file.file && file.file->isOpen()) {
                file.file->close();
            }
            emit fileTransferBrokenUnbroken(file, true);
        }
    }
    savePendingTransfers();
}

void CoreFile::resumeFileSend(uint32_t friendId, uint32_t fileId)
{
    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};

    ToxFile* file = findFile(friendId, fileId);
    if (file == nullptr) {
        return;
    }

    if (file->status != ToxFile::BROKEN || file->direction != ToxFile::SENDING) {
        qWarning() << "resumeFileSend: File is not in BROKEN state or not sending";
        return;
    }

    if (!file->canResume()) {
        removeFile(friendId, fileId);
        return;
    }
    // 先确认真实磁盘内容可读，再发报价，避免向对方发送只有声明大小的空文件。
    auto source = std::make_shared<QFile>(file->filePath);
    if (!source->open(QIODevice::ReadOnly)
        || static_cast<uint64_t>(source->size()) != file->progress.getFileSize()) {
        qWarning() << "resumeFileSend: Source missing, unreadable or changed; no offer sent";
        return;
    }

    // 【修复】断点续传必须复用原 file_id：传 nullptr 会让 toxcore 生成全新随机 id，
    // 接收方无法识别为同一逻辑传输，消息区会重复出现卡死的"传输中"旧条目 + 新成功条目
    const uint8_t* fileIdData = nullptr;
    if (file->resumeFileId.size() == static_cast<int>(tox_file_id_length())) {
        fileIdData = reinterpret_cast<const uint8_t*>(file->resumeFileId.constData());
    } else {
        qWarning() << "resumeFileSend: 旧条目缺少有效 file_id，续传将退回新 id";
    }
    const ToxString fileName(file->fileName);
    Tox_Err_File_Send sendErr;
    const uint32_t newFileNum = tox_file_send(tox, friendId, TOX_FILE_KIND_DATA,
                                               file->progress.getFileSize(), fileIdData,
                                               fileName.data(), fileName.size(), &sendErr);
    if (!PARSE_ERR(sendErr)) {
        return;
    }

    // 保存进度信息，然后删除旧条目
    ToxFileProgress savedProgress = file->progress;
    const QString savedFileName = file->fileName;
    const QString savedFilePath = file->filePath;
    const uint64_t savedFileSize = file->progress.getFileSize();
    removeFile(friendId, fileId);

    // 创建新文件条目
    ToxFile newFile{newFileNum,
                    friendId,
                    savedFileName,
                    savedFilePath,
                    savedFileSize,
                    ToxFile::SENDING};
    newFile.resumeFileId.resize(tox_file_id_length());
    Tox_Err_File_Get fileGetErr;
    tox_file_get_file_id(tox, friendId, newFileNum,
                         reinterpret_cast<uint8_t*>(newFile.resumeFileId.data()), &fileGetErr);
    if (!PARSE_ERR(fileGetErr)) {
        return;
    }
    newFile.file = std::move(source);

    // 恢复进度
    newFile.progress = savedProgress;
    newFile.status = ToxFile::TRANSMITTING;

    addFile(friendId, newFileNum, newFile);
    emit fileTransferInfo(newFile);
}

QString CoreFile::pendingTransfersPath()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return dir + QStringLiteral("/pending_transfers.json");
}

QString CoreFile::activePendingTransfersPath() const
{
    if (tox != nullptr) {
        uint8_t selfPk[TOX_PUBLIC_KEY_SIZE];
        tox_self_get_public_key(tox, selfPk);
        const QString pkPrefix =
            QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(selfPk), 8).toHex());
        const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        return QStringLiteral("%1/pending_transfers_%2.json").arg(dir, pkPrefix);
    }
    return pendingTransfersPath();
}

void CoreFile::savePendingTransfers()
{
    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};
    QJsonArray arr;
    for (const ToxFile& file : fileMap) {
        if (!file.canResume()) continue;
        // 只保存 BROKEN/TRANSMITTING 状态的传输（发送和接收均保存）
        if (file.status != ToxFile::BROKEN && file.status != ToxFile::TRANSMITTING) {
            continue;
        }
        QJsonObject obj;
        obj[QStringLiteral("fileKind")] = static_cast<int>(file.fileKind);
        obj[QStringLiteral("direction")] = static_cast<int>(file.direction);
        obj[QStringLiteral("friendId")] = static_cast<qint64>(file.friendId);
        obj[QStringLiteral("fileName")] = file.fileName;
        obj[QStringLiteral("filePath")] = file.filePath;
        obj[QStringLiteral("fileSize")] = static_cast<qint64>(file.progress.getFileSize());
        obj[QStringLiteral("bytesSent")] = static_cast<qint64>(file.progress.getBytesSent());
        obj[QStringLiteral("resumeFileId")] = QString::fromLatin1(file.resumeFileId.toHex());
        arr.append(obj);
    }

    // 【自定义修改】保存群聊文件的进行中任务（发送与接收，均用于断点续传）
    for (const ToxFile& file : conferenceFileMap) {
        if (file.status != ToxFile::BROKEN && file.status != ToxFile::TRANSMITTING) {
            continue;
        }
        QJsonObject obj;
        obj[QStringLiteral("isConference")] = true;
        obj[QStringLiteral("direction")] = static_cast<int>(file.direction);
        obj[QStringLiteral("conferenceId")] = static_cast<qint64>(file.conferenceId);
        obj[QStringLiteral("fileId")] = static_cast<qint64>(file.fileNum);
        obj[QStringLiteral("fileName")] = file.fileName;
        obj[QStringLiteral("filePath")] = file.filePath;
        obj[QStringLiteral("fileSize")] = static_cast<qint64>(file.progress.getFileSize());
        obj[QStringLiteral("bytesSent")] = static_cast<qint64>(file.progress.getBytesSent());
        if (file.direction == ToxFile::SENDING) {
            const auto st = conferenceSendStates.constFind(file.fileNum);
            obj[QStringLiteral("chunkSeq")] =
                static_cast<qint64>(st != conferenceSendStates.constEnd() ? st->chunkSeq : 0);
            obj[QStringLiteral("persistentIdHex")] =
                st != conferenceSendStates.constEnd() ? st->persistentIdHex : QString();
        } else {
            obj[QStringLiteral("chunkSeq")] = 0;
            obj[QStringLiteral("persistentIdHex")] = file.conferencePersistentIdHex;
        }
        arr.append(obj);
    }

    const QString savePath = activePendingTransfersPath();
    if (arr.isEmpty()) {
        QFile::remove(savePath);
        return;
    }

    QDir().mkpath(QFileInfo(savePath).absolutePath());
    QSaveFile saveFile(savePath);
    if (!saveFile.open(QIODevice::WriteOnly)) {
        qWarning() << "savePendingTransfers: Cannot open file for writing" << savePath
                   << saveFile.errorString();
        return;
    }
    saveFile.write(QJsonDocument(arr).toJson());
    if (!saveFile.commit()) {
        qWarning() << "savePendingTransfers: Failed to commit" << savePath << saveFile.errorString();
    }
}

void CoreFile::loadPendingTransfers()
{
    QFile file(activePendingTransfersPath());
    if (!file.exists()) {
        file.setFileName(pendingTransfersPath());
    }
    if (!file.open(QIODevice::ReadOnly)) {
        // 没有持久化文件或无法读取，属于正常情况
        return;
    }

    QJsonParseError parseErr;
    QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseErr);
    if (parseErr.error != QJsonParseError::NoError) {
        qWarning() << "loadPendingTransfers: Parse error" << parseErr.errorString();
        return;
    }

    const QJsonArray arr = doc.array();
    uint32_t tempFileNum = UINT32_MAX;
    for (const QJsonValue& val : arr) {
        const QJsonObject obj = val.toObject();
        const auto direction = static_cast<ToxFile::FileDirection>(
            obj.value(QStringLiteral("direction")).toInt(static_cast<int>(ToxFile::SENDING)));
        const QString fileName = obj[QStringLiteral("fileName")].toString();
        const QString filePath = obj[QStringLiteral("filePath")].toString();
        const uint64_t fileSize = static_cast<uint64_t>(obj[QStringLiteral("fileSize")].toDouble());
        const uint64_t bytesSent =
            static_cast<uint64_t>(obj[QStringLiteral("bytesSent")].toDouble());

        // 【自定义修改】群聊文件续传恢复
        if (obj.value(QStringLiteral("isConference")).toBool()) {
            const uint32_t conferenceId =
                static_cast<uint32_t>(obj[QStringLiteral("conferenceId")].toInt());
            const uint32_t fileId = static_cast<uint32_t>(obj[QStringLiteral("fileId")].toInt());
            const uint32_t chunkSeq =
                static_cast<uint32_t>(obj[QStringLiteral("chunkSeq")].toInt());
            const QString persistentIdHex = obj[QStringLiteral("persistentIdHex")].toString();

            ToxFile toxFile{conferenceId, fileName, filePath, fileSize, direction};
            toxFile.fileNum = fileId;
            toxFile.status = ToxFile::BROKEN;
            toxFile.progress = ToxFileProgress(fileSize);
            toxFile.progress.addSample(bytesSent);

            if (direction == ToxFile::SENDING) {
                // 无持久 ID 的旧数据无法在重启后匹配群，直接丢弃，避免遗留僵尸条目
                if (persistentIdHex.isEmpty()) {
                    qWarning() << "loadPendingTransfers: Drop conference send without persistentId"
                               << fileName;
                    continue;
                }
                // fileId 冲突保护：不同群的发送任务若 fileId 相同，丢弃后加载的（避免覆盖）
                if (conferenceSendStates.contains(fileId)) {
                    qWarning() << "loadPendingTransfers: Drop conference send with duplicate fileId"
                               << fileId << fileName;
                    continue;
                }
                const uint64_t confKey = getConferenceKey(conferenceId, fileId);
                conferenceSendingKeys.insert(confKey);
                ConferenceFileSendState& st = conferenceSendStates[fileId];
                st.bytesSent = bytesSent;
                st.ackedOffset = bytesSent;
                st.chunkSeq = chunkSeq;
                st.conferenceId = conferenceId;
                st.fileId = fileId;
                st.confKey = confKey;
                st.file = toxFile;
                st.active = true;
                st.announceSent = false;
                st.acceptedByReceiver = false;
                st.waitAcceptMs = 0;
                st.completeSent = false;
                st.waitDoneMs = 0;
                st.eofReached = false;
                st.lastProgressAckAtMs = 0;
                st.firstDoneAtMs = 0;
                st.persistentIdHex = persistentIdHex;
                // 不立即调度：等待群重新加入（onConferenceJoined）后自动续传
                addConferenceFile(conferenceId, fileId, toxFile);
                emit conferenceFileTransferInfo(toxFile);
                qDebug() << "loadPendingTransfers: Restored conference send" << fileName
                         << "conf" << conferenceId << "fileId" << fileId << "offset" << bytesSent;
            } else {
                // 接收端恢复：保留磁盘已写部分，收到 announce 后自动 ACCEPT 继续
                toxFile.conferencePersistentIdHex = persistentIdHex;
                toxFile.conferenceContiguousBytes = bytesSent;
                addConferenceFile(conferenceId, fileId, toxFile);
                ToxFile* saved = findConferenceFile(conferenceId, fileId);
                if (saved != nullptr && !filePath.isEmpty()) {
                    saved->setFilePath(filePath);
                    if (saved->open(true)) {
                        if (bytesSent > 0) {
                            saved->file->seek(static_cast<qint64>(bytesSent));
                        }
                        saved->status = ToxFile::TRANSMITTING;
                        qDebug() << "loadPendingTransfers: Restored conference recv" << fileName
                                 << "conf" << conferenceId << "fileId" << fileId
                                 << "received" << bytesSent;
                    }
                }
                emit conferenceFileTransferInfo(toxFile);
            }
            scheduleSavePendingTransfers();
            continue;
        }

        const uint32_t friendId = static_cast<uint32_t>(obj[QStringLiteral("friendId")].toInt());
        const QString resumeFileIdHex = obj[QStringLiteral("resumeFileId")].toString();

        // 旧缓存未记录种类：头像残留的文件名及路径为空，按统一可续传规则丢弃。
        // 新缓存显式记录种类，只恢复真实普通文件，不删除任何磁盘文件或配置。
        if (obj.value(QStringLiteral("fileKind")).toInt(TOX_FILE_KIND_DATA) != TOX_FILE_KIND_DATA) {
            continue;
        }

        // 使用自减编号作为临时 fileNum，避免多个文件 key 冲突
        ToxFile toxFile{tempFileNum--, friendId, fileName, filePath, fileSize, direction};
        if (!toxFile.canResume()) continue;
        toxFile.status = ToxFile::BROKEN;
        toxFile.resumeFileId = QByteArray::fromHex(resumeFileIdHex.toLatin1());
        toxFile.progress = ToxFileProgress(fileSize);
        toxFile.progress.addSample(bytesSent);

        addFile(friendId, toxFile.fileNum, toxFile);
        emit fileTransferBrokenUnbroken(toxFile, true);
        qDebug() << "loadPendingTransfers: Restored pending"
                 << (direction == ToxFile::SENDING ? "send" : "recv") << fileName
                 << "for friend" << friendId;
    }

    // 加载后删除持久化文件，防止重复加载
    file.remove();
}

// ============== 群聊文件传输实现 ==============

/* 自定义数据 opcode */
static constexpr uint8_t OPCODE_FILE_ANNOUNCE = 0x01;
static constexpr uint8_t OPCODE_FILE_CHUNK    = 0x02;
static constexpr uint8_t OPCODE_FILE_COMPLETE = 0x03;
static constexpr uint8_t OPCODE_FILE_CANCEL   = 0x04;
static constexpr uint8_t OPCODE_FILE_ACCEPT   = 0x08;  // 【自定义修改】接收方接受文件，请求发送方开始发送分片
static constexpr uint8_t OPCODE_FILE_DONE     = 0x09;  // 【自定义修改】接收方收齐文件后回执，发送方据此结束
static constexpr uint8_t OPCODE_MESSAGE_RECALL = 0x05;  // 消息撤回
static constexpr uint8_t OPCODE_MESSAGE_REPLY  = 0x06;  // 引用回复
static constexpr uint8_t OPCODE_MESSAGE_REACT  = 0x07;  // 消息反应
static constexpr uint8_t OPCODE_MESSAGE_EDIT   = 0x0E;  // 消息编辑
static constexpr uint8_t OPCODE_MESSAGE_PIN    = 0x15;  // 消息置顶
static constexpr uint8_t OPCODE_MESSAGE_UNPIN  = 0x16;  // 取消置顶
static constexpr uint8_t OPCODE_ADMIN_SET      = 0x10;  // 设置/取消管理员（创始人专用）
static constexpr uint8_t OPCODE_KICK_PEER      = 0x12;  // 踢出成员（管理员/创始人专用）
static constexpr uint8_t OPCODE_AVATAR_SYNC     = 0x13; // 群头像广播（分片传输 PNG）
static constexpr uint8_t OPCODE_DESC_SYNC       = 0x14; // 群简介广播（空 payload = 请求）
/* 离线消息恢复 opcode */
static constexpr uint8_t OPCODE_HISTORY_QUERY   = 0x20; // 查询历史消息（新成员加入时发起）
static constexpr uint8_t OPCODE_HISTORY_MESSAGE = 0x21; // 单条历史消息回复
static constexpr uint8_t OPCODE_HISTORY_END     = 0x22; // 历史同步结束

/* 每个群聊消息最大可用数据（1363）减去首字节 opcode */
static constexpr size_t MAX_CONFERENCE_CHUNK_PAYLOAD = 1363 - 1;
/* 文件分片格式：[opcode(1)][file_id(4)][chunk_seq(4)][data(n)]，数据部分最大长度。
 * 预留余量（远低于 toxcore 单包上限），避免个别 toxcore 版本对 custom data 长度判定更严时整包被丢弃。 */
static constexpr size_t MAX_CONFERENCE_CHUNK_DATA = Group::FileWindow::ChunkDataMaxBytes;
static constexpr uint64_t kFriendRouteThresholdBytes = 256ULL * 1024ULL;

static QByteArray buildConferenceFriendRouteId(const ConferenceId& persistentId, uint32_t confFileId)
{
    QByteArray seed;
    seed.append("QTOX_GRP_FRIEND_FILE_V1:");
    seed.append(persistentId.getByteArray());
    seed.append(':');
    seed.append(QByteArray::number(confFileId));
    return QCryptographicHash::hash(seed, QCryptographicHash::Sha256);
}

bool CoreFile::tryFindOnlineFriendByPk(const ToxPk& pk, uint32_t& outFriendId) const
{
    if (tox == nullptr || pk.isEmpty()) {
        return false;
    }
    Tox_Err_Friend_By_Public_Key err = TOX_ERR_FRIEND_BY_PUBLIC_KEY_OK;
    const uint32_t friendId = tox_friend_by_public_key(tox, pk.getData(), &err);
    if (err != TOX_ERR_FRIEND_BY_PUBLIC_KEY_OK) {
        return false;
    }
    Tox_Err_Friend_Query connErr = TOX_ERR_FRIEND_QUERY_OK;
    const Tox_Connection conn = tox_friend_get_connection_status(tox, friendId, &connErr);
    if (connErr != TOX_ERR_FRIEND_QUERY_OK || conn == TOX_CONNECTION_NONE) {
        return false;
    }
    outFriendId = friendId;
    return true;
}

bool CoreFile::sendConferenceCustomData(uint32_t conferenceId, const uint8_t* data, size_t length)
{
    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};
    // 禁止在持有 coreLoopLock 时阻塞睡眠，直接交由公用群通道发出并返回结果
    return Group::SyncTransport::sendBroadcast(tox, conferenceId, data, length);
}

bool CoreFile::sendConferenceCustomDataToPeer(uint32_t conferenceId, uint32_t peerId,
                                                const uint8_t* data, size_t length)
{
    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};
    return Group::SyncTransport::sendToPeer(tox, conferenceId, peerId, data, length);
}

/* 【自定义修复】编辑/撤回/反应的低频指令延迟补救发送。
 * NGC 的 send_gc_lossless_packet_all_peers 在"群内有 peer 但全部未确认(confirmed_peers==0)"
 * 时会返回成功，qTox 误以为已发出，实际一个字节都没投递（刚重连/刚进群时最易发生）。
 * 这里延迟一段时间后重新发送，覆盖该未确认窗口；接收端指令幂等，重发无害。 */
void CoreFile::sendConferenceCustomDataDelayed(uint32_t conferenceId, QByteArray packet, int delayMs)
{
    auto* timer = new QTimer(this);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, this, [this, conferenceId, packet]() {
        sendConferenceCustomData(conferenceId, reinterpret_cast<const uint8_t*>(packet.constData()),
                                 static_cast<size_t>(packet.size()));
    });
    connect(timer, &QTimer::timeout, timer, &QTimer::deleteLater);
    timer->start(delayMs);
}

bool CoreFile::isConferenceFileSizeAllowed(long long filesize)
{
    constexpr long long maxConferenceFileSize = 1LL * 1024LL * 1024LL;
    return filesize >= 0 && filesize <= maxConferenceFileSize;
}

void CoreFile::sendConferenceFile(uint32_t conferenceId, QString filename, QString filePath,
                                   long long filesize)
{
    if (filesize < 0) {
        qWarning() << "sendConferenceFile: Invalid file size" << filesize << filename;
        emit conferenceFileSendFailed(conferenceId, filename);
        return;
    }
    if (!isConferenceFileSizeAllowed(filesize)) {
        qWarning() << "sendConferenceFile: File exceeds 1 MiB group limit" << filesize << filename;
        emit conferenceFileSizeLimitExceeded(conferenceId, filename, filesize);
        return;
    }

    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};

    const uint32_t fileId = allocateConferenceFileId(conferenceId);

    ToxFile file{conferenceId, filename, filePath,
                 static_cast<uint64_t>(filesize), ToxFile::SENDING};
    file.fileNum = fileId;
    if (core != nullptr) {
        file.resumeFileId =
            buildConferenceFriendRouteId(core->getConferencePersistentId(conferenceId), fileId);
    }
    // 【自定义修改】记录发送方=自己，用于聊天记录归属
    {
        uint8_t selfPk[TOX_PUBLIC_KEY_SIZE];
        tox_self_get_public_key(tox, selfPk);
        file.conferenceSenderPk = ToxPk(selfPk);
    }
    if (!file.open(false)) {
        qWarning() << "sendConferenceFile: Can't open file, error:" << file.file->errorString();
        emit conferenceFileSendFailed(conferenceId, filename);
        return;
    }
    const qint64 actualFileSize = file.file->size();
    if (!isConferenceFileSizeAllowed(actualFileSize)) {
        qWarning() << "sendConferenceFile: Source file exceeds 1 MiB group limit"
                   << actualFileSize << filename;
        emit conferenceFileSizeLimitExceeded(conferenceId, filename, actualFileSize);
        return;
    }

    addConferenceFile(conferenceId, fileId, file);

    // 加入发送跟踪集合，用于过滤 loopback
    const uint64_t confKey = getConferenceKey(conferenceId, fileId);
    conferenceSendingKeys.insert(confKey);

    // 【自定义修改】先以 INITIALIZING 发出，让 SessionChatLog 创建聊天条目；
    // 再改为 TRANSMITTING 发出，让 UI 切换到传输状态。不能跳过 INITIALIZING，
    // 否则 SessionChatLog::onFileUpdated 会因 status != INITIALIZING 直接 return，条目永远不创建。
    emit conferenceFileTransferInfo(file);
    file.status = ToxFile::TRANSMITTING;
    if (ToxFile* tracked = findConferenceFile(conferenceId, fileId)) {
        tracked->status = ToxFile::TRANSMITTING;
    }
    emit conferenceFileTransferInfo(file);

    // 【自定义修改】准备异步发送上下文：announce 与所有分片都在事件循环里发送，
    // 不阻塞点击发送的调用线程。
    ConferenceFileSendState& state = conferenceSendStates[fileId];
    state.bytesSent = 0;
    state.ackedOffset = 0;
    state.chunkSeq = 0;
    state.conferenceId = conferenceId;
    state.fileId = fileId;
    state.confKey = confKey;
    state.file = file;
    state.active = true;
    state.announceSent = false;
    state.acceptedByReceiver = false;
    state.waitAcceptMs = 0;
    state.completeSent = false;
    state.waitDoneMs = 0;
    state.packetCounter = 0;
    state.transientFailureCount = 0;
    state.awaitingChunkAck = false;
    state.chunkAckSupported = false;
    state.waitChunkAckMs = 0;
    state.pendingChunk.clear();
    state.eofReached = false;
    state.lastProgressAckAtMs = QDateTime::currentMSecsSinceEpoch();
    state.firstDoneAtMs = 0;
    state.startedAtMs = state.lastProgressAckAtMs;
    state.lastUiProgressAtMs = state.lastProgressAckAtMs;
    state.retransmitCount = 0;
    state.inFlightChunks.clear();
    state.peerAckedOffsets.clear();
    state.peerLastHeardMs.clear();
    state.peerLastRecoveryMs.clear();
    state.privateAckPeers.clear();
    state.donePeers.clear();
    // 【自定义修改】记录群持久 ID（hex），供应用重启后匹配群并自动续传
    if (core != nullptr) {
        state.persistentIdHex = core->getConferencePersistentId(conferenceId).toString();
    }

    // 下一次事件循环：先发 announce，再逐批发分片
    qInfo().nospace() << "[ConfTransfer] 发送开始 grp=" << conferenceId << " fileId=" << fileId
                      << " 大小=" << filesize << "字节";
    const uint64_t token = ++state.scheduleToken;
    QTimer::singleShot(0, this,
                       [this, fileId, token]() { sendConferenceFileNextChunks(fileId, token); });
}

// 【自定义修改】异步发送文件公告：opcode + file_id(4) + filename_len(2) + filename + filesize(8) + offset(8) + flags(1)
bool CoreFile::sendConferenceFileAnnounce(ConferenceFileSendState& state)
{
    const uint32_t fileId = state.fileId;
    const uint32_t conferenceId = state.conferenceId;

    QByteArray announce;
    announce.append(OPCODE_FILE_ANNOUNCE);
    announce.append((fileId >> 24) & 0xFF);
    announce.append((fileId >> 16) & 0xFF);
    announce.append((fileId >> 8) & 0xFF);
    announce.append(fileId & 0xFF);
    const QByteArray filenameUtf8 = state.file.fileName.toUtf8();
    const uint16_t nameLen = static_cast<uint16_t>(filenameUtf8.size());
    announce.append((nameLen >> 8) & 0xFF);
    announce.append(nameLen & 0xFF);
    announce.append(filenameUtf8);
    const uint64_t fsize = state.file.progress.getFileSize();
    for (int i = 7; i >= 0; --i)
        announce.append((fsize >> (i * 8)) & 0xFF);
    // 【自定义修改】续传偏移：发送方当前已发送字节数，接收方据此判断是否可续传
    const uint64_t offset = state.ackedOffset;
    for (int i = 7; i >= 0; --i)
        announce.append((offset >> (i * 8)) & 0xFF);
    // Flags bit 0 (0x01): supports private ACCEPT/DONE + sliding window chunk ACKs
    announce.append(static_cast<char>(0x01));

    return sendConferenceCustomData(conferenceId,
                                    reinterpret_cast<const uint8_t*>(announce.constData()),
                                    announce.size());
}

// 【自定义修改】发送方收到接收方的 FILE_ACCEPT：标记该发送任务已被接受，
// 使 sendConferenceFileNextChunks 从"等待握手"状态进入真正的分片传输阶段。
// payload = [fileId:4]。多个接收方时，只要有一人 ACCEPT 即开始传输（推送式广播）。
void CoreFile::handleConferenceFileAccept(uint32_t conferenceId, uint32_t peerId,
                                          const uint8_t* data, size_t length)
{
    if (length < 4) {
        qWarning() << "handleConferenceFileAccept: payload too short";
        return;
    }
    const uint32_t fileId = Group::SyncTransport::readUint32BE(data);

    uint64_t recvOffset = 0;
    if (length >= 12) {
        recvOffset = Group::SyncTransport::readUint64BE(data + 4);
    }
    const bool peerSupportsPrivate = (length >= 13) && ((data[12] & 0x01) != 0);
    const bool peerSupportsFriendRoute = (length >= 13) && ((data[12] & 0x02) != 0);

    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};
    auto it = conferenceSendStates.find(fileId);
    if (it == conferenceSendStates.end() || !it->active || it->conferenceId != conferenceId) {
        return;
    }

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const uint64_t totalSize = it->file.progress.getFileSize();
    const uint64_t clampedOffset = qMin(recvOffset, totalSize);
    const uint64_t prevPeerOffset = it->peerAckedOffsets.value(peerId, 0);
    it->peerLastHeardMs[peerId] = nowMs;
    if (peerSupportsPrivate) {
        it->privateAckPeers.insert(peerId);
    }
    if (clampedOffset > prevPeerOffset) {
        it->peerAckedOffsets[peerId] = clampedOffset;
    }

    // 方案 A：大文件且接收端声明支持好友直传时，优先为该在线好友建立 tox_file_send 独立通道
    if (peerSupportsFriendRoute && totalSize >= kFriendRouteThresholdBytes
        && !it->friendRoutedPeers.contains(peerId) && core != nullptr) {
        uint8_t peerPkBytes[TOX_GROUP_PEER_PUBLIC_KEY_SIZE];
        Tox_Err_Group_Peer_Query pkErr = TOX_ERR_GROUP_PEER_QUERY_OK;
        if (tox_group_peer_get_public_key(tox, conferenceId, peerId, peerPkBytes, &pkErr)
            && pkErr == TOX_ERR_GROUP_PEER_QUERY_OK) {
            const ToxPk peerPk(peerPkBytes);
            uint32_t friendId = 0;
            if (tryFindOnlineFriendByPk(peerPk, friendId)) {
                const ConferenceId persistentId = core->getConferencePersistentId(conferenceId);
                const QByteArray routeId = buildConferenceFriendRouteId(persistentId, fileId);
                const ToxString fname(it->file.fileName);
                Tox_Err_File_Send sendErr;
                const uint32_t toxFileNum = tox_file_send(
                    tox, friendId, TOX_FILE_KIND_DATA, totalSize,
                    reinterpret_cast<const uint8_t*>(routeId.constData()),
                    fname.data(), fname.size(), &sendErr);
                if (PARSE_ERR(sendErr)) {
                    it->file.resumeFileId = routeId;
                    if (ToxFile* trackedConf = findConferenceFile(conferenceId, fileId)) {
                        trackedConf->resumeFileId = routeId;
                    }
                    ToxFile friendFile{toxFileNum, friendId, it->file.fileName,
                                       it->file.filePath, totalSize, ToxFile::SENDING};
                    friendFile.isConference = true;
                    friendFile.conferenceId = conferenceId;
                    friendFile.conferenceSenderPk = it->file.conferenceSenderPk;
                    friendFile.resumeFileId = routeId;
                    friendFile.status = ToxFile::TRANSMITTING;
                    if (friendFile.open(false)) {
                        addFile(friendId, toxFileNum, friendFile);
                        it->friendRoutedPeers.insert(peerId);
                        friendRouteSends.insert(routeId, {conferenceId, fileId, peerId});
                        qInfo().nospace() << "[ConfTransfer] 好友直传分流 fileId=" << fileId
                                          << " peer=" << peerId << " friend=" << friendId
                                          << " 大小=" << totalSize << "字节";
                    } else {
                        Tox_Err_File_Control cancelErr;
                        tox_file_control(tox, friendId, toxFileNum, TOX_FILE_CONTROL_CANCEL, &cancelErr);
                    }
                }
            }
        }
    }

    if (!it->acceptedByReceiver) {
        if (it->bytesSent == 0 && it->chunkSeq == 0 && clampedOffset > 0) {
            it->chunkSeq = static_cast<uint32_t>(clampedOffset / MAX_CONFERENCE_CHUNK_DATA);
            it->bytesSent = static_cast<uint64_t>(it->chunkSeq) * MAX_CONFERENCE_CHUNK_DATA;
            it->ackedOffset = it->bytesSent;
            if (it->file.file) {
                it->file.file->seek(static_cast<qint64>(it->bytesSent));
            }
            qDebug() << "handleConferenceFileAccept: resuming from receiver offset" << it->bytesSent;
        }
        it->acceptedByReceiver = true;
        it->waitAcceptMs = 0;
        it->lastProgressAckAtMs = nowMs;
        qInfo().nospace() << "[ConfTransfer] 收到接收确认 fileId=" << fileId
                          << " peer=" << peerId
                          << " 握手耗时=" << (nowMs - it->startedAtMs) << "ms"
                          << " 续传偏移=" << it->bytesSent
                          << " 私包支持=" << peerSupportsPrivate;
        const uint64_t token = ++it->scheduleToken;
        QTimer::singleShot(0, this,
                           [this, fileId, token]() { sendConferenceFileNextChunks(fileId, token); });
        return;
    }

    if (clampedOffset > 0) {
        it->chunkAckSupported = true;
    }

    bool progressMade = false;
    if (clampedOffset > it->ackedOffset) {
        it->ackedOffset = clampedOffset;
        it->lastProgressAckAtMs = nowMs;
        it->transientFailureCount = 0;
        progressMade = true;

        for (auto chunkIt = it->inFlightChunks.begin(); chunkIt != it->inFlightChunks.end();) {
            const uint64_t chunkEnd = chunkIt->offset + chunkIt->byteSize;
            if (chunkEnd <= it->ackedOffset) {
                chunkIt = it->inFlightChunks.erase(chunkIt);
            } else {
                ++chunkIt;
            }
        }

        if (it->file.progress.getBytesSent() < it->ackedOffset) {
            it->file.progress.addSample(it->ackedOffset);
            if (ToxFile* tracked = findConferenceFile(conferenceId, fileId)) {
                tracked->progress.addSample(it->ackedOffset);
            }
            if (it->firstDoneAtMs == 0
                && (it->ackedOffset >= totalSize || nowMs - it->lastUiProgressAtMs >= 100)) {
                it->lastUiProgressAtMs = nowMs;
                ToxFile progress = it->file;
                progress.status = ToxFile::TRANSMITTING;
                emit conferenceFileTransferInfo(progress);
            }
            scheduleSavePendingTransfers();
        }
    } else if (clampedOffset < it->bytesSent
               && ((clampedOffset <= prevPeerOffset) || it->completeSent)) {
        // 成员遇到缺片或尾片未收到：优先点对点私包定向补发给该成员，并做冷却防抖
        it->lastProgressAckAtMs = nowMs;
        const bool usePrivRecovery = it->privateAckPeers.contains(peerId);
        const uint32_t missingSeq = static_cast<uint32_t>(clampedOffset / MAX_CONFERENCE_CHUNK_DATA);
        auto inFlightIt = it->inFlightChunks.find(missingSeq);
        if (inFlightIt != it->inFlightChunks.end()) {
            if (nowMs - inFlightIt->lastSentMs >= 400) {
                if (Group::SyncTransport::sendPreferPrivate(
                        tox, conferenceId, peerId, usePrivRecovery,
                        reinterpret_cast<const uint8_t*>(inFlightIt->packet.constData()),
                        static_cast<size_t>(inFlightIt->packet.size()))) {
                    inFlightIt->lastSentMs = nowMs;
                    ++inFlightIt->retryCount;
                    ++it->retransmitCount;
                }
            }
        } else if (it->file.file && it->file.file->isOpen()
                   && (nowMs - it->peerLastRecoveryMs.value(peerId, 0)
                       >= Group::FileWindow::PeerRecoveryCooldownMs)) {
            it->peerLastRecoveryMs[peerId] = nowMs;
            const qint64 savedPos = it->file.file->pos();
            constexpr int maxRecoveryBurst = 4;
            for (int r = 0; r < maxRecoveryBurst; ++r) {
                const uint32_t seqToSend = missingSeq + static_cast<uint32_t>(r);
                const uint64_t readOffset = static_cast<uint64_t>(seqToSend) * MAX_CONFERENCE_CHUNK_DATA;
                if (readOffset >= totalSize || readOffset >= it->bytesSent) {
                    break;
                }
                if (it->file.file->seek(static_cast<qint64>(readOffset))) {
                    const QByteArray chunkData = it->file.file->read(MAX_CONFERENCE_CHUNK_DATA);
                    if (!chunkData.isEmpty()) {
                        const QByteArray chunk = Group::SyncTransport::buildFileChunkPacket(
                            OPCODE_FILE_CHUNK, fileId, seqToSend,
                            reinterpret_cast<const uint8_t*>(chunkData.constData()),
                            static_cast<size_t>(chunkData.size()));
                        Group::SyncTransport::sendPreferPrivate(
                            tox, conferenceId, peerId, usePrivRecovery,
                            reinterpret_cast<const uint8_t*>(chunk.constData()),
                            static_cast<size_t>(chunk.size()));
                        ++it->retransmitCount;
                    }
                }
            }
            it->file.file->seek(savedPos);
            if (it->completeSent) {
                const QByteArray completeMsg =
                    Group::SyncTransport::buildFileControlPacket(OPCODE_FILE_COMPLETE, fileId);
                Group::SyncTransport::sendPreferPrivate(
                    tox, conferenceId, peerId, usePrivRecovery,
                    reinterpret_cast<const uint8_t*>(completeMsg.constData()),
                    static_cast<size_t>(completeMsg.size()));
            }
        }
    }

    if (progressMade && it->firstDoneAtMs == 0) {
        ++it->cleanAckStreak;
        if (it->cleanAckStreak >= 4) {
            it->cleanAckStreak = 0;
            const uint32_t totalPeers = (core != nullptr)
                                            ? core->getConferenceNumberPeers(static_cast<int>(conferenceId))
                                            : 2;
            it->congestionWindow = Group::FileWindow::nextWindowOnAck(it->congestionWindow, totalPeers);
            it->pollIntervalMs = Group::FileWindow::nextPollMsOnAck(it->pollIntervalMs);
        }
        const uint64_t token = ++it->scheduleToken;
        QTimer::singleShot(0, this,
                           [this, fileId, token]() { sendConferenceFileNextChunks(fileId, token); });
    }
}

void CoreFile::handleConferenceFileDone(uint32_t conferenceId, uint32_t peerId,
                                        const uint8_t* data, size_t length)
{
    if (length < 5) {
        qWarning() << "handleConferenceFileDone: malformed DONE packet, length" << length;
        return;
    }
    const uint32_t fileId = (static_cast<uint32_t>(data[0]) << 24)
                             | (static_cast<uint32_t>(data[1]) << 16)
                             | (static_cast<uint32_t>(data[2]) << 8)
                             | static_cast<uint32_t>(data[3]);
    const bool success = (data[4] != 0);

    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};
    auto it = conferenceSendStates.find(fileId);
    if (it == conferenceSendStates.end() || !it->active || it->conferenceId != conferenceId) {
        return;
    }
    if (!it->completeSent) {
        return;
    }

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    qDebug() << "[CONF-FILE] send done ack: fileId" << fileId << "peer" << peerId
             << "success" << success;

    if (!success) {
        if (it->firstDoneAtMs == 0) {
            abortConferenceSend(fileId);
        }
        return;
    }

    it->donePeers.insert(peerId);
    if (it->firstDoneAtMs == 0) {
        it->firstDoneAtMs = nowMs;
        const qint64 elapsedMs = qMax<qint64>(1, nowMs - it->startedAtMs);
        const uint64_t totalBytes = it->file.progress.getFileSize();
        const double rateKBps = (static_cast<double>(totalBytes) * 1000.0)
                              / (static_cast<double>(elapsedMs) * 1024.0);
        qInfo().nospace() << "[ConfTransfer] 发送完成 fileId=" << fileId
                          << " 大小=" << totalBytes << "字节"
                          << " 耗时=" << elapsedMs << "ms"
                          << " 平均速率=" << QString::number(rateKBps, 'f', 1) << "KB/s"
                          << " 重传=" << it->retransmitCount << "次";
        ToxFile finished = it->file;
        finished.status = ToxFile::FINISHED;
        emit conferenceFileTransferFinished(finished);
    }

    const uint32_t totalPeers = (core != nullptr)
                                    ? core->getConferenceNumberPeers(static_cast<int>(conferenceId))
                                    : 2;
    const uint32_t otherPeers = (totalPeers > 1) ? (totalPeers - 1) : 1;
    const bool allKnownPeersDone = (static_cast<uint32_t>(it->donePeers.size()) >= otherPeers);

    if (allKnownPeersDone) {
        const uint64_t confKey = it->confKey;
        removeConferenceFile(conferenceId, fileId);
        conferenceSendingKeys.remove(confKey);
        conferenceSendStates.remove(fileId);
        scheduleSavePendingTransfers();
    } else {
        // Keep a brief grace window so other group peers can still recover missed tail chunks.
        const uint64_t token = ++it->scheduleToken;
        QTimer::singleShot(300, this,
                           [this, fileId, token]() { sendConferenceFileNextChunks(fileId, token); });
    }
}

bool CoreFile::sendConferenceFileChunkAtSeq(ConferenceFileSendState& state, uint32_t seq,
                                            const QByteArray& chunkData, qint64 nowMs)
{
    const QByteArray chunk = Group::SyncTransport::buildFileChunkPacket(
        OPCODE_FILE_CHUNK, state.fileId, seq,
        reinterpret_cast<const uint8_t*>(chunkData.constData()),
        static_cast<size_t>(chunkData.size()));

    if (!sendConferenceCustomData(state.conferenceId,
                                  reinterpret_cast<const uint8_t*>(chunk.constData()),
                                  static_cast<size_t>(chunk.size()))) {
        return false;
    }

    Group::FileInFlightChunk& slot = state.inFlightChunks[seq];
    slot.packet = chunk;
    slot.offset = static_cast<uint64_t>(seq) * MAX_CONFERENCE_CHUNK_DATA;
    slot.seq = seq;
    slot.byteSize = static_cast<uint32_t>(chunkData.size());
    slot.lastSentMs = nowMs;
    slot.retryCount = 0;
    return true;
}

void CoreFile::sendConferenceFileNextChunks(uint32_t fileId, uint64_t expectedToken)
{
    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};

    auto it = conferenceSendStates.find(fileId);
    if (it == conferenceSendStates.end() || !it->active) {
        return;
    }
    ConferenceFileSendState& state = *it;
    if (expectedToken != 0 && expectedToken != state.scheduleToken) {
        return;
    }
    if (state.file.status == ToxFile::BROKEN) {
        return;
    }
    const uint32_t conferenceId = state.conferenceId;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();

    // Post-DONE grace window cleanup for multi-peer groups.
    if (state.firstDoneAtMs != 0) {
        constexpr qint64 postDoneGraceMs = 3000;
        if (nowMs - state.firstDoneAtMs >= postDoneGraceMs) {
            const uint64_t confKey = state.confKey;
            removeConferenceFile(conferenceId, fileId);
            conferenceSendingKeys.remove(confKey);
            conferenceSendStates.remove(fileId);
            scheduleSavePendingTransfers();
            return;
        }
        const uint64_t token = ++state.scheduleToken;
        QTimer::singleShot(500, this,
                           [this, fileId, token]() { sendConferenceFileNextChunks(fileId, token); });
        return;
    }

    if (state.file.file == nullptr || !state.file.file->isOpen()) {
        qWarning() << "sendConferenceFileNextChunks: file not open";
        abortConferenceSend(fileId);
        return;
    }

    if (!state.announceSent) {
        if (!sendConferenceFileAnnounce(state)) {
            scheduleConferenceFileRetry(fileId, state, "announce", 80);
            return;
        }
        state.transientFailureCount = 0;
        state.announceSent = true;
        state.lastProgressAckAtMs = nowMs;
    }

    ++state.packetCounter;

    if (state.completeSent) {
        constexpr int doneTimeoutMs = 180000;
        constexpr int pollIntervalMs = 100;
        constexpr int completeResendMs = 1200;
        state.waitDoneMs += pollIntervalMs;
        if (state.waitDoneMs >= doneTimeoutMs) {
            if (state.ackedOffset >= state.file.progress.getFileSize()
                && state.inFlightChunks.isEmpty()) {
                qInfo().nospace() << "[ConfTransfer] 发送完成(分片已全量确认) fileId=" << fileId
                                  << " 大小=" << state.file.progress.getFileSize() << "字节";
                state.firstDoneAtMs = nowMs;
                ToxFile finished = state.file;
                finished.status = ToxFile::FINISHED;
                emit conferenceFileTransferFinished(finished);
                const uint64_t token = ++state.scheduleToken;
                QTimer::singleShot(500, this,
                                   [this, fileId, token]() { sendConferenceFileNextChunks(fileId, token); });
                return;
            }
            qWarning() << "sendConferenceFileNextChunks: No DONE ack from receiver within timeout";
            abortConferenceSend(fileId);
            return;
        }
        if (state.waitDoneMs % completeResendMs == 0) {
            const QByteArray completeMsg =
                Group::SyncTransport::buildFileControlPacket(OPCODE_FILE_COMPLETE, fileId);
            if (!sendConferenceCustomData(
                    conferenceId, reinterpret_cast<const uint8_t*>(completeMsg.constData()),
                    static_cast<size_t>(completeMsg.size()))) {
                scheduleConferenceFileRetry(fileId, state, "complete acknowledgement", 150);
                return;
            }
        }
        const uint64_t token = ++state.scheduleToken;
        QTimer::singleShot(pollIntervalMs, this,
                           [this, fileId, token]() { sendConferenceFileNextChunks(fileId, token); });
        return;
    }

    if (!state.acceptedByReceiver) {
        constexpr int acceptTimeoutMs = 90000;
        constexpr int pollIntervalMs = 60;
        constexpr int announceResendMs = 900;
        state.waitAcceptMs += pollIntervalMs;
        if (state.waitAcceptMs >= acceptTimeoutMs) {
            qWarning() << "sendConferenceFileNextChunks: No receiver accepted within timeout";
            abortConferenceSend(fileId);
            return;
        }
        if (state.waitAcceptMs % announceResendMs == 0) {
            sendConferenceFileAnnounce(state);
        }
        const uint64_t token = ++state.scheduleToken;
        QTimer::singleShot(pollIntervalMs, this,
                           [this, fileId, token]() { sendConferenceFileNextChunks(fileId, token); });
        return;
    }

    if (state.announceSent && state.packetCounter % 60 == 0) {
        sendConferenceFileAnnounce(state);
    }

    const uint32_t totalPeers = (core != nullptr)
                                    ? core->getConferenceNumberPeers(static_cast<int>(conferenceId))
                                    : 2;
    const uint32_t otherPeers = (totalPeers > 1) ? (totalPeers - 1) : 1;
    // 若所有在线目标成员已走好友单聊直传，不再向群通道重复发片
    if (!state.friendRoutedPeers.isEmpty()
        && static_cast<uint32_t>(state.friendRoutedPeers.size()) >= otherPeers) {
        return;
    }

    const int kMaxWindowSize = Group::FileWindow::adaptiveWindowSize(totalPeers);
    if (state.congestionWindow <= 0 || state.congestionWindow > kMaxWindowSize) {
        state.congestionWindow = kMaxWindowSize;
    }
    const int kWindowSize = qMin(kMaxWindowSize, state.congestionWindow);
    constexpr qint64 kLegacyDetectMs = 3500;
    constexpr qint64 kStallTimeoutMs = 90000;

    // 1) 检查滑动窗口内超时未确认分片并按退避重传
    if (!state.inFlightChunks.isEmpty()) {
        const auto oldestIt = state.inFlightChunks.begin();
        const qint64 oldestAgeMs = nowMs - oldestIt->lastSentMs;

        // 兼容老客户端：若首阶段连续无分片 ACK，切换回老端推送节奏
        if (!state.chunkAckSupported && (nowMs - state.lastProgressAckAtMs >= kLegacyDetectMs)) {
            qWarning() << "sendConferenceFileNextChunks: receiver has no chunk ACK support"
                       << "fileId" << fileId << ", switching to legacy pacing";
            state.ackedOffset = state.bytesSent;
            state.inFlightChunks.clear();
            state.lastProgressAckAtMs = nowMs;
        } else if (nowMs - state.lastProgressAckAtMs >= kStallTimeoutMs) {
            qWarning() << "sendConferenceFileNextChunks: sliding window stalled on fileId" << fileId;
            abortConferenceSend(fileId);
            return;
        } else if (oldestAgeMs >= 1000) {
            int resent = 0;
            constexpr int maxResendPerTick = 8;
            for (auto& chunk : state.inFlightChunks) {
                const qint64 backoffMs = qMin<qint64>(1000LL * (1LL << qMin(chunk.retryCount, 2)), 4000LL);
                if (nowMs - chunk.lastSentMs < backoffMs) {
                    continue;
                }
                if (!sendConferenceCustomData(
                        conferenceId, reinterpret_cast<const uint8_t*>(chunk.packet.constData()),
                        static_cast<size_t>(chunk.packet.size()))) {
                    state.congestionWindow = Group::FileWindow::nextWindowOnCongestion(state.congestionWindow);
                    state.pollIntervalMs = Group::FileWindow::nextPollMsOnCongestion(state.pollIntervalMs);
                    state.cleanAckStreak = 0;
                    scheduleConferenceFileRetry(fileId, state, "chunk retransmit", 80);
                    return;
                }
                chunk.lastSentMs = nowMs;
                ++chunk.retryCount;
                ++state.retransmitCount;
                ++resent;
                if (resent >= maxResendPerTick) {
                    break;
                }
            }
            if (resent > 0) {
                state.congestionWindow = Group::FileWindow::nextWindowOnCongestion(state.congestionWindow);
                state.pollIntervalMs = Group::FileWindow::nextPollMsOnCongestion(state.pollIntervalMs);
                state.cleanAckStreak = 0;
            }
        }
    }

    // 2) 填充滑动窗口直至上限
    const int targetWindow = kWindowSize;
    const int maxNewPerTick = state.chunkAckSupported ? targetWindow : (state.inFlightChunks.isEmpty() ? 1 : kWindowSize);
    int sentNow = 0;

    while (!state.eofReached && state.inFlightChunks.size() < targetWindow && sentNow < maxNewPerTick) {
        const qint64 chunkOffset = state.file.file->pos();
        const QByteArray chunkData = state.file.file->read(MAX_CONFERENCE_CHUNK_DATA);
        if (chunkData.isEmpty()) {
            state.eofReached = true;
            break;
        }

        if (!sendConferenceFileChunkAtSeq(state, state.chunkSeq, chunkData, nowMs)) {
            state.file.file->seek(chunkOffset);
            scheduleConferenceFileRetry(fileId, state, "chunk", 60);
            return;
        }

        state.transientFailureCount = 0;
        state.bytesSent = static_cast<uint64_t>(chunkOffset) + static_cast<uint64_t>(chunkData.size());
        ++state.chunkSeq;
        ++sentNow;

        if (!state.chunkAckSupported && (nowMs - state.lastProgressAckAtMs >= kLegacyDetectMs)) {
            // 老端兼容模式不继续缓存分片
            state.inFlightChunks.clear();
            state.ackedOffset = state.bytesSent;
            state.file.progress.addSample(state.ackedOffset);
            if (ToxFile* tracked = findConferenceFile(conferenceId, fileId)) {
                tracked->progress.addSample(state.ackedOffset);
            }
            const uint64_t totalSize = state.file.progress.getFileSize();
            if (state.ackedOffset >= totalSize || nowMs - state.lastUiProgressAtMs >= 100) {
                state.lastUiProgressAtMs = nowMs;
                ToxFile progress = state.file;
                progress.status = ToxFile::TRANSMITTING;
                emit conferenceFileTransferInfo(progress);
            }
            break;
        }
    }

    // 3) 文件读完且窗口已清空：发出 COMPLETE 进入确认阶段
    if (state.eofReached && state.inFlightChunks.isEmpty()) {
        const uint64_t totalSize = state.file.progress.getFileSize();
        state.ackedOffset = totalSize;
        state.file.progress.addSample(totalSize);
        if (ToxFile* tracked = findConferenceFile(conferenceId, fileId)) {
            tracked->progress.addSample(totalSize);
        }
        ToxFile progress = state.file;
        progress.status = ToxFile::TRANSMITTING;
        emit conferenceFileTransferInfo(progress);

        qDebug() << "[CONF-FILE] sendNext: all chunks acked/sent (bytesSent=" << state.bytesSent
                 << "), sending COMPLETE for fileId" << fileId;
        const QByteArray completeMsg =
            Group::SyncTransport::buildFileControlPacket(OPCODE_FILE_COMPLETE, fileId);
        if (!sendConferenceCustomData(conferenceId,
                                      reinterpret_cast<const uint8_t*>(completeMsg.constData()),
                                      static_cast<size_t>(completeMsg.size()))) {
            scheduleConferenceFileRetry(fileId, state, "complete", 80);
            return;
        }
        state.transientFailureCount = 0;
        state.completeSent = true;
        state.waitDoneMs = 0;
        const uint64_t token = ++state.scheduleToken;
        QTimer::singleShot(50, this,
                           [this, fileId, token]() { sendConferenceFileNextChunks(fileId, token); });
        return;
    }

    const int nextDelayMs = (!state.chunkAckSupported && state.inFlightChunks.isEmpty())
                              ? qMax(40, state.pollIntervalMs)
                              : state.pollIntervalMs;
    const uint64_t token = ++state.scheduleToken;
    QTimer::singleShot(nextDelayMs, this,
                       [this, fileId, token]() { sendConferenceFileNextChunks(fileId, token); });
}

bool CoreFile::scheduleConferenceFileRetry(uint32_t fileId, ConferenceFileSendState& state,
                                           const char* phase, int delayMs)
{
    state.congestionWindow = Group::FileWindow::nextWindowOnCongestion(state.congestionWindow);
    state.pollIntervalMs = Group::FileWindow::nextPollMsOnCongestion(state.pollIntervalMs);
    state.cleanAckStreak = 0;

    constexpr int maxTransientFailures = 48;
    ++state.transientFailureCount;
    if (state.transientFailureCount > maxTransientFailures) {
        qWarning() << "sendConferenceFileNextChunks: persistent group transport failure"
                   << "fileId" << fileId << "phase" << phase;
        abortConferenceSend(fileId);
        return false;
    }

    const int exponent = qMin(state.transientFailureCount - 1, 4);
    const int effectiveDelay = qMin(delayMs * (1 << exponent), 1000);
    qWarning() << "sendConferenceFileNextChunks: transient group transport failure"
               << "fileId" << fileId << "phase" << phase
               << "retry" << state.transientFailureCount << "in" << effectiveDelay << "ms";
    const uint64_t token = ++state.scheduleToken;
    QTimer::singleShot(effectiveDelay, this,
                       [this, fileId, token]() { sendConferenceFileNextChunks(fileId, token); });
    return true;
}

void CoreFile::cancelConferenceFileSend(uint32_t conferenceId, uint32_t fileId)
{
    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};

    ToxFile* file = findConferenceFile(conferenceId, fileId);
    if (file == nullptr) {
        qWarning("cancelConferenceFileSend: No such file in queue");
        return;
    }

    file->status = ToxFile::CANCELED;
    emit conferenceFileTransferCancelled(*file);
    const uint64_t confKey = getConferenceKey(conferenceId, fileId);
    removeConferenceFile(conferenceId, fileId);
    conferenceSendStates.remove(fileId);
    conferenceSendingKeys.remove(confKey);
    scheduleSavePendingTransfers();

    // 发送取消通知
    QByteArray cancelMsg;
    cancelMsg.append(OPCODE_FILE_CANCEL);
    cancelMsg.append((fileId >> 24) & 0xFF);
    cancelMsg.append((fileId >> 16) & 0xFF);
    cancelMsg.append((fileId >> 8) & 0xFF);
    cancelMsg.append(fileId & 0xFF);
    sendConferenceCustomData(conferenceId,
                              reinterpret_cast<const uint8_t*>(cancelMsg.constData()),
                              cancelMsg.size());
}

void CoreFile::cancelConferenceFileRecv(uint32_t conferenceId, uint32_t fileId)
{
    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};

    ToxFile* file = findConferenceFile(conferenceId, fileId);
    if (file == nullptr) {
        qWarning("cancelConferenceFileRecv: No such file in queue");
        return;
    }

    file->status = ToxFile::CANCELED;
    if (file->file && file->file->isOpen()) {
        file->file->close();
    }
    emit conferenceFileTransferCancelled(*file);
    removeConferenceFile(conferenceId, fileId);
    conferenceSendStates.remove(fileId);
    scheduleSavePendingTransfers();

    // 广播取消通知
    QByteArray cancelMsg;
    cancelMsg.append(OPCODE_FILE_CANCEL);
    cancelMsg.append((fileId >> 24) & 0xFF);
    cancelMsg.append((fileId >> 16) & 0xFF);
    cancelMsg.append((fileId >> 8) & 0xFF);
    cancelMsg.append(fileId & 0xFF);
    sendConferenceCustomData(conferenceId,
                              reinterpret_cast<const uint8_t*>(cancelMsg.constData()),
                              cancelMsg.size());
}

void CoreFile::onConferenceCustomData(uint32_t conferenceId, uint32_t peerId, const uint8_t* data,
                                       size_t length)
{
    if (length == 0) {
        return;
    }

    const uint8_t opcode = data[0];
    const uint8_t* payload = data + 1;
    const size_t payloadLen = length - 1;
    // 【调试日志】自定义包接收分发
    qDebug().nospace() << "[GrpCustomRecv] grp=" << conferenceId
                       << " peer=" << peerId
                       << " opcode=0x" << QByteArray(reinterpret_cast<const char*>(data), qMin(length, static_cast<size_t>(4))).toHex()
                       << " len=" << length;

    switch (opcode) {
    case OPCODE_FILE_ANNOUNCE:
        handleConferenceFileAnnounce(conferenceId, peerId, payload, payloadLen);
        break;
    case OPCODE_FILE_CHUNK:
        handleConferenceFileChunk(conferenceId, peerId, payload, payloadLen);
        break;
    case OPCODE_FILE_COMPLETE:
        handleConferenceFileComplete(conferenceId, peerId, payload, payloadLen);
        break;
    case OPCODE_FILE_CANCEL:
        handleConferenceFileCancel(conferenceId, peerId, payload, payloadLen);
        break;
    case OPCODE_FILE_ACCEPT:
        handleConferenceFileAccept(conferenceId, peerId, payload, payloadLen);
        break;
    case OPCODE_FILE_DONE:
        handleConferenceFileDone(conferenceId, peerId, payload, payloadLen);
        break;
    case OPCODE_MESSAGE_RECALL:
        handleConferenceMessageRecall(conferenceId, peerId, payload, payloadLen);
        break;
    case OPCODE_MESSAGE_REPLY:
        handleConferenceMessageReply(conferenceId, peerId, payload, payloadLen);
        break;
    case OPCODE_MESSAGE_REACT:
        handleConferenceMessageReact(conferenceId, peerId, payload, payloadLen);
        break;
    case OPCODE_MESSAGE_EDIT:
        handleConferenceMessageEdit(conferenceId, peerId, payload, payloadLen);
        break;
    case OPCODE_MESSAGE_PIN:
        handleConferenceMessagePin(conferenceId, peerId, payload, payloadLen);
        break;
    case OPCODE_MESSAGE_UNPIN:
        handleConferenceMessageUnpin(conferenceId, peerId, payload, payloadLen);
        break;
    case OPCODE_ADMIN_SET:
        handleConferenceAdminSet(conferenceId, peerId, payload, payloadLen);
        break;
    case OPCODE_KICK_PEER:
        handleConferenceKickPeer(conferenceId, peerId, payload, payloadLen);
        break;
    case OPCODE_AVATAR_SYNC:
        handleConferenceAvatarSync(conferenceId, peerId, payload, payloadLen);
        break;
    case OPCODE_DESC_SYNC:
        handleConferenceDescription(conferenceId, peerId, payload, payloadLen);
        break;
    case OPCODE_HISTORY_QUERY:
        handleHistoryQuery(conferenceId, peerId, payload, payloadLen);
        break;
    case OPCODE_HISTORY_MESSAGE:
        handleHistoryMessage(conferenceId, peerId, payload, payloadLen);
        break;
    case OPCODE_HISTORY_END:
        handleHistoryEnd(conferenceId, peerId, payload, payloadLen);
        break;
    default:
        qWarning() << "onConferenceCustomData: Unknown opcode" << opcode;
        break;
    }
}

void CoreFile::handleConferenceFileAnnounce(uint32_t conferenceId, uint32_t peerId,
                                             const uint8_t* data, size_t length)
{
    // 最小长度：文件编号(4) + 文件名长度(2) + 文件大小(8) + 已传偏移(8) + 能力标志(1) = 23
    if (length < 23) {
        qWarning() << "handleConferenceFileAnnounce: Packet too short";
        return;
    }

    qDebug() << "[CONF-FILE] recv announce: len" << length << "conf" << conferenceId;

    size_t offset = 0;
    const uint32_t fileId = Group::SyncTransport::readUint32BE(data + offset);
    offset += 4;

    const uint16_t nameLen = (static_cast<uint16_t>(data[offset]) << 8)
                           | static_cast<uint16_t>(data[offset + 1]);
    offset += 2;

    if (offset + nameLen + 8 + 8 + 1 > length) {
        qWarning() << "handleConferenceFileAnnounce: Truncated packet";
        return;
    }

    const QString filename = QString::fromUtf8(reinterpret_cast<const char*>(data + offset), nameLen);
    offset += nameLen;

    const uint64_t filesize = Group::SyncTransport::readUint64BE(data + offset);
    offset += 8;

    const uint64_t announcedOffset = Group::SyncTransport::readUint64BE(data + offset);
    offset += 8;

    const uint8_t flags = data[offset];
    const bool usePrivateAck = (flags & 0x01) != 0;

    qDebug() << "Conference file announcement: fileId" << fileId << "name" << filename
             << "size" << filesize << "offset" << announcedOffset
             << "privateAck" << usePrivateAck;

    const uint64_t confKey = getConferenceKey(conferenceId, fileId);
    if (conferenceSendingKeys.contains(confKey)) {
        return;
    }

    // 清理过期已完成墓碑；若发送端因未收到 DONE 而重发旧文件公告，直接补发完成确认
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    Group::FileWindow::pruneCompletedTombstones(recentlyCompletedConferenceFiles, nowMs);
    const auto tombIt = recentlyCompletedConferenceFiles.find(confKey);
    if (tombIt != recentlyCompletedConferenceFiles.end()) {
        if (tombIt->fileName == filename && tombIt->fileSize == filesize) {
            sendConferenceFileDone(conferenceId, fileId, true, peerId,
                                   usePrivateAck || tombIt->usePrivateAck);
            return;
        }
        // 相同文件编号被新文件复用（如发送端重启）时移除旧墓碑
        recentlyCompletedConferenceFiles.erase(tombIt);
    }

    ToxFile* existing = findConferenceFile(conferenceId, fileId, false);
    if (existing != nullptr) {
        if (existing->direction == ToxFile::SENDING) {
            return;
        }
        existing->conferenceSenderPeerId = peerId;
        existing->conferenceUsePrivateAck = usePrivateAck;
        if (existing->status != ToxFile::INITIALIZING) {
            sendConferenceFileAccept(conferenceId, fileId, existing->conferenceContiguousBytes,
                                     peerId, usePrivateAck);
            return;
        }
        return;
    }

    ToxFile file{conferenceId, filename, QString(), filesize, ToxFile::RECEIVING};
    file.fileNum = fileId;
    if (core != nullptr) {
        file.resumeFileId =
            buildConferenceFriendRouteId(core->getConferencePersistentId(conferenceId), fileId);
    }
    file.conferenceSenderPeerId = peerId;
    file.conferenceUsePrivateAck = usePrivateAck;
    file.conferenceContiguousBytes = 0;
    {
        uint8_t peerPk[TOX_GROUP_PEER_PUBLIC_KEY_SIZE];
        Tox_Err_Group_Peer_Query err = TOX_ERR_GROUP_PEER_QUERY_OK;
        if (tox_group_peer_get_public_key(tox, conferenceId, peerId, peerPk, &err)
            && err == TOX_ERR_GROUP_PEER_QUERY_OK) {
            file.conferenceSenderPk = ToxPk(peerPk);
        }
    }
    addConferenceFile(conferenceId, fileId, file);

    if (ToxFile* saved = findConferenceFile(conferenceId, fileId)) {
        if (core != nullptr) {
            saved->conferencePersistentIdHex =
                core->getConferencePersistentId(conferenceId).toString();
        }
    }

    emit conferenceFileReceiveRequested(file);
}

void CoreFile::handleConferenceFileChunk(uint32_t conferenceId, uint32_t peerId,
                                         const uint8_t* data, size_t length)
{
    if (length < 8) {
        qWarning() << "handleConferenceFileChunk: Packet too short";
        return;
    }

    const uint32_t fileId = Group::SyncTransport::readUint32BE(data);
    const uint32_t chunkSeq = Group::SyncTransport::readUint32BE(data + 4);
    const uint8_t* chunkData = data + 8;
    const size_t chunkLen = length - 8;

    const uint64_t confKey = getConferenceKey(conferenceId, fileId);
    if (conferenceSendingKeys.contains(confKey)) {
        return;
    }

    ToxFile* file = findConferenceFile(conferenceId, fileId, false);
    if (file == nullptr) {
        const auto tombIt = recentlyCompletedConferenceFiles.constFind(confKey);
        if (tombIt != recentlyCompletedConferenceFiles.constEnd()) {
            sendConferenceFileDone(conferenceId, fileId, true, peerId, tombIt->usePrivateAck);
            return;
        }
        qWarning() << "handleConferenceFileChunk: No such file" << conferenceId << fileId;
        return;
    }
    if (file->direction == ToxFile::SENDING) {
        return;
    }

    file->conferenceSenderPeerId = peerId;
    if (file->status == ToxFile::INITIALIZING) {
        file->status = ToxFile::TRANSMITTING;
    }

    const uint64_t totalSize = file->progress.getFileSize();
    const uint64_t chunkStart = static_cast<uint64_t>(chunkSeq) * MAX_CONFERENCE_CHUNK_DATA;
    const uint64_t chunkEnd = chunkStart + chunkLen;
    if (totalSize > 0 && chunkStart >= totalSize) {
        return;
    }

    const uint32_t expectedSeq =
        static_cast<uint32_t>(file->conferenceContiguousBytes / MAX_CONFERENCE_CHUNK_DATA);
    const bool isDuplicate = file->conferenceReceivedSeqs.contains(chunkSeq)
                          || (chunkLen > 0 && chunkEnd <= file->conferenceContiguousBytes);
    const bool outOfOrder = (chunkSeq > expectedSeq);

    if (file->file && file->file->isOpen()) {
        if (!isDuplicate) {
            if (!file->file->seek(static_cast<qint64>(chunkStart))) {
                qWarning() << "handleConferenceFileChunk: seek failed" << fileId << chunkSeq;
                return;
            }
            const qint64 written = file->file->write(reinterpret_cast<const char*>(chunkData),
                                                     static_cast<qint64>(chunkLen));
            if (written != static_cast<qint64>(chunkLen)) {
                qWarning() << "handleConferenceFileChunk: disk write failed" << fileId
                           << "expected" << chunkLen << "written" << written;
                return;
            }
            file->conferenceReceivedSeqs.insert(chunkSeq);
            Group::FileWindow::advanceContiguousBytes(*file, MAX_CONFERENCE_CHUNK_DATA);
        }

        const bool shouldAck = Group::FileWindow::shouldSendChunkAck(
            chunkSeq, outOfOrder, isDuplicate, file->conferenceContiguousBytes, totalSize,
            file->conferenceUsePrivateAck);
        if (shouldAck) {
            sendConferenceFileAccept(conferenceId, fileId, file->conferenceContiguousBytes,
                                     peerId, file->conferenceUsePrivateAck);
        }
    } else {
        // 接收未确认前先按分片序号缓存，保证重复或乱序片不破坏顺序
        constexpr int kMaxPreAcceptChunks = 16384;
        if (!isDuplicate && file->conferencePendingChunks.size() < kMaxPreAcceptChunks) {
            file->conferencePendingChunks.insert(
                chunkSeq, QByteArray(reinterpret_cast<const char*>(chunkData),
                                     static_cast<int>(chunkLen)));
            file->conferenceReceivedSeqs.insert(chunkSeq);
            Group::FileWindow::advanceContiguousBytes(*file, MAX_CONFERENCE_CHUNK_DATA);
        }
    }

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (file->conferenceCompleteReceived && file->file && file->file->isOpen()) {
        if (file->conferenceContiguousBytes >= totalSize) {
            qInfo().nospace() << "[ConfTransfer] 接收完成 fileId=" << fileId
                              << " 大小=" << totalSize << "字节";
            file->file->flush();
            file->file->close();
            recentlyCompletedConferenceFiles.insert(
                confKey, {peerId, file->conferenceUsePrivateAck,
                          nowMs, file->fileName, totalSize});
            sendConferenceFileDone(conferenceId, fileId, true, peerId,
                                   file->conferenceUsePrivateAck);
            file->status = ToxFile::FINISHED;
            emit conferenceFileTransferFinished(*file);
            removeConferenceFile(conferenceId, fileId);
            scheduleSavePendingTransfers();
            return;
        }
    }

    if (file->conferenceContiguousBytes >= totalSize
        || nowMs - file->conferenceLastProgressEmitMs >= 100) {
        file->conferenceLastProgressEmitMs = nowMs;
        emit conferenceFileTransferInfo(*file);
    }
    scheduleSavePendingTransfers();
}

/* 【自定义修改】接收方收齐文件后，向发送方回执 DONE，使其结束传输 */
void CoreFile::sendConferenceFileDone(uint32_t conferenceId, uint32_t fileId, bool success,
                                      uint32_t targetPeerId, bool usePrivateAck)
{
    const QByteArray done =
        Group::SyncTransport::buildFileDonePacket(OPCODE_FILE_DONE, fileId, success);
    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};
    Group::SyncTransport::sendPreferPrivate(tox, conferenceId, targetPeerId, usePrivateAck,
                                            reinterpret_cast<const uint8_t*>(done.constData()),
                                            static_cast<size_t>(done.size()));
}

/* 【自定义修改】接收方向发送方回执 ACCEPT，携带已收字节数以便发送方续传 */
void CoreFile::sendConferenceFileAccept(uint32_t conferenceId, uint32_t fileId, uint64_t recvOffset,
                                        uint32_t targetPeerId, bool usePrivateAck,
                                        bool supportFriendRoute)
{
    const QByteArray accept =
        Group::SyncTransport::buildFileAcceptPacket(OPCODE_FILE_ACCEPT, fileId, recvOffset,
                                                    supportFriendRoute);
    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};
    Group::SyncTransport::sendPreferPrivate(tox, conferenceId, targetPeerId, usePrivateAck,
                                            reinterpret_cast<const uint8_t*>(accept.constData()),
                                            static_cast<size_t>(accept.size()));
}

/* 【自定义修改】发送失败/超时：保留条目与发送状态（BROKEN 挂起），
 * 关闭文件句柄，等待群重新可用（onConferenceJoined）时自动续传 */
void CoreFile::abortConferenceSend(uint32_t fileId)
{
    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};

    auto it = conferenceSendStates.find(fileId);
    if (it == conferenceSendStates.end() || !it->active) {
        return;
    }
    ConferenceFileSendState& state = *it;
    qWarning().nospace() << "[ConfTransfer] 发送中断 fileId=" << fileId
                         << " 已确认=" << state.ackedOffset << "/"
                         << state.file.progress.getFileSize()
                         << " 重传=" << state.retransmitCount << "次";
    if (state.file.file && state.file.file->isOpen()) {
        state.file.file->close();
    }
    state.file.status = ToxFile::BROKEN;

    ToxFile broken = state.file;
    broken.status = ToxFile::BROKEN;
    if (ToxFile* tracked = findConferenceFile(state.conferenceId, state.fileId)) {
        tracked->status = ToxFile::BROKEN;
    }
    emit conferenceFileTransferInfo(broken);
    scheduleSavePendingTransfers();
}

/* 【自定义修改】群重新可用（重连/应用重启后重新加入）时恢复挂起的发送任务续传 */
void CoreFile::onConferenceJoined(uint32_t conferenceNumber, const ConferenceId& persistentId)
{
    const QString hex = persistentId.toString();
    QVector<uint32_t> toResume;
    {
        const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};
        for (auto it = conferenceSendStates.begin(); it != conferenceSendStates.end(); ++it) {
            ConferenceFileSendState& st = it.value();
            if (!st.active || st.persistentIdHex.isEmpty()) {
                continue;
            }
            if (st.persistentIdHex.compare(hex, Qt::CaseInsensitive) != 0) {
                continue;
            }

            // 重启后群编号可能变化：把 conferenceFileMap 条目从旧编号迁移到当前编号
            const uint32_t oldConferenceId = st.conferenceId;
            st.conferenceId = conferenceNumber;
            st.confKey = getConferenceKey(conferenceNumber, st.fileId);
            st.announceSent = false;
            st.acceptedByReceiver = false;
            st.waitAcceptMs = 0;
            st.completeSent = false;
            st.waitDoneMs = 0;
            st.transientFailureCount = 0;
            st.awaitingChunkAck = false;
            st.chunkAckSupported = false;
            st.waitChunkAckMs = 0;
            st.pendingChunk.clear();
            st.eofReached = false;
            st.firstDoneAtMs = 0;
            st.inFlightChunks.clear();
            st.peerLastRecoveryMs.clear();
            st.privateAckPeers.clear();
            st.donePeers.clear();
            st.chunkSeq = static_cast<uint32_t>(st.ackedOffset / MAX_CONFERENCE_CHUNK_DATA);
            st.bytesSent = static_cast<uint64_t>(st.chunkSeq) * MAX_CONFERENCE_CHUNK_DATA;
            st.lastProgressAckAtMs = QDateTime::currentMSecsSinceEpoch();
            st.startedAtMs = st.lastProgressAckAtMs;
            st.lastUiProgressAtMs = st.lastProgressAckAtMs;
            st.retransmitCount = 0;
            st.file.status = ToxFile::TRANSMITTING;

            // 重新打开文件并 seek 到续传位置（file 指针由 st.file 持有，不能 reset，
            // 否则 setFilePath/open 会空指针解引用）
            if (st.file.file && st.file.file->isOpen()) {
                st.file.file->close();
            }
            {
                const uint64_t oldKey = getConferenceKey(oldConferenceId, st.fileId);
                const auto oldIt = conferenceFileMap.find(oldKey);
                if (oldIt != conferenceFileMap.end()) {
                    ToxFile migrated = *oldIt;
                    conferenceFileMap.erase(oldIt);
                    conferenceFileMap.insert(getConferenceKey(conferenceNumber, st.fileId),
                                             migrated);
                }
            }
            if (ToxFile* tracked = findConferenceFile(st.conferenceId, st.fileId)) {
                if (!tracked->filePath.isEmpty()) {
                    st.file.setFilePath(tracked->filePath);
                }
                tracked->status = ToxFile::TRANSMITTING;
            }
            if (!st.file.open(false)) {
                qWarning() << "onConferenceJoined: Can't reopen file" << st.file.filePath;
                abortConferenceSend(st.fileId);
                continue;
            }
            const qint64 offset = static_cast<qint64>(st.chunkSeq) * MAX_CONFERENCE_CHUNK_DATA;
            if (offset > 0) {
                st.file.file->seek(offset);
            }
            qDebug() << "onConferenceJoined: resume send file" << st.file.fileName << "fileId"
                     << st.fileId << "conf" << conferenceNumber << "offset" << offset;
            toResume.append(st.fileId);
        }
    }
    for (const uint32_t fileId : toResume) {
        uint64_t token = 0;
        {
            const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};
            auto stIt = conferenceSendStates.find(fileId);
            if (stIt != conferenceSendStates.end()) {
                token = ++stIt->scheduleToken;
            }
        }
        QTimer::singleShot(0, this,
                           [this, fileId, token]() { sendConferenceFileNextChunks(fileId, token); });
    }

    // 接收端：重启后群编号可能变化，把已恢复的接收条目迁移到当前群编号，
    // 使重发的 announce 能匹配到已写盘进度（fileId 由发送端持久化保持稳定）
    struct RecvMigration
    {
        uint64_t oldKey;
        uint64_t newKey;
        uint32_t oldConferenceId;
        uint32_t fileId;
    };
    QVector<RecvMigration> recvMigrations;
    for (auto mit = conferenceFileMap.cbegin(); mit != conferenceFileMap.cend(); ++mit) {
        const ToxFile& tf = mit.value();
        if (tf.direction != ToxFile::RECEIVING || tf.conferencePersistentIdHex.isEmpty()) {
            continue;
        }
        if (tf.conferenceId == conferenceNumber) {
            continue;
        }
        if (tf.conferencePersistentIdHex.compare(hex, Qt::CaseInsensitive) != 0) {
            continue;
        }
        recvMigrations.push_back({mit.key(), getConferenceKey(conferenceNumber, tf.fileNum),
                                  tf.conferenceId, tf.fileNum});
    }
    for (const RecvMigration& m : recvMigrations) {
        auto it = conferenceFileMap.find(m.oldKey);
        if (it == conferenceFileMap.end()) {
            continue;
        }
        ToxFile migrated = *it;
        migrated.conferenceId = conferenceNumber;
        conferenceFileMap.erase(it);
        conferenceFileMap.insert(m.newKey, migrated);
        qDebug() << "onConferenceJoined: migrated recv fileId" << m.fileId << "conf"
                 << m.oldConferenceId << "->" << conferenceNumber;
    }
}

/* 【自定义修改】节流保存待续传任务：1000ms 内多次调用只写盘一次 */
void CoreFile::scheduleSavePendingTransfers()
{
    if (m_pendingSaveScheduled) {
        return;
    }
    m_pendingSaveScheduled = true;
    QTimer::singleShot(1000, this, [this]() {
        m_pendingSaveScheduled = false;
        savePendingTransfers();
    });
}

void CoreFile::handleConferenceFileComplete(uint32_t conferenceId, uint32_t peerId,
                                             const uint8_t* data, size_t length)
{
    if (length < 4) {
        qWarning() << "handleConferenceFileComplete: Packet too short";
        return;
    }

    const uint32_t fileId = (static_cast<uint32_t>(data[0]) << 24)
                          | (static_cast<uint32_t>(data[1]) << 16)
                          | (static_cast<uint32_t>(data[2]) << 8)
                          | static_cast<uint32_t>(data[3]);

    const uint64_t confKey = getConferenceKey(conferenceId, fileId);
    if (conferenceSendingKeys.contains(confKey)) {
        return;
    }

    ToxFile* file = findConferenceFile(conferenceId, fileId, false);
    if (file == nullptr) {
        const auto tombIt = recentlyCompletedConferenceFiles.constFind(confKey);
        if (tombIt != recentlyCompletedConferenceFiles.constEnd()) {
            sendConferenceFileDone(conferenceId, fileId, true, peerId, tombIt->usePrivateAck);
            return;
        }
        qWarning() << "handleConferenceFileComplete: No such file" << fileId
                   << "conf" << conferenceId;
        return;
    }
    if (file->direction == ToxFile::SENDING) {
        return;
    }

    file->conferenceSenderPeerId = peerId;
    qDebug() << "[CONF-FILE] recv complete: fileId" << fileId
             << "fileOpen" << (file->file && file->file->isOpen())
             << "contiguous" << file->conferenceContiguousBytes
             << "total" << file->progress.getFileSize();

    if (!(file->file && file->file->isOpen())) {
        file->conferenceCompleteReceived = true;
        emit conferenceFileTransferInfo(*file);
        return;
    }

    const uint64_t total = file->progress.getFileSize();
    if (total > 0 && file->conferenceContiguousBytes < total) {
        qDebug() << "[CONF-FILE] recv complete early/missing chunks: fileId" << fileId
                 << "contiguous" << file->conferenceContiguousBytes
                 << "total" << total << "- requesting missing chunks";
        file->conferenceCompleteReceived = true;
        emit conferenceFileTransferInfo(*file);
        sendConferenceFileAccept(conferenceId, fileId, file->conferenceContiguousBytes, peerId,
                                 file->conferenceUsePrivateAck);
        return;
    }

    qInfo().nospace() << "[ConfTransfer] 接收完成 fileId=" << fileId << " 大小=" << total << "字节";
    file->file->flush();
    file->file->close();
    recentlyCompletedConferenceFiles.insert(
        confKey, {peerId, file->conferenceUsePrivateAck, QDateTime::currentMSecsSinceEpoch(),
                  file->fileName, total});

    const bool usePrivAck = file->conferenceUsePrivateAck;
    sendConferenceFileDone(conferenceId, fileId, true, peerId, usePrivAck);
    QTimer::singleShot(350, this, [this, conferenceId, fileId, peerId, usePrivAck]() {
        sendConferenceFileDone(conferenceId, fileId, true, peerId, usePrivAck);
    });
    file->status = ToxFile::FINISHED;
    emit conferenceFileTransferFinished(*file);
    removeConferenceFile(conferenceId, fileId);
    scheduleSavePendingTransfers();
}

void CoreFile::handleConferenceFileCancel(uint32_t conferenceId, uint32_t peerId,
                                           const uint8_t* data, size_t length)
{
    std::ignore = peerId;
    if (length < 4) {
        qWarning() << "handleConferenceFileCancel: Packet too short";
        return;
    }

    const uint32_t fileId = (static_cast<uint32_t>(data[0]) << 24)
                          | (static_cast<uint32_t>(data[1]) << 16)
                          | (static_cast<uint32_t>(data[2]) << 8)
                          | static_cast<uint32_t>(data[3]);

    // 关键：循环过滤 - 使用 conferenceSendingKeys 精确跟踪自己发送的文件
    const uint64_t confKey = getConferenceKey(conferenceId, fileId);
    if (conferenceSendingKeys.contains(confKey)) {
        return; // 自己发送的回环，忽略
    }

    ToxFile* file = findConferenceFile(conferenceId, fileId);
    if (file == nullptr) {
        qWarning() << "handleConferenceFileCancel: No such file" << fileId;
        return;
    }
    if (file->direction == ToxFile::SENDING) {
        return;
    }

    file->status = ToxFile::CANCELED;
    if (file->file && file->file->isOpen()) {
        file->file->close();
    }
    emit conferenceFileTransferCancelled(*file);
    removeConferenceFile(conferenceId, fileId);
    conferenceSendStates.remove(fileId);
    scheduleSavePendingTransfers();
}

ToxFile* CoreFile::findConferenceFile(uint32_t conferenceId, uint32_t fileId, bool warnIfMissing)
{
    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};
    const uint64_t key = getConferenceKey(conferenceId, fileId);
    if (conferenceFileMap.contains(key)) {
        return &conferenceFileMap[key];
    }
    if (warnIfMissing) {
        qWarning() << "findConferenceFile: File" << conferenceId << ':' << fileId << "doesn't exist";
    }
    return nullptr;
}

void CoreFile::addConferenceFile(uint32_t conferenceId, uint32_t fileId, const ToxFile& file)
{
    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};
    const uint64_t key = getConferenceKey(conferenceId, fileId);
    if (conferenceFileMap.contains(key)) {
        qWarning() << "addConferenceFile: Overwriting existing file" << conferenceId << ':' << fileId;
    }
    conferenceFileMap.insert(key, file);
}

void CoreFile::acceptConferenceFileRecvRequest(uint32_t conferenceId, uint32_t fileId, QString path)
{
    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};

    ToxFile* file = findConferenceFile(conferenceId, fileId);
    if (file == nullptr) {
        qWarning("acceptConferenceFileRecvRequest: No such file");
        return;
    }

    file->setFilePath(path);
    if (!file->open(true)) {
        qWarning() << "acceptConferenceFileRecvRequest: Unable to open file" << path;
        return;
    }

    for (auto pIt = file->conferencePendingChunks.cbegin();
         pIt != file->conferencePendingChunks.cend(); ++pIt) {
        const qint64 writePos = static_cast<qint64>(pIt.key()) * MAX_CONFERENCE_CHUNK_DATA;
        file->file->seek(writePos);
        file->file->write(pIt.value());
        file->conferenceReceivedSeqs.insert(pIt.key());
    }
    file->conferencePendingChunks.clear();
    if (!file->conferenceRecvBuffer.isEmpty()) {
        file->file->seek(static_cast<qint64>(file->conferenceContiguousBytes));
        file->file->write(file->conferenceRecvBuffer);
        file->conferenceRecvBuffer.clear();
    }
    Group::FileWindow::advanceContiguousBytes(*file, MAX_CONFERENCE_CHUNK_DATA);

    const uint64_t total = file->progress.getFileSize();
    if (file->conferenceCompleteReceived && (total == 0 || file->conferenceContiguousBytes >= total)) {
        file->file->flush();
        file->file->close();
        recentlyCompletedConferenceFiles.insert(
            getConferenceKey(conferenceId, fileId),
            {file->conferenceSenderPeerId, file->conferenceUsePrivateAck,
             QDateTime::currentMSecsSinceEpoch(), file->fileName, total});
        sendConferenceFileDone(conferenceId, fileId, true, file->conferenceSenderPeerId,
                               file->conferenceUsePrivateAck);
        file->status = ToxFile::FINISHED;
        emit conferenceFileTransferFinished(*file);
        removeConferenceFile(conferenceId, fileId);
        scheduleSavePendingTransfers();
        return;
    }

    bool supportFriendRoute = false;
    if (total >= kFriendRouteThresholdBytes && core != nullptr) {
        uint32_t senderFriendId = 0;
        if (tryFindOnlineFriendByPk(file->conferenceSenderPk, senderFriendId)) {
            const ConferenceId persistentId = core->getConferencePersistentId(conferenceId);
            const QByteArray routeId = buildConferenceFriendRouteId(persistentId, fileId);
            file->resumeFileId = routeId;
            friendRouteReceives.insert(
                routeId, {conferenceId, fileId, file->conferenceSenderPeerId,
                          file->conferenceUsePrivateAck, file->conferenceSenderPk, path});
            supportFriendRoute = true;
        }
    }

    sendConferenceFileAccept(conferenceId, fileId, file->conferenceContiguousBytes,
                             file->conferenceSenderPeerId, file->conferenceUsePrivateAck,
                             supportFriendRoute);

    file->status = ToxFile::TRANSMITTING;
    emit conferenceFileTransferInfo(*file);
}

void CoreFile::removeConferenceFile(uint32_t conferenceId, uint32_t fileId)
{
    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};
    const uint64_t key = getConferenceKey(conferenceId, fileId);
    if (!conferenceFileMap.contains(key)) {
        qWarning() << "removeConferenceFile: No such file in queue";
        return;
    }
    ToxFile& file = conferenceFileMap[key];
    if (file.file && file.file->isOpen()) {
        file.file->close();
    }
    conferenceFileMap.remove(key);
    conferenceSendingKeys.remove(key);
}

// ============== 群聊消息撤回/回复/反应 ==============

/* 发送群聊消息撤回：opcode(1) + messageId 长度(2) + messageId */
void CoreFile::sendConferenceRecall(uint32_t conferenceId, const QString& messageId)
{
    const QByteArray idBytes = messageId.toUtf8();
    if (idBytes.size() > UINT16_MAX) return;
    QByteArray packet;
    packet.append(OPCODE_MESSAGE_RECALL);
    packet.append(static_cast<uint8_t>((idBytes.size() >> 8) & 0xFF));
    packet.append(static_cast<uint8_t>(idBytes.size() & 0xFF));
    packet.append(idBytes);
    qDebug().nospace() << "[ConfRecallSend] conf=" << conferenceId << " id=" << messageId
                       << " len=" << idBytes.size();
    sendConferenceCustomData(conferenceId,
                              reinterpret_cast<const uint8_t*>(packet.constData()),
                              packet.size());
    // 【自定义修复】覆盖 NGC 未确认窗口的静默丢包：延迟补救重发两次
    sendConferenceCustomDataDelayed(conferenceId, packet, 600);
    sendConferenceCustomDataDelayed(conferenceId, packet, 1800);
}

/* 发送群聊引用回复：opcode(1) + replyToId长度(2) + replyToId + replyContent长度(2) + replyContent */
void CoreFile::sendConferenceReply(uint32_t conferenceId, const QString& replyToId,
                                   const QString& replyContent, const QString& message)
{
    std::ignore = message;  // 回复消息通过正常文本通道发送，这里只传引用信息
    const QByteArray toBytes = replyToId.toUtf8();
    const QByteArray contentBytes = replyContent.toUtf8();
    if (toBytes.size() > UINT16_MAX || contentBytes.size() > UINT16_MAX) return;
    QByteArray packet;
    packet.append(OPCODE_MESSAGE_REPLY);
    auto put16 = [&](uint16_t val) {
        packet.append(static_cast<uint8_t>((val >> 8) & 0xFF));
        packet.append(static_cast<uint8_t>(val & 0xFF));
    };
    put16(toBytes.size());
    packet.append(toBytes);
    put16(contentBytes.size());
    packet.append(contentBytes);
    sendConferenceCustomData(conferenceId,
                              reinterpret_cast<const uint8_t*>(packet.constData()),
                              packet.size());
}

/* 发送群聊消息反应：opcode(1) + messageId长度(2) + messageId + reaction */
void CoreFile::sendConferenceReaction(uint32_t conferenceId, const QString& messageId,
                                      const QString& reaction)
{
    const QByteArray idBytes = messageId.toUtf8();
    const QByteArray reactBytes = reaction.toUtf8();
    if (idBytes.size() > UINT16_MAX || reactBytes.size() > UINT16_MAX) return;
    QByteArray packet;
    packet.append(OPCODE_MESSAGE_REACT);
    auto put16 = [&](uint16_t val) {
        packet.append(static_cast<uint8_t>((val >> 8) & 0xFF));
        packet.append(static_cast<uint8_t>(val & 0xFF));
    };
    put16(idBytes.size());
    packet.append(idBytes);
    packet.append(reactBytes);
    sendConferenceCustomData(conferenceId,
                              reinterpret_cast<const uint8_t*>(packet.constData()),
                              packet.size());
    // 【自定义修复】覆盖 NGC 未确认窗口的静默丢包：延迟补救重发两次
    sendConferenceCustomDataDelayed(conferenceId, packet, 600);
    sendConferenceCustomDataDelayed(conferenceId, packet, 1800);
}

/* 发送群聊消息编辑：opcode(1) + messageId长度(2) + messageId + newContent长度(2) + newContent */
void CoreFile::sendConferenceEdit(uint32_t conferenceId, const QString& messageId,
                                  const QString& newContent)
{
    const QByteArray idBytes = messageId.toUtf8();
    const QByteArray contentBytes = newContent.toUtf8();
    if (idBytes.size() > UINT16_MAX || contentBytes.size() > UINT16_MAX) return;
    QByteArray packet;
    packet.append(OPCODE_MESSAGE_EDIT);
    auto put16 = [&](uint16_t val) {
        packet.append(static_cast<uint8_t>((val >> 8) & 0xFF));
        packet.append(static_cast<uint8_t>(val & 0xFF));
    };
    put16(idBytes.size());
    packet.append(idBytes);
    put16(contentBytes.size());
    packet.append(contentBytes);
    qDebug().nospace() << "[ConfEditSend] conf=" << conferenceId << " id=" << messageId
                       << " newLen=" << contentBytes.size();
    sendConferenceCustomData(conferenceId,
                              reinterpret_cast<const uint8_t*>(packet.constData()),
                              packet.size());
    // 【自定义修复】覆盖 NGC 未确认窗口的静默丢包：延迟补救重发两次
    sendConferenceCustomDataDelayed(conferenceId, packet, 600);
    sendConferenceCustomDataDelayed(conferenceId, packet, 1800);
}

/* 发送群聊消息置顶：opcode(1) + messageId长度(2) + messageId + preview长度(2) + preview */
void CoreFile::sendConferencePin(uint32_t conferenceId, const QString& messageId,
                                 const QString& preview)
{
    const QByteArray idBytes = messageId.toUtf8();
    if (idBytes.isEmpty() || idBytes.size() > UINT16_MAX) {
        return;
    }
    const size_t fixedBytes = 2 + static_cast<size_t>(idBytes.size()) + 2;
    if (fixedBytes > MAX_CONFERENCE_CHUNK_PAYLOAD) {
        return;
    }
    QByteArray previewBytes = preview.toUtf8();
    const size_t maxPreview = MAX_CONFERENCE_CHUNK_PAYLOAD - fixedBytes;
    if (static_cast<size_t>(previewBytes.size()) > maxPreview) {
        int cut = static_cast<int>(maxPreview);
        while (cut > 0 && (static_cast<uint8_t>(previewBytes.at(cut)) & 0xC0) == 0x80) {
            --cut;
        }
        previewBytes.truncate(cut);
    }
    QByteArray packet;
    packet.append(OPCODE_MESSAGE_PIN);
    auto put16 = [&](uint16_t val) {
        packet.append(static_cast<uint8_t>((val >> 8) & 0xFF));
        packet.append(static_cast<uint8_t>(val & 0xFF));
    };
    put16(static_cast<uint16_t>(idBytes.size()));
    packet.append(idBytes);
    put16(static_cast<uint16_t>(previewBytes.size()));
    packet.append(previewBytes);
    sendConferenceCustomData(conferenceId,
                             reinterpret_cast<const uint8_t*>(packet.constData()),
                             packet.size());
    sendConferenceCustomDataDelayed(conferenceId, packet, 600);
    sendConferenceCustomDataDelayed(conferenceId, packet, 1800);
}

/* 发送群聊取消置顶：opcode(1) + messageId长度(2) + messageId */
void CoreFile::sendConferenceUnpin(uint32_t conferenceId, const QString& messageId)
{
    const QByteArray idBytes = messageId.toUtf8();
    if (idBytes.isEmpty() || idBytes.size() > UINT16_MAX) {
        return;
    }
    QByteArray packet;
    packet.append(OPCODE_MESSAGE_UNPIN);
    packet.append(static_cast<uint8_t>((idBytes.size() >> 8) & 0xFF));
    packet.append(static_cast<uint8_t>(idBytes.size() & 0xFF));
    packet.append(idBytes);
    sendConferenceCustomData(conferenceId,
                             reinterpret_cast<const uint8_t*>(packet.constData()),
                             packet.size());
    sendConferenceCustomDataDelayed(conferenceId, packet, 600);
    sendConferenceCustomDataDelayed(conferenceId, packet, 1800);
}
/* 处理群聊消息撤回 */
void CoreFile::handleConferenceMessageRecall(uint32_t conferenceId, uint32_t peerId,
                                              const uint8_t* data, size_t length)
{
    std::ignore = peerId;
    if (length < 3) { qWarning() << "handleConferenceMessageRecall: malformed packet, length" << length; return; }  // 最小：长度(2) + 至少1字节messageId
    const uint16_t idLen = (static_cast<uint16_t>(data[0]) << 8) | static_cast<uint16_t>(data[1]);
    if (idLen < 1 || static_cast<size_t>(2 + idLen) > length) { qWarning() << "handleConferenceMessageRecall: bad idLen" << idLen << "length" << length; return; }
    const QString messageId = QString::fromUtf8(reinterpret_cast<const char*>(data + 2), idLen);
    qDebug().nospace() << "[ConfRecallRecv] conf=" << conferenceId
                       << " peer=" << peerId
                       << " id=" << messageId
                       << " idLen=" << idLen;
    emit conferenceMessageRecalled(conferenceId, peerId, messageId);
}

/* 处理群聊消息置顶 */
void CoreFile::handleConferenceMessagePin(uint32_t conferenceId, uint32_t peerId,
                                          const uint8_t* data, size_t length)
{
    if (length < 4) {
        return;
    }
    size_t offset = 0;
    const uint16_t idLen = (static_cast<uint16_t>(data[offset]) << 8) | static_cast<uint16_t>(data[offset + 1]);
    offset += 2;
    if (idLen < 1 || offset + idLen + 2 > length) {
        return;
    }
    const QString messageId = QString::fromUtf8(reinterpret_cast<const char*>(data + offset), idLen);
    offset += idLen;
    const uint16_t previewLen = (static_cast<uint16_t>(data[offset]) << 8) | static_cast<uint16_t>(data[offset + 1]);
    offset += 2;
    if (offset + previewLen > length) {
        return;
    }
    const QString preview = QString::fromUtf8(reinterpret_cast<const char*>(data + offset), previewLen);
    emit conferenceMessagePinned(conferenceId, peerId, messageId, preview);
}

/* 处理群聊取消置顶 */
void CoreFile::handleConferenceMessageUnpin(uint32_t conferenceId, uint32_t peerId,
                                            const uint8_t* data, size_t length)
{
    if (length < 3) {
        return;
    }
    const uint16_t idLen = (static_cast<uint16_t>(data[0]) << 8) | static_cast<uint16_t>(data[1]);
    if (idLen < 1 || static_cast<size_t>(2 + idLen) > length) {
        return;
    }
    const QString messageId = QString::fromUtf8(reinterpret_cast<const char*>(data + 2), idLen);
    emit conferenceMessageUnpinned(conferenceId, peerId, messageId);
}

/* 处理群聊引用回复 */
void CoreFile::handleConferenceMessageReply(uint32_t conferenceId, uint32_t peerId,
                                              const uint8_t* data, size_t length)
{
    std::ignore = peerId;
    if (length < 4) { qWarning() << "handleConferenceMessageReply: malformed packet, length" << length; return; }  // 最小：replyToId长度(2) + 1 + replyContent长度(2) + 0
    size_t offset = 0;
    uint16_t toLen = (static_cast<uint16_t>(data[offset]) << 8) | static_cast<uint16_t>(data[offset + 1]);
    offset += 2;
    if (offset + toLen > length) { qWarning() << "handleConferenceMessageReply: replyToId exceeds packet"; return; }
    const QString replyToId = QString::fromUtf8(reinterpret_cast<const char*>(data + offset), toLen);
    offset += toLen;
    if (offset + 2 > length) { qWarning() << "handleConferenceMessageReply: truncated content length"; return; }
    uint16_t contentLen = (static_cast<uint16_t>(data[offset]) << 8) | static_cast<uint16_t>(data[offset + 1]);
    offset += 2;
    if (offset + contentLen > length) { qWarning() << "handleConferenceMessageReply: content exceeds packet"; return; }
    const QString replyContent = QString::fromUtf8(reinterpret_cast<const char*>(data + offset), contentLen);
    // 【自定义修复】群聊引用回复：把引用元数据暂存到 Core，待正文本体到达时配对，
    // 使被引用内容显示为正文上方引用卡片，原消息与回复聚合连续展示。
    core->storePendingConferenceReply(conferenceId, peerId, replyToId, replyContent);
}

/* 处理群聊消息反应 */
void CoreFile::handleConferenceMessageReact(uint32_t conferenceId, uint32_t peerId,
                                              const uint8_t* data, size_t length)
{
    std::ignore = peerId;
    if (length < 3) return;  // 最小：长度(2) + 至少1字节messageId + reaction
    const uint16_t idLen = (static_cast<uint16_t>(data[0]) << 8) | static_cast<uint16_t>(data[1]);
    if (idLen < 1 || static_cast<size_t>(2 + idLen) >= length) return;
    const QString messageId = QString::fromUtf8(reinterpret_cast<const char*>(data + 2), idLen);
    const size_t reactLen = length - 2 - idLen;
    const QString reaction = QString::fromUtf8(reinterpret_cast<const char*>(data + 2 + idLen), reactLen);
    emit conferenceMessageReacted(conferenceId, peerId, messageId, reaction);
}

/* 处理群聊消息编辑 */
void CoreFile::handleConferenceMessageEdit(uint32_t conferenceId, uint32_t peerId,
                                           const uint8_t* data, size_t length)
{
    std::ignore = peerId;
    if (length < 4) return;  // 最小：messageId长度(2) + 1 + newContent长度(2) + 0
    size_t offset = 0;
    uint16_t idLen = (static_cast<uint16_t>(data[offset]) << 8) | static_cast<uint16_t>(data[offset + 1]);
    offset += 2;
    if (offset + idLen > length) return;
    const QString messageId = QString::fromUtf8(reinterpret_cast<const char*>(data + offset), idLen);
    offset += idLen;
    if (offset + 2 > length) return;
    uint16_t contentLen = (static_cast<uint16_t>(data[offset]) << 8) | static_cast<uint16_t>(data[offset + 1]);
    offset += 2;
    if (offset + contentLen > length) return;
    const QString newContent = QString::fromUtf8(reinterpret_cast<const char*>(data + offset), contentLen);
    // 【调试日志】群编辑指令到达 CoreFile 层
    qDebug().nospace() << "[ConfEditRecv] conf=" << conferenceId
                       << " peer=" << peerId
                       << " id=" << messageId
                       << " contentLen=" << newContent.size()
                       << " preview=" << newContent.left(30);
    emit conferenceMessageEdited(conferenceId, peerId, messageId, newContent);
}

// ============== 管理员系统 ==============







/* 广播群头像（PNG 数据，自动分片传输） */
void CoreFile::sendConferenceAvatar(uint32_t conferenceId, const QByteArray& pngData)
{
    const int total = pngData.size();
    int offset = 0;
    uint32_t seq = 0;
    while (offset < total) {
        const int chunk = qMin(static_cast<int>(MAX_CONFERENCE_CHUNK_DATA), total - offset);
        QByteArray packet;
        packet.reserve(1 + 4 + 4 + chunk);
        packet.append(OPCODE_AVATAR_SYNC);
        const auto totalLE = static_cast<uint32_t>(qToLittleEndian(static_cast<uint32_t>(total)));
        const auto seqLE = static_cast<uint32_t>(qToLittleEndian(seq));
        packet.append(reinterpret_cast<const char*>(&totalLE), 4);
        packet.append(reinterpret_cast<const char*>(&seqLE), 4);
        packet.append(pngData.mid(offset, chunk));
        sendConferenceCustomData(conferenceId, reinterpret_cast<const uint8_t*>(packet.constData()),
                                 packet.size());
        offset += chunk;
        ++seq;
    }
}

/* 新成员入群后请求群头像（群主须回应） */
void CoreFile::sendConferenceAvatarRequest(uint32_t conferenceId)
{
    QByteArray packet;
    packet.append(OPCODE_AVATAR_SYNC);
    // 空 payload 表示请求（与分片包区分：分片包至少含 total_len(4)）
    sendConferenceCustomData(conferenceId, reinterpret_cast<const uint8_t*>(packet.constData()),
                             packet.size());
}

/* 接收群头像分片，重组完成后 emit conferenceAvatarSynced */
void CoreFile::handleConferenceAvatarSync(uint32_t conferenceId, uint32_t peerId,
                                          const uint8_t* data, size_t length)
{
    std::ignore = peerId;
    // 空 payload（仅 opcode）= 头像请求
    if (length < 8) {
        emit conferenceAvatarSynced(conferenceId, QByteArray());  // 请求：由群主回应
        return;
    }
    if (length < 9) return;  // 至少 4+4+1
    uint32_t totalLE = 0, seqLE = 0;
    memcpy(&totalLE, data, 4);
    memcpy(&seqLE, data + 4, 4);
    const uint32_t total = qFromLittleEndian(totalLE);
    const uint32_t seq = qFromLittleEndian(seqLE);
    const QByteArray chunk(reinterpret_cast<const char*>(data + 8), static_cast<int>(length - 8));

    QByteArray& buf = m_avatarBuffers[conferenceId];
    if (seq == 0) {
        buf.clear();
    }
    // 简单按 seq 顺序拼接（自定义协议，发送方保证顺序）
    buf.append(chunk);
    if (buf.size() >= static_cast<int>(total)) {
        buf.resize(static_cast<int>(total));
        const QByteArray result = buf;
        m_avatarBuffers.remove(conferenceId);
        emit conferenceAvatarSynced(conferenceId, result);
    }
}

/* 群简介协议：广播最新简介，格式 [len(2, big-endian)][UTF-8 文本]，空文本仅发长度0 */
void CoreFile::sendConferenceDescription(uint32_t conferenceId, const QString& text)
{
    qDebug().nospace() << "[GrpLog] CORE_DESC grp=" << conferenceId
                       << " len=" << text.size();
    const QByteArray utf8 = text.toUtf8();
    const int len = qMin(utf8.size(), MAX_CONFERENCE_DESC_BYTES);  // 群简介上限
    QByteArray packet;
    packet.reserve(1 + 2 + len);
    packet.append(OPCODE_DESC_SYNC);
    packet.append(static_cast<char>((len >> 8) & 0xFF));
    packet.append(static_cast<char>(len & 0xFF));
    packet.append(utf8.left(len));
    sendConferenceCustomData(conferenceId, reinterpret_cast<const uint8_t*>(packet.constData()),
                             packet.size());
}

/* 群简介请求：空 payload，管理员收到后回发当前简介 */
void CoreFile::sendConferenceDescriptionRequest(uint32_t conferenceId)
{
    QByteArray packet;
    packet.append(OPCODE_DESC_SYNC);
    sendConferenceCustomData(conferenceId, reinterpret_cast<const uint8_t*>(packet.constData()),
                             packet.size());
}

/* 接收群简介：空 payload 为请求（由管理员在 ConferenceForm 层回应），否则转发文本 */
void CoreFile::handleConferenceDescription(uint32_t conferenceId, uint32_t peerId,
                                           const uint8_t* data, size_t length)
{
    std::ignore = peerId;
    if (length < 2) {
        // 仅 opcode 或长度不足：视为请求，交给上层判断是否由管理员回应
        emit conferenceDescriptionSynced(conferenceId, QString());
        return;
    }
    const int len = (static_cast<int>(data[0]) << 8) | static_cast<int>(data[1]);
    if (static_cast<size_t>(len) > length - 2) {
        return;  // 截断包，忽略
    }
    const QString text = QString::fromUtf8(reinterpret_cast<const char*>(data + 2), len);
    emit conferenceDescriptionSynced(conferenceId, text);
}

/* === 离线消息恢复：发送历史查询请求 === */
void CoreFile::sendHistoryQuery(uint32_t conferenceId, uint64_t lastTimestamp)
{
    const QByteArray packet =
        Group::SyncTransport::buildHistoryQueryPacket(OPCODE_HISTORY_QUERY, lastTimestamp, true);
    sendConferenceCustomData(conferenceId, reinterpret_cast<const uint8_t*>(packet.constData()),
                             static_cast<size_t>(packet.size()));
}

/* === 离线消息恢复：发送单条历史消息 === */
void CoreFile::sendHistoryMessage(uint32_t conferenceId, const ToxPk& senderPk,
                                   uint64_t timestamp, const QString& content, bool isAction,
                                   bool usePrivate, uint32_t targetPeerId)
{
    // 格式：[操作码][发送者公钥(32)][时间戳(8)][动作标志(1)][正文]
    const QByteArray& pkBytes = senderPk.getByteArray();
    const QByteArray& contentBytes = content.toUtf8();
    QByteArray packet;
    packet.reserve(1 + 32 + 8 + 1 + contentBytes.size());
    packet.append(OPCODE_HISTORY_MESSAGE);
    packet.append(pkBytes);
    packet.append(reinterpret_cast<const char*>(&timestamp), 8);
    packet.append(static_cast<char>(isAction ? 1 : 0));
    packet.append(contentBytes);
    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};
    Group::SyncTransport::sendPreferPrivate(tox, conferenceId, targetPeerId, usePrivate,
                                            reinterpret_cast<const uint8_t*>(packet.constData()),
                                            static_cast<size_t>(packet.size()));
}

/* === 离线消息恢复：发送历史同步结束标记 === */
void CoreFile::sendHistoryEnd(uint32_t conferenceId, uint32_t totalCount,
                              bool usePrivate, uint32_t targetPeerId)
{
    const QByteArray packet =
        Group::SyncTransport::buildHistoryEndPacket(OPCODE_HISTORY_END, totalCount);
    const QMutexLocker<QRecursiveMutex> locker{coreLoopLock};
    Group::SyncTransport::sendPreferPrivate(tox, conferenceId, targetPeerId, usePrivate,
                                            reinterpret_cast<const uint8_t*>(packet.constData()),
                                            static_cast<size_t>(packet.size()));
}

/* 接收远程管理员设置指令 */
void CoreFile::handleConferenceAdminSet(uint32_t conferenceId, uint32_t peerId,
                                         const uint8_t* data, size_t length)
{
    // 最小：targetPk(32) + isAdmin(1) = 33字节
    if (length < 33) {
        qWarning() << "handleConferenceAdminSet: 数据包太短";
        return;
    }

    /* 【安全修复·鉴权】此包原先零校验，任何普通成员都能发，
     * 把自己"设成管理员"。现按发送者的真实角色校验：仅群主可授权。
     * peerId 直接来自协议回调，就是发送者的群内编号，天然可信。 */
    const Group::ModerationResult check = Group::Moderation::verifyRemoteSender(
        *core, conferenceId, peerId, Group::Action::GrantModerator);
    if (!check.success) {
        qWarning().nospace() << "[GrpLog] 拒绝管理员设置 grp=" << conferenceId
                            << " 原因:" << check.message;
        return;
    }

    // 提取目标成员公钥
    const QByteArray pkBytes(reinterpret_cast<const char*>(data), 32);
    const ToxPk targetPk(pkBytes);
    const bool isAdmin = (data[32] != 0x00);

    /* 真正生效的动作交给组件走协议层完成 —— 收到别人的指令时，
     * 由本机以群主身份调用原生接口，才能让角色被协议层真正改掉并同步出去。 */
    const Group::ModerationResult applied =
        Group::Moderation::setModerator(*core, conferenceId, targetPk, isAdmin);
    if (!applied.success) {
        qWarning().nospace() << "[GrpLog] 应用管理员设置失败 grp=" << conferenceId
                            << " 原因:" << applied.message;
        return;
    }

    emit conferenceAdminSet(conferenceId, peerId, targetPk, isAdmin);
}




/* 接收远程踢出成员指令（老客户端兼容路径） */
void CoreFile::handleConferenceKickPeer(uint32_t conferenceId, uint32_t peerId,
                                         const uint8_t* data, size_t length)
{
    if (length < 32) {
        qWarning() << "handleConferenceKickPeer: 数据包太短";
        return;
    }

    /* 【安全修复·鉴权】此包原先零校验，任何普通成员都能发来踢人。
     * 现按发送者的真实角色校验：群主或管理员才有权移出成员。 */
    const Group::ModerationResult check =
        Group::Moderation::verifyRemoteSender(*core, conferenceId, peerId, Group::Action::KickPeer);
    if (!check.success) {
        qWarning().nospace() << "[GrpLog] 拒绝移出成员 grp=" << conferenceId
                            << " 原因:" << check.message;
        return;
    }

    const QByteArray pkBytes(reinterpret_cast<const char*>(data), 32);
    const ToxPk targetPk(pkBytes);

    /* 由本机调用协议层原生接口真正踢人。
     * 只发信号不执行是此前的缺陷：被踢者仍在群里、还能继续发言。 */
    const Group::ModerationResult applied = Group::Moderation::kickPeer(*core, conferenceId, targetPk);
    if (!applied.success) {
        qWarning().nospace() << "[GrpLog] 执行移出成员失败 grp=" << conferenceId
                            << " 原因:" << applied.message;
        return;
    }

    emit conferencePeerKicked(conferenceId, peerId, targetPk);
}




/* === 离线消息恢复：处理历史查询请求 === */
void CoreFile::handleHistoryQuery(uint32_t conferenceId, uint32_t peerId,
                                   const uint8_t* data, size_t length)
{
    // 格式：[lastTimestamp(8)][flags(1)?]
    uint64_t lastTimestamp = 0;
    if (length >= 8) {
        memcpy(&lastTimestamp, data, 8);
    }
    const bool usePrivateReply = (length >= 9) && ((data[8] & 0x01) != 0);
    emit conferenceHistoryQuery(conferenceId, peerId, lastTimestamp, usePrivateReply);
}

/* === 离线消息恢复：处理单条历史消息 === */
void CoreFile::handleHistoryMessage(uint32_t conferenceId, uint32_t peerId,
                                     const uint8_t* data, size_t length)
{
    // 格式：[senderPk(32)][timestamp(8)][isAction(1)][content]
    if (length < 41) {
        qWarning() << "handleHistoryMessage: 数据包太短";
        return;
    }
    const QByteArray pkBytes(reinterpret_cast<const char*>(data), 32);
    const ToxPk senderPk(pkBytes);
    uint64_t timestamp = 0;
    memcpy(&timestamp, data + 32, 8);
    const bool isAction = (data[40] != 0x00);
    const QByteArray contentBytes(reinterpret_cast<const char*>(data + 41), length - 41);
    const QString content = QString::fromUtf8(contentBytes);
    emit conferenceHistoryMessage(conferenceId, peerId, senderPk, timestamp, content, isAction);
}

/* === 离线消息恢复：处理历史同步结束 === */
void CoreFile::handleHistoryEnd(uint32_t conferenceId, uint32_t peerId,
                                 const uint8_t* data, size_t length)
{
    // 格式：[totalCount(4)]
    if (length < 4) {
        qWarning() << "handleHistoryEnd: 数据包太短";
        return;
    }
    uint32_t totalCount = 0;
    memcpy(&totalCount, data, 4);
    totalCount = qFromLittleEndian(totalCount);
    emit conferenceHistoryEnd(conferenceId, peerId, totalCount);
}
