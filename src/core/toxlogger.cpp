/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include <atomic>
#include "toxlogger.h"

#include <QDebug>
#include <QLoggingCategory>

#include <tox/tox.h>

namespace ToxLogger {
namespace {

Q_LOGGING_CATEGORY(toxcore, "tox.core")
std::atomic<int> minimumLevel{1};

} // namespace

/**
 * @brief Log message handler for toxcore log messages
 * @note See tox.h for the parameter definitions
 */
void onLogMessage(Tox* tox, Tox_Log_Level level, const char* file, uint32_t line, const char* func,
                  const char* message, void* user_data)
{
    if (static_cast<int>(level) < minimumLevel.load(std::memory_order_relaxed)) return;
    std::ignore = tox;
    std::ignore = user_data;

    // 【自定义】压制 c-toxcore 群聊握手刷屏：每 2~3 秒连发数条，纯噪音，持续写盘拖慢 UI 线程
    if (QString::fromUtf8(file).contains(QStringLiteral("group_chats.c"))
        && QString::fromUtf8(message).startsWith(QStringLiteral("[HS]"))) {
        return;
    }

    switch (level) {
    case TOX_LOG_LEVEL_TRACE:
        // trace level generates too much noise to enable by default
        QMessageLogger(file, line, func).debug(toxcore) << message;
        return;
    case TOX_LOG_LEVEL_DEBUG:
        QMessageLogger(file, line, func).debug(toxcore) << message;
        break;
    case TOX_LOG_LEVEL_INFO:
        QMessageLogger(file, line, func).info(toxcore) << message;
        break;
    case TOX_LOG_LEVEL_WARNING:
        QMessageLogger(file, line, func).warning(toxcore) << message;
        break;
    case TOX_LOG_LEVEL_ERROR:
        QMessageLogger(file, line, func).critical(toxcore) << message;
        break;
    }
}

void setMinLevel(int level)
{
    minimumLevel.store(qBound(0, level, 4), std::memory_order_relaxed);
}

} // namespace ToxLogger
