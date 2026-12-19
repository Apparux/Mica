/* Daemon IPC argument parsers, path/window/monitor resolvers, and status/JSON formatters. */
#include "app/daemon_internal.h"
#include "core/lang.h"
#include "ocr/ocr.h"
#include "overlay/overlay.h"
#include "pin/pin.h"
#include "capture/shot.h"

/* ---- command helpers ---------------------------------------------------------------- */

const WCHAR *opt_val(int argc, WCHAR **argv, const WCHAR *name)
{
    for (int i = 1; i + 1 < argc; i++)
        if (arg_eq(argv[i], name))
            return argv[i + 1];
    return NULL;
}

bool opt_has(int argc, WCHAR **argv, const WCHAR *name)
{
    for (int i = 1; i < argc; i++)
        if (arg_eq(argv[i], name))
            return true;
    return false;
}

/* Every token after the command must be a known flag, a known option + value,
 * or (when allowed) the single positional argument. */
bool args_valid(int argc, WCHAR **argv, const WCHAR *const *flags, const WCHAR *const *opts, int positional,
                Str *out)
{
    int pos = 0;
    for (int i = 1; i < argc; i++) {
        bool known = false;
        for (int k = 0; flags[k] && !known; k++)
            known = arg_eq(argv[i], flags[k]);
        for (int k = 0; opts[k] && !known; k++)
            if (arg_eq(argv[i], opts[k])) {
                if (i + 1 >= argc) {
                    str_addf(out, T(ERR_MISSING_VALUE), argv[i]);
                    return false;
                }
                i++;
                known = true;
            }
        if (!known && argv[i][0] != L'-' && pos < positional) {
            pos++;
            known = true;
        }
        if (!known) {
            str_addf(out, T(ERR_UNKNOWN_ARG), argv[i]);
            return false;
        }
    }
    return true;
}

bool parse_ints(const WCHAR *s, int *v, int n)
{
    for (int i = 0; i < n; i++) {
        bool neg = *s == L'-';
        if (neg)
            s++;
        if (*s < L'0' || *s > L'9')
            return false;
        long long x = 0;
        while (*s >= L'0' && *s <= L'9') {
            x = x * 10 + (*s++ - L'0');
            if (x > 1000000)
                return false;
        }
        v[i] = (int)(neg ? -x : x);
        if (i + 1 < n && *s++ != L',')
            return false;
    }
    return *s == 0;
}

bool parse_pos_int(const WCHAR *s, int lo, int hi, int *out)
{
    if (!s || !*s)
        return false;
    long long v = 0;
    for (; *s; s++) {
        if (*s < L'0' || *s > L'9' || v > hi)
            return false;
        v = v * 10 + (*s - L'0');
    }
    if (v < lo || v > hi)
        return false;
    *out = (int)v;
    return true;
}

/* The caller's file as a full path. False when it cannot be told or does not fit: out is then the file as
 * given, for the message. */
bool resolve_path(const WCHAR *cwd, const WCHAR *file, WCHAR *out, int cap)
{
    WCHAR tmp[1025]; /* the 1024 characters wsprintfW can write, and the 0 */
    const WCHAR *p = file;
    bool drive = cwd[0] && cwd[1] == L':';
    int n;
    if (drive && p[0] && p[1] == L':' && p[2] != L'\\' && p[2] != L'/' && (p[0] | 32) == (cwd[0] | 32))
        p += 2; /* "C:a.png" on the caller's drive: in the caller's folder */
    if ((p[0] && p[1] == L':') || (p[0] == L'\\' && p[1] == L'\\') || !cwd[0])
        n = wsprintfW(tmp, L"%s", p);
    else if (p[0] == L'\\' || p[0] == L'/') /* root of the caller's drive; that of a share is not looked for */
        n = drive ? wsprintfW(tmp, L"%c:%s", cwd[0], p) : 0;
    else
        n = wsprintfW(tmp, L"%s\\%s", cwd, p);
    DWORD m = n > 0 && n < 1024 ? GetFullPathNameW(tmp, (DWORD)cap, out, NULL) : 0; /* 1024: cut */
    if (m && m < (DWORD)cap)
        return true;
    lstrcpynW(out, file, cap);
    return false;
}

/* --out: the caller's file or folder as a full path (resolve_path). A folder is one that is there, or a name that ends
 * with \ or /. */
