/* Pin windows: drag to move, wheel to zoom, Ctrl+wheel for opacity,
 * select text over the image, Esc to clear or close, right-click for a menu. */
#include "pin/pin.h"
#include "pin/pin_internal.h"
#include "image/image.h"
#include "core/lang.h"
#include "ocr/ocr.h"
#include "overlay/overlay.h"
#include "core/config.h"
#include "settings/settings.h"
#include "resource.h"
#include "shelf/shelf.h"
#include "ui/ui_chrome.h"
#include <dwmapi.h>
#include <imm.h>
#include <math.h>
#include <windowsx.h>

#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWA_BORDER_COLOR
#define DWMWA_BORDER_COLOR 34
#endif
#ifndef DWMWA_COLOR_NONE
#define DWMWA_COLOR_NONE 0xFFFFFFFEu
#endif

#define PIN_COL_REST_LIGHT  0xCBD5E1u
#define PIN_COL_REST_DARK   0x334155u

#define WM_APP_OUTLINE (WM_APP + 7)

enum { PIN_EDGE_L = 1, PIN_EDGE_R = 2, PIN_EDGE_T = 4, PIN_EDGE_B = 8 };

PinState g_pin;

static void pin_seed_clear(void)
{
    if (g_pin.seed_text) {
        pin_text_free(g_pin.seed_text);
        g_pin.seed_text = NULL;
    }
    g_pin.seed_w = g_pin.seed_h = 0;
    pin_qr_seed_clear();
}

/* Paint while cloaked. WM_PAINT can finish before DWM picks up the GDI
 * surface, leaving a white frame if the cloak comes off immediately. */
void pin_reveal(Pin *first, Pin *end)
{
    BOOL on = TRUE, off = FALSE;
    for (Pin *p = first; p != end; p = p->next) {
        DwmSetWindowAttribute(p->hwnd, DWMWA_CLOAK, &on, sizeof on);
        ShowWindow(p->hwnd, SW_SHOWNOACTIVATE);
        RedrawWindow(p->hwnd, NULL, NULL, RDW_INVALIDATE | RDW_UPDATENOW);
    }
    GdiFlush();
    DwmFlush(); /* one composition wait even when restoring several pins */
    for (Pin *p = first; p != end; p = p->next)
        DwmSetWindowAttribute(p->hwnd, DWMWA_CLOAK, &off, sizeof off);
}

/* A pin is above other windows when all pins are, when it was told to be itself,
 * or while click-through is enabled so clicking underneath does not bury it. */
