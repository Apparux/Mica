/* Mica.com inspection & privacy subcommands: monitors, windows, ocr, privacy, capture --privacy, and region resolution. */
#include "app/cli_internal.h"
#include "core/config.h"
#include "core/lang.h"
#include "shared/text/json.h"

typedef struct {
    int index;
    WCHAR name[CCHDEVICENAME];
    RECT rc, work;
    float scale;
    bool primary;
} MonItem;

typedef struct {
    MonItem items[32];
    int n;
} MonList;

static BOOL CALLBACK mon_enum_cb(HMONITOR hm, HDC hdc, LPRECT lprc, LPARAM data)
{
    (void)hdc;
    (void)lprc;
    MonList *list = (MonList *)data;
    if (list->n >= COUNTOF(list->items))
        return FALSE;
    MONITORINFOEXW mi;
    memset(&mi, 0, sizeof mi);
    mi.cbSize = sizeof mi;
    if (!GetMonitorInfoW(hm, (MONITORINFO *)&mi))
        return TRUE;
    MonItem *m = &list->items[list->n];
    m->index = list->n + 1;
    lstrcpynW(m->name, mi.szDevice, COUNTOF(m->name));
    m->rc = mi.rcMonitor;
    m->work = mi.rcWork;
    m->scale = dpi_scale_of(hm);
    m->primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
    list->n++;
    return TRUE;
}

int cli_cmd_monitors(int ac, WCHAR **av, bool json)
{
    for (int i = 1; i < ac; i++) {
        if (!arg_eq(av[i], L"--json")) {
            Str err = {0};
            str_addf(&err, T(ERR_UNKNOWN_ARG), av[i]);
            cli_print_fail(json, EXIT_USAGE, L"usage", err.p ? err.p : L"");
            str_free(&err);
            return EXIT_USAGE;
        }
    }
    MonList list = {0};
    EnumDisplayMonitors(NULL, NULL, mon_enum_cb, (LPARAM)&list);
    Str out = {0};
    if (json) {
        str_add(&out, L"{\"ok\":true,\"monitors\":[");
        for (int i = 0; i < list.n; i++) {
            const MonItem *m = &list.items[i];
            int pct = (int)(m->scale * 100.0f + 0.5f);
            if (i)
                str_add(&out, L",");
            str_addf(&out, L"{\"index\":%d,\"name\":", m->index);
            str_add_json(&out, m->name);
            str_addf(&out,
                     L",\"x\":%d,\"y\":%d,\"width\":%d,\"height\":%d,"
                     L"\"work\":{\"x\":%d,\"y\":%d,\"width\":%d,\"height\":%d},"
                     L"\"scale\":%d.%02d,\"primary\":%s}",
                     (int)m->rc.left, (int)m->rc.top, (int)(m->rc.right - m->rc.left), (int)(m->rc.bottom - m->rc.top),
                     (int)m->work.left, (int)m->work.top, (int)(m->work.right - m->work.left),
                     (int)(m->work.bottom - m->work.top), pct / 100, pct % 100, m->primary ? L"true" : L"false");
        }
        str_add(&out, L"]}\n");
    } else if (!list.n) {
        str_add(&out, T(MONITORS_EMPTY));
    } else {
        for (int i = 0; i < list.n; i++) {
            const MonItem *m = &list.items[i];
            int pct = (int)(m->scale * 100.0f + 0.5f);
            str_addf(&out, L"%d\t%s\t%dx%d at (%d,%d)\t%d%%%s\n", m->index, m->name,
                     (int)(m->rc.right - m->rc.left), (int)(m->rc.bottom - m->rc.top), (int)m->rc.left, (int)m->rc.top,
                     pct, m->primary ? L"\t*" : L"");
        }
    }
    if (out.p)
        cli_print(out.p, false);
    str_free(&out);
    return EXIT_OK;
}

static void fmt_hwnd(HWND h, WCHAR *buf)
{
    uintptr_t v = (uintptr_t)h;
    static const WCHAR hex[] = L"0123456789ABCDEF";
    buf[0] = L'0';
    buf[1] = L'x';
    int digits = (sizeof(uintptr_t) > 4 && (v >> 32)) ? 16 : 8;
    for (int i = 0; i < digits; i++)
        buf[2 + i] = hex[(v >> ((digits - 1 - i) * 4)) & 0xF];
    buf[2 + digits] = 0;
}

