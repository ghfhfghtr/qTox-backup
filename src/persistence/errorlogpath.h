/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * @brief Single source of truth for the error log directory.
 *
 * All error/crash logging (the global Qt message handler in appmanager.cpp,
 * and the per-module crashLog() markers) must write to THIS one directory.
 * This guarantees that on every platform users can always find the logs in
 * exactly one place, instead of having them scattered across several folders.
 *
 *  Windows: %APPDATA%\tox\error_log\qtox-yyyy-MM-dd.log              (e.g. C:\Users\<user>\AppData\Roaming\tox\error_log\qtox-yyyy-MM-dd.log)
 *  Linux:   ~/.cache/qTox/error_log/qtox-yyyy-MM-dd.log
 *  macOS:   ~/Library/Caches/qTox/error_log/qtox-yyyy-MM-dd.log
 */

#pragma once

#include <QString>
#include <QtGlobal>
#include <QDateTime>
#include <QDebug>
#include <atomic>
#include <cstdarg>
#include <cstdio>

/**
 * @brief 是否记录调试级日志（默认关闭）。
 *
 * 正式运行只记信息、警告、错误、致命四级；开发排查时设置环境变量
 * QTOX_DIAG_LOG=1 再启动，即可启用受大小和频率限制的调试记录。
 * 用内联函数（而不是在某个 .cpp 里导出）是为了让各模块与单元测试都能直接用，
 * 不必额外建立链接依赖。
 */
inline bool qtoxDiagLogEnabled()
{
    static const bool enabled = qEnvironmentVariableIntValue("QTOX_DIAG_LOG") > 0;
    return enabled;
}

/**
 * @brief Returns the canonical error log directory (ends with a separator).
 * @param portable Whether qTox runs in portable mode. When false the system-wide
 *                 (non-portable) standard locations are used.
 */
QString qtoxErrorLogDirPath(bool portable);

/**
 * @brief Convenience overload for non-portable mode (used by early, static
 *        crashLog() markers before a Paths/Settings object is available).
 */
QString qtoxErrorLogDirPath();

// 日常日志唯一写入入口；使用本地日期，跨日自动切换并清理。
void qtoxConfigureDailyLog(const QString& directory);
void qtoxMaintainDailyLog();
// 收集旧更新助手临时目录中的近期日志，统一纳入关于页导出。
void qtoxCollectUpdaterLogs(const QString& directory);
bool qtoxWriteDailyLog(QtMsgType type, const QByteArray& line);
// 导出前落盘最近诊断，再对日志做稳定快照；默认输出到系统桌面。
// destinationDirectory 非空时使用指定目录，便于复用及隔离测试。
QString qtoxExportDiagnosticLogs(const QString& directory,
                                 const QString& destinationDirectory = QString(),
                                 QString* error = nullptr);
void qtoxRecordDiagnosticTrace(const char* tag, const char* text);
// 关键流程共用入口：元数据留现场，日常持久记录按类别/动作限频并统计合并数。
// details只传状态、计数、本地编号等元数据，禁止传正文、密码或邀请凭据。
void qtoxDiagnosticEvent(const QString& category, const QString& action, const QString& details,
                         int intervalMs = 0, bool failure = false);
QString qtoxDiagnosticToken(const QByteArray& identity);
#ifdef Q_OS_WIN
extern wchar_t qtoxCrashLogDirectory[32768];
#endif

// 高频操作标记统一受调试开关和主日志限额控制。
inline void qtoxDiagnosticTrace(const char* tag, const char* format, ...)
{
    char buffer[1024];
    va_list args;
    va_start(args, format);
    std::vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    qtoxRecordDiagnosticTrace(tag, buffer);
}

// 同类高发路径共用成对轨迹：正常仅留在内存，崩溃时随每日主日志导出。
class QtoxDiagnosticScope final
{
public:
    QtoxDiagnosticScope(const char* operation_, qint64 group_ = -1, const void* object_ = nullptr)
        : operation(operation_), group(group_), object(object_), serial(nextSerial.fetch_add(1))
    { stage("开始"); }
    ~QtoxDiagnosticScope() { stage("结束"); }
    QtoxDiagnosticScope(const QtoxDiagnosticScope&) = delete;
    QtoxDiagnosticScope& operator=(const QtoxDiagnosticScope&) = delete;
    void stage(const char* step) const
    {
        qtoxDiagnosticTrace("[GroupDiagnostic]", "操作=%s 序号=%u 群=%lld 对象=%p 步骤=%s",
                            operation, serial, static_cast<long long>(group), object, step);
    }
private:
    const char* operation;
    qint64 group;
    const void* object;
    unsigned serial;
    inline static std::atomic<unsigned> nextSerial{1};
};
