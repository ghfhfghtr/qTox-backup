/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * @brief Single source of truth for the error log directory.
 */

#include "errorlogpath.h"
#include "util/ziparchive.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QTemporaryDir>
#include <QUuid>
#include <QStandardPaths>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QLockFile>
#include <QMutex>
#include <QMutexLocker>
#include <QHash>
#include <QThread>
#include <QCryptographicHash>
#include <QRegularExpression>
#include <chrono>
#include "src/platform/crashdiagnostics.h"

#ifdef Q_OS_WIN
wchar_t qtoxCrashLogDirectory[32768] = {};
#endif

void qtoxRecordDiagnosticTrace(const char* tag, const char* text)
{
    const QByteArray entry = QByteArray(tag) + " " + text;
    CrashDiag::log(entry.constData(), __FILE__, __LINE__);
    if (qtoxDiagLogEnabled())
        qDebug().noquote() << tag << text;
}

QString qtoxDiagnosticToken(const QByteArray& identity)
{
    return identity.isEmpty() ? QStringLiteral("空")
        : QString::fromLatin1(QCryptographicHash::hash(identity, QCryptographicHash::Sha256).toHex().left(12));
}

void qtoxDiagnosticEvent(const QString& category, const QString& action, const QString& details,
                         int intervalMs, bool failure)
{
    static std::atomic<quint64> sequence{0};
    static QMutex mutex;
    struct Rate { qint64 time; quint64 skipped; };
    static QHash<QString, Rate> rates;
    const auto serial = ++sequence;
    QString clean = details.left(768);
    clean.replace('\n', ' ').replace('\r', ' ');
    const QString metadata = QStringLiteral("[FlowDiag] 进程=%1 序号=%2 线程=%3 类别=%4 动作=%5 %6")
        .arg(QCoreApplication::applicationPid()).arg(serial)
        .arg(reinterpret_cast<quintptr>(QThread::currentThreadId()), 0, 16)
        .arg(category.left(48), action.left(64), clean);
    const auto trace = metadata.toUtf8();
    CrashDiag::log(trace.constData(), __FILE__, __LINE__);
    quint64 skipped = 0;
    if (!failure && intervalMs > 0) {
        const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        QMutexLocker guard(&mutex);
        const QString key = category + QLatin1Char('/') + action;
        auto found = rates.find(key);
        if (found != rates.end()) {
            if (now - found->time < intervalMs) { ++found->skipped; return; }
            skipped = found->skipped;
        } else if (rates.size() >= 128) {
            rates.erase(rates.begin());
        }
        rates.insert(key, {now, 0});
    }
    const QString line = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss.zzz "))
        + (failure ? QStringLiteral("W ") : QStringLiteral("I ")) + metadata
        + QStringLiteral(" 合并=%1\n").arg(skipped);
    qtoxWriteDailyLog(failure ? QtWarningMsg : QtInfoMsg, line.toUtf8());
}

namespace {

// Mirror of Paths::getAppCacheDirPath() base logic. Keeping the actual path
// construction here means every log writer shares exactly one location and can
// never drift apart.
QString appCacheBase(bool portable)
{
    if (portable)
        return qApp->applicationDirPath() + QDir::separator();

    // workaround for https://bugreports.qt-project.org/browse/QTBUG-38845
#ifdef Q_OS_WIN
    return QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::HomeLocation)
                           + QDir::separator() + QStringLiteral("AppData") + QDir::separator()
                           + QStringLiteral("Roaming") + QDir::separator() + QStringLiteral("tox"))
           + QDir::separator();
#elif defined(Q_OS_MACOS)
    return QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::HomeLocation)
                           + QDir::separator() + QStringLiteral("Library") + QDir::separator()
                           + QStringLiteral("Caches") + QDir::separator() + QStringLiteral("qTox"))
           + QDir::separator();
#else
    return QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::CacheLocation))
           + QDir::separator();
#endif
}

} // namespace

