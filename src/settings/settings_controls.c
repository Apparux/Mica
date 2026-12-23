/* Owner-drawn combo boxes, progress bars, and recessed edit wells for Preferences. */
#include <math.h>
#include "settings/settings_internal.h"
#include "shared/beautify/beautify.h"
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

/* Mask artwork first. The inset hairline follows the same contour and never
 * paints a square of card color over a neighbouring stroke. */
static void round_artwork(RECT box, int radius, bool outline)
{
    const Pix *pix = &g_pref_style.pix;
    int w = box.right - box.left, h = box.bottom - box.top;
    int r = MINI(radius, MINI(w, h) / 2);
    for (int y = 0; y < h; y++) {
        DWORD *row = pix->px + (size_t)(box.top + y) * pix->w + box.left;
        int dy = MINI(y, h - y - 1);
        for (int x = 0; x < w; x++) {
            if (dy > 0 && x >= r && x < w - r) {
                x = w - r - 1;
                continue;
            }
            int dx = MINI(x, w - x - 1);
            if (dx > 0 && dy > 0 && (dx >= r || dy >= r))
                continue;
            float a = MAXI(0.f, r - dx - .5f), b = MAXI(0.f, r - dy - .5f);
            float d = r + .5f - sqrtf(a * a + b * b);
            if (d >= 2.f)
                continue;
            DWORD px = row[x];
            COLORREF color = RGB(px >> 16 & 255, px >> 8 & 255, px & 255);
            if (outline) {
                int strength = g_pref_style.high ? 255 : g_pref_style.dark ? 40 : 28;
                color = pref_tone(color, g_pref_style.ink, (int)(strength * CLAMPI(2.f - d, 0.f, 1.f)));
            }
            if (d < 1.f)
                color = pref_tone(g_pref_style.card, color, (int)(MAXI(0.f, d) * 255.f + .5f));
            row[x] = pref_dib_color(color);
        }
    }
}