void pin_layer(Pin *p)
{
    SetWindowPos(p->hwnd, (g_pin.top_all || p->top || p->click_through) ? HWND_TOPMOST : HWND_NOTOPMOST,
                 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void pin_top_all(bool on)
{
    g_pin.top_all = on;
    for (Pin *p = g_pin.list; p; p = p->next)
        pin_layer(p);
}

bool pin_is_active(const Pin *p)
{
    return !p->click_through && (p->hovered || p->drag || GetForegroundWindow() == p->hwnd);
}

uint32_t pin_border_rgb(const Pin *p)
{
    if (p->click_through)
        return PIN_COL_THROUGH;
    if (pin_is_active(p))
        return PIN_COL_ACCENT;
    return theme_is_dark(g_pin.shelf_theme) ? PIN_COL_REST_DARK : PIN_COL_REST_LIGHT;
}

void pin_sync_chrome(Pin *p, bool repaint_outline)
{
    if (!p || !p->hwnd || !g_pin.frame)
        return;
    if (p->win11_round) {
        RECT rc;
        GetClientRect(p->hwnd, &rc);
        DWORD want_corner = (rc.right < 24 || rc.bottom < 24) ? 1u : (rc.right < 64 || rc.bottom < 64) ? 3u : 2u;
        if (want_corner != p->corner_pref &&
            SUCCEEDED(DwmSetWindowAttribute(p->hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &want_corner, sizeof want_corner)))
            p->corner_pref = want_corner;
    }
    uint32_t col = pin_border_rgb(p);
    if (col != p->border_rgb) {
        p->border_rgb = col;
        if (p->win11_border) {
            COLORREF bc = ui_cref(col);
            DwmSetWindowAttribute(p->hwnd, DWMWA_BORDER_COLOR, &bc, sizeof bc);
        } else if (repaint_outline && IsWindowVisible(p->hwnd)) {
            InvalidateRect(p->hwnd, NULL, FALSE);
        }
    }
}

static void pin_apply_frame(Pin *p, bool live)
{
    if (!p || !p->hwnd)
        return;
    HWND hw = p->hwnd;
    if (live) {
        LONG_PTR style = GetWindowLongPtrW(hw, GWL_STYLE);
        LONG_PTR want = g_pin.frame ? (style | WS_CAPTION) : (style & ~(LONG_PTR)WS_CAPTION);
        if (want != style)
            SetWindowLongPtrW(hw, GWL_STYLE, want);
    }
    DWORD ncrp = g_pin.frame ? (DWORD)DWMNCRP_USEWINDOWSTYLE : (DWORD)DWMNCRP_DISABLED;
    DwmSetWindowAttribute(hw, DWMWA_NCRENDERING_POLICY, &ncrp, sizeof ncrp);
    MARGINS mg = {0, 0, 0, g_pin.frame ? 1 : 0};
    DwmExtendFrameIntoClientArea(hw, &mg);
    if (g_pin.frame) {
        RECT wr;
        GetWindowRect(hw, &wr);
        int w = wr.right - wr.left, h = wr.bottom - wr.top;
        DWORD corner = (w < 24 || h < 24) ? 1u : (w < 64 || h < 64) ? 3u : 2u; /* DWMWCP_ROUND on normal pins */
        p->win11_round = SUCCEEDED(DwmSetWindowAttribute(hw, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof corner));
        p->corner_pref = p->win11_round ? corner : 1u;
        COLORREF bc = ui_cref(pin_border_rgb(p));
        p->win11_border = SUCCEEDED(DwmSetWindowAttribute(hw, DWMWA_BORDER_COLOR, &bc, sizeof bc));
        p->border_rgb = 0xFFFFFFFFu;
        pin_sync_chrome(p, false);
    } else {
        DWORD corner = 1u; /* DWMWCP_DONOTROUND */
        DwmSetWindowAttribute(hw, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof corner);
        p->win11_round = false;
        p->corner_pref = 1u;
        COLORREF bc = DWMWA_COLOR_NONE;
        DwmSetWindowAttribute(hw, DWMWA_BORDER_COLOR, &bc, sizeof bc);
        p->win11_border = false;
        p->border_rgb = 0xFFFFFFFFu;
    }
    if (live) {
        SetWindowPos(hw, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        if (IsWindowVisible(hw))
            InvalidateRect(hw, NULL, FALSE);
    }
}

void pin_set_frame(bool on)
{
    if (g_pin.frame == on)
        return;
    g_pin.frame = on;
    for (Pin *p = g_pin.list; p; p = p->next)
        pin_apply_frame(p, true);
}

void pin_set_shelf(bool enabled, bool keep_closed, int max_items, int theme)
{
    bool theme_changed = g_pin.shelf_theme != theme;
    g_pin.shelf_enabled = enabled;
    g_pin.shelf_closed = enabled && keep_closed;
    g_pin.shelf_max = max_items;
    g_pin.shelf_theme = theme;
    if (theme_changed) {
        for (Pin *p = g_pin.list; p; p = p->next)
            pin_sync_chrome(p, true);
    }
}

static Pin *pin_of(HWND h) { return (Pin *)GetWindowLongPtrW(h, GWLP_USERDATA); }

static float pin_scale(Pin *p) { return (float)GetDpiForWindow(p->hwnd) / 96.f; }

void pin_scan(Pin *p)
{
    if (!g_pin.live_text || !ocr_there || !p || !p->hwnd || p->text || p->rescan_pending)
        return;
    if (!p->ocr_token) {
        if (!g_pin.next_scan_id)
            g_pin.next_scan_id = 0x100000;
        p->ocr_token = ++g_pin.next_scan_id;
    }
    ocr_pin_scan(p->ocr_token, p->img.px, p->img.w, p->img.h, pin_scale(p), g_pin.daemon);
}

bool pin_text_apply(int pin_id, const void *wire, size_t size)
{
    if (!g_pin.live_text || pin_id <= 0)
        return false;
    for (Pin *p = g_pin.list; p; p = p->next) {
        if (p->ocr_token != pin_id || !p->hwnd || p->text)
            continue;
        p->text = pin_text_from_wire(wire, size);
        return p->text != NULL;
    }
    return false;
}

static void selection_changed(Pin *p, RECT before)
{
    if (!pin_text_has_sel(p->text)) img_destroy(&p->scaled_cache);
    RECT r = rect_union(before, pin_text_sel_bounds(p->text)), rc;
    if (rect_empty(&r)) return;
    GetClientRect(p->hwnd, &rc);
    r.left = MulDiv(r.left, rc.right, p->img.w);
    r.top = MulDiv(r.top, rc.bottom, p->img.h);
    r.right = MulDiv(r.right, rc.right, p->img.w);
    r.bottom = MulDiv(r.bottom, rc.bottom, p->img.h);
    InflateRect(&r, 2, 2);
    InvalidateRect(p->hwnd, &r, FALSE);
}

void pin_clear_selection(Pin *p)
{
    if (p->selecting) {
        p->selecting = false;
        if (GetCapture() == p->hwnd) ReleaseCapture();
    }
    if (!pin_text_has_sel(p->text)) return;
    RECT before = pin_text_sel_bounds(p->text);
    pin_text_clear_sel(p->text);
    selection_changed(p, before);
}

void pin_ocr_available(void)
{
    bool ready = g_pin.live_text && ocr_there;
    if (g_pin.ocr_ready == ready) return;
    g_pin.ocr_ready = ready;
    if (ready)
        for (Pin *p = g_pin.list; p; p = p->next) pin_scan(p);
}

void pin_seed_next_text(PinText *text, int w, int h)
{
    pin_seed_clear();
    if (!g_pin.live_text || !text || w <= 0 || h <= 0) {
        pin_text_free(text);
        return;
    }
    g_pin.seed_text = text;
    g_pin.seed_w = w;
    g_pin.seed_h = h;
}

void pin_set_live_text(bool on)
{
    if (g_pin.live_text && !on) {
        pin_seed_clear();
        for (Pin *p = g_pin.list; p; p = p->next) {
            if (p->hwnd)
                KillTimer(p->hwnd, PIN_TIMER_RESCAN);
            p->rescan_pending = false;
            pin_clear_selection(p);
            if (p->ocr_token)
                ocr_pin_cancel(p->ocr_token);
        }
    }
    g_pin.live_text = on;
    pin_ocr_available();
}

static void label_changed(Pin *p, RECT place)
{
    InvalidateRect(p->hwnd, p->rough ? NULL : &place, FALSE);
}

void pin_layout_label(Pin *p, const WCHAR *text, int cw, int ch)
{
    lstrcpynW(p->label, text, COUNTOF(p->label));
    float s = pin_scale(p);
    int pad_x = MAXI(4, (int)lroundf(10.f * s));
    int pad_y = MAXI(2, (int)lroundf(4.f * s));
    HDC dc = GetDC(p->hwnd);
    HFONT f = pin_label_font(s, p->label);
    HGDIOBJ of = SelectObject(dc, f);
    SIZE sz = {0, 0};
    GetTextExtentPoint32W(dc, p->label, lstrlenW(p->label), &sz);
    SelectObject(dc, of);
    DeleteObject(f);
    ReleaseDC(p->hwnd, dc);

    int pw = MINI(cw, (int)sz.cx + pad_x * 2);
    int ph = MINI(ch, (int)sz.cy + pad_y * 2);
    int mg = (int)lroundf(8.f * s);
    int x0 = (pw + mg * 2 <= cw) ? mg : MAXI(0, (cw - pw) / 2);
    int y0 = (ph + mg * 2 <= ch) ? mg : MAXI(0, (ch - ph) / 2);

    p->label_rc = (RECT){x0, y0, x0 + pw, y0 + ph};
    p->label_s = s;
    SetTimer(p->hwnd, PIN_TIMER_LABEL, 900, NULL);
}

void pin_flash_label(Pin *p, const WCHAR *text)
{
    RECT cr, was = p->label_rc;
    GetClientRect(p->hwnd, &cr);
    pin_layout_label(p, text, MAXI(1, cr.right), MAXI(1, cr.bottom));
    label_changed(p, rect_union(was, p->label_rc));
}

void pin_resize_zoom(Pin *p, float z, int x, int y, int w, int h)
{
    p->zoom = z;
    WCHAR t[16];
    wsprintfW(t, L"%d%%", (int)lroundf(z * 100.f));
    RECT rc;
    GetClientRect(p->hwnd, &rc);
    if (w == rc.right && h == rc.bottom) {
        if (!p->wheel.wait) pin_flash_label(p, t);
        return;
    }
    p->rough = pin_scale_preview(&p->img, w, h);
    pin_layout_label(p, t, w, h);
    pin_resize(p, x, y, w, h, g_pin.frame);
    pin_sync_chrome(p, false);
}

void pin_stop_wheel(Pin *p)
{
    pin_wheel_cancel(p);
    pin_finish_resize(p, g_pin.frame);
}

void pin_set_alpha(Pin *p, int pct)
{
    p->alpha = CLAMPI(pct, 10, 100);
    if (p->zoom_layer) pin_finish_resize(p, g_pin.frame);
    else pin_apply_alpha(p);
    WCHAR t[24];
    wsprintfW(t, T(PIN_OPACITY), p->alpha);
    pin_flash_label(p, t);
}

void pin_free(Pin *p)
{
    pin_qr_free(p);
    pin_text_free(p->text);
    img_destroy(&p->zoom_buf);
    img_destroy(&p->scaled_cache);
    pin_mip_free(p->mip);
    img_destroy(&p->img);
    mem_free(p);
}

static int pin_edge_hit(Pin *p, POINT pt)
{
    RECT rc;
    GetClientRect(p->hwnd, &rc);
    int b = MAXI(5, (int)lroundf(6.f * pin_scale(p)));
    int bx = MINI(b, MAXI(0, (rc.right - 8) / 2));
    int by = MINI(b, MAXI(0, (rc.bottom - 8) / 2));
    int cx = MINI(b * 2, MAXI(0, (rc.right - 8) / 2));
    int cy = MINI(b * 2, MAXI(0, (rc.bottom - 8) / 2));
    int e = 0;
    if (bx > 0) {
        if (pt.x < bx) e |= PIN_EDGE_L;
        else if (pt.x >= rc.right - bx) e |= PIN_EDGE_R;
    }
    if (by > 0) {
        if (pt.y < by) e |= PIN_EDGE_T;
        else if (pt.y >= rc.bottom - by) e |= PIN_EDGE_B;
    }
    if ((e & (PIN_EDGE_L | PIN_EDGE_R)) && !(e & (PIN_EDGE_T | PIN_EDGE_B)) && cy > 0) {
        if (pt.y < cy) e |= PIN_EDGE_T;
        else if (pt.y >= rc.bottom - cy) e |= PIN_EDGE_B;
    } else if ((e & (PIN_EDGE_T | PIN_EDGE_B)) && !(e & (PIN_EDGE_L | PIN_EDGE_R)) && cx > 0) {
        if (pt.x < cx) e |= PIN_EDGE_L;
        else if (pt.x >= rc.right - cx) e |= PIN_EDGE_R;
    }
    return e;
}

static const WCHAR *pin_edge_cursor(int e)
{
    if (e == (PIN_EDGE_L | PIN_EDGE_T) || e == (PIN_EDGE_R | PIN_EDGE_B))
        return IDC_SIZENWSE;
    if (e == (PIN_EDGE_R | PIN_EDGE_T) || e == (PIN_EDGE_L | PIN_EDGE_B))
        return IDC_SIZENESW;
    if (e & (PIN_EDGE_L | PIN_EDGE_R))
        return IDC_SIZEWE;
    if (e & (PIN_EDGE_T | PIN_EDGE_B))
        return IDC_SIZENS;
    return IDC_SIZEALL;
}

static bool text_point(Pin *p, POINT pt, float *x, float *y)
{
    if (!g_pin.live_text || !p->text) return false;
    RECT rc;
    GetClientRect(p->hwnd, &rc);
    if (rect_empty(&rc)) return false;
    *x = (float)pt.x * p->img.w / rc.right;
    *y = (float)pt.y * p->img.h / rc.bottom;
    return true;
}

static void extend_selection(Pin *p, LPARAM lp)
{
    POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
    float x, y;
    PinPos focus;
    if (!text_point(p, pt, &x, &y) || !pin_text_locate(p->text, x, y, true, &focus) ||
        (focus.line == p->focus.line && focus.ch == p->focus.ch)) return;
    RECT before = pin_text_sel_bounds(p->text);
    p->focus = focus;
    pin_text_extend(p->text, focus);
    selection_changed(p, before);
}

static LRESULT CALLBACK pin_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_NCCREATE) {
        Pin *np = ((CREATESTRUCTW *)lp)->lpCreateParams;
        np->hwnd = h;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)np);
    }
    Pin *p = pin_of(h);
    if (!p)
        return DefWindowProcW(h, m, wp, lp);
    switch (m) {
    case WM_NCCALCSIZE:
        if (wp)
            return 0; /* no non-client area: the image is the whole window */
        break;
    case WM_NCHITTEST:
        return p->click_through ? HTTRANSPARENT : HTCLIENT;
    case WM_NCACTIVATE:
        return DefWindowProcW(h, m, wp, -1); /* do not repaint a frame we do not have */
    case WM_GETMINMAXINFO: {
        MINMAXINFO *mm = (MINMAXINFO *)lp;
        mm->ptMinTrackSize.x = mm->ptMinTrackSize.y = 1;
        mm->ptMaxTrackSize.x = mm->ptMaxTrackSize.y = 32000;
        return 0;
    }
    case WM_SYSCOMMAND: {
        UINT c = (UINT)(wp & 0xFFF0);
        if (c == SC_MAXIMIZE || c == SC_MINIMIZE || c == SC_SIZE || c == SC_RESTORE)
            return 0;
        break;
    }
    case WM_DPICHANGED:
        return 0; /* keep physical pixel size across monitors */
    case WM_DISPLAYCHANGE: {
        MONITORINFO mi = {sizeof mi};
        RECT r;
        if (MonitorFromWindow(h, MONITOR_DEFAULTTONULL) ||
            !GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi))
            return 0;
        /* It would be off every monitor now: into the nearest one, at the same pixel size. */
        pin_stop_wheel(p);
        GetWindowRect(h, &r);
        int x = CLAMPI(r.left, mi.rcWork.left, MAXI(mi.rcWork.left, mi.rcWork.right - (r.right - r.left)));
        int y = CLAMPI(r.top, mi.rcWork.top, MAXI(mi.rcWork.top, mi.rcWork.bottom - (r.bottom - r.top)));
        SetWindowPos(h, NULL, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_DWMNCRENDERINGCHANGED: {
        LRESULT res = DefWindowProcW(h, m, wp, lp);
        pin_clear_stale_rgn(p); /* translucent and click-through pins are layered at rest too */
        return res;
    }
    case WM_SETTINGCHANGE:
        if (lp && !lstrcmpW((const WCHAR *)lp, L"ImmersiveColorSet"))
            pin_sync_chrome(p, true);
        return 0;
    case WM_ACTIVATE: /* the outline changes color; posted, as GetForegroundWindow is right only after the activation */
        PostMessageW(h, WM_APP_OUTLINE, 0, 0);
        break;
    case WM_APP_OUTLINE:
        pin_sync_chrome(p, true);
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT && (HWND)wp == h) {
            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(h, &pt);
            int e = p->drag ? p->resize_edge : pin_edge_hit(p, pt);
            float x, y;
            bool text = !e && !p->drag && GetKeyState(VK_MENU) >= 0 &&
                        text_point(p, pt, &x, &y) && pin_text_hit(p->text, x, y);
            SetCursor(LoadCursorW(NULL, text ? IDC_IBEAM : pin_edge_cursor(e)));
            return TRUE;
        }
        break;
    case WM_PAINT:
        pin_paint(p, g_pin.frame);
        return 0;
    case WM_LBUTTONDOWN: {
        if (p->click_through)
            return 0;
        pin_stop_wheel(p);
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        p->resize_edge = pin_edge_hit(p, pt);
        if (!p->resize_edge) {
            float x, y;
            if (GetKeyState(VK_MENU) >= 0 && text_point(p, pt, &x, &y) &&
                pin_text_locate(p->text, x, y, false, &p->focus)) {
                RECT before = pin_text_sel_bounds(p->text);
                pin_text_select(p->text, p->focus, p->focus);
                selection_changed(p, before);
                SetForegroundWindow(h);
                SetCapture(h);
                p->selecting = true;
                SetCursor(LoadCursorW(NULL, IDC_IBEAM));
                return 0;
            }
            pin_clear_selection(p);
        }
        SetCapture(h);
        p->drag = true;
        pin_sync_chrome(p, true);
        GetCursorPos(&p->drag_pt);
        GetWindowRect(h, &p->win_rc);
        p->win_pt.x = p->win_rc.left;
        p->win_pt.y = p->win_rc.top;
        SetCursor(LoadCursorW(NULL, pin_edge_cursor(p->resize_edge)));
        return 0;
    }
    case WM_MOUSEMOVE:
        if (p->selecting) {
            extend_selection(p, lp);
            return 0;
        }
        if (!p->hovered) {
            p->hovered = true;
            TRACKMOUSEEVENT tme = {sizeof tme, TME_LEAVE, h, 0};
            TrackMouseEvent(&tme);
            pin_sync_chrome(p, true);
        }
        if (p->drag) {
            POINT c;
            GetCursorPos(&c);
            if (!p->resize_edge) {
                int nx = p->win_pt.x + c.x - p->drag_pt.x;
                int ny = p->win_pt.y + c.y - p->drag_pt.y;
                SetWindowPos(h, NULL, nx, ny, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                if (g_pin.shelf_enabled) {
                    RECT cur_rc = {nx, ny, nx + (p->win_rc.right - p->win_rc.left),
                                   ny + (p->win_rc.bottom - p->win_rc.top)};
                    bool over = shelf_pin_drag_check(c, &cur_rc, true, true);
                    if (over && !p->shelf_over) {
                        pin_flash_label(p, T(SH_DROP_HINT));
                    } else if (!over && p->shelf_over) {
                        KillTimer(h, PIN_TIMER_LABEL);
                        label_changed(p, p->label_rc);
                        p->label_rc = (RECT){0};
                    }
                    p->shelf_over = over;
                }
            } else {
                int e = p->resize_edge;
                int dx = c.x - p->drag_pt.x, dy = c.y - p->drag_pt.y;
                int w0 = p->win_rc.right - p->win_rc.left;
                int h0 = p->win_rc.bottom - p->win_rc.top;
                int cw = (e & PIN_EDGE_L) ? w0 - dx : (e & PIN_EDGE_R) ? w0 + dx : w0;
                int ch = (e & PIN_EDGE_T) ? h0 - dy : (e & PIN_EDGE_B) ? h0 + dy : h0;
                bool has_h = (e & (PIN_EDGE_L | PIN_EDGE_R)) != 0;
                bool has_v = (e & (PIN_EDGE_T | PIN_EDGE_B)) != 0;
                float z;
                if (has_h && has_v) {
                    double iw = (double)p->img.w, ih = (double)p->img.h;
                    z = (float)(((double)cw * iw + (double)ch * ih) / (iw * iw + ih * ih));
                } else if (has_h) {
                    z = (float)cw / (float)p->img.w;
                } else {
                    z = (float)ch / (float)p->img.h;
                }
                float maxz = fminf(16.f, 16000.f / (float)MAXI(p->img.w, p->img.h));
                z = fmaxf(0.05f, fminf(z, maxz));
                int nw = MAXI(8, (int)lroundf((float)p->img.w * z));
                int nh = MAXI(8, (int)lroundf((float)p->img.h * z));
                int nx = (e & PIN_EDGE_L) ? p->win_rc.right - nw
                       : (e & PIN_EDGE_R) ? p->win_rc.left
                                          : (p->win_rc.left + p->win_rc.right - nw) / 2;
                int ny = (e & PIN_EDGE_T) ? p->win_rc.bottom - nh
                       : (e & PIN_EDGE_B) ? p->win_rc.top
                                          : (p->win_rc.top + p->win_rc.bottom - nh) / 2;
                pin_resize_zoom(p, z, nx, ny, nw, nh);
            }
        }
        return 0;
    case WM_LBUTTONUP:
    case WM_CAPTURECHANGED:
        if (p->selecting) {
            p->selecting = false;
            if (m == WM_LBUTTONUP) {
                extend_selection(p, lp);
                if (GetCapture() == h) ReleaseCapture();
            }
            return 0;
        }
        if (p->drag) {
            bool drop_shelf = p->shelf_over;
            p->drag = false;
            p->resize_edge = 0;
            p->shelf_over = false;
            if (drop_shelf)
                shelf_pin_drag_check((POINT){0, 0}, NULL, false, true);
            if (m == WM_LBUTTONUP)
                ReleaseCapture();
            if (m == WM_LBUTTONUP && drop_shelf && g_pin.shelf_enabled &&
                shelf_add_pixels(p->img.px, p->img.w, p->img.w, p->img.h, true,
                                 g_pin.shelf_enabled, g_pin.shelf_max, g_pin.shelf_theme)) {
                DestroyWindow(h);
                return 0;
            }
            pin_finish_resize(p, g_pin.frame);
        } else {
            p->resize_edge = 0;
            p->shelf_over = false;
        }
        if (IsWindow(h)) {
            POINT cur;
            RECT wr;
            GetCursorPos(&cur);
            GetWindowRect(h, &wr);
            bool in = PtInRect(&wr, cur) != 0;
            if (in != p->hovered) {
                p->hovered = in;
                if (in) {
                    TRACKMOUSEEVENT tme = {sizeof tme, TME_LEAVE, h, 0};
                    TrackMouseEvent(&tme);
                }
            }
            pin_sync_chrome(p, true);
        }
        return 0;
    case WM_MOUSELEAVE:
        if (p->hovered) {
            p->hovered = false;
            pin_sync_chrome(p, true);
        }
        return 0;
    case WM_LBUTTONDBLCLK: {
        if (p->click_through)
            return 0;
        pin_stop_wheel(p);
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        float x, y;
        PinPos a, b;
        if (!text_point(p, pt, &x, &y) || !pin_text_word_range(p->text, x, y, &a, &b)) {
            pin_dismiss(p);
            return 0;
        }
        RECT before = pin_text_sel_bounds(p->text);
        pin_text_select(p->text, a, b);
        selection_changed(p, before);
        SetForegroundWindow(h);
        return 0;
    }
    case WM_MOUSEWHEEL: {
        if (p->click_through)
            return 0;
        int d = GET_WHEEL_DELTA_WPARAM(wp);
        if (!d) return 0;
        if (GET_KEYSTATE_WPARAM(wp) & MK_CONTROL) {
            pin_wheel_cancel(p);
            pin_set_alpha(p, p->alpha + (d > 0 ? 10 : -10));
        } else {
            POINT c = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            pin_wheel_input(p, d, c);
        }
        return 0;
    }
    case WM_PIN_ZOOM_FRAME:
        if (p->wheel.wait && wp == (WPARAM)p->wheel.wait) pin_wheel_tick(p);
        return 0;
    case WM_KILLFOCUS:
        p->esc_down = false;
        break;
    case WM_KEYDOWN: {
        if (p->click_through)
            return 0;
        bool ctrl = GetKeyState(VK_CONTROL) < 0;
        bool shift = GetKeyState(VK_SHIFT) < 0;
        bool alt = GetKeyState(VK_MENU) < 0;
        if (wp == VK_ESCAPE) {
            if (!(lp & (1L << 30))) {
                p->esc_down = !p->selecting && !pin_text_has_sel(p->text);
                if (!p->esc_down) pin_clear_selection(p);
            }
        } else if (!ctrl && !alt && !shift && wp == VK_SPACE) {
            if (!(lp & (1L << 30))) pin_edit(p);
        } else if (ctrl && !alt && wp == 'C') {
            if (pin_text_has_sel(p->text)) pin_copy_selection(p);
            else pin_copy(p);
        } else if (ctrl && !alt && wp == 'A' && g_pin.live_text && p->text) {
            RECT before = pin_text_sel_bounds(p->text);
            pin_text_select_all(p->text);
            selection_changed(p, before);
        } else if (ctrl && !alt && wp == 'S') {
            pin_save(p);
        } else if (ctrl && !alt && !shift && wp == 'R') {
            pin_apply_xform(p, PIN_XFORM_CW90);
        } else if (ctrl && !alt && shift && wp == 'R') {
            pin_apply_xform(p, PIN_XFORM_CCW90);
        } else if (ctrl && !alt && shift && wp == 'H') {
            pin_apply_xform(p, PIN_XFORM_FLIP_H);
        } else if (ctrl && !alt && shift && wp == 'V') {
            pin_apply_xform(p, PIN_XFORM_FLIP_V);
        } else if (ctrl && !alt && !shift && wp == 'T') {
            pin_set_through(p, true);
        } else if (ctrl && !alt && !shift && (wp == '0' || wp == VK_NUMPAD0)) {
            pin_reset_view(p);
        }
        return 0;
    }
    case WM_KEYUP:
        if (p->click_through)
            return 0;
        if (wp == VK_ESCAPE && p->esc_down) {
            p->esc_down = false;
            pin_dismiss(p);
        }
        return 0;
    case WM_CONTEXTMENU: {
        if (p->click_through)
            return 0;
        pin_stop_wheel(p);
        POINT at = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (at.x == -1 && at.y == -1) {
            RECT wr;
            GetWindowRect(h, &wr);
            at.x = wr.left;
            at.y = wr.top;
        }
        pin_menu(p, at);
        return 0;
    }
    case WM_TIMER:
        if (wp == PIN_TIMER_LABEL) {
            KillTimer(h, PIN_TIMER_LABEL);
            label_changed(p, p->label_rc);
            p->label_rc = (RECT){0};
        } else if (wp == PIN_TIMER_REST && !p->wheel.wait) {
            KillTimer(h, PIN_TIMER_REST);
            pin_finish_resize(p, g_pin.frame);
        } else if (wp == PIN_TIMER_RESCAN) {
            KillTimer(h, PIN_TIMER_RESCAN);
            p->rescan_pending = false;
            pin_scan(p);
        }
        return 0;
    case WM_NCDESTROY: {
        KillTimer(h, PIN_TIMER_RESCAN);
        pin_wheel_cancel(p);
        RemovePropW(h, L"NonRudeHWND");
        SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        Pin **pp = &g_pin.list;
        while (*pp && *pp != p)
            pp = &(*pp)->next;
        if (*pp) { /* not listed yet = creation failed; pin_add frees it */
            *pp = p->next;
            g_pin.count--;
            if (p->click_through) {
                p->click_through = false;
                if (g_pin.through_count > 0)
                    g_pin.through_count--;
                if (g_pin.through_count == 0 && g_pin.daemon)
                    PostMessageW(g_pin.daemon, WM_APP_PIN_THROUGH, 0, 0);
            }
            if (p->ocr_token)
                ocr_pin_cancel(p->ocr_token);
            p->hwnd = NULL;
            if (!p->saving)
                pin_free(p);
            PostMessageW(g_pin.daemon, WM_APP_CAPTURE_END, 1, 0); /* a once process may quit with its last pin */
        }
        return 0;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}

bool pin_init(HINSTANCE inst, HWND daemon)
{
    g_pin.inst = inst;
    g_pin.daemon = daemon;
    g_pin.top_all = true; /* until the settings say otherwise */
    g_pin.frame = true;
    g_pin.live_text = true;
    g_pin.qr_enabled = true;
    WNDCLASSW wc = {0};
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = pin_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, IDC_SIZEALL);
    wc.lpszClassName = L"Mica.pin";
    return RegisterClassW(&wc) != 0;
}

int pin_add_id(Img *img, int x, int y, bool at_cursor, RECT *out_rc)
{
    Pin *p = mem_alloc(sizeof *p);
    if (!p) {
        pin_seed_clear();
        img_destroy(img);
        return 0;
    }
    p->img = *img;
    memset(img, 0, sizeof *img);
    p->zoom = 1.f;
    p->alpha = 100;
    int w = p->img.w, h = p->img.h;
    if (at_cursor) {
        POINT c = {0, 0};
        GetCursorPos(&c);
        MONITORINFO mi = {sizeof mi};
        GetMonitorInfoW(MonitorFromPoint(c, MONITOR_DEFAULTTONEAREST), &mi);
        RECT wa = mi.rcWork;
        float fit = fminf(0.9f * (float)(wa.right - wa.left) / (float)w, 0.9f * (float)(wa.bottom - wa.top) / (float)h);
        if (fit < 1.f) {
            p->zoom = fit;
            w = MAXI(8, (int)lroundf((float)w * fit));
            h = MAXI(8, (int)lroundf((float)h * fit));
        }
        x = CLAMPI((int)c.x - w / 2, (int)wa.left, (int)wa.right - w);
        y = CLAMPI((int)c.y - h / 2, (int)wa.top, (int)wa.bottom - h);
    }
    /* WS_CAPTION (non-client area removed in WM_NCCALCSIZE) gives the native DWM shadow. */
    DWORD style = WS_POPUP | (g_pin.frame ? WS_CAPTION : 0);
    HWND hw = CreateWindowExW((g_pin.top_all ? WS_EX_TOPMOST : 0) | WS_EX_TOOLWINDOW, L"Mica.pin", L"Mica", style, x, y, w,
                              h, NULL, NULL, g_pin.inst, p);
    if (!hw) {
        pin_seed_clear();
        pin_free(p);
        return 0;
    }
    ImmAssociateContext(hw, NULL);
    p->id = ++g_pin.next_id;
    p->ocr_token = p->id;
    p->next = g_pin.list;
    g_pin.list = p;
    g_pin.count++;
    pin_apply_frame(p, false);
    BOOL still = TRUE; /* it is there at once: no opening or closing animation */
    DwmSetWindowAttribute(hw, DWMWA_TRANSITIONS_FORCEDISABLED, &still, sizeof still);
    SetPropW(hw, L"NonRudeHWND", (HANDLE)1);
    SetWindowPos(hw, g_pin.top_all ? HWND_TOPMOST : HWND_TOP, x, y, w, h, SWP_FRAMECHANGED | SWP_NOACTIVATE);
    pin_reveal(p, p->next);
    SetForegroundWindow(hw);
    pin_sync_chrome(p, true);
    if (out_rc)
        SetRect(out_rc, x, y, x + w, y + h);
    if (g_pin.seed_text) {
        PinText *seed = g_pin.seed_text;
        int sw = g_pin.seed_w, sh = g_pin.seed_h;
        g_pin.seed_text = NULL;
        g_pin.seed_w = g_pin.seed_h = 0;
        if (g_pin.live_text && !at_cursor && p->img.w == sw && p->img.h == sh)
            p->text = seed;
        else
            pin_text_free(seed);
    }
    pin_scan(p);
    pin_qr_init(p, !at_cursor);
    return p->id;
}

bool pin_add(Img *img, int x, int y, bool at_cursor)
{
    return pin_add_id(img, x, y, at_cursor, NULL) != 0;
}

bool pin_close_id(int id)
{
    for (Pin *p = g_pin.list; p; p = p->next)
        if (p->id == id) {
            DestroyWindow(p->hwnd);
            return true;
        }
    return false;
}

void pin_list(bool json, Str *out)
{
    if (json)
        str_add(out, L"{\"ok\":true,\"pins\":[");
    bool first = true;
    for (Pin *p = g_pin.list; p; p = p->next) {
        RECT r = {0};
        GetWindowRect(p->hwnd, &r);
        bool vis = IsWindowVisible(p->hwnd) != 0;
        int pct = (int)(p->zoom * 100.0f + 0.5f);
        if (json) {
            if (!first)
                str_add(out, L",");
            str_addf(out,
                     L"{\"id\":%d,\"x\":%d,\"y\":%d,\"width\":%d,\"height\":%d,\"visible\":%s,\"zoom\":%d.%02d,\"click_through\":%s}",
                     p->id, (int)r.left, (int)r.top, (int)(r.right - r.left), (int)(r.bottom - r.top),
                     vis ? L"true" : L"false", pct / 100, pct % 100, p->click_through ? L"true" : L"false");
        } else {
            str_addf(out, L"#%d\t%dx%d at (%d,%d)\t%d%%%s%s\n", p->id, (int)(r.right - r.left),
                     (int)(r.bottom - r.top), (int)r.left, (int)r.top, pct, vis ? L"" : L" [hidden]",
                     p->click_through ? L" [click-through]" : L"");
        }
        first = false;
    }
    if (json)
        str_add(out, L"]}\n");
    else if (first)
        str_addf(out, L"%s: 0\n", T(ST_PINS));
}

void pin_also_save(int x, int y) /* pin_add puts the newest first */
{
    const Img *im = &g_pin.list->img;
    also_save(im->px, im->w, im->h, x + im->w / 2, y + im->h / 2);
}

bool pin_any_visible(void)
{
    for (Pin *p = g_pin.list; p; p = p->next)
        if (IsWindowVisible(p->hwnd))
            return true;
    return false;
}

void pin_toggle_all(void)
{
    if (pin_any_visible()) {
        for (Pin *p = g_pin.list; p; p = p->next) {
            p->hovered = false;
            pin_stop_wheel(p);
            ShowWindow(p->hwnd, SW_HIDE);
        }
    } else if (g_pin.list) {
        for (Pin *p = g_pin.list; p; p = p->next)
            pin_sync_chrome(p, false);
        pin_reveal(g_pin.list, NULL);
    }
}

void pin_close_all(void)
{
    pin_seed_clear();
    while (g_pin.list)
        DestroyWindow(g_pin.list->hwnd);
    pin_qr_shutdown();
}

int pin_count(void) { return g_pin.count; }

typedef struct { int32_t w, h, x, y, placed; uint32_t pixels[]; } PinWire; /* placed: top-left at (x, y), else at the cursor */
#define PIN_WIRE_LIMIT (256u * 1024 * 1024)
bool pin_send(const Img *image, const POINT *at)
{
    HWND daemon = ipc_find(); if (!daemon) return false;
    uint64_t size = sizeof(PinWire) + (uint64_t)image->w * image->h * 4;
    if (size > PIN_WIRE_LIMIT) return false;
    PinWire *wire = mem_alloc((size_t)size); if (!wire) return false;
    wire->w = image->w; wire->h = image->h;
    if (at) wire->x = at->x, wire->y = at->y, wire->placed = 1;
    memcpy(wire->pixels, image->px, (size_t)size - sizeof *wire);
    COPYDATASTRUCT data = {IPC_PIN, (DWORD)size, wire}; DWORD_PTR result = 0;
    bool ok = SendMessageTimeoutW(daemon, WM_COPYDATA, 0, (LPARAM)&data, SMTO_ABORTIFHUNG, 5000, &result) && result == IPC_BASE + EXIT_OK;
    mem_free(wire); return ok;
}
bool pin_receive(const COPYDATASTRUCT *data)
{
    if (!data->lpData || data->cbData < sizeof(PinWire) || data->cbData > PIN_WIRE_LIMIT) return false;
    const PinWire *wire = data->lpData;
    if (wire->w <= 0 || wire->h <= 0 || sizeof *wire + (uint64_t)wire->w * wire->h * 4 != data->cbData) return false;
    Img image = {0}; if (!img_create(&image, wire->w, wire->h)) return false;
    memcpy(image.px, wire->pixels, data->cbData - sizeof *wire);
    return pin_add(&image, wire->x, wire->y, !wire->placed);
}