QString qtoxErrorLogDirPath(bool portable)
{
    return QDir::cleanPath(appCacheBase(portable)) + QDir::separator() + QStringLiteral("error_log")
           + QDir::separator();
}

QString qtoxErrorLogDirPath()
{
    return qtoxErrorLogDirPath(false);
}

namespace {
struct DailyLogState {
    QMutex mutex;
    QString directory;
    QByteArray crashOutputPath;
    QByteArray early;
    QDate cleanedDate;
    qint64 minute = -1;
    int ordinaryCount = 0;
    quint64 suppressed = 0;
    QByteArray suppressedSample;
    QHash<QByteArray, int> seen;
};
DailyLogState& dailyLog()
{
    // 消息处理器可能晚于应用对象析构，状态保持到进程结束。
    static auto* state = new DailyLogState;
    return *state;
}
constexpr qint64 dailyLimit = 8 * 1024 * 1024;

bool appendDaily(DailyLogState& state, const QByteArray& bytes)
{
    QDir dir(state.directory);
    if (!dir.mkpath(QStringLiteral(".")))
        return false;
    QLockFile lock(dir.filePath(QStringLiteral(".daily-log.lock")));
    if (!lock.tryLock(20))
        return false;
    const auto today = QDate::currentDate();
    if (state.cleanedDate != today) {
        qtoxCollectUpdaterLogs(state.directory);
        for (const auto& info : dir.entryInfoList({QStringLiteral("qtox-????-??-??.log"),
                                                  QStringLiteral("qtox-updater-????-??-??.log")}, QDir::Files)) {
            const auto date = QDate::fromString(info.fileName().mid(info.fileName().startsWith(QStringLiteral("qtox-updater-")) ? 13 : 5, 10), QStringLiteral("yyyy-MM-dd"));
            if (date.isValid() && date < today.addDays(-2))
                QFile::remove(info.absoluteFilePath());
        }
        // 旧版文件只按明确名称清理，不触及用户其他文件。
        for (const auto& name : {"qtox.log", "qtox.log.1", "groupinfo_mark.log", "crash_stack.txt"}) {
            const QFileInfo info(dir.filePath(QString::fromLatin1(name)));
            if (info.exists() && info.lastModified().date() < today.addDays(-2))
                QFile::remove(info.absoluteFilePath());
        }
        state.cleanedDate = today;
    }
    const auto path = dir.filePath(QStringLiteral("qtox-%1.log").arg(today.toString(QStringLiteral("yyyy-MM-dd"))));
#ifndef Q_OS_WIN
    const QByteArray nativePath = QFile::encodeName(path);
    if (state.crashOutputPath != nativePath) {
        CrashDiag::global().setOutputPath(nativePath.constData());
        state.crashOutputPath = nativePath;
    }
#endif
    QFile file(path);
    if (file.size() + bytes.size() > dailyLimit) {
        // 保留启动信息和最近现场，原子替换，避免覆盖失败丢失原文件。
        if (!file.open(QIODevice::ReadOnly))
            return false;
        QByteArray retained = file.read(16 * 1024);
        retained += "\n--- 日志达到每日上限，保留启动信息与最近现场 ---\n";
        file.seek(qMax<qint64>(16 * 1024, file.size() - 4 * 1024 * 1024));
        file.readLine();
        retained += file.read(4 * 1024 * 1024);
        file.close();
        QSaveFile replacement(path);
        if (!replacement.open(QIODevice::WriteOnly)
            || replacement.write(retained) != retained.size() || !replacement.commit())
            return false;
    }
    if (!file.open(QIODevice::WriteOnly | QIODevice::Append))
        return false;
    return file.write(bytes) == bytes.size() && file.flush();
}
}

