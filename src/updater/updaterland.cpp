#include "updaterland.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QStringList>
#include <QProcess>
#include <QSaveFile>
#include <QProcessEnvironment>

namespace {

/* 内置 updater 本体清单。注意 bspatch 必须与 updater 同目录：
 * src/updater/updater.c 的 apply_bspatch() 用 GetModuleFileNameA(NULL,...) 取
 * updater 自身路径再拼 bspatch.exe，只落地 updater 会让增量更新当场失败。 */
/* 必需落地的文件：任一失败则该目录判为不可用（bspatch 缺了增量更新会当场失败，
   updater 本体缺了则连全量包都装不了，所以两者都必须齐）。
   注意：embed/updater 里的资源是自愈用的"缓存"，本体真在 appDir 也有；
   这里要求的是落地目录自己自足，不依赖 appDir。 */
const char *const kEmbeddedRequired[] = {
#ifdef Q_OS_WIN
    "updater.exe",
    "bspatch.exe",  // updater.c:apply_bspatch() 会在 updater.exe 自身目录找它
#else
    "updater.sh",
#endif
};

/* 可选落地：有就一起带走，没有也不算失败。Linux 的 updater.sh 自己会退到
   /usr/bin/bspatch、/usr/local/bin/bspatch 查找，所以缺它未必不可用；
   但若系统没装 bsdiff，增量包会直接报错而不退全量 —— 因此构建时若提供了
   bspatch，仍优先落地到 updater.sh 旁边（updater.sh 的第一优先查找位）。 */
const char *const kEmbeddedOptional[] = {
#ifndef Q_OS_WIN
    "bspatch",
#endif
    nullptr,  // 哨兵：Windows 上空数组非法
};

const char kVersionRes[] = ":/updater/updater.ver";
const char kVersionFile[] = "updater.ver";

QString appDirPath()
{
    return QCoreApplication::applicationDirPath();
}

/* 落地目录候选，按优先级。第一个可写（或已存在且可写）的胜出。 */
QStringList candidateDirs()
{
    QStringList dirs;
    // 1) 程序所在目录：三件套（铁律 #28）本来就在这里，用户预期一致
    const QString appDir = appDirPath();
    if (!appDir.isEmpty()) {
        dirs << appDir;
    }
#if defined(Q_OS_WIN)
    // 2) 装在 Program Files 时普通用户写不进去，退到用户可写目录
    const QString local = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (!local.isEmpty()) {
        dirs << local + QStringLiteral("/app");
    }
#else
    // 2) XDG 标准数据目录（~/.local/share/qtox/app），与 updater.sh 里
    //    "优先与 updater.sh 同目录(个人副本目录)" 的查找顺序对齐
    const QString data = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (!data.isEmpty()) {
        dirs << data + QStringLiteral("/app");
    }
#endif
    return dirs;
}

bool dirIsWritable(const QString &dir)
{
    if (dir.isEmpty()) {
        return false;
    }
    QDir d(dir);
    if (!d.exists() && !QDir().mkpath(dir)) {
        return false;
    }
    // 真正判可写：建一个探针文件再删掉。Program Files 下 QFileInfo::isWritable()
    // 在有 ACL 提权时可能误报 True，写探针才准。
    const QString probe = dir + QStringLiteral("/.qtox-write-probe");
    QFile f(probe);
    if (!f.open(QIODevice::WriteOnly)) {
        return false;
    }
    f.close();
    QFile::remove(probe);
    return true;
}

/* 从 Qt 资源写出一个文件。返回是否成功。 */
bool extractResource(const QString &resPath, const QString &dest)
{
    QFile src(QStringLiteral(":/updater/") + resPath);
    if (!src.open(QIODevice::ReadOnly)) {
        return false;
    }
    // 原子提交且核对完整写入长度；磁盘满时保留现有可用更新助手。
    const QByteArray bytes = src.readAll();
    QSaveFile out(dest);
    if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size() || !out.commit())
        return false;
#ifndef Q_OS_WIN
    // updater.sh 由 `bash updater.sh ...` 启动（aboutform.cpp），理论上不需执行位；
    // 但给上执行位可以让用户手动 / 直接跑，两种用法都成立。
    QFile::setPermissions(dest, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner
                                    | QFile::ReadGroup | QFile::ExeGroup
                                    | QFile::ReadOther | QFile::ExeOther);
#endif
    return true;
}

bool matchesEmbeddedResource(const QString& name, const QString& path)
{
    QFile embedded(QStringLiteral(":/updater/") + name);
    QFile installed(path);
    if (!embedded.open(QIODevice::ReadOnly) || !installed.open(QIODevice::ReadOnly)
        || embedded.size() != installed.size()) return false;
    return embedded.readAll() == installed.readAll();
}

