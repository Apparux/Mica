/* Recording UI state machine, hotkeys, worker orchestration, and entry points:
 *   Ready (resizable hollow border + quick settings bar) ->
 *   3-2-1 Countdown (skippable) ->
 *   Live recording (click-through border + draggable themed control pill).
 * Recording UI windows only set WDA_EXCLUDEFROMCAPTURE when overlapping the recording
 * region during active capture, so remote desktop viewers can see them otherwise. */
#include "record/rec_internal.h"
#include "core/lang.h"
#include "ui/ui_chrome.h"
#include <dwmapi.h>
#include <windowsx.h>

RecState g_rec;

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

static void rec_make_out_path(void)
{
    lstrcpynW(g_rec.out_path, g_rec.base_path, COUNTOF(g_rec.out_path));
    if (g_rec.format != REC_FMT_GIF)
        return;
    int n = lstrlenW(g_rec.out_path);
    int stem = n;
    if (n > 4 && arg_eq(g_rec.out_path + n - 4, L".mp4"))
        stem = n - 4;
    if (stem + 10 >= COUNTOF(g_rec.out_path))
        return;
    lstrcpynW(g_rec.out_path + stem, L".gif", COUNTOF(g_rec.out_path) - stem);
    for (int k = 2; k < 100; k++) {
        if (GetFileAttributesW(g_rec.out_path) == INVALID_FILE_ATTRIBUTES)
            return;
        wsprintfW(g_rec.out_path + stem, L"_%d.gif", k);
    }
}

/* ---- worker & state transitions ------------------------------------------------- */

static DWORD WINAPI rec_worker(void *arg)
{
    (void)arg;
    RecParams p;
    memset(&p, 0, sizeof p);
    p.region = g_rec.rc;
    lstrcpynW(p.path, g_rec.out_path, COUNTOF(p.path));
    p.format = g_rec.format;
    p.fps = rec_active_fps();
    p.audio = g_rec.format == REC_FMT_MP4 ? g_rec.audio : REC_AUD_OFF;
    p.click_fx = g_rec.click_fx;
    p.cursor = &g_rec.opt_cursor;
    p.mute = &g_rec.opt_mute;
    LOGF("rec", "start format=%s fps=%d", p.format == REC_FMT_GIF ? "gif" : "mp4", p.fps);
    HRESULT hr = rec_session_run(&p, g_rec.stop_ev, g_rec.pause_ev, 0, g_rec.bar, REC_WM_STARTED, NULL);
    PostMessageW(g_rec.bar, REC_WM_DONE, SUCCEEDED(hr) ? 1 : 0, 0);
    return 0;
}

static void rec_hotkeys_ready(bool on)
{
    if (!g_rec.bar)
        return;
    if (on) {
        RegisterHotKey(g_rec.bar, HK_READY_START, 0, VK_RETURN);
        RegisterHotKey(g_rec.bar, HK_READY_CANCEL, 0, VK_ESCAPE);
    } else {
        UnregisterHotKey(g_rec.bar, HK_READY_START);
        UnregisterHotKey(g_rec.bar, HK_READY_CANCEL);
    }
}

static void rec_hotkeys_live(bool on)
{
    if (!g_rec.bar)
        return;
    if (on)
        RegisterHotKey(g_rec.bar, HK_LIVE_PAUSE, MOD_CONTROL | MOD_SHIFT, 'P');
    else
        UnregisterHotKey(g_rec.bar, HK_LIVE_PAUSE);
}

