/* Isolated test for HKCU ARP uninstall registration, lookup, and removal.
 * Compiled with -DMICA_ARP_TEST_KEY so the real Uninstall\Mica key is untouched. */
#include "core/common.h"
#include "core/config.h"
#include "core/install.h"
#include "ocr/ocr.h"
#include "overlay/ov_history.h"
#include "translate/translate_offline.h"

const WCHAR *const *g_tr = NULL;
void lang_init(const WCHAR *ini) { (void)ini; }
const WCHAR *lang_text(int lang, int s) { (void)lang; (void)s; return L""; }
INT_PTR lang_dialog_box(HINSTANCE inst, int id, HWND owner, DLGPROC proc)
{
    (void)inst;
    (void)id;
    (void)owner;
    (void)proc;
    return 0;
}
HWND ipc_find_dialog(const WCHAR *mark) { (void)mark; return NULL; }
bool ipc_close(HWND w) { (void)w; return false; }
bool ocr_remove(void) { return true; }
void tr_offline_remove(void) {}
bool config_load(Config *c) { (void)c; return false; }
void ov_history_clear(const WCHAR *save_dir) { (void)save_dir; }
bool uninstall_ui_run(int theme, const WCHAR *dir, void (*on_uninstall)(void *ctx), void *ctx)
{
    (void)theme;
    (void)dir;
    (void)on_uninstall;
    (void)ctx;
    return false;
}

static int g_checks, g_failures;

static void check(bool ok, const char *msg)
{
    ++g_checks;
    if (!ok) {
        char buf[256];
        DWORD n;
        int len = wsprintfA(buf, "FAIL: %s\r\n", msg);
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), buf, (DWORD)len, &n, NULL);
        ++g_failures;
    }
}

static bool reg_eq_sz(HKEY hk, const WCHAR *name, const WCHAR *want)
{
    WCHAR buf[MAX_PATH + 64];
    DWORD type = 0, cb = sizeof buf;
    if (RegQueryValueExW(hk, name, NULL, &type, (BYTE *)buf, &cb) != ERROR_SUCCESS)
        return false;
    return type == REG_SZ && lstrcmpW(buf, want) == 0;
}

static bool reg_eq_dword(HKEY hk, const WCHAR *name, DWORD want)
{
    DWORD val = 0, type = 0, cb = sizeof val;
    if (RegQueryValueExW(hk, name, NULL, &type, (BYTE *)&val, &cb) != ERROR_SUCCESS)
        return false;
    return type == REG_DWORD && cb == sizeof val && val == want;
}

