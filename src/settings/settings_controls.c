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
