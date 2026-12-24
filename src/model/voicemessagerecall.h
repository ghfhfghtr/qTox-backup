/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "src/core/toxfile.h"
#include "src/core/toxpk.h"
#include "src/persistence/messageeditmanager.h"
#include <QCryptographicHash>

// Both endpoints retain the transfer ID; local paths and timestamps differ.
namespace VoiceMessageRecall {
inline bool isVoice(const ToxFile& file)
{
    return file.fileName.endsWith(QStringLiteral(".opus"), Qt::CaseInsensitive);
}
inline QString id(const ToxFile& file)
{
    if (!isVoice(file)) return {};
    const QByteArray identity = file.resumeFileId.isEmpty() ? file.fileName.toUtf8() : file.resumeFileId;
    return QStringLiteral("f17e") + QString::fromLatin1(QCryptographicHash::hash(
        QByteArrayLiteral("qtox-voice-recall-v1:") + identity, QCryptographicHash::Sha256).toHex().left(12));
}
inline QString key(const ToxPk& sender, const QString& messageId)
{
    return QStringLiteral("voice:") + sender.toString() + QLatin1Char(':') + messageId.toLower();
}
inline bool recalled(const ToxPk& sender, const ToxFile& file)
{
    return isVoice(file) && MessageEditManager::getInstance().get(key(sender, id(file))).recalled;
}
inline void remember(const ToxPk& sender, const QString& messageId)
{
    MessageEditManager::getInstance().recordRecall(key(sender, messageId), QDateTime::currentDateTimeUtc());
}
}
