/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* 更新器内部统一 UTF-8，在系统边界转换 UTF-16，避免中文用户名和目录丢字。 */
static wchar_t* up_wide(const char* text)
{
    if (!text) return NULL;
    int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, NULL, 0);
    if (!count) return NULL;
    wchar_t* result = (wchar_t*)calloc((size_t)count, sizeof(wchar_t));
    if (!result) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return NULL; }
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, result, count)) {
        free(result); return NULL;
    }
    return result;
}

static DWORD up_utf8(const wchar_t* text, char* output, DWORD capacity)
{
    int count = WideCharToMultiByte(CP_UTF8, 0, text, -1, NULL, 0, NULL, NULL);
    if (count <= 0 || (DWORD)count > capacity) {
        if (capacity) output[0] = 0;
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return 0;
    }
    WideCharToMultiByte(CP_UTF8, 0, text, -1, output, (int)capacity, NULL, NULL);
    return (DWORD)(count - 1);
}

static HANDLE up_CreateFile(const char* path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES security,
                            DWORD creation, DWORD flags, HANDLE templateFile)
{
    wchar_t* wide = up_wide(path);
    if (!wide) return INVALID_HANDLE_VALUE;
    HANDLE result = CreateFileW(wide, access, share, security, creation, flags, templateFile);
    DWORD error = GetLastError(); free(wide); SetLastError(error); return result;
}

static BOOL up_CopyFile(const char* from, const char* to, BOOL failIfExists)
{
    wchar_t* a = up_wide(from); wchar_t* b = up_wide(to);
    BOOL result = a && b && CopyFileW(a, b, failIfExists);
    DWORD error = GetLastError(); free(a); free(b); SetLastError(error); return result;
}

static BOOL up_MoveFile(const char* from, const char* to)
{
    wchar_t* a = up_wide(from); wchar_t* b = up_wide(to);
    BOOL result = a && b && MoveFileW(a, b);
    DWORD error = GetLastError(); free(a); free(b); SetLastError(error); return result;
}

static BOOL up_DeleteFile(const char* path)
{
    wchar_t* wide = up_wide(path);
    BOOL result = wide && DeleteFileW(wide);
    DWORD error = GetLastError(); free(wide); SetLastError(error); return result;
}

static BOOL up_PathFileExists(const char* path)
{
    wchar_t* wide = up_wide(path);
    BOOL result = wide && GetFileAttributesW(wide) != INVALID_FILE_ATTRIBUTES;
    free(wide); return result;
}

static char* up_PathFindFileName(const char* path)
{
    const char* leaf = path;
    for (const char* p = path; *p; ++p) if (*p == '\\' || *p == '/') leaf = p + 1;
    return (char*)leaf;
}

static char* up_PathFindExtension(const char* path)
{
    const char* leaf = up_PathFindFileName(path);
    const char* dot = strrchr(leaf, '.');
    return (char*)(dot ? dot : path + strlen(path));
}

static BOOL up_PathRemoveFileSpec(char* path)
{
    char* leaf = up_PathFindFileName(path);
    if (leaf == path) { path[0] = 0; return FALSE; }
    if (leaf == path + 3 && path[1] == ':') path[3] = 0;
    else leaf[-1] = 0;
    return TRUE;
}

static BOOL up_PathAppend(char* path, const char* name)
{
    const size_t length = strlen(path);
    if (length + strlen(name) + 2 > MAX_PATH) { SetLastError(ERROR_FILENAME_EXCED_RANGE); return FALSE; }
    if (length && path[length - 1] != '\\' && path[length - 1] != '/') strcat(path, "\\");
    strcat(path, name); return TRUE;
}

static DWORD up_GetModuleFileName(HMODULE module, char* path, DWORD capacity)
{
    wchar_t wide[32768];
    DWORD length = GetModuleFileNameW(module, wide, 32768);
    if (!length || length >= 32768) { if (capacity) path[0] = 0; return 0; }
    return up_utf8(wide, path, capacity);
}

static BOOL up_GetTempFileName(const char* directory, const char* prefix, UINT unique, char* path)
{
    wchar_t* wideDirectory = up_wide(directory);
    wchar_t* widePrefix = up_wide(prefix);
    wchar_t widePath[32768];
    BOOL ok = wideDirectory && widePrefix && GetTempFileNameW(wideDirectory, widePrefix, unique, widePath);
    if (ok) ok = up_utf8(widePath, path, MAX_PATH) > 0;
    free(wideDirectory); free(widePrefix);
    return ok;
}

