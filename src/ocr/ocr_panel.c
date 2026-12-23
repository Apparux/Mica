/* Helper-side OCR text panel UI: theme/palette, Markdown table formatting, owner-draw buttons, and panel_proc. */
#include "ocr/ocr_internal.h"
#include "ui/notice.h"
#include "ui/ui_chrome.h"
#include "shared/draw/draw.h"
#include "image/image.h"
#include "core/config.h"
#include "core/lang.h"
#include "resource.h"
#include <dwmapi.h>
#include <math.h>
#include <windowsx.h>

static const OcrPal kOcrLight = {
    .bg = 0xFFFFFF, .border = 0xCBD5E1, .hair = 0xE5E5EA,
    .well = 0xF8FAFC, .well_border = 0xE2E8F0,
    .md_bg = 0x0F172A, .md_ink = 0xE2E8F0,
    .ink = 0x0F172A, .muted = 0x64748B,
    .accent = 0x2563EB, .accent_hover = 0x1D4ED8, .accent_down = 0x1E40AF, .on_accent = 0xFFFFFF,
    .pill_bg = 0xEFF6FF, .pill_border = 0xBFDBFE, .pill_fg = 0x1D4ED8,
    .sec_bg = 0xF2F2F7, .sec_hover = 0xE5E7EB, .sec_down = 0xD1D5DB,
};

static const OcrPal kOcrDark = {
    .bg = 0x1E293B, .border = 0x334155, .hair = 0x334155,
    .well = 0x0F172A, .well_border = 0x334155,
    .md_bg = 0x0F172A, .md_ink = 0xE2E8F0,
    .ink = 0xF8FAFC, .muted = 0x94A3B8,
    .accent = 0x3B82F6, .accent_hover = 0x60A5FA, .accent_down = 0x2563EB, .on_accent = 0xFFFFFF,
    .pill_bg = 0x1E3A5F, .pill_border = 0x2563EB, .pill_fg = 0x93C5FD,
    .sec_bg = 0x0F172A, .sec_hover = 0x334155, .sec_down = 0x475569,
};

static int px(float v) { return (int)lroundf(v * U.s); }

static HFONT ui_font_w(float s, float size, int weight)
{
    return CreateFontW(-(int)lroundf(size * s), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, ui_font_face());
}

/* ---- the panel: the text beside the selection ---- */

static int CALLBACK font_probe_cb(const LOGFONTW *lf, const TEXTMETRICW *tm, DWORD type, LPARAM lp)
{
    (void)lf;
    (void)tm;
    (void)type;
    *(bool *)lp = true;
    return 0;
}

static const WCHAR *mono_font_face(void)
{
    static const WCHAR *const try_faces[] = {L"Cascadia Mono", L"Cascadia Code", L"Consolas"};
    HDC dc = GetDC(NULL);
    if (!dc)
        return L"Consolas";
    for (int i = 0; i < COUNTOF(try_faces); i++) {
        LOGFONTW lf = {.lfCharSet = DEFAULT_CHARSET};
        lstrcpynW(lf.lfFaceName, try_faces[i], LF_FACESIZE);
        bool found = false;
        EnumFontFamiliesExW(dc, &lf, font_probe_cb, (LPARAM)&found, 0);
        if (found) {
            ReleaseDC(NULL, dc);
            return try_faces[i];
        }
    }
    ReleaseDC(NULL, dc);
    return L"Consolas";
}

