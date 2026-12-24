/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#pragma once

#include <QString>

class Settings;

/**
 * 【自定义】数据自动备份公用组件
 *
 * 退出程序时的自动备份与设置页的"立即手动备份一次"共用本组件，保证功能只有一份实现。
 *
 * 备份范围（数据目录下全部有用数据，即"4 个关键文件"的扩展版）：
 *   - 顶层文件：*.tox（联系人存档）、*.ini（账户/全局/窗口设置）、*.db（聊天数据库）、
 *     *.json（群信息 groupinfo.json、消息编辑记录等）；
 *     排除程序自带示例 bootstrapNodes.example.json；
 *   - 数据子目录整树：avatars（头像）、images（聊天图片）、voice（语音）、
 *     transfers（收到的文件）；
 *   - 不备份：error_log（日志）、备份目录自身。
 *
 * 路径（全平台，debian/Linux 同样生效，不硬编码任何平台路径）：
 *   - 主根：Paths::getSettingsDirPath()（Windows: %APPDATA%\tox；Linux: ~/.config/tox）
 *   - 副根：Paths::getAppDataDirPath()（qtox_remember.ini / loginpos.ini /
 *     inputheight.ini 所在；Windows 下与主根相同只备一次，Linux 下不同分别备）
 *
 * 备份结构：备份目录/<根目录名>/<相对路径>，只保留最新一份
 * （每次备份先把旧的对应子树整树替换，避免残留已删除账户的过期存档）。
 *
 * 失败处理：返回 false 并经 errorOut 返回首个中文错误信息；调用方决定
 * 弹窗（设置页手动备份）或只写日志（程序退出路径不弹窗，避免销毁中跑消息循环）。
 */
namespace DataBackup {

// 计算生效的备份目录：用户设置优先；未设置时用主数据目录旁的"备份"文件夹
QString effectiveBackupDir(const Settings& settings);

// 手动备份：跳过变化比对，立即全量备份一次；失败经 errorOut 返回首个错误（中文）
bool backupNow(const Settings& settings, QString* errorOut);

// 自动备份（退出程序时调用）：任一源文件比备份中的新（或备份中缺失）才全量备份，
// 数据自上次备份后无任何变化则直接成功返回，不产生任何磁盘写入
bool backupIfChanged(const Settings& settings, QString* errorOut);

} // namespace DataBackup