static DWORD up_GetTempPath(DWORD capacity, char* path)
{
    wchar_t wide[32768];
    DWORD length = GetTempPathW(32768, wide);
    if (!length || length >= 32768) { if (capacity) path[0] = 0; return 0; }
    return up_utf8(wide, path, capacity);
}

static BOOL up_ShellExecuteEx(SHELLEXECUTEINFOA* info)
{
    wchar_t* file = up_wide(info->lpFile);
    wchar_t* params = up_wide(info->lpParameters);
    wchar_t* directory = up_wide(info->lpDirectory);
    wchar_t* verb = up_wide(info->lpVerb);
    SHELLEXECUTEINFOW wide;
    ZeroMemory(&wide, sizeof(wide));
    wide.cbSize = sizeof(wide); wide.fMask = info->fMask; wide.hwnd = info->hwnd;
    wide.lpFile = file; wide.lpParameters = params; wide.lpDirectory = directory;
    wide.lpVerb = verb; wide.nShow = info->nShow;
    BOOL result = file && (!info->lpParameters || params) && (!info->lpDirectory || directory)
        && (!info->lpVerb || verb) && ShellExecuteExW(&wide);
    DWORD error = GetLastError();
    info->hProcess = wide.hProcess; info->hInstApp = wide.hInstApp;
    free(file); free(params); free(directory); free(verb);
    SetLastError(error); return result;
}

static HINSTANCE up_ShellExecute(HWND window, const char* verb, const char* path,
                                const char* params, const char* directory, int show)
{
    SHELLEXECUTEINFOA info;
    ZeroMemory(&info, sizeof(info)); info.cbSize = sizeof(info);
    info.hwnd = window; info.lpVerb = verb; info.lpFile = path;
    info.lpParameters = params; info.lpDirectory = directory; info.nShow = show;
    return up_ShellExecuteEx(&info) ? info.hInstApp : (HINSTANCE)(INT_PTR)31;
}

static BOOL up_CreateProcess(const char* app, char* command, LPSECURITY_ATTRIBUTES processSecurity,
    LPSECURITY_ATTRIBUTES threadSecurity, BOOL inherit, DWORD flags, LPVOID environment,
    const char* directory, STARTUPINFOA* startup, PROCESS_INFORMATION* process)
{
    wchar_t* wideApp = up_wide(app); wchar_t* wideCommand = up_wide(command);
    wchar_t* wideDirectory = up_wide(directory);
    STARTUPINFOW wideStartup;
    ZeroMemory(&wideStartup, sizeof(wideStartup)); wideStartup.cb = sizeof(wideStartup);
    wideStartup.dwFlags = startup->dwFlags; wideStartup.wShowWindow = startup->wShowWindow;
    BOOL result = wideCommand && (!app || wideApp) && (!directory || wideDirectory)
        && CreateProcessW(wideApp, wideCommand, processSecurity, threadSecurity, inherit,
                          flags, environment, wideDirectory, &wideStartup, process);
    DWORD error = GetLastError(); free(wideApp); free(wideCommand); free(wideDirectory);
    SetLastError(error); return result;
}

static int up_MessageBox(HWND window, const char* text, const char* title, UINT flags)
{
    wchar_t* wideText = up_wide(text); wchar_t* wideTitle = up_wide(title);
    int result = MessageBoxW(window, wideText ? wideText : L"qTox update failed",
                             wideTitle ? wideTitle : L"qTox", flags);
    free(wideText); free(wideTitle); return result;
}

static BOOL up_unicode_arguments(int* argc, char*** argv)
{
    int count = 0;
    wchar_t** wide = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!wide) return FALSE;
    char** args = (char**)calloc((size_t)count + 1, sizeof(char*));
    if (!args) { LocalFree(wide); return FALSE; }
    for (int i = 0; i < count; ++i) {
        int bytes = WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, NULL, 0, NULL, NULL);
        args[i] = (char*)malloc((size_t)bytes);
        if (!args[i] || !up_utf8(wide[i], args[i], (DWORD)bytes)) {
            for (int j = 0; j <= i; ++j) free(args[j]);
            free(args); LocalFree(wide); return FALSE;
        }
    }
    LocalFree(wide); *argc = count; *argv = args;
    return TRUE;
}