#ifdef CHECK_SETUP_FILES
/* What the installer unpacks is the program that was built, byte for byte. */
static void check_setup_file(int i, const WCHAR *path)
{
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    DWORD want = f != INVALID_HANDLE_VALUE ? GetFileSize(f, NULL) : 0, got = 0, size = 0;
    uint8_t *built = want ? mem_alloc(want) : NULL, *out = setup_file(i, &size);
    check(built && ReadFile(f, built, want, &got, NULL) && got == want, "read the built program");
    check(out && size == want, "the installer unpacks a program of the built size");
    check(built && out && size == want && !memcmp(built, out, size), "the unpacked program is the built one");
    mem_free(built);
    mem_free(out);
    if (f != INVALID_HANDLE_VALUE)
        CloseHandle(f);
}
#endif

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmdline, int show)
{
    (void)inst;
    (void)prev;
    (void)cmdline;
    (void)show;

    WCHAR dir[MAX_PATH], exe[MAX_PATH], out[MAX_PATH];
    DWORD n = GetFullPathNameW(L"build\\install-pkg-check\\fake mica", MAX_PATH, dir, NULL);
    check(n > 0 && n < MAX_PATH - 16, "resolve isolated fake install directory");
    CreateDirectoryW(L"build", NULL);
    CreateDirectoryW(L"build\\install-pkg-check", NULL);
    CreateDirectoryW(dir, NULL);

    wsprintfW(exe, L"%s\\Mica.exe", dir);
    DeleteFileW(exe);
    install_arp_remove();

    check(install_arp_write(dir, exe, 1549u), "install_arp_write succeeds");

    HKEY hk = NULL;
    check(RegOpenKeyExW(HKEY_CURRENT_USER, UNINSTALL_REG_KEY, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &hk) == ERROR_SUCCESS,
          "open written ARP key");
    if (hk) {
        WCHAR icon[MAX_PATH + 8], cmd[MAX_PATH + 32], quiet[MAX_PATH + 32], date[16];
        wsprintfW(icon, L"%s,0", exe);
        wsprintfW(cmd, L"\"%s\" --uninstall", exe);
        wsprintfW(quiet, L"\"%s\" --uninstall /S", exe);

        check(reg_eq_sz(hk, L"DisplayName", L"Mica"), "DisplayName matches");
        check(reg_eq_sz(hk, L"DisplayVersion", MICA_VERSION), "DisplayVersion matches MICA_VERSION");
        check(reg_eq_sz(hk, L"Publisher", INSTALL_PUBLISHER), "Publisher matches");
        check(reg_eq_sz(hk, L"DisplayIcon", icon), "DisplayIcon matches");
        check(reg_eq_sz(hk, L"InstallLocation", dir), "InstallLocation matches");
        check(reg_eq_sz(hk, L"UninstallString", cmd), "UninstallString quotes exe path with space");
        check(reg_eq_sz(hk, L"QuietUninstallString", quiet), "QuietUninstallString quotes exe path with /S");
        check(reg_eq_sz(hk, L"URLInfoAbout", INSTALL_URL_ABOUT), "URLInfoAbout matches");
        check(reg_eq_sz(hk, L"HelpLink", INSTALL_URL_HELP), "HelpLink matches");
        check(reg_eq_sz(hk, L"URLUpdateInfo", INSTALL_URL_UPDATES), "URLUpdateInfo matches");

        DWORD dtype = 0, dcb = sizeof date;
        bool date_ok = RegQueryValueExW(hk, L"InstallDate", NULL, &dtype, (BYTE *)date, &dcb) == ERROR_SUCCESS &&
                       dtype == REG_SZ && lstrlenW(date) == 8;
        for (int i = 0; date_ok && i < 8; i++)
            if (date[i] < L'0' || date[i] > L'9')
                date_ok = false;
        check(date_ok, "InstallDate is YYYYMMDD");
        check(reg_eq_dword(hk, L"EstimatedSize", 1549u), "EstimatedSize matches");
        check(reg_eq_dword(hk, L"NoModify", 1u), "NoModify is 1");
        check(reg_eq_dword(hk, L"NoRepair", 1u), "NoRepair is 1");
        RegCloseKey(hk);
    }

    out[0] = 0;
    check(!install_arp_dir(out), "install_arp_dir rejects directory without Mica.exe");

    HANDLE f = CreateFileW(exe, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    check(f != INVALID_HANDLE_VALUE, "create dummy Mica.exe");
    if (f != INVALID_HANDLE_VALUE)
        CloseHandle(f);

    out[0] = 0;
    check(install_arp_dir(out) && lstrcmpW(out, dir) == 0, "install_arp_dir resolves existing Mica.exe");

    if (RegOpenKeyExW(HKEY_CURRENT_USER, UNINSTALL_REG_KEY, 0, KEY_SET_VALUE, &hk) == ERROR_SUCCESS) {
        WCHAR slash_dir[MAX_PATH + 2];
        wsprintfW(slash_dir, L"%s\\", dir);
        RegSetValueExW(hk, L"InstallLocation", 0, REG_SZ, (const BYTE *)slash_dir,
                       (DWORD)(lstrlenW(slash_dir) + 1) * sizeof(WCHAR));
        RegCloseKey(hk);
    }
    out[0] = 0;
    check(install_arp_dir(out) && lstrcmpW(out, dir) == 0, "install_arp_dir strips trailing slash");

    install_arp_remove();
    hk = NULL;
    check(RegOpenKeyExW(HKEY_CURRENT_USER, UNINSTALL_REG_KEY, 0, KEY_QUERY_VALUE, &hk) == ERROR_FILE_NOT_FOUND,
          "install_arp_remove deletes test key");
    if (hk)
        RegCloseKey(hk);
    check(!install_arp_dir(out), "install_arp_dir returns false after removal");

    DeleteFileW(exe);

#ifdef CHECK_SETUP_FILES
    check_setup_file(0, L"build\\Mica.exe");
    check_setup_file(1, L"build\\Mica.com");
#endif

    char summary[128];
    DWORD written;
    int len = wsprintfA(summary, "%d checks, %d failures\r\n", g_checks, g_failures);
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), summary, (DWORD)len, &written, NULL);
    return g_failures ? 1 : 0;
}
