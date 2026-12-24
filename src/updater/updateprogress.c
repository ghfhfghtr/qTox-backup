/*
 * updateprogress.c - 更新进度窗口实现（独立组件）
 *
 * 纯 Win32, 不依赖 Qt，更新助手独立运行，
 * 不应该为了显示一个进度条而背上 Qt 运行时。
 *
 * 界面构成:
 *   - 标题栏
 *   - 阶段文字（正在等待退出 / 正在安装 / 即将启动 …）
 *   - 不可计量阶段使用动态进度条
 *   - 补充说明
 *   - 「查看日志」按钮
 *   - 「隐藏」按钮（不阻断安装, 用户可最小化去看别的）
 */
#include "updateprogress.h"

#include <commctrl.h>
#include <stdio.h>
#include <stdarg.h>
#include <wchar.h>
#include <string.h>
#include <stdlib.h>

static wchar_t* progress_wide(const char* text)
{
    if (!text) return NULL;
    int size = MultiByteToWideChar(CP_UTF8, 0, text, -1, NULL, 0);
    wchar_t* wide = (wchar_t*)calloc((size_t)size, sizeof(wchar_t));
    if (wide) MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, size);
    return wide;
}
static void progress_text(HWND window, const char* text)
{
    wchar_t* wide = progress_wide(text);
    if (wide) SetWindowTextW(window, wide);
    free(wide);
}
static HWND progress_window(DWORD ex, const char* cls, const char* text, DWORD style,
                            int x, int y, int w, int h, HWND parent, HMENU menu,
                            HINSTANCE instance, LPVOID data)
{
    wchar_t* wideClass = progress_wide(cls);
    wchar_t* wideText = progress_wide(text);
    HWND result = wideClass && wideText ? CreateWindowExW(ex, wideClass, wideText, style,
        x, y, w, h, parent, menu, instance, data) : NULL;
    free(wideClass); free(wideText);
    return result;
}
#define SetWindowTextA progress_text
#define CreateWindowExA progress_window

/* ---------- 控件 ID ---------- */
#define IDC_PROGRESS   1001
#define IDC_STAGE      1002
#define IDC_DETAIL     1003
#define IDC_BTN_LOG    1004
#define IDC_BTN_HIDE   1005

/* ---------- 日志缓冲 ---------- */
#define LOG_CAP 16384
static char g_log[LOG_CAP];
static size_t g_log_len = 0;

const char* up_stage_text(up_stage_t stage)
{
    switch (stage) {
    case UP_STAGE_WAIT_EXIT:       return "正在等待 qTox 完全退出…";
    case UP_STAGE_PATCH:           return "正在应用更新…";
    case UP_STAGE_LAUNCH_INSTALLER:return "正在等待安装授权…";
    case UP_STAGE_INSTALLING:      return "正在安装，请稍候…";
    case UP_STAGE_VERIFY:          return "正在校验…";
    case UP_STAGE_DONE:            return "安装完成，即将启动 qTox…";
    case UP_STAGE_FAILED:          return "更新失败";
    default:                       return "正在处理…";
    }
}

/* ---------- 日志 ---------- */
static void log_append(const char* text)
{
    size_t n = strlen(text);
    if (g_log_len + n + 2 >= LOG_CAP) return;
    memcpy(g_log + g_log_len, text, n);
    g_log_len += n;
    g_log[g_log_len++] = '\n';
    g_log[g_log_len] = '\0';
}

const char* up_progress_log_text(void)
{
    return g_log;
}

