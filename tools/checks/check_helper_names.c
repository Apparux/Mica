/* Stands in for Mica.exe in check_helper_names.ps1, which runs it under that name in folders of its own.
 * path <mode>: the file helper_exe gives, then this program's (app_exe). hold: stay a while, as a helper does. */
#include "core/common.h"

const WCHAR *const *g_tr = NULL;

static void line(const WCHAR *text)
{
    char out[MAX_PATH * 3 + 2];
    int n = WideCharToMultiByte(CP_UTF8, 0, text, -1, out, sizeof out - 2, NULL, NULL);
    if (n <= 0)
        return;
    out[n - 1] = '\r';
    out[n] = '\n';
    DWORD written;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), out, (DWORD)n + 1, &written, NULL);
}

int wmain(int argc, WCHAR **argv)
{
    if (argc == 2 && arg_eq(argv[1], L"hold")) {
        Sleep(20000);
        return 0;
    }
    WCHAR exe[MAX_PATH], app[MAX_PATH];
    if (argc != 3 || !arg_eq(argv[1], L"path") || !helper_exe(argv[2], exe, MAX_PATH) || !app_exe(app, MAX_PATH))
        return 1;
    line(exe);
    line(app);
    return 0;
}
