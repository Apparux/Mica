/* Unified Mica-styled rounded floating popup replacing classic Win32 ComboLBox lists.
 * Uses direct 32bpp DIB rendering with no CRT or image.S dependency so it links into
 * Mica.exe and all standalone test harnesses alike. */
#include "ui/ui_dropdown.h"
#include <dwmapi.h>
#include <math.h>
#include <windowsx.h>

#define UI_DROPDOWN_CLASS L"Mica.dropdown.list"

typedef struct {
    DWORD *px;
    int w, h;
    int cl, ct, cr, cb; /* clip rectangle in surface pixels */
} DdPix;

typedef struct DdState {
    HWND hwnd, combo, parent, root;
    int ctl_id;
    UiDropdownTheme theme;
    HFONT font;
    int count;
    int cur_sel, hot, down_row;
    int pad, row_h, sep_h, sb_w;
    bool has_sep, has_sb;
    int width, height, view_h, content_h;
    int scroll, max_scroll, wheel_acc;
    int x, y;
    bool sb_hover, sb_drag;
    int sb_drag_y, sb_drag_scroll;
    bool done, torn_down, committed, owned_alloc;
    int commit_idx;
} DdState;

static DdState *g_active;
static DdState *g_preview;
static bool g_class_ready;

static int dd_dip(HWND h, int v)
{
    UINT dpi = h ? GetDpiForWindow(h) : 96;
    return MulDiv(v, dpi ? (int)dpi : 96, 96);
}

static COLORREF dd_tone(COLORREF a, COLORREF b, int alpha)
{
    return RGB((GetRValue(a) * (255 - alpha) + GetRValue(b) * alpha) / 255,
               (GetGValue(a) * (255 - alpha) + GetGValue(b) * alpha) / 255,
               (GetBValue(a) * (255 - alpha) + GetBValue(b) * alpha) / 255);
}

static DWORD dd_dib_color(COLORREF c)
{
    return ((DWORD)GetRValue(c) << 16) | ((DWORD)GetGValue(c) << 8) | (DWORD)GetBValue(c);
}

static COLORREF dd_ref_color(DWORD d)
{
    return RGB((d >> 16) & 255, (d >> 8) & 255, d & 255);
}

static void dd_px_put(DWORD *d, COLORREF c, float coverage)
{
    if (coverage >= 0.999f)
        *d = dd_dib_color(c);
    else if (coverage > 0.002f)
        *d = dd_dib_color(dd_tone(dd_ref_color(*d), c, (int)(coverage * 255.f + 0.5f)));
}

static void dd_px_shape(const DdPix *p, float l, float t, float r, float b, float radius, float ring, COLORREF c)
{
    if (!p->px || r <= l || b <= t)
        return;
    GdiFlush();
    float cx = (l + r) * 0.5f, cy = (t + b) * 0.5f;
    float hw = (r - l) * 0.5f, hh = (b - t) * 0.5f;
    radius = CLAMPI(radius, 0.f, MINI(hw, hh));
    int x0 = MAXI(p->cl, (int)l - 1), y0 = MAXI(p->ct, (int)t - 1);
    int x1 = MINI(p->cr, (int)r + 1), y1 = MINI(p->cb, (int)b + 1);
    for (int y = y0; y < y1; y++) {
        float qy = fabsf(y + 0.5f - cy) - (hh - radius);
        DWORD *row = p->px + (size_t)y * p->w;
        for (int x = x0; x < x1; x++) {
            float qx = fabsf(x + 0.5f - cx) - (hw - radius), d;
            if (qx <= 0.f && qy <= 0.f) {
                d = MAXI(qx, qy) - radius;
            } else {
                float ax = MAXI(qx, 0.f), ay = MAXI(qy, 0.f);
                d = sqrtf(ax * ax + ay * ay) - radius;
            }
            float cov = CLAMPI(0.5f - d, 0.f, 1.f);
            if (ring > 0.f)
                cov -= CLAMPI(0.5f - d - ring, 0.f, 1.f);
            dd_px_put(row + x, c, cov);
        }
    }
}

