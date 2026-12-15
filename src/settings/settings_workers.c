/* Background worker flows (updates, OCR module) and AI Agent CLI/skill management. */
#include "settings/settings_internal.h"
#include "ocr/ocr.h"
#include "net/update.h"
#include <shlobj.h>

/* ---- update page: check, download, install (each step on a worker thread) ---------- */

static UpdateResult g_upd;

void pref_upd_status(const WCHAR *t)
{
    HWND u = g_pref.page[PG_ABOUT];
    if (!u)
        return;
    SetDlgItemTextW(u, IDC_U_STATUS, t);
    g_pref.page_width[PG_ABOUT] = 0;
    pref_layout_pages();
}

static void upd_buttons(bool check, bool install)
{
    HWND u = g_pref.page[PG_ABOUT], f = GetFocus();
    if ((!check && f == GetDlgItem(u, IDC_U_CHECK)) || (!install && f == GetDlgItem(u, IDC_U_INSTALL)))
        SendMessageW(g_pref.dlg, WM_NEXTDLGCTL, (WPARAM)GetDlgItem(u, IDC_U_AUTO), TRUE); /* keep Esc/Tab working */
    EnableWindow(GetDlgItem(u, IDC_U_CHECK), check);
    ShowWindow(GetDlgItem(u, IDC_U_INSTALL), install ? SW_SHOW : SW_HIDE);
    EnableWindow(GetDlgItem(u, IDC_U_INSTALL), install);
}

static bool upd_run(LPTHREAD_START_ROUTINE fn)
{
    HANDLE t = CreateThread(NULL, 0, fn, NULL, 0, NULL);
    if (!t)
        return false;
    CloseHandle(t);
    g_pref.busy = true;
    return true;
}

static DWORD WINAPI check_thread(void *p)
{
    (void)p;
    update_check(&g_upd);
    PostMessageW(g_pref.dlg, WM_APP_UPD_CHECKED, (WPARAM)g_upd.state, 0);
    return 0;
}

void pref_upd_check(void)
{
    if (g_pref.busy)
        return;
    upd_buttons(false, false);
    pref_upd_status(T(U_CHECKING));
    if (!upd_run(check_thread)) {
        g_pref.update_install_auto = false;
        pref_upd_status(T(U_CHECK_FAILED));
        upd_buttons(true, false);
    }
}

void pref_upd_checked(int state)
{
    g_pref.busy = false;
    bool install_now = g_pref.update_install_auto;
    g_pref.update_install_auto = false;
    WCHAR t[96];
    switch (state) {
    case UPD_NEWER:
        lstrcpynW(g_pref.tag, g_upd.tag, COUNTOF(g_pref.tag));
        wsprintfW(t, T(U_NEWER), g_pref.tag);
        pref_upd_status(t);
        upd_buttons(true, true);
        if (install_now)
            pref_upd_install();
        return;
    case UPD_LATEST:
        pref_upd_status(T(U_LATEST));
        break;
    case UPD_NONE:
        pref_upd_status(T(U_NONE));
        break;
    default:
        pref_upd_status(T(U_NET_FAILED));
        break;
    }
    upd_buttons(true, false);
}

static void fetch_progress(int pct, void *ctx)
{
    static int last = -2;
    (void)ctx;
    if (pct != last) {
        last = pct;
        PostMessageW(g_pref.dlg, WM_APP_UPD_PROGRESS, (WPARAM)pct, 0);
    }
}

static DWORD WINAPI fetch_thread(void *p)
{
    (void)p;
    bool ok = g_pref.portable
                  ? update_download_portable(g_pref.tag, ocr_packed(), g_pref.setup, COUNTOF(g_pref.setup), fetch_progress, NULL)
                  : update_download(g_pref.tag, g_pref.setup, COUNTOF(g_pref.setup), fetch_progress, NULL);
    PostMessageW(g_pref.dlg, WM_APP_UPD_FETCHED, ok, 0);
    return 0;
}

/* The installer (/update) closes the background process, swaps the files (a running
 * exe like this one is moved aside) and starts Mica again. */
static DWORD WINAPI install_thread(void *proc)
{
    DWORD code = 1;
    WaitForSingleObject((HANDLE)proc, 120000);
    if (!GetExitCodeProcess((HANDLE)proc, &code) || code == STILL_ACTIVE)
        code = 1;
    CloseHandle((HANDLE)proc);
    PostMessageW(g_pref.dlg, WM_APP_UPD_DONE, code, 0);
    return 0;
}