/* 仅记录更新关键阶段，按天保存并清理三天前的自身日志，每日最多一兆。 */
static void persist_update_log(const char* text)
{
    wchar_t directory[4096], path[4096], pattern[4096];
    DWORD length = GetEnvironmentVariableW(L"QTOX_UPDATE_LOG_DIR", directory, 3900);
    BOOL ready = length > 0 && length < 3900;
    if (ready && !CreateDirectoryW(directory, NULL) && GetLastError() != ERROR_ALREADY_EXISTS)
        ready = FALSE;
    if (!ready) {
        length = GetTempPathW(3900, directory);
        if (!length || length >= 3900) return;
        wcscat(directory, L"qtox-update-logs");
        if (!CreateDirectoryW(directory, NULL) && GetLastError() != ERROR_ALREADY_EXISTS) return;
    }
    swprintf(pattern, 4096, L"%ls\\qtox-updater-????" L"-??" L"-??.log", directory);
    WIN32_FIND_DATAW data;
    HANDLE search = FindFirstFileW(pattern, &data);
    FILETIME nowFile; GetSystemTimeAsFileTime(&nowFile);
    ULARGE_INTEGER now; now.LowPart = nowFile.dwLowDateTime; now.HighPart = nowFile.dwHighDateTime;
    if (search != INVALID_HANDLE_VALUE) {
        do {
            ULARGE_INTEGER written;
            written.LowPart = data.ftLastWriteTime.dwLowDateTime;
            written.HighPart = data.ftLastWriteTime.dwHighDateTime;
            if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && now.QuadPart > written.QuadPart
                && now.QuadPart - written.QuadPart > 3ULL * 24 * 60 * 60 * 10000000) {
                swprintf(path, 4096, L"%ls\\%ls", directory, data.cFileName);
                DeleteFileW(path);
            }
        } while (FindNextFileW(search, &data));
        FindClose(search);
    }
    SYSTEMTIME date; GetLocalTime(&date);
    swprintf(path, 4096, L"%ls\\qtox-updater-%04u-%02u-%02u.log", directory,
              date.wYear, date.wMonth, date.wDay);
    HANDLE file = CreateFileW(path, FILE_APPEND_DATA | FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER size;
    if (GetFileSizeEx(file, &size) && size.QuadPart < 1024 * 1024) {
        char stamp[64]; DWORD done;
        int n = snprintf(stamp, sizeof(stamp), "%02u:%02u:%02u PID=%lu ", date.wHour,
                         date.wMinute, date.wSecond, (unsigned long)GetCurrentProcessId());
        WriteFile(file, stamp, (DWORD)n, &done, NULL);
        WriteFile(file, text, (DWORD)strlen(text), &done, NULL);
        WriteFile(file, "\r\n", 2, &done, NULL);
        FlushFileBuffers(file);
    }
    CloseHandle(file);
}

void up_progress_log(HWND hwnd, const char* fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);

    log_append(buf);
    persist_update_log(buf);
    printf("%s\n", buf);   /* 同时保留命令行输出, 便于排障时看 stdout */

    if (hwnd != NULL) {
        HWND hDetail = GetDlgItem(hwnd, IDC_DETAIL);
        if (hDetail != NULL) {
            SetWindowTextA(hDetail, buf);
        }
    }
}

/* ---------- 进度刷新 ---------- */
void up_progress_set(HWND hwnd, up_stage_t stage, double frac, const char* detail)
{
    if (hwnd == NULL) return;

    const BOOL busy = stage != UP_STAGE_DONE && stage != UP_STAGE_FAILED && (frac < 0 || frac > 1);
    const int pct = stage == UP_STAGE_DONE ? 100 : stage == UP_STAGE_FAILED ? 0 : (int)(frac * 100 + 0.5);
    HWND hBar = GetDlgItem(hwnd, IDC_PROGRESS);
    if (hBar) {
        LONG_PTR style = GetWindowLongPtr(hBar, GWL_STYLE);
        SetWindowLongPtr(hBar, GWL_STYLE, busy ? style | PBS_MARQUEE : style & ~PBS_MARQUEE);
        SendMessage(hBar, PBM_SETMARQUEE, busy, 50);
        SendMessage(hBar, PBM_SETSTATE, stage == UP_STAGE_FAILED ? PBST_ERROR : PBST_NORMAL, 0);
        if (!busy) {
            SendMessage(hBar, PBM_SETRANGE32, 0, 100);
            SendMessage(hBar, PBM_SETPOS, pct, 0);
        }
    }
    char text[192];
    if (!busy && stage != UP_STAGE_FAILED)
        snprintf(text, sizeof(text), "%s (%d%%)", up_stage_text(stage), pct);
    else snprintf(text, sizeof(text), "%s", up_stage_text(stage));
    SetWindowTextA(GetDlgItem(hwnd, IDC_STAGE), text);

    if (detail != NULL) {
        HWND hDetail = GetDlgItem(hwnd, IDC_DETAIL);
        if (hDetail != NULL) {
            SetWindowTextA(hDetail, detail);
        }
    }

    /* 强制重绘, 避免窗口最小化时进度不更新 */
    UpdateWindow(hwnd);
}

