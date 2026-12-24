/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "navrailactions.h"
#include <QCoreApplication>
QList<NavRailActions::Definition> NavRailActions::standardActions()
{
    const auto text = [](const char* value) { return QCoreApplication::translate("NavRailActions", value); };
    return {{AddFriend, text(QT_TRANSLATE_NOOP("NavRailActions", "添加好友")), text(QT_TRANSLATE_NOOP("NavRailActions", "添加好友")), false},
            {Conference, text(QT_TRANSLATE_NOOP("NavRailActions", "创建群组")), text(QT_TRANSLATE_NOOP("NavRailActions", "创建群组")), false},
            {Cabinet, text(QT_TRANSLATE_NOOP("NavRailActions", "共享文件柜")), text(QT_TRANSLATE_NOOP("NavRailActions", "打开点对点共享文件柜")), false},
            {Transfer, text(QT_TRANSLATE_NOOP("NavRailActions", "传输的文件")), text(QT_TRANSLATE_NOOP("NavRailActions", "打开文件传输历史")), false},
            {Settings, text(QT_TRANSLATE_NOOP("NavRailActions", "设置")), text(QT_TRANSLATE_NOOP("NavRailActions", "打开设置")), true}};
}