static DWORD WINAPI portable_install_thread(void *p)
{
    (void)p;
    bool ok = update_apply_portable(g_pref.setup, true);
    PostMessageW(g_pref.dlg, WM_APP_UPD_DONE, ok ? 0 : 1, 0);
    return 0;
}

/* Number of pins on screen; updating restarts Mica, which closes them. */
static int daemon_pins(void)
{
    HWND d = pref_ipc_find();
    int n = 0;
    if (d) {
        WCHAR *argv[2] = {L"status", L"--json"};
        Str r = {0};
        const WCHAR *p = ipc_call(d, 2, argv, &r) == 0 && r.p ? wcsstr(r.p, L"\"pins\":") : NULL;
        if (p)
            for (p += 7; *p >= L'0' && *p <= L'9' && n < 100000; p++)
                n = n * 10 + (*p - L'0');
        str_free(&r);
    }
    return n;
}

void pref_upd_install(void)
{
    if (g_pref.busy || !g_pref.tag[0])
        return;
    if (daemon_pins() > 0 && pref_alert(T(U_CONFIRM), true) != IDOK)
        return;
    upd_buttons(false, false);
    pref_upd_status(T(U_DOWNLOADING));
    if (!upd_run(fetch_thread)) {
        pref_upd_status(T(U_DOWNLOAD_FAILED));
        upd_buttons(true, true);
    }
}