/* ---------- 窗口过程 ---------- */
static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE: {
        INITCOMMONCONTROLSEX icc = {0};
        icc.dwSize = sizeof(icc);
        icc.dwICC = ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES;
        InitCommonControlsEx(&icc);

        HFONT hFont = (HFONT)GetStockObject(DEFAULT_GUI_FONT);

        CreateWindowExA(0, "STATIC", "", WS_CHILD | WS_VISIBLE,
                        20, 18, 400, 22, hwnd, (HMENU)(INT_PTR)IDC_STAGE,
                        GetModuleHandleA(NULL), NULL);
        HWND hStage = GetDlgItem(hwnd, IDC_STAGE);
        if (hStage) SendMessageA(hStage, WM_SETFONT, (WPARAM)hFont, TRUE);

        CreateWindowExA(0, PROGRESS_CLASS, "", WS_CHILD | WS_VISIBLE,
                        20, 46, 400, 20, hwnd, (HMENU)(INT_PTR)IDC_PROGRESS,
                        GetModuleHandleA(NULL), NULL);

        CreateWindowExA(0, "STATIC", "首次更新需要一点时间，请勿关闭本窗口",
                        WS_CHILD | WS_VISIBLE, 20, 74, 400, 20,
                        hwnd, (HMENU)(INT_PTR)-1, GetModuleHandleA(NULL), NULL);
        HWND hTip = GetDlgItem(hwnd, (INT)-1);
        if (hTip) SendMessageA(hTip, WM_SETFONT, (WPARAM)hFont, TRUE);

        CreateWindowExA(0, "STATIC", "", WS_CHILD | WS_VISIBLE,
                        20, 104, 400, 20, hwnd, (HMENU)(INT_PTR)IDC_DETAIL,
                        GetModuleHandleA(NULL), NULL);
        HWND hDetail = GetDlgItem(hwnd, IDC_DETAIL);
        if (hDetail) SendMessageA(hDetail, WM_SETFONT, (WPARAM)hFont, TRUE);

        CreateWindowExA(0, "BUTTON", "查看日志", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                        250, 136, 80, 26, hwnd, (HMENU)(INT_PTR)IDC_BTN_LOG,
                        GetModuleHandleA(NULL), NULL);
        CreateWindowExA(0, "BUTTON", "后台运行", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                        340, 136, 80, 26, hwnd, (HMENU)(INT_PTR)IDC_BTN_HIDE,
                        GetModuleHandleA(NULL), NULL);

        SendMessageA(GetDlgItem(hwnd, IDC_BTN_LOG), WM_SETFONT, (WPARAM)hFont, TRUE);
        SendMessageA(GetDlgItem(hwnd, IDC_BTN_HIDE), WM_SETFONT, (WPARAM)hFont, TRUE);

        up_progress_set(hwnd, UP_STAGE_WAIT_EXIT, -1.0, NULL);
        return 0;
    }

    case WM_COMMAND: {
        WORD id = LOWORD(wp);
        if (id == IDC_BTN_LOG) {
            up_progress_show_log(hwnd);
        } else if (id == IDC_BTN_HIDE) {
            /* 只是最小化, 不影响安装继续进行 */
            ShowWindow(hwnd, SW_MINIMIZE);
        }
        return 0;
    }

    case WM_CLOSE:
        /* 用户关窗口不中断更新, 只是隐藏 */
        ShowWindow(hwnd, SW_HIDE);
        return 0;

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

