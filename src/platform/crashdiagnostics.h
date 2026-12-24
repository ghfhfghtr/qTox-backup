/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */
#pragma once

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <mutex>

#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <pthread.h>
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace CrashDiag {

constexpr unsigned CRASH_DIAG_CAP = 256;
// 信号处理阶段只访问无锁原子字节、栈内存及系统写入接口。
static_assert(std::atomic<unsigned>::is_always_lock_free);
static_assert(std::atomic<char>::is_always_lock_free);

struct RingBuffer {
    struct Slot {
        std::atomic<unsigned> version{0};
        std::atomic<char> line[384]{};
    };
    Slot entries[CRASH_DIAG_CAP];
    std::atomic<unsigned> published{0};
    std::atomic<unsigned> pathVersion{0};
    std::atomic<char> outputPath[4096]{};
    std::mutex mtx;
    const long long startTimeMs = nowMs();

    static long long nowMs()
    {
        using namespace std::chrono;
        return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
    }

    static unsigned long threadId()
    {
#ifdef Q_OS_WIN
        return static_cast<unsigned long>(GetCurrentThreadId());
#else
        return (unsigned long)pthread_self();
#endif
    }

    void push(const char* msg, const char* file, int line)
    {
        std::lock_guard<std::mutex> lock(mtx);
        const unsigned ticket = published.load();
        auto& slot = entries[ticket % CRASH_DIAG_CAP];
        slot.version.store(ticket * 2 + 1); // 奇数表示正在写，崩溃转储跳过半条记录。
        const char* name = file ? file : "?";
        for (const char* c = name; *c; ++c)
            if (*c == '/' || *c == '\\') name = c + 1;
        char buffer[384]{};
        std::snprintf(buffer, sizeof(buffer), "[%lld ms] tid=%lu %s:%d %.240s\n",
                      nowMs() - startTimeMs, threadId(), name, line, msg ? msg : "?");
        for (unsigned i = 0; i < sizeof(buffer); ++i) {
            slot.line[i].store(buffer[i]);
            if (buffer[i] == '\0') break;
        }
        slot.version.store(ticket * 2 + 2);
        published.store(ticket + 1);
    }

    // 普通运行阶段配置每日主日志，崩溃回调不再查询 Qt 路径或分配内存。
    void setOutputPath(const char* path)
    {
        std::lock_guard<std::mutex> lock(mtx);
        pathVersion.fetch_add(1);
        const size_t length = path ? std::strlen(path) : 0;
        const bool valid = length < sizeof(outputPath) / sizeof(outputPath[0]);
        for (size_t i = 0; i < sizeof(outputPath) / sizeof(outputPath[0]); ++i)
            outputPath[i].store(valid && i < length ? path[i] : '\0');
        pathVersion.fetch_add(1);
    }

    template <typename Writer>
    void dump(Writer write) const
    {
        static constexpr char begin[] = "\n=== 最近关键操作（最多256条） ===\n";
        write(begin, sizeof(begin) - 1);
        const unsigned end = published.load();
        const unsigned count = end < CRASH_DIAG_CAP ? end : CRASH_DIAG_CAP;
        for (unsigned ticket = end - count; ticket != end; ++ticket) {
            const auto& slot = entries[ticket % CRASH_DIAG_CAP];
            const unsigned expected = ticket * 2 + 2;
            if (slot.version.load() != expected) continue;
            char buffer[384];
            size_t length = 0;
            for (; length < sizeof(buffer); ++length) {
                buffer[length] = slot.line[length].load();
                if (buffer[length] == '\0') break;
            }
            if (slot.version.load() == expected) write(buffer, length);
        }
        static constexpr char finish[] = "=== 关键操作结束 ===\n";
        write(finish, sizeof(finish) - 1);
    }

    void dumpTo(FILE* file) const
    {
        if (!file) return;
        dump([file](const char* bytes, size_t size) { std::fwrite(bytes, 1, size, file); });
    }

#ifndef Q_OS_WIN
    static void writeAll(int fd, const char* bytes, size_t size)
    {
        while (size > 0) {
            const auto written = ::write(fd, bytes, size);
            if (written < 0 && errno == EINTR) continue;
            if (written <= 0) break;
            bytes += written;
            size -= static_cast<size_t>(written);
        }
    }

    static void writeNumber(int fd, unsigned long long value, unsigned base)
    {
        char buffer[32];
        size_t count = 0;
        do {
            buffer[sizeof(buffer) - ++count] = "0123456789abcdef"[value % base];
            value /= base;
        } while (value != 0);
        writeAll(fd, buffer + sizeof(buffer) - count, count);
    }

    // 此路径不调用 Qt、stdio、锁或内存分配；即使崩溃在日志锁内也能先保存现场。
    void dumpForSignal(int signal, int code, const void* address) const
    {
        const int savedErrno = errno;
        char path[4096]{};
        const unsigned version = pathVersion.load();
        if (!(version & 1)) {
            for (size_t i = 0; i < sizeof(path); ++i) path[i] = outputPath[i].load();
        }
        int fd = -1;
        if (!(version & 1) && pathVersion.load() == version && path[0] != '\0'
            && path[sizeof(path) - 1] == '\0')
            fd = ::open(path, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0600);
        const int target = fd >= 0 ? fd : STDERR_FILENO;
        static constexpr char prefix[] = "\n[CrashNative] signal=";
        static constexpr char codeLabel[] = " code=";
        static constexpr char addressLabel[] = " address=0x";
        writeAll(target, prefix, sizeof(prefix) - 1);
        writeNumber(target, static_cast<unsigned>(signal), 10);
        writeAll(target, codeLabel, sizeof(codeLabel) - 1);
        if (code < 0) writeAll(target, "-", 1);
        writeNumber(target, code < 0 ? -static_cast<long long>(code) : code, 10);
        writeAll(target, addressLabel, sizeof(addressLabel) - 1);
        writeNumber(target, reinterpret_cast<std::uintptr_t>(address), 16);
        writeAll(target, "\n", 1);
        dump([target](const char* bytes, size_t size) { writeAll(target, bytes, size); });
        if (fd >= 0) ::close(fd);
        errno = savedErrno;
    }
#endif
};

inline RingBuffer& global()
{
    // 日志处理器可能在其它全局对象析构时继续运行，缓冲区保留到进程结束。
    static auto* buffer = new RingBuffer;
    return *buffer;
}

inline void log(const char* msg, const char* file, int line)
{
    global().push(msg, file, line);
}

} // namespace CrashDiag

#define CRASH_DIAG_LOG(msg) CrashDiag::log(msg, __FILE__, __LINE__)
