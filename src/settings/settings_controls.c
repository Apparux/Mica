/* Owner-drawn combo boxes, progress bars, and recessed edit wells for Preferences. */
#include <math.h>
#include <xmmintrin.h>
#include "settings/settings_internal.h"
#include "image/beautify.h"
#include <windowsx.h>

/* Keep the native combo's selection, keyboard navigation, list and accessible
 * role. Its face is a popup button; the chosen row of its list takes the accent. */
void pref_combo_row(HWND h, HDC dc, RECT r, int index, UINT state)
{
    bool selected = !!(state & ODS_SELECTED), enabled = IsWindowEnabled(h);
    COLORREF bg = selected ? (g_pref_style.high ? g_pref_style.selected : g_pref_style.chip_done_bg)
                           : g_pref_style.card;
    COLORREF fg = !enabled ? g_pref_style.muted
                : selected ? (g_pref_style.high ? g_pref_style.on_accent : g_pref_style.chip_done_fg)
                           : g_pref_style.ink;
    SetDCBrushColor(dc, bg);
    FillRect(dc, &r, GetStockObject(DC_BRUSH));
    int len = (int)SendMessageW(h, CB_GETLBTEXTLEN, index, 0);
    WCHAR txt[256];
    if (len < 0 || len >= COUNTOF(txt))
        return;
    SendMessageW(h, CB_GETLBTEXT, index, (LPARAM)txt);
    HGDIOBJ old = SelectObject(dc, g_pref_style.body);
    r.left += pref_dip(h, 10);
    r.right -= pref_dip(h, 6);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, fg);
    DrawTextW(dc, txt, -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(dc, old);
    if (GetDlgCtrlID(h) == PREF_UI_FONT && g_pref.ui_font_rec_end > 0 && index == g_pref.ui_font_rec_end) {
        RECT sep = {r.left - pref_dip(h, 2), r.bottom - 1, r.right + pref_dip(h, 2), r.bottom};
        SetDCBrushColor(dc, g_pref_style.high ? g_pref_style.ink : g_pref_style.line);
        FillRect(dc, &sep, GetStockObject(DC_BRUSH));
    }
}

void pref_dropdown_theme(HWND combo, UiDropdownTheme *out)
{
    memset(out, 0, sizeof *out);
    out->bg = g_pref_style.card;
    out->border = g_pref_style.high ? g_pref_style.ink : g_pref_style.line;
    out->ink = g_pref_style.ink;
    out->muted = g_pref_style.muted;
    out->hover_bg = g_pref_style.high ? g_pref_style.selected
                                      : (g_pref_style.dark ? g_pref_style.field : g_pref_style.selected);
    out->hover_fg = g_pref_style.high ? g_pref_style.on_accent : g_pref_style.ink;
    out->sel_bg = g_pref_style.high ? g_pref_style.selected : g_pref_style.chip_done_bg;
    out->sel_fg = g_pref_style.high ? g_pref_style.on_accent : g_pref_style.chip_done_fg;
    out->check_fg = g_pref_style.high ? g_pref_style.on_accent : g_pref_style.accent;
    out->sep = g_pref_style.high ? g_pref_style.ink : g_pref_style.line;
    out->thumb = g_pref_style.high ? g_pref_style.ink
                                   : pref_tone(g_pref_style.card, g_pref_style.ink, g_pref_style.dark ? 90 : 70);
    out->font = g_pref_style.body;
    out->sep_after = (GetDlgCtrlID(combo) == PREF_UI_FONT && g_pref.ui_font_rec_end > 0) ? g_pref.ui_font_rec_end : -1;
    out->dark = g_pref_style.dark;
    out->high = g_pref_style.high;
    out->topmost = false;
}

static void combo_face(HWND h, HDC dc)
{
    RECT r;
    GetClientRect(h, &r);
    COLORREF bg = pref_ground(h);
    SetDCBrushColor(dc, bg);
    FillRect(dc, &r, GetStockObject(DC_BRUSH));
    bool enabled = IsWindowEnabled(h);
    bool open = ui_dropdown_is_open(h);
    bool hot = enabled && (g_pref_style.hover == h || open);
    COLORREF base = (!g_pref_style.dark && !g_pref_style.high) ? g_pref_style.card
                  : (bg == g_pref_style.card ? g_pref_style.field : g_pref_style.card);
    COLORREF face = (hot && !open && !g_pref_style.high) ? pref_tone(base, g_pref_style.ink, g_pref_style.dark ? 14 : 8)
                                                         : base;
    COLORREF border = open              ? (g_pref_style.high ? g_pref_style.ink : g_pref_style.accent)
                    : g_pref_style.high ? g_pref_style.ink
                    : hot               ? pref_tone(g_pref_style.line, g_pref_style.ink, g_pref_style.dark ? 45 : 30)
                                        : g_pref_style.line;
    COLORREF fg = enabled ? g_pref_style.ink : g_pref_style.muted;
    float rad = (float)pref_dip(h, 8);
    pref_px_round(0.f, 0.f, (float)r.right, (float)r.bottom, rad, border);
    pref_px_round(1.f, 1.f, r.right - 1.f, r.bottom - 1.f, rad - 1.f, face);
    WCHAR txt[256];
    GetWindowTextW(h, txt, COUNTOF(txt));
    HGDIOBJ old = SelectObject(dc, g_pref_style.body);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, fg);
    RECT label = r;
    label.left += pref_dip(h, 10);
    label.right -= pref_dip(h, 26);
    DrawTextW(dc, txt, -1, &label, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
    COLORREF chev = open    ? (g_pref_style.high ? g_pref_style.ink : g_pref_style.accent)
                  : enabled ? g_pref_style.muted
                            : pref_tone(bg, g_pref_style.muted, 130);
    pref_px_chevrons(h, r.right - pref_dip(h, 13), r.bottom / 2, chev, open);
    SelectObject(dc, old);
    if (pref_show_focus(h))
        pref_focus_ring(h, dc, r, pref_dip(h, 8), g_pref_style.high ? g_pref_style.ink : g_pref_style.accent);
}

