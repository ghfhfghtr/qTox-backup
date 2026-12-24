/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "toxruntime.h"

#include <QCryptographicHash>
#include <QCoreApplication>
#include <QDebug>
#include <QFile>
#include <atomic>
#include <tox/tox.h>

#ifdef Q_OS_WIN
#include <windows.h>
#elif defined(Q_OS_UNIX)
#include <dlfcn.h>
#endif

#ifdef Q_OS_ANDROID
// 静态链接的 Android 核心库直接查弱符号，缺失时同样禁止不安全的扩展调用。
extern "C" bool tox_message_type_is_supported(uint8_t) __attribute__((weak));
#endif

namespace {
struct RuntimeInfo {
    QString path;
    QByteArray hash;
    bool supported = false;
};
const RuntimeInfo& runtimeInfo()
{
    static const RuntimeInfo info = [] {
        RuntimeInfo value;
        using Query = bool (*)(uint8_t);
        Query query = nullptr;
#ifdef Q_OS_WIN
        HMODULE module = nullptr;
        ::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                reinterpret_cast<LPCWSTR>(&tox_friend_send_message), &module);
        // MinGW 的函数地址可能是主程序内的导入跳板，不能把跳板所属 EXE 当成核心库。
        if (module == nullptr || ::GetProcAddress(module, "tox_friend_send_message") == nullptr)
            module = ::GetModuleHandleW(L"libtoxcore.dll");
        if (module == nullptr) module = ::GetModuleHandleW(L"toxcore.dll");
        if (module != nullptr) {
            wchar_t path[32768]{};
            if (::GetModuleFileNameW(module, path, 32768)) value.path = QString::fromWCharArray(path);
            query = reinterpret_cast<Query>(::GetProcAddress(module, "tox_message_type_is_supported"));
        }
#elif defined(Q_OS_UNIX)
        Dl_info module{};
        if (::dladdr(reinterpret_cast<void*>(&tox_friend_send_message), &module) && module.dli_fname) {
            value.path = QString::fromLocal8Bit(module.dli_fname);
            // 只查询已经加载的库，不能为了核验能力再载入另一份同名库。
#ifdef Q_OS_ANDROID
            query = tox_message_type_is_supported;
            if (query) value.supported = query(2) && !query(255);
#else
            void* handle = ::dlopen(module.dli_fname, RTLD_LAZY | RTLD_NOLOAD);
            if (handle) {
                query = reinterpret_cast<Query>(::dlsym(handle, "tox_message_type_is_supported"));
                if (query) value.supported = query(2) && !query(255);
                ::dlclose(handle);
            }
#endif
        }
#endif
#ifdef Q_OS_WIN
        if (query) value.supported = query(2) && !query(255);
#endif
        QFile library(value.path);
        if (library.open(QIODevice::ReadOnly)) {
            QCryptographicHash hash(QCryptographicHash::Sha256);
            if (hash.addData(&library)) value.hash = hash.result().toHex();
        }
        return value;
    }();
    return info;
}
}

bool ToxRuntime::supportsCustomMessages()
{
    return runtimeInfo().supported;
}

void ToxRuntime::logLibrary()
{
    static const bool logged = [] {
        const auto& info = runtimeInfo();
        qInfo().noquote() << "[ToxRuntime] 已加载库=" << info.path << "SHA256=" << info.hash
            << "运行版本=" << tox_version_major() << tox_version_minor() << tox_version_patch()
            << "控制消息能力=" << info.supported;
        qInfo() << "[ToxRuntime] Qt运行版本=" << qVersion()
                << "插件搜索路径=" << QCoreApplication::libraryPaths();
        if (!info.supported) qInfo() << "[ToxRuntime] 核心库未内置旧版控制消息类型(type=2)，单聊控制帧统一通过官方无损包(0xAC)发送";
        return true;
    }();
    Q_UNUSED(logged)
}

void ToxRuntime::traceControl(const char* stage, uint32_t friendId, int type, qsizetype bytes, int result)
{
    static std::atomic<unsigned> count{0};
    // 每个进程只记录少量元数据，绝不记录聊天正文、控制载荷或好友公钥。
    if (count.fetch_add(1, std::memory_order_relaxed) >= 64) return;
    qInfo() << "[FriendControl]" << stage << "好友编号=" << friendId << "类型=" << type
            << "长度=" << bytes << "结果=" << result;
}
