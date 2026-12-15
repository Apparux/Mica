/* Headless CLI recording (`Mica.exe --record-cli`), sync and async IPC modes. */
#include "core/common.h"
#include "core/config.h"
#include "core/lang.h"
#include "record/rec.h"

#define CLI_WM_STARTED (WM_APP + 50)
#define CLI_WM_DONE    (WM_APP + 51)

enum { CLI_ST_STARTING = 0, CLI_ST_RECORDING, CLI_ST_STOPPING, CLI_ST_DONE };

static struct {
    HWND hwnd;
    HWND stop_reply;
    HANDLE stop_ev;
    RecParams p;
    volatile LONG opt_cursor;
    int max_ms;
    int state;
    double started_at;
    int final_ms;
    bool audio_active;
    bool ok;
} RC;

static int parse_int(const WCHAR *s)
{
    int sign = 1, v = 0;
    if (*s == L'-') {
        sign = -1;
        s++;
    }
    while (*s >= L'0' && *s <= L'9') {
        v = v * 10 + (*s - L'0');
        s++;
    }
    return v * sign;
}

static void rec_cli_write_utf8(const WCHAR *p, int len)
{
    if (!p || len <= 0)
        return;
    int n = WideCharToMultiByte(CP_UTF8, 0, p, len, NULL, 0, NULL, NULL);
    char *u = n > 0 ? mem_alloc((size_t)n + 1) : NULL;
    DWORD wr;
    if (u) {
        WideCharToMultiByte(CP_UTF8, 0, p, len, u, n, NULL, NULL);
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), u, (DWORD)n, &wr, NULL);
        mem_free(u);
    }
}

static void rec_cli_add_u64(Str *s, uint64_t v)
{
    WCHAR buf[24];
    int n = 0;
    do {
        buf[n++] = (WCHAR)(L'0' + (v % 10));
        v /= 10;
    } while (v && n < (int)COUNTOF(buf));
    while (n > 0)
        str_addn(s, &buf[--n], 1);
}

static uint64_t rec_cli_file_bytes(const WCHAR *path)
{
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &fad))
        return 0;
    return ((uint64_t)fad.nFileSizeHigh << 32) | (uint64_t)fad.nFileSizeLow;
}

static void rec_cli_err(bool json, int code, const WCHAR *kind, const WCHAR *msg)
{
    if (!json) {
        if (msg && *msg)
            rec_cli_write_utf8(msg, lstrlenW(msg));
        return;
    }
    Str clean = {0}, j = {0};
    int mlen = msg ? lstrlenW(msg) : 0;
    while (mlen > 0 && (msg[mlen - 1] == L'\n' || msg[mlen - 1] == L'\r'))
        mlen--;
    if (mlen > 0)
        str_addn(&clean, msg, mlen);
    str_addf(&j, L"{\"ok\":false,\"code\":%d,\"error\":", code);
    str_add_json(&j, kind);
    str_add(&j, L",\"message\":");
    str_add_json(&j, clean.p ? clean.p : L"");
    str_add(&j, L"}\n");
    rec_cli_write_utf8(j.p, j.n);
    str_free(&clean);
    str_free(&j);
}

static void rec_cli_add_done_json(Str *j, bool ok, const WCHAR *mode, const WCHAR *state,
                                  const RecParams *p, int dur_ms, uint64_t bytes, bool audio_on)
{
    if (!ok) {
        str_add(j, L"{\"ok\":false,\"code\":1,\"error\":\"record_failed\",\"message\":\"Recording failed\"}");
        return;
    }
    int w = (int)(p->region.right - p->region.left);
    int h = (int)(p->region.bottom - p->region.top);
    str_add(j, L"{\"ok\":true,\"mode\":");
    str_add_json(j, mode);
    str_add(j, L",\"state\":");
    str_add_json(j, state);
    str_add(j, L",\"file\":");
    str_add_json(j, p->path);
    str_addf(j, L",\"format\":\"%s\",\"fps\":%d,\"width\":%d,\"height\":%d,\"duration_ms\":%d,\"size_bytes\":",
             p->format == REC_FMT_GIF ? L"gif" : L"mp4", p->fps, w, h, dur_ms);
    rec_cli_add_u64(j, bytes);
    str_addf(j, L",\"audio\":%s}", audio_on ? L"true" : L"false");
}

