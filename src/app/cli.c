/* Mica.com: console front end. Handles local queries, starts the background process
 * when needed, forwards commands, prints replies and returns exit codes. */
#include "app/cli_internal.h"
#include "core/lang.h"
#include "translate/translate.h"
#include "shared/text/json.h"

void cli_print(const WCHAR *s, bool err)
{
    HANDLE h = GetStdHandle(err ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE);
    int n = lstrlenW(s);
    DWORD mode, w;
    if (!n || !h || h == INVALID_HANDLE_VALUE)
        return;
    if (GetConsoleMode(h, &mode)) { /* a real console: UTF-16 straight through, any code page */
        WriteConsoleW(h, s, (DWORD)n, &w, NULL);
        return;
    }
    int bn = WideCharToMultiByte(CP_UTF8, 0, s, n, NULL, 0, NULL, NULL); /* pipes and files get UTF-8 */
    char *b = bn > 0 ? mem_alloc((size_t)bn) : NULL;
    if (!b)
        return;
    WideCharToMultiByte(CP_UTF8, 0, s, n, b, bn, NULL, NULL);
    WriteFile(h, b, (DWORD)bn, &w, NULL);
    mem_free(b);
}

static void json_err(Str *out, int code, const WCHAR *kind, const WCHAR *msg)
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

void cli_print_fail(bool json, int code, const WCHAR *kind, const WCHAR *msg)
{
    if (!json) {
        cli_print(msg, true);
        return;
    }
    Str out = {0};
    json_err(&out, code, kind, msg);
    if (out.p)
        cli_print(out.p, false);
    str_free(&out);
}

static bool is_val_opt(const WCHAR *cmd, const WCHAR *opt)
{
    if (arg_eq(cmd, L"start") || cmd[0] == L'-') {
        int n = lstrlenW(opt);
        return n > 7 && arg_eq(opt + n - 7, L"-hotkey");
    }
    if (arg_eq(cmd, L"capture"))
        return arg_eq(opt, L"--rect") || arg_eq(opt, L"--out") || arg_eq(opt, L"--window") ||
               arg_eq(opt, L"--monitor") || arg_eq(opt, L"--max-width") || arg_eq(opt, L"--timeout") ||
               arg_eq(opt, L"--delay");
    if (arg_eq(cmd, L"ocr"))
        return arg_eq(opt, L"--image") || arg_eq(opt, L"--window") || arg_eq(opt, L"--rect") ||
               arg_eq(opt, L"--monitor") || arg_eq(opt, L"--timeout");
    if (arg_eq(cmd, L"privacy"))
        return arg_eq(opt, L"--image") || arg_eq(opt, L"--window") || arg_eq(opt, L"--rect") ||
               arg_eq(opt, L"--monitor") || arg_eq(opt, L"--timeout") || arg_eq(opt, L"--out");
    if (arg_eq(cmd, L"record"))
        return arg_eq(opt, L"--monitor") || arg_eq(opt, L"--window") || arg_eq(opt, L"--rect") ||
               arg_eq(opt, L"--format") || arg_eq(opt, L"--fps") || arg_eq(opt, L"--audio") ||
               arg_eq(opt, L"--duration") || arg_eq(opt, L"--out");
    if (arg_eq(cmd, L"annotate"))
        return arg_eq(opt, L"--image") || arg_eq(opt, L"--spec") || arg_eq(opt, L"--ops") ||
               arg_eq(opt, L"--out");
    if (arg_eq(cmd, L"scroll"))
        return arg_eq(opt, L"--monitor") || arg_eq(opt, L"--window") || arg_eq(opt, L"--rect") ||
               arg_eq(opt, L"--steps") || arg_eq(opt, L"--wheel") || arg_eq(opt, L"--delay") ||
               arg_eq(opt, L"--max-height") || arg_eq(opt, L"--max-width") || arg_eq(opt, L"--timeout") ||
               arg_eq(opt, L"--scroll-at") || arg_eq(opt, L"--out");
    if (arg_eq(cmd, L"windows"))
        return arg_eq(opt, L"--filter");
    if (arg_eq(cmd, L"clipboard"))
        return arg_eq(opt, L"--save");
    if (arg_eq(cmd, L"pin"))
        return arg_eq(opt, L"--pos") || arg_eq(opt, L"--close");
    if (arg_eq(cmd, L"pick"))
        return arg_eq(opt, L"--timeout");
    if (arg_eq(cmd, L"translate"))
        return arg_eq(opt, L"--text") || arg_eq(opt, L"--image") || arg_eq(opt, L"--from") ||
               arg_eq(opt, L"--to") || arg_eq(opt, L"--service");
    return false;
}