void qtoxCollectUpdaterLogs(const QString& directory)
{
#ifdef Q_OS_WIN
    const QString temporary = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
    if (directory.isEmpty() || temporary.isEmpty()) return;
    const QDir source(QDir(temporary).filePath(QStringLiteral("qtox-update-logs")));
    const QFileInfo installerFailure(QDir(temporary).filePath(QStringLiteral("qtox-install-failed.txt")));
    QDir target(QDir(directory).filePath(QStringLiteral("updater-fallback")));
    if (!source.exists() && !installerFailure.exists() && !target.exists()) return;
    if (!target.mkpath(QStringLiteral("."))) return;
    const QDate oldest = QDate::currentDate().addDays(-2);
    static const QRegularExpression dated(QStringLiteral("([0-9]{4}-[0-9]{2}-[0-9]{2})"));
    for (const auto& old : target.entryInfoList({QStringLiteral("qtox-updater-????-??-??.log"),
                                                QStringLiteral("qtox-install-failed-????-??-??.txt")},
                                               QDir::Files | QDir::NoSymLinks)) {
        const auto match = dated.match(old.fileName());
        const QDate date = QDate::fromString(match.captured(1), QStringLiteral("yyyy-MM-dd"));
        if (date.isValid() && date < oldest) QFile::remove(old.absoluteFilePath());
    }
    const auto collect = [&target](const QFileInfo& info, const QString& name) {
        if (!info.isFile() || info.isSymLink()) return;
        QFile input(info.absoluteFilePath());
        if (!input.open(QIODevice::ReadOnly)) return;
        const QByteArray bytes = input.read(1024 * 1024);
        QFile existing(target.filePath(name));
        if (existing.open(QIODevice::ReadOnly) && existing.read(1024 * 1024) == bytes) return;
        existing.close();
        QSaveFile output(target.filePath(name));
        if (output.open(QIODevice::WriteOnly) && output.write(bytes) == bytes.size()) output.commit();
    };
    for (const auto& info : source.entryInfoList({QStringLiteral("qtox-updater-????-??-??.log")},
                                                QDir::Files | QDir::NoSymLinks)) {
        const QDate date = QDate::fromString(info.fileName().mid(13, 10), QStringLiteral("yyyy-MM-dd"));
        if (date.isValid() && date >= oldest) collect(info, info.fileName());
    }
    if (installerFailure.exists() && installerFailure.lastModified().date() >= oldest) {
        collect(installerFailure, QStringLiteral("qtox-install-failed-%1.txt")
            .arg(installerFailure.lastModified().date().toString(QStringLiteral("yyyy-MM-dd"))));
    }
#else
    Q_UNUSED(directory)
#endif
}

void qtoxConfigureDailyLog(const QString& directory)
{
    qtoxCollectUpdaterLogs(directory);
    auto& state = dailyLog();
    QMutexLocker locker(&state.mutex);
    state.directory = directory;
#ifdef Q_OS_WIN
    directory.left(32760).toWCharArray(qtoxCrashLogDirectory);
    qtoxCrashLogDirectory[qMin(directory.size(), qsizetype(32760))] = L'\0';
#endif
    state.cleanedDate = {};
    if (appendDaily(state, state.early))
        state.early.clear();
    // 升级时仅迁移旧文件末尾现场，避免把几百兆旧内容重新写入。
    QDir dir(directory);
    for (const auto& name : {"qtox.log", "qtox.log.1", "groupinfo_mark.log", "crash_stack.txt"}) {
        QFile legacy(dir.filePath(QString::fromLatin1(name)));
        if (!legacy.exists() || !legacy.open(QIODevice::ReadOnly))
            continue;
        legacy.seek(qMax<qint64>(0, legacy.size() - 16 * 1024));
        const QByteArray tail = QByteArray("\n--- 旧版日志末尾：") + name + " ---\n" + legacy.read(16 * 1024);
        legacy.close();
        if (appendDaily(state, tail))
            legacy.remove();
    }
}