bool out_path(const WCHAR *cwd, const WCHAR *file, WCHAR *out, int cap, bool *folder)
{
    int n = lstrlenW(file);
    if (!resolve_path(cwd, file, out, cap))
        return false;
    DWORD a = GetFileAttributesW(out);
    *folder = (n && (file[n - 1] == L'\\' || file[n - 1] == L'/')) || (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY));
    return true;
}

/* the options that set a hotkey, by HK_*, and the NULL that ends a list for args_valid */
const WCHAR *kHkOpts[HK_COUNT + 1] = {
    [HK_CAPTURE] = L"--hotkey",
    [HK_COPY] = L"--copy-hotkey",
    [HK_QUICK] = L"--quick-hotkey",
    [HK_DELAY] = L"--delay-hotkey",
    [HK_PIN] = L"--pin-hotkey",
    [HK_TOGGLE] = L"--toggle-hotkey",
    [HK_PIN_THROUGH] = L"--through-hotkey",
    [HK_PICK] = L"--pick-hotkey",
    [HK_RECORD] = L"--record-hotkey",
    [HK_OCR] = L"--ocr-hotkey",
    [HK_OCRCOPY] = L"--ocr-copy-hotkey",
    [HK_TRANSLATE] = L"--translate-hotkey",
    [HK_TRANSLATE_CLIP] = L"--translate-clipboard-hotkey",
    [HK_TRANSLATE_CAPTURE] = L"--translate-capture-hotkey",
    [HK_SHELF_TOGGLE] = L"--shelf-toggle-hotkey",
    [HK_SHELF_ADD] = L"--shelf-add-hotkey",
    [HK_COUNT] = NULL,
};

bool start_opts_parse(int argc, WCHAR **argv, StartOpts *so, Str *err)
{
    memset(so, 0, sizeof *so);
    for (int id = 1; id < HK_COUNT; id++) {
        const WCHAR *v = opt_val(argc, argv, kHkOpts[id]);
        if (!v)
            continue;
        if (!hotkey_parse(v, &so->mod[id], &so->vk[id])) {
            if (err)
                str_addf(err, T(ERR_BAD_HOTKEY), v);
            return false;
        }
        so->set[id] = true;
    }
    bool gdi = opt_has(argc, argv, L"--gdi"), dxgi = opt_has(argc, argv, L"--dxgi");
    if (gdi && dxgi) {
        if (err)
            str_add(err, T(ERR_GDI_DXGI));
        return false;
    }
    so->backend = dxgi ? 1 : gdi ? 2 : 0;
    return true;
}

bool make_temp_png(WCHAR *out, int cap)
{
    WCHAR tmp[MAX_PATH];
    DWORD n = GetTempPathW(COUNTOF(tmp), tmp);
    if (!n || n + 48 >= (DWORD)cap)
        return false;
    WCHAR dir[MAX_PATH + 16];
    wsprintfW(dir, L"%sMica", tmp);
    CreateDirectoryW(dir, NULL);
    SYSTEMTIME st;
    GetLocalTime(&st);
    static LONG seq;
    LONG id = InterlockedIncrement(&seq);
    for (int tries = 0; tries < 100; tries++) {
        wsprintfW(out, L"%s\\cap_%04u%02u%02u_%02u%02u%02u_%03u_%lu.png", dir, st.wYear, st.wMonth, st.wDay, st.wHour,
                  st.wMinute, st.wSecond, st.wMilliseconds,
                  (unsigned long)((GetCurrentProcessId() ^ (DWORD)(id + tries)) & 0xFFFFu));
        if (GetFileAttributesW(out) == INVALID_FILE_ATTRIBUTES)
            return true;
    }
    return false;
}

/* ---- status & JSON formatting ------------------------------------------------------ */

/* "  label" padded to column 16 (Chinese, Japanese and Korean characters take two
 * columns), with at least one space after a longer one. */
static void add_label(Str *out, const WCHAR *label)
{
    int w = 0;
    for (const WCHAR *p = label; *p; p++)
        w += *p >= 0x1100 ? 2 : 1;
    str_add(out, L"  ");
    str_add(out, label);
    do
        str_add(out, L" ");
    while (++w < 16);
}

