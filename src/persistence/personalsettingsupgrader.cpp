/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2022 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "personalsettingsupgrader.h"

#include "settingsserializer.h"

#include "src/core/toxpk.h"

#include <QDebug>

namespace {
bool version0to1(SettingsSerializer& ps)
{
    ps.beginGroup("Friends");
    {
        const int size = ps.beginReadArray("Friend");
        for (int i = 0; i < size; i++) {
            ps.setArrayIndex(i);
            const auto oldFriendAddr = ps.value("addr").toString();
            auto newFriendAddr = oldFriendAddr.left(ToxPk::numHexChars);
            ps.setValue("addr", newFriendAddr);
        }
        ps.endArray();
    }
    ps.endGroup();

    return true;
}
} // namespace

bool PersonalSettingsUpgrader::doUpgrade(SettingsSerializer& settingsSerializer, int fromVer, int toVer)
{
    // 【自定义修复】导入旧版配置文件时，版本号可能为负数或超大值。
    // 负数会让循环用负数下标访问升级函数表（upgradeFns[-1]），
    // release 构建下 assert 被编译掉，会越界调用野指针直接闪退。
    // 这里统一把非法版本号钳制到 0，按最旧版本处理。
    if (fromVer < 0) {
        qWarning() << "个人设置版本号非法（" << fromVer << "），按最旧版本处理";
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

    using SettingsUpgradeFn = bool (*)(SettingsSerializer&);
    std::vector<SettingsUpgradeFn> upgradeFns = {version0to1};

    // 【自定义修复】assert 在 release 下不生效，改为运行期安全钳制。
    if (fromVer >= static_cast<int>(upgradeFns.size())) {
        return true;
    }

    for (int i = fromVer; i < static_cast<int>(upgradeFns.size()); ++i) {
        const auto newSettingsVersion = i + 1;
        if (!upgradeFns[i](settingsSerializer)) {
            qCritical() << "Failed to upgrade settings to version" << newSettingsVersion
                        << "- aborting";
            return false;
        }
        qDebug() << "Settings upgraded incrementally to schema version" << newSettingsVersion;
    }

    qInfo() << "Settings upgrade finished (settingsVersion" << fromVer << "->" << toVer << ")";
    return true;
}