static void rec_cli_add_status_json(Str *j)
{
    const WCHAR *st = RC.state == CLI_ST_STARTING ? L"starting"
                    : RC.state == CLI_ST_RECORDING ? L"recording"
                    : RC.state == CLI_ST_STOPPING ? L"stopping"
                    : L"stopped";
    int elapsed = (RC.state == CLI_ST_DONE) ? RC.final_ms
                : (RC.started_at > 0.0 ? MAXI(0, (int)(now_ms() - RC.started_at)) : 0);
    int w = (int)(RC.p.region.right - RC.p.region.left);
    int h = (int)(RC.p.region.bottom - RC.p.region.top);
    str_add(j, L"{\"ok\":true,\"mode\":\"async\",\"state\":");
    str_add_json(j, st);
    str_add(j, L",\"file\":");
    str_add_json(j, RC.p.path);
    str_addf(j, L",\"format\":\"%s\",\"fps\":%d,\"width\":%d,\"height\":%d,\"elapsed_ms\":%d,\"audio\":%s,\"pid\":%u}",
             RC.p.format == REC_FMT_GIF ? L"gif" : L"mp4", RC.p.fps, w, h, elapsed,
             (RC.p.format == REC_FMT_MP4 && RC.p.audio != REC_AUD_OFF) ? L"true" : L"false",
             (unsigned)GetCurrentProcessId());
}

static void rec_cli_send_ipc(HWND target, ULONG_PTR type, HWND self, const Str *s)
{
    if (!target || !s || !s->p)
        return;
    COPYDATASTRUCT cd = {type, (DWORD)((s->n + 1) * sizeof(WCHAR)), s->p};
    SendMessageW(target, WM_COPYDATA, (WPARAM)self, (LPARAM)&cd);
}

static DWORD WINAPI rec_cli_worker(void *arg)
{
    (void)arg;
    bool aud = false;
    HRESULT hr = rec_session_run(&RC.p, RC.stop_ev, NULL, RC.max_ms, RC.hwnd, CLI_WM_STARTED, &aud);
    RC.audio_active = aud;
    PostMessageW(RC.hwnd, CLI_WM_DONE, SUCCEEDED(hr) ? 1 : 0, (LPARAM)hr);
    return 0;
}

