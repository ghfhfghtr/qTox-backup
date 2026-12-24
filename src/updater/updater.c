/*
 * updater.exe - qTox 增量更新工具
 *
 * 用法: updater.exe <目标exe路径> <更新包路径>
 *   - 等待主程序退出
 *   - 如果更新包是 .patch，尝试用 bspatch 应用
 *   - 如果更新包是 NSIS 安装器（多文件全量包），静默安装到默认目录
 *   - 其它情况按完整包直接替换目标 exe
 *   - 重启主程序
 *
 * 编译使用 tools/build_win_tools.ps1，包含进度组件和系统控件清单。
 */

#include <windows.h>
#include <shlwapi.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <psapi.h>
#include <wchar.h>

#include "updateprogress.h"

#ifndef _stricmp
#define _stricmp strcasecmp
#endif

#pragma comment(lib, "shlwapi.lib")

#ifdef _MSC_VER
#pragma comment(lib, "psapi.lib")
#endif

#undef MAX_PATH
#define MAX_PATH 4096
#define MAX_PATH_LEN MAX_PATH
#include "windowsutf8.h"
#include "artifactverify.h"
#include <shlobj.h>

static int stopFailedReplacement = 0;
static const char* replacementHash = NULL;
#define WAIT_TIMEOUT_MS 30000  /* 30秒超时 */

/* 只等待指定完整路径的客户端，不匹配其他安装位置的同名进程。 */
static int wait_for_process_exit(const char* exePath)
{
    DWORD processes[4096], needed = 0;
    wchar_t* target = up_wide(exePath);
    if (!target || !EnumProcesses(processes, sizeof(processes), &needed)) {
        free(target); return -1;
    }
    for (DWORD i = 0; i < needed / sizeof(DWORD); ++i) {
        if (!processes[i] || processes[i] == GetCurrentProcessId()) continue;
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE,
                                     FALSE, processes[i]);
        if (!process) continue;
        wchar_t path[32768]; DWORD capacity = 32768;
        if (QueryFullProcessImageNameW(process, 0, path, &capacity)
            && _wcsicmp(path, target) == 0) {
            up_progress_log(NULL, "等待原程序退出，进程=%lu", (unsigned long)processes[i]);
            DWORD result = WAIT_TIMEOUT;
            for (DWORD elapsed = 0; elapsed < WAIT_TIMEOUT_MS && result == WAIT_TIMEOUT; elapsed += 100) {
                up_progress_pump();
                result = WaitForSingleObject(process, 100);
            }
            if (result != WAIT_OBJECT_0) {
                up_progress_log(NULL, "原程序仍未退出，停止安装，等待结果=%lu", (unsigned long)result);
                CloseHandle(process); free(target); return -1;
            }
        }
        CloseHandle(process);
    }
    free(target); return 0;
}

/* 等到文件不再被占用（可被 DELETE/重命名），最多等待 maxWaitMs */
static int wait_file_unlocked(const char* path, int maxWaitMs)
{
    for (int waited = 0; waited < maxWaitMs; waited += 250) {
        HANDLE h = up_CreateFile(path, DELETE, 0, NULL, OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            CloseHandle(h);
            return 0;
        }
        Sleep(250);
    }
    return -1;
}

/* 仅安装成功后清理本次包及其断点附件，失败时保留以供重试。
   若杀毒软件短暂占用，下一次启动由公用缓存组件按已安装版本再次清理。 */
static void cleanup_installed_package(const char* package, const char* target)
{
    if (_stricmp(package, target) == 0) return;
    const char* suffixes[] = {"", ".part", ".part.json"};
    for (size_t i = 0; i < sizeof(suffixes) / sizeof(suffixes[0]); ++i) {
        char path[MAX_PATH];
        if (snprintf(path, sizeof(path), "%s%s", package, suffixes[i]) >= (int)sizeof(path)) continue;
        for (int attempt = 0; attempt < 8 && up_PathFileExists(path); ++attempt) {
            if (up_DeleteFile(path)) break;
            Sleep(250);
        }
        if (up_PathFileExists(path))
            up_progress_log(NULL, "更新已安装，缓存暂被占用，启动后再次清理：%s", path);
    }
}

