/* Themed modal palette editor for Common Palette and Highlighter Palette (1..12 swatches each).
 * Single-surface offscreen DIB rendering following pref_alert's dark/light/high-contrast/DPI style. */
#include "settings/settings_internal.h"
#include <commdlg.h>
#include <dwmapi.h>
#include <windowsx.h>

#ifndef PREF_TEST
static COLORREF pref_pal_custom_colors[16];
bool pref_choose_color(HWND owner, uint32_t init, uint32_t *out)
{
    HMODULE dll = LoadLibraryW(L"comdlg32.dll");
    if (!dll)
        return false;
    typedef BOOL(WINAPI *PFN_ChooseColorW)(LPCHOOSECOLORW);
    PFN_ChooseColorW fn = (PFN_ChooseColorW)(void *)GetProcAddress(dll, "ChooseColorW");
    CHOOSECOLORW cc = {0};
    cc.lStructSize = sizeof cc;
    cc.hwndOwner = owner;
    cc.rgbResult = RGB((init >> 16) & 255, (init >> 8) & 255, init & 255);
    cc.lpCustColors = pref_pal_custom_colors;
    cc.Flags = CC_FULLOPEN | CC_RGBINIT;
    bool ok = fn && fn(&cc);
    if (ok && out)
        *out = ((uint32_t)GetRValue(cc.rgbResult) << 16) |
               ((uint32_t)GetGValue(cc.rgbResult) << 8) |
               (uint32_t)GetBValue(cc.rgbResult);
    FreeLibrary(dll);
    return ok;
}
#endif

enum {
    PAL_HIT_NONE = 0,
    PAL_HIT_SWATCH,
    PAL_HIT_ADD,
    PAL_HIT_DEL,
    PAL_HIT_RESET,
    PAL_HIT_CANCEL,
    PAL_HIT_OK,
};

PrefPalState g_pref_pal;

static int *pal_count_ptr(AnnoPrefs *p, int group)
{
    return group == 0 ? &p->palette_count : &p->marker_palette_count;
}

static uint32_t *pal_arr_ptr(AnnoPrefs *p, int group)
{
    return group == 0 ? p->palette : p->marker_palette;
}

bool pref_pal_add_color(AnnoPrefs *p, int group, uint32_t rgb)
{
    int *cnt = pal_count_ptr(p, group);
    uint32_t *arr = pal_arr_ptr(p, group);
    if (*cnt >= ANNO_PALETTE_MAX)
        return false;
    arr[*cnt] = rgb & 0xFFFFFFu;
    (*cnt)++;
    return true;
}

static bool pal_set_color(AnnoPrefs *p, int group, int idx, uint32_t rgb)
{
    int cnt = *pal_count_ptr(p, group);
    uint32_t *arr = pal_arr_ptr(p, group);
    if (idx < 0 || idx >= cnt)
        return false;
    arr[idx] = rgb & 0xFFFFFFu;
    return true;
}

bool pref_pal_move_color(AnnoPrefs *p, int group, int from, int to)
{
    int cnt = *pal_count_ptr(p, group);
    uint32_t *arr = pal_arr_ptr(p, group);
    if (from < 0 || from >= cnt || to < 0 || to >= cnt || from == to)
        return false;
    uint32_t moved = arr[from];
    if (from < to)
        for (int i = from; i < to; i++)
            arr[i] = arr[i + 1];
    else
        for (int i = from; i > to; i--)
            arr[i] = arr[i - 1];
    arr[to] = moved;
    return true;
}

bool pref_pal_remove_color(AnnoPrefs *p, int group, int idx)
{
    int *cnt = pal_count_ptr(p, group);
    uint32_t *arr = pal_arr_ptr(p, group);
    if (*cnt <= ANNO_PALETTE_MIN || idx < 0 || idx >= *cnt)
        return false;
    for (int i = idx; i < *cnt - 1; i++)
        arr[i] = arr[i + 1];
    arr[*cnt - 1] = 0;
    (*cnt)--;
    return true;
}

void pref_pal_reset_draft(AnnoPrefs *p)
{
    config_anno_palette_defaults(p);
}

static void pal_clamp_sel(void)
{
    int cnt = *pal_count_ptr(&g_pref_pal.draft, g_pref_pal.sel_group);
    if (cnt <= 0)
        g_pref_pal.sel_idx = 0;
    else
        g_pref_pal.sel_idx = CLAMPI(g_pref_pal.sel_idx, 0, cnt - 1);
}

static int pal_dip(HWND h, int value)
{
    return pref_dip_for(g_pref_pal.dpi ? g_pref_pal.dpi : GetDpiForWindow(h), value);
}

static int pal_measure_btn(HDC dc, HWND h, const WCHAR *text, HFONT font)
{
    RECT rc = {0};
    HGDIOBJ old = SelectObject(dc, font);
    DrawTextW(dc, text, -1, &rc, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, old);
    return MAXI(pal_dip(h, 80), rc.right + pal_dip(h, 28));
}