static LRESULT CALLBACK rec_cli_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_CREATE:
        ChangeWindowMessageFilterEx(h, WM_COPYDATA, MSGFLT_ALLOW, NULL);
        return 0;
    case CLI_WM_STARTED:
        if (RC.state == CLI_ST_STARTING)
            RC.state = CLI_ST_RECORDING;
        RC.started_at = now_ms();
        return 0;
    case CLI_WM_DONE: {
        RC.ok = wp != 0;
        double dt = RC.started_at > 0.0 ? (now_ms() - RC.started_at) : 0.0;
        RC.final_ms = dt > 0.0 ? (int)dt : 0;
        RC.state = CLI_ST_DONE;
        rec_log(RC.ok ? L"done" : L"run", (HRESULT)lp);
        if (RC.stop_reply) {
            Str reply = {0};
            WCHAR ec = (WCHAR)(L'0' + (RC.ok ? EXIT_OK : EXIT_FAIL));
            str_addn(&reply, &ec, 1);
            uint64_t bytes = RC.ok ? rec_cli_file_bytes(RC.p.path) : 0;
            rec_cli_add_done_json(&reply, RC.ok, L"async", L"stopped", &RC.p, RC.final_ms, bytes, RC.audio_active);
            str_add(&reply, L"\n");
            rec_cli_send_ipc(RC.stop_reply, IPC_DONE, h, &reply);
            str_free(&reply);
            RC.stop_reply = NULL;
        }
        DestroyWindow(h);
        PostQuitMessage(RC.ok ? EXIT_OK : EXIT_FAIL);
        return 0;
    }
    case WM_COPYDATA: {
        const COPYDATASTRUCT *cd = (const COPYDATASTRUCT *)lp;
        if (!cd || cd->dwData != IPC_REQ || !cd->lpData || cd->cbData < sizeof(WCHAR))
            return FALSE;
        int nch = (int)(cd->cbData / sizeof(WCHAR));
        const WCHAR *buf = (const WCHAR *)cd->lpData;
        if (buf[nch - 1] != 0)
            return FALSE;
        const WCHAR *sep = wcschr(buf, IPC_SEP);
        if (!sep)
            return IPC_BASE + EXIT_USAGE;
        const WCHAR *a0 = sep + 1;
        const WCHAR *sep2 = wcschr(a0, IPC_SEP);
        int len0 = sep2 ? (int)(sep2 - a0) : lstrlenW(a0);
        if (len0 == 7 && wcsncmp(a0, L"_status", 7) == 0) {
            Str j = {0};
            rec_cli_add_status_json(&j);
            str_add(&j, L"\n");
            rec_cli_send_ipc((HWND)wp, IPC_REPLY, h, &j);
            str_free(&j);
            return IPC_BASE + EXIT_OK;
        }
        if (len0 == 5 && wcsncmp(a0, L"_stop", 5) == 0) {
            if (RC.state == CLI_ST_DONE) {
                Str j = {0};
                uint64_t bytes = RC.ok ? rec_cli_file_bytes(RC.p.path) : 0;
                rec_cli_add_done_json(&j, RC.ok, L"async", L"stopped", &RC.p, RC.final_ms, bytes, RC.audio_active);
                str_add(&j, L"\n");
                rec_cli_send_ipc((HWND)wp, IPC_REPLY, h, &j);
                str_free(&j);
                return IPC_BASE + (RC.ok ? EXIT_OK : EXIT_FAIL);
            }
            RC.stop_reply = (HWND)wp;
            if (RC.state != CLI_ST_STOPPING) {
                RC.state = CLI_ST_STOPPING;
                if (RC.stop_ev)
                    SetEvent(RC.stop_ev);
            }
            return IPC_PENDING;
        }
        return IPC_BASE + EXIT_USAGE;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}

