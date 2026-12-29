/* Long screenshot interactive window controller: hollow resize frame, tick loop,
 * window procedures, hotkeys, and completion actions (OCR, edit, pin, save, copy). */
#include "scroll/scroll_internal.h"
#include "shared/draw/draw.h"
#include "image/image.h"
#include "core/lang.h"
#include "ocr/ocr.h"
#include "overlay/overlay.h"
#include "pin/pin.h"
#include "capture/shot.h"
#include "ui/ui_chrome.h"
#include "overlay/ov_layout.inc"
#include <dwmapi.h>
#include <windowsx.h>

#define LONG_CLASS L"Mica.long"
#define TICK_MS 10            /* stays inside one 15.6ms system tick (~64Hz) instead of rounding up to 31ms */
#define TICK_QUIET_MS 48      /* while nothing changes */
#define QUIET_TICKS 90        /* ticks before backing off to TICK_QUIET_MS */
#define UI_THROTTLE_MS 48     /* throttle preview & bar redraws while scrolling */
#define TIMER_GRAB 1
#define TIMER_LONG_TIP 2
#define HK_CANCEL 1
#define HK_DONE 2
ScrollUi scroll_ui;

enum { SC_EDGE_L = 1, SC_EDGE_R = 2, SC_EDGE_T = 4, SC_EDGE_B = 8 };

extern uint8_t O[]; /* the capture's state (ov_layout.inc) */

static unsigned begun; /* long screenshots so far: one that waited for a dialog can tell whether it is still the one */

static void long_end(void);
static void long_resume(int rows);
static void long_done(int button);
static void long_text(bool panel);
static void hotkeys(bool on);
static HWND make(DWORD ex, int x, int y, int w, int h);
static POINT bar_position(RECT rc, RECT mon, RECT work, int bw, int bh, int gap);
static const WCHAR *bar_btn_tip(int id);
static void tip_hide(void);
static void tip_show(int id);
static LRESULT CALLBACK tip_proc(HWND h, UINT m, WPARAM wp, LPARAM lp);

static const uint8_t kHandleEdge[8] = {
    SC_EDGE_L | SC_EDGE_T, SC_EDGE_T, SC_EDGE_R | SC_EDGE_T,
    SC_EDGE_L,                        SC_EDGE_R,
    SC_EDGE_L | SC_EDGE_B, SC_EDGE_B, SC_EDGE_R | SC_EDGE_B,
};

static int frame_border_t(void) { return MAXI(2, scroll_px(2)); }
static int frame_handle_sz(void) { return MAXI(8, scroll_px(8)) & ~1; }

/* The whole frame stands outside the region: what lies on it would be in the picture. */
static int frame_pad(void)
{
    return U.locked ? frame_border_t() : frame_handle_sz();
}

static RECT frame_handle_rect(int idx, int w, int h)
{
    int pad = frame_pad(), hs = frame_handle_sz(), half = hs / 2;
    uint8_t e = kHandleEdge[idx];
    int cx = (e & SC_EDGE_L) ? pad - half
           : (e & SC_EDGE_R) ? pad + w + half
                             : pad + w / 2;
    int cy = (e & SC_EDGE_T) ? pad - half
           : (e & SC_EDGE_B) ? pad + h + half
                             : pad + h / 2;
    return (RECT){cx - half, cy - half, cx + half, cy + half};
}

static void frame_sync_geom(void)
{
    U.frame_t = frame_pad();
    if (!U.frame || !IsWindow(U.frame))
        return;
    if (U.locked) {
        win_move_frame(U.frame, L.rc, frame_border_t());
        return;
    }
    int w = L.rc.right - L.rc.left, h = L.rc.bottom - L.rc.top;
    int pad = U.frame_t, bt = frame_border_t();
    SetWindowPos(U.frame, HWND_TOPMOST, L.rc.left - pad, L.rc.top - pad, w + 2 * pad, h + 2 * pad,
                 SWP_NOACTIVATE | SWP_NOZORDER);
    HRGN rgn = CreateRectRgn(pad - bt, pad - bt, pad + w + bt, pad + h + bt);
    if (!rgn)
        return;
    HRGN hole = CreateRectRgn(pad, pad, pad + w, pad + h);
    if (hole) {
        CombineRgn(rgn, rgn, hole, RGN_DIFF);
        DeleteObject(hole);
    }
    for (int i = 0; i < 8; i++) {
        RECT hr = frame_handle_rect(i, w, h);
        HRGN hrg = CreateRoundRectRgn(hr.left, hr.top, hr.right + 1, hr.bottom + 1, 3, 3);
        if (hrg) {
            CombineRgn(rgn, rgn, hrg, RGN_OR);
            DeleteObject(hrg);
        }
    }
    if (!SetWindowRgn(U.frame, rgn, TRUE))
        DeleteObject(rgn);
}

