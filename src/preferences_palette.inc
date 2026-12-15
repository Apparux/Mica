/* Themed modal palette editor for Common Palette and Highlighter Palette (1..12 swatches each).
 * Single-surface offscreen DIB rendering following pref_alert's dark/light/high-contrast/DPI style. */
#define PREF_PALETTE_CLASS L"Mica.preferences.palette"

#ifndef PREF_CHOOSE_COLOR
static COLORREF pref_pal_custom_colors[16];
static bool pref_choose_color(HWND owner, uint32_t init, uint32_t *out)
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

static struct {
    AnnoPrefs draft;
    int result; /* 0 while open, IDOK or IDCANCEL */
    int sel_group, sel_idx;
    int focus_area; /* 0 common, 1 marker, 2 reset, 3 cancel, 4 ok */
    bool keys;
    int hover_kind, hover_group, hover_idx;
    int down_kind, down_group, down_idx;
    bool dragging, drag_trash;
    int drag_dst;
    POINT press_pt, drag_pt;
    RECT card[2], hdr_lbl[2], btn_add[2], btn_del[2];
    RECT swatch[2][ANNO_PALETTE_MAX];
    RECT hint_rc, btn_reset, btn_cancel, btn_ok;
    int width, height;
} pal_dlg;

static int *pal_count_ptr(AnnoPrefs *p, int group)
{
    return group == 0 ? &p->palette_count : &p->marker_palette_count;
}

static uint32_t *pal_arr_ptr(AnnoPrefs *p, int group)
{
    return group == 0 ? p->palette : p->marker_palette;
}

static bool pal_add_color(AnnoPrefs *p, int group, uint32_t rgb)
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

static bool pal_move_color(AnnoPrefs *p, int group, int from, int to)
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

static bool pal_remove_color(AnnoPrefs *p, int group, int idx)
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

static void pal_reset_draft(AnnoPrefs *p)
{
    config_anno_palette_defaults(p);
}

static void pal_clamp_sel(void)
{
    int cnt = *pal_count_ptr(&pal_dlg.draft, pal_dlg.sel_group);
    if (cnt <= 0)
        pal_dlg.sel_idx = 0;
    else
        pal_dlg.sel_idx = CLAMPI(pal_dlg.sel_idx, 0, cnt - 1);
}

static int pal_measure_btn(HDC dc, HWND h, const WCHAR *text, HFONT font)
{
    RECT rc = {0};
    HGDIOBJ old = SelectObject(dc, font);
    DrawTextW(dc, text, -1, &rc, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, old);
    return MAXI(dip(h, 80), rc.right + dip(h, 28));
}

