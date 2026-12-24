/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QString>

namespace Platform {
// Run项直接启动GUI程序；路径及档案参数独立引用，不经过命令解释器。
inline QString windowsAutorunCommand(QString executable, const QString& profile)
{
    executable.replace('/', '\\');
    return QStringLiteral("\"%1\" -p \"%2\"").arg(executable, profile);
}
}