int cli_cmd_windows(int ac, WCHAR **av, bool json)
{
    const WCHAR *filter = NULL;
    for (int i = 1; i < ac; i++) {
        if (arg_eq(av[i], L"--json"))
            continue;
        if (arg_eq(av[i], L"--filter")) {
            if (filter || i + 1 >= ac) {
                Str err = {0};
                if (i + 1 >= ac)
                    str_addf(&err, T(ERR_MISSING_VALUE), av[i]);
                else
                    str_add(&err, T(ERR_OPT_CONFLICT));
                cli_print_fail(json, EXIT_USAGE, L"usage", err.p ? err.p : L"");
                str_free(&err);
                return EXIT_USAGE;
            }
            filter = av[++i];
        } else {
            Str err = {0};
            str_addf(&err, T(ERR_UNKNOWN_ARG), av[i]);
            cli_print_fail(json, EXIT_USAGE, L"usage", err.p ? err.p : L"");
            str_free(&err);
            return EXIT_USAGE;
        }
    }
    WinInfo *list = NULL;
    int n = win_enum(&list);
    Str out = {0};
    int shown = 0;
    if (json)
        str_add(&out, L"{\"ok\":true,\"windows\":[");
    for (int i = 0; i < n; i++) {
        const WinInfo *w = &list[i];
        if (filter && !wcs_icontains(w->title, filter) && !wcs_icontains(w->process, filter))
            continue;
        WCHAR hbuf[24];
        fmt_hwnd(w->hwnd, hbuf);
        int rw = w->minimized ? 0 : (int)(w->rc.right - w->rc.left);
        int rh = w->minimized ? 0 : (int)(w->rc.bottom - w->rc.top);
        int rx = w->minimized ? 0 : (int)w->rc.left;
        int ry = w->minimized ? 0 : (int)w->rc.top;
        if (json) {
            if (shown)
                str_add(&out, L",");
            str_add(&out, L"{\"hwnd\":");
            str_add_json(&out, hbuf);
            str_add(&out, L",\"title\":");
            str_add_json(&out, w->title);
            str_add(&out, L",\"process\":");
            str_add_json(&out, w->process);
            str_addf(&out, L",\"pid\":%lu,\"x\":%d,\"y\":%d,\"width\":%d,\"height\":%d,\"active\":%s,\"minimized\":%s}",
                     (unsigned long)w->pid, rx, ry, rw, rh, w->active ? L"true" : L"false",
                     w->minimized ? L"true" : L"false");
        } else {
            str_addf(&out, L"%s\t%s\t%dx%d+%d+%d%s%s\t", hbuf, w->process[0] ? w->process : L"-", rw, rh, rx, ry,
                     w->active ? L" [active]" : L"", w->minimized ? L" [minimized]" : L"");
            str_add(&out, w->title);
            str_add(&out, L"\n");
        }
        shown++;
    }
    if (json)
        str_add(&out, L"]}\n");
    else if (!shown)
        str_add(&out, T(WINDOWS_EMPTY));
    if (out.p)
        cli_print(out.p, false);
    str_free(&out);
    mem_free(list);
    return EXIT_OK;
}

