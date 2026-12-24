/* SPDX-License-Identifier: GPL-3.0-or-later */
#define main updater_main
#include "../../src/updater/updater.c"
#undef main
#include <assert.h>
int main(int argc, char** argv)
{
    assert(up_unicode_arguments(&argc, &argv));
    for (int i = 1; i + 1 < argc; ++i) {
        if (strcmp(argv[i], "--update-ready-file") == 0) {
            if (getenv("QTOX_TEST_NO_READY")) return 9;
            HANDLE ready = up_CreateFile(argv[i + 1], GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
            DWORD written = 0;
            if (ready == INVALID_HANDLE_VALUE) return 8;
            WriteFile(ready, "ready\n", 6, &written, NULL);
            CloseHandle(ready);
            Sleep(2000);
            return 0;
        }
    }
    char self[MAX_PATH];
    assert(up_GetModuleFileName(NULL, self, MAX_PATH));
    assert(verify_and_start(NULL, self) == 0);
    SetEnvironmentVariableA("QTOX_TEST_NO_READY", "1");
    assert(verify_and_start(NULL, self) != 0);
    assert(verify_and_start(NULL, "Z:\\nonexistent\\qtox.exe") != 0);
    return 0;
}