static void dd_px_line(const DdPix *p, float ax, float ay, float bx, float by, float w, COLORREF c)
{
    if (!p->px)
        return;
    GdiFlush();
    float half = w * 0.5f, dx = bx - ax, dy = by - ay, len2 = dx * dx + dy * dy;
    int x0 = MAXI(p->cl, (int)(MINI(ax, bx) - half) - 1);
    int y0 = MAXI(p->ct, (int)(MINI(ay, by) - half) - 1);
    int x1 = MINI(p->cr, (int)(MAXI(ax, bx) + half) + 2);
    int y1 = MINI(p->cb, (int)(MAXI(ay, by) + half) + 2);
    for (int y = y0; y < y1; y++) {
        DWORD *row = p->px + (size_t)y * p->w;
        for (int x = x0; x < x1; x++) {
            float qx = x + 0.5f - ax, qy = y + 0.5f - ay;
            float k = len2 > 0.f ? CLAMPI((qx * dx + qy * dy) / len2, 0.f, 1.f) : 0.f;
            qx -= k * dx;
            qy -= k * dy;
            dd_px_put(row + x, c, CLAMPI(half + 0.5f - sqrtf(qx * qx + qy * qy), 0.f, 1.f));
        }
    }
}

static void dd_px_check(const DdPix *p, RECT box, float w, COLORREF c)
{
    float l = (float)box.left, t = (float)box.top, s = (float)(box.right - box.left);
    dd_px_line(p, l + s * 0.16f, t + s * 0.52f, l + s * 0.40f, t + s * 0.76f, w, c);
    dd_px_line(p, l + s * 0.40f, t + s * 0.76f, l + s * 0.86f, t + s * 0.24f, w, c);
}

static const WCHAR *dd_item_text(HWND combo, int idx, WCHAR *buf, int cap, WCHAR **heap_out)
{
    *heap_out = NULL;
    buf[0] = 0;
    LRESULT len = SendMessageW(combo, CB_GETLBTEXTLEN, (WPARAM)idx, 0);
    if (len == CB_ERR || len <= 0)
        return buf;
    if (len < cap) {
        if (SendMessageW(combo, CB_GETLBTEXT, (WPARAM)idx, (LPARAM)buf) == CB_ERR)
            buf[0] = 0;
        buf[cap - 1] = 0;
        return buf;
    }
    WCHAR *dyn = mem_alloc(((size_t)len + 2) * sizeof(WCHAR));
    if (!dyn)
        return buf;
    if (SendMessageW(combo, CB_GETLBTEXT, (WPARAM)idx, (LPARAM)dyn) == CB_ERR) {
        mem_free(dyn);
        return buf;
    }
    dyn[len] = 0;
    *heap_out = dyn;
    return dyn;
}

static int dd_item_top(const DdState *st, int i)
{
    return i * st->row_h + (st->has_sep && i > st->theme.sep_after ? st->sep_h : 0);
}

static void dd_ensure_visible(DdState *st, int idx)
{
    if (idx < 0 || idx >= st->count || st->max_scroll <= 0)
        return;
    int top = dd_item_top(st, idx);
    int bot = top + st->row_h;
    if (top < st->scroll)
        st->scroll = top;
    else if (bot > st->scroll + st->view_h)
        st->scroll = bot - st->view_h;
    st->scroll = CLAMPI(st->scroll, 0, st->max_scroll);
}

static void dd_sb_metrics(const DdState *st, int *track_t, int *track_h, int *thumb_t, int *thumb_h)
{
    int margin = dd_dip(st->hwnd ? st->hwnd : st->combo, 2);
    int tt = st->pad + margin;
    int th = MAXI(1, st->height - 2 * (st->pad + margin));
    int min_th = dd_dip(st->hwnd ? st->hwnd : st->combo, 24);
    int bh = st->content_h > 0 ? CLAMPI((int)((int64_t)th * st->view_h / st->content_h), min_th, th) : th;
    int travel = MAXI(0, th - bh);
    int bt = tt + (travel > 0 && st->max_scroll > 0 ? (int)((int64_t)travel * st->scroll / st->max_scroll) : 0);
    if (track_t) *track_t = tt;
    if (track_h) *track_h = th;
    if (thumb_t) *thumb_t = bt;
    if (thumb_h) *thumb_h = bh;
}

static bool dd_in_sb(const DdState *st, POINT cp)
{
    if (!st->has_sb)
        return false;
    int extra = dd_dip(st->hwnd ? st->hwnd : st->combo, 2);
    return cp.x >= st->width - st->pad - st->sb_w - extra && cp.x < st->width - st->pad &&
           cp.y >= st->pad && cp.y < st->height - st->pad;
}

static int dd_hit_row(const DdState *st, POINT cp)
{
    if (cp.x < st->pad || cp.x >= st->width - st->pad - st->sb_w || cp.y < st->pad || cp.y >= st->height - st->pad)
        return -1;
    int cy = cp.y - st->pad + st->scroll;
    if (cy < 0 || cy >= st->content_h)
        return -1;
    if (st->has_sep) {
        int sep_top = (st->theme.sep_after + 1) * st->row_h;
        if (cy >= sep_top && cy < sep_top + st->sep_h)
            return -1;
        if (cy >= sep_top + st->sep_h)
            cy -= st->sep_h;
    }
    int idx = cy / st->row_h;
    return (idx >= 0 && idx < st->count) ? idx : -1;
}