/* The native combo draws its depressed face directly to a DC when its popup
 * releases capture. A transparent-to-input child owns the displayed pixels,
 * including during those synchronous draws. The combo still owns all input. */
LRESULT CALLBACK pref_combo_cover_proc(HWND cover, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data)
{
    if (m == WM_NCHITTEST)
        return HTTRANSPARENT;
    if (m == WM_ERASEBKGND)
        return 1;
    if (m == WM_PAINT || m == WM_PRINTCLIENT || (m == WM_PRINT && (l & PRF_CLIENT))) {
        PAINTSTRUCT ps;
        HDC dc = m == WM_PAINT ? BeginPaint(cover, &ps) : (HDC)w;
        pref_paint_control(GetParent(cover), dc, combo_face);
        if (m == WM_PAINT)
            EndPaint(cover, &ps);
        return 0;
    }
    return g_pref.subclass_default(cover, m, w, l);
}

void pref_fit_combo_cover(HWND h, HWND cover)
{
    RECT r;
    if (GetClientRect(h, &r))
        SetWindowPos(cover, HWND_TOP, 0, 0, r.right, r.bottom, SWP_NOACTIVATE);
}

static void pref_combo_invalidate(HWND h)
{
    if (!IsWindow(h))
        return;
    HWND cover = GetDlgItem(h, PREF_COMBO_COVER);
    InvalidateRect(cover ? cover : h, NULL, FALSE);
}

LRESULT CALLBACK pref_combo_proc(HWND h, UINT msg, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data)
{
    if (msg == WM_PAINT || msg == WM_PRINTCLIENT || (msg == WM_PRINT && (l & PRF_CLIENT))) {
        PAINTSTRUCT ps;
        HDC dc = msg == WM_PAINT ? BeginPaint(h, &ps) : (HDC)w;
        pref_paint_control(h, dc, combo_face);
        if (msg == WM_PAINT)
            EndPaint(h, &ps);
        return 0;
    }
    if (msg == WM_ERASEBKGND)
        return 1;
    if (msg == WM_SETCURSOR && IsWindowEnabled(h)) {
        SetCursor(LoadCursorW(NULL, IDC_HAND));
        return TRUE;
    }
    if (msg == WM_MOUSEMOVE && g_pref_style.hover != h) {
        HWND old = g_pref_style.hover;
        g_pref_style.hover = h;
        TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
        if (old && IsWindow(old))
            RedrawWindow(old, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN);
        pref_combo_invalidate(h);
    }
    if (msg == WM_MOUSELEAVE && g_pref_style.hover == h) {
        g_pref_style.hover = NULL;
        pref_combo_invalidate(h);
    }
    if (msg == WM_NCDESTROY) {
        if (g_pref_style.hover == h)
            g_pref_style.hover = NULL;
        if (ui_dropdown_is_open(h))
            ui_dropdown_close();
    }
    pref_track_key_focus(msg, w);
    if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK) {
        if (g_pref_style.key_focus) {
            HWND prev = GetFocus();
            g_pref_style.key_focus = false;
            if (prev)
                InvalidateRect(prev, NULL, FALSE);
        }
        SetFocus(h);
        if (IsWindowEnabled(h)) {
            UiDropdownTheme theme;
            pref_dropdown_theme(h, &theme);
            ui_dropdown_open(h, &theme);
        }
        return 0;
    }
    if (msg == CB_SHOWDROPDOWN) {
        if (w) {
            if (IsWindowEnabled(h)) {
                UiDropdownTheme theme;
                pref_dropdown_theme(h, &theme);
                ui_dropdown_open(h, &theme);
            }
        } else if (ui_dropdown_is_open(h)) {
            ui_dropdown_close();
        }
        return TRUE;
    }
    if (msg == CB_GETDROPPEDSTATE)
        return ui_dropdown_is_open(h) ? TRUE : FALSE;
    if (msg == WM_KEYDOWN && (w == VK_F4 || w == VK_SPACE) && !(l & (1L << 30)) && IsWindowEnabled(h)) {
        UiDropdownTheme theme;
        pref_dropdown_theme(h, &theme);
        ui_dropdown_open(h, &theme);
        return 0;
    }
    if (msg == WM_SYSKEYDOWN && (w == VK_DOWN || w == VK_UP) &&
        ((l & (1L << 29)) != 0 || GetKeyState(VK_MENU) < 0) && IsWindowEnabled(h)) {
        UiDropdownTheme theme;
        pref_dropdown_theme(h, &theme);
        ui_dropdown_open(h, &theme);
        return 0;
    }
    LRESULT result = g_pref.subclass_default(h, msg, w, l);
    HWND cover = IsWindow(h) ? GetDlgItem(h, PREF_COMBO_COVER) : NULL;
    if (msg == WM_SIZE && cover)
        pref_fit_combo_cover(h, cover);
    if (msg == CB_SETCURSEL || msg == WM_SETFOCUS || msg == WM_KILLFOCUS || msg == WM_ENABLE ||
        msg == CB_SHOWDROPDOWN || msg == WM_KEYUP || msg == WM_MOUSELEAVE || msg == WM_CAPTURECHANGED ||
        msg == WM_LBUTTONUP || msg == WM_UPDATEUISTATE || msg == WM_SETFONT) {
        if (cover)
            InvalidateRect(cover, NULL, FALSE);
        else if (IsWindow(h))
            InvalidateRect(h, NULL, FALSE);
    }
    return result;
}