void status_text(Str *out)
{
    static const int labels[HK_COUNT] = {
        [HK_CAPTURE] = S_ST_HK_CAPTURE, [HK_COPY] = S_ST_HK_COPY, [HK_QUICK] = S_ST_HK_QUICK,
        [HK_DELAY] = S_ST_HK_DELAY, [HK_PIN] = S_ST_HK_PIN, [HK_TOGGLE] = S_ST_HK_TOGGLE,
        [HK_PIN_THROUGH] = S_ST_HK_PIN_THROUGH,
        [HK_PICK] = S_ST_HK_PICK, [HK_RECORD] = S_ST_HK_RECORD, [HK_OCR] = S_ST_HK_OCR,
        [HK_OCRCOPY] = S_ST_HK_OCRCOPY, [HK_TRANSLATE] = S_TR_TRANSLATE,
        [HK_TRANSLATE_CLIP] = S_TR_CLIPBOARD, [HK_TRANSLATE_CAPTURE] = S_TR_CAPTURE,
        [HK_SHELF_TOGGLE] = S_ST_HK_SHELF_TOGGLE, [HK_SHELF_ADD] = S_ST_HK_SHELF_ADD};
    str_addf(out, T(ST_RUNNING), MICA_VERSION, GetCurrentProcessId());
    for (int id = 1; id < HK_COUNT; id++) {
        const Hotkey *k = &D.hk[id];
        add_label(out, g_tr[labels[id]]);
        str_addf(out, L"%s%s\n", k->vk ? k->text : T(UNSET), k->ok ? L"" : T(ST_HK_FAILED));
    }
    const WCHAR *b = shot_backend();
    add_label(out, T(ST_BACKEND));
    str_addf(out, L"%s\n", !lstrcmpW(b, L"dxgi") ? T(ST_DXGI) : !lstrcmpW(b, L"starting") ? T(ST_DXGI_STARTING) : L"GDI");
    add_label(out, T(ST_PINS));
    str_addf(out, L"%d\n", pin_count());
    OvTiming t;
    if (ov_last_timing(&t)) {
        add_label(out, T(ST_LAST));
        str_add(out, T(ST_LAST_1));
        str_add_ms(out, t.total);
        str_add(out, T(ST_LAST_2));
        str_add_ms(out, t.grab);
        str_add(out, T(ST_LAST_3));
        str_add_ms(out, t.paint);
        str_add(out, T(ST_LAST_4));
    }
}

void json_err(Str *out, int code, const WCHAR *kind, const WCHAR *msg)
{
    Str clean = {0};
    if (msg) {
        int n = lstrlenW(msg);
        while (n > 0 && (msg[n - 1] == L'\n' || msg[n - 1] == L'\r'))
            n--;
        str_addn(&clean, msg, n);
    }
    str_addf(out, L"{\"ok\":false,\"code\":%d,\"error\":", code);
    str_add_json(out, kind ? kind : L"failed");
    str_add(out, L",\"message\":");
    str_add_json(out, clean.p ? clean.p : L"");
    str_add(out, L"}\n");
    str_free(&clean);
}

void status_json(Str *out)
{
    static const WCHAR *keys[HK_COUNT] = {
        [HK_CAPTURE] = L"capture",
        [HK_COPY] = L"copy",
        [HK_QUICK] = L"quick",
        [HK_DELAY] = L"delay",
        [HK_PIN] = L"pin",
        [HK_TOGGLE] = L"toggle_pins",
        [HK_PIN_THROUGH] = L"pin_through",
        [HK_PICK] = L"picker",
        [HK_RECORD] = L"record",
        [HK_OCR] = L"ocr",
        [HK_OCRCOPY] = L"ocr_copy",
        [HK_TRANSLATE] = L"translate",
        [HK_TRANSLATE_CLIP] = L"translate_clipboard",
        [HK_TRANSLATE_CAPTURE] = L"translate_capture",
        [HK_SHELF_TOGGLE] = L"shelf_toggle",
        [HK_SHELF_ADD] = L"shelf_add",
    };
    WCHAR exe[MAX_PATH];
    DWORD exen = GetModuleFileNameW(NULL, exe, COUNTOF(exe));
    str_addf(out,
             L"{\"running\":true,\"version\":\"%s\",\"pid\":%lu,\"backend\":\"%s\",\"capturing\":%s,"
             L"\"pins\":%d,\"ocr_installed\":%s,\"cli_capture\":%s,\"exe\":",
             MICA_VERSION, GetCurrentProcessId(), shot_backend(), ov_active() ? L"true" : L"false", pin_count(),
             ocr_there ? L"true" : L"false", D.cfg.cli_capture ? L"true" : L"false");
    str_add_json(out, exen && exen < COUNTOF(exe) ? exe : L"");
    str_add(out, L",\"hotkeys\":{");
    for (int id = 1; id < HK_COUNT; id++)
        str_addf(out, L"%s\"%s\":{\"key\":\"%s\",\"ok\":%s}", id > 1 ? L"," : L"", keys[id], D.hk[id].text,
                 D.hk[id].ok ? L"true" : L"false");
    str_addf(out, L"},\"hotkeys_released\":%s,\"last_capture\":", (D.aside || D.hk_disabled) ? L"true" : L"false");
    OvTiming t;
    if (ov_last_timing(&t)) {
        const double v[] = {t.total, t.grab, t.windows, t.paint, t.focus};
        const WCHAR *k[] = {L"total_ms", L"grab_ms", L"windows_ms", L"paint_ms", L"focus_ms"};
        for (int i = 0; i < COUNTOF(v); i++) {
            str_addf(out, L"%s\"%s\":", i ? L"," : L"{", k[i]);
            str_add_ms(out, v[i]);
        }
        str_add(out, L"}");
    } else {
        str_add(out, L"null");
    }
    str_add(out, L"}\n");
}