bool qtoxWriteDailyLog(QtMsgType type, const QByteArray& line)
{
    if (type == QtWarningMsg || type == QtCriticalMsg || type == QtFatalMsg)
        CrashDiag::log(line.constData(), __FILE__, __LINE__);
    auto& state = dailyLog();
    QMutexLocker locker(&state.mutex);
    const auto minute = QDateTime::currentSecsSinceEpoch() / 60;
    QByteArray output;
    if (state.minute != minute) {
        if (state.suppressed)
            output = QStringLiteral("日志汇总：上一时段合并重复或高频记录 %1 条，末条样例：").arg(state.suppressed).toUtf8()
                + state.suppressedSample + '\n';
        state.minute = minute;
        state.ordinaryCount = 0;
        state.suppressed = 0;
        state.suppressedSample.clear();
        state.seen.clear();
    }
    // 错误与致命记录不受普通日志速率限制；重复错误保留首次并计数。
    const bool fatal = type == QtFatalMsg;
    const QByteArray key = line.mid(line.indexOf(' ') + 1);
    const bool duplicate = state.seen.contains(key);
    // 窗口诊断已在来源按窗口限量，不能再被普通日志的每分钟额度淹没。
    const bool geometryDiagnostic = type == QtInfoMsg && line.contains("[WindowGeometryDiag]");
    const bool limited = !geometryDiagnostic && type != QtCriticalMsg && !fatal && state.ordinaryCount >= 120;
    bool accepted = !line.isEmpty() && (fatal || (!duplicate && !limited));
    if (accepted) {
        if (state.seen.size() < 256)
            state.seen.insert(key, 1);
        if (!geometryDiagnostic && type != QtCriticalMsg && !fatal)
            ++state.ordinaryCount;
        output += line;
    } else if (!line.isEmpty()) {
        ++state.suppressed;
        state.suppressedSample = line.left(768).trimmed();
    }
    if (state.directory.isEmpty()) {
        state.early += output;
        if (state.early.size() > 64 * 1024)
            state.early = state.early.right(64 * 1024);
    } else if (!output.isEmpty()) {
        if (!appendDaily(state, output))
            return false;
    }
    return accepted;
}

void qtoxMaintainDailyLog()
{
    qtoxWriteDailyLog(QtDebugMsg, {});
    auto& state = dailyLog();
    QMutexLocker locker(&state.mutex);
    if (!state.directory.isEmpty())
        appendDaily(state, {});
}