/* 尝试用 bspatch 应用增量更新 */
static int apply_bspatch(const char* oldPath, const char* patchPath, const char* newPath)
{
    /* 查找 bspatch.exe（在 updater.exe 同目录） */
    char bspatchPath[MAX_PATH];
    up_GetModuleFileName(NULL, bspatchPath, MAX_PATH);
    up_PathRemoveFileSpec(bspatchPath);
    up_PathAppend(bspatchPath, "bspatch.exe");

    if (!up_PathFileExists(bspatchPath)) {
        printf("bspatch.exe 不存在: %s\n", bspatchPath);
        return -1;
    }

    /* 构造命令行 */
    char cmdLine[MAX_PATH * 4];
    snprintf(cmdLine, sizeof(cmdLine),
             "\"%s\" \"%s\" \"%s\" \"%s\"",
             bspatchPath, oldPath, newPath, patchPath);

    printf("执行增量更新: %s\n", cmdLine);

    STARTUPINFOA si = {0};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {0};

    if (!up_CreateProcess(NULL, cmdLine, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        printf("无法启动 bspatch: %lu\n", GetLastError());
        return -1;
    }

    while (WaitForSingleObject(pi.hProcess, 100) == WAIT_TIMEOUT) up_progress_pump();

    DWORD exitCode = 0;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);

    return (exitCode == 0) ? 0 : -1;
}

/* 在文件二进制内容中查找特征串 (跨块安全) */
static int file_contains(const char* path, const char* needle)
{
    HANDLE hf = up_CreateFile(path, GENERIC_READ, FILE_SHARE_READ, NULL,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hf == INVALID_HANDLE_VALUE) {
        return 0;
    }

    const size_t chunk = 1u << 20;
    const size_t nlen = strlen(needle);
    char* buf = (char*)malloc(chunk + nlen);
    if (buf == NULL) {
        CloseHandle(hf);
        return 0;
    }

    size_t fill = 0;
    DWORD read = 0;
    int found = 0;
    while (!found) {
        if (fill == chunk) {
            /* 保留尾部 nlen-1 字节, 防止特征串正好跨块断裂 */
            const size_t keep = nlen - 1;
            memmove(buf, buf + fill - keep, keep);
            fill = keep;
        }
        if (!ReadFile(hf, buf + fill, (DWORD)(chunk - fill), &read, NULL) || read == 0) {
            break;
        }
        fill += read;
        for (size_t i = 0; i + nlen <= fill; i++) {
            if (memcmp(buf + i, needle, nlen) == 0) {
                found = 1;
                break;
            }
        }
    }

    free(buf);
    CloseHandle(hf);
    return found;
}

/* 是否是 NSIS 安装器 (多文件全量包)。只认我们自己的 NSIS 打包产物 */
static int is_nsis_installer(const char* path)
{
    return up_is_nsis(path);
}

/* run_installer_silent 的返回值: 已成功把安装任务转交给 TEMP 里的自身副本,
   调用方必须立刻退出本进程, 且**不能**删除安装包(副本还要用它)。 */
#define HANDOFF_OK 99

/* [修复 B] 安装失败时弹窗告知用户, 不要留下"以为更新成功了"的错觉。
   原行为: 安装器非 0 退出 -> updater 只 printf 一行 -> 用户重启后才发现
   程序起不来, 提示缺一堆 DLL。静默 /S 模式弹窗不会显示, 故只在非静默时弹。 */
