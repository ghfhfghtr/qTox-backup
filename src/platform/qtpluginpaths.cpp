/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "qtpluginpaths.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QStringList>

#include <algorithm>

#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
#include <dlfcn.h>
#endif

QString QtPluginPaths::bundledRootForLibrary(const QString& libraryPath)
{
    const QFileInfo library(libraryPath);
    if (!library.isFile()) return {};
    const QDir libraries(QFileInfo(library.canonicalFilePath()).absolutePath());
    if (libraries.dirName() != QStringLiteral("lib")) return {};
    const QString root = QFileInfo(libraries.filePath(QStringLiteral("../plugins"))).canonicalFilePath();
    if (root.isEmpty() || !QFileInfo(root).isDir()) return {};
    // 同时覆盖平台和图片插件根目录，不能把 platforms 子目录当成插件根目录。
    if (!QFileInfo(QDir(root).filePath(QStringLiteral("platforms/libqxcb.so"))).isFile()) return {};
    return root;
}

namespace {
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
QString& privateRoot()
{
    static QString root;
    return root;
}

QStringList& inputMethodRoots()
{
    static QStringList roots;
    return roots;
}
#endif

bool hasInputMethodPlugin(const QString& root, const QString& inputMethod)
{
    const QDir directory(QDir(root).filePath(QStringLiteral("platforminputcontexts")));
    if (!directory.exists()) return false;

    const QString needle = inputMethod.toLower();
    const QStringList plugins = directory.entryList(QDir::Files);
    return std::any_of(plugins.cbegin(), plugins.cend(), [&needle](const QString& plugin) {
        return plugin.toLower().contains(needle);
    });
}
}

QStringList QtPluginPaths::inputMethodFallbackRoots(const QString& bundledRoot,
                                                    const QStringList& candidateRoots,
                                                    const QString& inputMethod)
{
    if (inputMethod.isEmpty() || hasInputMethodPlugin(bundledRoot, inputMethod)) return {};

    QStringList roots;
    for (const QString& root : candidateRoots) {
        const QString canonicalRoot = QFileInfo(root).canonicalFilePath();
        if (!canonicalRoot.isEmpty() && canonicalRoot != bundledRoot
            && hasInputMethodPlugin(canonicalRoot, inputMethod) && !roots.contains(canonicalRoot)) {
            roots.append(canonicalRoot);
        }
    }
    return roots;
}

void QtPluginPaths::prepare()
{
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    const QStringList systemPluginRoots = QCoreApplication::libraryPaths();
    Dl_info module{};
    if (!::dladdr(reinterpret_cast<void*>(&qVersion), &module) || !module.dli_fname) return;
    const QString library = QString::fromLocal8Bit(module.dli_fname);
    const QString root = bundledRootForLibrary(library);
    // 使用系统 Qt 的开发构建不强行绑定某份安装包的插件。
    if (root.isEmpty()) return;
    privateRoot() = root;
    inputMethodRoots() = inputMethodFallbackRoots(root, systemPluginRoots,
                                                  qEnvironmentVariable("QT_IM_MODULE"));
    const QStringList pluginRoots = QStringList{root} + inputMethodRoots();
    qputenv("QT_PLUGIN_PATH", root.toLocal8Bit());
    qputenv("QT_QPA_PLATFORM_PLUGIN_PATH", QDir(root).filePath(QStringLiteral("platforms")).toLocal8Bit());
    // 必须先于 QApplication 创建，平台/输入法/主题插件在构造阶段就会被扫描。
    QCoreApplication::setLibraryPaths(pluginRoots);
    qInfo() << "[QtPlugins] 启动隔离 Qt版本=" << qVersion() << "QtCore=" << library
            << "插件根目录=" << pluginRoots;
#endif
}

void QtPluginPaths::enforce()
{
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    if (privateRoot().isEmpty()) return;
    // Qt 初始化可能补入程序目录，完成构造后再次限定；图片、TLS、输入法均用同一入口。
    QCoreApplication::setLibraryPaths(QStringList{privateRoot()} + inputMethodRoots());
    qInfo() << "[QtPlugins] 生效插件目录=" << QCoreApplication::libraryPaths();
#endif
}