static void panel_sync_theme(void)
{
    Config cfg;
    config_load(&cfg);
    HIGHCONTRASTW hc = {sizeof hc};
    U.high_contrast = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof hc, &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON) != 0;
    U.dark = !U.high_contrast && theme_is_dark(cfg.theme);
    if (U.high_contrast) {
        U.pal = (OcrPal){
            .bg = ui_sys_rgb(COLOR_WINDOW), .border = ui_sys_rgb(COLOR_WINDOWTEXT),
            .hair = ui_sys_rgb(COLOR_WINDOWTEXT), .well = ui_sys_rgb(COLOR_WINDOW),
            .well_border = ui_sys_rgb(COLOR_WINDOWTEXT), .md_bg = ui_sys_rgb(COLOR_WINDOW),
            .md_ink = ui_sys_rgb(COLOR_WINDOWTEXT), .ink = ui_sys_rgb(COLOR_WINDOWTEXT),
            .muted = ui_sys_rgb(COLOR_GRAYTEXT), .accent = ui_sys_rgb(COLOR_HIGHLIGHT),
            .accent_hover = ui_sys_rgb(COLOR_HIGHLIGHT), .accent_down = ui_sys_rgb(COLOR_HIGHLIGHT),
            .on_accent = ui_sys_rgb(COLOR_HIGHLIGHTTEXT), .pill_bg = ui_sys_rgb(COLOR_HIGHLIGHT),
            .pill_border = ui_sys_rgb(COLOR_HIGHLIGHT), .pill_fg = ui_sys_rgb(COLOR_HIGHLIGHTTEXT),
            .sec_bg = ui_sys_rgb(COLOR_BTNFACE), .sec_hover = ui_sys_rgb(COLOR_HIGHLIGHT),
            .sec_down = ui_sys_rgb(COLOR_HIGHLIGHT),
        };
    } else {
        U.pal = U.dark ? kOcrDark : kOcrLight;
    }
    if (U.bg_brush) DeleteObject(U.bg_brush);
    if (U.well_brush) DeleteObject(U.well_brush);
    if (U.md_brush) DeleteObject(U.md_brush);
    U.bg_brush = CreateSolidBrush(ui_cref(U.pal.bg));
    U.well_brush = CreateSolidBrush(ui_cref(U.pal.well));
    U.md_brush = CreateSolidBrush(ui_cref(U.pal.md_bg));
    if (U.panel) {
        int round = 2; /* DWMWCP_ROUND, Windows 11 */
        DwmSetWindowAttribute(U.panel, 33, &round, sizeof round);
        BOOL use_dark = U.dark;
        DwmSetWindowAttribute(U.panel, 20, &use_dark, sizeof use_dark);
        COLORREF bcol = U.high_contrast ? 0xFFFFFFFF : ui_cref(U.pal.border);
        DwmSetWindowAttribute(U.panel, 34, &bcol, sizeof bcol);
    }
}

static int btn_text_w(HFONT font, const WCHAR *text)
{
    HDC dc = GetDC(U.panel ? U.panel : U.hub);
    HGDIOBJ old = SelectObject(dc, font);
    SIZE sz = {0, 0};
    GetTextExtentPoint32W(dc, text, lstrlenW(text), &sz);
    SelectObject(dc, old);
    ReleaseDC(U.panel ? U.panel : U.hub, dc);
    return sz.cx;
}

void ocr_panel_status(const WCHAR *t)
{
    if (U.status == t)
        return;
    U.status = t;
    if (U.panel) {
        RECT rc;
        GetClientRect(U.panel, &rc);
        rc.top = rc.bottom - px(PANEL_FOOT_H);
        InvalidateRect(U.panel, &rc, FALSE);
    }
}

/* Tab stops that make the columns of a table line up: each column as wide as its
 * widest cell. An edit control counts them in quarters of a character's width. */