static int frame_hit_edges(int cx, int cy, int w, int h)
{
    for (int i = 0; i < 8; i++) {
        RECT hr = frame_handle_rect(i, w, h);
        if (cx >= hr.left && cx < hr.right && cy >= hr.top && cy < hr.bottom)
            return kHandleEdge[i];
    }
    int pad = frame_pad(), corn = scroll_px(14), e = 0;
    if (cx < pad) e |= SC_EDGE_L;
    else if (cx >= pad + w) e |= SC_EDGE_R;
    if (cy < pad) e |= SC_EDGE_T;
    else if (cy >= pad + h) e |= SC_EDGE_B;
    if ((e & (SC_EDGE_L | SC_EDGE_R)) && !(e & (SC_EDGE_T | SC_EDGE_B))) {
        if (cy < pad + corn) e |= SC_EDGE_T;
        else if (cy >= pad + h - corn) e |= SC_EDGE_B;
    } else if ((e & (SC_EDGE_T | SC_EDGE_B)) && !(e & (SC_EDGE_L | SC_EDGE_R))) {
        if (cx < pad + corn) e |= SC_EDGE_L;
        else if (cx >= pad + w - corn) e |= SC_EDGE_R;
    }
    return e;
}

static LPCWSTR edge_cursor_id(int e)
{
    if (e == (SC_EDGE_L | SC_EDGE_T) || e == (SC_EDGE_R | SC_EDGE_B)) return IDC_SIZENWSE;
    if (e == (SC_EDGE_R | SC_EDGE_T) || e == (SC_EDGE_L | SC_EDGE_B)) return IDC_SIZENESW;
    if (e & (SC_EDGE_L | SC_EDGE_R)) return IDC_SIZEWE;
    if (e & (SC_EDGE_T | SC_EDGE_B)) return IDC_SIZENS;
    return IDC_ARROW;
}

static void frame_paint(HWND h)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    HBRUSH accent = CreateSolidBrush(RGB(37, 99, 235));
    FillRect(dc, &ps.rcPaint, accent);
    DeleteObject(accent);
    if (!U.locked) {
        int hs = frame_handle_sz();
        if (U.handleimg.w != hs || U.handleimg.h != hs) {
            img_destroy(&U.handleimg);
            img_create(&U.handleimg, hs, hs);
            if (U.handleimg.px) {
                Surf s = surf_img(&U.handleimg, 0, 0);
                d_fill(&s, (RECT){0, 0, hs, hs}, 0x2563EBu);
                ui_handle_draw(&s, (RECT){0, 0, hs, hs}, 1.5f * L.s, 1.5f * L.s, 0xFFFFFFu, 0x2563EBu, false);
                GdiFlush();
            }
        }
        if (U.handleimg.dc) {
            int w = L.rc.right - L.rc.left, hgt = L.rc.bottom - L.rc.top;
            for (int i = 0; i < 8; i++) {
                RECT hr = frame_handle_rect(i, w, hgt);
                BitBlt(dc, hr.left, hr.top, hs, hs, U.handleimg.dc, 0, 0, SRCCOPY);
            }
        }
    }
    EndPaint(h, &ps);
}

static void bar_size(int *bw, int *bh)
{
    *bw = scroll_px(244) + (scroll_bar_count() - 1) * scroll_px(34) + scroll_px(38) + scroll_px(20);
    *bh = scroll_px(42);
}