static void pal_layout(HWND h)
{
    int pad = pal_dip(h, 20), cpad = pal_dip(h, 16), bgap = pal_dip(h, 8), ibtn = pal_dip(h, 28);
    int w = pal_dip(h, 440), w_reset = pal_dip(h, 88), w_cancel = pal_dip(h, 80), w_ok = pal_dip(h, 80);
    int hint_h = pal_dip(h, 18);
    HDC dc = GetDC(h);
    if (dc) {
        w_reset = pal_measure_btn(dc, h, T(DEFAULTS), g_pref_pal.fonts.body);
        w_cancel = pal_measure_btn(dc, h, T(TR_CANCEL), g_pref_pal.fonts.body);
        w_ok = pal_measure_btn(dc, h, T(OK_BTN), g_pref_pal.fonts.strong);
        int need_w = w_reset + w_cancel + w_ok + bgap + pal_dip(h, 24) + 2 * pad;
        if (need_w > w)
            w = need_w;
        RECT hrc = {0, 0, w - 2 * pad, 0};
        HGDIOBJ old = SelectObject(dc, g_pref_pal.fonts.small);
        DrawTextW(dc, T(P_PAL_HINT), -1, &hrc, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        hint_h = MAXI(pal_dip(h, 16), hrc.bottom);
        SelectObject(dc, old);
        ReleaseDC(h, dc);
    }

    int cw = w - 2 * pad, inner_w = cw - 2 * cpad;
    int sw = pal_dip(h, 30), vgap = pal_dip(h, 12);
    int hgap = CLAMPI((inner_w - 6 * sw) / 5, pal_dip(h, 8), pal_dip(h, 38));
    int grid_x = pad + cpad + MAXI(0, (inner_w - (6 * sw + 5 * hgap)) / 2);
    int y = pad;

    for (int g = 0; g < 2; g++) {
        int top = y;
        int hdr_y = top + pal_dip(h, 10);
        int hdr_h = ibtn;
        g_pref_pal.btn_del[g] = (RECT){pad + cw - cpad - ibtn, hdr_y, pad + cw - cpad, hdr_y + ibtn};
        g_pref_pal.btn_add[g] = (RECT){g_pref_pal.btn_del[g].left - pal_dip(h, 6) - ibtn, hdr_y,
                                       g_pref_pal.btn_del[g].left - pal_dip(h, 6), hdr_y + ibtn};
        g_pref_pal.hdr_lbl[g] = (RECT){pad + cpad, hdr_y, g_pref_pal.btn_add[g].left - pal_dip(h, 8), hdr_y + hdr_h};

        int grid_y = hdr_y + hdr_h + pal_dip(h, 12);
        for (int i = 0; i < ANNO_PALETTE_MAX; i++) {
            int r = i / 6, c = i % 6;
            int sx = grid_x + c * (sw + hgap);
            int sy = grid_y + r * (sw + vgap);
            g_pref_pal.swatch[g][i] = (RECT){sx, sy, sx + sw, sy + sw};
        }
        int bottom = grid_y + 2 * sw + vgap + cpad;
        g_pref_pal.card[g] = (RECT){pad, top, pad + cw, bottom};
        y = bottom + pal_dip(h, 12);
    }

    g_pref_pal.hint_rc = (RECT){pad, y, w - pad, y + hint_h};
    y = g_pref_pal.hint_rc.bottom + pal_dip(h, 16);

    int bh = pal_dip(h, 32);
    g_pref_pal.btn_reset = (RECT){pad, y, pad + w_reset, y + bh};
    g_pref_pal.btn_ok = (RECT){w - pad - w_ok, y, w - pad, y + bh};
    g_pref_pal.btn_cancel = (RECT){g_pref_pal.btn_ok.left - bgap - w_cancel, y, g_pref_pal.btn_ok.left - bgap, y + bh};

    g_pref_pal.width = w;
    g_pref_pal.height = y + bh + pad;
}

static void pal_apply_layout(HWND w, UINT dpi, const RECT *suggested)
{
    if (!dpi)
        dpi = GetDpiForWindow(w);
    if (!dpi)
        dpi = 96;
    if (g_pref_pal.dpi != dpi) {
        g_pref_pal.dpi = dpi;
        pref_popup_fonts(&g_pref_pal.fonts, dpi);
    }
    pal_layout(w);
    RECT frame = {0, 0, g_pref_pal.width, g_pref_pal.height};
    DWORD style = (DWORD)GetWindowLongW(w, GWL_STYLE), ex = (DWORD)GetWindowLongW(w, GWL_EXSTYLE);
    int win_w, win_h;
    if (AdjustWindowRectExForDpi(&frame, style, FALSE, ex, dpi)) {
        win_w = frame.right - frame.left;
        win_h = frame.bottom - frame.top;
    } else {
        RECT wr, cr;
        GetWindowRect(w, &wr);
        GetClientRect(w, &cr);
        win_w = g_pref_pal.width + (wr.right - wr.left) - (cr.right - cr.left);
        win_h = g_pref_pal.height + (wr.bottom - wr.top) - (cr.bottom - cr.top);
    }
    RECT anchor = {0};
    if (suggested)
        anchor = *suggested;
    else if (g_pref_pal.owner && IsWindow(g_pref_pal.owner))
        GetWindowRect(g_pref_pal.owner, &anchor);
    else
        GetWindowRect(w, &anchor);
    int x = (anchor.left + anchor.right - win_w) / 2;
    int y = (anchor.top + anchor.bottom - win_h) / 2;
    MONITORINFO mi = {sizeof mi};
    HMONITOR mon = suggested            ? MonitorFromRect(suggested, MONITOR_DEFAULTTONEAREST)
                 : g_pref_pal.owner     ? MonitorFromWindow(g_pref_pal.owner, MONITOR_DEFAULTTONEAREST)
                                        : MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST);
    if (GetMonitorInfoW(mon, &mi)) {
        x = CLAMPI(x, mi.rcWork.left, MAXI(mi.rcWork.left, mi.rcWork.right - win_w));
        y = CLAMPI(y, mi.rcWork.top, MAXI(mi.rcWork.top, mi.rcWork.bottom - win_h));
    }
    SetWindowPos(w, NULL, x, y, win_w, win_h, SWP_NOZORDER | SWP_NOACTIVATE);
    InvalidateRect(w, NULL, FALSE);
}

