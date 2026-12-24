/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "folderopener.h"

#include <QApplication>
#include <QDebug>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QMessageBox>
#include <QProcess>
#include <QUrl>

#ifdef Q_OS_LINUX
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QTimer>
#include <QVector>
#include <memory>

namespace {
QProcessEnvironment fileManagerEnvironment()
{
    auto environment = QProcessEnvironment::systemEnvironment();
    // Debian 包和 AppImage 的私有库只供客户端使用，不能传给系统文件管理器。
    // 仅调整子进程环境，保留 DISPLAY、Wayland、会话总线和用户目录设置。
    for (const auto* key : {"LD_LIBRARY_PATH", "LD_PRELOAD", "QT_PLUGIN_PATH",
                            "QT_QPA_PLATFORM_PLUGIN_PATH", "QT_QPA_PLATFORM",
                            "QML2_IMPORT_PATH", "QML_IMPORT_PATH", "QT_CONF_PATH"}) {
        const QString name = QString::fromLatin1(key);
        const QString original = name + QStringLiteral("_ORIG");
        if (environment.contains(original))
            environment.insert(name, environment.value(original));
        else
            environment.remove(name);
    }
    // 启动系统 helper 时不用随包的可执行文件或桌面关联数据库。
    environment.insert(QStringLiteral("PATH"), QStringLiteral("/usr/local/bin:/usr/bin:/bin"));
    environment.insert(QStringLiteral("XDG_DATA_DIRS"),
                       QStringLiteral("/usr/local/share:/usr/share"));
    return environment;
}

struct FolderBackend {
    QString program;
    QStringList arguments;
    bool persistent;
};

// 全应用共用一个异步请求：前一种方式失败后才继续，界面线程不等待进程退出。
class FolderOpenRequest final : public QObject
{
public:
    explicit FolderOpenRequest(const QString& directory)
        : QObject(qApp)
        , folder(directory)
        , environment(fileManagerEnvironment())
    {
        const auto url = QUrl::fromLocalFile(folder).toString(QUrl::FullyEncoded);
        add(QStringLiteral("xdg-open"), {url});
        add(QStringLiteral("gio"), {QStringLiteral("open"), url});
        add(QStringLiteral("kde-open5"), {url});
        add(QStringLiteral("kde-open"), {url});
        add(QStringLiteral("exo-open"), {QStringLiteral("--launch"), QStringLiteral("FileManager"), folder});
        for (const auto* name : {"nautilus", "dolphin", "thunar", "nemo", "caja",
                                "pcmanfm", "pcmanfm-qt"})
            add(QString::fromLatin1(name), {folder}, true);
    }

    bool start()
    {
        if (backends.isEmpty()) {
            reportFailure();
            return false;
        }
        tryNext();
        return true;
    }

private:
    void add(const QString& name, const QStringList& args, bool persistent = false)
    {
        const auto executable = QStandardPaths::findExecutable(
            name, {QStringLiteral("/usr/local/bin"), QStringLiteral("/usr/bin"), QStringLiteral("/bin")});
        if (!executable.isEmpty())
            backends.append({executable, args, persistent});
    }

    void tryNext()
    {
        if (nextBackend == backends.size()) {
            reportFailure();
            return;
        }
        const auto backend = backends.at(nextBackend++);
        auto* process = new QProcess(this);
        process->setProcessEnvironment(environment);
        process->setProgram(backend.program);
        process->setArguments(backend.arguments);
        process->setWorkingDirectory(folder);
        process->setStandardOutputFile(QProcess::nullDevice());
        process->setStandardInputFile(QProcess::nullDevice());
        auto* timer = new QTimer(process);
        timer->setSingleShot(true);
        // 标准 helper 应及时返回；文件管理器则可能一直运行。
        timer->setInterval(backend.persistent ? 1500 : 8000);
        auto diagnostic = std::make_shared<QByteArray>();
        connect(process, &QProcess::readyReadStandardError, process, [process, diagnostic] {
            *diagnostic = (*diagnostic + process->readAllStandardError()).right(2048);
        });
        connect(process, &QProcess::errorOccurred, this,
                [this, process, timer](QProcess::ProcessError error) {
            if (error != QProcess::FailedToStart)
                return; // 崩溃由 finished 统一处理，避免重复尝试。
            timer->stop();
            qWarning() << "打开目录：无法启动" << process->program() << process->errorString();
            process->disconnect(this);
            process->deleteLater();
            tryNext();
        });
        connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
                [this, process, timer, diagnostic](int code, QProcess::ExitStatus status) {
            timer->stop();
            const bool success = status == QProcess::NormalExit && code == 0;
            if (!success)
                qWarning().noquote() << "打开目录：后端失败" << process->program()
                                    << code << QString::fromLocal8Bit(*diagnostic).simplified();
            process->disconnect(this);
            process->deleteLater();
            if (success)
                deleteLater();
            else
                tryNext();
        });
        connect(process, &QProcess::started, timer, qOverload<>(&QTimer::start));
        connect(timer, &QTimer::timeout, this, [this, process, backend] {
            if (backend.persistent) {
                // 常驻管理器已正常启动。保留进程对象直至退出，不能析构时杀掉它。
                process->disconnect(this);
                process->setParent(nullptr);
                connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
                        process, &QObject::deleteLater);
                deleteLater();
            } else {
                qWarning() << "打开目录：后端超时，尝试其他方式" << process->program();
                process->kill(); // finished 收到退出通知后再尝试下一个。
            }
        });
        process->start();
    }

    void reportFailure()
    {
        qWarning() << "打开目录失败：没有可用的系统文件管理器" << folder;
        auto* message = new QMessageBox(QMessageBox::Warning, tr("无法打开文件夹"),
            tr("系统文件管理器未能打开文件夹：\n%1\n请确认已安装文件管理器及 xdg-utils，并在桌面会话中运行软件。")
                .arg(QDir::toNativeSeparators(folder)), QMessageBox::Ok);
        message->setAttribute(Qt::WA_DeleteOnClose);
        message->open();
        deleteLater();
    }

    QString folder;
    QProcessEnvironment environment;
    QVector<FolderBackend> backends;
    qsizetype nextBackend = 0;
};
} // namespace
#endif

namespace Platform {
bool openFolder(const QString& dirPath)
{
    const QFileInfo info(dirPath);
    if (dirPath.isEmpty() || !info.exists() || !info.isDir()) {
        qWarning() << "打开目录失败，路径无效或不是目录" << dirPath;
        auto* message = new QMessageBox(QMessageBox::Warning, QObject::tr("无法打开文件夹"),
            QObject::tr("保存文件的文件夹不存在或已被移动：\n%1").arg(dirPath), QMessageBox::Ok);
        message->setAttribute(Qt::WA_DeleteOnClose);
        message->open();
        return false;
    }
#ifdef Q_OS_LINUX
    return (new FolderOpenRequest(info.absoluteFilePath()))->start();
#else
    const bool success = QDesktopServices::openUrl(QUrl::fromLocalFile(info.absoluteFilePath()));
    if (!success)
        qWarning() << "打开目录失败" << info.absoluteFilePath();
    return success;
#endif
}

bool revealFile(const QString& filePath)
{
    const QFileInfo info(filePath);
    if (filePath.isEmpty()) {
        return false;
    }
#ifdef Q_OS_WIN
    if (info.exists()) {
        return QProcess::startDetached(
            QStringLiteral("explorer.exe"),
            {QStringLiteral("/select,") + QDir::toNativeSeparators(info.absoluteFilePath())});
    }
#endif
    return openFolder(info.absolutePath());
}
} // namespace Platform