void wrap_json_err(int code, Str *out)
{
    if (!out || (out->n && out->p && out->p[0] == L'{'))
        return;
    const WCHAR *kind = code == EXIT_USAGE       ? L"usage"
                        : code == EXIT_NOT_RUNNING ? L"not_running"
                        : code == EXIT_NOTHING     ? L"nothing"
                        : code == EXIT_HOTKEY      ? L"hotkey"
                        : code == EXIT_CANCELLED   ? L"cancelled"
                        : code == EXIT_TIMEOUT     ? L"timeout"
                        : code == EXIT_FORBIDDEN   ? L"forbidden"
                                                   : L"failed";
    Str msg = {0};
    if (out->p && out->n)
        str_addn(&msg, out->p, out->n);
    out->n = 0;
    if (out->p)
        out->p[0] = 0;
    json_err(out, code, kind, msg.p ? msg.p : L"");
    str_free(&msg);
}

void send_ipc_done(HWND waiter, int code, const WCHAR *text, int len)
{
    if (!waiter || !IsWindow(waiter))
        return;
    Str s = {0};
    WCHAR c = (WCHAR)(L'0' + code);
    str_addn(&s, &c, 1);
    if (text && len > 0)
        str_addn(&s, text, len);
    COPYDATASTRUCT cd = {IPC_DONE, (DWORD)((s.n + 1) * sizeof(WCHAR)), s.p};
    if (s.p)
        SendMessageTimeoutW(waiter, WM_COPYDATA, (WPARAM)D.hwnd, (LPARAM)&cd, SMTO_ABORTIFHUNG, 1000, NULL);
    str_free(&s);
}

/* ---- monitor & window target resolution -------------------------------------------- */

typedef struct {
    int want, cur;
    bool found;
    RECT rc;
} MonFind;

static BOOL CALLBACK find_mon_cb(HMONITOR hm, HDC hdc, LPRECT lprc, LPARAM data)
{
    (void)hdc;
    (void)lprc;
    MonFind *f = (MonFind *)data;
    MONITORINFO mi = {sizeof mi};
    if (!GetMonitorInfoW(hm, &mi))
        return TRUE;
    f->cur++;
    if (f->cur == f->want) {
        f->found = true;
        f->rc = mi.rcMonitor;
        return FALSE;
    }
    return TRUE;
}

bool monitor_rect(int idx, RECT *rc)
{
    MonFind f = {idx, 0, false, {0}};
    EnumDisplayMonitors(NULL, NULL, find_mon_cb, (LPARAM)&f);
    if (f.found)
        *rc = f.rc;
    return f.found;
}

static bool parse_hwnd_spec(const WCHAR *s, HWND *out, bool *explicit_hex)
{
    *explicit_hex = false;
    if (!s || !*s)
        return false;
    uintptr_t v = 0;
    if (s[0] == L'0' && (s[1] == L'x' || s[1] == L'X')) {
        *explicit_hex = true;
        s += 2;
        if (!*s)
            return false;
        for (; *s; s++) {
            int d = (*s >= L'0' && *s <= L'9')   ? *s - L'0'
                    : (*s >= L'a' && *s <= L'f') ? *s - L'a' + 10
                    : (*s >= L'A' && *s <= L'F') ? *s - L'A' + 10
                                                 : -1;
            if (d < 0 || v > (UINTPTR_MAX >> 4))
                return false;
            v = (v << 4) | (uintptr_t)d;
        }
        *out = (HWND)v;
        return true;
    }
    for (; *s; s++) {
        if (*s < L'0' || *s > L'9' || v > (UINTPTR_MAX - 9) / 10)
            return false;
        v = v * 10 + (uintptr_t)(*s - L'0');
    }
    *out = (HWND)v;
    return true;
}

