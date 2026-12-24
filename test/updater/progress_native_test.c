/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "../../src/updater/updateprogress.h"
#include <commctrl.h>
#include <assert.h>
#include <wchar.h>
int main(void)
{
    HWND window = up_progress_create(NULL);
    assert(window);
    ShowWindow(window, SW_HIDE);
    HWND bar = GetDlgItem(window, 1001);
    HWND label = GetDlgItem(window, 1002);
    wchar_t text[256];
    up_progress_set(window, UP_STAGE_INSTALLING, -1, NULL);
    assert(GetWindowLongPtr(bar, GWL_STYLE) & PBS_MARQUEE);
    GetWindowTextW(label, text, 256);
    assert(wcschr(text, L'%') == NULL);
    up_progress_set(window, UP_STAGE_VERIFY, .37, NULL);
    assert(!(GetWindowLongPtr(bar, GWL_STYLE) & PBS_MARQUEE));
    assert(SendMessage(bar, PBM_GETPOS, 0, 0) == 37);
    up_progress_set(window, UP_STAGE_STARTING, -1, NULL);
    GetWindowTextW(label, text, 256);
    assert(wcschr(text, L'%') == NULL);
    up_progress_set(window, UP_STAGE_FAILED, -1, NULL);
    assert(SendMessage(bar, PBM_GETPOS, 0, 0) == 0);
    GetWindowTextW(label, text, 256);
    assert(wcschr(text, L'%') == NULL);
    up_progress_set(window, UP_STAGE_DONE, 1, NULL);
    assert(SendMessage(bar, PBM_GETPOS, 0, 0) == 100);
    up_progress_close(window, 0);
    return 0;
}