static void notify_install_failed(DWORD exitCode)
{
    char msg[512];
    char detail[256] = "";

    /* 安装器在静默校验失败时会写这个文件, 带上具体缺了什么 */
    char logPath[MAX_PATH];
    up_GetTempPath(MAX_PATH, logPath);
    up_PathAppend(logPath, "qtox-install-failed.txt");

    HANDLE hf = up_CreateFile(logPath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                            NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hf != INVALID_HANDLE_VALUE) {
        DWORD got = 0;
        if (ReadFile(hf, detail, sizeof(detail) - 1, &got, NULL) && got > 0) {
            detail[got] = '\0';
            /* 去掉 UTF-16 BOM 与换行, 便于拼进 MessageBox */
            char *p = detail;
            if (p[0] == '\xFF' && p[1] == '\xFE') {
                p += 2;
            }
            for (char *q = p; *q; ++q) {
                if (*q == '\r' || *q == '\n') {
                    *q = ' ';
                }
            }
        }
        CloseHandle(hf);
    }
    up_DeleteFile(logPath);

    snprintf(msg, sizeof(msg),
             "qTox 更新失败（安装器退出码 %lu）。\n\n"
             "程序可能无法正常启动，请手动运行完整安装包重新安装。\n\n%s",
             (unsigned long)exitCode, detail);
    up_MessageBox(NULL, msg, "qTox 更新失败", MB_ICONERROR | MB_OK);
}