/* Returns -1 if legacy GUI mode (`Mica ocr [--copy]`) should be forwarded to the daemon. */
int cli_cmd_ocr(int ac, WCHAR **av, bool json)
{
    const WCHAR *image = NULL, *window = NULL, *rect = NULL, *monitor = NULL, *timeout = NULL;
    bool full = false, wait = false, tab = false, once = false, copy = false;
    for (int i = 1; i < ac; i++) {
        const WCHAR **val = NULL;
        if (arg_eq(av[i], L"--image")) val = &image;
        else if (arg_eq(av[i], L"--window")) val = &window;
        else if (arg_eq(av[i], L"--rect")) val = &rect;
        else if (arg_eq(av[i], L"--monitor")) val = &monitor;
        else if (arg_eq(av[i], L"--timeout")) val = &timeout;
        else if (arg_eq(av[i], L"--full") && !full) { full = true; continue; }
        else if (arg_eq(av[i], L"--wait") && !wait) { wait = true; continue; }
        else if (arg_eq(av[i], L"--tab") && !tab) { tab = true; continue; }
        else if (arg_eq(av[i], L"--once") && !once) { once = true; continue; }
        else if (arg_eq(av[i], L"--copy") && !copy) { copy = true; continue; }
        else if (arg_eq(av[i], L"--json")) continue;
        else {
            Str err = {0};
            str_addf(&err, T(ERR_UNKNOWN_ARG), av[i]);
            cli_print_fail(json, EXIT_USAGE, L"usage", err.p ? err.p : L"");
            str_free(&err);
            return EXIT_USAGE;
        }
        if (*val || i + 1 >= ac) {
            Str err = {0};
            if (i + 1 >= ac)
                str_addf(&err, T(ERR_MISSING_VALUE), av[i]);
            else
                str_add(&err, T(ERR_OPT_CONFLICT));
            cli_print_fail(json, EXIT_USAGE, L"usage", err.p ? err.p : L"");
            str_free(&err);
            return EXIT_USAGE;
        }
        *val = av[++i];
    }
    int sources = (image != NULL) + full + (window != NULL) + (rect != NULL) + wait;
    if (!sources && !tab && !json && !monitor && !timeout && !once)
        return -1; /* legacy interactive `Mica ocr [--copy]` */
    if (copy || (monitor && !full) || (timeout && !wait) || sources > 1) {
        cli_print_fail(json, EXIT_USAGE, L"usage", T(ERR_OPT_CONFLICT));
        return EXIT_USAGE;
    }
    if (!sources) {
        cli_print_fail(json, EXIT_USAGE, L"usage", T(ERR_NO_SOURCE));
        return EXIT_USAGE;
    }
    int tv = 0;
    if (timeout && !cli_parse_pos_int(timeout, 1, 3600, &tv)) {
        cli_print_fail(json, EXIT_USAGE, L"usage", T(ERR_TIMEOUT_VAL));
        return EXIT_USAGE;
    }
    if (!cli_ocr_ready() && cli_spawn_helper_pipe(L" --ocr-probe", NULL, 120000) != EXIT_OK) {
        cli_print_fail(json, EXIT_FAIL, L"ocr_missing", T(ERR_OCR_MISSING));
        return EXIT_FAIL;
    }
    if (image) {
        WCHAR abs_path[MAX_PATH * 2];
        DWORD gn = GetFullPathNameW(image, COUNTOF(abs_path), abs_path, NULL);
        const WCHAR *target = (gn && gn < COUNTOF(abs_path)) ? abs_path : image;
        Str args = {0}, out = {0};
        str_add(&args, L" --ocr-file ");
        str_add_quoted(&args, target);
        if (tab) str_add(&args, L" --tab");
        if (json) str_add(&args, L" --json");
        int rc = cli_spawn_helper_pipe(args.p, &out, 120000);
        str_free(&args);
        if (rc < 0) {
            str_free(&out);
            cli_print_fail(json, EXIT_FAIL, L"spawn", T(CANNOT_START));
            return EXIT_FAIL;
        }
        if (out.p)
            cli_print(out.p, rc != EXIT_OK && !json);
        str_free(&out);
        return rc;
    }
    WCHAR *cap_av[12];
    int cap_ac = 0;
    cap_av[cap_ac++] = L"capture";
    if (full) {
        cap_av[cap_ac++] = L"--full";
        if (monitor) {
            cap_av[cap_ac++] = L"--monitor";
            cap_av[cap_ac++] = (WCHAR *)monitor;
        }
    } else if (window) {
        cap_av[cap_ac++] = L"--window";
        cap_av[cap_ac++] = (WCHAR *)window;
    } else if (rect) {
        cap_av[cap_ac++] = L"--rect";
        cap_av[cap_ac++] = (WCHAR *)rect;
    } else {
        cap_av[cap_ac++] = L"--wait";
        if (timeout) {
            cap_av[cap_ac++] = L"--timeout";
            cap_av[cap_ac++] = (WCHAR *)timeout;
        }
    }
    cap_av[cap_ac++] = L"--temp";
    cap_av[cap_ac++] = L"--json";
    if (once)
        cap_av[cap_ac++] = L"--once";

    Str cap_reply = {0};
    int cap_rc = cli_run_daemon_cmd(cap_ac, cap_av, false, once, json, &cap_reply);
    if (cap_rc == -10) {
        str_free(&cap_reply);
        return EXIT_FAIL;
    }
    if (cap_rc != EXIT_OK) {
        if (cap_reply.n) {
            if (json)
                cli_print(cap_reply.p, false);
            else {
                Json j;
                Str msg = {0};
                if (json_parse(&j, cap_reply.p)) {
                    int tok = json_pointer(&j, L"/message");
                    if (tok >= 0 && json_string(&j, tok, &msg) && msg.n) {
                        str_add(&msg, L"\n");
                        cli_print(msg.p, true);
                    }
                    json_free(&j);
                }
                if (!msg.n)
                    cli_print(cap_reply.p, true);
                str_free(&msg);
            }
        }
        str_free(&cap_reply);
        return cap_rc;
    }
    Json j;
    Str temp_file = {0};
    int tok = -1;
    if (json_parse(&j, cap_reply.p ? cap_reply.p : L"")) {
        tok = json_pointer(&j, L"/file");
        if (tok >= 0)
            json_string(&j, tok, &temp_file);
        json_free(&j);
    }
    str_free(&cap_reply);
    if (!temp_file.n) {
        str_free(&temp_file);
        cli_print_fail(json, EXIT_FAIL, L"capture_failed", T(NO_CONNECT));
        return EXIT_FAIL;
    }
    Str args = {0}, out = {0};
    str_add(&args, L" --ocr-file ");
    str_add_quoted(&args, temp_file.p);
    if (tab) str_add(&args, L" --tab");
    if (json) str_add(&args, L" --json");
    int rc = cli_spawn_helper_pipe(args.p, &out, 120000);
    str_free(&args);
    DeleteFileW(temp_file.p);
    str_free(&temp_file);
    if (rc < 0) {
        str_free(&out);
        cli_print_fail(json, EXIT_FAIL, L"spawn", T(CANNOT_START));
        return EXIT_FAIL;
    }
    if (out.p)
        cli_print(out.p, rc != EXIT_OK && !json);
    str_free(&out);
    return rc;
}