static bool dd_pt_in_popup(const DdState *st, POINT screen_pt)
{
    if (!st->hwnd || !IsWindow(st->hwnd))
        return false;
    RECT rc;
    return GetWindowRect(st->hwnd, &rc) && PtInRect(&rc, screen_pt);
}

static void dd_layout(DdState *st)
{
    HWND ref = st->combo;
    st->pad = dd_dip(ref, 5);
    st->row_h = dd_dip(ref, 30);
    st->sep_h = dd_dip(ref, 9);
    st->has_sep = (st->theme.sep_after >= 0 && st->theme.sep_after < st->count - 1);
    st->content_h = st->count * st->row_h + (st->has_sep ? st->sep_h : 0);

    RECT cb_rc = {0};
    GetWindowRect(ref, &cb_rc);
    MONITORINFO mi = {sizeof mi};
    if (!GetMonitorInfoW(MonitorFromRect(&cb_rc, MONITOR_DEFAULTTONEAREST), &mi)) {
        mi.rcWork = (RECT){0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    }
    int work_w = MAXI(1, mi.rcWork.right - mi.rcWork.left);
    int work_h = MAXI(1, mi.rcWork.bottom - mi.rcWork.top);

    int max_vis_h = 10 * st->row_h + (st->has_sep ? st->sep_h : 0);
    int want_view_h = MINI(st->content_h, max_vis_h);
    int want_h = want_view_h + 2 * st->pad;
    int gap = dd_dip(ref, 4);
    int avail_below = mi.rcWork.bottom - (cb_rc.bottom + gap);
    int avail_above = (cb_rc.top - gap) - mi.rcWork.top;
    int min_h = MINI(want_h, st->row_h + 2 * st->pad);

    int outer_h, py;
    if (avail_below >= want_h || avail_below >= avail_above) {
        outer_h = MINI(want_h, MAXI(min_h, avail_below));
        outer_h = MINI(outer_h, work_h);
        py = cb_rc.bottom + gap;
    } else {
        outer_h = MINI(want_h, MAXI(min_h, avail_above));
        outer_h = MINI(outer_h, work_h);
        py = cb_rc.top - gap - outer_h;
    }
    py = CLAMPI(py, mi.rcWork.top, MAXI(mi.rcWork.top, mi.rcWork.bottom - outer_h));

    st->height = MAXI(1, outer_h);
    st->view_h = MAXI(1, st->height - 2 * st->pad);
    st->max_scroll = MAXI(0, st->content_h - st->view_h);
    st->has_sb = (st->max_scroll > 0);
    st->sb_w = st->has_sb ? dd_dip(ref, 10) : 0;

    int max_text_w = 0;
    HDC dc = GetDC(ref);
    if (dc) {
        HGDIOBJ old = SelectObject(dc, st->font);
        WCHAR buf[256];
        for (int i = 0; i < st->count; i++) {
            WCHAR *dyn = NULL;
            const WCHAR *txt = dd_item_text(ref, i, buf, COUNTOF(buf), &dyn);
            int len = lstrlenW(txt);
            SIZE sz = {0};
            if (len > 0 && GetTextExtentPoint32W(dc, txt, len, &sz))
                max_text_w = MAXI(max_text_w, sz.cx);
            mem_free(dyn);
        }
        SelectObject(dc, old);
        ReleaseDC(ref, dc);
    }

    int trigger_w = MAXI(1, cb_rc.right - cb_rc.left);
    int w = MAXI(trigger_w, MINI(max_text_w + dd_dip(ref, 44) + st->sb_w, dd_dip(ref, 360)));
    int max_w = MAXI(1, work_w - dd_dip(ref, 16));
    w = MINI(w, max_w);

    int margin = dd_dip(ref, 8);
    int min_x = mi.rcWork.left + (work_w - w >= 2 * margin ? margin : 0);
    int max_x = MAXI(min_x, mi.rcWork.right - (work_w - w >= 2 * margin ? margin : 0) - w);
    st->width = MAXI(1, w);
    st->x = CLAMPI(cb_rc.left, min_x, max_x);
    st->y = py;
}

static void dd_paint(const DdState *st, HWND h, HDC target)
{
    RECT r;
    GetClientRect(h, &r);
    int w = r.right, ht = r.bottom;
    if (w <= 0 || ht <= 0)
        return;

    BITMAPINFO bi = {.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -ht, 1, 32, BI_RGB}};
    DWORD *bits = NULL;
    HDC dc = CreateCompatibleDC(target);
    HBITMAP bmp = dc ? CreateDIBSection(target, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0) : NULL;
    if (!bmp) {
        if (dc)
            DeleteDC(dc);
        return;
    }

    HGDIOBJ old_bmp = SelectObject(dc, bmp);
    HGDIOBJ old_font = SelectObject(dc, st->font);
    const UiDropdownTheme *th = &st->theme;

    SetDCBrushColor(dc, th->bg);
    FillRect(dc, &r, GetStockObject(DC_BRUSH));
    SetBkMode(dc, TRANSPARENT);

    int pad = st->pad;
    int content_r = w - pad - st->sb_w;
    DdPix pix = {bits, w, ht, pad, pad, content_r, ht - pad};
    int saved_dc = SaveDC(dc);
    IntersectClipRect(dc, pad, pad, content_r, ht - pad);

    float pill_rad = (float)dd_dip(h, 6);
    int text_l = dd_dip(h, 10), text_r = dd_dip(h, 26);
    int chk_sz = dd_dip(h, 12), chk_pad = dd_dip(h, 10);
    float chk_w = MAXI(1.5f, dd_dip(h, 16) / 10.f);
    int sep_inset = dd_dip(h, 8);
    WCHAR buf[256];

    for (int i = 0; i < st->count; i++) {
        int item_y = dd_item_top(st, i);
        int y = pad + item_y - st->scroll;
        if (y + st->row_h > pad && y < ht - pad) {
            RECT pill = {pad, y, content_r, y + st->row_h};
            bool is_sel = (i == st->cur_sel);
            bool is_hot = (i == st->hot);
            COLORREF fg = th->ink;
            if (is_sel && is_hot) {
                COLORREF bg = th->high ? th->hover_bg : dd_tone(th->sel_bg, th->sel_fg, th->dark ? 28 : 20);
                fg = th->high ? th->hover_fg : th->sel_fg;
                dd_px_shape(&pix, (float)pill.left, (float)pill.top, (float)pill.right, (float)pill.bottom,
                            pill_rad, 0.f, bg);
            } else if (is_sel) {
                fg = th->sel_fg;
                dd_px_shape(&pix, (float)pill.left, (float)pill.top, (float)pill.right, (float)pill.bottom,
                            pill_rad, 0.f, th->sel_bg);
            } else if (is_hot) {
                fg = th->hover_fg;
                dd_px_shape(&pix, (float)pill.left, (float)pill.top, (float)pill.right, (float)pill.bottom,
                            pill_rad, 0.f, th->hover_bg);
            }

            WCHAR *dyn = NULL;
            const WCHAR *txt = dd_item_text(st->combo, i, buf, COUNTOF(buf), &dyn);
            RECT tr = {pill.left + text_l, pill.top, MAXI(pill.left + text_l + 1, pill.right - text_r), pill.bottom};
            SetTextColor(dc, fg);
            DrawTextW(dc, txt, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
            mem_free(dyn);

            if (is_sel) {
                int cx = pill.right - chk_pad - chk_sz;
                int cy = (pill.top + pill.bottom - chk_sz) / 2;
                COLORREF cc = (is_hot && th->high) ? th->hover_fg : th->check_fg;
                dd_px_check(&pix, (RECT){cx, cy, cx + chk_sz, cy + chk_sz}, chk_w, cc);
            }
        }

        if (st->has_sep && i == th->sep_after) {
            int sy = pad + item_y + st->row_h + st->sep_h / 2 - st->scroll;
            if (sy >= pad && sy < ht - pad) {
                RECT sr = {pad + sep_inset, sy, MAXI(pad + sep_inset, content_r - sep_inset), sy + 1};
                SetDCBrushColor(dc, th->sep);
                FillRect(dc, &sr, GetStockObject(DC_BRUSH));
            }
        }
    }

    RestoreDC(dc, saved_dc);
    pix.cl = 0;
    pix.ct = 0;
    pix.cr = w;
    pix.cb = ht;

    if (st->has_sb) {
        int thumb_t, thumb_h;
        dd_sb_metrics(st, NULL, NULL, &thumb_t, &thumb_h);
        int tw = MAXI(2, dd_dip(h, 4));
        int tx = content_r + (st->sb_w - tw) / 2;
        COLORREF tc = (st->sb_drag || st->sb_hover)
                          ? (th->high ? th->sel_bg : dd_tone(th->thumb, th->ink, 95))
                          : th->thumb;
        dd_px_shape(&pix, (float)tx, (float)thumb_t, (float)(tx + tw), (float)(thumb_t + thumb_h),
                    tw * 0.5f, 0.f, tc);
    }

    dd_px_shape(&pix, 0.f, 0.f, (float)w, (float)ht, (float)dd_dip(h, 8), 1.f, th->border);

    GdiFlush();
    BitBlt(target, 0, 0, w, ht, dc, 0, 0, SRCCOPY);
    SelectObject(dc, old_font);
    SelectObject(dc, old_bmp);
    DeleteObject(bmp);
    DeleteDC(dc);
}

static void dd_apply_wheel(DdState *st, int delta)
{
    if (st->max_scroll <= 0)
        return;
    st->wheel_acc += delta;
    int step = (st->wheel_acc * 3 * st->row_h) / WHEEL_DELTA;
    if (!step)
        return;
    st->wheel_acc -= (step * WHEEL_DELTA) / (3 * st->row_h);
    int next = CLAMPI(st->scroll - step, 0, st->max_scroll);
    if (next != st->scroll) {
        st->scroll = next;
        POINT pt;
        if (GetCursorPos(&pt) && dd_pt_in_popup(st, pt)) {
            ScreenToClient(st->hwnd, &pt);
            int hit = dd_hit_row(st, pt);
            if (hit >= 0)
                st->hot = hit;
        }
        InvalidateRect(st->hwnd, NULL, FALSE);
    }
}

static void dd_jump_char(DdState *st, WCHAR ch)
{
    if (st->count <= 0)
        return;
    WCHAR target = ch;
    CharLowerBuffW(&target, 1);
    int start = (st->hot >= 0 && st->hot < st->count) ? (st->hot + 1) % st->count : 0;
    WCHAR buf[256];
    for (int off = 0; off < st->count; off++) {
        int i = (start + off) % st->count;
        WCHAR *dyn = NULL;
        const WCHAR *txt = dd_item_text(st->combo, i, buf, COUNTOF(buf), &dyn);
        WCHAR first = txt[0];
        mem_free(dyn);
        if (!first)
            continue;
        CharLowerBuffW(&first, 1);
        if (first == target) {
            st->hot = i;
            dd_ensure_visible(st, i);
            InvalidateRect(st->hwnd, NULL, FALSE);
            return;
        }
    }
}

static LRESULT CALLBACK dd_wnd_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    DdState *st = (DdState *)GetWindowLongPtrW(h, GWLP_USERDATA);
    switch (m) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
    case WM_PRINTCLIENT: {
        PAINTSTRUCT ps;
        HDC dc = m == WM_PAINT ? BeginPaint(h, &ps) : (HDC)w;
        if (st)
            dd_paint(st, h, dc);
        if (m == WM_PAINT)
            EndPaint(h, &ps);
        return 0;
    }
    case WM_SETCURSOR:
        if (st && LOWORD(l) == HTCLIENT) {
            POINT pt;
            bool hand = false;
            if (!st->sb_drag && GetCursorPos(&pt)) {
                ScreenToClient(h, &pt);
                hand = dd_hit_row(st, pt) >= 0;
            }
            SetCursor(LoadCursorW(NULL, hand ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_MOUSEWHEEL:
        if (st && st->owned_alloc) {
            dd_apply_wheel(st, GET_WHEEL_DELTA_WPARAM(w));
            return 0;
        }
        break;
    case WM_MOUSELEAVE:
        if (st && st->sb_hover) {
            st->sb_hover = false;
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_NCDESTROY:
        if (st) {
            SetWindowLongPtrW(h, GWLP_USERDATA, 0);
            if (g_preview == st) {
                HWND cb = st->combo;
                g_preview = NULL;
                if (cb && IsWindow(cb))
                    RedrawWindow(cb, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN);
            }
            if (st->owned_alloc)
                mem_free(st);
        }
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static HWND dd_create_window(DdState *st)
{
    HINSTANCE inst = GetModuleHandleW(NULL);
    if (!g_class_ready) {
        WNDCLASSW wc = {CS_DROPSHADOW, dd_wnd_proc, 0, 0, inst, NULL, LoadCursorW(NULL, IDC_ARROW), NULL, NULL,
                        UI_DROPDOWN_CLASS};
        RegisterClassW(&wc);
        g_class_ready = true;
    }
    bool topmost = st->theme.topmost || (st->root && (GetWindowLongPtrW(st->root, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0);
    DWORD ex = WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | (topmost ? WS_EX_TOPMOST : 0);
    HWND w = CreateWindowExW(ex, UI_DROPDOWN_CLASS, NULL, WS_POPUP, st->x, st->y, st->width, st->height,
                             st->root, NULL, inst, NULL);
    if (!w)
        return NULL;
    SetWindowLongPtrW(w, GWLP_USERDATA, (LONG_PTR)st);
    BOOL dark = st->theme.dark && !st->theme.high;
    DwmSetWindowAttribute(w, 20, &dark, sizeof dark);
    DWORD round = 2; /* DWMWCP_ROUND */
    DwmSetWindowAttribute(w, 33, &round, sizeof round);
    COLORREF border_none = 0xFFFFFFFEu; /* DWMWA_COLOR_NONE */
    DwmSetWindowAttribute(w, 34, &border_none, sizeof border_none);
    return w;
}

static void dd_teardown(DdState *st)
{
    if (!st || st->torn_down)
        return;
    st->torn_down = true;
    st->done = true;
    if (g_active == st)
        g_active = NULL;
    if (st->hwnd && IsWindow(st->hwnd)) {
        if (GetCapture() == st->hwnd)
            ReleaseCapture();
        DestroyWindow(st->hwnd);
    }
    st->hwnd = NULL;
    if (st->combo && IsWindow(st->combo))
        RedrawWindow(st->combo, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN);
    if (st->parent && IsWindow(st->parent) && st->combo && IsWindow(st->combo))
        SendMessageW(st->parent, WM_COMMAND, MAKEWPARAM(st->ctl_id, CBN_CLOSEUP), (LPARAM)st->combo);
}

static bool dd_init_state(DdState *st, HWND combo, const UiDropdownTheme *theme)
{
    memset(st, 0, sizeof *st);
    st->combo = combo;
    st->parent = GetParent(combo);
    st->root = GetAncestor(combo, GA_ROOT);
    st->ctl_id = GetDlgCtrlID(combo);
    st->theme = *theme;
    st->down_row = -1;
    st->font = theme->font ? theme->font : (HFONT)SendMessageW(combo, WM_GETFONT, 0, 0);
    if (!st->font)
        st->font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    st->count = (int)SendMessageW(combo, CB_GETCOUNT, 0, 0);
    if (st->count <= 0)
        return false;
    int sel = (int)SendMessageW(combo, CB_GETCURSEL, 0, 0);
    st->cur_sel = (sel >= 0 && sel < st->count) ? sel : -1;
    st->hot = st->cur_sel >= 0 ? st->cur_sel : 0;
    dd_layout(st);
    dd_ensure_visible(st, st->hot);
    return true;
}

bool ui_dropdown_is_open(HWND combo)
{
    if (!combo)
        return g_active != NULL || g_preview != NULL;
    return (g_active && g_active->combo == combo) || (g_preview && g_preview->combo == combo);
}

void ui_dropdown_close(void)
{
    if (g_active) {
        dd_teardown(g_active);
        PostThreadMessageW(GetCurrentThreadId(), WM_NULL, 0, 0);
    }
}

HWND ui_dropdown_create_preview(HWND combo, const UiDropdownTheme *theme, int hot_idx)
{
    if (!combo || !theme || !IsWindow(combo))
        return NULL;
    if (g_preview && IsWindow(g_preview->hwnd))
        DestroyWindow(g_preview->hwnd);
    DdState *st = mem_alloc(sizeof *st);
    if (!st)
        return NULL;
    if (!dd_init_state(st, combo, theme)) {
        mem_free(st);
        return NULL;
    }
    st->owned_alloc = true;
    st->hot = (hot_idx >= 0 && hot_idx < st->count) ? hot_idx : -1;
    dd_ensure_visible(st, st->cur_sel >= 0 ? st->cur_sel : MAXI(0, st->hot));
    st->hwnd = dd_create_window(st);
    if (!st->hwnd) {
        mem_free(st);
        return NULL;
    }
    g_preview = st;
    RedrawWindow(combo, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN);
    ShowWindow(st->hwnd, SW_SHOWNOACTIVATE);
    UpdateWindow(st->hwnd);
    return st->hwnd;
}

void ui_dropdown_destroy_preview(HWND popup)
{
    if (popup && IsWindow(popup))
        DestroyWindow(popup);
}

bool ui_dropdown_open(HWND combo, const UiDropdownTheme *theme)
{
    if (!combo || !theme || !IsWindow(combo) || !IsWindowEnabled(combo))
        return false;
    if (g_active) {
        bool same = (g_active->combo == combo);
        ui_dropdown_close();
        if (same)
            return true;
    }
    int count = (int)SendMessageW(combo, CB_GETCOUNT, 0, 0);
    if (count <= 0)
        return false;

    HWND parent = GetParent(combo);
    int ctl_id = GetDlgCtrlID(combo);
    if (parent && IsWindow(parent))
        SendMessageW(parent, WM_COMMAND, MAKEWPARAM(ctl_id, CBN_DROPDOWN), (LPARAM)combo);
    if (!IsWindow(combo) || !IsWindowEnabled(combo))
        return false;

    DdState st;
    if (!dd_init_state(&st, combo, theme))
        return false;
    int old_sel = st.cur_sel;
    st.hwnd = dd_create_window(&st);
    if (!st.hwnd)
        return false;

    g_active = &st;
    RedrawWindow(combo, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN);
    ShowWindow(st.hwnd, SW_SHOWNOACTIVATE);
    UpdateWindow(st.hwnd);

    bool track_fg = (st.root && GetForegroundWindow() == st.root);
    bool was_visible = IsWindowVisible(combo) != 0;

    MSG msg;
    while (!st.done && g_active == &st) {
        if (!IsWindow(combo) || !IsWindow(st.hwnd) || !IsWindowEnabled(combo))
            break;
        if (was_visible && !IsWindowVisible(combo))
            break;
        if (track_fg && GetForegroundWindow() != st.root)
            break;

        BOOL got = GetMessageW(&msg, NULL, 0, 0);
        if (got <= 0) {
            if (!got)
                PostQuitMessage((int)msg.wParam);
            break;
        }
        if (st.done || g_active != &st) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            break;
        }

        switch (msg.message) {
        case WM_ACTIVATEAPP:
            if (!msg.wParam)
                dd_teardown(&st);
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            break;
        case WM_CANCELMODE:
            dd_teardown(&st);
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            break;
        case WM_CAPTURECHANGED:
            if (st.sb_drag) {
                st.sb_drag = false;
                if (IsWindow(st.hwnd))
                    InvalidateRect(st.hwnd, NULL, FALSE);
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            break;
        case WM_MOUSEMOVE: {
            POINT pt = msg.pt;
            if (st.sb_drag) {
                POINT cp = pt;
                ScreenToClient(st.hwnd, &cp);
                int track_h, thumb_h;
                dd_sb_metrics(&st, NULL, &track_h, NULL, &thumb_h);
                int travel = MAXI(1, track_h - thumb_h);
                int next = CLAMPI(st.sb_drag_scroll + (int)((int64_t)(cp.y - st.sb_drag_y) * st.max_scroll / travel),
                                  0, st.max_scroll);
                if (next != st.scroll) {
                    st.scroll = next;
                    InvalidateRect(st.hwnd, NULL, FALSE);
                }
                continue;
            }
            if (dd_pt_in_popup(&st, pt)) {
                POINT cp = pt;
                ScreenToClient(st.hwnd, &cp);
                bool sb_h = dd_in_sb(&st, cp);
                int hit = sb_h ? -1 : dd_hit_row(&st, cp);
                bool dirty = (sb_h != st.sb_hover);
                st.sb_hover = sb_h;
                if (hit >= 0 && hit != st.hot) {
                    st.hot = hit;
                    dirty = true;
                }
                TRACKMOUSEEVENT tme = {sizeof tme, TME_LEAVE, st.hwnd, 0};
                TrackMouseEvent(&tme);
                if (dirty)
                    InvalidateRect(st.hwnd, NULL, FALSE);
                continue;
            }
            if (st.sb_hover) {
                st.sb_hover = false;
                InvalidateRect(st.hwnd, NULL, FALSE);
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            break;
        }
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK: {
            POINT pt = msg.pt;
            if (dd_pt_in_popup(&st, pt)) {
                POINT cp = pt;
                ScreenToClient(st.hwnd, &cp);
                if (dd_in_sb(&st, cp)) {
                    int track_t, track_h, thumb_t, thumb_h;
                    dd_sb_metrics(&st, &track_t, &track_h, &thumb_t, &thumb_h);
                    if (cp.y < thumb_t || cp.y >= thumb_t + thumb_h) {
                        int travel = MAXI(1, track_h - thumb_h);
                        int pos = CLAMPI(cp.y - track_t - thumb_h / 2, 0, travel);
                        st.scroll = (int)((int64_t)pos * st.max_scroll / travel);
                    }
                    st.sb_drag = true;
                    st.sb_drag_y = cp.y;
                    st.sb_drag_scroll = st.scroll;
                    SetCapture(st.hwnd);
                    InvalidateRect(st.hwnd, NULL, FALSE);
                } else {
                    int hit = dd_hit_row(&st, cp);
                    st.down_row = hit;
                    if (hit >= 0) {
                        st.hot = hit;
                        InvalidateRect(st.hwnd, NULL, FALSE);
                    }
                }
                continue;
            }
            RECT cb_rc;
            if (GetWindowRect(combo, &cb_rc) && PtInRect(&cb_rc, pt)) {
                dd_teardown(&st);
                return true;
            }
            dd_teardown(&st);
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            return true;
        }
        case WM_LBUTTONUP: {
            if (st.sb_drag) {
                st.sb_drag = false;
                if (GetCapture() == st.hwnd)
                    ReleaseCapture();
                InvalidateRect(st.hwnd, NULL, FALSE);
                continue;
            }
            if (st.down_row >= 0) {
                int down = st.down_row;
                st.down_row = -1;
                if (dd_pt_in_popup(&st, msg.pt)) {
                    POINT cp = msg.pt;
                    ScreenToClient(st.hwnd, &cp);
                    int hit = dd_hit_row(&st, cp);
                    if (hit == down) {
                        st.committed = true;
                        st.commit_idx = hit;
                        st.done = true;
                    }
                }
                continue;
            }
            if (dd_pt_in_popup(&st, msg.pt))
                continue;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            break;
        }
        case WM_RBUTTONDOWN:
        case WM_MBUTTONDOWN:
        case WM_NCLBUTTONDOWN:
        case WM_NCRBUTTONDOWN:
        case WM_NCMBUTTONDOWN: {
            bool inside = dd_pt_in_popup(&st, msg.pt);
            dd_teardown(&st);
            if (!inside) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            return true;
        }
        case WM_MOUSEWHEEL:
            dd_apply_wheel(&st, GET_WHEEL_DELTA_WPARAM(msg.wParam));
            continue;
        case WM_MOUSEHWHEEL:
            continue;
        case WM_KEYDOWN: {
            WPARAM vk = msg.wParam;
            if (vk == VK_UP || vk == VK_DOWN || vk == VK_HOME || vk == VK_END || vk == VK_PRIOR || vk == VK_NEXT) {
                int next = st.hot < 0 ? 0 : st.hot;
                int page = MAXI(1, st.view_h / st.row_h);
                if (vk == VK_UP) next = MAXI(0, next - 1);
                else if (vk == VK_DOWN) next = MINI(st.count - 1, next + 1);
                else if (vk == VK_HOME) next = 0;
                else if (vk == VK_END) next = st.count - 1;
                else if (vk == VK_PRIOR) next = MAXI(0, next - page);
                else if (vk == VK_NEXT) next = MINI(st.count - 1, next + page);
                if (next != st.hot) {
                    st.hot = next;
                    dd_ensure_visible(&st, next);
                    InvalidateRect(st.hwnd, NULL, FALSE);
                }
                continue;
            }
            if (vk == VK_RETURN || vk == VK_SPACE) {
                if (!(msg.lParam & (1L << 30))) {
                    if (st.hot >= 0 && st.hot < st.count) {
                        st.committed = true;
                        st.commit_idx = st.hot;
                    }
                    st.done = true;
                }
                continue;
            }
            if (vk == VK_ESCAPE || vk == VK_F4 || vk == VK_TAB) {
                if (!(msg.lParam & (1L << 30)))
                    st.done = true;
                continue;
            }
            TranslateMessage(&msg); /* let printable keys produce WM_CHAR for prefix jump */
            continue;
        }
        case WM_SYSKEYDOWN:
            if (msg.wParam == VK_UP || msg.wParam == VK_DOWN) {
                st.done = true;
                continue;
            }
            dd_teardown(&st);
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            return true;
        case WM_CHAR:
            if (msg.wParam > 0x20 && msg.wParam <= 0xFFFF)
                dd_jump_char(&st, (WCHAR)msg.wParam);
            continue;
        case WM_KEYUP:
        case WM_SYSKEYUP: {
            WPARAM vk = msg.wParam;
            if (vk == VK_UP || vk == VK_DOWN || vk == VK_HOME || vk == VK_END || vk == VK_PRIOR || vk == VK_NEXT ||
                vk == VK_RETURN || vk == VK_SPACE || vk == VK_ESCAPE || vk == VK_F4 || vk == VK_TAB)
                continue;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            break;
        }
        default:
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            break;
        }
    }

    dd_teardown(&st);

    if (st.committed && st.commit_idx >= 0 && st.commit_idx < st.count && st.commit_idx != old_sel && IsWindow(combo)) {
        SendMessageW(combo, CB_SETCURSEL, (WPARAM)st.commit_idx, 0);
        RedrawWindow(combo, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN);
        if (parent && IsWindow(parent))
            SendMessageW(parent, WM_COMMAND, MAKEWPARAM(ctl_id, CBN_SELCHANGE), (LPARAM)combo);
    }
    return true;
}