QString qtoxExportDiagnosticLogs(const QString& directory, const QString& destinationDirectory,
                                 QString* error)
{
    if (error) error->clear();
    const auto fail = [error](const QString& message) {
        if (error) *error = message;
        return QString();
    };
    if (directory.isEmpty()) return fail(QStringLiteral("日志目录未配置，无法导出。"));
    QString desktop = destinationDirectory;
    if (desktop.isEmpty()) {
        desktop = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
        const QString home = QDir::homePath();
        const QString fallback = QDir(home).filePath(QStringLiteral("Desktop"));
        // Qt 通常直接解析 user-dirs.dirs，中文或自定义桌面均遵循系统配置。
        if (desktop.isEmpty() || (desktop == fallback && !QDir(desktop).exists())) {
            QString configured = qEnvironmentVariable("XDG_DESKTOP_DIR");
            if (configured.startsWith('"') && configured.endsWith('"'))
                configured = configured.mid(1, configured.size() - 2);
            configured.replace(QStringLiteral("${HOME}"), home);
            configured.replace(QStringLiteral("$HOME"), home);
            if (!configured.isEmpty() && QDir::isAbsolutePath(configured)) desktop = configured;
            else if (QDir(QDir(home).filePath(QStringLiteral("桌面"))).exists())
                desktop = QDir(home).filePath(QStringLiteral("桌面"));
            else if (desktop.isEmpty()) desktop = fallback;
        }
    }
    if (desktop.isEmpty() || !QDir::isAbsolutePath(desktop) || !QDir().mkpath(desktop))
        return fail(QStringLiteral("无法创建或访问桌面目录：\n%1").arg(desktop));

    qtoxCollectUpdaterLogs(directory);
    QByteArray trace = QDateTime::currentDateTime().toString(
        QStringLiteral("\n--- 用户导出诊断现场 yyyy-MM-dd HH:mm:ss.zzz ---\n")).toUtf8();
    CrashDiag::global().dump([&trace](const char* bytes, size_t size) {
        trace.append(bytes, static_cast<qsizetype>(size));
    });
    {
        auto& state = dailyLog();
        QMutexLocker locker(&state.mutex);
        if (QDir(directory).absolutePath() != QDir(state.directory).absolutePath()
            || state.directory.isEmpty())
            return fail(QStringLiteral("当前运行日志目录与导出目录不一致，请重新打开软件后重试。"));
        if (!appendDaily(state, trace))
            return fail(QStringLiteral("无法保存最新诊断现场，请检查日志目录权限和磁盘空间。"));
    }

    // 原日志可能由核心线程继续追加、轮转；快照仅复制打开时的长度，不追读新增内容。
    QTemporaryDir temporary(QDir(QDir::tempPath()).filePath(QStringLiteral("qtox-log-export-XXXXXX")));
    if (!temporary.isValid()) return fail(QStringLiteral("无法创建日志快照，请检查临时目录和磁盘空间。"));
    const QString snapshot = QDir(temporary.path()).filePath(QStringLiteral("error_log"));
    if (!QDir().mkpath(snapshot)) return fail(QStringLiteral("无法创建日志快照目录。"));
    const QDir source(directory);
    QDirIterator it(source.absolutePath(), QDir::Files | QDir::NoSymLinks,
                    QDirIterator::Subdirectories);
    int count = 0;
    while (it.hasNext()) {
        it.next();
        const auto info = it.fileInfo();
        if (info.isSymLink() || !info.isFile()) continue;
        const QString relative = source.relativeFilePath(info.absoluteFilePath());
        const QString target = QDir(snapshot).filePath(relative);
        if (!QDir().mkpath(QFileInfo(target).absolutePath()))
            return fail(QStringLiteral("无法建立日志快照子目录：%1").arg(relative));
        QFile input(info.absoluteFilePath());
        if (!input.open(QIODevice::ReadOnly)) {
            if (!QFileInfo::exists(info.absoluteFilePath())) continue; // 已过期日志可能刚被清理。
            return fail(QStringLiteral("无法读取日志文件：%1\n%2").arg(relative, input.errorString()));
        }
        QFile output(target);
        if (!output.open(QIODevice::WriteOnly))
            return fail(QStringLiteral("无法写入日志快照：%1\n%2").arg(relative, output.errorString()));
        qint64 remaining = input.size();
        while (remaining > 0) {
            const QByteArray bytes = input.read(qMin<qint64>(remaining, 64 * 1024));
            if (bytes.isEmpty()) {
                if (input.error() != QFileDevice::NoError)
                    return fail(QStringLiteral("读取日志失败：%1\n%2").arg(relative, input.errorString()));
                break; // 文件若被原地缩短，仍以实际读到的稳定内容建立快照。
            }
            if (output.write(bytes) != bytes.size())
                return fail(QStringLiteral("写入日志快照失败，请检查磁盘空间。"));
            remaining -= bytes.size();
        }
        if (!output.flush()) return fail(QStringLiteral("保存日志快照失败，请检查磁盘空间。"));
        output.close();
        ++count;
    }
    if (count == 0) return fail(QStringLiteral("未找到可以导出的诊断日志。"));
    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss_zzz"));
    const QString name = QStringLiteral("qtox_log_%1_%2.zip")
        .arg(stamp, QUuid::createUuid().toString(QUuid::Id128).left(8));
    const QString archive = QDir(desktop).filePath(name);
    if (!qtox::createFolderZip(snapshot, archive))
        return fail(QStringLiteral("日志打包失败，请检查桌面目录写入权限和剩余空间。"));
    return archive;
}
