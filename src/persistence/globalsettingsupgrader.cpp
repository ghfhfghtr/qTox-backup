/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2022 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "globalsettingsupgrader.h"

#include "src/persistence/paths.h"
#include "src/persistence/settings.h"

#include <QDebug>
#include <QFile>

namespace {
bool version0to1(Settings& settings)
{
    const auto& paths = settings.getPaths();

    QFile badFile{paths.getUserNodesFilePath()};
    if (badFile.exists()) {
        if (!badFile.rename(paths.getBackupUserNodesFilePath())) {
            qCritical() << "Failed to write to" << paths.getBackupUserNodesFilePath()
                        << "aborting bootstrap node upgrade.";
            return false;
        }
    }
    qWarning() << "Moved" << badFile.fileName() << "to" << paths.getBackupUserNodesFilePath()
               << "to mitigate a bug. Resetting bootstrap nodes to default.";
    return true;
}
} // namespace

bool GlobalSettingsUpgrader::doUpgrade(Settings& settings, int fromVer, int toVer)
{
    // 【自定义修复】旧版/损坏配置的版本号可能是负数或超大值。
    // 负数会让下面的循环用负数下标访问升级函数表（upgradeFns[-1]），
    // release 构建下 assert 被编译掉，会直接越界调用野指针而闪退。
    // 这里统一把非法版本号钳制到 0，按"最旧版本"处理。
    if (fromVer < 0) {
        qWarning() << "全局设置版本号非法（" << fromVer << "），按最旧版本处理";
        fromVer = 0;
    }

    if (fromVer == toVer) {
        return true;
    }

    if (fromVer > toVer) {
        // 【自定义修复】原逻辑此处返回 false，调用方会 std::terminate() 直接崩溃。
        // 现在改为：视为已是最新，跳过升级并继续启动，不再终止进程。
        qWarning().nospace() << "Settings version (" << fromVer
                             << ") is newer than we currently support (" << toVer
                             << "). Skipping upgrade and continuing with defaults.";
        return true;
    }

    using SettingsUpgradeFn = bool (*)(Settings&);
    std::vector<SettingsUpgradeFn> upgradeFns = {version0to1};

    // 【自定义修复】assert 在 release 下不生效，改为运行期安全钳制。
    if (fromVer >= static_cast<int>(upgradeFns.size())) {
        return true;
    }

    for (int i = fromVer; i < static_cast<int>(upgradeFns.size()); ++i) {
        const auto newSettingsVersion = i + 1;
        if (!upgradeFns[i](settings)) {
            qCritical() << "Failed to upgrade settings to version" << newSettingsVersion << "aborting";
            return false;
        }
        qDebug() << "Settings upgraded incrementally to schema version" << newSettingsVersion;
    }

    qInfo() << "Settings upgrade finished (settingsVersion" << fromVer << "->" << toVer << ")";
    return true;
}