static bool has_flag(const WCHAR *cmd, int argc, WCHAR **argv, const WCHAR *name)
{
    for (int i = 1; i < argc; i++) {
        if (arg_eq(argv[i], name))
            return true;
        if (is_val_opt(cmd, argv[i]))
            i++;
    }
    return false;
}

static bool wants_help(const WCHAR *cmd, int argc, WCHAR **argv)
{
    for (int i = 1; i < argc; i++) {
        if (arg_eq(argv[i], L"--help") || arg_eq(argv[i], L"-h") || arg_eq(argv[i], L"/?"))
            return true;
        if (is_val_opt(cmd, argv[i]))
            i++;
    }
    return false;
}

static bool print_cmd_help(const WCHAR *cmd)
{
    const WCHAR *t = NULL;
    if (arg_eq(cmd, L"start")) t = T(HELP_START);
    else if (arg_eq(cmd, L"capture")) t = T(HELP_CAPTURE);
    else if (arg_eq(cmd, L"ocr")) t = T(HELP_OCR);
    else if (arg_eq(cmd, L"privacy")) t = T(HELP_PRIVACY);
    else if (arg_eq(cmd, L"record")) t = T(HELP_RECORD);
    else if (arg_eq(cmd, L"annotate")) t = T(HELP_ANNOTATE);
    else if (arg_eq(cmd, L"scroll")) t = T(HELP_SCROLL);
    else if (arg_eq(cmd, L"monitors")) t = T(HELP_MONITORS);
    else if (arg_eq(cmd, L"windows")) t = T(HELP_WINDOWS);
    else if (arg_eq(cmd, L"clipboard")) t = T(HELP_CLIPBOARD);
    else if (arg_eq(cmd, L"pin")) t = T(HELP_PIN);
    else if (arg_eq(cmd, L"pick")) t = T(HELP_PICK);
    else if (arg_eq(cmd, L"ruler")) t = T(HELP_RULER);
    else if (arg_eq(cmd, L"status")) t = T(HELP_STATUS);
    else if (arg_eq(cmd, L"settings")) t = T(HELP_SETTINGS);
    else if (arg_eq(cmd, L"quit") || arg_eq(cmd, L"exit")) t = T(HELP_QUIT);
    else if (arg_eq(cmd, L"update")) t = T(UPD_USAGE);
    else if (arg_eq(cmd, L"translate")) t = T(TR_USAGE);
    if (!t)
        return false;
    cli_print(t, false);
    return true;
}

bool cli_parse_pos_int(const WCHAR *s, int lo, int hi, int *out)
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

bool cli_parse_signed_int(const WCHAR *s, int lo, int hi, int *out)
{
    if (!s || !*s)
        return false;
    int sign = 1;
    if (*s == L'-') {
        sign = -1;
        s++;
    }
    if (!*s)
        return false;
    long long v = 0;
    for (; *s; s++) {
        if (*s < L'0' || *s > L'9' || v > 10000000LL)
            return false;
        v = v * 10 + (*s - L'0');
    }
    v *= sign;
    if (v < lo || v > hi)
        return false;
    *out = (int)v;
    return true;
}

static const WCHAR *parse_int_sep(const WCHAR *s, WCHAR sep, int *out)
{
    if (!s || (!(*s >= L'0' && *s <= L'9') && *s != L'-'))
        return NULL;
    int sign = 1;
    if (*s == L'-') {
        sign = -1;
        s++;
    }
    if (*s < L'0' || *s > L'9')
        return NULL;
    long long v = 0;
    while (*s >= L'0' && *s <= L'9') {
        if (v > 1000000LL)
            return NULL;
        v = v * 10 + (*s++ - L'0');
    }
    if (*s != sep)
        return NULL;
    *out = (int)(v * sign);
    return sep ? s + 1 : s;
}

