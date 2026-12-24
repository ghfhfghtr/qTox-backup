/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <QList>
#include <QString>
namespace NavRailActions {
inline const QString AddFriend = QStringLiteral("addFriend");
inline const QString Conference = QStringLiteral("conference");
inline const QString Transfer = QStringLiteral("transfer");
inline const QString Cabinet = QStringLiteral("cabinet");
inline const QString Settings = QStringLiteral("settings");
struct Definition { QString id; QString tooltip; QString accessibleName; bool pinnedBottom; };
QList<Definition> standardActions();
}
