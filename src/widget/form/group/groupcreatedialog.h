/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#pragma once

#include "src/core/group/groupprivacy.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QLineEdit;
class QSpinBox;

namespace Group {

/**
 * @brief 新建群聊对话框
 *
 * 职责单一：**只负责收集建群参数**（名称、隐私类型、密码、人数上限），不建群。
 * 拿到用户填好的选项后由调用方交给 Core::createConference 执行，
 * 这样同一份界面可以被"创建新群聊"菜单和邀请窗口共用。
 */
class NewGroupDialog
{
public:
    /**
     * @brief 弹出对话框收集建群选项
     *
     * @param parent 父窗口
     * @param options 输出，用户确认后填入建群选项
     * @return 用户确认返回 true；取消返回 false
     */
    static bool run(QWidget* parent, CreateOptions& options);
};

} // namespace Group