static void edit_tabs(void)
{
    enum { COLS = 64 };
    int wide[COLS] = {0}, ncol = 0;
    UINT stop[COLS];
    HDC dc = GetDC(U.edit);
    HGDIOBJ old = SelectObject(dc, U.font);
    TEXTMETRICW tm;
    SIZE letters = {0, 0};
    GetTextMetricsW(dc, &tm);
    GetTextExtentPoint32W(dc, L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz", 52, &letters);
    for (const WCHAR *p = U.tab.p, *end = p + U.tab.n; p < end;) {
        int col = 0;
        for (;; col++) {
            const WCHAR *q = p;
            while (q < end && *q != L'\t' && *q != L'\r')
                q++;
            SIZE sz;
            if (col < COLS && q > p && GetTextExtentPoint32W(dc, p, (int)(q - p), &sz))
                wide[col] = MAXI(wide[col], sz.cx);
            p = q;
            if (p >= end || *p != L'\t')
                break;
            p++;
        }
        ncol = MAXI(ncol, MINI(col + 1, COLS));
        while (p < end && (*p == L'\r' || *p == L'\n'))
            p++;
    }
    SelectObject(dc, old);
    ReleaseDC(U.edit, dc);
    int unit = MAXI(tm.tmAveCharWidth, 1), at = 0;
    if (letters.cx > 0)
        unit = (letters.cx / 26 + 1) / 2; /* a character's width as dialogs count it */
    for (int c = 0; c < ncol; c++) {
        at += wide[c] + px(16);
        stop[c] = (UINT)((at * 4 + unit - 1) / unit);
    }
    U.table_px = at;
    SendMessageW(U.edit, EM_SETTABSTOPS, (WPARAM)ncol, (LPARAM)stop);
}

/* The table as Markdown: | a | b | for every row, the rule Markdown wants under the
 * first. Every row gets as many cells as the widest; a | inside a cell is escaped. */
static void md_build(void)
{
    const WCHAR *p = U.tab.p, *end = p + U.tab.n;
    int ncol = 1, col = 1;
    for (const WCHAR *c = p; c < end; c++)
        if (*c == L'\t') {
            col++;
        } else if (*c == L'\n') {
            ncol = MAXI(ncol, col);
            col = 1;
        }
    ncol = MAXI(ncol, col);
    U.md.n = 0;
    for (int row = 0; p < end; row++) {
        str_add(&U.md, L"|");
        for (int c = 0; c < ncol; c++) {
            str_add(&U.md, L" ");
            for (; p < end && *p != L'\t' && *p != L'\r' && *p != L'\n'; p++) {
                if (*p == L'|')
                    str_add(&U.md, L"\\");
                str_addn(&U.md, p, 1);
            }
            str_add(&U.md, L" |");
            if (p < end && *p == L'\t')
                p++;
        }
        while (p < end && (*p == L'\r' || *p == L'\n'))
            p++;
        if (row == 0) {
            str_add(&U.md, L"\r\n|");
            for (int c = 0; c < ncol; c++)
                str_add(&U.md, L" --- |");
        }
        if (p < end)
            str_add(&U.md, L"\r\n");
    }
}

static void panel_layout(void);

/* The edit control is made anew for each way of showing the text: lines wrap, a
 * table scrolls sideways, and a control cannot change between the two. */
static void edit_make(void)
{
    bool focus = U.edit && GetFocus() == U.edit;
    if (U.edit)
        DestroyWindow(U.edit);
    RECT rc;
    GetClientRect(U.panel, &rc);
    bool md_mode = U.as_table && U.as_md;
    /* shown only when its text is in it: a control that gets a scroll bar after its first paint leaves lines undrawn */
    DWORD style = WS_CHILD | WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | ES_NOHIDESEL;
    if (U.as_table)
        style |= WS_HSCROLL | ES_AUTOHSCROLL;
    int pad = px(PANEL_PAD), head = px(PANEL_HEAD_H), foot = px(PANEL_FOOT_H);
    U.well_rc = (RECT){pad, head + px(10), rc.right - pad, rc.bottom - foot - px(10)};
    int ex = U.well_rc.left + px(10), ey = U.well_rc.top + px(8);
    int ew = MAXI(1, (U.well_rc.right - px(10)) - ex), eh = MAXI(1, (U.well_rc.bottom - px(8)) - ey);
    U.edit = CreateWindowExW(0, L"EDIT", NULL, style, ex, ey, ew, eh, U.panel,
                             (HMENU)(INT_PTR)ID_EDIT, GetModuleHandleW(NULL), NULL);
    HFONT use_font = (md_mode && U.mono_font) ? U.mono_font : U.font;
    SendMessageW(U.edit, WM_SETFONT, (WPARAM)use_font, 0);
    SendMessageW(U.edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
    SendMessageW(U.edit, EM_SETLIMITTEXT, 0, 0);
    ui_apply_edit_theme(U.edit, U.dark || md_mode, U.high_contrast);
    if (U.as_table && !U.as_md) {
        edit_tabs();
    } else if (U.as_table && U.as_md) {
        int widest = 0;
        HDC dc = GetDC(U.edit);
        if (dc) {
            HGDIOBJ old = SelectObject(dc, use_font);
            for (const WCHAR *p = U.md.p, *end = p + U.md.n; p < end;) {
                const WCHAR *q = p;
                while (q < end && *q != L'\r' && *q != L'\n')
                    q++;
                SIZE sz = {0, 0};
                if (q > p && GetTextExtentPoint32W(dc, p, (int)(q - p), &sz))
                    widest = MAXI(widest, sz.cx);
                p = q;
                while (p < end && (*p == L'\r' || *p == L'\n'))
                    p++;
            }
            SelectObject(dc, old);
            ReleaseDC(U.edit, dc);
        }
        U.table_px = widest + px(12);
    } else {
        U.table_px = 0;
    }
    const Str *t = !U.as_table ? &U.plain : U.as_md ? &U.md : &U.tab;
    SetWindowTextW(U.edit, t->n ? t->p : L"");
    SetWindowPos(U.edit, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    if (focus)
        SetFocus(U.edit);
    InvalidateRect(U.panel, &U.well_rc, FALSE);
}

static void panel_layout(void)
{
    RECT rc;
    GetClientRect(U.panel, &rc);
    int pad = px(PANEL_PAD), head = px(PANEL_HEAD_H), foot = px(PANEL_FOOT_H);
    int gap = px(8), hbh = px(26), hy = (head - hbh) / 2;
    int close_sz = px(26);
    int x = rc.right - px(10) - close_sz;
    SetWindowPos(U.close_btn, NULL, x, (head - close_sz) / 2, close_sz, close_sz, SWP_NOZORDER | SWP_NOACTIVATE);
    x -= px(6);
    if (U.has_table && U.as_table) {
        int mw = MAXI(px(76), btn_text_w(U.font_small, L"Markdown") + px(22));
        x -= mw;
        SetWindowPos(U.mark, NULL, x, hy, mw, hbh, SWP_NOZORDER | SWP_NOACTIVATE);
        x -= px(6);
    }
    if (U.has_table) {
        int tw = MAXI(px(58), btn_text_w(U.font_small, T(OCR_TABLE)) + px(22));
        x -= tw;
        SetWindowPos(U.table, NULL, x, hy, tw, hbh, SWP_NOZORDER | SWP_NOACTIVATE);
    }

    int bh = px(32), by = rc.bottom - foot + (foot - bh) / 2;
    int cw = MAXI(px(84), btn_text_w(U.font_bold, T(OCR_COPY)) + px(28));
    int trw = MAXI(px(84), btn_text_w(U.font_small, T(TR_TRANSLATE)) + px(24));
    SetWindowPos(U.copy, NULL, rc.right - pad - cw, by, cw, bh, SWP_NOZORDER | SWP_NOACTIVATE);
    SetWindowPos(U.translate, NULL, rc.right - pad - cw - gap - trw, by, trw, bh, SWP_NOZORDER | SWP_NOACTIVATE);

    U.well_rc = (RECT){pad, head + px(10), rc.right - pad, rc.bottom - foot - px(10)};
    if (U.edit) {
        int ex = U.well_rc.left + px(10), ey = U.well_rc.top + px(8);
        int ew = MAXI(1, (U.well_rc.right - px(10)) - ex), eh = MAXI(1, (U.well_rc.bottom - px(8)) - ey);
        SetWindowPos(U.edit, NULL, ex, ey, ew, eh, SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

static void draw_panel_btn(const DRAWITEMSTRUCT *item)
{
    HWND h = item->hwndItem;
    int id = (int)item->CtlID;
    RECT r = item->rcItem;
    int w = r.right - r.left, ht = r.bottom - r.top;
    if (w <= 0 || ht <= 0)
        return;
    Img im = {0};
    if (!img_create(&im, w, ht))
        return;
    Surf s = surf_img(&im, 0, 0);
    const OcrPal *p = &U.pal;
    bool in_head = (id == ID_TABLE || id == ID_MD || id == ID_CLOSE);
    uint32_t ground = p->bg;
    (void)in_head;
    d_fill(&s, (RECT){0, 0, w, ht}, ground);

    bool enabled = !(item->itemState & ODS_DISABLED);
    bool pressed = (item->itemState & ODS_SELECTED) != 0;
    bool hot = U.hover_btn == h && enabled;
    bool focus = (item->itemState & ODS_FOCUS) && !(item->itemState & ODS_NOFOCUSRECT);

    if (id == ID_CLOSE) {
        if (hot || pressed)
            ui_round_box(&s, (RECT){0, 0, w, ht}, (float)MINI(w, ht) * 0.5f, 0.f,
                          pressed ? p->sec_down : p->sec_bg, p->border);
        float cs = (float)px(11);
        d_icon(&s, IC_CLOSE, (w - cs) * 0.5f, (ht - cs) * 0.5f, cs, hot ? p->ink : p->muted);
    } else if (id == ID_COPY) {
        uint32_t bg = !enabled ? p->sec_bg : pressed ? p->accent_down : hot ? p->accent_hover : p->accent;
        uint32_t fg = enabled ? p->on_accent : p->muted;
        ui_round_box(&s, (RECT){0, 0, w, ht}, (float)px(8), U.high_contrast ? 1.f : 0.f, bg, p->ink);
        WCHAR txt[64];
        GetWindowTextW(h, txt, COUNTOF(txt));
        HGDIOBJ old = SelectObject(im.dc, U.font_bold);
        SetBkMode(im.dc, TRANSPARENT);
        SetTextColor(im.dc, ui_cref(fg));
        RECT tr = {px(6), 0, w - px(6), ht};
        DrawTextW(im.dc, txt, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(im.dc, old);
    } else if (id == ID_TABLE || id == ID_MD) {
        bool active = (id == ID_TABLE && U.as_table) || (id == ID_MD && U.as_md);
        uint32_t bg = active ? (pressed ? ui_mix_rgb(p->pill_bg, p->pill_fg, 0.16f)
                                        : hot ? ui_mix_rgb(p->pill_bg, p->pill_fg, 0.08f) : p->pill_bg)
                             : (pressed ? p->sec_down : hot ? p->sec_hover : p->sec_bg);
        uint32_t bd = active ? p->pill_border : p->hair;
        uint32_t fg = !enabled ? p->muted : active ? p->pill_fg : p->muted;
        ui_round_box(&s, (RECT){0, 0, w, ht}, (float)px(8), 1.f, bg, bd);
        WCHAR txt[64];
        GetWindowTextW(h, txt, COUNTOF(txt));
        HGDIOBJ old = SelectObject(im.dc, active ? U.font_bold : U.font_small);
        SetBkMode(im.dc, TRANSPARENT);
        SetTextColor(im.dc, ui_cref(fg));
        RECT tr = {px(6), 0, w - px(6), ht};
        DrawTextW(im.dc, txt, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(im.dc, old);
    } else {
        uint32_t bg = !enabled ? p->sec_bg : pressed ? p->sec_down : hot ? p->sec_hover : p->sec_bg;
        uint32_t fg = enabled ? p->ink : p->muted;
        ui_round_box(&s, (RECT){0, 0, w, ht}, (float)px(8), (U.dark || U.high_contrast) ? 1.f : 0.f, bg, p->hair);
        WCHAR txt[64];
        GetWindowTextW(h, txt, COUNTOF(txt));
        HGDIOBJ old = SelectObject(im.dc, U.font_small);
        SetBkMode(im.dc, TRANSPARENT);
        SetTextColor(im.dc, ui_cref(fg));
        RECT tr = {px(6), 0, w - px(6), ht};
        DrawTextW(im.dc, txt, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(im.dc, old);
    }
    if (focus) {
        if (id == ID_COPY && enabled)
            ui_round_stroke(&s, (RECT){2, 2, w - 2, ht - 2}, (float)px(6), 1.5f, p->on_accent);
        else
            ui_round_stroke(&s, (RECT){1, 1, w - 1, ht - 1},
                           id == ID_CLOSE ? (float)MINI(w, ht) * 0.5f - 1.f : (float)px(7), 1.5f, p->accent);
    }
    GdiFlush();
    BitBlt(item->hDC, 0, 0, w, ht, im.dc, 0, 0, SRCCOPY);
    img_destroy(&im);
}

static LRESULT CALLBACK panel_btn_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    WNDPROC base = NULL;
    for (int i = 0; i < COUNTOF(U.btn_hwnd); i++)
        if (U.btn_hwnd[i] == h) {
            base = U.btn_proc[i];
            break;
        }
    if (m == WM_SETCURSOR && IsWindowEnabled(h)) {
        SetCursor(LoadCursorW(NULL, IDC_HAND));
        return TRUE;
    }
    if (m == WM_MOUSEMOVE && U.hover_btn != h) {
        HWND prev = U.hover_btn;
        U.hover_btn = h;
        TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
        if (prev) InvalidateRect(prev, NULL, FALSE);
        InvalidateRect(h, NULL, FALSE);
    } else if (m == WM_MOUSELEAVE && U.hover_btn == h) {
        U.hover_btn = NULL;
        InvalidateRect(h, NULL, FALSE);
    } else if (m == WM_NCDESTROY) {
        if (U.hover_btn == h) U.hover_btn = NULL;
        for (int i = 0; i < COUNTOF(U.btn_hwnd); i++)
            if (U.btn_hwnd[i] == h) {
                U.btn_hwnd[i] = NULL;
                U.btn_proc[i] = NULL;
            }
    }
    LRESULT res = base ? CallWindowProcW(base, h, m, wp, lp) : DefWindowProcW(h, m, wp, lp);
    if (m == WM_ENABLE || m == WM_SETTEXT || m == WM_SETFOCUS || m == WM_KILLFOCUS || m == BM_SETSTATE)
        if (IsWindow(h))
            InvalidateRect(h, NULL, FALSE);
    return res;
}

static void hook_panel_btn(HWND h, int idx)
{
    if (!h || idx < 0 || idx >= COUNTOF(U.btn_hwnd))
        return;
    U.btn_hwnd[idx] = h;
    U.btn_proc[idx] = (WNDPROC)SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)panel_btn_proc);
}

static void panel_paint(HWND h)
{
    PAINTSTRUCT ps;
    HDC win = BeginPaint(h, &ps);
    RECT rc;
    GetClientRect(h, &rc);
    if (U.canvas.w != rc.right || U.canvas.h != rc.bottom) {
        img_destroy(&U.canvas);
        img_create(&U.canvas, rc.right, rc.bottom);
    }
    if (!U.canvas.px) {
        FillRect(win, &rc, U.bg_brush);
        EndPaint(h, &ps);
        return;
    }
    Surf s = surf_img(&U.canvas, 0, 0);
    const OcrPal *p = &U.pal;
    int pad = px(PANEL_PAD), head = px(PANEL_HEAD_H), foot = px(PANEL_FOOT_H);
    d_fill(&s, rc, p->bg);
    d_fill(&s, (RECT){0, head - 1, rc.right, head}, p->hair);
    d_fill(&s, (RECT){0, rc.bottom - foot, rc.right, rc.bottom - foot + 1}, p->hair);

    /* Rounded body well (dark slate code box for Markdown, subtle card well otherwise) */
    bool md_mode = U.as_table && U.as_md && !U.high_contrast;
    ui_round_box(&s, U.well_rc, (float)px(10), 1.f, md_mode ? p->md_bg : p->well, md_mode ? p->border : p->well_border);

    /* Header title */
    int title_right = rc.right - px(44);
    if (U.has_table) {
        RECT tr;
        GetWindowRect(U.table, &tr);
        MapWindowPoints(NULL, h, (POINT *)&tr, 2);
        title_right = MINI(title_right, tr.left - px(8));
    }
    HGDIOBJ old = SelectObject(U.canvas.dc, U.font_bold);
    SetBkMode(U.canvas.dc, TRANSPARENT);
    SetTextColor(U.canvas.dc, ui_cref(p->ink));
    RECT htr = {pad, 0, MAXI(pad + 1, title_right), head};
    DrawTextW(U.canvas.dc, T(SC_OCR), -1, &htr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);

    /* Footer status */
    if (U.status) {
        SelectObject(U.canvas.dc, U.font_small);
        SetTextColor(U.canvas.dc, ui_cref(p->muted));
        RECT tr_rc;
        GetWindowRect(U.translate, &tr_rc);
        MapWindowPoints(NULL, h, (POINT *)&tr_rc, 2);
        RECT sr = {pad, rc.bottom - foot, MAXI(pad + 1, tr_rc.left - px(8)), rc.bottom};
        DrawTextW(U.canvas.dc, U.status, -1, &sr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    }
    SelectObject(U.canvas.dc, old);
    GdiFlush();
    BitBlt(win, 0, 0, rc.right, rc.bottom, U.canvas.dc, 0, 0, SRCCOPY);
    EndPaint(h, &ps);
}

void ocr_panel_hide(bool by_user)
{
    if (U.next && U.next->op == OP_PANEL) {
        ocr_job_drop(U.next);
        U.next = NULL;
    }
    KillTimer(U.hub, TIMER_SLOW);
    if (!U.panel || !IsWindowVisible(U.panel))
        return;
    ShowWindow(U.panel, SW_HIDE);
    if (by_user && IsWindow(U.owner))
        SetForegroundWindow(U.owner); /* the keyboard back to the capture */
}

/* the whole text to the clipboard, and the capture is done. When the clipboard cannot be
 * had, the panel stays with its text for another try. */
void ocr_panel_copy(void)
{
    int n = GetWindowTextLengthW(U.edit);
    WCHAR *t = mem_alloc(((size_t)n + 1) * sizeof(WCHAR));
    if (!t)
        return;
    GetWindowTextW(U.edit, t, n + 1);
    bool wanted = n > 0 && IsWindowEnabled(U.copy);
    notice_set_center((POINT){(U.at.left + U.at.right) / 2, (U.at.top + U.at.bottom) / 2});
    if (wanted && !clip_put_text(U.panel, t)) {
        notice_show(T(COPY_FAILED), NULL, 3000);
        mem_free(t);
        return;
    }
    ocr_panel_hide(false);
    ocr_end_capture();
    if (wanted)
        notice_show(T(OCR_COPIED), t, 1300);
    mem_free(t);
}

static void panel_make_fonts(float s)
{
    U.s = s;
    if (U.font) DeleteObject(U.font);
    if (U.font_bold) DeleteObject(U.font_bold);
    if (U.font_small) DeleteObject(U.font_small);
    if (U.mono_font) DeleteObject(U.mono_font);
    U.font = ui_font_w(s, 13.5f, FW_NORMAL);
    U.font_bold = ui_font_w(s, 13.f, FW_SEMIBOLD);
    U.font_small = ui_font_w(s, 12.f, FW_NORMAL);
    U.mono_font = CreateFontW(-px(12.5f), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                              FIXED_PITCH | FF_MODERN, mono_font_face());
}

static void panel_rescale(HWND h, UINT dpi, const RECT *sug)
{
    if (!dpi)
        dpi = GetDpiForWindow(h);
    float s = (dpi ? dpi : 96) / 96.f;
    if (s != U.s) {
        panel_make_fonts(s);
        if (U.edit)
            SendMessageW(U.edit, WM_SETFONT, (WPARAM)((U.as_table && U.as_md) ? U.mono_font : U.font), TRUE);
    }
    window_fit_work(h, sug, px(8));
    panel_layout();
    RedrawWindow(h, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE);
}

static LRESULT CALLBACK panel_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_PAINT: panel_paint(h); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_DPICHANGED:
        panel_rescale(h, HIWORD(wp), (const RECT *)lp);
        return 0;
    case WM_DISPLAYCHANGE:
        panel_rescale(h, 0, NULL);
        return 0;
    case WM_DRAWITEM: {
        const DRAWITEMSTRUCT *item = (const DRAWITEMSTRUCT *)lp;
        if (item->CtlType == ODT_BUTTON) {
            draw_panel_btn(item);
            return TRUE;
        }
        break;
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC: {
        bool md_mode = U.as_table && U.as_md && !U.high_contrast;
        SetTextColor((HDC)wp, ui_cref(md_mode ? U.pal.md_ink : U.pal.ink));
        SetBkColor((HDC)wp, ui_cref(md_mode ? U.pal.md_bg : U.pal.well));
        return (LRESULT)(md_mode ? U.md_brush : U.well_brush);
    }
    case WM_NCHITTEST: { /* the empty header or footer moves the panel */
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        RECT rc;
        ScreenToClient(h, &p);
        GetClientRect(h, &rc);
        return (p.y < px(PANEL_HEAD_H) || p.y >= rc.bottom - px(PANEL_FOOT_H)) ? HTCAPTION : HTCLIENT;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == ID_EDIT && HIWORD(wp) == EN_CHANGE) {
            EnableWindow(U.translate, FALSE); /* what is translated is the picture, not what was typed */
        } else if (LOWORD(wp) == TR_SEND && U.picture) { /* the panel becomes the translation, in its place */
            TrPicture *picture = U.picture;
            InterlockedIncrement(&picture->refs);
            ocr_panel_hide(false);
            tr_card_picture(U.owner, U.at, picture);
            tr_picture_release(picture);
        } else if (LOWORD(wp) == ID_COPY) {
            ocr_panel_copy();
        } else if (LOWORD(wp) == ID_TABLE || LOWORD(wp) == ID_MD) {
            if (LOWORD(wp) == ID_TABLE)
                U.as_table = !U.as_table;
            else
                U.as_md = !U.as_md;
            ShowWindow(U.mark, (U.has_table && U.as_table) ? SW_SHOW : SW_HIDE);
            if (U.as_table && U.as_md)
                md_build();
            edit_make();
            panel_layout();
            InvalidateRect(U.table, NULL, FALSE);
            InvalidateRect(U.mark, NULL, FALSE);
        } else if (LOWORD(wp) == ID_CLOSE || LOWORD(wp) == IDCANCEL) {
            ocr_panel_hide(true);
        }
        return 0;
    case WM_DESTROY: /* the capture window took it along */
        tr_picture_release(U.picture); U.picture = NULL;
        img_destroy(&U.canvas);
        U.panel = U.edit = U.copy = U.table = U.mark = U.translate = U.close_btn = U.hover_btn = NULL;
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

/* Beside the selection: to its right, else to its left, else over its right part. As
 * wide as it wants to be where there is room for that, never in the selection's way. */
static void panel_move(void)
{
    const RECT *sel = &U.at;
    MONITORINFO mi = {sizeof mi};
    GetMonitorInfoW(MonitorFromRect(sel, MONITOR_DEFAULTTONEAREST), &mi);
    const RECT *mon = &mi.rcMonitor;
    int head_need = btn_text_w(U.font_bold, T(SC_OCR)) + px(68);
    if (U.has_table)
        head_need += MAXI(px(58), btn_text_w(U.font_small, T(OCR_TABLE)) + px(22)) + px(6) +
                     MAXI(px(76), btn_text_w(U.font_small, L"Markdown") + px(22)) + px(6);
    int foot_need = MAXI(px(84), btn_text_w(U.font_bold, T(OCR_COPY)) + px(28)) +
                    MAXI(px(84), btn_text_w(U.font_small, T(TR_TRANSLATE)) + px(24)) + px(64);
    int gap = px(8), least = MAXI(px(360), MAXI(head_need, foot_need)), pw = MAXI(U.pw, least), x;
    int right = mon->right - gap - (sel->right + gap), left = sel->left - gap - (mon->left + gap);
    if (right >= least) {
        pw = MINI(pw, right);
        x = sel->right + gap;
    } else if (left >= least) {
        pw = MINI(pw, left);
        x = sel->left - gap - pw;
    } else {
        pw = MINI(least, mon->right - mon->left - 2 * gap);
        x = mon->right - gap - pw;
    }
    int ph = CLAMPI(sel->bottom - sel->top, px(240), MAXI(px(240), mon->bottom - mon->top - 2 * gap));
    ph = MINI(ph, mon->bottom - mon->top - 2 * gap);
    int y = CLAMPI(sel->top, mon->top + gap, MAXI(mon->top + gap, mon->bottom - gap - ph));
    SetWindowPos(U.panel, HWND_TOP, x, y, pw, ph, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    panel_layout();
}

void ocr_panel_place(const Wire *w)
{
    RECT sel = w->at;
    POINT mid = {(sel.left + sel.right) / 2, (sel.top + sel.bottom) / 2};
    float s = dpi_scale_at(mid);
    HWND owner = (HWND)(UINT_PTR)w->owner;
    if (U.panel && (U.owner != owner || s != U.s)) {
        DestroyWindow(U.panel); /* another capture window or another scaling: begin again */
        U.panel = U.edit = NULL;
    }
    U.owner = owner, U.at = sel;
    if (!U.panel) {
        WNDCLASSW wc = {0};
        wc.style = CS_DROPSHADOW;
        wc.lpfnWndProc = panel_proc;
        wc.hInstance = GetModuleHandleW(NULL);
        wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
        wc.lpszClassName = PANEL_CLASS;
        RegisterClassW(&wc);
        panel_make_fonts(s);
        U.panel = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_CONTROLPARENT, PANEL_CLASS, L"Mica",
                                  WS_POPUP | WS_CLIPCHILDREN, 0, 0, 0, 0, owner, NULL, wc.hInstance, NULL);
        if (!U.panel)
            return;
        panel_sync_theme();
        U.close_btn = CreateWindowExW(0, L"BUTTON", L"", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0, 0, 0, 0, U.panel,
                                      (HMENU)(INT_PTR)ID_CLOSE, wc.hInstance, NULL);
        U.translate = CreateWindowExW(0, L"BUTTON", T(TR_TRANSLATE), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                      0, 0, 0, 0, U.panel, (HMENU)(INT_PTR)TR_SEND, wc.hInstance, NULL);
        U.copy = CreateWindowExW(0, L"BUTTON", T(OCR_COPY), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                 0, 0, 0, 0, U.panel, (HMENU)(INT_PTR)ID_COPY, wc.hInstance, NULL);
        U.table = CreateWindowExW(0, L"BUTTON", T(OCR_TABLE), WS_CHILD | WS_TABSTOP | BS_OWNERDRAW,
                                  0, 0, 0, 0, U.panel, (HMENU)(INT_PTR)ID_TABLE, wc.hInstance, NULL);
        U.mark = CreateWindowExW(0, L"BUTTON", L"Markdown", WS_CHILD | WS_TABSTOP | BS_OWNERDRAW,
                                 0, 0, 0, 0, U.panel, (HMENU)(INT_PTR)ID_MD, wc.hInstance, NULL);
        hook_panel_btn(U.close_btn, 0);
        hook_panel_btn(U.translate, 1);
        hook_panel_btn(U.copy, 2);
        hook_panel_btn(U.table, 3);
        hook_panel_btn(U.mark, 4);
        U.plain.n = U.tab.n = 0;
        U.has_table = U.as_table = false;
        U.status = NULL;
    }
    bool fresh = !IsWindowVisible(U.panel);
    if (fresh) {
        U.pw = 0;
        panel_sync_theme();
    }
    panel_move();
    if (fresh) { /* empty until this selection's text is here */
        U.plain.n = U.tab.n = 0;
        U.has_table = U.as_table = false;
        ShowWindow(U.table, SW_HIDE);
        ShowWindow(U.mark, SW_HIDE);
        edit_make();
        EnableWindow(U.copy, FALSE);
        EnableWindow(U.translate, FALSE);
        ocr_panel_status(NULL);
    }
    InvalidateRect(U.panel, NULL, FALSE);
    UpdateWindow(U.panel);
}

void ocr_panel_fill(Result *r)
{
    tr_picture_release(U.picture); U.picture = NULL;
    if (r->image.px) U.picture = tr_picture_create(&r->image, &r->layout);
    str_free(&U.plain);
    str_free(&U.tab);
    U.plain = r->plain, U.tab = r->tab;
    memset(&r->plain, 0, sizeof r->plain);
    memset(&r->tab, 0, sizeof r->tab);
    U.has_table = r->table;
    U.as_table = r->table;
    ShowWindow(U.table, r->table ? SW_SHOW : SW_HIDE);
    ShowWindow(U.mark, r->table ? SW_SHOW : SW_HIDE);
    if (r->table && U.as_md)
        md_build();
    edit_make();
    if (!r->good)
        SetWindowTextW(U.edit, r->why); /* the reason, whole: the line at the bottom has no room for it */
    int want = r->table ? MINI(U.table_px + px(38) + GetSystemMetrics(SM_CXVSCROLL) + px(12), px(680)) : 0;
    if (want != U.pw) { /* a table: wide enough for its columns, if the screen has the room */
        U.pw = want;
        panel_move();
    } else {
        panel_layout();
    }
    EnableWindow(U.copy, U.plain.n > 0);
    EnableWindow(U.translate, U.plain.n > 0 && U.picture);
    ocr_panel_status(!r->good ? T(OCR_FAILED) : U.plain.n ? NULL : T(OCR_NONE));
    InvalidateRect(U.panel, NULL, FALSE);
}