static void draw_pref_progress(HWND h, HDC dc)
{
    RECT r;
    GetClientRect(h, &r);
    COLORREF bg = pref_ground(h);
    SetDCBrushColor(dc, bg);
    FillRect(dc, &r, GetStockObject(DC_BRUSH));
    float rad = r.bottom * 0.5f;
    COLORREF track = g_pref_style.high ? g_pref_style.paper
                                       : pref_tone(bg, g_pref_style.ink, g_pref_style.dark ? 28 : 16);
    if (g_pref_style.high) {
        pref_px_round(0.f, 0.f, (float)r.right, (float)r.bottom, rad, g_pref_style.ink);
        pref_px_round(1.f, 1.f, (float)r.right - 1.f, (float)r.bottom - 1.f, MAXI(0.f, rad - 1.f), track);
    } else {
        pref_px_round(0.f, 0.f, (float)r.right, (float)r.bottom, rad, track);
    }
    PBRANGE range = {0, 100};
    SendMessageW(h, PBM_GETRANGE, FALSE, (LPARAM)&range);
    int pos = (int)SendMessageW(h, PBM_GETPOS, 0, 0);
    int span = range.iHigh - range.iLow;
    if (span > 0 && pos > range.iLow) {
        float ratio = CLAMPI((float)(pos - range.iLow) / (float)span, 0.f, 1.f);
        int fill_w = CLAMPI(MAXI(r.bottom, (int)lroundf((float)r.right * ratio)), 0, r.right);
        if (fill_w > 0)
            pref_px_round(0.f, 0.f, (float)fill_w, (float)r.bottom, rad, g_pref_style.accent);
    }
}

LRESULT CALLBACK pref_progress_proc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data)
{
    if (m == WM_ERASEBKGND)
        return 1;
    if (m == WM_PAINT || m == WM_PRINTCLIENT || (m == WM_PRINT && (l & PRF_CLIENT))) {
        PAINTSTRUCT ps;
        HDC dc = m == WM_PAINT ? BeginPaint(h, &ps) : (HDC)w;
        pref_paint_control(h, dc, draw_pref_progress);
        if (m == WM_PAINT)
            EndPaint(h, &ps);
        return 0;
    }
    LRESULT result = g_pref.subclass_default(h, m, w, l);
    if (m == PBM_SETPOS || m == PBM_SETRANGE || m == PBM_SETRANGE32 || m == PBM_DELTAPOS || m == PBM_STEPIT)
        InvalidateRect(h, NULL, FALSE);
    return result;
}

void pref_invalidate_well(HWND eh)
{
    HWND page = eh ? GetParent(eh) : NULL;
    if (!page)
        return;
    int id = GetDlgCtrlID(eh);
    for (int i = 0; i < PG_COUNT; i++)
        if (g_pref.page[i] == page) {
            for (int k = 0; k < g_pref_deck[i].wells; k++)
                if (g_pref_deck[i].well[k].id == id) {
                    InvalidateRect(page, &g_pref_deck[i].well[k].r, TRUE);
                    return;
                }
            return;
        }
}

bool pref_well_click_focus(HWND page, POINT pt)
{
    for (int i = 0; i < PG_COUNT; i++)
        if (g_pref.page[i] == page) {
            for (int k = 0; k < g_pref_deck[i].wells; k++) {
                const DeckWell *dw = &g_pref_deck[i].well[k];
                if (!dw->readonly && PtInRect(&dw->r, pt)) {
                    HWND eh = GetDlgItem(page, dw->id);
                    if (eh && IsWindowVisible(eh) && IsWindowEnabled(eh)) {
                        SetFocus(eh);
                        return true;
                    }
                }
            }
            return false;
        }
    return false;
}