QString readEmbeddedVersion()
{
    QFile f(QStringLiteral(":/updater/") + QLatin1String(kVersionFile));
    if (!f.open(QIODevice::ReadOnly)) {
        return QString();
    }
    return QString::fromUtf8(f.readAll()).trimmed();
}

QString readFileTrimmed(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return QString();
    }
    return QString::fromUtf8(f.readAll()).trimmed();
}

} // namespace

QString updaterLandDir()
{
    return landEmbeddedUpdater();
}

QString landEmbeddedUpdater()
{
    const QString embeddedVer = readEmbeddedVersion();
    if (embeddedVer.isEmpty()) {
        // 该构建没编进自愈资源（干净检出、未跑 build_win_tools.ps1 等）
        return QString();
    }

    for (const QString &dir : candidateDirs()) {
        if (!dirIsWritable(dir)) {
            continue;
        }
        const QString verPath = dir + QLatin1Char('/') + QLatin1String(kVersionFile);

        // 标记与内置内容均一致才复用，兼容同版本重新打包后的助手修复。
        if (readFileTrimmed(verPath) == embeddedVer) {
            bool allPresent = true;
            for (const char *name : kEmbeddedRequired) {
                if (!matchesEmbeddedResource(QLatin1String(name), dir + QLatin1Char('/') + QLatin1String(name))) {
                    allPresent = false;
                    break;
                }
            }
            for (const char* name : kEmbeddedOptional) {
                if (!name) break;
                if (QFile::exists(QStringLiteral(":/updater/") + QLatin1String(name))
                    && !matchesEmbeddedResource(QLatin1String(name), dir + '/' + QLatin1String(name)))
                    allPresent = false;
            }
            if (allPresent) return dir;
        }

        // 必需项缺任何一个就换下一个候选目录，不在这里硬写版本标记
        bool allOk = true;
        for (const char *name : kEmbeddedRequired) {
            if (!extractResource(QLatin1String(name), dir + QLatin1Char('/') + QLatin1String(name))) {
                allOk = false;
            }
        }
        if (!allOk) {
            continue;
        }
        // 可选项尽力而为：有资源就落地，没有资源就跳过（Linux 退系统路径）
        for (const char *name : kEmbeddedOptional) {
            if (name == nullptr) {
                break;
            }
            extractResource(QLatin1String(name), dir + QLatin1Char('/') + QLatin1String(name));
        }
        QSaveFile vf(verPath);
        const QByteArray versionBytes = embeddedVer.toUtf8();
        if (!vf.open(QIODevice::WriteOnly) || vf.write(versionBytes) != versionBytes.size() || !vf.commit())
            continue;
        return dir;
    }

    qWarning("UpdaterLand: no writable dir for embedded updater; self-heal skipped");
    return QString();
}

QString resolveUpdater(const QString &appDir, const QString &name)
{
    // 优先落地目录（新 updater），回退程序目录（铁律 #28 的三件套）
    const QString land = updaterLandDir();
    if (!land.isEmpty()) {
        const QString p = land + QLatin1Char('/') + name;
        if (QFile::exists(p)) {
            return p;
        }
    }
    if (!appDir.isEmpty()) {
        const QString p = QDir(appDir).absoluteFilePath(name);
        if (QFile::exists(p)) {
            return p;
        }
    }
    return QString();
}

QString landedUpdaterVersion()
{
    const QString land = updaterLandDir();
    if (land.isEmpty()) {
        return QString();
    }
    return readFileTrimmed(land + QLatin1Char('/') + QLatin1String(kVersionFile));
}

bool startUpdateHelper(const QString& program, const QStringList& arguments,
                       const QString& logDirectory, qint64* pid)
{
    QProcess process;
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("QTOX_UPDATE_PID"), QString::number(QCoreApplication::applicationPid()));
#ifdef Q_OS_LINUX
    const QString image = qEnvironmentVariable("APPIMAGE");
    environment.insert(QStringLiteral("QTOX_UPDATE_UI_PROGRAM"),
        image.isEmpty() ? QCoreApplication::applicationFilePath() : image);
    environment.insert(QStringLiteral("QTOX_UPDATE_UI_APPIMAGE"), image.isEmpty() ? "0" : "1");
#endif
    if (!logDirectory.isEmpty())
        environment.insert(QStringLiteral("QTOX_UPDATE_LOG_DIR"), QDir(logDirectory).absolutePath());
    else
        environment.remove(QStringLiteral("QTOX_UPDATE_LOG_DIR"));
    process.setProcessEnvironment(environment);
    process.setProgram(program);
    process.setArguments(arguments);
    return process.startDetached(pid);
}
