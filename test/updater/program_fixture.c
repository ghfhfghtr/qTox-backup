/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/updater/windowsutf8.h"
#ifndef FIXTURE_LABEL
#define FIXTURE_LABEL "fixture"
#endif
int main(int argc, char** argv)
{
    if (!up_unicode_arguments(&argc, &argv)) return 8;
    for (int i = 1; i + 1 < argc; ++i) {
        if (strcmp(argv[i], "--update-ready-file") == 0) {
#ifdef FIXTURE_FAIL
            return 9;
#else
            HANDLE file = up_CreateFile(argv[i+1], GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
            if (file == INVALID_HANDLE_VALUE) return 8;
            const char text[] = "ready\n" FIXTURE_LABEL;
            DWORD written = 0;
            WriteFile(file, text, sizeof(text)-1, &written, NULL);
            CloseHandle(file);
            Sleep(1500);
            return 0;
#endif
        }
    }
    return 0;
}