/* 启动确认来自新版可见的登录/主窗口，不以进程创建成功冒充完成。 */
static int verify_and_start(HWND progress, const char* target)
{
    up_progress_set(progress, UP_STAGE_VERIFY, -1, "正在检查安装后的主程序…");
    wchar_t* wideTarget = up_wide(target);
    DWORD binaryType = 0;
    BOOL valid = wideTarget && GetBinaryTypeW(wideTarget, &binaryType);
    free(wideTarget);
    if (!valid) {
        up_progress_log(progress, "安装后主程序验证失败，错误码=%lu", GetLastError());
        return -1;
    }
    char temp[MAX_PATH], ready[MAX_PATH], directory[MAX_PATH], command[3 * MAX_PATH];
    if (!up_GetTempPath(MAX_PATH, temp) || !up_GetTempFileName(temp, "qtr", 0, ready)) {
        up_progress_log(progress, "无法创建启动确认文件，错误码=%lu", GetLastError());
        return -1;
    }
    up_DeleteFile(ready);
    snprintf(command, sizeof(command), "\"%s\" -l --update-ready-file \"%s\"", target, ready);
    snprintf(directory, sizeof(directory), "%s", target);
    up_PathRemoveFileSpec(directory);
    STARTUPINFOA startup = {0}; startup.cb = sizeof(startup);
    PROCESS_INFORMATION process = {0};
    up_progress_set(progress, UP_STAGE_STARTING, -1, "正在等待新版登录界面显示…");
    if (!up_CreateProcess(NULL, command, NULL, NULL, FALSE, 0, NULL, directory, &startup, &process)) {
        up_progress_log(progress, "新版启动失败，错误码=%lu", GetLastError());
        return -1;
    }
    CloseHandle(process.hThread);
    int started = 0;
    for (DWORD waited = 0; waited < 60000; waited += 50) {
        up_progress_pump();
        if (WaitForSingleObject(process.hProcess, 50) != WAIT_TIMEOUT) break;
        HANDLE marker = up_CreateFile(ready, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
            NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (marker != INVALID_HANDLE_VALUE) {
            char text[8] = {0}; DWORD size = 0;
            started = ReadFile(marker, text, 6, &size, NULL) && size == 6 && memcmp(text, "ready\n", 6) == 0;
            CloseHandle(marker);
            if (started) break;
        }
    }
    DWORD startupExit = STILL_ACTIVE;
    GetExitCodeProcess(process.hProcess, &startupExit);
    if (!started && stopFailedReplacement && startupExit == STILL_ACTIVE) {
        // 只终止本助手刚创建且未确认就绪的子进程，不能按进程名结束其他账号。
        TerminateProcess(process.hProcess, 1);
        WaitForSingleObject(process.hProcess, 10000);
    }
    CloseHandle(process.hProcess);
    up_DeleteFile(ready);
    if (!started) {
        up_progress_log(progress, "安装后未确认新版窗口显示，进程状态=%lu，保留安装包供检查", startupExit);
        return -1;
    }
    up_progress_log(progress, "新版登录界面已确认显示");
    up_progress_set(progress, UP_STAGE_DONE, 1, "安装、校验及启动均已确认完成");
    up_progress_close(progress, 750);
    return 0;
}

/* TEMP 副本(child 模式)真正执行安装的那一段。
   之所以要在 TEMP 里跑: NSIS 会覆盖安装目录下的 updater.exe 与 qtox.exe,
   而 Windows 不允许替换正在运行的可执行文件 —— 留在原地的 updater 会把
   安装器顶死, Program Files 下的客户端永远换不掉自己。 */
static int run_installer_from_temp(const char* installer, const char* targetExe,
                                   const char* selfTemp)
{
    HWND hProgress = up_progress_create(NULL);
    up_progress_set(hProgress, UP_STAGE_WAIT_EXIT, -1, NULL);
    /* 只等待文件和进程状态，不按等待时间推进百分比。 */
    if (wait_for_process_exit(targetExe) != 0) {
        up_MessageBox(NULL, "原程序尚未退出，安装已停止，安装包已保留，请退出程序后重试。",
                      "qTox 更新未完成", MB_ICONWARNING | MB_OK);
        return -1;
    }

    const char* installDir = "C:\\Program Files\\qTox";
    const char* installParams = "/S";
    up_progress_log(hProgress, "在线更新：原程序=%s，默认安装目录=%s", targetExe, installDir);

    SHELLEXECUTEINFOA sei;
    ZeroMemory(&sei, sizeof(sei));
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    sei.lpVerb = "runas";
    sei.lpFile = installer;
    sei.lpParameters = installParams;
    sei.nShow = SW_SHOWNORMAL;

    printf("静默安装多文件全量包: \"%s\" %s\n", installer, installParams);

    /* [进度反馈] 先亮出进度窗口再启动安装器。
     * 旧实现直接 /S 静默跑, 整个安装阶段屏幕上什么都不出现,
     * 用户以为程序崩溃。这里先建窗口, 让用户从一开始就看见"在动"。 */
    up_progress_log(hProgress, "准备安装更新包: %s", installer);
    up_progress_set(hProgress, UP_STAGE_LAUNCH_INSTALLER, -1.0, "正在启动安装器…");

    if (!up_ShellExecuteEx(&sei) || !sei.hProcess) {
        DWORD launchError = GetLastError();
        up_progress_log(hProgress, "启动安装器失败，错误码=%lu，安装包=%s", launchError, installer);
        up_progress_set(hProgress, UP_STAGE_FAILED, 1.0, "无法启动安装器");
        up_progress_close(hProgress, 0);
        up_MessageBox(NULL, launchError == ERROR_CANCELLED
                    ? "安装授权已取消，安装包已保留，可以稍后重新安装。"
                    : "无法启动安装器，安装包已保留。请重新打开软件，在关于页导出日志后反馈。",
                    "qTox 更新失败", MB_ICONERROR | MB_OK);
        up_DeleteFile(selfTemp);
        return -1;
    }

    /* [进度反馈] 等待安装器时必须持续泵消息, 否则窗口会"假死"不刷新。
     * NSIS静默安装没有准确的整体进度，保持动态状态直到进程实际结束。 */
    up_progress_set(hProgress, UP_STAGE_INSTALLING, -1.0, "安装器已启动, 正在安装…");
    {
        DWORD waited = 0;
        MSG msg;
        while (TRUE) {
            DWORD waitResult = WaitForSingleObject(sei.hProcess, 100);
            if (waitResult == WAIT_OBJECT_0 || waitResult == WAIT_FAILED) {
                if (waitResult == WAIT_FAILED)
                    up_progress_log(hProgress, "等待安装器失败，错误码=%lu", GetLastError());
                break;
            }
            waited += 100;

            while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_QUIT) break;
                TranslateMessage(&msg);
                DispatchMessageA(&msg);
            }

            /* 兜底: 安装器异常卡死时不要永远转圈 */
            if (waited > 30u * 60u * 1000u) {
                up_progress_log(hProgress, "安装器超过 30 分钟仍未结束, 放弃等待");
                break;
            }
        }
    }

    DWORD exitCode = (DWORD)-1;
    GetExitCodeProcess(sei.hProcess, &exitCode);
    CloseHandle(sei.hProcess);

    if (exitCode != 0) {
        if (exitCode == 1) {
            printf("安装被用户中止 (退出码 1)\n");
        } else if (exitCode == 2) {
            printf("安装被安装器脚本中止 (退出码 2)\n");
        } else {
            printf("安装失败 (退出码 %lu)\n", (unsigned long)exitCode);
        }
        /* [修复 B] 安装器退出码 1 = 完整性校验未过。明确告知用户,
           否则用户只会看到"更新完重启一下程序起不来了"。 */
        up_progress_log(hProgress, "安装失败, 退出码 %lu", (unsigned long)exitCode);
        up_progress_set(hProgress, UP_STAGE_FAILED, 1.0, "安装失败");
        up_progress_close(hProgress, 2000);
        notify_install_failed(exitCode);
        up_DeleteFile(selfTemp);
        return -1;
    }

    char installedExe[MAX_PATH];
    if (snprintf(installedExe, sizeof(installedExe), "%s\\bin\\qtox.exe", installDir) >= (int)sizeof(installedExe)
        || !up_PathFileExists(installedExe) || verify_and_start(hProgress, installedExe) != 0) {
        up_progress_set(hProgress, UP_STAGE_FAILED, -1, "安装后校验或启动未确认，请手动打开软件并导出日志。");
        up_progress_close(hProgress, 1500);
        up_MessageBox(NULL, "安装后校验或启动未确认，安装包已保留。请手动打开软件并导出日志。",
                      "qTox 更新未完成", MB_ICONERROR | MB_OK);
        up_DeleteFile(selfTemp);
        return -1;
    }

    /* 装完再删安装包, 失败时保留以便用户手动重跑 */
    cleanup_installed_package(installer, targetExe);
    up_DeleteFile(selfTemp);
    return 0;
}