static void rec_begin_worker(void)
{
    bool had_cd = g_rec.cd != NULL;
    if (g_rec.cd) {
        DestroyWindow(g_rec.cd);
        g_rec.cd = NULL;
    }
    KillTimer(g_rec.bar, TMR_CD);
    rec_hotkeys_ready(false);
    config_set_rec(g_rec.fps_mp4, g_rec.fps_gif, g_rec.countdown, g_rec.opt_cursor != 0, g_rec.click_fx, g_rec.audio);
    rec_make_out_path();

    g_rec.state = ST_RECORDING;
    g_rec.started_set = false;
    g_rec.paused = false;
    g_rec.discard = false;
    g_rec.paused_total = 0.0;
    g_rec.file_bytes = 0;
    g_rec.audio_active = false;
    g_rec.hover = g_rec.down = RB_NONE;
    rec_frame_set_live_style(true);
    rec_bar_layout();
    bool was_excl = g_rec.bar_excluded;
    rec_bar_place(g_rec.bar_img.w, g_rec.bar_img.h, true);
    rec_sync_bar_affinity(NULL);
    rec_bar_update(NULL);
    ShowWindow(g_rec.bar, SW_SHOWNOACTIVATE);
    if (had_cd || (!was_excl && g_rec.bar_excluded)) {
        DwmFlush();
        DwmFlush();
    }
    rec_hotkeys_live(true);
    SetTimer(g_rec.bar, TMR_TICK, 200, NULL);

    HANDLE th = CreateThread(NULL, 0, rec_worker, NULL, 0, NULL);
    if (!th) {
        g_rec.ok = false;
        DestroyWindow(g_rec.bar);
    } else {
        CloseHandle(th);
    }
}

static void rec_start_countdown_or_run(void)
{
    if (g_rec.state != ST_READY)
        return;
    rec_tip_hide();
    if (g_rec.countdown <= 0) {
        rec_begin_worker();
        return;
    }
    g_rec.state = ST_COUNTDOWN;
    g_rec.cd_val = g_rec.countdown;
    ShowWindow(g_rec.bar, SW_HIDE);
    rec_frame_set_live_style(true);
    int sz = rec_px(96);
    int cx = g_rec.rc.left + (g_rec.rc.right - g_rec.rc.left - sz) / 2;
    int cy = g_rec.rc.top + (g_rec.rc.bottom - g_rec.rc.top - sz) / 2;
    g_rec.cd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED, REC_CD_CLASS, L"", WS_POPUP,
                               cx, cy, sz, sz, NULL, NULL, GetModuleHandleW(NULL), NULL);
    if (g_rec.cd) {
        int round = 1;
        DwmSetWindowAttribute(g_rec.cd, 33, &round, sizeof round);
        POINT pt = {cx, cy};
        rec_cd_update(&pt);
        ShowWindow(g_rec.cd, SW_SHOWNOACTIVATE);
    }
    SetTimer(g_rec.bar, TMR_CD, 1000, NULL);
}

static void rec_cancel_exit(void)
{
    g_rec.discard = true;
    g_rec.ok = false;
    DestroyWindow(g_rec.bar);
}

static void rec_stop_click(void)
{
    if (g_rec.state == ST_READY || g_rec.state == ST_COUNTDOWN) {
        rec_cancel_exit();
        return;
    }
    if (g_rec.state != ST_RECORDING)
        return;
    if (g_rec.started_set) {
        double ref = g_rec.paused ? g_rec.paused_at : now_ms();
        double ms = ref - g_rec.started_at - g_rec.paused_total;
        g_rec.final_ms = ms > 0.0 ? (int)ms : 0;
    }
    g_rec.state = ST_SAVING;
    rec_tip_hide();
    if (g_rec.stop_ev)
        SetEvent(g_rec.stop_ev);
    if (g_rec.bar)
        rec_bar_update(NULL);
}

static void rec_discard_click(void)
{
    if (g_rec.state != ST_RECORDING)
        return;
    g_rec.discard = true;
    rec_stop_click();
}

static void rec_pause_toggle(void)
{
    if (g_rec.state != ST_RECORDING || !g_rec.started_set)
        return;
    double t = now_ms();
    if (g_rec.paused) {
        g_rec.paused_total += t - g_rec.paused_at;
        g_rec.paused = false;
        if (g_rec.pause_ev)
            ResetEvent(g_rec.pause_ev);
    } else {
        g_rec.paused_at = t;
        g_rec.paused = true;
        if (g_rec.pause_ev)
            SetEvent(g_rec.pause_ev);
    }
    if (g_rec.frame)
        InvalidateRect(g_rec.frame, NULL, FALSE);
    if (g_rec.bar)
        rec_bar_update(NULL);
}