static bool location_edit_dirty(HWND h)
{
    WCHAR cur[MAX_PATH], exp[MAX_PATH];
    GetWindowTextW(h, cur, COUNTOF(cur));
    pref_normalize_location_input(cur);
    pref_location_expected_text(GetDlgCtrlID(h) == IDC_REC_DIR, exp, COUNTOF(exp));
    return lstrcmpW(cur, exp) != 0;
}

LRESULT CALLBACK pref_edit_proc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data)
{
    if (data && m == WM_ERASEBKGND && GetFocus() != h)
        return 1;
    if (data && (m == WM_PAINT || m == WM_PRINTCLIENT) && GetFocus() != h) {
        PAINTSTRUCT ps;
        HDC dc = m == WM_PAINT ? BeginPaint(h, &ps) : (HDC)w;
        RECT rc;
        GetClientRect(h, &rc);
        SetDCBrushColor(dc, g_pref_style.high ? GetSysColor(COLOR_WINDOW) : g_pref_style.well);
        FillRect(dc, &rc, GetStockObject(DC_BRUSH));
        WCHAR buf[MAX_PATH];
        if (GetWindowTextW(h, buf, COUNTOF(buf)) > 0) {
            HGDIOBJ old = SelectObject(dc, g_pref_style.body);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, IsWindowEnabled(h) ? g_pref_style.ink : g_pref_style.muted);
            DrawTextW(dc, buf, -1, &rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_PATH_ELLIPSIS);
            SelectObject(dc, old);
        }
        if (m == WM_PAINT)
            EndPaint(h, &ps);
        return 0;
    }
    if (m == WM_MOUSEMOVE) {
        if (g_pref_style.well_hover != h) {
            HWND old = g_pref_style.well_hover;
            g_pref_style.well_hover = h;
            TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE | (data ? TME_HOVER : 0), h, HOVER_DEFAULT};
            TrackMouseEvent(&t);
            if (old)
                pref_invalidate_well(old);
            pref_invalidate_well(h);
        } else if (data && g_pref_tip_anchor != h) {
            TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE | TME_HOVER, h, HOVER_DEFAULT};
            TrackMouseEvent(&t);
        }
    }
    if (data && m == WM_MOUSEHOVER) {
        WCHAR buf[MAX_PATH];
        RECT rc;
        if (GetWindowTextW(h, buf, COUNTOF(buf)) > 0 && GetClientRect(h, &rc)) {
            HDC dc = GetDC(h);
            SIZE sz = {0};
            if (dc) {
                HGDIOBJ old = SelectObject(dc, g_pref_style.body);
                GetTextExtentPoint32W(dc, buf, lstrlenW(buf), &sz);
                SelectObject(dc, old);
                ReleaseDC(h, dc);
            }
            if (sz.cx > rc.right - rc.left)
                pref_show_tip(h, buf, false);
        }
    }
    if (m == WM_MOUSELEAVE) {
        if (g_pref_style.well_hover == h) {
            g_pref_style.well_hover = NULL;
            pref_invalidate_well(h);
        }
        if (g_pref_tip_anchor == h)
            pref_hide_tip();
    }
    if (m == WM_LBUTTONDOWN && g_pref_tip_anchor == h)
        pref_hide_tip();
    if (data && m == WM_GETDLGCODE) {
        if (w == VK_RETURN || (w == VK_ESCAPE && (g_pref_style.well_error == h || location_edit_dirty(h))))
            return g_pref.subclass_default(h, m, w, l) | DLGC_WANTMESSAGE;
    }
    if (data && m == WM_KEYDOWN) {
        if (w == VK_RETURN) {
            pref_commit_location_dir(GetParent(h), h, false, true);
            return 0;
        }
        if (w == VK_ESCAPE && (g_pref_style.well_error == h || location_edit_dirty(h))) {
            WCHAR exp[MAX_PATH];
            pref_location_expected_text(GetDlgCtrlID(h) == IDC_REC_DIR, exp, COUNTOF(exp));
            g_pref_style.well_error = NULL;
            SetWindowTextW(h, exp);
            if (g_pref_tip_anchor == h)
                pref_hide_tip();
            pref_invalidate_well(h);
            return 0;
        }
    }
    if ((m == WM_CHAR || m == WM_PASTE) && g_pref_style.well_error == h) {
        g_pref_style.well_error = NULL;
        pref_invalidate_well(h);
    }
    if (m == WM_NCDESTROY) {
        if (g_pref_style.well_hover == h)
            g_pref_style.well_hover = NULL;
        if (g_pref_style.well_error == h)
            g_pref_style.well_error = NULL;
        if (g_pref_tip_anchor == h)
            pref_hide_tip();
    }
    LRESULT res = g_pref.subclass_default(h, m, w, l);
    if (m == WM_SETFOCUS) {
        if (data)
            InvalidateRect(h, NULL, TRUE);
        pref_invalidate_well(h);
    } else if (m == WM_KILLFOCUS) {
        if (data && IsWindow(h)) {
            HWND next = (HWND)w;
            int nid = next && GetParent(next) == GetParent(h) ? GetDlgCtrlID(next) : 0;
            bool skip_tip = !IsWindowVisible(h) || nid == IDC_SAVE_PICK || nid == IDC_REC_PICK ||
                            nid == PREF_FOLLOW || nid == IDC_DEFAULTS;
            if (location_edit_dirty(h)) {
                if (skip_tip) {
                    WCHAR exp[MAX_PATH];
                    pref_location_expected_text(GetDlgCtrlID(h) == IDC_REC_DIR, exp, COUNTOF(exp));
                    g_pref_style.well_error = NULL;
                    SetWindowTextW(h, exp);
                } else {
                    pref_commit_location_dir(GetParent(h), h, true, next != NULL);
                }
            } else if (g_pref_style.well_error == h) {
                g_pref_style.well_error = NULL;
            }
            InvalidateRect(h, NULL, FALSE);
        }
        pref_invalidate_well(h);
    } else if (data && m == WM_SETTEXT && IsWindow(h)) {
        if (g_pref_style.well_error == h) {
            g_pref_style.well_error = NULL;
            pref_invalidate_well(h);
        }
        if (GetFocus() != h)
            InvalidateRect(h, NULL, FALSE);
    }
    return res;
}