/* 父进程: 把安装任务转交给 TEMP 里的自身副本, 转交成功后调用方须立即退出。
   转交失败时保留安装包并停止，避免原地运行的助手阻塞安装器覆盖文件。 */
static int run_installer_silent(const char* installer, const char* targetExe)
{
    char selfPath[MAX_PATH];
    if (!up_GetModuleFileName(NULL, selfPath, MAX_PATH)) return -1;

    char tempDir[MAX_PATH];
    if (!up_GetTempPath(MAX_PATH, tempDir)) return -1;

    char tempSelf[MAX_PATH];
    snprintf(tempSelf, MAX_PATH, "%sqtox-updater-%lu.exe", tempDir,
             (unsigned long)GetCurrentProcessId());
    up_DeleteFile(tempSelf);
    if (!up_CopyFile(selfPath, tempSelf, FALSE)) {
        up_progress_log(NULL, "无法创建独立更新助手，错误码=%lu", GetLastError());
        up_MessageBox(NULL, "无法准备更新助手，原程序未修改，安装包已保留。请检查临时目录权限后重试。",
                      "qTox 更新未完成", MB_ICONERROR | MB_OK);
        return -1;
    }

    /* 让 TEMP 副本以 child 模式接手 */
    char params[3 * MAX_PATH + 64];
    snprintf(params, sizeof(params), "--install-from-temp \"%s\" \"%s\" \"%s\"",
             installer, targetExe, tempSelf);

    SHELLEXECUTEINFOA sei;
    ZeroMemory(&sei, sizeof(sei));
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    sei.lpVerb = "open";
    sei.lpFile = tempSelf;
    sei.lpParameters = params;
    sei.nShow = SW_HIDE;

    printf("转交 TEMP 副本执行安装: \"%s\" %s\n", tempSelf, params);
    if (!up_ShellExecuteEx(&sei)) {
        printf("无法启动 TEMP 副本: %lu\n", GetLastError());
        up_DeleteFile(tempSelf);
        return -1;
    }
    CloseHandle(sei.hProcess);
    return HANDOFF_OK;
}

