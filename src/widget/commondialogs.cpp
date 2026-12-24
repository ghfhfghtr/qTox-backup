/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "commondialogs.h"

CommonDialogs::~CommonDialogs() = default;

CommonDialogs::Dialog CommonDialogs::NoWritePermission()
{
    return {
        tr("位置不可写", "Title of permissions popup"),
        tr("您没有权限写入该位置。请选择其他位置，或取消保存对话框。",
           "text of permissions popup"),
    };
}