static RECT bar_reposition(void)
{
    RECT bar_rc = {0, 0, 0, 0};
    if (!U.bar || !IsWindow(U.bar))
        return bar_rc;
    MONITORINFO mi = {sizeof mi};
    GetMonitorInfoW(MonitorFromRect(&L.rc, MONITOR_DEFAULTTONEAREST), &mi);
    POINT bar = bar_position(L.rc, mi.rcMonitor, mi.rcWork, U.barimg.w, U.barimg.h, U.frame_t + scroll_px(6));
    bar_rc = (RECT){bar.x, bar.y, bar.x + U.barimg.w, bar.y + U.barimg.h};
    SetWindowPos(U.bar, HWND_TOPMOST, bar.x, bar.y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
    return bar_rc;
}

static void view_setup(const RECT *mon, const RECT *work, const RECT *bar_rc)
{
    if (U.view) {
        DestroyWindow(U.view);
        U.view = NULL;
    }
    img_destroy(&U.viewimg);
    mem_free(L.thumb);
    L.thumb = NULL;
    L.tw = L.trows = L.tcap = 0;

    ScrollViewLayout vl;
    if ((L.across ? scroll_view_layout_across : scroll_view_layout)(L.rc, *mon, *work, *bar_rc, U.frame_t, L.s, &vl)) {
        int vw = vl.rc.right - vl.rc.left, vh = vl.rc.bottom - vl.rc.top;
        L.tw = vl.tw;
        L.tcap = (int)((int64_t)L.max_rows * L.tw / L.w) + 1;
        L.thumb = mem_alloc((size_t)L.tcap * L.tw * 4);
        U.view = L.thumb ? make(WS_EX_LAYERED | WS_EX_TRANSPARENT, vl.rc.left, vl.rc.top, vw, vh) : NULL;
        if (!U.view || !img_create(&U.viewimg, vw, vh)) {
            if (U.view) { DestroyWindow(U.view); U.view = NULL; }
            mem_free(L.thumb);
            L.thumb = NULL;
            L.tw = 0;
        } else {
            int round = 1; /* DWMWCP_DONOTROUND: SDF rounded corners handle transparency */
            DwmSetWindowAttribute(U.view, 33, &round, sizeof round);
        }
    }
}

/* Other screenshot tools (and remote desktop) capture these windows, so only
 * windows overlapping the region during local sessions are excluded from capture;
 * the rest are passed to the tracker instead. U.frame sits outside L.rc and is never excluded. */
static void cover_sync(void)
{
    RECT r, common;
    L.ncover = 0;
    bool remote = GetSystemMetrics(SM_REMOTESESSION) != 0;
    HWND windows[] = {U.frame, U.bar, U.view, U.tip};
    for (int i = 0; i < COUNTOF(windows); i++) {
        if (!windows[i] || (windows[i] == U.tip && !IsWindowVisible(windows[i])) ||
            !GetWindowRect(windows[i], &r))
            continue;
        bool over = windows[i] != U.frame && IntersectRect(&common, &r, &L.rc);
        bool excl = over && !remote;
        bool hidden = SetWindowDisplayAffinity(windows[i], excl ? 0x11u : 0u) && excl; /* WDA_EXCLUDEFROMCAPTURE */
        if (!hidden && L.ncover < COUNTOF(L.cover))
            L.cover[L.ncover++] = r;
    }
}

static void frame_lock(void)
{
    if (U.locked)
        return;
    U.locked = true;
    if (U.frame && IsWindow(U.frame)) {
        LONG_PTR ex = GetWindowLongPtrW(U.frame, GWL_EXSTYLE);
        SetWindowLongPtrW(U.frame, GWL_EXSTYLE, ex | WS_EX_TRANSPARENT);
        frame_sync_geom();
        InvalidateRect(U.frame, NULL, FALSE);
    }
    bar_reposition();
    cover_sync();
    DwmFlush(); /* what is read next must show them where they are now */
}

/* The region has another size, or the picture grows another way: a preview that suits it. */
static void view_refit(void)
{
    RECT bar_rc = bar_reposition();
    MONITORINFO mi = {sizeof mi};
    GetMonitorInfoW(MonitorFromRect(&L.rc, MONITOR_DEFAULTTONEAREST), &mi);
    view_setup(&mi.rcMonitor, &mi.rcWork, &bar_rc);
    cover_sync();
    U.quiet = 0;
    U.ui_dirty = false;
    U.last_ui_ms = 0;
    scroll_thumb_update();
    if (U.view) {
        scroll_view_update();
        SetWindowPos(U.view, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
    scroll_bar_update();
    SetWindowPos(U.bar, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

static void long_apply_resize(void)
{
    U.run = (ScrollAuto){0}; /* maybe over another page */
    scroll_stitch_free();
    if (!scroll_stitch_start(L.rc.right - L.rc.left, L.rc.bottom - L.rc.top)) {
        long_end();
        return;
    }
    view_refit();
    DwmFlush();
    SetTimer(U.bar, TIMER_GRAB, TICK_MS, NULL);
}

/* the text panel is gone: the keys and the scrolling are the long screenshot's again */
static void reading_end(void)
{
    U.reading = false;
    hotkeys(true);
    SetTimer(U.bar, TIMER_GRAB, TICK_MS, NULL);
    scroll_bar_update();
}

/* True when the page looks different. */
static bool sample_frame(void)
{
    bool was_first = L.first, was_lost = L.lost, was_across = L.across;
    int rows = L.rows, pos = L.pos;
    if (was_first) { /* only now: the capture window is gone and the page is what lies below */
        (void)scroll_grab_open();
        cover_sync();
    }
    if (!scroll_grab())
        return false;
    ULONGLONG now = GetTickCount64();
    if (!scroll_stitch_frame()) {
        if (U.run.on)
            U.quiet = MINI(U.quiet, QUIET_TICKS - 2); /* the next turn is due soon */
        if (++U.quiet == QUIET_TICKS)
            SetTimer(U.bar, TIMER_GRAB, TICK_QUIET_MS, NULL);
        if (U.ui_dirty && (U.quiet == 2 || now - U.last_ui_ms >= UI_THROTTLE_MS)) {
            if (U.view)
                scroll_view_update();
            scroll_bar_update();
            U.last_ui_ms = now;
            U.ui_dirty = false;
        }
        return false;
    }
    if (U.quiet >= QUIET_TICKS || was_first) {
        if (was_first)
            LOGF("scroll", "first_frame rows=%d lost=%d", L.rows, L.lost);
        SetTimer(U.bar, TIMER_GRAB, TICK_MS, NULL);
    }
    if (!U.locked && L.rows > L.h)
        frame_lock();
    if (was_across != L.across) {
        LOGF("scroll", "across=%d", L.across);
        view_refit();
        DwmFlush();
        DwmFlush(); /* what is read next must show the windows as they are now */
        return true;
    }
    U.quiet = 0;
    scroll_thumb_update();
    bool need_view = U.view && (rows != L.rows || pos != L.pos || was_lost != L.lost || L.healed_any);
    bool need_bar = (rows != L.rows || was_lost != L.lost);
    if (need_view || need_bar || U.ui_dirty) {
        if (was_first || was_lost != L.lost || !U.last_ui_ms || (now - U.last_ui_ms >= UI_THROTTLE_MS)) {
            if (need_view || (U.view && U.ui_dirty))
                scroll_view_update();
            if (need_bar || U.ui_dirty)
                scroll_bar_update();
            U.last_ui_ms = now;
            U.ui_dirty = false;
        } else if (need_view || need_bar) {
            U.ui_dirty = true;
        }
    }
    return true;
}

static void auto_toggle(bool sideways)
{
    if (U.run.on) {
        scroll_drive_stop();
        return;
    }
    if (!scroll_drive_start(sideways)) {
        MessageBeep(MB_ICONWARNING);
        return;
    }
    U.quiet = 0;
    if (!L.first) /* else the timer still waits for the capture window to go */
        SetTimer(U.bar, TIMER_GRAB, TICK_MS, NULL);
}

static void tick(void)
{
    if (ov_active()) { /* a capture began: this one is over */
        LOGF("scroll", "tick abort: ov_active=1");
        long_end();
        return;
    }
    if (U.reading) { /* until the text panel is closed */
        if (ocr_picture_shown())
            return;
        reading_end();
    }
    scroll_drive_tick(sample_frame());
}

static int bar_hit(LPARAM lp)
{
    POINT p = {(short)LOWORD(lp), (short)HIWORD(lp)};
    for (int i = 0; i < BT_COUNT; i++) {
        RECT b = scroll_bar_button(i);
        if (scroll_bar_has(i) && PtInRect(&b, p))
            return i;
    }
    return -1;
}

static LRESULT CALLBACK frame_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_PAINT:
        frame_paint(h);
        return 0;
    case WM_SETCURSOR:
        if (U.on && !U.locked && !U.reading && LOWORD(lp) == HTCLIENT) {
            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(h, &pt);
            int w = L.rc.right - L.rc.left, hgt = L.rc.bottom - L.rc.top;
            int e = U.drag_edges ? U.drag_edges : frame_hit_edges(pt.x, pt.y, w, hgt);
            SetCursor(LoadCursorW(NULL, edge_cursor_id(e)));
            return TRUE;
        }
        break;
    case WM_LBUTTONDOWN:
        if (U.on && !U.locked && !U.reading) {
            POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            int w = L.rc.right - L.rc.left, hgt = L.rc.bottom - L.rc.top;
            int e = frame_hit_edges(pt.x, pt.y, w, hgt);
            if (!e)
                break;
            scroll_drive_stop();
            U.drag_edges = e;
            GetCursorPos(&U.drag_pt);
            U.drag_rc0 = L.rc;
            KillTimer(U.bar, TIMER_GRAB);
            if (U.view)
                ShowWindow(U.view, SW_HIDE);
            SetCapture(h);
            scroll_bar_update();
            return 0;
        }
        break;
    case WM_MOUSEMOVE:
        if (U.on && !U.locked && U.drag_edges) {
            POINT pt;
            GetCursorPos(&pt);
            int dx = pt.x - U.drag_pt.x, dy = pt.y - U.drag_pt.y;
            RECT nr = U.drag_rc0;
            const int min_sz = 32;
            if (U.drag_edges & SC_EDGE_L) nr.left = CLAMPI(nr.left + dx, U.vscr_rc.left, nr.right - min_sz);
            if (U.drag_edges & SC_EDGE_R) nr.right = CLAMPI(nr.right + dx, nr.left + min_sz, U.vscr_rc.right);
            if (U.drag_edges & SC_EDGE_T) nr.top = CLAMPI(nr.top + dy, U.vscr_rc.top, nr.bottom - min_sz);
            if (U.drag_edges & SC_EDGE_B) nr.bottom = CLAMPI(nr.bottom + dy, nr.top + min_sz, U.vscr_rc.bottom);
            if (!rect_eq(&nr, &L.rc)) {
                L.rc = nr;
                frame_sync_geom();
                InvalidateRect(U.frame, NULL, FALSE);
                bar_reposition();
                scroll_bar_update();
            }
            return 0;
        }
        break;
    case WM_LBUTTONUP:
    case WM_CAPTURECHANGED:
        if (U.drag_edges) {
            U.drag_edges = 0;
            if (GetCapture() == h)
                ReleaseCapture();
            if (!U.on)
                return 0;
            if (!rect_eq(&L.rc, &U.drag_rc0)) {
                long_apply_resize();
            } else {
                if (U.view)
                    SetWindowPos(U.view, HWND_TOPMOST, 0, 0, 0, 0,
                                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
                SetWindowPos(U.bar, HWND_TOPMOST, 0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
                scroll_bar_update();
                SetTimer(U.bar, TIMER_GRAB, TICK_MS, NULL);
            }
        }
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

static LRESULT CALLBACK long_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_ERASEBKGND)
        return 1;
    if (m == WM_MOUSEACTIVATE)
        return MA_NOACTIVATE; /* the keyboard stays with the page being scrolled */
    if (h == U.tip)
        return tip_proc(h, m, wp, lp);
    if (h == U.view && m == WM_PAINT) {
        scroll_view_paint(h);
        return 0;
    }
    if (h == U.frame)
        return frame_proc(h, m, wp, lp);
    if (h != U.bar || !U.on)
        return DefWindowProcW(h, m, wp, lp);
    switch (m) {
    case WM_PAINT: scroll_bar_paint(h); return 0;
    case WM_TIMER:
        if (wp == TIMER_LONG_TIP) {
            KillTimer(h, TIMER_LONG_TIP);
            if (U.hover >= 0)
                tip_show(U.hover);
        } else if (wp == TIMER_GRAB) {
            tick();
        }
        return 0;
    case WM_HOTKEY:
        LOGF("scroll", "WM_HOTKEY wp=%d", (int)wp);
        if (wp == HK_DONE && U.drag_edges)
            return 0;
        if (wp == HK_CANCEL && U.run.on) { /* the first Esc only stops the scrolling */
            scroll_drive_stop();
            return 0;
        }
        long_done(wp == HK_DONE ? BT_OK : BT_CLOSE);
        return 0;
    case WM_MOUSEMOVE: {
        int at = bar_hit(lp);
        if (at != U.hover) {
            U.hover = at;
            scroll_bar_update();
            tip_hide();
            if (at >= 0)
                SetTimer(U.bar, TIMER_LONG_TIP, 450, NULL);
        }
        TRACKMOUSEEVENT tme = {sizeof tme, TME_LEAVE, h, 0};
        TrackMouseEvent(&tme);
        return 0;
    }
    case WM_MOUSELEAVE:
        U.hover = U.down = -1;
        tip_hide();
        scroll_bar_update();
        return 0;
    case WM_LBUTTONDOWN:
        U.down = bar_hit(lp);
        tip_hide();
        scroll_bar_update();
        return 0;
    case WM_LBUTTONUP: {
        int at = bar_hit(lp), was = U.down;
        U.down = -1;
        scroll_bar_update();
        if (at < 0 || at != was)
            return 0;
        if (at != BT_AUTO) {
            long_done(at);
            return 0;
        }
        if (U.reading)
            long_text(true); /* the panel goes: the picture grows again */
        auto_toggle(wp & MK_SHIFT);
        return 0;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}

static HWND make(DWORD ex, int x, int y, int w, int h)
{
    return CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | ex, LONG_CLASS, L"Mica", WS_POPUP, x, y, w, h, NULL,
                           NULL, GetModuleHandleW(NULL), NULL);
}

static const WCHAR *bar_btn_tip(int id)
{
    switch (id) {
    case BT_AUTO: return T(LONG_AUTO_TIP);
    case BT_OCR: return T(TIP_OCR);
    case BT_OCRCOPY: return T(TIP_OCRCOPY);
    case BT_EDIT: return T(LONG_TIP_EDIT);
    case BT_PIN: return T(TIP_PIN);
    case BT_SAVE: return T(TIP_SAVE);
    case BT_CLOSE: return T(TIP_QUIT);
    case BT_OK: return T(TIP_COPY);
    default: return L"";
    }
}

static LRESULT CALLBACK tip_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_ERASEBKGND)
        return 1;
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        uint32_t bg = ui_pal[P_TIP_BG], ed = ui_pal[P_TIP_EDGE], fg = ui_pal[P_TIP_TEXT];
        HBRUSH br = CreateSolidBrush(RGB(bg >> 16, bg >> 8 & 255, bg & 255));
        FillRect(dc, &rc, br);
        DeleteObject(br);
        HBRUSH ebr = CreateSolidBrush(RGB(ed >> 16, ed >> 8 & 255, ed & 255));
        FrameRect(dc, &rc, ebr);
        DeleteObject(ebr);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(fg >> 16, fg >> 8 & 255, fg & 255));
        HFONT font = CreateFontW(-scroll_px(12), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
                                 ui_font_face());
        HGDIOBJ old = SelectObject(dc, font ? font : GetStockObject(DEFAULT_GUI_FONT));
        DrawTextW(dc, U.tip_text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, old);
        if (font) DeleteObject(font);
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

static void tip_hide(void)
{
    if (U.bar)
        KillTimer(U.bar, TIMER_LONG_TIP);
    if (U.tip && IsWindowVisible(U.tip)) {
        ShowWindow(U.tip, SW_HIDE);
        cover_sync();
    }
}

static void tip_show(int id)
{
    const WCHAR *text = bar_btn_tip(id);
    if (!text || !text[0] || !U.bar)
        return;
    lstrcpynW(U.tip_text, text, COUNTOF(U.tip_text));
    /* The texts are the capture's, with its keys after two spaces: here only Esc and Enter work. */
    for (WCHAR *p = U.tip_text; *p && id != BT_CLOSE; p++)
        if (p[0] == L' ' && (id == BT_OK ? p[1] == L'/' : p[1] == L' ')) {
            *p = 0;
            break;
        }
    if (!U.tip) {
        U.tip = make(WS_EX_TRANSPARENT, 0, 0, 1, 1);
        if (!U.tip)
            return;
    }
    HDC dc = GetDC(U.tip);
    if (!dc)
        return;
    HFONT font = CreateFontW(-scroll_px(12), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
                             ui_font_face());
    HGDIOBJ old = SelectObject(dc, font ? font : GetStockObject(DEFAULT_GUI_FONT));
    SIZE size = {0, 0};
    GetTextExtentPoint32W(dc, U.tip_text, lstrlenW(U.tip_text), &size);
    SelectObject(dc, old);
    if (font) DeleteObject(font);
    ReleaseDC(U.tip, dc);
    int tw = size.cx + scroll_px(14), th = scroll_px(24);
    RECT br;
    GetWindowRect(U.bar, &br);
    RECT b = scroll_bar_button(id);
    int cx = br.left + (b.left + b.right) / 2;
    MONITORINFO mi = {sizeof mi};
    GetMonitorInfoW(MonitorFromWindow(U.bar, MONITOR_DEFAULTTONEAREST), &mi);
    int tx = CLAMPI(cx - tw / 2, mi.rcWork.left + scroll_px(4),
                    MAXI(mi.rcWork.left + scroll_px(4), mi.rcWork.right - tw - scroll_px(4)));
    int ty = br.bottom + scroll_px(4);
    if (ty + th > mi.rcWork.bottom - scroll_px(4))
        ty = br.top - th - scroll_px(4);
    RECT tip_rc = {tx, ty, tx + tw, ty + th}, common;
    bool excl = !GetSystemMetrics(SM_REMOTESESSION) && IntersectRect(&common, &tip_rc, &L.rc);
    SetWindowDisplayAffinity(U.tip, excl ? 0x11u : 0u);
    SetWindowPos(U.tip, HWND_TOPMOST, tx, ty, tw, th, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(U.tip, NULL, FALSE);
    cover_sync();
}

static void show_windows(bool show)
{
    if (show) {
        scroll_view_update();
        scroll_bar_update();
    }
    HWND windows[] = {U.frame, U.view, U.bar}; /* raise the buttons last */
    for (int i = 0; i < COUNTOF(windows); i++) {
        HWND wnd = windows[i];
        if (!wnd)
            continue;
        if (show)
            SetWindowPos(wnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        else
            ShowWindow(wnd, SW_HIDE);
    }
}

/* The keyboard belongs to the page being scrolled, so Esc and Enter come as hotkeys. */
static void hotkeys(bool on)
{
    if (on) {
        BOOL ok1 = RegisterHotKey(U.bar, HK_CANCEL, 0, VK_ESCAPE);
        BOOL ok2 = RegisterHotKey(U.bar, HK_DONE, 0, VK_RETURN);
        LOGF("scroll", "hotkeys on esc=%d enter=%d", ok1 != 0, ok2 != 0);
    } else {
        UnregisterHotKey(U.bar, HK_CANCEL);
        UnregisterHotKey(U.bar, HK_DONE);
    }
}

static void long_end_ex(bool notify)
{
    if (!U.on)
        return;
    LOGF("scroll", "long_end rows=%d", L.rows);
    U.on = false;
    if (U.bar) {
        KillTimer(U.bar, TIMER_GRAB);
        KillTimer(U.bar, TIMER_LONG_TIP);
        hotkeys(false);
    }
    if (U.reading)
        ocr_picture_hide();
    if (U.drag_edges && U.frame && GetCapture() == U.frame)
        ReleaseCapture();
    HWND w[4] = {U.frame, U.bar, U.view, U.tip};
    for (int i = 0; i < 4; i++)
        if (w[i])
            DestroyWindow(w[i]);
    scroll_stitch_free();
    img_destroy(&U.handleimg);
    img_destroy(&U.barimg);
    img_destroy(&U.viewimg);
    mem_free(L.thumb);
    memset(&L, 0, sizeof L);
    memset(&U, 0, sizeof U);
    if (notify)
        capture_note(END_LONG_DONE, NULL, true);
}

static void long_end(void) { long_end_ex(true); }

/* what scroll_picture gave, unless it is the canvas itself */
static void picture_drop(uint32_t *px)
{
    if (px && px != L.canvas)
        VirtualFree(px, 0, MEM_RELEASE);
}

/* The text of the long picture as it is now. In the panel (it stands beside the region
 * and the strip, and the picture stops growing while it shows), or to the clipboard,
 * which ends the long screenshot like copying the picture does. */
static void long_text(bool panel)
{
    if (U.reading) { /* the button again: the panel goes, scrolling goes on */
        ocr_picture_hide();
        reading_end();
        return;
    }
    int rows = L.rows;
    RECT beside = L.rc, view;
    if (U.view && GetWindowRect(U.view, &view))
        beside = rect_union(beside, view);
    scroll_stitch_finish(); /* with what the last frame has below the canvas */
    int w, h;
    uint32_t *px = scroll_picture(&w, &h);
    bool sent = px && ocr_picture(px, w, h, beside, panel ? U.bar : NULL);
    picture_drop(px);
    long_resume(rows);
    if (!sent && (ocr_there || !px)) { /* the module is there, the picture could not be handed over: it stays */
        MessageBeep(MB_ICONWARNING);
        return;
    }
    if (!panel || !sent) {
        long_end();
        return;
    }
    U.reading = true;
    hotkeys(false); /* Enter and Esc are for the panel's text now */
    SetTimer(U.bar, TIMER_GRAB, 300, NULL);
    scroll_bar_update();
}

void long_cancel(void) { long_end(); }

/* not after all: the picture stays as it was before scroll_stitch_finish, on with the scrolling */
static void long_resume(int rows)
{
    L.rows = rows;
    L.trows = MINI(L.trows, rows * L.tw / L.w);
}

/* a button of the bar, Enter (like its check mark) or Esc (like its cross) */
static void long_done(int button)
{
    LOGF("scroll", "long_done btn=%d first=%d rows=%d", button, L.first, L.rows);
    scroll_drive_stop();
    if (button == BT_CLOSE && !L.first && L.rows) { /* a picture would be lost: the user may be asked first */
        bool keys = !U.reading;
        if (keys)
            hotkeys(false); /* Esc and Enter are the question's while it shows */
        KillTimer(U.bar, TIMER_GRAB);
        bool go = leave_ok(U.bar);
        if (!U.on)
            return; /* ended meanwhile: a capture began */
        if (!go) {
            DwmFlush();
            SetTimer(U.bar, TIMER_GRAB, U.reading ? 300 : TICK_MS, NULL);
            if (keys && !U.reading)
                hotkeys(true);
            return;
        }
    }
    if (button == BT_CLOSE || L.first || !L.rows) {
        long_end();
        return;
    }
    if (!U.reading)
        sample_frame(); /* the last scroll may have arrived between timer ticks */
    if (button == BT_OCR || button == BT_OCRCOPY) {
        long_text(button == BT_OCR);
        return;
    }
    if (U.reading) {
        ocr_picture_hide();
        U.reading = false;
        hotkeys(true); /* as long_end and the save dialog expect them */
    }
    KillTimer(U.bar, TIMER_GRAB);
    int rows = L.rows, w, h;
    scroll_stitch_finish();
    uint32_t *px = button == BT_SAVE ? NULL : scroll_picture(&w, &h); /* to save: once there is a name */
    bool own = px == L.canvas;
    HWND daemon = *(HWND *)(O + OV_DAEMON);
    if (button == BT_EDIT) {
        POINT mid = {(L.rc.left + L.rc.right) / 2, (L.rc.top + L.rc.bottom) / 2};
        if (own)
            L.canvas = NULL;
        if (px && scroll_edit_open(px, w, h, mid, daemon, NULL)) {
            long_end_ex(false);
            return;
        }
        if (own)
            L.canvas = px;
        picture_drop(px);
        long_resume(rows);
        MessageBeep(MB_ICONWARNING);
        U.quiet = 0;
        SetTimer(U.bar, TIMER_GRAB, TICK_MS, NULL);
        return;
    }
    bool done; /* false: the dialog was cancelled, or the pin or the copy failed */
    if (button == BT_SAVE) {
        WCHAR path[MAX_PATH * 2];
        unsigned mine = begun;
        show_windows(false);
        hotkeys(false); /* Enter and Esc are the dialog's now */
        done = save_dialog(path, COUNTOF(path), (L.rc.left + L.rc.right) / 2, (L.rc.top + L.rc.bottom) / 2);
        if (!U.on || mine != begun)
            return; /* ended while the dialog was open, maybe by a capture that began another */
        if (done) {
            px = scroll_picture(&w, &h);
            bool saved = px && capture_saved(path, px, w, w, h);
            picture_drop(px);
            if (!saved)
                MessageBoxW(NULL, T(OV_SAVE_FAILED), L"Mica", MB_OK | MB_ICONWARNING);
            if (mine != begun)
                return;
        }
    } else if (button == BT_PIN) {
        Img im;
        done = px && img_create(&im, w, h);
        if (done) {
            memcpy(im.px, px, (size_t)w * h * 4);
            done = capture_pin(&im, 0, 0, true);
        }
    } else {
        done = px && capture_copy(daemon, px, w, w, h);
    }
    if (!done) {
        long_resume(rows);
        if (button == BT_SAVE) {
            show_windows(true);
            hotkeys(true);
        } else {
            picture_drop(px);
            MessageBeep(MB_ICONWARNING);
        }
        U.quiet = 0;
        SetTimer(U.bar, TIMER_GRAB, TICK_MS, NULL);
        return;
    }
    if (button == BT_SAVE) {
        long_end();
        return;
    }
    /* the end comes before also_save, so the picture outlives it */
    int x = (L.rc.left + L.rc.right) / 2, y = (L.rc.top + L.rc.bottom) / 2;
    if (own)
        L.canvas = NULL;
    long_end();
    also_save(px, w, h, x, y);
    VirtualFree(px, 0, MEM_RELEASE);
}

/* Keep the buttons outside the selection whenever room allows (work area first, then monitor
 * margins such as the taskbar band) so capture exclusion is only needed as a last resort. */
static POINT bar_position(RECT rc, RECT mon, RECT work, int bw, int bh, int gap)
{
    int y_max = MAXI(work.top, work.bottom - bh);
    int x = CLAMPI(rc.right - bw, work.left, MAXI(work.left, work.right - bw));
    if (rc.bottom + gap + bh <= work.bottom)
        return (POINT){x, MAXI(work.top, rc.bottom + gap)};
    if (rc.top - gap - bh >= work.top)
        return (POINT){x, MINI(y_max, rc.top - gap - bh)};
    int side_y = CLAMPI(rc.bottom - bh, work.top, y_max);
    if (rc.right + gap + bw <= work.right)
        return (POINT){rc.right + gap, side_y};
    if (rc.left - gap - bw >= work.left)
        return (POINT){rc.left - gap - bw, side_y};
    int mx = CLAMPI(rc.right - bw, mon.left, MAXI(mon.left, mon.right - bw));
    int my = CLAMPI(rc.bottom - bh, mon.top, MAXI(mon.top, mon.bottom - bh));
    if (mon.bottom - rc.bottom >= bh)
        return (POINT){mx, rc.bottom + (mon.bottom - rc.bottom - bh) / 2};
    if (rc.top - mon.top >= bh)
        return (POINT){mx, mon.top + (rc.top - mon.top - bh) / 2};
    if (mon.right - rc.right >= bw)
        return (POINT){rc.right + (mon.right - rc.right - bw) / 2, my};
    if (rc.left - mon.left >= bw)
        return (POINT){mon.left + (rc.left - mon.left - bw) / 2, my};
    return (POINT){x, CLAMPI(rc.bottom - bh - scroll_px(6), work.top, y_max)};
}

/* Called by the capture, which closes right after: the selection becomes the region. */
bool long_active(void) { return U.on; }

/* The capture is still open: off the screen first, or it could be clicked behind the message. */
static void begin_failed(const WCHAR *why)
{
    ShowWindow(*(HWND *)(O + OV_HWND), SW_HIDE);
    MessageBoxW(NULL, why, L"Mica", MB_OK | MB_ICONWARNING | MB_TOPMOST);
}

void long_begin(void)
{
    long_end();
    begun++;
    const Shot *sh = (const Shot *)(O + OV_SHOT);
    const RECT *sel = (const RECT *)(O + OV_SEL);
    RECT rc = {sh->vx + sel->left, sh->vy + sel->top, sh->vx + sel->right, sh->vy + sel->bottom};
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    LOGF("scroll", "long_begin sh=(%d,%d,%d,%d) sel=(%d,%d,%d,%d) rc=(%d,%d,%d,%d) w=%d h=%d ocr=%d",
         sh->vx, sh->vy, sh->vw, sh->vh, sel->left, sel->top, sel->right, sel->bottom,
         rc.left, rc.top, rc.right, rc.bottom, w, h, ocr_there);
    if (w < 32 || h < 32) {
        LOGF("scroll", "long_begin abort: too small w=%d h=%d", w, h);
        begin_failed(T(LONG_TOO_SMALL));
        return;
    }
    POINT mid = {(rc.left + rc.right) / 2, (rc.top + rc.bottom) / 2};
    int vx0 = GetSystemMetrics(SM_XVIRTUALSCREEN), vy0 = GetSystemMetrics(SM_YVIRTUALSCREEN);
    U.vscr_rc = (RECT){vx0, vy0, vx0 + GetSystemMetrics(SM_CXVIRTUALSCREEN), vy0 + GetSystemMetrics(SM_CYVIRTUALSCREEN)};
    L.rc = rc, L.s = dpi_scale_at(mid);
    U.locked = false;
    U.hover = U.down = -1;
    U.on = true;
    if (!scroll_stitch_start(w, h)) {
        LOGF("scroll", "long_begin abort: stitch_start failed canvas=%d chash=%d fhash=%d phash=%d table=%d vote=%d shot=%d",
             L.canvas != NULL, L.chash != NULL, L.fhash != NULL, L.phash != NULL,
             L.table != NULL, L.vote != NULL, L.shot.px != NULL);
        long_end_ex(false);
        begin_failed(T(LONG_INIT_FAILED));
        return;
    }

    WNDCLASSW wc = {0};
    wc.lpfnWndProc = long_proc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = LONG_CLASS;
    RegisterClassW(&wc);
    MONITORINFO mi = {sizeof mi};
    GetMonitorInfoW(MonitorFromRect(&rc, MONITOR_DEFAULTTONEAREST), &mi);
    const RECT *mon = &mi.rcMonitor;

    /* the frame: a solid accent ring + 8 handles matching the capture overlay until scrolling starts */
    U.frame = win_make_frame(LONG_CLASS, rc, frame_border_t(), WS_EX_LAYERED);
    if (!U.frame) {
        LOGF("scroll", "long_begin abort: frame creation failed err=%lu", (unsigned long)GetLastError());
        long_end_ex(false);
        begin_failed(T(LONG_INIT_FAILED));
        return;
    }
    frame_sync_geom();
    int gap = U.frame_t + scroll_px(6);
    /* the bar: below the region, else above it, else inside its bottom edge */
    int bw, bh;
    bar_size(&bw, &bh);
    POINT bar = bar_position(rc, *mon, mi.rcWork, bw, bh, gap);
    RECT bar_rc = {bar.x, bar.y, bar.x + bw, bar.y + bh};
    /* the strip with the long picture: right of the region, else left, else over it; once the
     * page turns out to go sideways, above or below it (view_refit) */
    view_setup(mon, &mi.rcWork, &bar_rc);
    SetLastError(0);
    U.bar = make(WS_EX_LAYERED, bar.x, bar.y, bw, bh);
    DWORD bar_err = GetLastError();
    bool bar_img_ok = U.bar && img_create(&U.barimg, bw, bh);
    LOGF("scroll", "long_begin wins frame=%d view=%d bar=%d bar=(%d,%d,%d,%d) err=%lu",
         U.frame != NULL, U.view != NULL, U.bar != NULL, bar.x, bar.y, bw, bh, (unsigned long)bar_err);
    if (!bar_img_ok) {
        LOGF("scroll", "long_begin abort: bar=%d barimg=%d err=%lu", U.bar != NULL, U.barimg.px != NULL,
             (unsigned long)bar_err);
        long_end_ex(false);
        begin_failed(T(LONG_INIT_FAILED));
        return;
    }
    int round = 1; /* DWMWCP_DONOTROUND: SDF rounded corners handle transparency */
    DwmSetWindowAttribute(U.bar, 33, &round, sizeof round);
    cover_sync();
    hotkeys(true);
    show_windows(true);
    LOGF("scroll", "long_begin shown frame_vis=%d view_vis=%d bar_vis=%d",
         U.frame ? IsWindowVisible(U.frame) : -1, U.view ? IsWindowVisible(U.view) : -1,
         U.bar ? IsWindowVisible(U.bar) : -1);
    SetTimer(U.bar, TIMER_GRAB, 150, NULL); /* the first frame: once the capture window is off the screen */
    capture_note(END_LONG, NULL, true);
}
