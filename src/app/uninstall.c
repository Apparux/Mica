/* `Mica.exe --uninstall [/S]`: removes exactly what the installer and the app
 * created, by name: the Start menu folder, the Startup shortcut, the HKCU uninstall
 * entry, the program files and the INI files next to this exe. Never deletes anything
 * recursively; the folder itself is only removed when it is empty. The running exe is
 * deleted by a small hidden cmd.exe after this process exits. */
#include "ocr/ocr.h"
#include "core/common.h"
#include "core/install.h"
#include "core/lang.h"
#include "overlay/ov_history.h"
#include "settings/settings.h"
#include "translate/translate.h"
#include "translate/translate_offline.h"
#include <shlobj.h>

typedef HRESULT(WINAPI *PFN_SHGetFolderPathW)(HWND, int, HANDLE, DWORD, LPWSTR);

static bool join(WCHAR *out, const WCHAR *a, const WCHAR *b)
{
    if (lstrlenW(a) + lstrlenW(b) + 2 > MAX_PATH)
        return false;
    wsprintfW(out, L"%s\\%s", a, b);
    return true;
}

static bool special(PFN_SHGetFolderPathW get, int csidl, const WCHAR *name, WCHAR *out)
{
    WCHAR base[MAX_PATH];
    return get && SUCCEEDED(get(NULL, csidl, NULL, 0, base)) && join(out, base, name);
}

static void wait_end(HANDLE p)
{
    if (p) {
        WaitForSingleObject(p, 5000);
        CloseHandle(p);
    }
}

/* Close a Mica window (and with it its process) and wait for the process to end,
 * so its exe is no longer in use. One that runs as administrator never gets WM_CLOSE
 * from here: its background process is sent the `quit` command of Mica.com instead,
 * which it lets in, and closes its helper windows itself. Such a helper's process is
 * returned, to be waited for after that. */
static HANDLE close_wait(HWND w, bool daemon)
{
    if (!w)
        return NULL;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    HANDLE h = pid ? OpenProcess(SYNCHRONIZE, FALSE, pid) : NULL;
    if (!ipc_close(w)) {
        if (!daemon)
            return h;
        static const WCHAR quit[] = L"\x1F" L"quit"; /* no folder, then the command */
        COPYDATASTRUCT cd = {IPC_REQ, sizeof quit, (void *)quit};
        SendMessageTimeoutW(w, WM_COPYDATA, 0, (LPARAM)&cd, SMTO_ABORTIFHUNG, 5000, NULL);
    }
    wait_end(h);
    return NULL;
}

static BOOL CALLBACK close_translation(HWND window, LPARAM param)
{
    WCHAR name[64];
    GetClassNameW(window, name, COUNTOF(name));
    if (!lstrcmpW(name, TRANSLATE_CLASS))
        wait_end(close_wait(window, false));
    return TRUE;
}

void install_arp_remove(void)
{
    typedef LSTATUS(WINAPI *PFN_RegDeleteKeyW)(HKEY, LPCWSTR);
    HMODULE adv = LoadLibraryW(L"advapi32.dll");
    if (!adv)
        return;
    PFN_RegDeleteKeyW reg_del = (PFN_RegDeleteKeyW)(void *)GetProcAddress(adv, "RegDeleteKeyW");
    if (reg_del)
        reg_del(HKEY_CURRENT_USER, UNINSTALL_REG_KEY);
    FreeLibrary(adv);
}