void pref_upd_fetched(bool ok)
{
    if (!ok) {
        g_pref.busy = false;
        pref_upd_status(T(U_DOWNLOAD_FAILED));
        upd_buttons(true, true);
        return;
    }
    pref_upd_status(T(U_INSTALLING));
    HANDLE t = NULL;
    g_pref.installing = true;
    if (g_pref.portable) {
        t = CreateThread(NULL, 0, portable_install_thread, NULL, 0, NULL);
        if (t)
            CloseHandle(t);
    } else {
        Str cmd = {0};
        update_setup_cmd(&cmd, g_pref.setup);
        STARTUPINFOW si = {sizeof si};
        PROCESS_INFORMATION pi;
        if (cmd.p && CreateProcessW(g_pref.setup, cmd.p, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
            CloseHandle(pi.hThread);
            t = CreateThread(NULL, 0, install_thread, pi.hProcess, 0, NULL);
            if (t)
                CloseHandle(t);
            else
                CloseHandle(pi.hProcess);
        }
        str_free(&cmd);
    }
    if (!t) {
        g_pref.busy = g_pref.installing = false;
        DeleteFileW(g_pref.setup);
        pref_upd_status(T(U_INSTALL_FAILED));
        upd_buttons(true, true);
    }
}

void pref_upd_done(DWORD code)
{
    g_pref.busy = g_pref.installing = false;
    if (!g_pref.portable || code != 0)
        DeleteFileW(g_pref.setup);
    if (code == 0) {
        g_pref.relaunch = true;
        ui_dropdown_close();
        EndDialog(g_pref.dlg, 0);
        return;
    }
    pref_upd_status(T(U_INSTALL_FAILED));
    upd_buttons(true, true);
}

/* ---- text recognition page: the optional module, downloaded on a worker thread ------ */

void pref_ocr_show(void)
{
    HWND o = g_pref.page[PG_OCR], f = GetFocus();
    bool packed = !ocr_installed() && ocr_packed(); /* in the program itself, unpacked when first used */
    bool there = ocr_installed() || packed;
    WCHAR t[160];
    if (there)
        wsprintfW(t, T(O_STATE_OK), ocr_size_mb());
    else
        lstrcpynW(t, T(O_STATE_NONE), COUNTOF(t));
    lstrcpynW(g_pref.ocr_state, t, COUNTOF(g_pref.ocr_state));
    SetDlgItemTextW(o, IDC_O_STATE, t);
    SetDlgItemTextW(o, IDC_O_INSTALL, (g_pref.ocr_busy && !g_pref.small_download) ? T(O_CANCEL_BTN) : T(O_INSTALL_BTN));
    SetDlgItemTextW(o, IDC_O_MODEL,
                    (g_pref.ocr_busy && g_pref.small_download) ? T(O_CANCEL_BTN)
                    : !ocr_small_installed()                   ? T(O_SMALL_INSTALL)
                    : g_pref.cfg.ocr_small                     ? T(O_TINY_USE)
                                                               : T(O_SMALL_USE));
    bool install = !g_pref.portable && (g_pref.ocr_busy ? !g_pref.ocr_cancel : !there);
    bool remove = !g_pref.portable && !g_pref.ocr_busy && there && !packed;
    if ((!install && f == GetDlgItem(o, IDC_O_INSTALL)) || (!remove && f == GetDlgItem(o, IDC_O_REMOVE)))
        if (g_pref.nav[PG_OCR])
            SendMessageW(g_pref.dlg, WM_NEXTDLGCTL, (WPARAM)g_pref.nav[PG_OCR], TRUE); /* keep Esc/Tab working */
    EnableWindow(GetDlgItem(o, IDC_O_INSTALL), install);
    EnableWindow(GetDlgItem(o, IDC_O_REMOVE), remove);
    EnableWindow(GetDlgItem(o, IDC_O_MODEL), !g_pref.ocr_busy || (g_pref.small_download && !g_pref.ocr_cancel));
    EnableWindow(GetDlgItem(o, IDC_O_SMALL_REMOVE), !g_pref.ocr_busy && ocr_small_installed());
    if (g_pref.small_download && g_pref.ocr_busy) EnableWindow(GetDlgItem(o, IDC_O_INSTALL), FALSE);
    ShowWindow(GetDlgItem(o, IDC_O_BAR), g_pref.ocr_busy ? SW_SHOW : SW_HIDE);
    g_pref.page_width[PG_OCR] = 0;
    pref_layout_pages();
}

static void ocr_progress(int pct, void *ctx)
{
    (void)ctx;
    PostMessageW(g_pref.dlg, WM_APP_OCR_PROGRESS, (WPARAM)pct, 0);
}

static DWORD WINAPI ocr_thread(void *p)
{
    int r = p ? ocr_small_get(&g_pref.ocr_cancel, ocr_progress, NULL) : ocr_get(&g_pref.ocr_cancel, ocr_progress, NULL);
    PostMessageW(g_pref.dlg, WM_APP_OCR_DONE, (WPARAM)r, 0);
    return 0;
}

void pref_ocr_install(bool small)
{
    if (g_pref.ocr_busy) { /* the button says Cancel now */
        InterlockedExchange(&g_pref.ocr_cancel, 1);
        pref_ocr_show();
        return;
    }
    if (!small && (g_pref.portable || ocr_installed()))
        return;
    g_pref.ocr_cancel = 0;
    g_pref.small_download = small;
    HANDLE t = CreateThread(NULL, 0, ocr_thread, (void *)(UINT_PTR)small, 0, NULL);
    if (!t)
        return;
    CloseHandle(t);
    g_pref.ocr_busy = true;
    SendDlgItemMessageW(g_pref.page[PG_OCR], IDC_O_BAR, PBM_SETPOS, 0, 0);
    SetDlgItemTextW(g_pref.page[PG_OCR], IDC_O_STATUS, T(U_DOWNLOADING));
    pref_ocr_show();
}

void pref_ocr_done(int result)
{
    g_pref.ocr_busy = false;
    g_pref.ocr_cancel = 0;
    if (g_pref.small_download && result == OCR_GET_OK) {
        g_pref.cfg.ocr_small = true;
        if (!pref_apply()) result = OCR_GET_WRITE;
    }
    g_pref.small_download = false;
    SetDlgItemTextW(g_pref.page[PG_OCR], IDC_O_STATUS,
                    result == OCR_GET_NET ? T(U_DOWNLOAD_FAILED) : result == OCR_GET_CHECK ? T(O_CHECK_FAILED)
                    : result == OCR_GET_WRITE ? T(O_WRITE_FAILED) : L"");
    pref_ocr_show();
    if (result == OCR_GET_OK)
        pref_notify_daemon(SETTINGS_RELOAD, false); /* its toolbar gets the text buttons */
}

void pref_ensure_ini(WCHAR *path)
{
    config_path(path, MAX_PATH);
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES)
        config_save(&g_pref.cfg);
}

/* ---- AI Agent CLI PATH & bundled SKILL.md management ---- */