static int pal_hit(POINT p, int *out_group, int *out_idx)
{
    *out_group = -1;
    *out_idx = -1;
    for (int g = 0; g < 2; g++) {
        if (PtInRect(&g_pref_pal.btn_add[g], p)) {
            *out_group = g;
            return PAL_HIT_ADD;
        }
        if (PtInRect(&g_pref_pal.btn_del[g], p)) {
            *out_group = g;
            return PAL_HIT_DEL;
        }
        int cnt = *pal_count_ptr(&g_pref_pal.draft, g);
        for (int i = 0; i < cnt; i++) {
            if (PtInRect(&g_pref_pal.swatch[g][i], p)) {
                *out_group = g;
                *out_idx = i;
                return PAL_HIT_SWATCH;
            }
        }
    }
    if (PtInRect(&g_pref_pal.btn_reset, p))
        return PAL_HIT_RESET;
    if (PtInRect(&g_pref_pal.btn_cancel, p))
        return PAL_HIT_CANCEL;
    if (PtInRect(&g_pref_pal.btn_ok, p))
        return PAL_HIT_OK;
    return PAL_HIT_NONE;
}

static int pal_drag_slot(int group, POINT p)
{
    int cnt = *pal_count_ptr(&g_pref_pal.draft, group);
    if (cnt <= 0)
        return -1;
    int best = -1;
    int best_d2 = 0x7FFFFFFF;
    for (int i = 0; i < cnt; i++) {
        RECT r = g_pref_pal.swatch[group][i];
        int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
        int dx = p.x - cx, dy = p.y - cy;
        int d2 = dx * dx + dy * dy;
        if (d2 < best_d2) {
            best_d2 = d2;
            best = i;
        }
    }
    return best;
}