static bool cli_parse_hwnd(const WCHAR *spec, HWND *out, bool *is_hex)
{
    *out = NULL;
    *is_hex = false;
    if (!spec || spec[0] != L'0' || (spec[1] != L'x' && spec[1] != L'X') || !spec[2])
        return false;
    *is_hex = true;
    uintptr_t v = 0;
    for (const WCHAR *p = spec + 2; *p; p++) {
        uintptr_t d;
        if (*p >= L'0' && *p <= L'9') d = (uintptr_t)(*p - L'0');
        else if (*p >= L'a' && *p <= L'f') d = (uintptr_t)(10 + *p - L'a');
        else if (*p >= L'A' && *p <= L'F') d = (uintptr_t)(10 + *p - L'A');
        else return false;
        v = (v << 4) | d;
    }
    *out = (HWND)v;
    return *out != NULL;
}

static bool cli_proc_stem_eq(const WCHAR *proc, const WCHAR *spec)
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

int cli_resolve_region(bool full, const WCHAR *monitor, const WCHAR *window, const WCHAR *rect_s, bool json,
                       RECT *out_rc, HWND *out_window)
{
    if (out_window)
        *out_window = NULL;
    if (rect_s) {
        if (!cli_parse_rect_arg(rect_s, out_rc)) {
            cli_print_fail(json, EXIT_USAGE, L"usage", T(ERR_BAD_RECT));
            return EXIT_USAGE;
        }
        return EXIT_OK;
    }
    if (window) {
        if (arg_eq(window, L"active")) {
            HWND fg = GetForegroundWindow();
            if (!fg || !IsWindowVisible(fg)) {
                Str msg = {0};
                str_addf(&msg, T(ERR_WINDOW_NOT_FOUND), window);
                cli_print_fail(json, EXIT_FAIL, L"window_not_found", msg.p ? msg.p : L"");
                str_free(&msg);
                return EXIT_FAIL;
            }
            if (IsIconic(fg)) {
                cli_print_fail(json, EXIT_FAIL, L"window_minimized", T(ERR_WINDOW_MINIMIZED));
                return EXIT_FAIL;
            }
            if (!win_rect(fg, out_rc) || out_rc->right <= out_rc->left || out_rc->bottom <= out_rc->top) {
                Str msg = {0};
                str_addf(&msg, T(ERR_WINDOW_NOT_FOUND), window);
                cli_print_fail(json, EXIT_FAIL, L"window_not_found", msg.p ? msg.p : L"");
                str_free(&msg);
                return EXIT_FAIL;
            }
            if (out_window)
                *out_window = fg;
            return EXIT_OK;
        }
        HWND hw = NULL;
        bool hex = false;
        if (cli_parse_hwnd(window, &hw, &hex)) {
            if (hw && IsWindow(hw) && IsWindowVisible(hw)) {
                if (IsIconic(hw)) {
                    cli_print_fail(json, EXIT_FAIL, L"window_minimized", T(ERR_WINDOW_MINIMIZED));
                    return EXIT_FAIL;
                }
                if (win_rect(hw, out_rc) && out_rc->right > out_rc->left && out_rc->bottom > out_rc->top) {
                    if (out_window)
                        *out_window = hw;
                    return EXIT_OK;
                }
            }
            if (hex) {
                Str msg = {0};
                str_addf(&msg, T(ERR_WINDOW_NOT_FOUND), window);
                cli_print_fail(json, EXIT_FAIL, L"window_not_found", msg.p ? msg.p : L"");
                str_free(&msg);
                return EXIT_FAIL;
            }
        }
        WinInfo *list = NULL;
        int n = win_enum(&list);
        int match = -1;
        for (int i = 0; i < n && match < 0; i++)
            if (arg_eq(list[i].title, window) || cli_proc_stem_eq(list[i].process, window))
                match = i;
        for (int i = 0; i < n && match < 0; i++)
            if (wcs_icontains(list[i].title, window) || wcs_icontains(list[i].process, window))
                match = i;
        int code = EXIT_OK;
        if (match < 0) {
            Str msg = {0};
            str_addf(&msg, T(ERR_WINDOW_NOT_FOUND), window);
            cli_print_fail(json, EXIT_FAIL, L"window_not_found", msg.p ? msg.p : L"");
            str_free(&msg);
            code = EXIT_FAIL;
        } else if (list[match].minimized || list[match].rc.right <= list[match].rc.left ||
                   list[match].rc.bottom <= list[match].rc.top) {
            cli_print_fail(json, EXIT_FAIL, L"window_minimized", T(ERR_WINDOW_MINIMIZED));
            code = EXIT_FAIL;
        } else {
            *out_rc = list[match].rc;
            if (out_window)
                *out_window = list[match].hwnd;
        }
        mem_free(list);
        return code;
    }
    (void)full;
    MonList list = {0};
    EnumDisplayMonitors(NULL, NULL, mon_enum_cb, (LPARAM)&list);
    if (!list.n) {
        cli_print_fail(json, EXIT_FAIL, L"no_monitors", T(MONITORS_EMPTY));
        return EXIT_FAIL;
    }
    int idx = 0;
    if (monitor) {
        int mv = 0;
        if (!cli_parse_pos_int(monitor, 1, list.n, &mv)) {
            Str msg = {0};
            str_addf(&msg, T(ERR_MONITOR_RANGE), monitor);
            cli_print_fail(json, EXIT_FAIL, L"monitor_range", msg.p ? msg.p : L"");
            str_free(&msg);
            return EXIT_FAIL;
        }
        idx = mv - 1;
    } else {
        for (int i = 0; i < list.n; i++) {
            if (list.items[i].primary) {
                idx = i;
                break;
            }
        }
    }
    *out_rc = list.items[idx].rc;
    return EXIT_OK;
}