/* Mica.exe --record-cli <sync|async> <x> <y> <w> <h> <mp4|gif> <fps> <off|sys|mic|both> <cursor> <clickfx> <sec_or_0> <out> [--json] */
int rec_cli_main(int argc, WCHAR **argv)
{
    bool json = argc > 14 && arg_eq(argv[14], L"--json");
    if (argc < 14 || argc > 15 || (argc == 15 && !json)) {
        rec_cli_err(json, EXIT_USAGE, L"usage", L"Invalid --record-cli arguments\n");
        return EXIT_USAGE;
    }
    bool is_async = arg_eq(argv[2], L"async");
    if (!is_async && !arg_eq(argv[2], L"sync")) {
        rec_cli_err(json, EXIT_USAGE, L"usage", L"Invalid --record-cli mode\n");
        return EXIT_USAGE;
    }
    int x = parse_int(argv[3]), y = parse_int(argv[4]);
    int w = parse_int(argv[5]), h = parse_int(argv[6]);
    int fps = parse_int(argv[8]);
    int cursor = parse_int(argv[10]);
    int click_fx = parse_int(argv[11]);
    int sec = parse_int(argv[12]);
    if (w < 2 || h < 2 || fps < 5 || fps > 60 || (!is_async && sec <= 0) || (is_async && sec < 0)) {
        rec_cli_err(json, EXIT_USAGE, L"usage", L"Invalid --record-cli geometry or timing\n");
        return EXIT_USAGE;
    }

    int fmt;
    if (arg_eq(argv[7], L"gif"))
        fmt = REC_FMT_GIF;
    else if (arg_eq(argv[7], L"mp4"))
        fmt = REC_FMT_MP4;
    else {
        rec_cli_err(json, EXIT_USAGE, L"usage", L"Invalid --record-cli format\n");
        return EXIT_USAGE;
    }

    int audio = REC_AUD_OFF;
    if (arg_eq(argv[9], L"off"))
        audio = REC_AUD_OFF;
    else if (arg_eq(argv[9], L"sys"))
        audio = REC_AUD_SYS;
    else if (arg_eq(argv[9], L"mic"))
        audio = REC_AUD_MIC;
    else if (arg_eq(argv[9], L"both"))
        audio = REC_AUD_BOTH;
    else {
        rec_cli_err(json, EXIT_USAGE, L"usage", L"Invalid --record-cli audio mode\n");
        return EXIT_USAGE;
    }
    if (fmt == REC_FMT_GIF)
        audio = REC_AUD_OFF;

    RECT rc = {x, y, x + w, y + h};
    MONITORINFO mi = {sizeof mi};
    GetMonitorInfoW(MonitorFromRect(&rc, MONITOR_DEFAULTTONEAREST), &mi);
    rc = rect_isect(rc, mi.rcMonitor);
    if ((rc.right - rc.left) < 2 || (rc.bottom - rc.top) < 2) {
        rec_cli_err(json, EXIT_FAIL, L"off_screen", T(CAP_OUTSIDE));
        return EXIT_FAIL;
    }
    if (((rc.right - rc.left) & 1) && rc.right - rc.left > 2)
        rc.right--;
    if (((rc.bottom - rc.top) & 1) && rc.bottom - rc.top > 2)
        rc.bottom--;

    memset(&RC, 0, sizeof RC);
    RC.opt_cursor = cursor ? 1 : 0;
    RC.p.region = rc;
    lstrcpynW(RC.p.path, argv[13], COUNTOF(RC.p.path));
    RC.p.format = fmt;
    RC.p.fps = fps;
    RC.p.audio = audio;
    RC.p.click_fx = click_fx != 0;
    RC.p.cursor = &RC.opt_cursor;
    RC.p.mute = NULL;
    RC.max_ms = sec > 0 ? sec * 1000 : 0;

    if (!is_async) {
        bool aud_on = false;
        double t0 = now_ms();
        HRESULT hr = rec_session_run(&RC.p, NULL, NULL, RC.max_ms, NULL, 0, &aud_on);
        int elapsed = MAXI(0, (int)(now_ms() - t0));
        bool ok = SUCCEEDED(hr);
        rec_log(ok ? L"done" : L"run", hr);
        if (!ok) {
            rec_cli_err(json, EXIT_FAIL, L"record_failed", L"Recording failed\n");
            return EXIT_FAIL;
        }
        uint64_t bytes = rec_cli_file_bytes(RC.p.path);
        if (json) {
            Str j = {0};
            rec_cli_add_done_json(&j, true, L"sync", L"stopped", &RC.p, elapsed, bytes, aud_on);
            str_add(&j, L"\n");
            rec_cli_write_utf8(j.p, j.n);
            str_free(&j);
        } else {
            Str m = {0};
            str_addf(&m, T(REC_DONE), RC.p.path);
            rec_cli_write_utf8(m.p, m.n);
            str_free(&m);
        }
        return EXIT_OK;
    }

    if (FindWindowW(REC_CLI_CLASS, NULL)) {
        rec_cli_err(json, EXIT_FAIL, L"rec_busy", T(ERR_REC_BUSY));
        return EXIT_FAIL;
    }
    HINSTANCE inst = GetModuleHandleW(NULL);
    WNDCLASSW wc = {0};
    wc.hInstance = inst;
    wc.lpfnWndProc = rec_cli_proc;
    wc.lpszClassName = REC_CLI_CLASS;
    RegisterClassW(&wc);

    RC.stop_ev = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!RC.stop_ev)
        return EXIT_FAIL;
    RC.state = CLI_ST_STARTING;
    RC.hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, REC_CLI_CLASS, L"",
                              WS_POPUP, 0, 0, 0, 0, NULL, NULL, inst, NULL);
    if (!RC.hwnd) {
        CloseHandle(RC.stop_ev);
        return EXIT_FAIL;
    }
    HANDLE th = CreateThread(NULL, 0, rec_cli_worker, NULL, 0, NULL);
    if (!th) {
        DestroyWindow(RC.hwnd);
        CloseHandle(RC.stop_ev);
        return EXIT_FAIL;
    }
    CloseHandle(th);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    CloseHandle(RC.stop_ev);
    return (int)msg.wParam;
}
