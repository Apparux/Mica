/* Long screenshot interactive window controller: hollow resize frame, tick loop,
 * window procedures, hotkeys, and completion actions (OCR, edit, pin, save, copy). */
#include "scroll/scroll_internal.h"
#include "render/draw.h"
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
#define HK_CANCEL 1
#define HK_DONE 2
enum { SC_EDGE_L = 1, SC_EDGE_R = 2, SC_EDGE_T = 4, SC_EDGE_B = 8 };

extern uint8_t O[]; /* the capture's state (ov_layout.inc) */

static unsigned begun; /* long screenshots so far: one that waited for a dialog can tell whether it is still the one */

static void long_end(void);
static void long_done(int button);
static void hotkeys(bool on);
static HWND make(DWORD ex, int x, int y, int w, int h);
static POINT bar_position(RECT rc, RECT work, int bw, int bh, int gap);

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
    return L.locked ? frame_border_t() : frame_handle_sz();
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
    L.frame_t = frame_pad();
    if (!L.frame || !IsWindow(L.frame))
        return;
    if (L.locked) {
        win_move_frame(L.frame, L.rc, frame_border_t());
        return;
    }
    int w = L.rc.right - L.rc.left, h = L.rc.bottom - L.rc.top;
    int pad = L.frame_t, bt = frame_border_t();
    SetWindowPos(L.frame, HWND_TOPMOST, L.rc.left - pad, L.rc.top - pad, w + 2 * pad, h + 2 * pad,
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
    if (!SetWindowRgn(L.frame, rgn, TRUE))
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
    if (!L.locked) {
        int hs = frame_handle_sz();
        if (L.handleimg.w != hs || L.handleimg.h != hs) {
            img_destroy(&L.handleimg);
            img_create(&L.handleimg, hs, hs);
            if (L.handleimg.px) {
                Surf s = surf_img(&L.handleimg, 0, 0);
                d_fill(&s, (RECT){0, 0, hs, hs}, 0x2563EBu);
                ui_handle_draw(&s, (RECT){0, 0, hs, hs}, 1.5f * L.s, 1.5f * L.s, 0xFFFFFFu, 0x2563EBu, false);
                GdiFlush();
            }
        }
        if (L.handleimg.dc) {
            int w = L.rc.right - L.rc.left, hgt = L.rc.bottom - L.rc.top;
            for (int i = 0; i < 8; i++) {
                RECT hr = frame_handle_rect(i, w, hgt);
                BitBlt(dc, hr.left, hr.top, hs, hs, L.handleimg.dc, 0, 0, SRCCOPY);
            }
        }
    }
    EndPaint(h, &ps);
}

static void bar_size(int *bw, int *bh)
{
    *bw = scroll_px(244) + (BT_COUNT - 1 - scroll_bar_first()) * scroll_px(34) + scroll_px(38) + scroll_px(20);
    *bh = scroll_px(42);
}