static COLORREF pal_cref(uint32_t rgb)
{
    return RGB((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255);
}

static void pal_draw_icon_btn(HWND h, RECT r, int icon, bool enabled, bool hot, bool pressed, bool danger_hot)
{
    float rad = (float)pal_dip(h, 7);
    COLORREF base = (!g_pref_style.dark && !g_pref_style.high) ? g_pref_style.card : g_pref_style.field;
    COLORREF face = base;
    if (danger_hot && enabled)
        face = g_pref_style.high ? g_pref_style.selected
                                 : pref_tone(base, g_pref_style.danger, g_pref_style.dark ? 70 : 36);
    else if (enabled) {
        if (pressed)
            face = pref_tone(base, g_pref_style.ink, g_pref_style.dark ? 30 : 18);
        else if (hot)
            face = pref_tone(base, g_pref_style.ink, g_pref_style.dark ? 14 : 8);
    }
    COLORREF border = g_pref_style.high       ? (enabled ? g_pref_style.ink : g_pref_style.muted)
                    : (danger_hot && enabled) ? g_pref_style.danger
                    : (hot && enabled)        ? pref_tone(g_pref_style.line, g_pref_style.ink, g_pref_style.dark ? 45 : 30)
                                              : g_pref_style.line;
    pref_px_round((float)r.left, (float)r.top, (float)r.right, (float)r.bottom, rad, border);
    pref_px_round(r.left + 1.f, r.top + 1.f, r.right - 1.f, r.bottom - 1.f, MAXI(0.f, rad - 1.f), face);
    int side = pal_dip(h, 15);
    int ix = (r.left + r.right - side) / 2;
    COLORREF fg = !enabled                         ? g_pref_style.muted
                : (danger_hot && !g_pref_style.high) ? g_pref_style.danger
                : (danger_hot && g_pref_style.high)  ? g_pref_style.on_accent
                                                     : g_pref_style.ink;
    pref_icon((RECT){ix, r.top, ix + side, r.bottom}, icon, fg);
}

static void pal_draw_button(HWND h, HDC dc, RECT b, const WCHAR *text, bool primary, bool hot, bool pressed, bool focused)
{
    float rad = (float)pal_dip(h, 7);
    COLORREF face = primary ? g_pref_style.accent
                            : ((!g_pref_style.dark && !g_pref_style.high) ? g_pref_style.card : g_pref_style.field);
    if (pressed)
        face = pref_tone(face, g_pref_style.ink, primary ? 50 : 28);
    else if (hot)
        face = primary ? (g_pref_style.dark ? pref_tone(face, RGB(255, 255, 255), 24) : pref_tone(face, g_pref_style.ink, 18))
                       : pref_tone(face, g_pref_style.ink, g_pref_style.dark ? 14 : 8);
    if (!primary) {
        pref_px_round((float)b.left, (float)b.top, (float)b.right, (float)b.bottom, rad,
                      g_pref_style.high ? g_pref_style.ink
                                        : hot ? pref_tone(g_pref_style.line, g_pref_style.ink, 35) : g_pref_style.line);
        pref_px_round(b.left + 1.f, b.top + 1.f, b.right - 1.f, b.bottom - 1.f, MAXI(0.f, rad - 1.f), face);
    } else {
        pref_px_round((float)b.left, (float)b.top, (float)b.right, (float)b.bottom, rad, face);
        if (g_pref_style.high)
            pref_px_shape((float)b.left, (float)b.top, (float)b.right, (float)b.bottom, rad, 1.f, g_pref_style.ink);
    }
    if (focused) {
        float g = (float)pal_dip(h, 3);
        pref_px_shape(b.left - g, b.top - g, b.right + g, b.bottom + g, rad + g, MAXI(1.5f, pal_dip(h, 15) / 10.f),
                      g_pref_style.high ? g_pref_style.ink : g_pref_style.accent);
    }
    SelectObject(dc, primary ? g_pref_pal.fonts.strong : g_pref_pal.fonts.body);
    SetTextColor(dc, primary ? g_pref_style.on_accent : g_pref_style.ink);
    DrawTextW(dc, text, -1, &b, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
}

static void pal_draw_swatch(HWND h, RECT r, uint32_t rgb, bool selected, bool hovered, bool dimmed)
{
    COLORREF fill = pal_cref(rgb);
    if (dimmed)
        fill = pref_tone(fill, g_pref_style.card, 165);
    float l = (float)r.left, t = (float)r.top, ri = (float)r.right, b = (float)r.bottom;
    float rad = (ri - l) * 0.5f;
    if (selected || hovered) {
        float g = (float)pal_dip(h, 3);
        COLORREF ring_c = g_pref_style.high ? g_pref_style.ink
                        : selected          ? g_pref_style.accent
                                            : pref_tone(g_pref_style.card, g_pref_style.ink, g_pref_style.dark ? 95 : 70);
        pref_px_shape(l - g, t - g, ri + g, b + g, rad + g, MAXI(1.6f, pal_dip(h, 18) / 10.f), ring_c);
    }
    COLORREF edge = g_pref_style.high ? g_pref_style.ink
                  : g_pref_style.dark ? pref_tone(g_pref_style.card, RGB(255, 255, 255), 55)
                                      : pref_tone(g_pref_style.card, g_pref_style.ink, 52);
    pref_px_round(l, t, ri, b, rad, edge);
    pref_px_round(l + 1.f, t + 1.f, ri - 1.f, b - 1.f, MAXI(0.f, rad - 1.f), fill);
}

static void pal_paint(HWND h, HDC target)
{
    RECT r;
    GetClientRect(h, &r);
    if (r.right <= 0 || r.bottom <= 0)
        return;
    BITMAPINFO bi = {.bmiHeader = {sizeof(BITMAPINFOHEADER), r.right, -r.bottom, 1, 32, BI_RGB}};
    DWORD *bits = NULL;
    HDC dc = CreateCompatibleDC(target);
    HBITMAP bmp = dc ? CreateDIBSection(target, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0) : NULL;
    if (!bmp) {
        if (dc)
            DeleteDC(dc);
        return;
    }
    HGDIOBJ old_bmp = SelectObject(dc, bmp), old_font = SelectObject(dc, g_pref_pal.fonts.body);
    Pix saved = g_pref_style.pix;
    g_pref_style.pix = (Pix){bits, r.right, r.bottom, 0, 0};

    SetDCBrushColor(dc, g_pref_style.paper);
    FillRect(dc, &r, GetStockObject(DC_BRUSH));
    SetBkMode(dc, TRANSPARENT);

    float crad = (float)pal_dip(h, 12);
    const WCHAR *titles[2] = {T(P_PAL_COMMON), T(P_PAL_MARKER)};
    for (int g = 0; g < 2; g++) {
        RECT c = g_pref_pal.card[g];
        pref_px_round((float)c.left, (float)c.top, (float)c.right, (float)c.bottom, crad,
                      g_pref_style.high ? g_pref_style.ink : g_pref_style.line);
        pref_px_round(c.left + 1.f, c.top + 1.f, c.right - 1.f, c.bottom - 1.f, crad - 1.f, g_pref_style.card);

        int cnt = *pal_count_ptr(&g_pref_pal.draft, g);
        const uint32_t *arr = pal_arr_ptr(&g_pref_pal.draft, g);

        WCHAR hdr[96];
        wsprintfW(hdr, L"%s  (%d/%d)", titles[g], cnt, ANNO_PALETTE_MAX);
        SelectObject(dc, g_pref_pal.fonts.heading);
        SetTextColor(dc, g_pref_style.ink);
        RECT hl = g_pref_pal.hdr_lbl[g];
        DrawTextW(dc, hdr, -1, &hl, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

        bool add_en = cnt < ANNO_PALETTE_MAX;
        bool add_hot = !g_pref_pal.dragging && g_pref_pal.hover_kind == PAL_HIT_ADD && g_pref_pal.hover_group == g;
        bool add_dn = add_hot && g_pref_pal.down_kind == PAL_HIT_ADD && g_pref_pal.down_group == g;
        pal_draw_icon_btn(h, g_pref_pal.btn_add[g], IC_PLUS, add_en, add_hot, add_dn, false);

        bool del_en = cnt > ANNO_PALETTE_MIN;
        bool del_drag = g_pref_pal.dragging && g_pref_pal.down_group == g && g_pref_pal.drag_trash;
        bool del_hot = del_drag || (!g_pref_pal.dragging && g_pref_pal.hover_kind == PAL_HIT_DEL && g_pref_pal.hover_group == g);
        bool del_dn = !g_pref_pal.dragging && del_hot && g_pref_pal.down_kind == PAL_HIT_DEL && g_pref_pal.down_group == g;
        pal_draw_icon_btn(h, g_pref_pal.btn_del[g], IC_TRASH, del_en, del_hot, del_dn, del_hot && del_en);

        int div_y = g_pref_pal.btn_del[g].bottom + pal_dip(h, 6);
        pref_px_round((float)(c.left + pal_dip(h, 16)), (float)div_y, (float)(c.right - pal_dip(h, 16)),
                      (float)(div_y + 1), 0.f, g_pref_style.hairline);

        for (int i = 0; i < cnt; i++) {
            bool is_src = g_pref_pal.dragging && g_pref_pal.down_group == g && g_pref_pal.down_idx == i;
            bool is_dst = g_pref_pal.dragging && !g_pref_pal.drag_trash && g_pref_pal.down_group == g &&
                          g_pref_pal.drag_dst == i && g_pref_pal.drag_dst != g_pref_pal.down_idx;
            bool is_sel = (g_pref_pal.sel_group == g && g_pref_pal.sel_idx == i &&
                           (!g_pref_pal.keys || g_pref_pal.focus_area == g)) ||
                          is_dst;
            bool is_hot = !g_pref_pal.dragging && g_pref_pal.hover_kind == PAL_HIT_SWATCH &&
                          g_pref_pal.hover_group == g && g_pref_pal.hover_idx == i;
            pal_draw_swatch(h, g_pref_pal.swatch[g][i], arr[i], is_sel, is_hot, is_src);
        }
    }

    SelectObject(dc, g_pref_pal.fonts.small);
    SetTextColor(dc, g_pref_style.muted);
    RECT hr = g_pref_pal.hint_rc;
    DrawTextW(dc, T(P_PAL_HINT), -1, &hr, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);

    pal_draw_button(h, dc, g_pref_pal.btn_reset, T(DEFAULTS), false,
                    !g_pref_pal.dragging && g_pref_pal.hover_kind == PAL_HIT_RESET,
                    !g_pref_pal.dragging && g_pref_pal.down_kind == PAL_HIT_RESET && g_pref_pal.hover_kind == PAL_HIT_RESET,
                    g_pref_pal.keys && g_pref_pal.focus_area == 2);
    pal_draw_button(h, dc, g_pref_pal.btn_cancel, T(TR_CANCEL), false,
                    !g_pref_pal.dragging && g_pref_pal.hover_kind == PAL_HIT_CANCEL,
                    !g_pref_pal.dragging && g_pref_pal.down_kind == PAL_HIT_CANCEL && g_pref_pal.hover_kind == PAL_HIT_CANCEL,
                    g_pref_pal.keys && g_pref_pal.focus_area == 3);
    pal_draw_button(h, dc, g_pref_pal.btn_ok, T(OK_BTN), true,
                    !g_pref_pal.dragging && g_pref_pal.hover_kind == PAL_HIT_OK,
                    !g_pref_pal.dragging && g_pref_pal.down_kind == PAL_HIT_OK && g_pref_pal.hover_kind == PAL_HIT_OK,
                    g_pref_pal.keys && g_pref_pal.focus_area == 4);

    if (g_pref_pal.dragging && g_pref_pal.down_group >= 0 && g_pref_pal.down_group < 2) {
        int cnt = *pal_count_ptr(&g_pref_pal.draft, g_pref_pal.down_group);
        if (g_pref_pal.down_idx >= 0 && g_pref_pal.down_idx < cnt) {
            int sw = pal_dip(h, 30), half = sw / 2;
            RECT dr = {g_pref_pal.drag_pt.x - half, g_pref_pal.drag_pt.y - half,
                       g_pref_pal.drag_pt.x - half + sw, g_pref_pal.drag_pt.y - half + sw};
            uint32_t col = pal_arr_ptr(&g_pref_pal.draft, g_pref_pal.down_group)[g_pref_pal.down_idx];
            pal_draw_swatch(h, dr, col, true, false, false);
        }
    }

    GdiFlush();
    BitBlt(target, 0, 0, r.right, r.bottom, dc, 0, 0, SRCCOPY);
    g_pref_style.pix = saved;
    SelectObject(dc, old_font);
    SelectObject(dc, old_bmp);
    DeleteObject(bmp);
    DeleteDC(dc);
}

static void pal_cancel_drag(HWND h)
{
    if (!g_pref_pal.dragging)
        return;
    g_pref_pal.dragging = false;
    g_pref_pal.drag_trash = false;
    g_pref_pal.drag_dst = -1;
    g_pref_pal.down_kind = PAL_HIT_NONE;
    if (GetCapture() == h)
        ReleaseCapture();
    InvalidateRect(h, NULL, FALSE);
}

void pref_pal_edit_swatch(HWND h, int group, int idx)
{
    int cnt = *pal_count_ptr(&g_pref_pal.draft, group);
    if (idx < 0 || idx >= cnt)
        return;
    uint32_t cur = pal_arr_ptr(&g_pref_pal.draft, group)[idx], picked = cur;
    if (pref_choose_color(h, cur, &picked)) {
        pal_set_color(&g_pref_pal.draft, group, idx, picked);
        InvalidateRect(h, NULL, FALSE);
    }
}

void pref_pal_add_interactive(HWND h, int group)
{
    int cnt = *pal_count_ptr(&g_pref_pal.draft, group);
    if (cnt >= ANNO_PALETTE_MAX)
        return;
    uint32_t seed = cnt > 0 ? pal_arr_ptr(&g_pref_pal.draft, group)[cnt - 1] : 0x2563EBu;
    uint32_t picked = seed;
    if (pref_choose_color(h, seed, &picked) && pref_pal_add_color(&g_pref_pal.draft, group, picked)) {
        g_pref_pal.sel_group = group;
        g_pref_pal.sel_idx = *pal_count_ptr(&g_pref_pal.draft, group) - 1;
        InvalidateRect(h, NULL, FALSE);
    }
}

static LRESULT CALLBACK pal_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_DPICHANGED:
        pal_cancel_drag(h);
        pal_apply_layout(h, HIWORD(w), (const RECT *)l);
        return 0;
    case WM_DISPLAYCHANGE:
        pal_cancel_drag(h);
        pal_apply_layout(h, 0, NULL);
        return 0;
    case WM_PAINT:
    case WM_PRINTCLIENT: {
        PAINTSTRUCT ps;
        HDC dc = m == WM_PAINT ? BeginPaint(h, &ps) : (HDC)w;
        pal_paint(h, dc);
        if (m == WM_PAINT)
            EndPaint(h, &ps);
        return 0;
    }
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT && (HWND)w == h) {
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(h, &p);
            int g, idx;
            int hit = pal_hit(p, &g, &idx);
            bool hand = g_pref_pal.dragging || hit != PAL_HIT_NONE;
            if (hit == PAL_HIT_ADD && g >= 0 && *pal_count_ptr(&g_pref_pal.draft, g) >= ANNO_PALETTE_MAX)
                hand = false;
            if (hit == PAL_HIT_DEL && g >= 0 && *pal_count_ptr(&g_pref_pal.draft, g) <= ANNO_PALETTE_MIN)
                hand = false;
            SetCursor(LoadCursorW(NULL, hand ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_MOUSEMOVE: {
        POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        if (g_pref_pal.down_kind == PAL_HIT_SWATCH) {
            int dx = p.x - g_pref_pal.press_pt.x, dy = p.y - g_pref_pal.press_pt.y;
            if (dx < 0) dx = -dx;
            if (dy < 0) dy = -dy;
            if (!g_pref_pal.dragging && (dx >= pal_dip(h, 4) || dy >= pal_dip(h, 4))) {
                g_pref_pal.dragging = true;
                g_pref_pal.drag_dst = g_pref_pal.down_idx;
            }
            if (g_pref_pal.dragging) {
                g_pref_pal.drag_pt = p;
                RECT trash = g_pref_pal.btn_del[g_pref_pal.down_group];
                InflateRect(&trash, pal_dip(h, 6), pal_dip(h, 6));
                g_pref_pal.drag_trash = *pal_count_ptr(&g_pref_pal.draft, g_pref_pal.down_group) > ANNO_PALETTE_MIN &&
                                        PtInRect(&trash, p);
                g_pref_pal.drag_dst = g_pref_pal.drag_trash ? -1 : pal_drag_slot(g_pref_pal.down_group, p);
                InvalidateRect(h, NULL, FALSE);
                return 0;
            }
        }
        int g, idx;
        int hit = pal_hit(p, &g, &idx);
        if (hit != g_pref_pal.hover_kind || g != g_pref_pal.hover_group || idx != g_pref_pal.hover_idx) {
            g_pref_pal.hover_kind = hit;
            g_pref_pal.hover_group = g;
            g_pref_pal.hover_idx = idx;
            TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
            TrackMouseEvent(&t);
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        if (!g_pref_pal.dragging && g_pref_pal.hover_kind != PAL_HIT_NONE) {
            g_pref_pal.hover_kind = PAL_HIT_NONE;
            g_pref_pal.hover_group = g_pref_pal.hover_idx = -1;
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_LBUTTONDOWN: {
        POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        int g, idx;
        int hit = pal_hit(p, &g, &idx);
        g_pref_pal.keys = false;
        g_pref_pal.down_kind = hit;
        g_pref_pal.down_group = g;
        g_pref_pal.down_idx = idx;
        g_pref_pal.press_pt = g_pref_pal.drag_pt = p;
        g_pref_pal.dragging = g_pref_pal.drag_trash = false;
        g_pref_pal.drag_dst = -1;
        if (hit == PAL_HIT_SWATCH) {
            g_pref_pal.sel_group = g;
            g_pref_pal.sel_idx = idx;
            g_pref_pal.focus_area = g;
        }
        if (hit != PAL_HIT_NONE)
            SetCapture(h);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    case WM_LBUTTONUP: {
        POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        int kind = g_pref_pal.down_kind, g = g_pref_pal.down_group, idx = g_pref_pal.down_idx;
        bool was_drag = g_pref_pal.dragging, to_trash = g_pref_pal.drag_trash;
        int dst = g_pref_pal.drag_dst;
        g_pref_pal.down_kind = PAL_HIT_NONE;
        g_pref_pal.dragging = g_pref_pal.drag_trash = false;
        g_pref_pal.drag_dst = -1;
        if (GetCapture() == h)
            ReleaseCapture();
        if (was_drag && kind == PAL_HIT_SWATCH) {
            if (to_trash) {
                if (pref_pal_remove_color(&g_pref_pal.draft, g, idx))
                    pal_clamp_sel();
            } else if (dst >= 0 && dst != idx) {
                if (pref_pal_move_color(&g_pref_pal.draft, g, idx, dst)) {
                    g_pref_pal.sel_group = g;
                    g_pref_pal.sel_idx = dst;
                }
            }
            InvalidateRect(h, NULL, FALSE);
            return 0;
        }
        int ug, uidx;
        int up_hit = pal_hit(p, &ug, &uidx);
        if (kind != PAL_HIT_NONE && up_hit == kind && ug == g && uidx == idx) {
            if (kind == PAL_HIT_SWATCH) {
                pref_pal_edit_swatch(h, g, idx);
            } else if (kind == PAL_HIT_ADD) {
                pref_pal_add_interactive(h, g);
            } else if (kind == PAL_HIT_DEL) {
                int cnt = *pal_count_ptr(&g_pref_pal.draft, g);
                int rm = (g_pref_pal.sel_group == g && g_pref_pal.sel_idx >= 0 && g_pref_pal.sel_idx < cnt)
                             ? g_pref_pal.sel_idx
                             : cnt - 1;
                if (pref_pal_remove_color(&g_pref_pal.draft, g, rm))
                    pal_clamp_sel();
            } else if (kind == PAL_HIT_RESET) {
                pref_pal_reset_draft(&g_pref_pal.draft);
                pal_clamp_sel();
            } else if (kind == PAL_HIT_CANCEL) {
                g_pref_pal.result = IDCANCEL;
            } else if (kind == PAL_HIT_OK) {
                g_pref_pal.result = IDOK;
            }
        }
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    case WM_RBUTTONDOWN:
        pal_cancel_drag(h);
        return 0;
    case WM_CAPTURECHANGED:
        g_pref_pal.down_kind = PAL_HIT_NONE;
        g_pref_pal.dragging = g_pref_pal.drag_trash = false;
        g_pref_pal.drag_dst = -1;
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_SYSKEYDOWN: {
        bool alt = (l & (1L << 29)) != 0 || GetKeyState(VK_MENU) < 0;
        if (g_pref_pal.focus_area < 2 && alt && (w == VK_LEFT || w == VK_RIGHT)) {
            int g = g_pref_pal.focus_area;
            int cnt = *pal_count_ptr(&g_pref_pal.draft, g);
            g_pref_pal.sel_group = g;
            pal_clamp_sel();
            int next = CLAMPI(g_pref_pal.sel_idx + (w == VK_LEFT ? -1 : 1), 0, MAXI(0, cnt - 1));
            if (next != g_pref_pal.sel_idx)
                pref_pal_move_color(&g_pref_pal.draft, g, g_pref_pal.sel_idx, next);
            g_pref_pal.sel_idx = next;
            g_pref_pal.keys = true;
            InvalidateRect(h, NULL, FALSE);
            return 0;
        }
        break;
    }
    case WM_KEYDOWN: {
        bool alt = GetKeyState(VK_MENU) < 0;
        if (w == VK_ESCAPE) {
            if (g_pref_pal.dragging)
                pal_cancel_drag(h);
            else
                g_pref_pal.result = IDCANCEL;
            return 0;
        }
        if (w == VK_TAB) {
            int dir = GetKeyState(VK_SHIFT) < 0 ? -1 : 1;
            g_pref_pal.focus_area = (g_pref_pal.focus_area + 5 + dir) % 5;
            if (g_pref_pal.focus_area < 2) {
                g_pref_pal.sel_group = g_pref_pal.focus_area;
                pal_clamp_sel();
            }
            g_pref_pal.keys = true;
            InvalidateRect(h, NULL, FALSE);
            return 0;
        }
        if (g_pref_pal.focus_area < 2) {
            int g = g_pref_pal.focus_area;
            int cnt = *pal_count_ptr(&g_pref_pal.draft, g);
            g_pref_pal.sel_group = g;
            pal_clamp_sel();
            if (w == VK_LEFT || w == VK_RIGHT) {
                int next = CLAMPI(g_pref_pal.sel_idx + (w == VK_LEFT ? -1 : 1), 0, MAXI(0, cnt - 1));
                if (alt && next != g_pref_pal.sel_idx)
                    pref_pal_move_color(&g_pref_pal.draft, g, g_pref_pal.sel_idx, next);
                g_pref_pal.sel_idx = next;
                g_pref_pal.keys = true;
                InvalidateRect(h, NULL, FALSE);
                return 0;
            }
            if (w == VK_UP || w == VK_DOWN) {
                int delta = w == VK_UP ? -6 : 6;
                int next = g_pref_pal.sel_idx + delta;
                if (next >= 0 && next < cnt) {
                    g_pref_pal.sel_idx = next;
                } else {
                    g_pref_pal.focus_area = g_pref_pal.sel_group = g ^ 1;
                    pal_clamp_sel();
                }
                g_pref_pal.keys = true;
                InvalidateRect(h, NULL, FALSE);
                return 0;
            }
            if (w == VK_DELETE) {
                if (pref_pal_remove_color(&g_pref_pal.draft, g, g_pref_pal.sel_idx))
                    pal_clamp_sel();
                g_pref_pal.keys = true;
                InvalidateRect(h, NULL, FALSE);
                return 0;
            }
            if (w == VK_RETURN || w == VK_SPACE) {
                g_pref_pal.keys = true;
                pref_pal_edit_swatch(h, g, g_pref_pal.sel_idx);
                return 0;
            }
        } else {
            if (w == VK_LEFT || w == VK_RIGHT) {
                int dir = w == VK_LEFT ? -1 : 1;
                g_pref_pal.focus_area = 2 + (g_pref_pal.focus_area - 2 + 3 + dir) % 3;
                g_pref_pal.keys = true;
                InvalidateRect(h, NULL, FALSE);
                return 0;
            }
            if (w == VK_RETURN || w == VK_SPACE) {
                if (g_pref_pal.focus_area == 2) {
                    pref_pal_reset_draft(&g_pref_pal.draft);
                    pal_clamp_sel();
                    InvalidateRect(h, NULL, FALSE);
                } else if (g_pref_pal.focus_area == 3) {
                    g_pref_pal.result = IDCANCEL;
                } else if (g_pref_pal.focus_area == 4) {
                    g_pref_pal.result = IDOK;
                }
                return 0;
            }
        }
        return 0;
    }
    case WM_CLOSE:
        g_pref_pal.result = IDCANCEL;
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

bool pref_palette_editor(AnnoPrefs *target)
{
    pref_hide_tip();
    WNDCLASSW wc = {0, pal_proc, 0, 0, g_pref.inst, NULL, LoadCursorW(NULL, IDC_ARROW), NULL, NULL, PREF_PALETTE_CLASS};
    RegisterClassW(&wc);
    memset(&g_pref_pal, 0, sizeof g_pref_pal);
    g_pref_pal.draft = *target;
    g_pref_pal.hover_group = g_pref_pal.hover_idx = g_pref_pal.down_group = g_pref_pal.down_idx = g_pref_pal.drag_dst = -1;
    HWND o = g_pref.dlg;
    g_pref_pal.owner = o;
    DWORD st = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    HWND w = CreateWindowExW(0, PREF_PALETTE_CLASS, T(P_ANNO_EDIT_PALETTE), st, 0, 0, 100, 100, o, NULL, g_pref.inst,
                             NULL);
    if (!w)
        return false;
    pal_apply_layout(w, 0, NULL);
    BOOL dark = g_pref_style.dark;
    DwmSetWindowAttribute(w, 20, &dark, sizeof dark);
    COLORREF caption = g_pref_style.high ? 0xFFFFFFFF : g_pref_style.paper;
    DwmSetWindowAttribute(w, 35, &caption, sizeof caption);
    SendMessageW(w, WM_SETICON, ICON_SMALL, (LPARAM)LoadIconW(g_pref.inst, MAKEINTRESOURCEW(IDI_APP)));
    EnableWindow(o, FALSE);
    ShowWindow(w, IsWindowVisible(o) ? SW_SHOW : SW_SHOWNOACTIVATE);
    MSG msg;
    while (!g_pref_pal.result) {
        BOOL got = GetMessageW(&msg, NULL, 0, 0);
        if (got <= 0) {
            if (!got)
                PostQuitMessage((int)msg.wParam);
            g_pref_pal.result = IDCANCEL;
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    EnableWindow(o, TRUE);
    DestroyWindow(w);
    pref_popup_fonts_free(&g_pref_pal.fonts);
    if (g_pref_pal.result != IDOK)
        return false;
    target->palette_count = g_pref_pal.draft.palette_count;
    memcpy(target->palette, g_pref_pal.draft.palette, sizeof target->palette);
    target->marker_palette_count = g_pref_pal.draft.marker_palette_count;
    memcpy(target->marker_palette, g_pref_pal.draft.marker_palette, sizeof target->marker_palette);
    return true;
}