bool cli_parse_rect_arg(const WCHAR *s, RECT *out)
{
    int x, y, w, h;
    s = parse_int_sep(s, L',', &x);
    s = parse_int_sep(s, L',', &y);
    s = parse_int_sep(s, L',', &w);
    s = parse_int_sep(s, 0, &h);
    if (!s || w <= 0 || h <= 0)
        return false;
    SetRect(out, x, y, x + w, y + h);
    return true;
}

bool cli_parse_point_arg(const WCHAR *s, POINT *out)
{
    int x, y;
    s = parse_int_sep(s, L',', &x);
    s = parse_int_sep(s, 0, &y);
    if (!s)
        return false;
    out->x = x;
    out->y = y;
    return true;
}

bool cli_make_temp_file(const WCHAR *prefix, const WCHAR *ext, WCHAR *out, int cap)
{
    static volatile LONG temp_seq = 0;
    WCHAR dir[MAX_PATH];
    DWORD dn = GetTempPathW(COUNTOF(dir), dir);
    if (!dn || dn >= COUNTOF(dir))
        return false;
    LONG seq = InterlockedIncrement(&temp_seq);
    if (lstrlenW(dir) + lstrlenW(prefix) + lstrlenW(ext) + 40 >= cap)
        return false;
    wsprintfW(out, L"%s%s_%lu_%lu_%lu%s", dir, prefix, (unsigned long)GetCurrentProcessId(),
              (unsigned long)GetTickCount(), (unsigned long)seq, ext);
    return true;
}

bool cli_resolve_out(const WCHAR *out_arg, bool temp, const WCHAR *prefix, const WCHAR *ext, WCHAR *out, int cap)
{
    if (temp || !out_arg)
        return cli_make_temp_file(prefix, ext, out, cap);
    int n = lstrlenW(out_arg);
    bool trailing = n > 0 && (out_arg[n - 1] == L'\\' || out_arg[n - 1] == L'/');
    DWORD gn = GetFullPathNameW(out_arg, (DWORD)cap, out, NULL);
    if (!gn || (int)gn >= cap)
        lstrcpynW(out, out_arg, cap);
    DWORD attr = GetFileAttributesW(out);
    if (trailing || (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY))) {
        int len = lstrlenW(out);
        if (len > 0 && out[len - 1] != L'\\' && out[len - 1] != L'/' && len + 1 < cap) {
            out[len++] = L'\\';
            out[len] = 0;
        }
        WCHAR name[96];
        wsprintfW(name, L"%s_%lu_%lu%s", prefix, (unsigned long)GetCurrentProcessId(), (unsigned long)GetTickCount(), ext);
        if (len + lstrlenW(name) >= cap)
            return false;
        lstrcpynW(out + len, name, cap - len);
    }
    return true;
}

bool cli_exe_path(WCHAR *exe, int cap)
{
    DWORD n = GetModuleFileNameW(NULL, exe, (DWORD)cap);
    WCHAR *dot = n && n < (DWORD)cap ? wcsrchr(exe, L'.') : NULL;
    if (!dot || (int)(dot - exe) + 5 > cap)
        return false;
    lstrcpyW(dot, L".exe");
    return true;
}

static bool has_pattern_file(const WCHAR *dir, const WCHAR *pattern)
{
    WCHAR q[MAX_PATH * 2];
    if (lstrlenW(dir) + lstrlenW(pattern) + 2 >= COUNTOF(q))
        return false;
    wsprintfW(q, L"%s\\%s", dir, pattern);
    WIN32_FIND_DATAW fd;
    HANDLE fh = FindFirstFileW(q, &fd);
    if (fh == INVALID_HANDLE_VALUE)
        return false;
    bool found = false;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
            found = true;
            break;
        }
    } while (FindNextFileW(fh, &fd));
    FindClose(fh);
    return found;
}