static uint32_t blend_preview_corner(uint32_t fg, uint32_t bg, float cov)
{
    uint32_t a = (uint32_t)(cov * 255.f + 0.5f);
    uint32_t inv = 255u - a;
    uint32_t r = (((fg >> 16) & 255u) * a + ((bg >> 16) & 255u) * inv + 127u) / 255u;
    uint32_t g = (((fg >> 8) & 255u) * a + ((bg >> 8) & 255u) * inv + 127u) / 255u;
    uint32_t b = ((fg & 255u) * a + (bg & 255u) * inv + 127u) / 255u;
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

static void draw_beautify_preview(HWND h, HDC dc)
{
    RECT rc;
    GetClientRect(h, &rc);
    int w = rc.right - rc.left, ht = rc.bottom - rc.top;
    SetDCBrushColor(dc, g_pref_style.card);
    FillRect(dc, &rc, GetStockObject(DC_BRUSH));
    if (w < 16 || ht < 16 || !g_pref_style.pix.px || w > g_pref_style.pix.w || ht > g_pref_style.pix.h)
        return;
    GdiFlush();
    beautify_render_preview((uint32_t *)g_pref_style.pix.px, g_pref_style.pix.w, w, ht,
                            &g_pref.cfg.beautify, g_pref_style.dark);
    float rad = (float)pref_dip(h, 10);
    int ir = (int)(rad + 2.f);
    uint32_t card = pref_dib_color(g_pref_style.card) | 0xFF000000u;
    for (int y = 0; y < ht; y++) {
        if (y >= ir && y < ht - ir)
            continue;
        float dy = y < ir ? rad - ((float)y + 0.5f) : ((float)y + 0.5f) - ((float)ht - rad);
        if (dy <= 0.f)
            continue;
        uint32_t *row = (uint32_t *)g_pref_style.pix.px + (size_t)y * g_pref_style.pix.w;
        for (int x = 0; x < w; x++) {
            if (x >= ir && x < w - ir)
                continue;
            float dx = x < ir ? rad - ((float)x + 0.5f) : ((float)x + 0.5f) - ((float)w - rad);
            if (dx <= 0.f)
                continue;
            float dist = _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(dx * dx + dy * dy))) - rad;
            float cov = 0.5f - dist;
            if (cov <= 0.f)
                row[x] = card;
            else if (cov < 1.f)
                row[x] = blend_preview_corner(row[x], card, cov);
        }
    }
    pref_px_shape(0.f, 0.f, (float)w, (float)ht, rad, 1.f,
                  g_pref_style.high ? g_pref_style.ink : g_pref_style.line);

    int fr = CLAMPI(g_pref.cfg.beautify.frame, 0, BEAUTIFY_FRAME_COUNT - 1);
    int bg = CLAMPI(g_pref.cfg.beautify.preset, 0, BEAUTIFY_BG_COUNT - 1);
    WCHAR badge[128];
    wsprintfW(badge, L"%s · %s", g_tr[S_C_BEAUTIFY_FRAME_NONE + fr], g_tr[S_C_BEAUTIFY_BG_TRANSPARENT + bg]);
    HFONT bf = g_pref_style.small_sel ? g_pref_style.small_sel : g_pref_style.body;
    HGDIOBJ old = SelectObject(dc, bf);
    SIZE tsz = {0};
    GetTextExtentPoint32W(dc, badge, lstrlenW(badge), &tsz);
    int bpad_x = pref_dip(h, 8), bpad_y = pref_dip(h, 3);
    int bw = tsz.cx + bpad_x * 2, bh = tsz.cy + bpad_y * 2;
    int margin = pref_dip(h, 8);
    if (bw < w - margin * 2 && bh < ht - margin * 2) {
        int bx = w - margin - bw, by = ht - margin - bh;
        float brad = (float)bh * 0.5f;
        COLORREF b_bg = g_pref_style.high ? g_pref_style.paper : (g_pref_style.dark ? RGB(20, 24, 32) : RGB(255, 255, 255));
        COLORREF b_bd = g_pref_style.high ? g_pref_style.ink : (g_pref_style.dark ? RGB(64, 72, 86) : RGB(220, 226, 234));
        COLORREF b_fg = g_pref_style.high ? g_pref_style.ink : (g_pref_style.dark ? RGB(230, 236, 244) : RGB(36, 44, 58));
        pref_px_round((float)bx, (float)by, (float)(bx + bw), (float)(by + bh), brad, b_bd);
        pref_px_round((float)bx + 1.f, (float)by + 1.f, (float)(bx + bw) - 1.f, (float)(by + bh) - 1.f,
                      MAXI(0.f, brad - 1.f), b_bg);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, b_fg);
        RECT tr = {bx + bpad_x, by, bx + bw - bpad_x, by + bh};
        DrawTextW(dc, badge, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    SelectObject(dc, old);
}

