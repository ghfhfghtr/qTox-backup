/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QDebug>
#include <QString>

/**
 * @brief 结构化报错日志系统：单行、可 grep 的关键操作错误记录。
 *
 * 所有关键操作（转发、发送、资源加载等）统一从这里打点，输出形如：
 *   [ErrLog] op=forward_friend code=1 extra="target=G id=5" detail="tox_friend_send_message failed"
 * 便于在生产日志（error_log/qtox.log）中按 op=/code= 快速定位。
 */
namespace ErrorLog {

/**
 * @brief 记录关键操作错误/事件（统一走 Warning 级别，保证必然写入日志文件）
 * @param op     操作名，如 forward_friend / core_friend_send / avatar_load
 * @param detail 人类可读描述
 * @param code   错误码；-1 表示不输出
 * @param extra  结构化 key="value" 附加字段
 */
inline void record(const QString& op, const QString& detail, int code = -1, const QString& extra = {})
{
    QString extraClean = extra;
    extraClean.replace(QLatin1Char('\n'), QLatin1Char(' '));
    QString detailClean = detail;
    detailClean.replace(QLatin1Char('\n'), QLatin1Char(' '));
    QString line = QStringLiteral("[ErrLog] op=%1").arg(op);
    if (!extraClean.isEmpty()) {
        line += QStringLiteral(" extra=%1").arg(extraClean);
    }
    if (code >= 0) {
        line += QStringLiteral(" code=%1").arg(code);
    }
    line += QStringLiteral(" detail=%1").arg(detailClean);
    qWarning().noquote().nospace() << line;
}

/**
 * @brief 记录关键操作成功的调试事件（Debug 级别，默认模式下仍会写盘，便于对照）
 */
inline void recordOk(const QString& op, const QString& detail, const QString& extra = {})
{
    QString extraClean = extra;
    extraClean.replace(QLatin1Char('\n'), QLatin1Char(' '));
    QString detailClean = detail;
    detailClean.replace(QLatin1Char('\n'), QLatin1Char(' '));
    QString line = QStringLiteral("[ErrLog] op=%1").arg(op);
    if (!extraClean.isEmpty()) {
        line += QStringLiteral(" extra=%1").arg(extraClean);
    }
    line += QStringLiteral(" detail=%1").arg(detailClean);
    qDebug().noquote().nospace() << line;
}

} // namespace ErrorLog