static void cli_print_daemon_err(bool json, const Str *reply)
{
    if (!reply->n)
        return;
    if (json) {
        cli_print(reply->p, false);
        return;
    }
    Json j;
    Str msg = {0};
    if (json_parse(&j, reply->p)) {
        int tok = json_pointer(&j, L"/message");
        if (tok >= 0 && json_string(&j, tok, &msg) && msg.n) {
            str_add(&msg, L"\n");
            cli_print(msg.p, true);
        }
        json_free(&j);
    }
    if (!msg.n)
        cli_print(reply->p, true);
    str_free(&msg);
}

static int run_privacy_capture_pipeline(WCHAR **cap_av, int cap_ac, const WCHAR *out_path,
                                        bool whole_line, bool blur, const WCHAR *beautify,
                                        const WCHAR *beautify_pad, const WCHAR *beautify_frame,
                                        bool once, bool json)
{
    Str cap_reply = {0};
    int cap_rc = cli_run_daemon_cmd(cap_ac, cap_av, false, once, json, &cap_reply);
    if (cap_rc == -10) {
        str_free(&cap_reply);
        return EXIT_FAIL;
    }
    if (cap_rc != EXIT_OK) {
        cli_print_daemon_err(json, &cap_reply);
        str_free(&cap_reply);
        return cap_rc;
    }
    Str raw_temp = {0};
    cli_extract_json_str(cap_reply.p, L"/file", &raw_temp);
    str_free(&cap_reply);
    if (!raw_temp.n) {
        str_free(&raw_temp);
        cli_print_fail(json, EXIT_FAIL, L"capture_failed", T(NO_CONNECT));
        return EXIT_FAIL;
    }
    WCHAR priv_tmp[MAX_PATH * 2];
    const WCHAR *priv_out = out_path;
    if (beautify) {
        if (!cli_make_temp_file(L"mica_priv_bt", L".png", priv_tmp, COUNTOF(priv_tmp))) {
            DeleteFileW(raw_temp.p);
            str_free(&raw_temp);
            cli_print_fail(json, EXIT_FAIL, L"failed", L"Cannot create temporary file\n");
            return EXIT_FAIL;
        }
        priv_out = priv_tmp;
    }
    Str args = {0}, out = {0};
    str_add(&args, L" --privacy-file ");
    str_add_quoted(&args, raw_temp.p);
    str_add(&args, L" ");
    str_add_quoted(&args, priv_out);
    if (whole_line) str_add(&args, L" --whole-line");
    if (blur) str_add(&args, L" --blur");
    if (json) str_add(&args, L" --json");
    int rc = cli_spawn_helper_pipe(args.p, &out, 120000);
    str_free(&args);
    DeleteFileW(raw_temp.p);
    str_free(&raw_temp);
    if (rc < 0) {
        if (beautify)
            DeleteFileW(priv_tmp);
        str_free(&out);
        cli_print_fail(json, EXIT_FAIL, L"spawn", T(CANNOT_START));
        return EXIT_FAIL;
    }
    if (!beautify || rc != EXIT_OK) {
        if (beautify)
            DeleteFileW(priv_tmp);
        if (out.p)
            cli_print(out.p, rc != EXIT_OK && !json);
        str_free(&out);
        return rc;
    }
    str_free(&out);
    Str bargs = {0}, bout = {0};
    str_add(&bargs, L" --annotate ");
    str_add_quoted(&bargs, priv_tmp);
    str_add(&bargs, L" - ");
    str_add_quoted(&bargs, out_path);
    str_add(&bargs, L" --beautify ");
    str_add_quoted(&bargs, beautify);
    if (beautify_pad) {
        str_add(&bargs, L" --beautify-pad ");
        str_add_quoted(&bargs, beautify_pad);
    }
    if (beautify_frame) {
        str_add(&bargs, L" --beautify-frame ");
        str_add_quoted(&bargs, beautify_frame);
    }
    if (json)
        str_add(&bargs, L" --json");
    rc = cli_spawn_helper_pipe(bargs.p, &bout, 120000);
    str_free(&bargs);
    DeleteFileW(priv_tmp);
    if (rc < 0) {
        str_free(&bout);
        cli_print_fail(json, EXIT_FAIL, L"spawn", T(CANNOT_START));
        return EXIT_FAIL;
    }
    if (bout.p)
        cli_print(bout.p, rc != EXIT_OK && !json);
    str_free(&bout);
    return rc;
}