static void rec_handle_click(int id)
{
    bool relayout = false;
    switch (id) {
    case RB_FMT:
        g_rec.format = (g_rec.format == REC_FMT_MP4) ? REC_FMT_GIF : REC_FMT_MP4;
        relayout = true;
        break;
    case RB_FPS:
        if (g_rec.format == REC_FMT_GIF)
            g_rec.fps_gif = (g_rec.fps_gif == 10) ? 15 : 10;
        else
            g_rec.fps_mp4 = (g_rec.fps_mp4 == 15) ? 30 : (g_rec.fps_mp4 == 30) ? 60 : 15;
        break;
    case RB_AUDIO:
        if (g_rec.format == REC_FMT_MP4)
            g_rec.audio = (g_rec.audio + 1) % 4;
        break;
    case RB_CURSOR:
    case RB_L_CURSOR:
        InterlockedExchange(&g_rec.opt_cursor, g_rec.opt_cursor ? 0 : 1);
        break;
    case RB_CLICKFX:
        if (g_rec.opt_cursor)
            g_rec.click_fx = !g_rec.click_fx;
        break;
    case RB_COUNTDOWN:
        g_rec.countdown = g_rec.countdown > 0 ? 0 : 3;
        break;
    case RB_START:
        rec_start_countdown_or_run();
        return;
    case RB_CANCEL:
        rec_cancel_exit();
        return;
    case RB_L_MUTE:
        InterlockedExchange(&g_rec.opt_mute, g_rec.opt_mute ? 0 : 1);
        break;
    case RB_L_PAUSE:
        rec_pause_toggle();
        return;
    case RB_L_DISCARD:
        rec_discard_click();
        return;
    case RB_L_STOP:
        rec_stop_click();
        return;
    default:
        return;
    }
    if (g_rec.bar) {
        if (relayout) {
            rec_bar_layout();
            rec_bar_place(g_rec.bar_img.w, g_rec.bar_img.h, true);
            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(g_rec.bar, &pt);
            g_rec.hover = rec_bar_hit(pt);
        }
        rec_bar_update(NULL);
        if (g_rec.hover != RB_NONE)
            rec_tip_show(rec_bar_btn_tip(g_rec.hover), rec_bar_btn_rc(g_rec.hover));
        else
            rec_tip_hide();
    }
}

static void rec_emit_result_stdout(void)
{
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!out || out == INVALID_HANDLE_VALUE)
        return;
    WCHAR line[2 * MAX_PATH + 32];
    int n = wsprintfW(line, L"%s\t%d\n", g_rec.out_path, g_rec.final_ms);
    if (n > 0) {
        DWORD wr = 0;
        WriteFile(out, line, (DWORD)n * sizeof(WCHAR), &wr, NULL);
    }
}