static bool cli_ocr_dir_ready(void)
{
    WCHAR exe[MAX_PATH];
    if (!cli_exe_path(exe, COUNTOF(exe)))
        return false;
    WCHAR *sl = wcsrchr(exe, L'\\');
    if (!sl || (int)(sl - exe) + 5 >= COUNTOF(exe))
        return false;
    lstrcpyW(sl + 1, L"ocr");
    return has_pattern_file(exe, L"onnxruntime.dll") && has_pattern_file(exe, L"*det*.onnx") &&
           has_pattern_file(exe, L"*rec*.onnx");
}

bool cli_capture_allowed(void)
{
    WCHAR ini[MAX_PATH];
    ini_path(ini, COUNTOF(ini));
    return ini[0] ? GetPrivateProfileIntW(L"Mica", L"cli_capture", 1, ini) != 0 : true;
}

int cli_spawn_helper_pipe(const WCHAR *args, Str *stdout_text, DWORD wait_ms)
{
    WCHAR exe[MAX_PATH];
    if (!cli_exe_path(exe, COUNTOF(exe)) || GetFileAttributesW(exe) == INVALID_FILE_ATTRIBUTES)
        return -1;
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
    HANDLE rd = NULL, wr = NULL;
    if (!CreatePipe(&rd, &wr, &sa, 0))
        return -1;
    if (!SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0)) {
        CloseHandle(rd);
        CloseHandle(wr);
        return -1;
    }
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING,
                             0, NULL);
    Str cmd = {0};
    str_add_quoted(&cmd, exe);
    str_add(&cmd, args);
    STARTUPINFOW si = {sizeof si};
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nul;
    si.hStdOutput = wr;
    si.hStdError = nul;
    PROCESS_INFORMATION pi = {0};
    HANDLE inherited[] = {wr, nul};
    bool ok = nul != INVALID_HANDLE_VALUE && cmd.p && spawn_inheriting(exe, cmd.p, &si, inherited, 2, &pi);
    CloseHandle(wr);
    if (nul != INVALID_HANDLE_VALUE)
        CloseHandle(nul);
    str_free(&cmd);
    if (!ok) {
        CloseHandle(rd);
        return -1;
    }
    int cap = 4096, len = 0;
    char *raw = stdout_text ? mem_alloc((size_t)cap) : NULL;
    char scratch[4096];
    for (;;) {
        DWORD got = 0;
        if (stdout_text && raw) {
            if (len + 4096 >= cap && cap < (8 << 20)) {
                int ncap = cap * 2;
                char *nr = mem_grow(raw, (size_t)ncap);
                if (nr) {
                    raw = nr;
                    cap = ncap;
                }
            }
            int room = cap - len - 1;
            if (room > 0) {
                if (!ReadFile(rd, raw + len, (DWORD)MINI(room, 4096), &got, NULL) || !got)
                    break;
                len += (int)got;
                continue;
            }
        }
        if (!ReadFile(rd, scratch, sizeof scratch, &got, NULL) || !got)
            break;
    }
    CloseHandle(rd);
    DWORD wait_res = WaitForSingleObject(pi.hProcess, wait_ms);
    DWORD rc = EXIT_FAIL;
    if (wait_res == WAIT_TIMEOUT) {
        TerminateProcess(pi.hProcess, EXIT_TIMEOUT);
        rc = EXIT_TIMEOUT;
    } else if (!GetExitCodeProcess(pi.hProcess, &rc)) {
        rc = EXIT_FAIL;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (stdout_text && raw && len > 0) {
        int wn = MultiByteToWideChar(CP_UTF8, 0, raw, len, NULL, 0);
        WCHAR *w = wn > 0 ? mem_alloc(((size_t)wn + 1) * sizeof(WCHAR)) : NULL;
        if (w) {
            MultiByteToWideChar(CP_UTF8, 0, raw, len, w, wn);
            str_addn(stdout_text, w, wn);
            mem_free(w);
        }
    }
    mem_free(raw);
    return (int)rc;
}

bool cli_ocr_ready(void)
{
    if (cli_ocr_dir_ready())
        return true;
    return cli_spawn_helper_pipe(L" --ocr-check", NULL, 120000) == EXIT_OK;
}