int cli_cmd_privacy(int ac, WCHAR **av, bool json)
{
    const WCHAR *image = NULL, *window = NULL, *rect = NULL, *monitor = NULL, *timeout = NULL, *out_arg = NULL;
    bool full = false, wait = false, temp = false, whole_line = false, blur = false, once = false;
    for (int i = 1; i < ac; i++) {
        const WCHAR **val = NULL;
        if (arg_eq(av[i], L"--image")) val = &image;
        else if (arg_eq(av[i], L"--window")) val = &window;
        else if (arg_eq(av[i], L"--rect")) val = &rect;
        else if (arg_eq(av[i], L"--monitor")) val = &monitor;
        else if (arg_eq(av[i], L"--timeout")) val = &timeout;
        else if (arg_eq(av[i], L"--out")) val = &out_arg;
        else if (arg_eq(av[i], L"--full") && !full) { full = true; continue; }
        else if (arg_eq(av[i], L"--wait") && !wait) { wait = true; continue; }
        else if (arg_eq(av[i], L"--temp") && !temp) { temp = true; continue; }
        else if (arg_eq(av[i], L"--whole-line") && !whole_line) { whole_line = true; continue; }
        else if (arg_eq(av[i], L"--blur") && !blur) { blur = true; continue; }
        else if (arg_eq(av[i], L"--once") && !once) { once = true; continue; }
        else if (arg_eq(av[i], L"--json")) continue;
        else {
            Str err = {0};
            str_addf(&err, T(ERR_UNKNOWN_ARG), av[i]);
            cli_print_fail(json, EXIT_USAGE, L"usage", err.p ? err.p : L"");
            str_free(&err);
            return EXIT_USAGE;
        }
        if (*val || i + 1 >= ac) {
            Str err = {0};
            if (i + 1 >= ac)
                str_addf(&err, T(ERR_MISSING_VALUE), av[i]);
            else
                str_add(&err, T(ERR_OPT_CONFLICT));
            cli_print_fail(json, EXIT_USAGE, L"usage", err.p ? err.p : L"");
            str_free(&err);
            return EXIT_USAGE;
        }
        *val = av[++i];
    }
    int sources = (image != NULL) + full + (window != NULL) + (rect != NULL) + wait;
    if ((monitor && !full) || (timeout && !wait) || (out_arg && temp) || sources > 1) {
        cli_print_fail(json, EXIT_USAGE, L"usage", T(ERR_OPT_CONFLICT));
        return EXIT_USAGE;
    }
    if (!sources) {
        cli_print_fail(json, EXIT_USAGE, L"usage", T(ERR_NO_SOURCE));
        return EXIT_USAGE;
    }
    int tv = 0;
    if (timeout && !cli_parse_pos_int(timeout, 1, 3600, &tv)) {
        cli_print_fail(json, EXIT_USAGE, L"usage", T(ERR_TIMEOUT_VAL));
        return EXIT_USAGE;
    }
    if (!image && !wait && !cli_capture_allowed()) {
        cli_print_fail(json, EXIT_FORBIDDEN, L"forbidden", T(ERR_CLI_CAPTURE_OFF));
        return EXIT_FORBIDDEN;
    }
    if (!cli_ocr_ready()) {
        cli_print_fail(json, EXIT_FAIL, L"ocr_missing", T(ERR_OCR_MISSING));
        return EXIT_FAIL;
    }
    WCHAR out_path[MAX_PATH * 2];
    if (!cli_resolve_out(out_arg, temp || !out_arg, L"mica_privacy", L".png", out_path, COUNTOF(out_path))) {
        cli_print_fail(json, EXIT_FAIL, L"failed", L"Invalid output path\n");
        return EXIT_FAIL;
    }
    if (image) {
        WCHAR abs_in[MAX_PATH * 2];
        DWORD gn = GetFullPathNameW(image, COUNTOF(abs_in), abs_in, NULL);
        const WCHAR *in_target = (gn && gn < COUNTOF(abs_in)) ? abs_in : image;
        Str args = {0}, out = {0};
        str_add(&args, L" --privacy-file ");
        str_add_quoted(&args, in_target);
        str_add(&args, L" ");
        str_add_quoted(&args, out_path);
        if (whole_line) str_add(&args, L" --whole-line");
        if (blur) str_add(&args, L" --blur");
        if (json) str_add(&args, L" --json");
        int rc = cli_spawn_helper_pipe(args.p, &out, 120000);
        str_free(&args);
        if (rc < 0) {
            str_free(&out);
            cli_print_fail(json, EXIT_FAIL, L"spawn", T(CANNOT_START));
            return EXIT_FAIL;
        }
        if (out.p)
            cli_print(out.p, rc != EXIT_OK && !json);
        str_free(&out);
        return rc;
    }
    WCHAR *cap_av[14];
    int cap_ac = 0;
    cap_av[cap_ac++] = L"capture";
    if (full) {
        cap_av[cap_ac++] = L"--full";
        if (monitor) {
            cap_av[cap_ac++] = L"--monitor";
            cap_av[cap_ac++] = (WCHAR *)monitor;
        }
    } else if (window) {
        cap_av[cap_ac++] = L"--window";
        cap_av[cap_ac++] = (WCHAR *)window;
    } else if (rect) {
        cap_av[cap_ac++] = L"--rect";
        cap_av[cap_ac++] = (WCHAR *)rect;
    } else {
        cap_av[cap_ac++] = L"--wait";
        if (timeout) {
            cap_av[cap_ac++] = L"--timeout";
            cap_av[cap_ac++] = (WCHAR *)timeout;
        }
    }
    cap_av[cap_ac++] = L"--temp";
    cap_av[cap_ac++] = L"--json";
    if (once)
        cap_av[cap_ac++] = L"--once";
    return run_privacy_capture_pipeline(cap_av, cap_ac, out_path, whole_line, blur, NULL, NULL, NULL, once, json);
}

