/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QString>
#include <QStringList>

namespace QtPluginPaths {
// 根据实际加载的 QtCore 定位配套插件，不能按系统默认路径或工作目录猜测。
QString bundledRootForLibrary(const QString& libraryPath);
QStringList inputMethodFallbackRoots(const QString& bundledRoot, const QStringList& candidateRoots,
                                     const QString& inputMethod);
void prepare();
void enforce();
}