static RECT bar_reposition(void)
{
    RECT bar_rc = {0, 0, 0, 0};
    if (!L.bar || !IsWindow(L.bar))
        return bar_rc;
    MONITORINFO mi = {sizeof mi};
    GetMonitorInfoW(MonitorFromRect(&L.rc, MONITOR_DEFAULTTONEAREST), &mi);
    POINT bar = bar_position(L.rc, mi.rcWork, L.barimg.w, L.barimg.h, L.frame_t + scroll_px(6));
    bar_rc = (RECT){bar.x, bar.y, bar.x + L.barimg.w, bar.y + L.barimg.h};
    SetWindowPos(L.bar, HWND_TOPMOST, bar.x, bar.y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
    return bar_rc;
}

static void view_setup(const RECT *mon, const RECT *work, const RECT *bar_rc)
{
    if (L.view) {
        DestroyWindow(L.view);
        L.view = NULL;
    }
    img_destroy(&L.viewimg);
    mem_free(L.thumb);
    L.thumb = NULL;
    L.tw = L.trows = L.tcap = 0;

    int w = L.rc.right - L.rc.left;
    ScrollViewLayout vl;
    if (scroll_view_layout(L.rc, *mon, *work, *bar_rc, L.frame_t, L.s, &vl)) {
        int vw = vl.rc.right - vl.rc.left, vh = vl.rc.bottom - vl.rc.top;
        L.tw = vl.tw;
        L.tcap = (int)((int64_t)L.max_rows * L.tw / w) + 1;
        L.thumb = mem_alloc((size_t)L.tcap * L.tw * 4);
        L.view = L.thumb ? make(WS_EX_LAYERED | WS_EX_TRANSPARENT, vl.rc.left, vl.rc.top, vw, vh) : NULL;
        if (!L.view || !img_create(&L.viewimg, vw, vh)) {
            if (L.view) { DestroyWindow(L.view); L.view = NULL; }
            mem_free(L.thumb);
            L.thumb = NULL;
            L.tw = 0;
        } else {
            int round = 1; /* DWMWCP_DONOTROUND: SDF rounded corners handle transparency */
            DwmSetWindowAttribute(L.view, 33, &round, sizeof round);
        }
    }
}

/* Other screenshot tools may capture these windows, but the region is read off the screen
 * too: one that has to stand on it is excluded from capture, the others are told to the tracker.
 * A low region needs the rows right next to it (L.clear): then none may cover them. */
static void cover_sync(void)
{
    RECT r, common;
    L.ncover = 0;
    HWND windows[] = {L.frame, L.bar, L.view};
    for (int i = 0; i < COUNTOF(windows); i++) {
        if (!windows[i] || !GetWindowRect(windows[i], &r))
            continue;
        bool over = L.clear || (windows[i] != L.frame && IntersectRect(&common, &r, &L.rc));
        bool hidden = SetWindowDisplayAffinity(windows[i], over ? 0x11u : 0u) && over; /* WDA_EXCLUDEFROMCAPTURE */
        if (!hidden)
            L.cover[L.ncover++] = r;
    }
}

static void frame_lock(void)
{
    if (L.locked)
        return;
    L.locked = true;
    if (L.frame && IsWindow(L.frame)) {
        LONG_PTR ex = GetWindowLongPtrW(L.frame, GWL_EXSTYLE);
        SetWindowLongPtrW(L.frame, GWL_EXSTYLE, ex | WS_EX_TRANSPARENT);
        frame_sync_geom();
        InvalidateRect(L.frame, NULL, FALSE);
    }
    bar_reposition();
    cover_sync();
    DwmFlush(); /* what is read next must show them where they are now */
}

static void long_apply_resize(void)
{
    int w = L.rc.right - L.rc.left, h = L.rc.bottom - L.rc.top;
    scroll_stitch_free();
    if (!scroll_stitch_start(w, h)) {
        long_end();
        return;
    }
    RECT bar_rc = bar_reposition();
    MONITORINFO mi = {sizeof mi};
    GetMonitorInfoW(MonitorFromRect(&L.rc, MONITOR_DEFAULTTONEAREST), &mi);
    view_setup(&mi.rcMonitor, &mi.rcWork, &bar_rc);
    cover_sync();
    L.quiet = 0;
    L.ui_dirty = false;
    L.last_ui_ms = 0;
    if (L.view) {
        scroll_view_update();
        SetWindowPos(L.view, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
    scroll_bar_update();
    SetWindowPos(L.bar, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SetTimer(L.bar, TIMER_GRAB, TICK_MS, NULL);
}

/* the text panel is gone: the keys and the scrolling are the long screenshot's again */
static void reading_end(void)
{
    L.reading = false;
    hotkeys(true);
    SetTimer(L.bar, TIMER_GRAB, TICK_MS, NULL);
    scroll_bar_update();
}

static void sample_frame(void)
{
    bool was_first = L.first, was_lost = L.lost;
    int rows = L.rows, pos = L.pos;
    if (was_first) { /* only now: the capture window is gone and the page is what lies below */
        L.clear = scroll_track_open() && L.h < scroll_px(480);
        cover_sync();
        if (L.clear) {
            DwmFlush();
            DwmFlush(); /* gone from what is read */
        }
    }
    if (!scroll_grab())
        return;
    ULONGLONG now = GetTickCount64();
    if (!scroll_stitch_frame()) {
        if (++L.quiet == QUIET_TICKS)
            SetTimer(L.bar, TIMER_GRAB, TICK_QUIET_MS, NULL);
        if (L.ui_dirty && (L.quiet == 2 || now - L.last_ui_ms >= UI_THROTTLE_MS)) {
            if (L.view)
                scroll_view_update();
            scroll_bar_update();
            L.last_ui_ms = now;
            L.ui_dirty = false;
        }
        return;
    }
    if (L.quiet >= QUIET_TICKS || was_first) {
        if (was_first)
            LOGF("scroll", "first_frame rows=%d lost=%d", L.rows, L.lost);
        SetTimer(L.bar, TIMER_GRAB, TICK_MS, NULL);
    }
    if (!L.locked && L.rows > L.h)
        frame_lock();
    L.quiet = 0;
    scroll_thumb_update();
    bool need_view = L.view && (rows != L.rows || pos != L.pos || was_lost != L.lost || L.healed_any);
    bool need_bar = (rows != L.rows || was_lost != L.lost);
    if (need_view || need_bar || L.ui_dirty) {
        if (was_first || was_lost != L.lost || !L.last_ui_ms || (now - L.last_ui_ms >= UI_THROTTLE_MS)) {
            if (need_view || (L.view && L.ui_dirty))
                scroll_view_update();
            if (need_bar || L.ui_dirty)
                scroll_bar_update();
            L.last_ui_ms = now;
            L.ui_dirty = false;
        } else if (need_view || need_bar) {
            L.ui_dirty = true;
        }
    }
}

static void tick(void)
{
    if (ov_active()) { /* a capture began: this one is over */
        LOGF("scroll", "tick abort: ov_active=1");
        long_end();
        return;
    }
    if (L.reading) { /* until the text panel is closed */
        if (ocr_picture_shown())
            return;
        reading_end();
    }
    sample_frame();
}

static int bar_hit(LPARAM lp)
{
    POINT p = {(short)LOWORD(lp), (short)HIWORD(lp)};
    for (int i = scroll_bar_first(); i < BT_COUNT; i++) {
        RECT b = scroll_bar_button(i);
        if (PtInRect(&b, p))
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
        if (L.on && !L.locked && !L.reading && LOWORD(lp) == HTCLIENT) {
            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(h, &pt);
            int w = L.rc.right - L.rc.left, hgt = L.rc.bottom - L.rc.top;
            int e = L.drag_edges ? L.drag_edges : frame_hit_edges(pt.x, pt.y, w, hgt);
            SetCursor(LoadCursorW(NULL, edge_cursor_id(e)));
            return TRUE;
        }
        break;
    case WM_LBUTTONDOWN:
        if (L.on && !L.locked && !L.reading) {
            POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            int w = L.rc.right - L.rc.left, hgt = L.rc.bottom - L.rc.top;
            int e = frame_hit_edges(pt.x, pt.y, w, hgt);
            if (!e)
                break;
            L.drag_edges = e;
            GetCursorPos(&L.drag_pt);
            L.drag_rc0 = L.rc;
            KillTimer(L.bar, TIMER_GRAB);
            if (L.view)
                ShowWindow(L.view, SW_HIDE);
            SetCapture(h);
            scroll_bar_update();
            return 0;
        }
        break;
    case WM_MOUSEMOVE:
        if (L.on && !L.locked && L.drag_edges) {
            POINT pt;
            GetCursorPos(&pt);
            int dx = pt.x - L.drag_pt.x, dy = pt.y - L.drag_pt.y;
            RECT nr = L.drag_rc0;
            const int min_sz = 32;
            if (L.drag_edges & SC_EDGE_L) nr.left = CLAMPI(nr.left + dx, L.vscr_rc.left, nr.right - min_sz);
            if (L.drag_edges & SC_EDGE_R) nr.right = CLAMPI(nr.right + dx, nr.left + min_sz, L.vscr_rc.right);
            if (L.drag_edges & SC_EDGE_T) nr.top = CLAMPI(nr.top + dy, L.vscr_rc.top, nr.bottom - min_sz);
            if (L.drag_edges & SC_EDGE_B) nr.bottom = CLAMPI(nr.bottom + dy, nr.top + min_sz, L.vscr_rc.bottom);
            if (!rect_eq(&nr, &L.rc)) {
                L.rc = nr;
                frame_sync_geom();
                InvalidateRect(L.frame, NULL, FALSE);
                bar_reposition();
                scroll_bar_update();
            }
            return 0;
        }
        break;
    case WM_LBUTTONUP:
    case WM_CAPTURECHANGED:
        if (L.drag_edges) {
            L.drag_edges = 0;
            if (GetCapture() == h)
                ReleaseCapture();
            if (!L.on)
                return 0;
            if (!rect_eq(&L.rc, &L.drag_rc0)) {
                long_apply_resize();
            } else {
                if (L.view)
                    SetWindowPos(L.view, HWND_TOPMOST, 0, 0, 0, 0,
                                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
                SetWindowPos(L.bar, HWND_TOPMOST, 0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
                scroll_bar_update();
                SetTimer(L.bar, TIMER_GRAB, TICK_MS, NULL);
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
    if (h == L.view && m == WM_PAINT) {
        scroll_view_paint(h);
        return 0;
    }
    if (h == L.frame)
        return frame_proc(h, m, wp, lp);
    if (h != L.bar || !L.on)
        return DefWindowProcW(h, m, wp, lp);
    switch (m) {
    case WM_PAINT: scroll_bar_paint(h); return 0;
    case WM_TIMER: tick(); return 0;
    case WM_HOTKEY:
        LOGF("scroll", "WM_HOTKEY wp=%d", (int)wp);
        if (wp == HK_DONE && L.drag_edges)
            return 0;
        long_done(wp == HK_DONE ? BT_OK : BT_CLOSE);
        return 0;
    case WM_MOUSEMOVE: {
        int at = bar_hit(lp);
        if (at != L.hover) {
            L.hover = at;
            scroll_bar_update();
        }
        TRACKMOUSEEVENT tme = {sizeof tme, TME_LEAVE, h, 0};
        TrackMouseEvent(&tme);
        return 0;
    }
    case WM_MOUSELEAVE:
        L.hover = L.down = -1;
        scroll_bar_update();
        return 0;
    case WM_LBUTTONDOWN:
        L.down = bar_hit(lp);
        scroll_bar_update();
        return 0;
    case WM_LBUTTONUP: {
        int at = bar_hit(lp), was = L.down;
        L.down = -1;
        scroll_bar_update();
        if (at >= 0 && at == was)
            long_done(at);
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

static void show_windows(bool show)
{
    if (show) {
        scroll_view_update();
        scroll_bar_update();
    }
    HWND windows[] = {L.frame, L.view, L.bar}; /* raise the buttons last */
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
        BOOL ok1 = RegisterHotKey(L.bar, HK_CANCEL, 0, VK_ESCAPE);
        BOOL ok2 = RegisterHotKey(L.bar, HK_DONE, 0, VK_RETURN);
        LOGF("scroll", "hotkeys on esc=%d enter=%d", ok1 != 0, ok2 != 0);
    } else {
        UnregisterHotKey(L.bar, HK_CANCEL);
        UnregisterHotKey(L.bar, HK_DONE);
    }
}

static void long_end_ex(bool notify)
{
    if (!L.on)
        return;
    LOGF("scroll", "long_end rows=%d", L.rows);
    L.on = false;
    if (L.bar) {
        KillTimer(L.bar, TIMER_GRAB);
        hotkeys(false);
    }
    if (L.reading)
        ocr_picture_hide();
    if (L.drag_edges && L.frame && GetCapture() == L.frame)
        ReleaseCapture();
    HWND w[3] = {L.frame, L.bar, L.view};
    for (int i = 0; i < 3; i++)
        if (w[i])
            DestroyWindow(w[i]);
    scroll_stitch_free();
    img_destroy(&L.handleimg);
    img_destroy(&L.barimg);
    img_destroy(&L.viewimg);
    mem_free(L.thumb);
    memset(&L, 0, sizeof L);
    if (notify)
        capture_note(END_LONG_DONE, NULL, true);
}

static void long_end(void) { long_end_ex(true); }

/* The text of the long picture as it is now. In the panel (it stands beside the region
 * and the strip, and the picture stops growing while it shows), or to the clipboard,
 * which ends the long screenshot like copying the picture does. */
static void long_text(bool panel)
{
    if (L.reading) { /* the button again: the panel goes, scrolling goes on */
        ocr_picture_hide();
        reading_end();
        return;
    }
    int rows = L.rows;
    RECT beside = L.rc, view;
    if (L.view && GetWindowRect(L.view, &view))
        beside = rect_union(beside, view);
    scroll_stitch_finish(); /* with what the last frame has below the canvas */
    bool sent = ocr_picture(L.canvas, L.w, L.rows, beside, panel ? L.bar : NULL);
    L.rows = rows;
    L.trows = MINI(L.trows, rows * L.tw / L.w);
    if (!sent && ocr_there) { /* the module is there, the picture could not be handed over: it stays */
        MessageBeep(MB_ICONWARNING);
        return;
    }
    if (!panel || !sent) {
        long_end();
        return;
    }
    L.reading = true;
    hotkeys(false); /* Enter and Esc are for the panel's text now */
    SetTimer(L.bar, TIMER_GRAB, 300, NULL);
    scroll_bar_update();
}

void long_cancel(void) { long_end(); }

/* a button of the bar, Enter (like its check mark) or Esc (like its cross) */
static void long_done(int button)
{
    LOGF("scroll", "long_done btn=%d first=%d rows=%d", button, L.first, L.rows);
    if (button == BT_CLOSE && !L.first && L.rows) { /* a picture would be lost: the user may be asked first */
        bool keys = !L.reading;
        if (keys)
            hotkeys(false); /* Esc and Enter are the question's while it shows */
        KillTimer(L.bar, TIMER_GRAB);
        bool go = leave_ok(L.bar);
        if (!L.on)
            return; /* ended meanwhile: a capture began */
        if (!go) {
            SetTimer(L.bar, TIMER_GRAB, L.reading ? 300 : TICK_MS, NULL);
            if (keys && !L.reading)
                hotkeys(true);
            return;
        }
    }
    if (button == BT_CLOSE || L.first || !L.rows) {
        long_end();
        return;
    }
    if (!L.reading)
        sample_frame(); /* the last scroll may have arrived between timer ticks */
    if (button == BT_OCR || button == BT_OCRCOPY) {
        long_text(button == BT_OCR);
        return;
    }
    if (L.reading) {
        ocr_picture_hide();
        L.reading = false;
        hotkeys(true); /* as long_end and the save dialog expect them */
    }
    KillTimer(L.bar, TIMER_GRAB);
    int rows = L.rows;
    scroll_stitch_finish();
    HWND daemon = *(HWND *)(O + OV_DAEMON);
    if (button == BT_EDIT) {
        uint32_t *canvas = L.canvas;
        int w = L.w, h = L.rows;
        POINT mid = {(L.rc.left + L.rc.right) / 2, (L.rc.top + L.rc.bottom) / 2};
        L.canvas = NULL;
        if (scroll_edit_open(canvas, w, h, mid, daemon)) {
            long_end_ex(false);
            return;
        }
        L.canvas = canvas;
        L.rows = rows;
        L.trows = MINI(L.trows, rows * L.tw / L.w);
        MessageBeep(MB_ICONWARNING);
        L.quiet = 0;
        SetTimer(L.bar, TIMER_GRAB, TICK_MS, NULL);
        return;
    }
    bool done; /* false: the dialog was cancelled, or the pin or the copy failed */
    if (button == BT_SAVE) {
        WCHAR path[MAX_PATH * 2];
        unsigned mine = begun;
        show_windows(false);
        hotkeys(false); /* Enter and Esc are the dialog's now */
        done = save_dialog(path, COUNTOF(path), (L.rc.left + L.rc.right) / 2, (L.rc.top + L.rc.bottom) / 2);
        if (!L.on || mine != begun)
            return; /* ended while the dialog was open, maybe by a capture that began another */
        if (done && !capture_saved(path, L.canvas, L.w, L.w, L.rows)) {
            MessageBoxW(NULL, T(OV_SAVE_FAILED), L"Mica", MB_OK | MB_ICONWARNING);
            if (mine != begun)
                return;
        }
    } else if (button == BT_PIN) {
        Img im;
        done = img_create(&im, L.w, L.rows);
        if (done) {
            memcpy(im.px, L.canvas, (size_t)L.w * L.rows * 4);
            done = capture_pin(&im, 0, 0, true);
        }
    } else {
        done = capture_copy(daemon, L.canvas, L.w, L.w, L.rows);
    }
    if (!done) {
        L.rows = rows; /* the picture stays: on with the scrolling */
        L.trows = MINI(L.trows, rows * L.tw / L.w);
        if (button == BT_SAVE) {
            show_windows(true);
            hotkeys(true);
        } else {
            MessageBeep(MB_ICONWARNING);
        }
        L.quiet = 0;
        SetTimer(L.bar, TIMER_GRAB, TICK_MS, NULL);
        return;
    }
    if (button == BT_SAVE) {
        long_end();
        return;
    }
    /* the end comes before also_save, so the canvas outlives it */
    uint32_t *canvas = L.canvas;
    int w = L.w, h = L.rows, x = (L.rc.left + L.rc.right) / 2, y = (L.rc.top + L.rc.bottom) / 2;
    L.canvas = NULL;
    long_end();
    also_save(canvas, w, h, x, y);
    VirtualFree(canvas, 0, MEM_RELEASE);
}

/* Keep the buttons clear of the taskbar on the selection's monitor, even for a spanning selection. */
static POINT bar_position(RECT rc, RECT work, int bw, int bh, int gap)
{
    int x = CLAMPI(rc.right - bw, work.left, MAXI(work.left, work.right - bw));
    int y = rc.bottom + gap;
    if (y + bh > work.bottom)
        y = rc.top - gap - bh >= work.top ? rc.top - gap - bh : rc.bottom - bh - scroll_px(6);
    return (POINT){x, CLAMPI(y, work.top, MAXI(work.top, work.bottom - bh))};
}

/* Called by the capture, which closes right after: the selection becomes the region. */
bool long_active(void) { return L.on; }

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
        return;
    }
    POINT mid = {(rc.left + rc.right) / 2, (rc.top + rc.bottom) / 2};
    int vx0 = GetSystemMetrics(SM_XVIRTUALSCREEN), vy0 = GetSystemMetrics(SM_YVIRTUALSCREEN);
    L.vscr_rc = (RECT){vx0, vy0, vx0 + GetSystemMetrics(SM_CXVIRTUALSCREEN), vy0 + GetSystemMetrics(SM_CYVIRTUALSCREEN)};
    L.rc = rc, L.s = dpi_scale_at(mid);
    L.locked = L.clear = false;
    L.hover = L.down = -1;
    L.on = true;
    if (!scroll_stitch_start(w, h)) {
        LOGF("scroll", "long_begin abort: stitch_start failed canvas=%d chash=%d fhash=%d phash=%d table=%d vote=%d shot=%d",
             L.canvas != NULL, L.chash != NULL, L.fhash != NULL, L.phash != NULL,
             L.table != NULL, L.vote != NULL, L.shot.px != NULL);
        long_end();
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
    L.frame = win_make_frame(LONG_CLASS, rc, frame_border_t(), WS_EX_LAYERED);
    frame_sync_geom();
    int gap = L.frame_t + scroll_px(6);
    /* the bar: below the region, else above it, else inside its bottom edge */
    int bw, bh;
    bar_size(&bw, &bh);
    POINT bar = bar_position(rc, mi.rcWork, bw, bh, gap);
    RECT bar_rc = {bar.x, bar.y, bar.x + bw, bar.y + bh};
    /* the strip with the long picture: right of the region, else left, else over it */
    view_setup(mon, &mi.rcWork, &bar_rc);
    SetLastError(0);
    L.bar = make(WS_EX_LAYERED, bar.x, bar.y, bw, bh);
    DWORD bar_err = GetLastError();
    bool bar_img_ok = L.bar && img_create(&L.barimg, bw, bh);
    LOGF("scroll", "long_begin wins frame=%d view=%d bar=%d bar=(%d,%d,%d,%d) err=%lu",
         L.frame != NULL, L.view != NULL, L.bar != NULL, bar.x, bar.y, bw, bh, (unsigned long)bar_err);
    if (!bar_img_ok) {
        LOGF("scroll", "long_begin abort: bar=%d barimg=%d err=%lu", L.bar != NULL, L.barimg.px != NULL,
             (unsigned long)bar_err);
        long_end();
        return;
    }
    int round = 1; /* DWMWCP_DONOTROUND: SDF rounded corners handle transparency */
    DwmSetWindowAttribute(L.bar, 33, &round, sizeof round);
    cover_sync();
    hotkeys(true);
    show_windows(true);
    LOGF("scroll", "long_begin shown frame_vis=%d view_vis=%d bar_vis=%d",
         L.frame ? IsWindowVisible(L.frame) : -1, L.view ? IsWindowVisible(L.view) : -1,
         L.bar ? IsWindowVisible(L.bar) : -1);
    SetTimer(L.bar, TIMER_GRAB, 150, NULL); /* the first frame: once the capture window is off the screen */
    capture_note(END_LONG, NULL, true);
}