static void draw_beautify_preview(HWND h, HDC dc)
{
    RECT rc;
    GetClientRect(h, &rc);
    int w = rc.right, ht = rc.bottom - pref_dip(h, 24);
    SetDCBrushColor(dc, g_pref_style.card);
    FillRect(dc, &rc, GetStockObject(DC_BRUSH));
    if (w < 16 || ht < 16 || !g_pref_style.pix.px || w > g_pref_style.pix.w || ht > g_pref_style.pix.h)
        return;
    GdiFlush();
    beautify_render_preview((uint32_t *)g_pref_style.pix.px, g_pref_style.pix.w, w, ht,
                            &g_pref.cfg.beautify, g_pref_style.dark);
    round_artwork((RECT){0, 0, w, ht}, pref_dip(h, 10), true);

    /* Reserve a caption below the image even for compact padding and long translations. */
    int fr = CLAMPI(g_pref.cfg.beautify.frame, 0, BEAUTIFY_FRAME_COUNT - 1);
    int bg = CLAMPI(g_pref.cfg.beautify.preset, 0, BEAUTIFY_BG_COUNT - 1);
    WCHAR caption[128];
    wsprintfW(caption, L"%s · %s", g_tr[S_C_BEAUTIFY_FRAME_NONE + fr], g_tr[S_C_BEAUTIFY_BG_TRANSPARENT + bg]);
    HGDIOBJ old = SelectObject(dc, g_pref_style.small);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, g_pref_style.high ? g_pref_style.ink : g_pref_style.muted);
    rc.top = ht + pref_dip(h, 4);
    DrawTextW(dc, caption, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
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

static int swatch_hit(HWND h, int x, int y)
{
    RECT rc;
    GetClientRect(h, &rc);
    if (!rect_has(&rc, x, y))
        return -1;
    int rows = pref_swatch_rows(h, rc.right), cols = BEAUTIFY_BG_COUNT / rows;
    return (y * rows / rc.bottom) * cols + ((x + 1) * cols - 1) / rc.right;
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

static void swatch_mark(HWND h, RECT tile, COLORREF accent)
{
    int size = MINI(pref_dip(h, 12), (tile.right - tile.left) / 2);
    int inset = pref_dip(h, 2);
    RECT box = {tile.right - inset - size, tile.bottom - inset - size, tile.right - inset, tile.bottom - inset};
    float r = size * .5f, halo = MAXI(1.f, size * .09f);
    pref_px_round(box.left - halo, box.top - halo, box.right + halo, box.bottom + halo, r + halo, g_pref_style.card);
    pref_px_round(box.left, box.top, box.right, box.bottom, r, accent);
    InflateRect(&box, -size / 5, -size / 5);
    pref_px_check(box, MAXI(1.25f, size * .13f), g_pref_style.dark ? g_pref_style.card : g_pref_style.on_accent);
}

static void draw_beautify_swatch(HWND h, HDC dc)
{
    _Static_assert(S_C_BEAUTIFY_SHORT_MIST - S_C_BEAUTIFY_SHORT_TRANSPARENT == BEAUTIFY_BG_COUNT - 1,
                   "short swatch captions stay in preset order");
    RECT rc;
    GetClientRect(h, &rc);
    int cw = rc.right, rows = pref_swatch_rows(h, cw);
    int ch = rc.bottom / rows, cols = BEAUTIFY_BG_COUNT / rows;
    SetDCBrushColor(dc, g_pref_style.card);
    FillRect(dc, &rc, GetStockObject(DC_BRUSH));
    int top = pref_dip(h, 5), gap = pref_dip(h, 6);
    int size = MINI(cw / cols - pref_dip(h, 11), ch - top - gap - pref_dip(h, 17));
    if (size < 8 || !g_pref_style.pix.px || cw > g_pref_style.pix.w || rc.bottom > g_pref_style.pix.h)
        return;

    int sel = CLAMPI(g_pref.cfg.beautify.preset, 0, BEAUTIFY_BG_COUNT - 1);
    bool focus = pref_show_focus(h);
    COLORREF accent = g_pref_style.high ? g_pref_style.accent : g_pref_style.dark ? g_pref_style.sel_accent
                     : pref_tone(g_pref_style.accent, g_pref_style.ink, 36);
    COLORREF active_text = g_pref_style.high ? g_pref_style.ink : g_pref_style.dark ? accent
                          : pref_tone(g_pref_style.chip_done_fg, g_pref_style.ink, 24);
    int rad = MINI(pref_dip(h, 8), size / 3);
    float space = (float)pref_dip(h, 2);
    float ring = pref_dip(h, 4) - space;
    RECT labels[BEAUTIFY_BG_COUNT];
    GdiFlush();
    for (int i = 0; i < BEAUTIFY_BG_COUNT; i++) {
        int col = i % cols, row = i / cols;
        int left = col * cw / cols, right = (col + 1) * cw / cols;
        int x = (left + right - size) / 2, y = row * ch + top;
        RECT tile = {x, y, x + size, y + size};
        labels[i] = (RECT){left, tile.bottom + gap, right, (row + 1) * ch};
        uint32_t *dst = (uint32_t *)g_pref_style.pix.px + (size_t)y * g_pref_style.pix.w + x;
        beautify_render_swatch(dst, g_pref_style.pix.w, size, size, i, g_pref_style.dark);
        round_artwork(tile, rad, i != sel);
        if (i == sel || i == s_swatch_hover) {
            float width = i == sel ? ring : MAXI(1.f, ring * .5f);
            float outset = space + width;
            COLORREF stroke = i == sel ? (focus || g_pref_style.high ? g_pref_style.ink : accent)
                                       : g_pref_style.muted;
            pref_px_shape(x - outset, y - outset, tile.right + outset, tile.bottom + outset,
                          rad + outset, width, stroke);
        }
        if (i == sel)
            swatch_mark(h, tile, accent);
    }

    SetBkMode(dc, TRANSPARENT);
    for (int i = 0; i < BEAUTIFY_BG_COUNT; i++) {
        HGDIOBJ old = SelectObject(dc, i == sel ? g_pref_style.small_sel : g_pref_style.small);
        SetTextColor(dc, i == sel ? active_text : i == s_swatch_hover ? g_pref_style.ink : g_pref_style.muted);
        DrawTextW(dc, g_tr[S_C_BEAUTIFY_SHORT_TRANSPARENT + i], -1, &labels[i],
                  DT_CENTER | DT_TOP | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(dc, old);
    }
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
    if (m == WM_DESTROY)
        s_swatch_hover = -1;
    pref_track_key_focus(m, wp);
    if (m == WM_GETDLGCODE || m == WM_KEYDOWN) {
        int step = wp == VK_LEFT ? -1 : wp == VK_RIGHT ? 1 : 0;
        if (wp == VK_UP || wp == VK_DOWN) {
            RECT rc;
            GetClientRect(h, &rc);
            if (pref_swatch_rows(h, rc.right) == 2)
                step = BEAUTIFY_BG_COUNT / 2;
        }
        if (step) {
            if (m == WM_GETDLGCODE)
                return DLGC_WANTARROWS;
            int next = (g_pref.cfg.beautify.preset + step + BEAUTIFY_BG_COUNT) % BEAUTIFY_BG_COUNT;
            select_beautify_swatch(h, next);
            return 0;
        }
    }
    if (m == WM_SETFOCUS || m == WM_KILLFOCUS)
        InvalidateRect(h, NULL, FALSE);
    return DefWindowProcW(h, m, wp, lp);
}