const PrefAgentSkill kPrefAgentSkills[PREF_AGENT_SKILL_COUNT] = {
    {L".agents", L".agents\\skills\\mica"},
    {L"Claude Code", L".claude\\skills\\mica"},
    {L"Cursor", L".cursor\\skills\\mica"},
    {L"Antigravity (agy)", L".gemini\\config\\skills\\mica"},
    {L"Codex", L".codex\\skills\\mica"},
    {L"Grok", L".grok\\skills\\mica"},
};

#ifndef PREF_TEST
bool pref_agent_home_dir(WCHAR *out, int cap)
{
    DWORD n = GetEnvironmentVariableW(L"USERPROFILE", out, (DWORD)cap);
    if (n && n < (DWORD)cap)
        return true;
    if (g_pref.folder && SUCCEEDED(g_pref.folder(NULL, CSIDL_PROFILE, NULL, 0, out)) && out[0])
        return true;
    return false;
}
#endif

static bool agent_ensure_dirs(const WCHAR *dir)
{
    WCHAR tmp[MAX_PATH * 2];
    int len = lstrlenW(dir);
    if (len <= 0 || len >= COUNTOF(tmp))
        return false;
    lstrcpynW(tmp, dir, COUNTOF(tmp));
    int i = 0;
    if (tmp[0] && tmp[1] == L':' && (tmp[2] == L'\\' || tmp[2] == L'/'))
        i = 3;
    else if (tmp[0] == L'\\' && tmp[1] == L'\\')
        i = 2;
    for (; tmp[i]; i++) {
        if (tmp[i] == L'\\' || tmp[i] == L'/') {
            WCHAR sep = tmp[i];
            tmp[i] = 0;
            if (tmp[0])
                CreateDirectoryW(tmp, NULL);
            tmp[i] = sep;
        }
    }
    CreateDirectoryW(tmp, NULL);
    DWORD attr = GetFileAttributesW(tmp);
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

static bool agent_skill_paths(int idx, WCHAR *dir_out, int dir_cap, WCHAR *file_out, int file_cap)
{
    if (idx < 0 || idx >= COUNTOF(kPrefAgentSkills))
        return false;
    WCHAR home[MAX_PATH];
    if (!pref_agent_home_dir(home, COUNTOF(home)))
        return false;
    int hlen = lstrlenW(home);
    while (hlen > 0 && (home[hlen - 1] == L'\\' || home[hlen - 1] == L'/'))
        home[--hlen] = 0;
    if (hlen + lstrlenW(kPrefAgentSkills[idx].rel_dir) + 12 >= dir_cap ||
        hlen + lstrlenW(kPrefAgentSkills[idx].rel_dir) + 12 >= file_cap)
        return false;
    wsprintfW(dir_out, L"%s\\%s", home, kPrefAgentSkills[idx].rel_dir);
    wsprintfW(file_out, L"%s\\SKILL.md", dir_out);
    return true;
}

bool pref_agent_skill_installed(int idx)
{
    WCHAR dir[MAX_PATH * 2], file[MAX_PATH * 2];
    if (!agent_skill_paths(idx, dir, COUNTOF(dir), file, COUNTOF(file)))
        return false;
    DWORD attr = GetFileAttributesW(file);
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

bool pref_agent_skill_set(int idx, bool install, WCHAR *file_out, int file_cap)
{
    WCHAR dir[MAX_PATH * 2], file[MAX_PATH * 2];
    if (!agent_skill_paths(idx, dir, COUNTOF(dir), file, COUNTOF(file)))
        return false;
    if (file_out && file_cap > 0)
        lstrcpynW(file_out, file, file_cap);
    if (!install) {
        DWORD attr = GetFileAttributesW(file);
        if (attr != INVALID_FILE_ATTRIBUTES && !DeleteFileW(file))
            return false;
        RemoveDirectoryW(dir);
        return true;
    }
    HRSRC rs = FindResourceW(g_pref.inst, MAKEINTRESOURCEW(IDR_AGENT_SKILL), RT_RCDATA);
    HGLOBAL hg = rs ? LoadResource(g_pref.inst, rs) : NULL;
    const void *data = hg ? LockResource(hg) : NULL;
    DWORD sz = rs ? SizeofResource(g_pref.inst, rs) : 0;
    if (!data || !sz || !agent_ensure_dirs(dir))
        return false;
    HANDLE f = CreateFileW(file, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return false;
    DWORD wr = 0;
    bool ok = WriteFile(f, data, sz, &wr, NULL) && wr == sz;
    CloseHandle(f);
    return ok;
}

static void agent_norm_dir(const WCHAR *s, int len, WCHAR *out, int cap)
{
    int i = 0;
    while (i < len && (s[i] == L' ' || s[i] == L'\t' || s[i] == L'"'))
        i++;
    while (len > i && (s[len - 1] == L' ' || s[len - 1] == L'\t' || s[len - 1] == L'"'))
        len--;
    while (len > i && (s[len - 1] == L'\\' || s[len - 1] == L'/')) {
        if (len - i == 3 && s[i + 1] == L':')
            break;
        len--;
    }
    int n = MINI(cap - 1, len - i);
    if (n > 0)
        memcpy(out, s + i, (size_t)n * sizeof(WCHAR));
    out[n > 0 ? n : 0] = 0;
}

bool pref_agent_path_edit(bool write, bool add, bool *out_present)
{
    typedef LSTATUS(WINAPI *PFN_RegOpenKeyExW)(HKEY, LPCWSTR, DWORD, REGSAM, PHKEY);
    typedef LSTATUS(WINAPI *PFN_RegQueryValueExW)(HKEY, LPCWSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
    typedef LSTATUS(WINAPI *PFN_RegSetValueExW)(HKEY, LPCWSTR, DWORD, DWORD, const BYTE *, DWORD);
    typedef LSTATUS(WINAPI *PFN_RegCloseKey)(HKEY);

    if (out_present)
        *out_present = false;
    if (!g_pref.agent_cli_dir[0])
        return false;
    HMODULE adv = LoadLibraryW(L"advapi32.dll");
    if (!adv)
        return false;
    PFN_RegOpenKeyExW reg_open = (PFN_RegOpenKeyExW)(void *)GetProcAddress(adv, "RegOpenKeyExW");
    PFN_RegQueryValueExW reg_query = (PFN_RegQueryValueExW)(void *)GetProcAddress(adv, "RegQueryValueExW");
    PFN_RegSetValueExW reg_set = (PFN_RegSetValueExW)(void *)GetProcAddress(adv, "RegSetValueExW");
    PFN_RegCloseKey reg_close = (PFN_RegCloseKey)(void *)GetProcAddress(adv, "RegCloseKey");
    if (!reg_open || !reg_query || !reg_set || !reg_close) {
        FreeLibrary(adv);
        return false;
    }

    HKEY hk = NULL;
    LSTATUS st = reg_open(HKEY_CURRENT_USER, L"Environment", 0, write ? (KEY_READ | KEY_WRITE) : KEY_READ, &hk);
    if (st != ERROR_SUCCESS) {
        FreeLibrary(adv);
        return false;
    }

    DWORD type = 0, cb = 0;
    st = reg_query(hk, L"Path", NULL, &type, NULL, &cb);
    WCHAR *buf = NULL;
    if (st == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ) && cb > 0 && cb < (1u << 20)) {
        buf = mem_alloc(cb + sizeof(WCHAR) * 2);
        if (!buf || reg_query(hk, L"Path", NULL, &type, (LPBYTE)buf, &cb) != ERROR_SUCCESS) {
            mem_free(buf);
            reg_close(hk);
            FreeLibrary(adv);
            return false;
        }
        buf[cb / sizeof(WCHAR)] = 0;
    } else if (st != ERROR_FILE_NOT_FOUND) {
        reg_close(hk);
        FreeLibrary(adv);
        return false;
    }

    WCHAR target[MAX_PATH];
    agent_norm_dir(g_pref.agent_cli_dir, lstrlenW(g_pref.agent_cli_dir), target, COUNTOF(target));
    bool found = false;
    Str rebuilt = {0};

    if (buf) {
        const WCHAR *p = buf;
        while (*p) {
            const WCHAR *semi = wcschr(p, L';');
            int seg_len = semi ? (int)(semi - p) : lstrlenW(p);
            WCHAR norm[MAX_PATH * 2];
            agent_norm_dir(p, seg_len, norm, COUNTOF(norm));
            bool eq = norm[0] && lstrcmpiW(norm, target) == 0;
            if (eq)
                found = true;
            if (write && norm[0] && !eq) {
                if (rebuilt.n)
                    str_add(&rebuilt, L";");
                str_addn(&rebuilt, p, seg_len);
            }
            if (!semi)
                break;
            p = semi + 1;
        }
        mem_free(buf);
    }

    if (out_present)
        *out_present = found;

    bool ok = true;
    if (write) {
        if (add) {
            if (rebuilt.n)
                str_add(&rebuilt, L";");
            str_add(&rebuilt, target);
        }
        const WCHAR *val = rebuilt.p ? rebuilt.p : L"";
        DWORD vbytes = (DWORD)((lstrlenW(val) + 1) * sizeof(WCHAR));
        ok = reg_set(hk, L"Path", 0, REG_EXPAND_SZ, (const BYTE *)val, vbytes) == ERROR_SUCCESS;
        if (ok) {
            if (out_present)
                *out_present = add;
            SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, (LPARAM)L"Environment", SMTO_ABORTIFHUNG, 500, NULL);
        }
    }

    str_free(&rebuilt);
    reg_close(hk);
    FreeLibrary(adv);
    return ok;
}

void pref_agent_sync_state(void)
{
    WCHAR exe[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, exe, COUNTOF(exe));
    g_pref.agent_cli_path[0] = 0;
    g_pref.agent_cli_dir[0] = 0;
    g_pref.agent_cli_exists = false;
    if (n && n < COUNTOF(exe)) {
        WCHAR *dot = wcsrchr(exe, L'.');
        if (dot && (int)(dot - exe) + 5 <= COUNTOF(g_pref.agent_cli_path)) {
            lstrcpynW(g_pref.agent_cli_path, exe, COUNTOF(g_pref.agent_cli_path));
            lstrcpyW(g_pref.agent_cli_path + (dot - exe), L".com");
            DWORD a = GetFileAttributesW(g_pref.agent_cli_path);
            g_pref.agent_cli_exists = a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
        }
        WCHAR *sl = wcsrchr(exe, L'\\');
        if (sl && (int)(sl - exe) < COUNTOF(g_pref.agent_cli_dir)) {
            int dlen = (int)(sl - exe);
            memcpy(g_pref.agent_cli_dir, exe, (size_t)dlen * sizeof(WCHAR));
            g_pref.agent_cli_dir[dlen] = 0;
        }
    }
    bool in_path = false;
    pref_agent_path_edit(false, false, &in_path);
    g_pref.agent_in_path = in_path;
    const WCHAR *st = !g_pref.agent_cli_exists ? T(AG_PATH_MISSING)
                    : g_pref.agent_in_path     ? T(AG_PATH_IN)
                                               : T(AG_PATH_OUT);
    lstrcpynW(g_pref.agent_path_state, st, COUNTOF(g_pref.agent_path_state));
}

void pref_agent_sync_summary(void)
{
    int installed = 0;
    for (int i = 0; i < COUNTOF(kPrefAgentSkills); i++)
        if (pref_agent_skill_installed(i))
            installed++;
    wsprintfW(g_pref.agent_skill_summary, T(AG_SKILL_COUNT), installed, COUNTOF(kPrefAgentSkills));
}

void pref_agent_refresh_ui(HWND page, bool reflow)
{
    pref_agent_sync_state();
    pref_agent_sync_summary();
    if (!page)
        return;
    SetDlgItemTextW(page, PREF_AGENT_PATH, g_pref.agent_cli_path);
    SetDlgItemTextW(page, PREF_AGENT_PATH_STATE, g_pref.agent_path_state);
    HWND pbtn = GetDlgItem(page, PREF_AGENT_PATH_BTN);
    if (pbtn) {
        SetWindowTextW(pbtn, g_pref.agent_in_path ? T(AG_PATH_REMOVE) : T(AG_PATH_ADD));
        pref_look(pbtn, g_pref.agent_in_path ? LOOK_PLAIN : LOOK_PRIMARY);
        EnableWindow(pbtn, g_pref.agent_cli_exists || g_pref.agent_in_path);
        InvalidateRect(pbtn, NULL, FALSE);
    }
    SetDlgItemTextW(page, PREF_AGENT_SKILL_SUMMARY, g_pref.agent_skill_summary);
    for (int i = 0; i < COUNTOF(kPrefAgentSkills); i++)
        CheckDlgButton(page, PREF_AG_SKILL_BASE + i, pref_agent_skill_installed(i) ? BST_CHECKED : BST_UNCHECKED);
    if (reflow) {
        g_pref.page_width[PG_AGENT] = 0;
        pref_layout_pages();
    }
}