static LRESULT CALLBACK bar_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_MOVING:
        if ((g_rec.state == ST_RECORDING || g_rec.state == ST_SAVING) && !g_rec.bar_excluded && lp)
            rec_sync_bar_affinity((const RECT *)lp);
        break;
    case WM_WINDOWPOSCHANGED:
        rec_sync_bar_affinity(NULL);
        break;
    case WM_NCHITTEST: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(h, &p);
        return rec_bar_hit(p) != RB_NONE ? HTCLIENT : HTCAPTION;
    }
    case WM_EXITSIZEMOVE: {
        RECT wr;
        if (GetWindowRect(h, &wr)) {
            int w = wr.right - wr.left, hgt = wr.bottom - wr.top, pad = rec_px(4);
            int x = CLAMPI(wr.left, g_rec.mon_rc.left + pad,
                           MAXI(g_rec.mon_rc.left + pad, g_rec.mon_rc.right - w - pad));
            int y = CLAMPI(wr.top, g_rec.mon_rc.top + pad,
                           MAXI(g_rec.mon_rc.top + pad, g_rec.mon_rc.bottom - hgt - pad));
            if (x != wr.left || y != wr.top)
                SetWindowPos(h, NULL, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        rec_sync_bar_affinity(NULL);
        return 0;
    }
    case WM_PAINT:
        rec_bar_paint(h);
        return 0;
    case WM_TIMER:
        if (wp == TMR_CD) {
            if (lp == 1 || --g_rec.cd_val <= 0)
                rec_begin_worker();
            else if (g_rec.cd)
                rec_cd_update(NULL);
        } else if (wp == TMR_TICK) {
            double now = now_ms();
            if (g_rec.state == ST_RECORDING && now - g_rec.size_at >= 1000.0) {
                g_rec.size_at = now;
                WIN32_FILE_ATTRIBUTE_DATA fad;
                if (GetFileAttributesExW(g_rec.out_path, GetFileExInfoStandard, &fad))
                    g_rec.file_bytes = ((uint64_t)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
            }
            rec_bar_update(NULL);
        }
        return 0;
    case WM_HOTKEY:
        if (wp == HK_READY_START) {
            if (g_rec.state == ST_READY)
                rec_start_countdown_or_run();
            else if (g_rec.state == ST_COUNTDOWN)
                rec_begin_worker();
        } else if (wp == HK_READY_CANCEL) {
            if (g_rec.state == ST_READY || g_rec.state == ST_COUNTDOWN)
                rec_cancel_exit();
        } else if (wp == HK_LIVE_PAUSE) {
            rec_pause_toggle();
        }
        return 0;
    case WM_MOUSEMOVE: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        int at = rec_bar_hit(p);
        if (at != g_rec.hover) {
            g_rec.hover = at;
            rec_bar_update(NULL);
            if (at != RB_NONE)
                rec_tip_show(rec_bar_btn_tip(at), rec_bar_btn_rc(at));
            else
                rec_tip_hide();
        }
        SetCursor(LoadCursorW(NULL, IDC_ARROW));
        TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (g_rec.hover != RB_NONE || g_rec.down != RB_NONE) {
            g_rec.hover = g_rec.down = RB_NONE;
            rec_tip_hide();
            rec_bar_update(NULL);
        }
        return 0;
    case WM_LBUTTONDOWN: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        g_rec.down = rec_bar_hit(p);
        rec_bar_update(NULL);
        return 0;
    }
    case WM_LBUTTONUP: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        int at = rec_bar_hit(p), was = g_rec.down;
        g_rec.down = RB_NONE;
        rec_bar_update(NULL);
        if (at != RB_NONE && at == was)
            rec_handle_click(at);
        return 0;
    }
    case WM_CLOSE:
        rec_stop_click();
        return 0;
    case REC_WM_STARTED:
        g_rec.started_at = now_ms();
        g_rec.started_set = true;
        g_rec.audio_active = wp != 0;
        if (g_rec.audio_active) {
            rec_bar_layout();
            RECT wr;
            if (GetWindowRect(h, &wr)) {
                int pad = rec_px(4);
                int x = CLAMPI(wr.left, g_rec.mon_rc.left + pad,
                               MAXI(g_rec.mon_rc.left + pad, g_rec.mon_rc.right - g_rec.bar_img.w - pad));
                RECT next_rc = {x, wr.top, x + g_rec.bar_img.w, wr.top + g_rec.bar_img.h};
                if (!g_rec.bar_excluded)
                    rec_sync_bar_affinity(&next_rc);
                SetWindowPos(h, HWND_TOPMOST, x, wr.top, g_rec.bar_img.w, g_rec.bar_img.h, SWP_NOACTIVATE | SWP_NOZORDER);
                rec_sync_bar_affinity(NULL);
                POINT pt = {x, wr.top};
                rec_bar_update(&pt);
                return 0;
            }
        }
        rec_bar_update(NULL);
        return 0;
    case REC_WM_DONE:
        LOGF("rec", "done ok=%d discard=%d duration_ms=%d", (int)wp, g_rec.discard, g_rec.final_ms);
        if (g_rec.discard) {
            DeleteFileW(g_rec.out_path);
            g_rec.ok = false;
        } else {
            g_rec.ok = wp != 0;
            if (g_rec.ok)
                rec_emit_result_stdout();
        }
        DestroyWindow(h);
        return 0;
    case REC_WM_PAUSE:
        rec_pause_toggle();
        return 0;
    case REC_WM_STATE:
        return g_rec.state == ST_RECORDING && g_rec.started_set ? (g_rec.paused ? REC_ON_PAUSE : REC_ON) : REC_IDLE;
    case REC_WM_CONTROL:
        if (g_rec.state == ST_RECORDING && g_rec.started_set) {
            if (wp == REC_CTL_END)
                rec_stop_click();
            else if ((wp == REC_CTL_PAUSE && !g_rec.paused) || (wp == REC_CTL_RESUME && g_rec.paused))
                rec_pause_toggle();
        }
        return 0;
    case REC_WM_STOP:
        rec_stop_click();
        return 0;
    case WM_DESTROY:
        KillTimer(h, TMR_TICK);
        KillTimer(h, TMR_CD);
        rec_hotkeys_ready(false);
        rec_hotkeys_live(false);
        if (g_rec.tip) { DestroyWindow(g_rec.tip); g_rec.tip = NULL; }
        if (g_rec.cd) { DestroyWindow(g_rec.cd); g_rec.cd = NULL; }
        if (g_rec.frame) { DestroyWindow(g_rec.frame); g_rec.frame = NULL; }
        PostQuitMessage(g_rec.discard ? EXIT_CANCELLED : g_rec.ok ? EXIT_OK : EXIT_FAIL);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

int rec_main(int argc, WCHAR **argv)
{
    if (argc < 7)
        return EXIT_USAGE;
    int x = parse_int(argv[2]), y = parse_int(argv[3]);
    int w = parse_int(argv[4]), h = parse_int(argv[5]);
    if (w < 2 || h < 2)
        return EXIT_USAGE;

    memset(&g_rec, 0, sizeof g_rec);
    Config cfg;
    config_load(&cfg);
    if (cfg.debug_log) {
        WCHAR log_path[MAX_PATH];
        config_log_path(log_path, COUNTOF(log_path));
        log_configure(log_path, true);
    }
    ui_pal = theme_is_dark(cfg.theme) ? kPalDark : kPalLight;

    g_rec.format = REC_FMT_MP4;
    if (argc > 7) {
        if (arg_eq(argv[7], L"gif"))
            g_rec.format = REC_FMT_GIF;
        else if (arg_eq(argv[7], L"mp4"))
            g_rec.format = REC_FMT_MP4;
    }
    g_rec.fps_mp4 = (cfg.rec_fps == 15 || cfg.rec_fps == 60) ? cfg.rec_fps : 30;
    g_rec.fps_gif = (cfg.rec_gif_fps == 10) ? 10 : 15;
    g_rec.countdown = cfg.rec_countdown;
    g_rec.audio = cfg.rec_audio;
    g_rec.click_fx = cfg.rec_click_fx;
    g_rec.opt_cursor = cfg.rec_cursor ? 1 : 0;
    g_rec.opt_mute = 0;

    RECT rc = {x, y, x + w, y + h};
    MONITORINFO mi = {sizeof mi};
    GetMonitorInfoW(MonitorFromRect(&rc, MONITOR_DEFAULTTONEAREST), &mi);
    g_rec.mon_rc = mi.rcMonitor;
    g_rec.work_rc = mi.rcWork;
    rc = rect_isect(rc, g_rec.mon_rc);
    if ((rc.right - rc.left) < 32) rc.right = MINI(g_rec.mon_rc.right, rc.left + 32);
    if ((rc.bottom - rc.top) < 32) rc.bottom = MINI(g_rec.mon_rc.bottom, rc.top + 32);
    if (((rc.right - rc.left) & 1) && rc.right - rc.left > 2) rc.right--;
    if (((rc.bottom - rc.top) & 1) && rc.bottom - rc.top > 2) rc.bottom--;
    g_rec.rc = rc;
    lstrcpynW(g_rec.base_path, argv[6], COUNTOF(g_rec.base_path));

    POINT centre = {(rc.left + rc.right) / 2, (rc.top + rc.bottom) / 2};
    g_rec.s = dpi_scale_at(centre);
    if (g_rec.s < 1.f)
        g_rec.s = 1.f;
    g_rec.state = ST_READY;
    g_rec.frame_t = MAXI(2, rec_px(3));

    HINSTANCE inst = GetModuleHandleW(NULL);
    WNDCLASSW wc = {0};
    wc.hInstance = inst;
    wc.lpfnWndProc = bar_proc;
    wc.lpszClassName = REC_CLASS;
    RegisterClassW(&wc);
    wc.lpfnWndProc = rec_frame_proc;
    wc.lpszClassName = REC_FRAME_CLASS;
    RegisterClassW(&wc);
    wc.lpfnWndProc = rec_cd_proc;
    wc.lpszClassName = REC_CD_CLASS;
    RegisterClassW(&wc);
    wc.lpfnWndProc = rec_tip_proc;
    wc.lpszClassName = REC_TIP_CLASS;
    RegisterClassW(&wc);

    g_rec.font_ui = CreateFontW(-rec_px(12), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, ui_font_face());
    g_rec.font_ui_sub = CreateFontW(-rec_px(11), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                    CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, ui_font_face());
    g_rec.font_mono = CreateFontW(-rec_px(12), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                  CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
    g_rec.font_mono_sub = CreateFontW(-rec_px(11), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                      CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
    g_rec.font_cd = CreateFontW(-rec_px(44), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");

    g_rec.stop_ev = CreateEventW(NULL, FALSE, FALSE, NULL);
    g_rec.pause_ev = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!g_rec.stop_ev || !g_rec.pause_ev)
        return EXIT_FAIL;

    g_rec.frame = win_make_frame(REC_FRAME_CLASS, g_rec.rc, g_rec.frame_t, WS_EX_LAYERED);
    rec_bar_layout();
    g_rec.bar = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED,
                                REC_CLASS, L"Mica recording", WS_POPUP, 0, 0, g_rec.bar_img.w, g_rec.bar_img.h,
                                NULL, NULL, inst, NULL);
    if (!g_rec.bar || !g_rec.bar_img.px) {
        if (g_rec.frame) DestroyWindow(g_rec.frame);
        CloseHandle(g_rec.stop_ev);
        CloseHandle(g_rec.pause_ev);
        return EXIT_FAIL;
    }
    int round = 1; /* DWMWCP_DONOTROUND: SDF rounded corners handle transparency */
    DwmSetWindowAttribute(g_rec.bar, 33, &round, sizeof round);
    rec_bar_place(g_rec.bar_img.w, g_rec.bar_img.h, true);
    rec_bar_update(NULL);
    rec_hotkeys_ready(true);

    if (g_rec.frame) {
        ShowWindow(g_rec.frame, SW_SHOWNOACTIVATE);
        UpdateWindow(g_rec.frame);
    }
    ShowWindow(g_rec.bar, SW_SHOWNOACTIVATE);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    int code = (int)msg.wParam;
    img_destroy(&g_rec.bar_img);
    img_destroy(&g_rec.frame_img);
    img_destroy(&g_rec.cd_img);
    if (g_rec.font_ui) DeleteObject(g_rec.font_ui);
    if (g_rec.font_ui_sub) DeleteObject(g_rec.font_ui_sub);
    if (g_rec.font_mono) DeleteObject(g_rec.font_mono);
    if (g_rec.font_mono_sub) DeleteObject(g_rec.font_mono_sub);
    if (g_rec.font_cd) DeleteObject(g_rec.font_cd);
    CloseHandle(g_rec.stop_ev);
    CloseHandle(g_rec.pause_ev);
    return code;
}

int rec_test_main(int argc, WCHAR **argv)
{
    if (argc < 8)
        return EXIT_USAGE;
    int x = parse_int(argv[2]), y = parse_int(argv[3]);
    int w = parse_int(argv[4]), h = parse_int(argv[5]);
    int sec = parse_int(argv[6]);
    if (w < 2 || h < 2 || sec <= 0)
        return EXIT_USAGE;
    RecParams p;
    memset(&p, 0, sizeof p);
    SetRect(&p.region, x, y, x + w, y + h);
    lstrcpynW(p.path, argv[7], COUNTOF(p.path));
    int plen = lstrlenW(p.path);
    bool is_gif = plen > 4 && arg_eq(p.path + plen - 4, L".gif");
    p.format = is_gif ? REC_FMT_GIF : REC_FMT_MP4;
    p.fps = is_gif ? 12 : 30;
    p.click_fx = true;
    p.audio = REC_AUD_OFF;
    if (argc > 8) {
        if (arg_eq(argv[8], L"sys")) p.audio = REC_AUD_SYS;
        else if (arg_eq(argv[8], L"mic")) p.audio = REC_AUD_MIC;
        else if (arg_eq(argv[8], L"both")) p.audio = REC_AUD_BOTH;
    }
    HRESULT hr = rec_session_run(&p, NULL, NULL, sec * 1000, NULL, 0, NULL);
    rec_log(SUCCEEDED(hr) ? L"done" : L"run", hr);
    return SUCCEEDED(hr) ? EXIT_OK : EXIT_FAIL;
}
