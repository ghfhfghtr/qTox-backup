/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <QtGlobal>
#include <cstdint>

// 所有控制消息共用运行库核验及限量日志入口，不依赖版本号猜测私有扩展。
namespace ToxRuntime {
bool supportsCustomMessages();
void logLibrary();
void traceControl(const char* stage, uint32_t friendId, int type, qsizetype bytes, int result);
}