static bool proc_stem_eq(const WCHAR *proc, const WCHAR *spec)
{
    if (!proc || !proc[0])
        return false;
    if (arg_eq(proc, spec))
        return true;
    int pn = lstrlenW(proc);
    if (pn > 4 && arg_eq(proc + pn - 4, L".exe")) {
        WCHAR stem[MAX_PATH];
        lstrcpynW(stem, proc, MINI(COUNTOF(stem), pn - 3));
        return arg_eq(stem, spec);
    }
    return false;
}

int resolve_window(const WCHAR *spec, bool json, Str *out, RECT *rc)
{
    if (arg_eq(spec, L"active")) {
        HWND fg = GetForegroundWindow();
        if (!fg || fg == D.hwnd || !IsWindowVisible(fg)) {
            if (json)
                json_err(out, EXIT_FAIL, L"window_not_found", T(ERR_WINDOW_NOT_FOUND));
            else
                str_addf(out, T(ERR_WINDOW_NOT_FOUND), spec);
            return EXIT_FAIL;
        }
        if (IsIconic(fg)) {
            if (json)
                json_err(out, EXIT_FAIL, L"window_minimized", T(ERR_WINDOW_MINIMIZED));
            else
                str_add(out, T(ERR_WINDOW_MINIMIZED));
            return EXIT_FAIL;
        }
        if (!win_rect(fg, rc) || rect_empty(rc)) {
            if (json)
                json_err(out, EXIT_FAIL, L"window_not_found", T(ERR_WINDOW_NOT_FOUND));
            else
                str_addf(out, T(ERR_WINDOW_NOT_FOUND), spec);
            return EXIT_FAIL;
        }
        return EXIT_OK;
    }
    HWND hw = NULL;
    bool hex = false;
    if (parse_hwnd_spec(spec, &hw, &hex)) {
        if (hw && IsWindow(hw) && IsWindowVisible(hw)) {
            if (IsIconic(hw)) {
                if (json)
                    json_err(out, EXIT_FAIL, L"window_minimized", T(ERR_WINDOW_MINIMIZED));
                else
                    str_add(out, T(ERR_WINDOW_MINIMIZED));
                return EXIT_FAIL;
            }
            if (win_rect(hw, rc) && !rect_empty(rc))
                return EXIT_OK;
        }
        if (hex) {
            Str msg = {0};
            str_addf(&msg, T(ERR_WINDOW_NOT_FOUND), spec);
            if (json)
                json_err(out, EXIT_FAIL, L"window_not_found", msg.p ? msg.p : L"");
            else if (msg.p)
                str_add(out, msg.p);
            str_free(&msg);
            return EXIT_FAIL;
        }
    }
    WinInfo *list = NULL;
    int n = win_enum(&list);
    int match = -1;
    for (int i = 0; i < n && match < 0; i++)
        if (arg_eq(list[i].title, spec) || proc_stem_eq(list[i].process, spec))
            match = i;
    for (int i = 0; i < n && match < 0; i++)
        if (wcs_icontains(list[i].title, spec) || wcs_icontains(list[i].process, spec))
            match = i;
    int code = EXIT_OK;
    if (match < 0) {
        Str msg = {0};
        str_addf(&msg, T(ERR_WINDOW_NOT_FOUND), spec);
        if (json)
            json_err(out, EXIT_FAIL, L"window_not_found", msg.p ? msg.p : L"");
        else if (msg.p)
            str_add(out, msg.p);
        str_free(&msg);
        code = EXIT_FAIL;
    } else if (list[match].minimized) {
        if (json)
            json_err(out, EXIT_FAIL, L"window_minimized", T(ERR_WINDOW_MINIMIZED));
        else
            str_add(out, T(ERR_WINDOW_MINIMIZED));
        code = EXIT_FAIL;
    } else {
        *rc = list[match].rc;
    }
    mem_free(list);
    return code;
}
