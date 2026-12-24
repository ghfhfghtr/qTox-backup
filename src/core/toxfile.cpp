/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "src/core/toxfile.h"

#include <QFile>
#include <QRegularExpression>

#include <tox/tox.h>
#include <utility>

#define TOX_HEX_ID_LENGTH 2 * TOX_ADDRESS_SIZE

/**
 * @file corestructs.h
 * @brief Some headers use Core structs but don't need to include all of core.h
 *
 * They should include this file directly instead to reduce compilation times
 *
 * @var uint8_t ToxFile::fileKind
 * @brief Data file (default) or avatar
 */

ToxFile::ToxFile()
    : fileKind(0)
    , fileNum(0)
    , friendId(0)
    , status(INITIALIZING)
    , direction(SENDING)
    , progress(0)
{
}

/**
 * @brief ToxFile constructor
 */
ToxFile::ToxFile(uint32_t fileNum_, uint32_t friendId_, QString fileName_, QString filePath_,
                 uint64_t filesize, FileDirection direction_)
    : fileKind{TOX_FILE_KIND_DATA}
    , fileNum(fileNum_)
    , friendId(friendId_)
    , fileName{std::move(fileName_)}
    , filePath{filePath_}
    , file{new QFile(filePath_)}
    , status{INITIALIZING}
    , direction{direction_}
    , progress(filesize)
{
}

/* 群聊文件传输构造函数 */
ToxFile::ToxFile(uint32_t conferenceId_, QString fileName_, QString filePath_,
                 uint64_t filesize, FileDirection direction_)
    : fileKind{TOX_FILE_KIND_DATA}
    , fileNum(0)
    , friendId(0)
    , conferenceId(conferenceId_)
    , isConference{true}
    , fileName{std::move(fileName_)}
    , filePath{filePath_}
    , file{new QFile(filePath_)}
    , status{INITIALIZING}
    , direction{direction_}
    , progress(filesize)
{
}

bool ToxFile::operator==(const ToxFile& other) const
{
    if (isConference != other.isConference)
        return false;
    if (isConference)
        return (fileNum == other.fileNum) && (conferenceId == other.conferenceId);
    return (fileNum == other.fileNum) && (friendId == other.friendId)
            && (direction == other.direction);
}

bool ToxFile::operator!=(const ToxFile& other) const
{
    return !(*this == other);
}

void ToxFile::setFilePath(QString path)
{
    filePath = path;
    file->setFileName(path);
}

bool ToxFile::open(bool write, bool newFile)
{
    if (!write) {
        return file->open(QIODevice::ReadOnly);
    }
    return file->open(newFile ? QIODevice::WriteOnly | QIODevice::NewOnly : QIODevice::ReadWrite);
}

bool ToxFile::isChatFile() const
{
    return fileKind == TOX_FILE_KIND_DATA && !fileName.isEmpty() && sharedRequestId == 0;
}

bool ToxFile::canResume() const
{
    // 头像只保存在内存中，不能降级为磁盘文件续传；未选择保存位置的接收也无从恢复。
    return isChatFile() && !filePath.isEmpty();
}