/* ---------- 创建 ---------- */
HWND up_progress_create(HWND parent)
{
    static const char* kClass = "qToxUpdateProgress";

    WNDCLASSW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.lpfnWndProc   = wnd_proc;
    wc.hInstance     = GetModuleHandleA(NULL);
    wc.hCursor       = LoadCursorA(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"qToxUpdateProgress";
    if (wc.hIcon = LoadIconA(NULL, IDI_APPLICATION), FALSE) { /* 忽略 */ }

    /* 类可能已注册过 (重复调用时) */
    if (RegisterClassW(&wc) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return NULL;
    }

    /* WS_EX_TOOLWINDOW: 不进任务栏, 但用户能从 alt-tab 切回来 */
    HWND hwnd = CreateWindowExA(WS_EX_TOOLWINDOW, kClass,
                                "qTox 正在更新", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
                                CW_USEDEFAULT, CW_USEDEFAULT, 460, 210,
                                parent, NULL, GetModuleHandleA(NULL), NULL);
    if (hwnd == NULL) return NULL;

    ShowWindow(hwnd, SW_SHOWNORMAL);
    UpdateWindow(hwnd);
    return hwnd;
}

/* ---------- 日志窗口 ---------- */
void up_progress_show_log(HWND parent)
{
    static const char* kLogClass = "qToxUpdateLog";
    static HWND hLogWnd = NULL;
    if (hLogWnd != NULL && IsWindow(hLogWnd)) {
        SetForegroundWindow(hLogWnd);
        return;
    }

    WNDCLASSW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.lpfnWndProc   = DefWindowProcW;
    wc.hInstance     = GetModuleHandleA(NULL);
    wc.hCursor       = LoadCursorA(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"qToxUpdateLog";
    RegisterClassW(&wc);   /* 失败也无妨, 只是不能再建第二个 */

    hLogWnd = CreateWindowExA(WS_EX_TOOLWINDOW, kLogClass,
                              "qTox 更新日志（可截图反馈）",
                              WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_VSCROLL,
                              CW_USEDEFAULT, CW_USEDEFAULT, 640, 420,
                              parent, NULL, GetModuleHandleA(NULL), NULL);
    if (hLogWnd == NULL) return;

    HWND hEdit = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", g_log,
                                 WS_CHILD | WS_VISIBLE | WS_VSCROLL |
                                 ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                                 0, 0, 620, 340, hLogWnd, (HMENU)(INT_PTR)1,
                                 GetModuleHandleA(NULL), NULL);
    if (hEdit) SendMessageA(hEdit, EM_SETSEL, -1, -1);

    CreateWindowExA(0, "BUTTON", "关闭", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                    540, 350, 70, 26, hLogWnd, (HMENU)(INT_PTR)2,
                    GetModuleHandleA(NULL), NULL);

    /* 首次打开时立即填充一次（打开后新增的日志由调用方再刷） */
    ShowWindow(hLogWnd, SW_SHOWNORMAL);
    UpdateWindow(hLogWnd);
}

void up_progress_pump(void)
{
    MSG message;
    while (PeekMessageW(&message, NULL, 0, 0, PM_REMOVE)) {
        if (message.message == WM_QUIT) continue;
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
}

/* ---------- 关闭 ---------- */
void up_progress_close(HWND hwnd, int delay_ms)
{
    if (hwnd == NULL) return;

    if (delay_ms > 0) {
        /* 保留调用方设置的成功或失败阶段，不能把安装失败改报完成。 */
        /* 让用户看清"完成"这个状态再消失 */
        MSG msg;
        DWORD start = GetTickCount();
        while (GetTickCount() - start < (DWORD)delay_ms) {
            while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_QUIT) return;
                TranslateMessage(&msg);
                DispatchMessageA(&msg);
            }
            Sleep(20);
        }
    }
    DestroyWindow(hwnd);
}
