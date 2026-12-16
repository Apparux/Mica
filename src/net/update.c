/* Update check: GitHub answers /releases/latest with a redirect to
 * /releases/tag/<newest tag>, so one request without following redirects gives
 * the newest version: no API, no JSON, no rate limit worries. The installer is
 * then at /releases/download/<tag>/Mica_win_setup_amd64.exe.
 * WinHTTP is loaded on demand and uses the system proxy settings. */
#include "net/update.h"
#include "net/http.h"

/* ---- versions ------------------------------------------------------------------- */

static void version_parse(const WCHAR *s, int v[3])
{
    v[0] = v[1] = v[2] = 0;
    if (*s == L'v' || *s == L'V')
        s++;
    for (int i = 0; i < 3; i++) {
        while (*s >= L'0' && *s <= L'9' && v[i] < 100000)
            v[i] = v[i] * 10 + (*s++ - L'0');
        if (*s != L'.')
            break;
        s++;
    }
}

int version_cmp(const WCHAR *a, const WCHAR *b)
{
    int x[3], y[3];
    version_parse(a, x);
    version_parse(b, y);
    for (int i = 0; i < 3; i++)
        if (x[i] != y[i])
            return x[i] < y[i] ? -1 : 1;
    return 0;
}

static bool tag_char_ok(WCHAR c)
{
    return (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || c == L'.' ||
           c == L'-' || c == L'_';
}

/* ---- check ------------------------------------------------------------------------- */

void update_check(UpdateResult *r)
{
    memset(r, 0, sizeof *r);
    r->state = UPD_ERROR;
    if (!http_init())
        return;
    Http h;
    DWORD status;
    if (http_get(&h, UPDATE_HOST, UPDATE_REPO L"/releases/latest", NULL, false, &status)) {
        if (status >= 300 && status < 400) {
            WCHAR loc[1024];
            DWORD sz = sizeof loc;
            if (http_query(h.r, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX, loc, &sz, WINHTTP_NO_HEADER_INDEX)) {
                const WCHAR *t = wcsstr(loc, L"/releases/tag/");
                if (t) {
                    t += 14;
                    int n = 0;
                    while (n < COUNTOF(r->tag) - 1 && tag_char_ok(t[n]))
                        n++;
                    memcpy(r->tag, t, (size_t)n * sizeof(WCHAR));
                    r->tag[n] = 0;
                    if (n > 0)
                        r->state = version_cmp(r->tag, MICA_VERSION) > 0 ? UPD_NEWER : UPD_LATEST;
                } else {
                    r->state = UPD_NONE; /* sent to /releases: nothing published yet */
                }
            }
        } else if (status == 404) {
            r->state = UPD_NONE;
        }
    }
    http_close(&h);
}

/* ---- download ----------------------------------------------------------------------- */

static bool download_exe(const WCHAR *url, const WCHAR *dst, void (*progress)(int, void *), void *ctx)
{
    WCHAR part[MAX_PATH + 8];
    if (!url || !dst || lstrlenW(dst) + 5 >= COUNTOF(part))
        return false;
    wsprintfW(part, L"%s.part", dst);

    Http h;
    DWORD status;
    bool ok = false;
    if (http_get(&h, UPDATE_HOST, url, NULL, true, &status) && status == 200) {
        DWORD len = 0, sz = sizeof len;
        if (!http_query(h.r, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &len,
                        &sz, WINHTTP_NO_HEADER_INDEX))
            len = 0;
        enum { BUF = 64 * 1024 };
        BYTE *buf = mem_alloc(BUF); /* on the heap: a static buffer would sit in the exe's data */
        HANDLE f = buf ? CreateFileW(part, GENERIC_WRITE | DELETE, FILE_SHARE_DELETE, NULL, CREATE_ALWAYS,
                                     FILE_ATTRIBUTE_NORMAL, NULL)
                       : INVALID_HANDLE_VALUE;
        if (f != INVALID_HANDLE_VALUE) {
            /* delete on close, so a cancelled or killed download leaves nothing behind */
            FILE_DISPOSITION_INFO del = {TRUE};
            SetFileInformationByHandle(f, FileDispositionInfo, &del, sizeof del);
            DWORD total = 0, got, w;
            BYTE head[2] = {0, 0};
            ok = true;
            for (;;) {
                if (!http_read(h.r, buf, BUF, &got)) {
                    ok = false;
                    break;
                }
                if (!got)
                    break;
                if (total < 2)
                    memcpy(head + total, buf, MINI(2 - total, got));
                if (!WriteFile(f, buf, got, &w, NULL) || w != got || total + got > 64u * 1024 * 1024) {
                    ok = false;
                    break;
                }
                total += got;
                if (progress)
                    progress(len ? (int)((unsigned long long)total * 100 / len) : -1, ctx);
            }
            /* a Windows executable of plausible size, complete if the size was announced */
            ok = ok && head[0] == 'M' && head[1] == 'Z' && total >= 32 * 1024 && (!len || total == len);
            if (ok) {
                del.DeleteFile = FALSE; /* keep it */
                ok = SetFileInformationByHandle(f, FileDispositionInfo, &del, sizeof del) != 0;
            }
            CloseHandle(f);
            if (ok)
                ok = MoveFileExW(part, dst, MOVEFILE_REPLACE_EXISTING) != 0;
            if (!ok)
                DeleteFileW(part);
        }
        mem_free(buf);
    }
    http_close(&h);
    return ok;
}

bool update_download(const WCHAR *tag, WCHAR *path, int cap, void (*progress)(int, void *), void *ctx)
{
    for (const WCHAR *p = tag; *p; p++)
        if (!tag_char_ok(*p))
            return false;
    if (!*tag || !http_init())
        return false;
    WCHAR tmp[MAX_PATH], url[256];
    DWORD n = GetTempPathW(MAX_PATH, tmp);
    if (!n || n + lstrlenW(SETUP_FILE) + 8 >= MAX_PATH || cap < MAX_PATH)
        return false;
    wsprintfW(path, L"%s%s", tmp, SETUP_FILE);
    wsprintfW(url, L"%s/releases/download/%s/%s", UPDATE_REPO, tag, SETUP_FILE);
    return download_exe(url, path, progress, ctx);
}

bool update_download_portable(const WCHAR *tag, bool with_ocr, WCHAR *path, int cap,
                              void (*progress)(int, void *), void *ctx)
{
    for (const WCHAR *p = tag; *p; p++)
        if (!tag_char_ok(*p))
            return false;
    const WCHAR *ver = (*tag == L'v' || *tag == L'V') ? tag + 1 : tag;
    if (!*tag || !*ver || !http_init())
        return false;
    WCHAR exe[MAX_PATH], url[512];
    DWORD n = GetModuleFileNameW(NULL, exe, MAX_PATH);
    if (!n || n + 12 >= MAX_PATH || cap < MAX_PATH)
        return false;
    wsprintfW(path, L"%s.new", exe);
    wsprintfW(url, L"%s/releases/download/%s/Mica_%s_portable%s_x64.exe",
              UPDATE_REPO, tag, ver, with_ocr ? L"_with_OCR" : L"");
    return download_exe(url, path, progress, ctx);
}

bool http_fetch(const WCHAR *host, const WCHAR *path, const WCHAR *headers, DWORD *status,
                bool (*sink)(const void *data, DWORD n, void *ctx), void *ctx)
{
    *status = 0;
    if (!http_init())
        return false;
    enum { BUF = 64 * 1024 };
    BYTE *buf = mem_alloc(BUF);
    Http h;
    bool ok = buf && http_get(&h, host, path, headers, true, status) && (*status == 200 || *status == 206);
    for (DWORD got = 0; ok;) {
        ok = http_read(h.r, buf, BUF, &got) != 0;
        if (!ok || !got)
            break; /* failed, or the end */
        if (!sink(buf, got, ctx)) {
            ok = false; /* the caller has enough, or gave up */
            break;
        }
    }
    if (buf)
        http_close(&h);
    mem_free(buf);
    return ok;
}

/* this program's folder, ending in a backslash; 0 when it cannot be told */
static int own_dir(WCHAR *dir)
{
    DWORD n = GetModuleFileNameW(NULL, dir, MAX_PATH);
    if (n >= MAX_PATH)
        n = 0;
    while (n > 0 && dir[n - 1] != L'\\')
        n--;
    dir[n] = 0;
    return (int)n;
}

bool update_installed_copy(void)
{
    WCHAR com[MAX_PATH + 16];
    if (!own_dir(com))
        return false;
    lstrcatW(com, L"Mica.com");
    return GetFileAttributesW(com) != INVALID_FILE_ATTRIBUTES;
}

void update_setup_cmd(Str *cmd, const WCHAR *setup)
{
    WCHAR arg[MAX_PATH + 8] = L"/D=";
    int n = own_dir(arg + 3);
    str_add_quoted(cmd, setup);
    str_add(cmd, L" /update");
    if (n > 1) {
        arg[3 + n - 1] = 0; /* without the last backslash */
        str_add(cmd, L" ");
        str_add_quoted(cmd, arg);
    }
}

static bool move_retry(const WCHAR *from, const WCHAR *to, DWORD flags)
{
    for (int k = 0; k < 20; k++) {
        if (MoveFileExW(from, to, flags))
            return true;
        if (GetFileAttributesW(from) == INVALID_FILE_ATTRIBUTES)
            return false;
        Sleep(100);
    }
    return false;
}

static void stop_running_daemon(void)
{
    HWND d = FindWindowW(DAEMON_CLASS, NULL);
    if (!d)
        return;
    DWORD pid = 0;
    GetWindowThreadProcessId(d, &pid);
    HANDLE p = pid ? OpenProcess(SYNCHRONIZE, FALSE, pid) : NULL;
    if (!PostMessageW(d, WM_CLOSE, 0, 0)) {
        static const WCHAR quit[] = L"\x1F" L"quit";
        COPYDATASTRUCT cd = {IPC_REQ, sizeof quit, (void *)quit};
        SendMessageTimeoutW(d, WM_COPYDATA, 0, (LPARAM)&cd, SMTO_ABORTIFHUNG, 5000, NULL);
    }
    if (p) {
        WaitForSingleObject(p, 5000);
        CloseHandle(p);
    }
}

static void launch_daemon_exe(const WCHAR *exe)
{
    WCHAR cmd[MAX_PATH + 16];
    wsprintfW(cmd, L"\"%s\" start", exe);
    STARTUPINFOW si = {sizeof si};
    PROCESS_INFORMATION pi;
    if (CreateProcessW(exe, cmd, NULL, NULL, FALSE, CREATE_BREAKAWAY_FROM_JOB, NULL, NULL, &si, &pi) ||
        CreateProcessW(exe, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}

bool update_apply_portable(const WCHAR *new_path, bool restart_daemon)
{
    WCHAR exe[MAX_PATH], old[MAX_PATH + 8];
    DWORD n = GetModuleFileNameW(NULL, exe, MAX_PATH);
    if (!n || (int)n + 16 >= MAX_PATH || !new_path || !*new_path)
        return false;
    wsprintfW(old, L"%s.old", exe);
    stop_running_daemon();
    if (!DeleteFileW(old) && GetFileAttributesW(old) != INVALID_FILE_ATTRIBUTES) {
        WCHAR aside[MAX_PATH + 24];
        wsprintfW(aside, L"%s.%lu.old", exe, GetTickCount());
        MoveFileExW(old, aside, 0);
    }
    if (!move_retry(exe, old, MOVEFILE_REPLACE_EXISTING))
        return false;
    if (move_retry(new_path, exe, 0)) {
        if (restart_daemon)
            launch_daemon_exe(exe);
        return true;
    }
    move_retry(old, exe, 0);
    DeleteFileW(new_path);
    if (restart_daemon)
        launch_daemon_exe(exe);
    return false;
}

static int send_daemon_ipc(int argc, WCHAR **argv)
{
    HWND d = ipc_find();
    if (!d)
        return -1;
    Str reply = {0};
    int rc = ipc_call(d, argc, argv, &reply);
    str_free(&reply);
    return rc;
}

int update_check_main(void)
{
    UpdateResult r;
    update_check(&r);
    if (r.state == UPD_NEWER) {
        WCHAR *argv[2] = {L"_update", r.tag};
        send_daemon_ipc(2, argv);
        return EXIT_OK;
    }
    if (r.state == UPD_ERROR) {
        WCHAR *argv[1] = {L"_update_err"};
        send_daemon_ipc(1, argv);
        return EXIT_FAIL;
    }
    return EXIT_NOTHING;
}

int update_auto_main(const WCHAR *tag, bool with_ocr)
{
    if (!tag || !*tag || lstrlenW(tag) >= 32)
        return EXIT_FAIL;
    for (const WCHAR *p = tag; *p; p++)
        if (!tag_char_ok(*p))
            return EXIT_FAIL;
    if (version_cmp(tag, MICA_VERSION) <= 0)
        return EXIT_NOTHING;

    bool installed = update_installed_copy();
    WCHAR path[MAX_PATH];
    bool ok = installed ? update_download(tag, path, COUNTOF(path), NULL, NULL)
                        : update_download_portable(tag, with_ocr, path, COUNTOF(path), NULL, NULL);
    if (!ok) {
        WCHAR *av[2] = {L"_update_auto_fail", (WCHAR *)tag};
        send_daemon_ipc(2, av);
        return EXIT_FAIL;
    }

    WCHAR *chk[2] = {L"_update_can_apply", (WCHAR *)tag};
    if (send_daemon_ipc(2, chk) != 0) {
        DeleteFileW(path);
        WCHAR *def[2] = {L"_update_auto_defer", (WCHAR *)tag};
        send_daemon_ipc(2, def);
        return EXIT_CANCELLED;
    }

    bool applied = false;
    if (installed) {
        Str cmd = {0};
        update_setup_cmd(&cmd, path);
        STARTUPINFOW si = {sizeof si};
        si.dwFlags = STARTF_FORCEOFFFEEDBACK;
        PROCESS_INFORMATION pi;
        if (cmd.p && CreateProcessW(path, cmd.p, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
            CloseHandle(pi.hThread);
            DWORD code = 1;
            WaitForSingleObject(pi.hProcess, 120000);
            if (!GetExitCodeProcess(pi.hProcess, &code) || code == STILL_ACTIVE)
                code = 1;
            CloseHandle(pi.hProcess);
            applied = (code == 0);
        }
        str_free(&cmd);
        DeleteFileW(path);
    } else {
        applied = update_apply_portable(path, true);
        if (!applied)
            DeleteFileW(path);
    }
    if (!applied) {
        WCHAR *av[2] = {L"_update_auto_fail", (WCHAR *)tag};
        send_daemon_ipc(2, av);
        return EXIT_FAIL;
    }
    return EXIT_OK;
}