LRESULT CALLBACK pref_beautifypreview_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_ERASEBKGND)
        return 1;
    if (m == WM_PAINT || m == WM_PRINTCLIENT) {
        PAINTSTRUCT ps;
        HDC dc = m == WM_PAINT ? BeginPaint(h, &ps) : (HDC)wp;
        pref_paint_control(h, dc, draw_beautify_preview);
        if (m == WM_PAINT)
            EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

static int s_swatch_hover = -1;

static int swatch_cell_rect(HWND h, int cw, int ch, int idx, RECT *out)
{
    int gap = pref_dip(h, 6);
    int pad_x = pref_dip(h, 2);
    int n = BEAUTIFY_BG_COUNT;
    int cell_w = MAXI(16, (cw - pad_x * 2 - gap * (n - 1)) / n);
    int total_w = cell_w * n + gap * (n - 1);
    int x0 = (cw - total_w) / 2;
    int sq = CLAMPI(MINI(cell_w - pref_dip(h, 4), ch - pref_dip(h, 22)), 20, pref_dip(h, 42));
    int sx = x0 + idx * (cell_w + gap) + (cell_w - sq) / 2;
    int sy = pref_dip(h, 4);
    if (out)
        *out = (RECT){sx, sy, sx + sq, sy + sq};
    return sq;
}

static int swatch_hit(HWND h, int x, int y)
{
    RECT rc;
    GetClientRect(h, &rc);
    int cw = rc.right - rc.left, ch = rc.bottom - rc.top;
    int gap = pref_dip(h, 6);
    for (int i = 0; i < BEAUTIFY_BG_COUNT; i++) {
        RECT sr;
        swatch_cell_rect(h, cw, ch, i, &sr);
        RECT hit = {sr.left - gap / 2, 0, sr.right + gap / 2, ch};
        if (x >= hit.left && x < hit.right && y >= hit.top && y < hit.bottom)
            return i;
    }
    return -1;
}

static void select_beautify_swatch(HWND h, int idx)
{
    idx = CLAMPI(idx, 0, BEAUTIFY_BG_COUNT - 1);
    if (g_pref.cfg.beautify.preset == idx)
        return;
    g_pref.cfg.beautify.preset = idx;
    pref_apply();
    HWND page = GetParent(h);
    if (page) {
        HWND val = GetDlgItem(page, P_BEAUTIFY_PRESET_VAL);
        if (val) {
            SetWindowTextW(val, g_tr[S_C_BEAUTIFY_BG_TRANSPARENT + idx]);
            InvalidateRect(val, NULL, TRUE);
        }
        HWND pv = GetDlgItem(page, PREF_BEAUTIFY_PREVIEW);
        if (pv)
            InvalidateRect(pv, NULL, FALSE);
    }
    InvalidateRect(h, NULL, FALSE);
}

static void draw_swatch_check(HWND h, int cx, int cy, int sz, COLORREF fg)
{
    if (!g_pref_style.pix.px)
        return;
    float r = MAXI(1.f, (float)sz * 0.085f);
    float x0 = (float)cx - (float)sz * 0.24f, y0 = (float)cy + (float)sz * 0.02f;
    float x1 = (float)cx - (float)sz * 0.05f, y1 = (float)cy + (float)sz * 0.21f;
    float x2 = (float)cx + (float)sz * 0.26f, y2 = (float)cy - (float)sz * 0.17f;
    float dx1 = x1 - x0, dy1 = y1 - y0, len1 = dx1 * dx1 + dy1 * dy1;
    float dx2 = x2 - x1, dy2 = y2 - y1, len2 = dx2 * dx2 + dy2 * dy2;
    int px0 = MAXI(0, cx - sz), px1 = MINI(g_pref_style.pix.w, cx + sz + 1);
    int py0 = MAXI(0, cy - sz), py1 = MINI(g_pref_style.pix.h, cy + sz + 1);
    uint32_t fr = GetRValue(fg), fgc = GetGValue(fg), fb = GetBValue(fg);
    for (int y = py0; y < py1; y++) {
        float py = (float)y + 0.5f;
        uint32_t *row = (uint32_t *)g_pref_style.pix.px + (size_t)y * g_pref_style.pix.w;
        for (int x = px0; x < px1; x++) {
            float px = (float)x + 0.5f;
            float t1 = len1 > 0.f ? ((px - x0) * dx1 + (py - y0) * dy1) / len1 : 0.f;
            if (t1 < 0.f) t1 = 0.f; else if (t1 > 1.f) t1 = 1.f;
            float ex1 = px - (x0 + dx1 * t1), ey1 = py - (y0 + dy1 * t1);
            float d1 = _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(ex1 * ex1 + ey1 * ey1))) - r;
            float t2 = len2 > 0.f ? ((px - x1) * dx2 + (py - y1) * dy2) / len2 : 0.f;
            if (t2 < 0.f) t2 = 0.f; else if (t2 > 1.f) t2 = 1.f;
            float ex2 = px - (x1 + dx2 * t2), ey2 = py - (y1 + dy2 * t2);
            float d2 = _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(ex2 * ex2 + ey2 * ey2))) - r;
            float cov = 0.5f - (d1 < d2 ? d1 : d2);
            if (cov <= 0.f)
                continue;
            if (cov > 1.f)
                cov = 1.f;
            uint32_t a = (uint32_t)(cov * 255.f + 0.5f), inv = 255u - a;
            uint32_t bg = row[x];
            uint32_t rr = (fr * a + ((bg >> 16) & 255u) * inv + 127u) / 255u;
            uint32_t gg = (fgc * a + ((bg >> 8) & 255u) * inv + 127u) / 255u;
            uint32_t bb = (fb * a + (bg & 255u) * inv + 127u) / 255u;
            row[x] = 0xFF000000u | (rr << 16) | (gg << 8) | bb;
        }
    }
    (void)h;
}

