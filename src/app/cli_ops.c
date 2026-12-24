/* Mica.com operational subcommands: record, annotate, scroll, and update. */
#include "app/cli_internal.h"
#include "core/config.h"
#include "core/lang.h"
#include "record/rec.h"
#include "net/update.h"

int cli_cmd_record(int ac, WCHAR **av, bool json)
{
    const WCHAR *monitor = NULL, *window = NULL, *rect = NULL, *format = NULL, *fps_s = NULL,
                *audio = NULL, *dur_s = NULL, *out_arg = NULL;
    bool start = false, status = false, stop = false, full = false, temp = false;
    bool cursor_on = false, cursor_off = false, click_fx = false;
    for (int i = 1; i < ac; i++) {
        const WCHAR **val = NULL;
        if (arg_eq(av[i], L"--monitor")) val = &monitor;
        else if (arg_eq(av[i], L"--window")) val = &window;
        else if (arg_eq(av[i], L"--rect")) val = &rect;
        else if (arg_eq(av[i], L"--format")) val = &format;
        else if (arg_eq(av[i], L"--fps")) val = &fps_s;
        else if (arg_eq(av[i], L"--audio")) val = &audio;
        else if (arg_eq(av[i], L"--duration")) val = &dur_s;
        else if (arg_eq(av[i], L"--out")) val = &out_arg;
        else if (arg_eq(av[i], L"--start") && !start) { start = true; continue; }
        else if (arg_eq(av[i], L"--status") && !status) { status = true; continue; }
        else if (arg_eq(av[i], L"--stop") && !stop) { stop = true; continue; }
        else if (arg_eq(av[i], L"--full") && !full) { full = true; continue; }
        else if (arg_eq(av[i], L"--temp") && !temp) { temp = true; continue; }
        else if (arg_eq(av[i], L"--cursor") && !cursor_on) { cursor_on = true; continue; }
        else if (arg_eq(av[i], L"--no-cursor") && !cursor_off) { cursor_off = true; continue; }
        else if (arg_eq(av[i], L"--click-fx") && !click_fx) { click_fx = true; continue; }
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
    int ctl = start + status + stop;
    if (ctl > 1) {
        cli_print_fail(json, EXIT_USAGE, L"usage", T(ERR_OPT_CONFLICT));
        return EXIT_USAGE;
    }
    if (status || stop) {
        if (full || monitor || window || rect || format || fps_s || audio || dur_s || out_arg || temp ||
            cursor_on || cursor_off || click_fx) {
            cli_print_fail(json, EXIT_USAGE, L"usage", T(ERR_OPT_CONFLICT));
            return EXIT_USAGE;
        }
        HWND rh = FindWindowW(REC_CLI_CLASS, NULL);
        if (!rh) {
            cli_print_fail(json, EXIT_NOTHING, L"no_recording", T(ERR_REC_NONE));
            return EXIT_NOTHING;
        }
        Str reply = {0};
        int rc;
        if (status) {
            WCHAR *sa[] = {L"_status"};
            rc = ipc_call(rh, 1, sa, &reply);
        } else {
            WCHAR *sa[] = {L"_stop", L"--wait", L"--timeout", L"60"};
            rc = ipc_call(rh, 4, sa, &reply);
        }
        if (rc == -3) {
            str_free(&reply);
            cli_print_fail(json, EXIT_TIMEOUT, L"timeout", T(ERR_TIMEOUT));
            return EXIT_TIMEOUT;
        }
        if (rc < 0) {
            str_free(&reply);
            cli_print_fail(json, EXIT_FAIL, rc == -2 ? L"gone" : L"ipc", rc == -2 ? T(GONE) : T(NO_CONNECT));
            return EXIT_FAIL;
        }
        if (json) {
            if (reply.p)
                cli_print(reply.p, false);
        } else if (status) {
            Str fp = {0};
            cli_extract_json_str(reply.p, L"/file", &fp);
            if (fp.n) {
                Str m = {0};
                str_addf(&m, T(REC_STARTED), fp.p);
                cli_print(m.p, false);
                str_free(&m);
            } else if (reply.p) {
                cli_print(reply.p, false);
            }
            str_free(&fp);
        } else {
            Str fp = {0};
            cli_extract_json_str(reply.p, L"/file", &fp);
            if (rc == EXIT_OK && fp.n) {
                Str m = {0};
                str_addf(&m, T(REC_DONE), fp.p);
                cli_print(m.p, false);
                str_free(&m);
            } else if (reply.p) {
                cli_print(reply.p, rc != EXIT_OK);
            }
            str_free(&fp);
        }
        str_free(&reply);
        return rc;
    }

    int sources = full + (window != NULL) + (rect != NULL);
    if ((monitor && !full) || (out_arg && temp) || (cursor_on && cursor_off) || sources > 1) {
        cli_print_fail(json, EXIT_USAGE, L"usage", T(ERR_OPT_CONFLICT));
        return EXIT_USAGE;
    }
    int dur = 0;
    if (dur_s) {
        if (!cli_parse_pos_int(dur_s, 1, 300, &dur)) {
            cli_print_fail(json, EXIT_USAGE, L"usage", T(ERR_DURATION));
            return EXIT_USAGE;
        }
    } else if (!start) {
        cli_print_fail(json, EXIT_USAGE, L"usage", T(ERR_DURATION));
        return EXIT_USAGE;
    }
    bool is_gif = false;
    if (format) {
        if (arg_eq(format, L"gif")) is_gif = true;
        else if (!arg_eq(format, L"mp4")) {
            cli_print_fail(json, EXIT_USAGE, L"usage", T(ERR_OPT_CONFLICT));
            return EXIT_USAGE;
        }
    } else if (out_arg) {
        int on = lstrlenW(out_arg);
        if (on > 4 && arg_eq(out_arg + on - 4, L".gif"))
            is_gif = true;
    }
    int fps = is_gif ? 15 : 30;
    if (fps_s && !cli_parse_pos_int(fps_s, 5, 60, &fps)) {
        cli_print_fail(json, EXIT_USAGE, L"usage", T(ERR_FPS));
        return EXIT_USAGE;
    }
    const WCHAR *aud = audio ? audio : L"off";
    if (!arg_eq(aud, L"off") && !arg_eq(aud, L"sys") && !arg_eq(aud, L"mic") && !arg_eq(aud, L"both")) {
        cli_print_fail(json, EXIT_USAGE, L"usage", T(ERR_AUDIO));
        return EXIT_USAGE;
    }
    if (is_gif && !arg_eq(aud, L"off")) {
        cli_print_fail(json, EXIT_USAGE, L"usage", T(ERR_OPT_CONFLICT));
        return EXIT_USAGE;
    }
    if (!cli_capture_allowed()) {
        cli_print_fail(json, EXIT_FORBIDDEN, L"forbidden", T(ERR_CLI_CAPTURE_OFF));
        return EXIT_FORBIDDEN;
    }

    RECT rc;
    int rrc = cli_resolve_region(full || !sources, monitor, window, rect, json, &rc, NULL);
    if (rrc != EXIT_OK)
        return rrc;

    WCHAR out_path[MAX_PATH * 2];
    if (!cli_resolve_out(out_arg, temp || !out_arg, L"mica_rec", is_gif ? L".gif" : L".mp4", out_path, COUNTOF(out_path))) {
        cli_print_fail(json, EXIT_FAIL, L"failed", L"Invalid output path\n");
        return EXIT_FAIL;
    }

    Str args = {0};
    str_addf(&args, L" --record-cli %s %d %d %d %d %s %d %s %d %d %d ",
             start ? L"async" : L"sync",
             (int)rc.left, (int)rc.top, (int)(rc.right - rc.left), (int)(rc.bottom - rc.top),
             is_gif ? L"gif" : L"mp4", fps, aud, cursor_off ? 0 : 1, click_fx ? 1 : 0, dur);
    str_add_quoted(&args, out_path);

    if (!start) {
        if (json)
            str_add(&args, L" --json");
        Str out = {0};
        DWORD wms = (DWORD)(dur + 60) * 1000u;
        int code = cli_spawn_helper_pipe(args.p, &out, wms);
        str_free(&args);
        if (code < 0) {
            str_free(&out);
            cli_print_fail(json, EXIT_FAIL, L"spawn", T(CANNOT_START));
            return EXIT_FAIL;
        }
        if (out.p)
            cli_print(out.p, code != EXIT_OK && !json);
        str_free(&out);
        return code;
    }

    if (FindWindowW(REC_CLI_CLASS, NULL)) {
        str_free(&args);
        cli_print_fail(json, EXIT_FAIL, L"rec_busy", T(ERR_REC_BUSY));
        return EXIT_FAIL;
    }
    WCHAR exe[MAX_PATH];
    if (!cli_exe_path(exe, COUNTOF(exe)) || GetFileAttributesW(exe) == INVALID_FILE_ATTRIBUTES) {
        str_free(&args);
        cli_print_fail(json, EXIT_FAIL, L"missing_exe", T(NO_EXE));
        return EXIT_FAIL;
    }
    Str cmd = {0};
    str_add_quoted(&cmd, exe);
    str_add(&cmd, args.p);
    str_free(&args);

    STARTUPINFOW si = {sizeof si};
    PROCESS_INFORMATION pi = {0};
    BOOL ok = cmd.p && CreateProcessW(exe, cmd.p, NULL, NULL, FALSE, CREATE_BREAKAWAY_FROM_JOB, NULL, NULL, &si, &pi);
    if (!ok && cmd.p)
        ok = CreateProcessW(exe, cmd.p, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi);
    str_free(&cmd);
    if (!ok) {
        cli_print_fail(json, EXIT_FAIL, L"spawn", T(CANNOT_START));
        return EXIT_FAIL;
    }

    Str st_reply = {0};
    bool ready = false;
    ULONGLONG t0 = GetTickCount64();
    while ((GetTickCount64() - t0) < 10000ull) {
        if (WaitForSingleObject(pi.hProcess, 25) == WAIT_OBJECT_0)
            break;
        HWND rh = FindWindowW(REC_CLI_CLASS, NULL);
        if (rh) {
            str_free(&st_reply);
            WCHAR *sa[] = {L"_status"};
            if (ipc_call(rh, 1, sa, &st_reply) == EXIT_OK && st_reply.n) {
                Str st = {0};
                if (cli_extract_json_str(st_reply.p, L"/state", &st) &&
                    st.p && (arg_eq(st.p, L"recording") || arg_eq(st.p, L"stopping"))) {
                    ready = true;
                    str_free(&st);
                    break;
                }
                str_free(&st);
            }
        }
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (!ready) {
        str_free(&st_reply);
        cli_print_fail(json, EXIT_FAIL, L"start_failed", T(START_FAILED));
        return EXIT_FAIL;
    }
    if (json) {
        cli_print(st_reply.p, false);
    } else {
        Str m = {0};
        str_addf(&m, T(REC_STARTED), out_path);
        cli_print(m.p, false);
        str_free(&m);
    }
    str_free(&st_reply);
    return EXIT_OK;
}

static bool cli_write_utf8_file(const WCHAR *path, const WCHAR *text)
{
    int len = text ? lstrlenW(text) : 0;
    if (len <= 0)
        return false;
    int bn = WideCharToMultiByte(CP_UTF8, 0, text, len, NULL, 0, NULL, NULL);
    char *b = bn > 0 ? mem_alloc((size_t)bn) : NULL;
    if (!b)
        return false;
    WideCharToMultiByte(CP_UTF8, 0, text, len, b, bn, NULL, NULL);
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD wr = 0;
    bool ok = f != INVALID_HANDLE_VALUE && WriteFile(f, b, (DWORD)bn, &wr, NULL) && wr == (DWORD)bn;
    if (f != INVALID_HANDLE_VALUE)
        CloseHandle(f);
    mem_free(b);
    return ok;
}

static bool cli_read_stdin_to_file(const WCHAR *path)
{
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    if (!in || in == INVALID_HANDLE_VALUE)
        return false;
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return false;
    char buf[4096];
    DWORD total = 0, rd = 0, wr = 0;
    bool ok = true;
    while (ReadFile(in, buf, sizeof buf, &rd, NULL) && rd > 0) {
        total += rd;
        if (total > (16u << 20) || !WriteFile(f, buf, rd, &wr, NULL) || wr != rd) {
            ok = false;
            break;
        }
    }
    CloseHandle(f);
    if (!ok || !total) {
        DeleteFileW(path);
        return false;
    }
    return true;
}

int cli_cmd_annotate(int ac, WCHAR **av, bool json)
{
    const WCHAR *image = NULL, *spec = NULL, *ops = NULL, *out_arg = NULL;
    const WCHAR *beautify = NULL, *beautify_pad = NULL, *beautify_frame = NULL;
    bool use_stdin = false, temp = false;
    for (int i = 1; i < ac; i++) {
        const WCHAR **val = NULL;
        if (arg_eq(av[i], L"--image")) val = &image;
        else if (arg_eq(av[i], L"--spec")) val = &spec;
        else if (arg_eq(av[i], L"--ops")) val = &ops;
        else if (arg_eq(av[i], L"--out")) val = &out_arg;
        else if (arg_eq(av[i], L"--beautify")) val = &beautify;
        else if (arg_eq(av[i], L"--beautify-pad")) val = &beautify_pad;
        else if (arg_eq(av[i], L"--beautify-frame")) val = &beautify_frame;
        else if (arg_eq(av[i], L"--stdin") && !use_stdin) { use_stdin = true; continue; }
        else if (arg_eq(av[i], L"--temp") && !temp) { temp = true; continue; }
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
    int specs = (spec != NULL) + (ops != NULL) + use_stdin;
    if (!image || specs > 1 || (specs == 0 && !beautify) || ((beautify_pad || beautify_frame) && !beautify && specs == 0) ||
        (out_arg && temp)) {
        cli_print_fail(json, EXIT_USAGE, L"usage", T(ERR_OPT_CONFLICT));
        return EXIT_USAGE;
    }
    if ((beautify && !beautify_parse_preset(beautify, NULL)) ||
        (beautify_pad && !beautify_parse_padding(beautify_pad, NULL)) ||
        (beautify_frame && !beautify_parse_frame(beautify_frame, NULL))) {
        cli_print_fail(json, EXIT_USAGE, L"usage", T(ERR_BEAUTIFY));
        return EXIT_USAGE;
    }

    WCHAR abs_in[MAX_PATH * 2], out_path[MAX_PATH * 2], spec_path[MAX_PATH * 2];
    DWORD gn = GetFullPathNameW(image, COUNTOF(abs_in), abs_in, NULL);
    const WCHAR *in_target = (gn && gn < COUNTOF(abs_in)) ? abs_in : image;
    if (!cli_resolve_out(out_arg, temp || !out_arg, L"mica_ann", L".png", out_path, COUNTOF(out_path))) {
        cli_print_fail(json, EXIT_FAIL, L"failed", L"Invalid output path\n");
        return EXIT_FAIL;
    }

    bool del_spec = false;
    if (specs == 0 || (spec && arg_eq(spec, L"-"))) {
        lstrcpyW(spec_path, L"-");
    } else if (spec) {
        DWORD sn = GetFullPathNameW(spec, COUNTOF(spec_path), spec_path, NULL);
        if (!sn || (int)sn >= COUNTOF(spec_path))
            lstrcpynW(spec_path, spec, COUNTOF(spec_path));
    } else {
        if (!cli_make_temp_file(L"mica_spec", L".json", spec_path, COUNTOF(spec_path))) {
            cli_print_fail(json, EXIT_FAIL, L"failed", L"Cannot create temporary spec file\n");
            return EXIT_FAIL;
        }
        bool wok = ops ? cli_write_utf8_file(spec_path, ops) : cli_read_stdin_to_file(spec_path);
        if (!wok) {
            DeleteFileW(spec_path);
            cli_print_fail(json, EXIT_USAGE, L"bad_spec", T(ERR_BAD_SPEC));
            return EXIT_USAGE;
        }
        del_spec = true;
    }

    Str args = {0}, out = {0};
    str_add(&args, L" --annotate ");
    str_add_quoted(&args, in_target);
    str_add(&args, L" ");
    str_add_quoted(&args, spec_path);
    str_add(&args, L" ");
    str_add_quoted(&args, out_path);
    if (beautify) {
        str_add(&args, L" --beautify ");
        str_add_quoted(&args, beautify);
    }
    if (beautify_pad) {
        str_add(&args, L" --beautify-pad ");
        str_add_quoted(&args, beautify_pad);
    }
    if (beautify_frame) {
        str_add(&args, L" --beautify-frame ");
        str_add_quoted(&args, beautify_frame);
    }
    if (json)
        str_add(&args, L" --json");
    int rc = cli_spawn_helper_pipe(args.p, &out, 120000);
    str_free(&args);
    if (del_spec)
        DeleteFileW(spec_path);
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

int cli_cmd_scroll(int ac, WCHAR **av, bool json)
{
    const WCHAR *monitor = NULL, *window = NULL, *rect = NULL, *steps_s = NULL, *wheel_s = NULL,
                *delay_s = NULL, *max_h_s = NULL, *max_w_s = NULL, *timeout_s = NULL,
                *scroll_at_s = NULL, *out_arg = NULL;
    bool full = false, temp = false, horizontal = false;
    for (int i = 1; i < ac; i++) {
        const WCHAR **val = NULL;
        if (arg_eq(av[i], L"--monitor")) val = &monitor;
        else if (arg_eq(av[i], L"--window")) val = &window;
        else if (arg_eq(av[i], L"--rect")) val = &rect;
        else if (arg_eq(av[i], L"--steps")) val = &steps_s;
        else if (arg_eq(av[i], L"--wheel")) val = &wheel_s;
        else if (arg_eq(av[i], L"--delay")) val = &delay_s;
        else if (arg_eq(av[i], L"--max-height")) val = &max_h_s;
        else if (arg_eq(av[i], L"--max-width")) val = &max_w_s;
        else if (arg_eq(av[i], L"--timeout")) val = &timeout_s;
        else if (arg_eq(av[i], L"--scroll-at")) val = &scroll_at_s;
        else if (arg_eq(av[i], L"--horizontal") && !horizontal) { horizontal = true; continue; }
        else if (arg_eq(av[i], L"--out")) val = &out_arg;
        else if (arg_eq(av[i], L"--full") && !full) { full = true; continue; }
        else if (arg_eq(av[i], L"--temp") && !temp) { temp = true; continue; }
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
    int sources = full + (window != NULL) + (rect != NULL);
    if ((monitor && !full) || (out_arg && temp) || sources != 1) {
        cli_print_fail(json, EXIT_USAGE, L"usage", T(ERR_OPT_CONFLICT));
        return EXIT_USAGE;
    }
    int steps = 30, wheel = -3, delay_ms = 250, max_h = 0, max_w = 0, timeout = 30;
    if (steps_s && !cli_parse_pos_int(steps_s, 1, 500, &steps)) {
        cli_print_fail(json, EXIT_USAGE, L"usage", T(ERR_SCROLL_STEPS));
        return EXIT_USAGE;
    }
    if (wheel_s && (!cli_parse_signed_int(wheel_s, -50, 50, &wheel) || wheel == 0)) {
        cli_print_fail(json, EXIT_USAGE, L"usage", T(ERR_SCROLL_WHEEL));
        return EXIT_USAGE;
    }
    if (delay_s && !cli_parse_pos_int(delay_s, 50, 5000, &delay_ms)) {
        cli_print_fail(json, EXIT_USAGE, L"usage", T(ERR_SCROLL_DELAY));
        return EXIT_USAGE;
    }
    if (max_h_s && !cli_parse_pos_int(max_h_s, 64, 32000, &max_h)) {
        cli_print_fail(json, EXIT_USAGE, L"usage", T(ERR_MAX_HEIGHT));
        return EXIT_USAGE;
    }
    if (max_w_s && !cli_parse_pos_int(max_w_s, 16, 16384, &max_w)) {
        cli_print_fail(json, EXIT_USAGE, L"usage", T(ERR_MAX_WIDTH));
        return EXIT_USAGE;
    }
    if (timeout_s && !cli_parse_pos_int(timeout_s, 1, 300, &timeout)) {
        cli_print_fail(json, EXIT_USAGE, L"usage", T(ERR_TIMEOUT_VAL));
        return EXIT_USAGE;
    }
    POINT scroll_pt = {0};
    bool has_scroll_at = false;
    if (scroll_at_s) {
        if (!cli_parse_point_arg(scroll_at_s, &scroll_pt)) {
            cli_print_fail(json, EXIT_USAGE, L"usage", T(ERR_BAD_POINT));
            return EXIT_USAGE;
        }
        has_scroll_at = true;
    }
    if (!cli_capture_allowed()) {
        cli_print_fail(json, EXIT_FORBIDDEN, L"forbidden", T(ERR_CLI_CAPTURE_OFF));
        return EXIT_FORBIDDEN;
    }
    RECT rc;
    HWND target = NULL;
    int rrc = cli_resolve_region(full, monitor, window, rect, json, &rc, &target);
    if (rrc != EXIT_OK)
        return rrc;
    if ((rc.right - rc.left) < 32 || (rc.bottom - rc.top) < 32) {
        cli_print_fail(json, EXIT_USAGE, L"scroll_small", T(ERR_SCROLL_SMALL));
        return EXIT_USAGE;
    }
    if (!has_scroll_at) {
        scroll_pt.x = (rc.left + rc.right) / 2;
        scroll_pt.y = (rc.top + rc.bottom) / 2;
    }
    WCHAR out_path[MAX_PATH * 2];
    if (!cli_resolve_out(out_arg, temp || !out_arg, L"mica_scroll", L".png", out_path, COUNTOF(out_path))) {
        cli_print_fail(json, EXIT_FAIL, L"failed", L"Invalid output path\n");
        return EXIT_FAIL;
    }
    Str args = {0}, out = {0};
    str_addf(&args, L" --scroll-cli %d %d %d %d %d %d %d %d %d %d %d %d ",
             (int)rc.left, (int)rc.top, (int)(rc.right - rc.left), (int)(rc.bottom - rc.top),
             (int)scroll_pt.x, (int)scroll_pt.y, steps, wheel, delay_ms, max_h, max_w, timeout);
    str_add_quoted(&args, out_path);
    str_addf(&args, L" %p", target);
    if (horizontal)
        str_add(&args, L" --horizontal");
    if (json)
        str_add(&args, L" --json");
    int code = cli_spawn_helper_pipe(args.p, &out, (DWORD)(timeout + 30) * 1000u);
    str_free(&args);
    if (code < 0) {
        str_free(&out);
        cli_print_fail(json, EXIT_FAIL, L"spawn", T(CANNOT_START));
        return EXIT_FAIL;
    }
    if (out.p)
        cli_print(out.p, code != EXIT_OK && !json);
    str_free(&out);
    return code;
}

/* `Mica update [--install] [--json]`: runs here, no background process needed. */
int cli_cmd_update(int ac, WCHAR **av, bool json)
{
    bool install = false;
    for (int i = 1; i < ac; i++) {
        if (arg_eq(av[i], L"--install")) {
            install = true;
        } else if (!arg_eq(av[i], L"--json")) {
            cli_print_fail(json, EXIT_USAGE, L"usage", T(UPD_USAGE));
            return EXIT_USAGE;
        }
    }
    static const WCHAR *kState[] = {L"error", L"none", L"latest", L"newer"};
    UpdateResult r;
    update_check(&r);
    bool installed = false;
    int code = r.state == UPD_ERROR ? EXIT_FAIL : EXIT_OK;
    if (install && r.state == UPD_NEWER) {
        WCHAR setup[MAX_PATH];
        if (!json)
            cli_print(T(DOWNLOADING), false);
        code = EXIT_FAIL;
        if (update_download(r.tag, setup, MAX_PATH, NULL, NULL)) {
            Str cmd = {0};
            update_setup_cmd(&cmd, setup);
            STARTUPINFOW si = {sizeof si};
            PROCESS_INFORMATION pi;
            if (cmd.p && CreateProcessW(setup, cmd.p, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
                DWORD rc = 1;
                WaitForSingleObject(pi.hProcess, 120000);
                if (GetExitCodeProcess(pi.hProcess, &rc) && rc == 0) {
                    installed = true;
                    code = EXIT_OK;
                }
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
            }
            str_free(&cmd);
            DeleteFileW(setup);
        }
    }
    Str out = {0};
    if (json) {
        str_addf(&out, L"{\"ok\":%s,\"state\":\"%s\",\"current\":\"%s\",\"latest\":\"%s\"",
                 code == EXIT_OK ? L"true" : L"false", kState[r.state], MICA_VERSION, r.tag);
        if (install)
            str_addf(&out, L",\"installed\":%s", installed ? L"true" : L"false");
        str_add(&out, L"}\n");
    } else if (installed) {
        str_addf(&out, T(UPDATED), r.tag);
    } else if (code != EXIT_OK) {
        str_add(&out, r.state == UPD_ERROR ? T(NET_FAILED) : T(UPD_FAILED));
    } else if (r.state == UPD_NEWER) {
        str_addf(&out, T(NEWER), r.tag, MICA_VERSION);
    } else if (r.state == UPD_NONE) {
        str_add(&out, T(NO_RELEASE));
    } else {
        str_addf(&out, T(LATEST), MICA_VERSION);
    }
    if (out.p)
        cli_print(out.p, code != EXIT_OK && !json);
    str_free(&out);
    return code;
}