/* GUI translation only acknowledges opening the window/selection; data commands wait here. */
static bool translation_gui(int argc, WCHAR **argv)
{
    bool window = false, capture = false, json = false;
    for (int i = 1; i < argc; i++) {
        if (arg_eq(argv[i], L"--window") && !window && !capture) window = true;
        else if (arg_eq(argv[i], L"--capture") && !window && !capture) capture = true;
        else if (arg_eq(argv[i], L"--json") && !json) json = true;
        else return false;
    }
    return true;
}

/* once: `cmd --once`, the background process quits when that command and what it began are done */
static HWND spawn_daemon(int argc, WCHAR **argv, bool is_start, bool once, bool json)
{
    WCHAR exe[MAX_PATH];
    if (!cli_exe_path(exe, COUNTOF(exe)))
        return NULL;
    if (GetFileAttributesW(exe) == INVALID_FILE_ATTRIBUTES) {
        cli_print_fail(json, EXIT_FAIL, L"missing_exe", T(NO_EXE));
        return NULL;
    }
    Str cmd = {0};
    str_add_quoted(&cmd, exe);
    str_add(&cmd, once ? L" --daemon --once" : L" --daemon");
    if (is_start) /* so --gdi / hotkeys apply before anything is loaded */
        for (int i = 0; i < argc; i++) {
            str_add(&cmd, L" ");
            str_add_quoted(&cmd, argv[i]);
        }
    STARTUPINFOW si = {sizeof si};
    PROCESS_INFORMATION pi;
    /* Break away from the terminal's job object, if allowed, so closing the terminal keeps it running. */
    BOOL ok = cmd.p && CreateProcessW(exe, cmd.p, NULL, NULL, FALSE, CREATE_BREAKAWAY_FROM_JOB, NULL, NULL, &si, &pi);
    if (!ok && cmd.p)
        ok = CreateProcessW(exe, cmd.p, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi);
    str_free(&cmd);
    if (!ok) {
        cli_print_fail(json, EXIT_FAIL, L"spawn", T(CANNOT_START));
        return NULL;
    }
    HWND d = NULL;
    for (int i = 0; i < 1000 && !(d = ipc_find()); i++)
        if (WaitForSingleObject(pi.hProcess, 5) == WAIT_OBJECT_0) {
            DWORD code = EXIT_FAIL;
            GetExitCodeProcess(pi.hProcess, &code);
            if (code != EXIT_OK)
                break;
            Sleep(5); /* it lost a start race against another instance, whose window is on its way */
        }
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    if (!d)
        cli_print_fail(json, EXIT_FAIL, L"start_failed", T(START_FAILED));
    return d;
}

int cli_run_daemon_cmd(int ac, WCHAR **av, bool is_start, bool once, bool json, Str *reply)
{
    HWND d = ipc_find();
    if (!d) {
        d = spawn_daemon(ac, av, is_start, once, json);
        if (!d)
            return -10; /* spawn_daemon already printed error */
    }
    int code = ipc_call(d, ac, av, reply);
    if (code == -3) {
        WCHAR *ca[] = {L"_cancel"};
        Str dummy = {0};
        ipc_call(d, 1, ca, &dummy);
        str_free(&dummy);
        cli_print_fail(json, EXIT_TIMEOUT, L"timeout", T(ERR_TIMEOUT));
        return EXIT_TIMEOUT;
    }
    if (code < 0) {
        cli_print_fail(json, EXIT_FAIL, code == -2 ? L"gone" : L"ipc", code == -2 ? T(GONE) : T(NO_CONNECT));
        return EXIT_FAIL;
    }
    return code;
}

bool cli_extract_json_str(const WCHAR *json_text, const WCHAR *ptr, Str *out)
{
    Json j;
    if (!json_parse(&j, json_text ? json_text : L""))
        return false;
    int tok = json_pointer(&j, ptr);
    bool ok = tok >= 0 && json_string(&j, tok, out);
    json_free(&j);
    return ok;
}