static void swatch_short_label(int preset, WCHAR *out, int cap)
{
    const WCHAR *full = g_tr[S_C_BEAUTIFY_BG_TRANSPARENT + preset];
    int n = lstrlenW(full);
    if (n <= 3) {
        lstrcpynW(out, full, cap);
        return;
    }
    /* Prefer compact 2-char caption for CJK names (like Stitch design); keep short words for Latin scripts. */
    if (full[0] >= 0x3000) {
        if (preset == BEAUTIFY_BG_TRANSPARENT) {
            lstrcpynW(out, full + 1, MINI(cap, 3));
            return;
        }
        if (preset == BEAUTIFY_BG_WHITE) {
            lstrcpynW(out, full + 1, MINI(cap, 3));
            return;
        }
        if (preset == BEAUTIFY_BG_SLATE) {
            lstrcpynW(out, full + 2, MINI(cap, 3));
            return;
        }
        if (preset == BEAUTIFY_BG_OCEAN || preset == BEAUTIFY_BG_EMERALD || preset == BEAUTIFY_BG_VIOLET ||
            preset == BEAUTIFY_BG_MIST) {
            lstrcpynW(out, full + 2, MINI(cap, 3));
            return;
        }
        lstrcpynW(out, full, MINI(cap, 3));
        return;
    }
    lstrcpynW(out, full, cap);
}