int cli_cmd_capture_privacy(int ac, WCHAR **av, bool json)
{
    const WCHAR *window = NULL, *rect = NULL, *monitor = NULL, *timeout = NULL, *delay = NULL,
                *out_arg = NULL, *max_w = NULL, *beautify = NULL, *beautify_pad = NULL, *beautify_frame = NULL;
    bool full = false, wait = false, temp = false, clip = false, pin = false, once = false;
    bool privacy = false, whole_line = false, blur = false;
    for (int i = 1; i < ac; i++) {
        const WCHAR **val = NULL;
        if (arg_eq(av[i], L"--window")) val = &window;
        else if (arg_eq(av[i], L"--rect")) val = &rect;
        else if (arg_eq(av[i], L"--monitor")) val = &monitor;
        else if (arg_eq(av[i], L"--timeout")) val = &timeout;
        else if (arg_eq(av[i], L"--delay")) val = &delay;
        else if (arg_eq(av[i], L"--out")) val = &out_arg;
        else if (arg_eq(av[i], L"--max-width")) val = &max_w;
        else if (arg_eq(av[i], L"--beautify")) val = &beautify;
        else if (arg_eq(av[i], L"--beautify-pad")) val = &beautify_pad;
        else if (arg_eq(av[i], L"--beautify-frame")) val = &beautify_frame;
        else if (arg_eq(av[i], L"--full") && !full) { full = true; continue; }
        else if (arg_eq(av[i], L"--wait") && !wait) { wait = true; continue; }
        else if (arg_eq(av[i], L"--temp") && !temp) { temp = true; continue; }
        else if (arg_eq(av[i], L"--clip") && !clip) { clip = true; continue; }
        else if (arg_eq(av[i], L"--pin") && !pin) { pin = true; continue; }
        else if (arg_eq(av[i], L"--privacy") && !privacy) { privacy = true; continue; }
        else if (arg_eq(av[i], L"--privacy-line") && !whole_line) { whole_line = true; continue; }
        else if (arg_eq(av[i], L"--blur") && !blur) { blur = true; continue; }
        else if (arg_eq(av[i], L"--once") && !once) { once = true; continue; }
        else if (arg_eq(av[i], L"--json")) continue;
        else {
            Str err = {0};
            str_addf(&err, T(ERR_UNKNOWN_ARG), av[i]);
            cli_print_fail(json, EXIT_USAGE, L"usage", err.p ? err.p : L"");
            str_free(&err);
            return EXIT_USAGE;
        }
        if (*val || i + 1 >= ac) {
            Str err = {0};
            if (i + 1 >= ac)
                str_addf(&err, T(ERR_MISSING_VALUE), av[i]);
            else
                str_add(&err, T(ERR_OPT_CONFLICT));
            cli_print_fail(json, EXIT_USAGE, L"usage", err.p ? err.p : L"");
            str_free(&err);
            return EXIT_USAGE;
        }
        *val = av[++i];
    }
    int sources = full + (window != NULL) + (rect != NULL) + wait;
    if (!sources) {
        cli_print_fail(json, EXIT_USAGE, L"usage", T(ERR_NO_SOURCE));
        return EXIT_USAGE;
    }
    if (!privacy || clip || pin || (monitor && !full) || (timeout && !wait) || (out_arg && temp) ||
        sources > 1 || ((beautify_pad || beautify_frame) && !beautify)) {
        cli_print_fail(json, EXIT_USAGE, L"usage", T(ERR_OPT_CONFLICT));
        return EXIT_USAGE;
    }
    if ((beautify && !beautify_parse_preset(beautify, NULL)) ||
        (beautify_pad && !beautify_parse_padding(beautify_pad, NULL)) ||
        (beautify_frame && !beautify_parse_frame(beautify_frame, NULL))) {
        cli_print_fail(json, EXIT_USAGE, L"usage", T(ERR_BEAUTIFY));
        return EXIT_USAGE;
    }
    int tv = 0;
    if (timeout && !cli_parse_pos_int(timeout, 1, 3600, &tv)) {
        cli_print_fail(json, EXIT_USAGE, L"usage", T(ERR_TIMEOUT_VAL));
        return EXIT_USAGE;
    }
    int dv = 0;
    if (delay && !cli_parse_pos_int(delay, 1, 60, &dv)) {
        cli_print_fail(json, EXIT_USAGE, L"usage", T(ERR_DELAY_VAL));
        return EXIT_USAGE;
    }
    int mw = 0;
    if (max_w && !cli_parse_pos_int(max_w, 16, 16384, &mw)) {
        cli_print_fail(json, EXIT_USAGE, L"usage", T(ERR_MAX_WIDTH));
        return EXIT_USAGE;
    }
    if (!wait && !cli_capture_allowed()) {
        cli_print_fail(json, EXIT_FORBIDDEN, L"forbidden", T(ERR_CLI_CAPTURE_OFF));
        return EXIT_FORBIDDEN;
    }
    if (!cli_ocr_ready()) {
        cli_print_fail(json, EXIT_FAIL, L"ocr_missing", T(ERR_OCR_MISSING));
        return EXIT_FAIL;
    }
    WCHAR out_path[MAX_PATH * 2];
    if (!cli_resolve_out(out_arg, temp || !out_arg, L"mica_privacy", L".png", out_path, COUNTOF(out_path))) {
        cli_print_fail(json, EXIT_FAIL, L"failed", L"Invalid output path\n");
        return EXIT_FAIL;
    }
    WCHAR *cap_av[18];
    int cap_ac = 0;
    cap_av[cap_ac++] = L"capture";
    if (full) {
        cap_av[cap_ac++] = L"--full";
        if (monitor) { cap_av[cap_ac++] = L"--monitor"; cap_av[cap_ac++] = (WCHAR *)monitor; }
    } else if (window) {
        cap_av[cap_ac++] = L"--window"; cap_av[cap_ac++] = (WCHAR *)window;
    } else if (rect) {
        cap_av[cap_ac++] = L"--rect"; cap_av[cap_ac++] = (WCHAR *)rect;
    } else if (wait) {
        cap_av[cap_ac++] = L"--wait";
        if (timeout) { cap_av[cap_ac++] = L"--timeout"; cap_av[cap_ac++] = (WCHAR *)timeout; }
    }
    if (delay) { cap_av[cap_ac++] = L"--delay"; cap_av[cap_ac++] = (WCHAR *)delay; }
    if (max_w) { cap_av[cap_ac++] = L"--max-width"; cap_av[cap_ac++] = (WCHAR *)max_w; }
    cap_av[cap_ac++] = L"--temp";
    cap_av[cap_ac++] = L"--json";
    if (once) cap_av[cap_ac++] = L"--once";
    return run_privacy_capture_pipeline(cap_av, cap_ac, out_path, whole_line, blur, beautify, beautify_pad, beautify_frame, once, json);
}