static void pal_layout(HWND h)
{
    int pad = dip(h, 20), cpad = dip(h, 16), bgap = dip(h, 8), ibtn = dip(h, 28);
    int w = dip(h, 440), w_reset = dip(h, 88), w_cancel = dip(h, 80), w_ok = dip(h, 80);
    int hint_h = dip(h, 18);
    HDC dc = GetDC(h);
    if (dc) {
        w_reset = pal_measure_btn(dc, h, T(DEFAULTS), style.body);
        w_cancel = pal_measure_btn(dc, h, T(TR_CANCEL), style.body);
        w_ok = pal_measure_btn(dc, h, T(OK_BTN), style.nav_sel ? style.nav_sel : style.body);
        int need_w = w_reset + w_cancel + w_ok + bgap + dip(h, 24) + 2 * pad;
        if (need_w > w)
            w = need_w;
        RECT hrc = {0, 0, w - 2 * pad, 0};
        HGDIOBJ old = SelectObject(dc, style.small ? style.small : style.body);
        DrawTextW(dc, T(P_PAL_HINT), -1, &hrc, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        hint_h = MAXI(dip(h, 16), hrc.bottom);
        SelectObject(dc, old);
        ReleaseDC(h, dc);
    }

    int cw = w - 2 * pad, inner_w = cw - 2 * cpad;
    int sw = dip(h, 30), vgap = dip(h, 12);
    int hgap = CLAMPI((inner_w - 6 * sw) / 5, dip(h, 8), dip(h, 38));
    int grid_x = pad + cpad + MAXI(0, (inner_w - (6 * sw + 5 * hgap)) / 2);
    int y = pad;

    for (int g = 0; g < 2; g++) {
        int top = y;
        int hdr_y = top + dip(h, 10);
        int hdr_h = ibtn;
        pal_dlg.btn_del[g] = (RECT){pad + cw - cpad - ibtn, hdr_y, pad + cw - cpad, hdr_y + ibtn};
        pal_dlg.btn_add[g] = (RECT){pal_dlg.btn_del[g].left - dip(h, 6) - ibtn, hdr_y,
                                    pal_dlg.btn_del[g].left - dip(h, 6), hdr_y + ibtn};
        pal_dlg.hdr_lbl[g] = (RECT){pad + cpad, hdr_y, pal_dlg.btn_add[g].left - dip(h, 8), hdr_y + hdr_h};

        int grid_y = hdr_y + hdr_h + dip(h, 12);
        for (int i = 0; i < ANNO_PALETTE_MAX; i++) {
            int r = i / 6, c = i % 6;
            int sx = grid_x + c * (sw + hgap);
            int sy = grid_y + r * (sw + vgap);
            pal_dlg.swatch[g][i] = (RECT){sx, sy, sx + sw, sy + sw};
        }
        int bottom = grid_y + 2 * sw + vgap + cpad;
        pal_dlg.card[g] = (RECT){pad, top, pad + cw, bottom};
        y = bottom + dip(h, 12);
    }

    pal_dlg.hint_rc = (RECT){pad, y, w - pad, y + hint_h};
    y = pal_dlg.hint_rc.bottom + dip(h, 16);

    int bh = dip(h, 32);
    pal_dlg.btn_reset = (RECT){pad, y, pad + w_reset, y + bh};
    pal_dlg.btn_ok = (RECT){w - pad - w_ok, y, w - pad, y + bh};
    pal_dlg.btn_cancel = (RECT){pal_dlg.btn_ok.left - bgap - w_cancel, y, pal_dlg.btn_ok.left - bgap, y + bh};

    pal_dlg.width = w;
    pal_dlg.height = y + bh + pad;
}

static int pal_hit(POINT p, int *out_group, int *out_idx)
{
    *out_group = -1;
    *out_idx = -1;
    for (int g = 0; g < 2; g++) {
        if (PtInRect(&pal_dlg.btn_add[g], p)) {
            *out_group = g;
            return PAL_HIT_ADD;
        }
        if (PtInRect(&pal_dlg.btn_del[g], p)) {
            *out_group = g;
            return PAL_HIT_DEL;
        }
        int cnt = *pal_count_ptr(&pal_dlg.draft, g);
        for (int i = 0; i < cnt; i++) {
            if (PtInRect(&pal_dlg.swatch[g][i], p)) {
                *out_group = g;
                *out_idx = i;
                return PAL_HIT_SWATCH;
            }
        }
    }
    if (PtInRect(&pal_dlg.btn_reset, p))
        return PAL_HIT_RESET;
    if (PtInRect(&pal_dlg.btn_cancel, p))
        return PAL_HIT_CANCEL;
    if (PtInRect(&pal_dlg.btn_ok, p))
        return PAL_HIT_OK;
    return PAL_HIT_NONE;
}

static int pal_drag_slot(int group, POINT p)
{
    int cnt = *pal_count_ptr(&pal_dlg.draft, group);
    if (cnt <= 0)
        return -1;
    int best = -1;
    int best_d2 = 0x7FFFFFFF;
    for (int i = 0; i < cnt; i++) {
        RECT r = pal_dlg.swatch[group][i];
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
    float rad = (float)dip(h, 7);
    COLORREF base = (!style.dark && !style.high) ? style.card : style.field;
    COLORREF face = base;
    if (danger_hot && enabled)
        face = style.high ? style.selected : tone(base, style.danger, style.dark ? 70 : 36);
    else if (enabled) {
        if (pressed)
            face = tone(base, style.ink, style.dark ? 30 : 18);
        else if (hot)
            face = tone(base, style.ink, style.dark ? 14 : 8);
    }
    COLORREF border = style.high ? (enabled ? style.ink : style.muted)
                    : (danger_hot && enabled) ? style.danger
                    : (hot && enabled)        ? tone(style.line, style.ink, style.dark ? 45 : 30)
                                              : style.line;
    px_round((float)r.left, (float)r.top, (float)r.right, (float)r.bottom, rad, border);
    px_round(r.left + 1.f, r.top + 1.f, r.right - 1.f, r.bottom - 1.f, MAXI(0.f, rad - 1.f), face);
    int side = dip(h, 15);
    int ix = (r.left + r.right - side) / 2;
    COLORREF fg = !enabled                ? style.muted
                : (danger_hot && !style.high) ? style.danger
                : (danger_hot && style.high)  ? style.on_accent
                                              : style.ink;
    pref_icon((RECT){ix, r.top, ix + side, r.bottom}, icon, fg);
}

static void pal_draw_button(HWND h, HDC dc, RECT b, const WCHAR *text, bool primary, bool hot, bool pressed, bool focused)
{
    float rad = (float)dip(h, 7);
    COLORREF face = primary ? style.accent : ((!style.dark && !style.high) ? style.card : style.field);
    if (pressed)
        face = tone(face, style.ink, primary ? 50 : 28);
    else if (hot)
        face = primary ? (style.dark ? tone(face, RGB(255, 255, 255), 24) : tone(face, style.ink, 18))
                       : tone(face, style.ink, style.dark ? 14 : 8);
    if (!primary) {
        px_round((float)b.left, (float)b.top, (float)b.right, (float)b.bottom, rad,
                 style.high ? style.ink : hot ? tone(style.line, style.ink, 35) : style.line);
        px_round(b.left + 1.f, b.top + 1.f, b.right - 1.f, b.bottom - 1.f, MAXI(0.f, rad - 1.f), face);
    } else {
        px_round((float)b.left, (float)b.top, (float)b.right, (float)b.bottom, rad, face);
        if (style.high)
            px_shape((float)b.left, (float)b.top, (float)b.right, (float)b.bottom, rad, 1.f, style.ink);
    }
    if (focused) {
        float g = (float)dip(h, 3);
        px_shape(b.left - g, b.top - g, b.right + g, b.bottom + g, rad + g, MAXI(1.5f, dip(h, 15) / 10.f),
                 style.high ? style.ink : style.accent);
    }
    SelectObject(dc, primary && style.nav_sel ? style.nav_sel : style.body);
    SetTextColor(dc, primary ? style.on_accent : style.ink);
    DrawTextW(dc, text, -1, &b, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
}

static void pal_draw_swatch(HWND h, RECT r, uint32_t rgb, bool selected, bool hovered, bool dimmed)
{
    COLORREF fill = pal_cref(rgb);
    if (dimmed)
        fill = tone(fill, style.card, 165);
    float l = (float)r.left, t = (float)r.top, ri = (float)r.right, b = (float)r.bottom;
    float rad = (ri - l) * 0.5f;
    if (selected || hovered) {
        float g = (float)dip(h, 3);
        COLORREF ring_c = style.high ? style.ink
                        : selected   ? style.accent
                                     : tone(style.card, style.ink, style.dark ? 95 : 70);
        px_shape(l - g, t - g, ri + g, b + g, rad + g, MAXI(1.6f, dip(h, 18) / 10.f), ring_c);
    }
    COLORREF edge = style.high ? style.ink
                  : style.dark ? tone(style.card, RGB(255, 255, 255), 55)
                               : tone(style.card, style.ink, 52);
    px_round(l, t, ri, b, rad, edge);
    px_round(l + 1.f, t + 1.f, ri - 1.f, b - 1.f, MAXI(0.f, rad - 1.f), fill);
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
    HGDIOBJ old_bmp = SelectObject(dc, bmp), old_font = SelectObject(dc, style.body);
    Pix saved = style.pix;
    style.pix = (Pix){bits, r.right, r.bottom, 0, 0};

    SetDCBrushColor(dc, style.paper);
    FillRect(dc, &r, GetStockObject(DC_BRUSH));
    SetBkMode(dc, TRANSPARENT);

    float crad = (float)dip(h, 12);
    const WCHAR *titles[2] = {T(P_PAL_COMMON), T(P_PAL_MARKER)};
    for (int g = 0; g < 2; g++) {
        RECT c = pal_dlg.card[g];
        px_round((float)c.left, (float)c.top, (float)c.right, (float)c.bottom, crad,
                 style.high ? style.ink : style.line);
        px_round(c.left + 1.f, c.top + 1.f, c.right - 1.f, c.bottom - 1.f, crad - 1.f, style.card);

        int cnt = *pal_count_ptr(&pal_dlg.draft, g);
        const uint32_t *arr = pal_arr_ptr(&pal_dlg.draft, g);

        WCHAR hdr[96];
        wsprintfW(hdr, L"%s  (%d/%d)", titles[g], cnt, ANNO_PALETTE_MAX);
        SelectObject(dc, style.heading ? style.heading : style.body);
        SetTextColor(dc, style.ink);
        RECT hl = pal_dlg.hdr_lbl[g];
        DrawTextW(dc, hdr, -1, &hl, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

        bool add_en = cnt < ANNO_PALETTE_MAX;
        bool add_hot = !pal_dlg.dragging && pal_dlg.hover_kind == PAL_HIT_ADD && pal_dlg.hover_group == g;
        bool add_dn = add_hot && pal_dlg.down_kind == PAL_HIT_ADD && pal_dlg.down_group == g;
        pal_draw_icon_btn(h, pal_dlg.btn_add[g], IC_PLUS, add_en, add_hot, add_dn, false);

        bool del_en = cnt > ANNO_PALETTE_MIN;
        bool del_drag = pal_dlg.dragging && pal_dlg.down_group == g && pal_dlg.drag_trash;
        bool del_hot = del_drag || (!pal_dlg.dragging && pal_dlg.hover_kind == PAL_HIT_DEL && pal_dlg.hover_group == g);
        bool del_dn = !pal_dlg.dragging && del_hot && pal_dlg.down_kind == PAL_HIT_DEL && pal_dlg.down_group == g;
        pal_draw_icon_btn(h, pal_dlg.btn_del[g], IC_TRASH, del_en, del_hot, del_dn, del_hot && del_en);

        int div_y = pal_dlg.btn_del[g].bottom + dip(h, 6);
        px_round((float)(c.left + dip(h, 16)), (float)div_y, (float)(c.right - dip(h, 16)), (float)(div_y + 1), 0.f,
                 style.hairline);

        for (int i = 0; i < cnt; i++) {
            bool is_src = pal_dlg.dragging && pal_dlg.down_group == g && pal_dlg.down_idx == i;
            bool is_dst = pal_dlg.dragging && !pal_dlg.drag_trash && pal_dlg.down_group == g && pal_dlg.drag_dst == i &&
                          pal_dlg.drag_dst != pal_dlg.down_idx;
            bool is_sel = (pal_dlg.sel_group == g && pal_dlg.sel_idx == i &&
                           (!pal_dlg.keys || pal_dlg.focus_area == g)) ||
                          is_dst;
            bool is_hot = !pal_dlg.dragging && pal_dlg.hover_kind == PAL_HIT_SWATCH &&
                          pal_dlg.hover_group == g && pal_dlg.hover_idx == i;
            pal_draw_swatch(h, pal_dlg.swatch[g][i], arr[i], is_sel, is_hot, is_src);
        }
    }

    SelectObject(dc, style.small ? style.small : style.body);
    SetTextColor(dc, style.muted);
    RECT hr = pal_dlg.hint_rc;
    DrawTextW(dc, T(P_PAL_HINT), -1, &hr, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);

    pal_draw_button(h, dc, pal_dlg.btn_reset, T(DEFAULTS), false,
                    !pal_dlg.dragging && pal_dlg.hover_kind == PAL_HIT_RESET,
                    !pal_dlg.dragging && pal_dlg.down_kind == PAL_HIT_RESET && pal_dlg.hover_kind == PAL_HIT_RESET,
                    pal_dlg.keys && pal_dlg.focus_area == 2);
    pal_draw_button(h, dc, pal_dlg.btn_cancel, T(TR_CANCEL), false,
                    !pal_dlg.dragging && pal_dlg.hover_kind == PAL_HIT_CANCEL,
                    !pal_dlg.dragging && pal_dlg.down_kind == PAL_HIT_CANCEL && pal_dlg.hover_kind == PAL_HIT_CANCEL,
                    pal_dlg.keys && pal_dlg.focus_area == 3);
    pal_draw_button(h, dc, pal_dlg.btn_ok, T(OK_BTN), true,
                    !pal_dlg.dragging && pal_dlg.hover_kind == PAL_HIT_OK,
                    !pal_dlg.dragging && pal_dlg.down_kind == PAL_HIT_OK && pal_dlg.hover_kind == PAL_HIT_OK,
                    pal_dlg.keys && pal_dlg.focus_area == 4);

    if (pal_dlg.dragging && pal_dlg.down_group >= 0 && pal_dlg.down_group < 2) {
        int cnt = *pal_count_ptr(&pal_dlg.draft, pal_dlg.down_group);
        if (pal_dlg.down_idx >= 0 && pal_dlg.down_idx < cnt) {
            int sw = dip(h, 30), half = sw / 2;
            RECT dr = {pal_dlg.drag_pt.x - half, pal_dlg.drag_pt.y - half,
                       pal_dlg.drag_pt.x - half + sw, pal_dlg.drag_pt.y - half + sw};
            uint32_t col = pal_arr_ptr(&pal_dlg.draft, pal_dlg.down_group)[pal_dlg.down_idx];
            pal_draw_swatch(h, dr, col, true, false, false);
        }
    }

    GdiFlush();
    BitBlt(target, 0, 0, r.right, r.bottom, dc, 0, 0, SRCCOPY);
    style.pix = saved;
    SelectObject(dc, old_font);
    SelectObject(dc, old_bmp);
    DeleteObject(bmp);
    DeleteDC(dc);
}

static void pal_cancel_drag(HWND h)
{
    if (!pal_dlg.dragging)
        return;
    pal_dlg.dragging = false;
    pal_dlg.drag_trash = false;
    pal_dlg.drag_dst = -1;
    pal_dlg.down_kind = PAL_HIT_NONE;
    if (GetCapture() == h)
        ReleaseCapture();
    InvalidateRect(h, NULL, FALSE);
}

static void pal_edit_swatch(HWND h, int group, int idx)
{
    int cnt = *pal_count_ptr(&pal_dlg.draft, group);
    if (idx < 0 || idx >= cnt)
        return;
    uint32_t cur = pal_arr_ptr(&pal_dlg.draft, group)[idx], picked = cur;
    if (pref_choose_color(h, cur, &picked)) {
        pal_set_color(&pal_dlg.draft, group, idx, picked);
        InvalidateRect(h, NULL, FALSE);
    }
}

static void pal_add_interactive(HWND h, int group)
{
    int cnt = *pal_count_ptr(&pal_dlg.draft, group);
    if (cnt >= ANNO_PALETTE_MAX)
        return;
    uint32_t seed = cnt > 0 ? pal_arr_ptr(&pal_dlg.draft, group)[cnt - 1] : 0x2563EBu;
    uint32_t picked = seed;
    if (pref_choose_color(h, seed, &picked) && pal_add_color(&pal_dlg.draft, group, picked)) {
        pal_dlg.sel_group = group;
        pal_dlg.sel_idx = *pal_count_ptr(&pal_dlg.draft, group) - 1;
        InvalidateRect(h, NULL, FALSE);
    }
}

static LRESULT CALLBACK pal_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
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
            bool hand = pal_dlg.dragging || hit != PAL_HIT_NONE;
            if (hit == PAL_HIT_ADD && g >= 0 && *pal_count_ptr(&pal_dlg.draft, g) >= ANNO_PALETTE_MAX)
                hand = false;
            if (hit == PAL_HIT_DEL && g >= 0 && *pal_count_ptr(&pal_dlg.draft, g) <= ANNO_PALETTE_MIN)
                hand = false;
            SetCursor(LoadCursorW(NULL, hand ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_MOUSEMOVE: {
        POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        if (pal_dlg.down_kind == PAL_HIT_SWATCH) {
            int dx = p.x - pal_dlg.press_pt.x, dy = p.y - pal_dlg.press_pt.y;
            if (dx < 0) dx = -dx;
            if (dy < 0) dy = -dy;
            if (!pal_dlg.dragging && (dx >= dip(h, 4) || dy >= dip(h, 4))) {
                pal_dlg.dragging = true;
                pal_dlg.drag_dst = pal_dlg.down_idx;
            }
            if (pal_dlg.dragging) {
                pal_dlg.drag_pt = p;
                RECT trash = pal_dlg.btn_del[pal_dlg.down_group];
                InflateRect(&trash, dip(h, 6), dip(h, 6));
                pal_dlg.drag_trash = *pal_count_ptr(&pal_dlg.draft, pal_dlg.down_group) > ANNO_PALETTE_MIN &&
                                     PtInRect(&trash, p);
                pal_dlg.drag_dst = pal_dlg.drag_trash ? -1 : pal_drag_slot(pal_dlg.down_group, p);
                InvalidateRect(h, NULL, FALSE);
                return 0;
            }
        }
        int g, idx;
        int hit = pal_hit(p, &g, &idx);
        if (hit != pal_dlg.hover_kind || g != pal_dlg.hover_group || idx != pal_dlg.hover_idx) {
            pal_dlg.hover_kind = hit;
            pal_dlg.hover_group = g;
            pal_dlg.hover_idx = idx;
            TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
            TrackMouseEvent(&t);
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        if (!pal_dlg.dragging && pal_dlg.hover_kind != PAL_HIT_NONE) {
            pal_dlg.hover_kind = PAL_HIT_NONE;
            pal_dlg.hover_group = pal_dlg.hover_idx = -1;
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_LBUTTONDOWN: {
        POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        int g, idx;
        int hit = pal_hit(p, &g, &idx);
        pal_dlg.keys = false;
        pal_dlg.down_kind = hit;
        pal_dlg.down_group = g;
        pal_dlg.down_idx = idx;
        pal_dlg.press_pt = pal_dlg.drag_pt = p;
        pal_dlg.dragging = pal_dlg.drag_trash = false;
        pal_dlg.drag_dst = -1;
        if (hit == PAL_HIT_SWATCH) {
            pal_dlg.sel_group = g;
            pal_dlg.sel_idx = idx;
            pal_dlg.focus_area = g;
        }
        if (hit != PAL_HIT_NONE)
            SetCapture(h);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    case WM_LBUTTONUP: {
        POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        int kind = pal_dlg.down_kind, g = pal_dlg.down_group, idx = pal_dlg.down_idx;
        bool was_drag = pal_dlg.dragging, to_trash = pal_dlg.drag_trash;
        int dst = pal_dlg.drag_dst;
        pal_dlg.down_kind = PAL_HIT_NONE;
        pal_dlg.dragging = pal_dlg.drag_trash = false;
        pal_dlg.drag_dst = -1;
        if (GetCapture() == h)
            ReleaseCapture();
        if (was_drag && kind == PAL_HIT_SWATCH) {
            if (to_trash) {
                if (pal_remove_color(&pal_dlg.draft, g, idx))
                    pal_clamp_sel();
            } else if (dst >= 0 && dst != idx) {
                if (pal_move_color(&pal_dlg.draft, g, idx, dst)) {
                    pal_dlg.sel_group = g;
                    pal_dlg.sel_idx = dst;
                }
            }
            InvalidateRect(h, NULL, FALSE);
            return 0;
        }
        int ug, uidx;
        int up_hit = pal_hit(p, &ug, &uidx);
        if (kind != PAL_HIT_NONE && up_hit == kind && ug == g && uidx == idx) {
            if (kind == PAL_HIT_SWATCH) {
                pal_edit_swatch(h, g, idx);
            } else if (kind == PAL_HIT_ADD) {
                pal_add_interactive(h, g);
            } else if (kind == PAL_HIT_DEL) {
                int cnt = *pal_count_ptr(&pal_dlg.draft, g);
                int rm = (pal_dlg.sel_group == g && pal_dlg.sel_idx >= 0 && pal_dlg.sel_idx < cnt) ? pal_dlg.sel_idx
                                                                                                   : cnt - 1;
                if (pal_remove_color(&pal_dlg.draft, g, rm))
                    pal_clamp_sel();
            } else if (kind == PAL_HIT_RESET) {
                pal_reset_draft(&pal_dlg.draft);
                pal_clamp_sel();
            } else if (kind == PAL_HIT_CANCEL) {
                pal_dlg.result = IDCANCEL;
            } else if (kind == PAL_HIT_OK) {
                pal_dlg.result = IDOK;
            }
        }
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    case WM_RBUTTONDOWN:
        pal_cancel_drag(h);
        return 0;
    case WM_CAPTURECHANGED:
        pal_dlg.down_kind = PAL_HIT_NONE;
        pal_dlg.dragging = pal_dlg.drag_trash = false;
        pal_dlg.drag_dst = -1;
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_SYSKEYDOWN: {
        bool alt = (l & (1L << 29)) != 0 || GetKeyState(VK_MENU) < 0;
        if (pal_dlg.focus_area < 2 && alt && (w == VK_LEFT || w == VK_RIGHT)) {
            int g = pal_dlg.focus_area;
            int cnt = *pal_count_ptr(&pal_dlg.draft, g);
            pal_dlg.sel_group = g;
            pal_clamp_sel();
            int next = CLAMPI(pal_dlg.sel_idx + (w == VK_LEFT ? -1 : 1), 0, MAXI(0, cnt - 1));
            if (next != pal_dlg.sel_idx)
                pal_move_color(&pal_dlg.draft, g, pal_dlg.sel_idx, next);
            pal_dlg.sel_idx = next;
            pal_dlg.keys = true;
            InvalidateRect(h, NULL, FALSE);
            return 0;
        }
        break;
    }
    case WM_KEYDOWN: {
        bool alt = GetKeyState(VK_MENU) < 0;
        if (w == VK_ESCAPE) {
            if (pal_dlg.dragging)
                pal_cancel_drag(h);
            else
                pal_dlg.result = IDCANCEL;
            return 0;
        }
        if (w == VK_TAB) {
            int dir = GetKeyState(VK_SHIFT) < 0 ? -1 : 1;
            pal_dlg.focus_area = (pal_dlg.focus_area + 5 + dir) % 5;
            if (pal_dlg.focus_area < 2) {
                pal_dlg.sel_group = pal_dlg.focus_area;
                pal_clamp_sel();
            }
            pal_dlg.keys = true;
            InvalidateRect(h, NULL, FALSE);
            return 0;
        }
        if (pal_dlg.focus_area < 2) {
            int g = pal_dlg.focus_area;
            int cnt = *pal_count_ptr(&pal_dlg.draft, g);
            pal_dlg.sel_group = g;
            pal_clamp_sel();
            if (w == VK_LEFT || w == VK_RIGHT) {
                int next = CLAMPI(pal_dlg.sel_idx + (w == VK_LEFT ? -1 : 1), 0, MAXI(0, cnt - 1));
                if (alt && next != pal_dlg.sel_idx)
                    pal_move_color(&pal_dlg.draft, g, pal_dlg.sel_idx, next);
                pal_dlg.sel_idx = next;
                pal_dlg.keys = true;
                InvalidateRect(h, NULL, FALSE);
                return 0;
            }
            if (w == VK_UP || w == VK_DOWN) {
                int delta = w == VK_UP ? -6 : 6;
                int next = pal_dlg.sel_idx + delta;
                if (next >= 0 && next < cnt) {
                    pal_dlg.sel_idx = next;
                } else {
                    pal_dlg.focus_area = pal_dlg.sel_group = g ^ 1;
                    pal_clamp_sel();
                }
                pal_dlg.keys = true;
                InvalidateRect(h, NULL, FALSE);
                return 0;
            }
            if (w == VK_DELETE) {
                if (pal_remove_color(&pal_dlg.draft, g, pal_dlg.sel_idx))
                    pal_clamp_sel();
                pal_dlg.keys = true;
                InvalidateRect(h, NULL, FALSE);
                return 0;
            }
            if (w == VK_RETURN || w == VK_SPACE) {
                pal_dlg.keys = true;
                pal_edit_swatch(h, g, pal_dlg.sel_idx);
                return 0;
            }
        } else {
            if (w == VK_LEFT || w == VK_RIGHT) {
                int dir = w == VK_LEFT ? -1 : 1;
                pal_dlg.focus_area = 2 + (pal_dlg.focus_area - 2 + 3 + dir) % 3;
                pal_dlg.keys = true;
                InvalidateRect(h, NULL, FALSE);
                return 0;
            }
            if (w == VK_RETURN || w == VK_SPACE) {
                if (pal_dlg.focus_area == 2) {
                    pal_reset_draft(&pal_dlg.draft);
                    pal_clamp_sel();
                    InvalidateRect(h, NULL, FALSE);
                } else if (pal_dlg.focus_area == 3) {
                    pal_dlg.result = IDCANCEL;
                } else if (pal_dlg.focus_area == 4) {
                    pal_dlg.result = IDOK;
                }
                return 0;
            }
        }
        return 0;
    }
    case WM_CLOSE:
        pal_dlg.result = IDCANCEL;
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static bool pref_palette_editor(AnnoPrefs *target)
{
    hide_tip();
    WNDCLASSW wc = {0, pal_proc, 0, 0, S.inst, NULL, LoadCursorW(NULL, IDC_ARROW), NULL, NULL, PREF_PALETTE_CLASS};
    RegisterClassW(&wc);
    memset(&pal_dlg, 0, sizeof pal_dlg);
    pal_dlg.draft = *target;
    pal_dlg.hover_group = pal_dlg.hover_idx = pal_dlg.down_group = pal_dlg.down_idx = pal_dlg.drag_dst = -1;
    HWND o = S.dlg;
    DWORD st = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    HWND w = CreateWindowExW(0, PREF_PALETTE_CLASS, T(P_ANNO_EDIT_PALETTE), st, 0, 0, 100, 100, o, NULL, S.inst, NULL);
    if (!w)
        return false;
    pal_layout(w);
    RECT wr, cr;
    GetWindowRect(w, &wr);
    GetClientRect(w, &cr);
    int win_w = pal_dlg.width + (wr.right - wr.left) - (cr.right - cr.left);
    int win_h = pal_dlg.height + (wr.bottom - wr.top) - (cr.bottom - cr.top);
    RECT owner;
    GetWindowRect(o, &owner);
    int x = (owner.left + owner.right - win_w) / 2;
    int y = (owner.top + owner.bottom - win_h) / 2;
    MONITORINFO mi = {sizeof mi};
    if (GetMonitorInfoW(MonitorFromWindow(o, MONITOR_DEFAULTTONEAREST), &mi)) {
        x = CLAMPI(x, mi.rcWork.left, MAXI(mi.rcWork.left, mi.rcWork.right - win_w));
        y = CLAMPI(y, mi.rcWork.top, MAXI(mi.rcWork.top, mi.rcWork.bottom - win_h));
    }
    SetWindowPos(w, NULL, x, y, win_w, win_h, SWP_NOZORDER | SWP_NOACTIVATE);
    BOOL dark = style.dark;
    DwmSetWindowAttribute(w, 20, &dark, sizeof dark);
    COLORREF caption = style.high ? 0xFFFFFFFF : style.paper;
    DwmSetWindowAttribute(w, 35, &caption, sizeof caption);
    SendMessageW(w, WM_SETICON, ICON_SMALL, (LPARAM)LoadIconW(S.inst, MAKEINTRESOURCEW(IDI_APP)));
    EnableWindow(o, FALSE);
    ShowWindow(w, IsWindowVisible(o) ? SW_SHOW : SW_SHOWNOACTIVATE);
    MSG msg;
    while (!pal_dlg.result) {
        BOOL got = GetMessageW(&msg, NULL, 0, 0);
        if (got <= 0) {
            if (!got)
                PostQuitMessage((int)msg.wParam);
            pal_dlg.result = IDCANCEL;
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    EnableWindow(o, TRUE);
    DestroyWindow(w);
    if (pal_dlg.result != IDOK)
        return false;
    target->palette_count = pal_dlg.draft.palette_count;
    memcpy(target->palette, pal_dlg.draft.palette, sizeof target->palette);
    target->marker_palette_count = pal_dlg.draft.marker_palette_count;
    memcpy(target->marker_palette, pal_dlg.draft.marker_palette, sizeof target->marker_palette);
    return true;
}
