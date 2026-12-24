/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QString>

namespace qtox {

/**
 * @brief 将文件夹递归打包为标准 zip 文件（store 方式，不压缩）
 * @param folderPath 源文件夹路径（打包后 zip 内以文件夹名为顶层目录）
 * @param zipFilePath 输出 zip 文件路径
 * @return 成功返回 true，失败返回 false（会清理已写入的部分文件）
 */
bool createFolderZip(const QString& folderPath, const QString& zipFilePath);

// 仅解包 qTox 自己生成的无压缩 ZIP；校验文件名、长度及 CRC。
bool extractFolderZip(const QString& zipFilePath, const QString& destination);

} // namespace qtox