/* 直接复制替换 (原子: 先复制到临时文件再重命名, 失败不丢原程序) */
static int apply_full_update(const char* srcPath, const char* dstPath)
{
    printf("应用完整更新: %s -> %s\n", srcPath, dstPath);

    char tmpPath[MAX_PATH];
    strncpy(tmpPath, dstPath, MAX_PATH - 1);
    strncat(tmpPath, ".tmp", MAX_PATH - strlen(tmpPath) - 1);

    /* 先写临时文件, 失败则原程序不受影响 */
    up_DeleteFile(tmpPath);
    if (!up_CopyFile(srcPath, tmpPath, FALSE)) {
        printf("无法复制到临时文件: %lu\n", GetLastError());
        return -1;
    }

    if (replacementHash && !up_matches_hash(tmpPath, replacementHash)) {
        up_DeleteFile(tmpPath);
        return -1;
    }
    /* 原子替换: 备份旧文件后重命名 */
    char backupPath[MAX_PATH];
    strncpy(backupPath, dstPath, MAX_PATH - 1);
    strncat(backupPath, ".bak", MAX_PATH - strlen(backupPath) - 1);

    up_DeleteFile(backupPath);
    if (up_PathFileExists(dstPath)) {
        if (!up_MoveFile(dstPath, backupPath)) {
            printf("无法备份旧文件: %lu\n", GetLastError());
            up_DeleteFile(tmpPath);
            return -1;
        }
    }

    if (!up_MoveFile(tmpPath, dstPath)) {
        printf("无法替换主程序: %lu\n", GetLastError());
        /* 回滚备份 */
        up_MoveFile(backupPath, dstPath);
        up_DeleteFile(tmpPath);
        return -1;
    }

    return 0;
}

static int prepare_program_update(int argc, char** argv)
{
    if ((argc != 6 && argc != 7) || strcmp(argv[3], "--replace") != 0
        || (argc == 7 && strcmp(argv[6], "--elevated") != 0)
        || !up_valid_program(argv[2]) || !up_matches_hash(argv[2], argv[4])
        || !up_matches_hash(argv[1], argv[5])) return -1;
    stopFailedReplacement = 1;
    replacementHash = argv[4];
    char probe[MAX_PATH];
    snprintf(probe, sizeof(probe), "%s.update-probe-%lu", argv[1], GetCurrentProcessId());
    HANDLE handle = up_CreateFile(probe, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY, NULL);
    if (handle != INVALID_HANDLE_VALUE) {
        CloseHandle(handle);
        up_DeleteFile(probe);
        return 0;
    }
    if (GetLastError() != ERROR_ACCESS_DENIED || IsUserAnAdmin() || argc == 7) return -1;
    char self[MAX_PATH], parameters[4*MAX_PATH];
    up_GetModuleFileName(NULL, self, sizeof(self));
    snprintf(parameters, sizeof(parameters), "\"%s\" \"%s\" --replace %s %s --elevated",
             argv[1], argv[2], argv[4], argv[5]);
    SHELLEXECUTEINFOA execute = {0};
    execute.cbSize = sizeof(execute);
    execute.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    execute.lpVerb = "runas";
    execute.lpFile = self;
    execute.lpParameters = parameters;
    execute.nShow = SW_HIDE;
    if (!up_ShellExecuteEx(&execute)) return -1;
    if (execute.hProcess) CloseHandle(execute.hProcess);
    return HANDOFF_OK;
}

