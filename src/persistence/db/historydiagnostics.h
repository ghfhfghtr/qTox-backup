/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <QDebug>
#include <QFileInfo>
#include <QStorageInfo>
#include <sqlite3.h>

// 不记录密码、密钥、聊天正文、SQL 参数或绝对路径。
namespace HistoryDiagnostics {
inline void environment(const QString& path, bool encrypted, bool loggingEnabled)
{
    const QFileInfo file(path);
    const QFileInfo directory(file.absolutePath());
    const QStorageInfo storage(file.absolutePath());
    qInfo().nospace() << "[HistoryDiag] stage=open_environment encrypted=" << encrypted
        << " logging_enabled=" << loggingEnabled << " db_exists=" << file.exists()
        << " db_size=" << (file.exists() ? file.size() : -1)
        << " db_readable=" << file.isReadable() << " db_writable=" << file.isWritable()
        << " directory_exists=" << directory.exists() << " directory_writable=" << directory.isWritable()
        << " storage_valid=" << storage.isValid() << " storage_readonly=" << storage.isReadOnly()
        << " free_bytes=" << (storage.isReady() ? storage.bytesAvailable() : -1)
        << " wal_exists=" << QFileInfo::exists(path + QStringLiteral("-wal"))
        << " shm_exists=" << QFileInfo::exists(path + QStringLiteral("-shm"));
}

inline void sqliteFailure(sqlite3* database, const char* stage, int result)
{
    const int extended = database ? sqlite3_extended_errcode(database) : result;
    const int primary = extended & 0xff;
    qWarning().nospace() << "[HistoryDiag] stage=" << stage << " result=" << result
        << " sqlite_primary=" << primary << " sqlite_extended=" << extended
        << " reason=" << sqlite3_errstr(primary);
}
} // namespace HistoryDiagnostics
