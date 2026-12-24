/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#pragma once

#include <QString>

/**
 * 【自定义】打开目录公用组件（全应用仅此一份，各处"打开所在文件夹"统一走这里）
 *
 * Windows：走系统默认方式打开目录（QDesktopServices → explorer），行为与原实现一致。
 *
 * Linux/debian：清除安装包私有库和 Qt 插件设置，保留桌面会话环境，
 * 异步调用系统 xdg-open、gio 和文件管理器，失败或超时后继续尝试。
 * 全部失败时由本组件显示原因，调用点不再复制平台处理逻辑。
 */
namespace Platform {

// 打开目录；Linux 返回 true 表示已提交异步请求，后续失败由组件统一提示。
// 路径无效或无可用后端返回 false；其他平台返回系统打开请求的结果。
bool openFolder(const QString& dirPath);
bool revealFile(const QString& filePath);

} // namespace Platform