static int restore_program_backup(const char* target, const char* expectedBase)
{
    char backup[MAX_PATH];
    snprintf(backup, sizeof(backup), "%s.bak", target);
    if (!up_matches_hash(backup, expectedBase)) return -1;
    if (up_PathFileExists(target) && !up_DeleteFile(target)) return -1;
    if (!up_MoveFile(backup, target)) return -1;
    SHELLEXECUTEINFOA execute = {0};
    execute.cbSize = sizeof(execute);
    execute.lpVerb = "open";
    execute.lpFile = target;
    execute.lpParameters = "-l";
    execute.nShow = SW_SHOWNORMAL;
    return up_ShellExecuteEx(&execute) ? 0 : -1;
}

int main(int argc, char* argv[])
{
    if (!up_unicode_arguments(&argc, &argv)) return 1;
    if (argc >= 3 && (strlen(argv[2]) >= MAX_PATH - 64 || strlen(argv[1]) >= MAX_PATH - 64
        || (argc == 5 && (strlen(argv[3]) >= MAX_PATH - 64 || strlen(argv[4]) >= MAX_PATH - 64)))) {
        up_MessageBox(NULL, "更新路径过长，请把安装包移到较短的路径后手动安装。",
                      "qTox 更新未完成", MB_ICONERROR | MB_OK);
        return 1;
    }
    printf("=== qTox 更新程序 ===\n");

    /* TEMP 副本的 child 模式: 由 run_installer_silent 转交进来, 专门执行 NSIS 安装 */
    if (argc == 5 && strcmp(argv[1], "--install-from-temp") == 0) {
        printf("child 模式: 安装包=%s\n目标=%s\n", argv[2], argv[3]);
        if (!up_PathFileExists(argv[2])) {
            printf("安装包不存在: %s\n", argv[2]);
            return 1;
        }
        return run_installer_from_temp(argv[2], argv[3], argv[4]) == 0 ? 0 : 1;
    }

    if (argc < 3) {
        printf("用法: updater.exe <目标exe路径> <更新包路径>\n");
        return 1;
    }

    const char* targetExe = argv[1];
    const char* updateFile = argv[2];

    printf("目标: %s\n", targetExe);
    printf("更新包: %s\n", updateFile);

    /* 检查文件存在 */
    if (!up_PathFileExists(updateFile)) {
        printf("更新包不存在: %s\n", updateFile);
        return 1;
    }

    const int programUpdate = argc >= 4 && strcmp(argv[3], "--replace") == 0;
    if (programUpdate) {
        int prepared = prepare_program_update(argc, argv);
        if (prepared == HANDOFF_OK) return 0;
        if (prepared != 0) {
            up_MessageBox(NULL, "程序更新未通过校验或授权，原程序与下载文件均已保留。", "qTox 更新未完成", MB_ICONERROR | MB_OK);
            return 1;
        }
    } else if (argc != 3) {
        return 1;
    }

    /* 等待主程序退出 */
    if (wait_for_process_exit(targetExe) != 0) {
        up_MessageBox(NULL, "原程序尚未完全退出，更新已停止，安装包已保留。请退出程序后重试。",
                      "qTox 更新未完成", MB_ICONWARNING | MB_OK);
        return 1;
    }

    /* 判断更新类型 */
    const char* ext = up_PathFindExtension(updateFile);
    int result = -1;
    int isPatch = (_stricmp(ext, ".patch") == 0);
    int isInstaller = 0;

    if (!isPatch && !programUpdate) {
        /* 非增量包: 先判断是不是多文件全量安装器 (NSIS), 是则静默安装而不是覆盖 exe */
        isInstaller = is_nsis_installer(updateFile);
    }

    HWND progress = isInstaller ? NULL : up_progress_create(NULL);
    up_progress_set(progress, UP_STAGE_PATCH, -1, "正在应用更新，当前阶段无法计算百分比。");
    if (isPatch) {
        /* 增量更新: 需要旧版本作为基础 */
        /* 备份旧文件 */
        char backupPath[MAX_PATH];
        strncpy(backupPath, targetExe, MAX_PATH - 1);
        strncat(backupPath, ".bak", MAX_PATH - strlen(backupPath) - 1);

        if (up_PathFileExists(targetExe)) {
            up_CopyFile(targetExe, backupPath, FALSE);
        }

        char tempPath[MAX_PATH];
        strncpy(tempPath, targetExe, MAX_PATH - 1);
        strncat(tempPath, ".tmp", MAX_PATH - strlen(tempPath) - 1);

        result = apply_bspatch(targetExe, updateFile, tempPath);
        if (result == 0) {
            /* 等待旧程序文件句柄释放（进程退出后锁可能短暂残留） */
            if (wait_file_unlocked(targetExe, 15000) != 0) {
                printf("替换失败：旧程序文件仍被占用\n");
                result = -1;
            } else {
                /* 替换 */
                up_DeleteFile(targetExe);
                if (up_MoveFile(tempPath, targetExe)) {
                    up_DeleteFile(backupPath);
                } else {
                    printf("替换失败：无法移动新程序 (%lu)\n", GetLastError());
                    result = -1;
                }
            }
        } else {
            printf("增量更新失败，原程序未改动（保留 .bak 备份）\n");
            printf("请重新检查更新，或使用完整安装包更新。\n");
            up_DeleteFile(tempPath);
            /* 增量失败必须立即中止, 绝不能把 .patch 当完整包覆盖主程序 */
            up_progress_set(progress, UP_STAGE_FAILED, -1, "增量更新失败，原程序和安装包已保留。");
            up_progress_close(progress, 1500);
            up_MessageBox(NULL, "增量更新失败，原程序和安装包已保留。请重新检查更新。", "qTox 更新未完成", MB_ICONERROR | MB_OK);
            return 1;
        }
    }

    if (isInstaller) {
        /* 多文件全量包: 静默安装 (含 qtox.exe / libtoxcore.dll / Qt 依赖 / updater 三件套) */
        result = run_installer_silent(updateFile, targetExe);
        if (result == HANDOFF_OK) {
            /* 安装已转交 TEMP 副本, 本进程必须立刻退出:
               一来安装器才能覆盖 Program Files 下的 updater.exe,
               二来更新包此刻仍被 TEMP 副本使用, 绝不能在这里删。 */
            printf("已转交 TEMP 副本, 本进程退出\n");
            return 0;
        }
        if (result != 0) {
            printf("更新失败！请手动运行安装包完成更新。\n");
            return 1;
        }
        printf("更新成功！安装器已执行, 主程序由安装器/重启拉起\n");
        cleanup_installed_package(updateFile, targetExe);
        return 0;
    }

    if (!isPatch && result != 0) {
        /* 完整更新 */
        result = apply_full_update(updateFile, targetExe);
    }

    if (result != 0) {
        printf("更新失败！\n");
        up_progress_set(progress, UP_STAGE_FAILED, -1, "应用更新失败，安装包已保留。");
        up_progress_close(progress, 1500);
        up_MessageBox(NULL, "应用更新失败，安装包已保留。请重新检查更新。", "qTox 更新未完成", MB_ICONERROR | MB_OK);
        return 1;
    }

    printf("文件替换完成，正在校验并启动新版...\n");

    if (verify_and_start(progress, targetExe) != 0) {
        if (programUpdate) {
            int restored = restore_program_backup(targetExe, argv[5]);
            up_progress_log(progress, "新版启动失败，恢复旧程序结果=%d", restored);
        }
        up_progress_set(progress, UP_STAGE_FAILED, -1, "未确认新版窗口启动，请手动打开软件。");
        up_progress_close(progress, 1500);
        return 1;
    }
    char successfulBackup[MAX_PATH];
    snprintf(successfulBackup, sizeof(successfulBackup), "%s.bak", targetExe);
    up_DeleteFile(successfulBackup);
    cleanup_installed_package(updateFile, targetExe);
    return 0;
}
