/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QString>

namespace UpdateCache {
QString directory();
// 只清理专用缓存目录内、不高于正在运行版本的本程序更新文件。
void cleanupInstalled(const QString& directory, const QString& installedVersion, const QString& installedBuild = {});
void cleanupTemporaryHelpers();
}