int wmain(int argc, WCHAR **argv)
{
    lang_init(NULL);
    /* argv[0] is the program; the command starts at argv[1] */
    WCHAR *def[] = {L"start"};
    int ac = argc - 1;
    WCHAR **av = argv + 1;
    if (ac <= 0) { /* -1: a command line of blanks, without even the program */
        ac = 1;
        av = def;
    }
    const WCHAR *c = av[0];
    if (arg_eq(c, L"help") || arg_eq(c, L"-h") || arg_eq(c, L"--help") || arg_eq(c, L"/?")) {
        if (ac >= 2 && arg_eq(c, L"help") && print_cmd_help(av[1]))
            return EXIT_OK;
        cli_print(L"Mica " MICA_VERSION, false);
        cli_print(T(HELP), false);
        cli_print(T(TR_USAGE), false);
        cli_print(L"\n", false);
        return EXIT_OK;
    }
    if (arg_eq(c, L"version") || arg_eq(c, L"--version")) {
        cli_print(L"Mica " MICA_VERSION L"\n", false);
        return EXIT_OK;
    }
    if (wants_help(c, ac, av) && print_cmd_help(c))
        return EXIT_OK;

    bool json = has_flag(c, ac, av, L"--json");
    if (arg_eq(c, L"monitors"))
        return cli_cmd_monitors(ac, av, json);
    if (arg_eq(c, L"windows"))
        return cli_cmd_windows(ac, av, json);
    if (arg_eq(c, L"update"))
        return cli_cmd_update(ac, av, json);
    if (arg_eq(c, L"ocr")) {
        int r = cli_cmd_ocr(ac, av, json);
        if (r >= 0)
            return r;
    }
    if (arg_eq(c, L"privacy"))
        return cli_cmd_privacy(ac, av, json);
    if (arg_eq(c, L"capture") &&
        (has_flag(c, ac, av, L"--privacy") || has_flag(c, ac, av, L"--privacy-line") || has_flag(c, ac, av, L"--blur")))
        return cli_cmd_capture_privacy(ac, av, json);
    if (arg_eq(c, L"record"))
        return cli_cmd_record(ac, av, json);
    if (arg_eq(c, L"annotate"))
        return cli_cmd_annotate(ac, av, json);
    if (arg_eq(c, L"scroll"))
        return cli_cmd_scroll(ac, av, json);
    if (arg_eq(c, L"translate") && !translation_gui(ac, av)) {
        Str out = {0};
        int code = translate_cli(ac, av, json, &out);
        if (out.p)
            cli_print(out.p, code != EXIT_OK && !json);
        str_free(&out);
        return code;
    }
    bool is_start = arg_eq(c, L"start") || c[0] == L'-';
    HWND d = ipc_find();
    if (!d) {
        if (arg_eq(c, L"status") || arg_eq(c, L"quit") || arg_eq(c, L"exit")) {
            if (arg_eq(c, L"status") && json) {
                WCHAR exe[MAX_PATH];
                bool has_exe = cli_exe_path(exe, COUNTOF(exe));
                Str s = {0};
                str_addf(&s, L"{\"running\":false,\"version\":\"%s\",\"ocr_installed\":%s,\"cli_capture\":%s,\"exe\":",
                         MICA_VERSION, cli_ocr_ready() ? L"true" : L"false",
                         cli_capture_allowed() ? L"true" : L"false");
                str_add_json(&s, has_exe ? exe : L"");
                str_add(&s, L"}\n");
                if (s.p)
                    cli_print(s.p, false);
                str_free(&s);
            } else if (json) {
                cli_print_fail(true, EXIT_NOT_RUNNING, L"not_running", T(NOT_RUNNING));
            } else {
                cli_print(T(NOT_RUNNING), false);
            }
            return EXIT_NOT_RUNNING;
        }
    }
    bool once = !is_start && has_flag(c, ac, av, L"--once");
    Str reply = {0};
    int code = cli_run_daemon_cmd(ac, av, is_start, once, json, &reply);
    if (code == -10) {
        str_free(&reply);
        return EXIT_FAIL;
    }
    if (reply.n)
        cli_print(reply.p, code != EXIT_OK && !json);
    str_free(&reply);
    return code;
}