static void uninstall_perform(const WCHAR *dir)
{
    WCHAR p[MAX_PATH], q[MAX_PATH];

    /* the helper windows first (they could write the settings file again), then the
     * background process and its pins */
    HANDLE list = close_wait(ipc_find_dialog(SHORTCUTS_MARK), false);
    HANDLE prefs = close_wait(ipc_find_dialog(SETTINGS_MARK), false);
    close_wait(FindWindowW(DAEMON_CLASS, NULL), true);
    wait_end(list);
    wait_end(prefs);
    EnumWindows(close_translation, 0);

    HMODULE sh = LoadLibraryW(L"shell32.dll");
    PFN_SHGetFolderPathW get = sh ? (PFN_SHGetFolderPathW)(void *)GetProcAddress(sh, "SHGetFolderPathW") : NULL;
    if (special(get, CSIDL_PROGRAMS, MENU_FOLDER, p)) {
        if (join(q, p, MENU_APP_LNK))
            DeleteFileW(q);
        for (int i = 0; i < LG_COUNT; i++) { /* named in the language it was installed in */
            WCHAR name[UNINSTALL_LNK_MAX];
            uninstall_lnk(i, name);
            if (join(q, p, name))
                DeleteFileW(q);
        }
        RemoveDirectoryW(p); /* only succeeds when empty */
    }
    if (special(get, CSIDL_STARTUP, STARTUP_LNK, p))
        DeleteFileW(p);
    if (sh)
        FreeLibrary(sh);
    install_arp_remove();

    for (int i = 0; i < 20 && !ocr_remove(); i++) /* the text recognition module; its helper may take a moment to leave */
        Sleep(100);
    tr_offline_remove();
    Config cfg; /* past captures are whole screens: not left in the pictures folder, which only the settings tell */
    config_load(&cfg);
    ov_history_clear(cfg.save_dir);
    static const WCHAR *files[] = {L"Mica.com", L"Mica.ini", L"translate.ini", L"Mica.exe.new", L"Mica.com.new"};
    for (int i = 0; i < COUNTOF(files); i++)
        if (join(p, dir, files[i]))
            DeleteFileW(p);
    const WCHAR *name;
    for (int i = 0; (name = helper_exe_name(i)); i++) /* other names of Mica.exe; its helpers may still be leaving */
        if (join(p, dir, name))
            for (int k = 0; k < 20 && !DeleteFileW(p) && GetLastError() != ERROR_FILE_NOT_FOUND; k++)
                Sleep(100);
    WIN32_FIND_DATAW fd; /* Mica.exe.old, Mica.com.old, Mica.exe.<n>.old */
    HANDLE fh = join(q, dir, L"Mica.*.old") ? FindFirstFileW(q, &fd) : INVALID_HANDLE_VALUE;
    if (fh != INVALID_HANDLE_VALUE) {
        do
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && join(p, dir, fd.cFileName))
                DeleteFileW(p);
        while (FindNextFileW(fh, &fd));
        FindClose(fh);
    }
}

static void uninstall_perform_cb(void *ctx)
{
    uninstall_perform((const WCHAR *)ctx);
}

int uninstall_main(bool silent)
{
    WCHAR exe[MAX_PATH], dir[MAX_PATH];
    if (!app_exe(exe, MAX_PATH))
        return EXIT_FAIL;
    lstrcpyW(dir, exe);
    WCHAR *sl = wcsrchr(dir, L'\\');
    if (!sl)
        return EXIT_FAIL;
    *sl = 0;

    if (silent) {
        uninstall_perform(dir);
    } else {
        Config cfg;
        config_load(&cfg);
        if (!uninstall_ui_run(cfg.theme, dir, uninstall_perform_cb, dir))
            return EXIT_FAIL;
    }

    /* This exe is still running: let a hidden cmd.exe delete it (and the then empty
     * folder) once we have exited. rmdir without /s never removes a non-empty folder. */
    WCHAR sys[MAX_PATH], cmd[3 * MAX_PATH + 96];
    if (GetSystemDirectoryW(sys, MAX_PATH)) {
        wsprintfW(cmd, L"\"%s\\cmd.exe\" /d /c ping -n 3 127.0.0.1 >nul & del /f /q \"%s\" & rmdir \"%s\"", sys, exe, dir);
        STARTUPINFOW si = {sizeof si};
        PROCESS_INFORMATION pi;
        /* in System32: not the folder it removes, and where cmd.exe looks for ping first */
        if (CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, sys, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
    }
    return EXIT_OK;
}