static void draw_beautify_swatch(HWND h, HDC dc)
{
    RECT rc;
    GetClientRect(h, &rc);
    int cw = rc.right - rc.left, ch = rc.bottom - rc.top;
    SetDCBrushColor(dc, g_pref_style.card);
    FillRect(dc, &rc, GetStockObject(DC_BRUSH));
    if (cw < 32 || ch < 24 || !g_pref_style.pix.px || cw > g_pref_style.pix.w || ch > g_pref_style.pix.h)
        return;

    int sel = CLAMPI(g_pref.cfg.beautify.preset, 0, BEAUTIFY_BG_COUNT - 1);
    COLORREF card_c = g_pref_style.card;
    uint32_t card_px = pref_dib_color(card_c) | 0xFF000000u;
    COLORREF accent = g_pref_style.high ? g_pref_style.ink : g_pref_style.accent;
    HFONT lf = g_pref_style.small ? g_pref_style.small : g_pref_style.body;
    HFONT lfs = g_pref_style.small_sel ? g_pref_style.small_sel : lf;
    SetBkMode(dc, TRANSPARENT);

    RECT label_rects[BEAUTIFY_BG_COUNT];
    for (int i = 0; i < BEAUTIFY_BG_COUNT; i++) {
        RECT sr;
        int sq = swatch_cell_rect(h, cw, ch, i, &sr);
        float rad = (float)pref_dip(h, 8);
        if (i == sel) {
            pref_px_round((float)sr.left - 3.f, (float)sr.top - 3.f,
                          (float)sr.right + 3.f, (float)sr.bottom + 3.f, rad + 2.5f, accent);
            pref_px_round((float)sr.left - 1.f, (float)sr.top - 1.f,
                          (float)sr.right + 1.f, (float)sr.bottom + 1.f, rad + 0.8f, card_c);
        } else if (i == s_swatch_hover) {
            COLORREF hbd = pref_tone(g_pref_style.line, g_pref_style.ink, g_pref_style.dark ? 70 : 45);
            pref_px_round((float)sr.left - 2.f, (float)sr.top - 2.f,
                          (float)sr.right + 2.f, (float)sr.bottom + 2.f, rad + 1.5f, hbd);
            pref_px_round((float)sr.left - 0.5f, (float)sr.top - 0.5f,
                          (float)sr.right + 0.5f, (float)sr.bottom + 0.5f, rad + 0.4f, card_c);
        }

        uint32_t *dst = (uint32_t *)g_pref_style.pix.px + (size_t)sr.top * g_pref_style.pix.w + sr.left;
        beautify_render_swatch(dst, g_pref_style.pix.w, sq, sq, i, g_pref_style.dark);
        int ir = (int)(rad + 2.f);
        for (int y = 0; y < sq; y++) {
            if (y >= ir && y < sq - ir)
                continue;
            float dy = y < ir ? rad - ((float)y + 0.5f) : ((float)y + 0.5f) - ((float)sq - rad);
            if (dy <= 0.f)
                continue;
            uint32_t *row = dst + (size_t)y * g_pref_style.pix.w;
            for (int x = 0; x < sq; x++) {
                if (x >= ir && x < sq - ir)
                    continue;
                float dx = x < ir ? rad - ((float)x + 0.5f) : ((float)x + 0.5f) - ((float)sq - rad);
                if (dx <= 0.f)
                    continue;
                float dist = _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(dx * dx + dy * dy))) - rad;
                float cov = 0.5f - dist;
                if (cov <= 0.f)
                    row[x] = card_px;
                else if (cov < 1.f)
                    row[x] = blend_preview_corner(row[x], card_px, cov);
            }
        }
        pref_px_shape((float)sr.left, (float)sr.top, (float)sr.right, (float)sr.bottom, rad, 1.f,
                      i == sel ? accent : g_pref_style.line);

        if (i == sel) {
            bool dark_sw = (i == BEAUTIFY_BG_SLATE || i == BEAUTIFY_BG_AURORA);
            COLORREF ck = dark_sw ? RGB(255, 255, 255) : RGB(20, 26, 36);
            if (i == BEAUTIFY_BG_TRANSPARENT && g_pref_style.dark)
                ck = RGB(240, 244, 250);
            int csz = CLAMPI(sq * 46 / 100, 12, pref_dip(h, 18));
            draw_swatch_check(h, (sr.left + sr.right) / 2, (sr.top + sr.bottom) / 2, csz, ck);
        }

        int gap = pref_dip(h, 4);
        label_rects[i] = (RECT){sr.left - gap, sr.bottom + pref_dip(h, 4), sr.right + gap, ch};
    }

    for (int i = 0; i < BEAUTIFY_BG_COUNT; i++) {
        WCHAR short_lbl[32];
        swatch_short_label(i, short_lbl, COUNTOF(short_lbl));
        HGDIOBJ old_f = SelectObject(dc, i == sel ? lfs : lf);
        SetTextColor(dc, i == sel ? accent : g_pref_style.muted);
        DrawTextW(dc, short_lbl, -1, &label_rects[i], DT_CENTER | DT_TOP | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(dc, old_f);
    }

    if (pref_show_focus(h))
        pref_focus_ring(h, dc, rc, pref_dip(h, 8), accent);
}

LRESULT CALLBACK pref_beautifyswatch_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_ERASEBKGND)
        return 1;
    if (m == WM_PAINT || m == WM_PRINTCLIENT) {
        PAINTSTRUCT ps;
        HDC dc = m == WM_PAINT ? BeginPaint(h, &ps) : (HDC)wp;
        pref_paint_control(h, dc, draw_beautify_swatch);
        if (m == WM_PAINT)
            EndPaint(h, &ps);
        return 0;
    }
    if (m == WM_SETCURSOR) {
        SetCursor(LoadCursorW(NULL, IDC_HAND));
        return TRUE;
    }
    if (m == WM_MOUSEMOVE) {
        int hit = swatch_hit(h, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        if (hit != s_swatch_hover) {
            s_swatch_hover = hit;
            TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
            TrackMouseEvent(&t);
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    }
    if (m == WM_MOUSELEAVE) {
        if (s_swatch_hover >= 0) {
            s_swatch_hover = -1;
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    }
    if (m == WM_LBUTTONDOWN) {
        SetFocus(h);
        int hit = swatch_hit(h, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        if (hit >= 0)
            select_beautify_swatch(h, hit);
        return 0;
    }
    pref_track_key_focus(m, wp);
    if (m == WM_KEYDOWN) {
        int cur = CLAMPI(g_pref.cfg.beautify.preset, 0, BEAUTIFY_BG_COUNT - 1);
        if (wp == VK_LEFT) {
            select_beautify_swatch(h, cur > 0 ? cur - 1 : BEAUTIFY_BG_COUNT - 1);
            return 0;
        }
        if (wp == VK_RIGHT) {
            select_beautify_swatch(h, (cur + 1) % BEAUTIFY_BG_COUNT);
            return 0;
        }
    }
    if (m == WM_SETFOCUS || m == WM_KILLFOCUS)
        InvalidateRect(h, NULL, FALSE);
    return DefWindowProcW(h, m, wp, lp);
}
