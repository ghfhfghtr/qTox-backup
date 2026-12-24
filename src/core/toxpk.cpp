/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "toxpk.h"

#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#elif defined(__ANDROID__)
#include "src/platform/stacktrace.h"
#include <QDebug>
#else
#include <execinfo.h>
#endif

#include "chatid.h"

#include "src/persistence/errorlogpath.h"

#include <QByteArray>
#include <QString>

/**
 * @class ToxPk
 * @brief This class represents a Tox Public Key, which is a part of Tox ID.
 */

/**
 * @brief The default constructor. Creates an empty Tox key.
 */
ToxPk::ToxPk() = default;

/**
 * @brief Constructs a ToxPk from bytes.
 * @param rawId The bytes to construct the ToxPk from. The length must be exactly
 *              ToxPk::size, else the ToxPk will be empty.
 */
ToxPk::ToxPk(QByteArray rawId)
    : ChatId(std::move(rawId))
{
    if (id.length() != size) {
        // 【日志精简】只留一行摘要：真正定位问题需要完整调用栈时，设 QTOX_DIAG_LOG=1
        // 再启动即可。否则历史记录里几百条空公钥会把日志淹没在栈帧里。
        qCritical("ToxPk 构造失败: 长度 %u 应为 %d",
                  static_cast<uint>(id.length()), size);
        if (!qtoxDiagLogEnabled()) {
            return;
        }

        /* 【崩溃定位】捕获调用栈。
         *
         * 现场日志显示：批量发消息后连续 34 次出现该错误，随即程序崩溃重启。
         * 光看"长度不对"无法判断是谁传了空公钥 —— 这里打印调用栈，
         * 下次崩溃就能直接定位到具体代码行，不必再靠推测。 */
        /* 打印调用点的函数名与行号，比裸地址有用得多：
         * 光有地址还得反查模块基址，跨 DLL 时很容易对错。 */
        qCritical("    构造函数: %s  第 %d 行", __FUNCTION__, __LINE__);

#ifdef _WIN32
        void* frames[32];
        const int captured = CaptureStackBackTrace(0, 32, frames, nullptr);

        /* 模块基址表：拿到帧地址后减去所属模块基址即为可解析的相对地址 */
        HMODULE mods[64] = {};
        DWORD need = 0;
        const int modCount = static_cast<int>(EnumProcessModules(GetCurrentProcess(), mods,
                                                        sizeof(mods) / sizeof(mods[0]), &need));
        for (int i = 0; i < captured; ++i) {
            const auto addr = reinterpret_cast<quintptr>(frames[i]);
            const char* owner = "未知模块";
            for (int m = 0; m < modCount; ++m) {
                MODULEINFO info{};
                if (GetModuleInformation(GetCurrentProcess(), mods[m], &info, sizeof(info))
                    && addr >= reinterpret_cast<quintptr>(info.lpBaseOfDll)
                    && addr < reinterpret_cast<quintptr>(info.lpBaseOfDll) + info.SizeOfImage) {
                    char name[MAX_PATH] = {0};
                    GetModuleFileNameA(mods[m], name, MAX_PATH);
                    owner = name;
                    /* 相对偏移打印出来，配合符号表即可定位到函数 */
                    qCritical("    #%02d +0x%llx  模块=%s", i,
                              static_cast<unsigned long long>(
                                  addr - reinterpret_cast<quintptr>(info.lpBaseOfDll)),
                              owner);
                    break;
                }
            }
        }
#elif defined(__ANDROID__)
        Stacktrace::process([](const Stacktrace::Frame& frame){qCritical()<<frame;});
#else
        /* 非 Windows 平台没有模块基址概念，改用 glibc 的 backtrace 打印地址，
         * 至少能看出调用层级，配合 gdb 定位。 */
        void* frames[32];
        const int captured = backtrace(frames, 32);
        for (int i = 0; i < captured; ++i) {
            qCritical("    #%02d %p", i, frames[i]);
        }
#endif
    }
}

/**
 * @brief Constructs a ToxPk from bytes.
 * @param rawId The bytes to construct the ToxPk from, will read exactly
 * ToxPk::size from the specified buffer.
 */
ToxPk::ToxPk(const uint8_t* rawId)
    : ToxPk(QByteArray(reinterpret_cast<const char*>(rawId), size))
{
}

/**
 * @brief Constructs a ToxPk from a QString.
 *
 * If the given pk isn't a valid Public Key a ToxPk with all zero bytes is created.
 *
 * @param pk Tox Pk string to convert to ToxPk object
 */
ToxPk::ToxPk(const QString& pk)
    : ToxPk([&pk]() {
        if (pk.length() != numHexChars) {
            qCritical("ToxPk constructed with invalid length string (%u instead of %d)",
                      static_cast<uint>(pk.length()), numHexChars);
        }
        return QByteArray::fromHex(pk.toLatin1());
    }())
{
}

/**
 * @brief Get size of public key in bytes.
 * @return Size of public key in bytes.
 */
int ToxPk::getSize() const
{
    return size;
}

std::unique_ptr<ChatId> ToxPk::clone() const
{
    return std::make_unique<ToxPk>(*this);
}
