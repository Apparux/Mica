/* Native helper window for text translation; workers never access controls or their lifetime. */
#include "translate/translate.h"
#include "translate/translate_offline.h"
#include "settings/settings.h"
#include "core/lang.h"
#include "image/image.h"
#include "core/config.h"
#include "shared/draw/draw.h"
#include "ui/ui_chrome.h"
#include "ui/ui_dropdown.h"
#include "resource.h"
#include <dwmapi.h>
#include <math.h>
#include <windowsx.h>

#define TR_DONE (WM_APP + 70)
#define TR_COMBO_COVER 1

typedef struct {
    uint32_t paper, card, line, field, field_hover, field_down;
    uint32_t ink, muted, accent, accent_hover, accent_down, on_accent, selected, ok, error;
} TrPal;

static const TrPal kTrLight = {
    .paper = 0xF5F5F7, .card = 0xFFFFFF, .line = 0xE5E5EA,
    .field = 0xF2F2F7, .field_hover = 0xE5E7EB, .field_down = 0xD1D5DB,
    .ink = 0x0F172A, .muted = 0x6E6E73,
    .accent = 0x2563EB, .accent_hover = 0x1D4ED8, .accent_down = 0x1E40AF, .on_accent = 0xFFFFFF,
    .selected = 0xEFF6FF, .ok = 0x16A34A, .error = 0xEF4444,
};

static const TrPal kTrDark = {
    .paper = 0x1C1C1E, .card = 0x2C2C2E, .line = 0x3A3A3C,
    .field = 0x3A3A3C, .field_hover = 0x48484A, .field_down = 0x545458,
    .ink = 0xF5F5F7, .muted = 0x98989D,
    .accent = 0x3B82F6, .accent_hover = 0x60A5FA, .accent_down = 0x2563EB, .on_accent = 0xFFFFFF,
    .selected = 0x1E3A5F, .ok = 0x22C55E, .error = 0xF87171,
};

typedef struct Job {
    HWND window;
    HANDLE cancel;
    TrService service;
    WCHAR *text, source[32], target[32];
    TrResult result;
    bool install;
} Job;

typedef struct View {
    struct View *next;
    HWND hwnd, hover;
    HFONT font, font_bold, font_small;
    HBRUSH paper_brush, card_brush;
    TrPal pal;
    bool dark, high;
    float scale;
    bool loading;
    int selected, status_kind, retry_id;
    Job *job;
    TrService service;
    RECT cards[3], hairlines[3];
    HWND btn_hwnd[6], combo_hwnd[3], cover_hwnd[3];
    WNDPROC btn_proc[6], combo_proc[3], cover_proc[3];
} View;

static HWND hub;
static View *views;
static int jobs;
const WCHAR *const tr_codes[TR_CODES] = {L"auto", L"zh-CN", L"zh-TW", L"en", L"ja", L"ko", L"fr", L"de", L"es", L"ru"};
#define codes tr_codes
const WCHAR *tr_code_name(int i) { return i == 0 ? T(TR_AUTO) : i <= 8 ? lang_name(i - 1) : L"Русский"; }
int tr_code_index(const WCHAR *code)
{
    for (int i = 0; i < TR_CODES; i++)
        if (arg_eq(tr_codes[i], code))
            return i;
    return 0;
}

static int dp(View *v, int n) { return (int)lroundf((float)n * v->scale); }
static HWND ctl(View *v, int id) { return GetDlgItem(v->hwnd, id); }

static void text_set(View *v, int id, const WCHAR *text) { SetWindowTextW(ctl(v, id), text); }
static void status_set(View *v, const WCHAR *text, int kind)
{
    v->status_kind = kind;
    text_set(v, TR_STATUS_TEXT, text);
    InvalidateRect(ctl(v, TR_STATUS_TEXT), NULL, TRUE);
}
static WCHAR *text_get(View *v, int id)
{
    int n = GetWindowTextLengthW(ctl(v, id));
    WCHAR *s = mem_alloc(((size_t)n + 1) * sizeof(WCHAR));
    if (s) GetWindowTextW(ctl(v, id), s, n + 1);
    return s;
}

static int measure_w(View *v, HFONT font, const WCHAR *text)
{
    HDC dc = GetDC(v->hwnd);
    if (!dc) return dp(v, 100);
    HGDIOBJ old = SelectObject(dc, font);
    SIZE sz = {0, 0};
    GetTextExtentPoint32W(dc, text, lstrlenW(text), &sz);
    SelectObject(dc, old);
    ReleaseDC(v->hwnd, dc);
    return sz.cx;
}

static void sync_theme(View *v)
{
    Config cfg;
    config_load(&cfg);
    HIGHCONTRASTW hc = {sizeof hc};
    v->high = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof hc, &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON) != 0;
    v->dark = !v->high && theme_is_dark(cfg.theme);
    if (v->high) {
        v->pal = (TrPal){
            .paper = ui_sys_rgb(COLOR_WINDOW), .card = ui_sys_rgb(COLOR_WINDOW), .line = ui_sys_rgb(COLOR_WINDOWTEXT),
            .field = ui_sys_rgb(COLOR_BTNFACE), .field_hover = ui_sys_rgb(COLOR_HIGHLIGHT),
            .field_down = ui_sys_rgb(COLOR_HIGHLIGHT), .ink = ui_sys_rgb(COLOR_WINDOWTEXT),
            .muted = ui_sys_rgb(COLOR_GRAYTEXT), .accent = ui_sys_rgb(COLOR_HIGHLIGHT),
            .accent_hover = ui_sys_rgb(COLOR_HIGHLIGHT), .accent_down = ui_sys_rgb(COLOR_HIGHLIGHT),
            .on_accent = ui_sys_rgb(COLOR_HIGHLIGHTTEXT), .selected = ui_sys_rgb(COLOR_HIGHLIGHT),
            .ok = ui_sys_rgb(COLOR_HIGHLIGHT), .error = ui_sys_rgb(COLOR_HIGHLIGHT),
        };
    } else {
        v->pal = v->dark ? kTrDark : kTrLight;
    }
    if (v->paper_brush) DeleteObject(v->paper_brush);
    if (v->card_brush) DeleteObject(v->card_brush);
    v->paper_brush = CreateSolidBrush(ui_cref(v->pal.paper));
    v->card_brush = CreateSolidBrush(ui_cref(v->pal.card));
    BOOL use_dark = v->dark;
    DwmSetWindowAttribute(v->hwnd, 20, &use_dark, sizeof use_dark);
    COLORREF cap = v->high ? 0xFFFFFFFF : ui_cref(v->pal.paper);
    DwmSetWindowAttribute(v->hwnd, 35, &cap, sizeof cap);
    if (ctl(v, TR_INPUT)) ui_apply_edit_theme(ctl(v, TR_INPUT), v->dark, v->high);
    if (ctl(v, TR_OUTPUT)) ui_apply_edit_theme(ctl(v, TR_OUTPUT), v->dark, v->high);
}

static LRESULT CALLBACK tr_btn_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    View *v = (View *)GetWindowLongPtrW(GetParent(h), GWLP_USERDATA);
    WNDPROC base = NULL;
    if (v)
        for (int i = 0; i < COUNTOF(v->btn_hwnd); i++)
            if (v->btn_hwnd[i] == h) { base = v->btn_proc[i]; break; }
    if (m == WM_SETCURSOR && IsWindowEnabled(h)) {
        SetCursor(LoadCursorW(NULL, IDC_HAND));
        return TRUE;
    }
    if (v && m == WM_MOUSEMOVE && v->hover != h) {
        HWND prev = v->hover;
        v->hover = h;
        TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
        if (prev) InvalidateRect(prev, NULL, FALSE);
        InvalidateRect(h, NULL, FALSE);
    } else if (v && m == WM_MOUSELEAVE && v->hover == h) {
        v->hover = NULL;
        InvalidateRect(h, NULL, FALSE);
    } else if (m == WM_NCDESTROY && v) {
        if (v->hover == h) v->hover = NULL;
        for (int i = 0; i < COUNTOF(v->btn_hwnd); i++)
            if (v->btn_hwnd[i] == h) { v->btn_hwnd[i] = NULL; v->btn_proc[i] = NULL; }
    }
    LRESULT res = base ? CallWindowProcW(base, h, m, wp, lp) : DefWindowProcW(h, m, wp, lp);
    if (m == WM_ENABLE || m == WM_SETTEXT || m == WM_SETFOCUS || m == WM_KILLFOCUS || m == BM_SETSTATE)
        if (IsWindow(h))
            InvalidateRect(h, NULL, FALSE);
    return res;
}

static void fit_combo_cover(HWND cb, HWND cover)
{
    RECT r;
    if (cb && cover && GetClientRect(cb, &r))
        SetWindowPos(cover, HWND_TOP, 0, 0, r.right, r.bottom, SWP_NOACTIVATE);
}

static void tr_dropdown_theme(View *v, UiDropdownTheme *out)
{
    const TrPal *p = &v->pal;
    memset(out, 0, sizeof *out);
    out->bg = ui_cref(p->card);
    out->border = ui_cref(v->high ? p->ink : p->line);
    out->ink = ui_cref(p->ink);
    out->muted = ui_cref(p->muted);
    out->hover_bg = ui_cref(v->high ? p->selected : p->field);
    out->hover_fg = ui_cref(v->high ? p->on_accent : p->ink);
    out->sel_bg = ui_cref(p->selected);
    out->sel_fg = ui_cref(v->high ? p->on_accent : (v->dark ? p->accent_hover : p->accent));
    out->check_fg = ui_cref(v->high ? p->on_accent : (v->dark ? p->accent_hover : p->accent));
    out->sep = ui_cref(v->high ? p->ink : p->line);
    out->thumb = ui_cref(v->high ? p->ink : ui_mix_rgb(p->card, p->ink, v->dark ? 0.35f : 0.28f));
    out->font = v->font;
    out->sep_after = -1;
    out->dark = v->dark;
    out->high = v->high;
    out->topmost = false;
}

static LRESULT CALLBACK tr_cover_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    HWND cb = GetParent(h);
    View *v = (View *)GetWindowLongPtrW(GetParent(cb), GWLP_USERDATA);
    WNDPROC base = NULL;
    if (v)
        for (int i = 0; i < COUNTOF(v->cover_hwnd); i++)
            if (v->cover_hwnd[i] == h) { base = v->cover_proc[i]; break; }
    if (m == WM_NCHITTEST)
        return HTTRANSPARENT;
    if (m == WM_ERASEBKGND)
        return 1;
    if (m == WM_PAINT && v) {
        PAINTSTRUCT ps;
        HDC win = BeginPaint(h, &ps);
        RECT r;
        GetClientRect(cb, &r);
        int w = r.right, ht = r.bottom;
        if (w > 0 && ht > 0) {
            Img im = {0};
            if (img_create(&im, w, ht)) {
                Surf s = surf_img(&im, 0, 0);
                const TrPal *p = &v->pal;
                bool enabled = IsWindowEnabled(cb);
                bool open = ui_dropdown_is_open(cb);
                bool hot = enabled && (v->hover == cb || open);
                uint32_t face = (hot && !open) ? p->field_hover : p->field;
                uint32_t border = open ? (v->high ? p->ink : p->accent) : (v->high ? p->ink : p->line);
                float bw = (open || v->high || !v->dark) ? 1.f : 0.f;
                d_fill(&s, (RECT){0, 0, w, ht}, p->card);
                ui_round_box(&s, (RECT){0, 0, w, ht}, (float)dp(v, 7), bw, face, border);
                WCHAR txt[256];
                GetWindowTextW(cb, txt, COUNTOF(txt));
                HGDIOBJ old = SelectObject(im.dc, v->font);
                SetBkMode(im.dc, TRANSPARENT);
                SetTextColor(im.dc, ui_cref(enabled ? p->ink : p->muted));
                RECT tr = {dp(v, 10), 0, MAXI(dp(v, 11), w - dp(v, 24)), ht};
                DrawTextW(im.dc, txt, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
                SelectObject(im.dc, old);
                float cx = (float)(w - dp(v, 13)), cy = (float)ht * 0.5f, d = (float)dp(v, 3);
                float lw = fmaxf(1.2f, 1.3f * v->scale);
                uint32_t cc = open ? (v->high ? p->ink : p->accent) : (enabled ? p->muted : p->line);
                if (open) {
                    d_line(&s, cx - d, cy + d * 0.5f, cx, cy - d * 0.5f, lw, cc, 255);
                    d_line(&s, cx, cy - d * 0.5f, cx + d, cy + d * 0.5f, lw, cc, 255);
                } else {
                    d_line(&s, cx - d, cy - d * 0.5f, cx, cy + d * 0.5f, lw, cc, 255);
                    d_line(&s, cx, cy + d * 0.5f, cx + d, cy - d * 0.5f, lw, cc, 255);
                }
                if (GetFocus() == cb && !open)
                    ui_round_stroke(&s, (RECT){1, 1, w - 1, ht - 1}, (float)dp(v, 6), 1.5f, p->accent);
                GdiFlush();
                BitBlt(win, 0, 0, w, ht, im.dc, 0, 0, SRCCOPY);
                img_destroy(&im);
            }
        }
        EndPaint(h, &ps);
        return 0;
    }
    if (m == WM_NCDESTROY && v) {
        for (int i = 0; i < COUNTOF(v->cover_hwnd); i++)
            if (v->cover_hwnd[i] == h) { v->cover_hwnd[i] = NULL; v->cover_proc[i] = NULL; }
    }
    return base ? CallWindowProcW(base, h, m, wp, lp) : DefWindowProcW(h, m, wp, lp);
}

static LRESULT CALLBACK tr_combo_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    View *v = (View *)GetWindowLongPtrW(GetParent(h), GWLP_USERDATA);
    WNDPROC base = NULL;
    if (v)
        for (int i = 0; i < COUNTOF(v->combo_hwnd); i++)
            if (v->combo_hwnd[i] == h) { base = v->combo_proc[i]; break; }
    HWND cover = GetDlgItem(h, TR_COMBO_COVER);
    if (m == WM_ERASEBKGND)
        return 1;
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        BeginPaint(h, &ps);
        EndPaint(h, &ps);
        if (cover) InvalidateRect(cover, NULL, FALSE);
        return 0;
    }
    if (m == WM_SETCURSOR && IsWindowEnabled(h)) {
        SetCursor(LoadCursorW(NULL, IDC_HAND));
        return TRUE;
    }
    if (v && m == WM_MOUSEMOVE && v->hover != h) {
        HWND prev = v->hover;
        v->hover = h;
        TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
        if (prev) InvalidateRect(prev, NULL, FALSE);
        if (cover) InvalidateRect(cover, NULL, FALSE);
    } else if (v && m == WM_MOUSELEAVE && v->hover == h) {
        v->hover = NULL;
        if (cover) InvalidateRect(cover, NULL, FALSE);
    } else if (m == WM_NCDESTROY && v) {
        if (v->hover == h) v->hover = NULL;
        if (ui_dropdown_is_open(h))
            ui_dropdown_close();
        for (int i = 0; i < COUNTOF(v->combo_hwnd); i++)
            if (v->combo_hwnd[i] == h) { v->combo_hwnd[i] = NULL; v->combo_proc[i] = NULL; }
    }
    if (m == WM_LBUTTONDOWN || m == WM_LBUTTONDBLCLK) {
        SetFocus(h);
        if (v && IsWindowEnabled(h)) {
            UiDropdownTheme theme;
            tr_dropdown_theme(v, &theme);
            ui_dropdown_open(h, &theme);
        }
        return 0;
    }
    if (m == CB_SHOWDROPDOWN) {
        if (wp) {
            if (v && IsWindowEnabled(h)) {
                UiDropdownTheme theme;
                tr_dropdown_theme(v, &theme);
                ui_dropdown_open(h, &theme);
            }
        } else if (ui_dropdown_is_open(h)) {
            ui_dropdown_close();
        }
        return TRUE;
    }
    if (m == CB_GETDROPPEDSTATE)
        return ui_dropdown_is_open(h) ? TRUE : FALSE;
    if (m == WM_KEYDOWN && (wp == VK_F4 || wp == VK_SPACE) && !(lp & (1L << 30)) && v && IsWindowEnabled(h)) {
        UiDropdownTheme theme;
        tr_dropdown_theme(v, &theme);
        ui_dropdown_open(h, &theme);
        return 0;
    }
    if (m == WM_SYSKEYDOWN && (wp == VK_DOWN || wp == VK_UP) &&
        ((lp & (1L << 29)) != 0 || GetKeyState(VK_MENU) < 0) && v && IsWindowEnabled(h)) {
        UiDropdownTheme theme;
        tr_dropdown_theme(v, &theme);
        ui_dropdown_open(h, &theme);
        return 0;
    }
    LRESULT res = base ? CallWindowProcW(base, h, m, wp, lp) : DefWindowProcW(h, m, wp, lp);
    if (m == WM_SIZE && cover)
        fit_combo_cover(h, cover);
    if (cover && (m == CB_SETCURSEL || m == WM_SETFOCUS || m == WM_KILLFOCUS || m == WM_ENABLE ||
                  m == CB_SHOWDROPDOWN || m == WM_KEYUP || m == WM_LBUTTONUP || m == WM_SETFONT))
        InvalidateRect(cover, NULL, FALSE);
    return res;
}

static HWND control(View *v, int id, const WCHAR *cls, const WCHAR *text, DWORD style)
{
    HWND h = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0,
                             v->hwnd, (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);
    SendMessageW(h, WM_SETFONT, (WPARAM)v->font, FALSE);
    return h;
}
static void button(View *v, int id, const WCHAR *text)
{
    HWND h = control(v, id, L"BUTTON", text, WS_TABSTOP | BS_OWNERDRAW);
    if (h)
        for (int i = 0; i < COUNTOF(v->btn_hwnd); i++)
            if (!v->btn_hwnd[i]) {
                v->btn_hwnd[i] = h;
                v->btn_proc[i] = (WNDPROC)SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)tr_btn_proc);
                break;
            }
}
static void edit(View *v, int id, bool multi, int limit)
{
    HWND h = control(v, id, L"EDIT", L"", WS_TABSTOP | (multi ? ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL : ES_AUTOHSCROLL));
    SendMessageW(h, EM_SETLIMITTEXT, limit, 0);
    SendMessageW(h, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
    ui_apply_edit_theme(h, v->dark, v->high);
}
static void combo(View *v, int id)
{
    HWND h = control(v, id, L"COMBOBOX", L"", WS_TABSTOP | WS_CLIPCHILDREN | CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL);
    if (h) {
        for (int i = 0; i < COUNTOF(v->combo_hwnd); i++)
            if (!v->combo_hwnd[i]) {
                v->combo_hwnd[i] = h;
                v->combo_proc[i] = (WNDPROC)SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)tr_combo_proc);
                HWND cover = CreateWindowW(L"STATIC", NULL, WS_CHILD | WS_VISIBLE | WS_DISABLED, 0, 0, 0, 0,
                                           h, (HMENU)(INT_PTR)TR_COMBO_COVER, GetModuleHandleW(NULL), NULL);
                if (cover) {
                    v->cover_hwnd[i] = cover;
                    v->cover_proc[i] = (WNDPROC)SetWindowLongPtrW(cover, GWLP_WNDPROC, (LONG_PTR)tr_cover_proc);
                    fit_combo_cover(h, cover);
                }
                break;
            }
    }
}
static void label(View *v, int id, const WCHAR *text) { control(v, id, L"STATIC", text, SS_LEFT | SS_NOPREFIX); }
static void move(View *v, int id, int x, int y, int w, int h)
{
    MoveWindow(ctl(v, id), dp(v, x), dp(v, y), dp(v, MAXI(1, w)), dp(v, MAXI(1, h)), TRUE);
}
static void new_font(View *v)
{
    if (v->font) DeleteObject(v->font);
    if (v->font_bold) DeleteObject(v->font_bold);
    if (v->font_small) DeleteObject(v->font_small);
    v->font = CreateFontW(-dp(v, 14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                          OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, ui_font_face());
    v->font_bold = CreateFontW(-dp(v, 13), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, ui_font_face());
    v->font_small = CreateFontW(-dp(v, 12), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, ui_font_face());
    for (HWND h = GetWindow(v->hwnd, GW_CHILD); h; h = GetWindow(h, GW_HWNDNEXT)) {
        int id = GetDlgCtrlID(h);
        HFONT f = (id == TR_LABEL + 1 || id == TR_LABEL + 2 || id == TR_SEND) ? v->font_bold
                : (id == TR_LABEL || id == TR_STATUS_TEXT || id == TR_RETRY) ? v->font_small : v->font;
        SendMessageW(h, WM_SETFONT, (WPARAM)f, TRUE);
    }
    int cids[3] = {TR_SERVICE, TR_SOURCE, TR_TARGET};
    for (int i = 0; i < 3; i++) {
        HWND cb = ctl(v, cids[i]);
        if (cb) {
            SendMessageW(cb, CB_SETITEMHEIGHT, 0, dp(v, 28));
            SendMessageW(cb, CB_SETITEMHEIGHT, (WPARAM)-1, dp(v, 24));
        }
    }
}

static void layout(View *v)
{
    if (!v->font) return;
    RECT rc; GetClientRect(v->hwnd, &rc);
    int w = MAXI(320, (int)lroundf((float)rc.right / v->scale));
    int h = MAXI(260, (int)lroundf((float)rc.bottom / v->scale));
    int m = 16, g = 12, p = 14;
    bool offline = v->service.type == TR_OFFLINE;

    /* Top config card */
    int c0_top = m, c0_bot = m + 124;
    v->cards[0] = (RECT){dp(v, m), dp(v, c0_top), dp(v, w - m), dp(v, c0_bot)};
    move(v, TR_LABEL, m + p, c0_top + 10, w - 2 * m - 2 * p, 20);

    int manage_w = CLAMPI((int)lroundf((float)measure_w(v, v->font, T(TR_SERVICES_LABEL)) / v->scale) + 28, 120, 220);
    int get_w = CLAMPI((int)lroundf((float)measure_w(v, v->font, T(TR_OFFLINE_GET)) / v->scale) + 28, 130, 230);
    int svc_w = w - 2 * m - 2 * p - manage_w - 8 - (offline ? get_w + 8 : 0);
    move(v, TR_SERVICE, m + p, c0_top + 36, MAXI(120, svc_w), 240);
    move(v, TR_OFFLINE_GET, w - m - p - manage_w - 8 - get_w, c0_top + 36, get_w, 30);
    move(v, TR_MANAGE, w - m - p - manage_w, c0_top + 36, manage_w, 30);
    ShowWindow(ctl(v, TR_OFFLINE_GET), offline ? SW_SHOW : SW_HIDE);

    v->hairlines[0] = (RECT){dp(v, m + p), dp(v, c0_top + 76), dp(v, w - m - p), dp(v, c0_top + 76) + 1};
    int swap_w = 46, lang_w = (w - 2 * m - 2 * p - swap_w - 16) / 2;
    move(v, TR_SOURCE, m + p, c0_top + 85, lang_w, 240);
    move(v, TR_SWAP, m + p + lang_w + 8, c0_top + 85, swap_w, 30);
    move(v, TR_TARGET, w - m - p - lang_w, c0_top + 85, lang_w, 240);

    /* Dual Original | Translation cards */
    int c1_top = c0_bot + g, c1_bot = h - 86;
    int col_w = (w - 2 * m - g) / 2;
    v->cards[1] = (RECT){dp(v, m), dp(v, c1_top), dp(v, m + col_w), dp(v, c1_bot)};
    v->cards[2] = (RECT){dp(v, m + col_w + g), dp(v, c1_top), dp(v, w - m), dp(v, c1_bot)};
    move(v, TR_LABEL + 1, m + p, c1_top + 10, col_w - 2 * p, 20);
    move(v, TR_LABEL + 2, m + col_w + g + p, c1_top + 10, col_w - 2 * p, 20);
    v->hairlines[1] = (RECT){dp(v, m + p), dp(v, c1_top + 36), dp(v, m + col_w - p), dp(v, c1_top + 36) + 1};
    v->hairlines[2] = (RECT){dp(v, m + col_w + g + p), dp(v, c1_top + 36), dp(v, w - m - p), dp(v, c1_top + 36) + 1};
    int edit_top = c1_top + 44, edit_h = MAXI(60, c1_bot - edit_top - 10);
    move(v, TR_INPUT, m + p, edit_top, col_w - 2 * p, edit_h);
    move(v, TR_OUTPUT, m + col_w + g + p, edit_top, col_w - 2 * p, edit_h);

    /* Status & footer buttons */
    int send_w = CLAMPI((int)lroundf((float)measure_w(v, v->font_bold, T(TR_TRANSLATE)) / v->scale) + 40, 140, 220);
    int copy_w = CLAMPI((int)lroundf((float)measure_w(v, v->font, T(TR_COPY_RESULT)) / v->scale) + 40, 160, 260);
    HWND retry_btn = ctl(v, TR_RETRY);
    if (v->retry_id >= 0 && retry_btn) {
        WCHAR rtxt[64];
        GetWindowTextW(retry_btn, rtxt, COUNTOF(rtxt));
        int rw = CLAMPI((int)lroundf((float)measure_w(v, v->font_small, rtxt) / v->scale) + 24, 96, 220);
        move(v, TR_STATUS_TEXT, m + 2, h - 76, MAXI(80, w - 2 * m - 4 - rw - 10), 22);
        move(v, TR_RETRY, w - m - rw, h - 79, rw, 26);
        ShowWindow(retry_btn, SW_SHOW);
    } else {
        if (retry_btn) ShowWindow(retry_btn, SW_HIDE);
        move(v, TR_STATUS_TEXT, m + 2, h - 76, w - 2 * m - 4, 22);
    }
    move(v, TR_SEND, m, h - 46, send_w, 32);
    move(v, TR_COPY, w - m - copy_w, h - 46, copy_w, 32);

    for (int i = 0; i < COUNTOF(v->combo_hwnd); i++)
        fit_combo_cover(v->combo_hwnd[i], v->cover_hwnd[i]);
    InvalidateRect(v->hwnd, NULL, FALSE);
}

static void paint_bg(View *v, HDC win)
{
    RECT rc; GetClientRect(v->hwnd, &rc);
    if (rc.right <= 0 || rc.bottom <= 0) return;
    Img im = {0};
    if (!img_create(&im, rc.right, rc.bottom)) {
        FillRect(win, &rc, v->paper_brush);
        return;
    }
    Surf s = surf_img(&im, 0, 0);
    const TrPal *p = &v->pal;
    d_fill(&s, rc, p->paper);
    float rad = (float)dp(v, 11);
    for (int i = 0; i < 3; i++)
        ui_round_box(&s, v->cards[i], rad, 1.f, p->card, p->line);
    for (int i = 0; i < 3; i++)
        d_fill(&s, v->hairlines[i], p->line);
    GdiFlush();
    BitBlt(win, 0, 0, rc.right, rc.bottom, im.dc, 0, 0, SRCCOPY);
    img_destroy(&im);
}

static void draw_btn(View *v, const DRAWITEMSTRUCT *item)
{
    HWND h = item->hwndItem;
    int id = (int)item->CtlID;
    RECT r = item->rcItem;
    int w = r.right - r.left, ht = r.bottom - r.top;
    if (w <= 0 || ht <= 0) return;
    Img im = {0};
    if (!img_create(&im, w, ht)) return;
    Surf s = surf_img(&im, 0, 0);
    const TrPal *p = &v->pal;
    uint32_t ground = (id == TR_SEND || id == TR_COPY || id == TR_RETRY) ? p->paper : p->card;
    d_fill(&s, (RECT){0, 0, w, ht}, ground);

    bool enabled = !(item->itemState & ODS_DISABLED);
    bool pressed = (item->itemState & ODS_SELECTED) != 0;
    bool hot = v->hover == h && enabled;
    bool focus = (item->itemState & ODS_FOCUS) && !(item->itemState & ODS_NOFOCUSRECT);
    bool primary = (id == TR_SEND);

    if (primary) {
        uint32_t bg = !enabled ? p->field : pressed ? p->accent_down : hot ? p->accent_hover : p->accent;
        ui_round_box(&s, (RECT){0, 0, w, ht}, (float)dp(v, 8), v->high ? 1.f : 0.f, bg, p->ink);
    } else if (id == TR_RETRY) {
        uint32_t bg = v->high ? (pressed ? p->field_down : hot ? p->field_hover : p->field)
                              : (pressed ? p->field_down : hot ? p->field_hover : p->selected);
        ui_round_box(&s, (RECT){0, 0, w, ht}, (float)dp(v, 7), 1.f, bg, v->high ? p->ink : p->accent);
    } else {
        uint32_t base_bg = (id == TR_COPY) ? p->card : p->field;
        uint32_t bg = !enabled ? base_bg : pressed ? p->field_down : hot ? p->field_hover : base_bg;
        ui_round_box(&s, (RECT){0, 0, w, ht}, (float)dp(v, 8), (v->high || !v->dark || id == TR_COPY) ? 1.f : 0.f,
                     bg, p->line);
    }

    if (id == TR_SWAP) {
        float mx = w * 0.5f, my = ht * 0.5f, a = (float)dp(v, 6), lw = fmaxf(1.2f, 1.4f * v->scale);
        uint32_t fg = enabled ? p->ink : p->muted;
        d_line(&s, mx - a, my - a * .45f, mx + a, my - a * .45f, lw, fg, 255);
        d_line(&s, mx + a, my - a * .45f, mx + a * .4f, my - a, lw, fg, 255);
        d_line(&s, mx + a, my + a * .45f, mx - a, my + a * .45f, lw, fg, 255);
        d_line(&s, mx - a, my + a * .45f, mx - a * .4f, my + a, lw, fg, 255);
    } else {
        WCHAR txt[128];
        GetWindowTextW(h, txt, COUNTOF(txt));
        HGDIOBJ old = SelectObject(im.dc, primary ? v->font_bold : id == TR_RETRY ? v->font_small : v->font);
        SetBkMode(im.dc, TRANSPARENT);
        uint32_t fg = primary ? (enabled ? p->on_accent : p->muted)
                    : id == TR_RETRY ? (v->high ? ((hot || pressed) ? p->on_accent : p->ink)
                                                : (v->dark ? p->accent_hover : p->accent))
                    : (enabled ? p->ink : p->muted);
        SetTextColor(im.dc, ui_cref(fg));
        RECT tr = {dp(v, 8), 0, w - dp(v, 8), ht};
        DrawTextW(im.dc, txt, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(im.dc, old);
    }
    if (focus) {
        if (primary && enabled)
            ui_round_stroke(&s, (RECT){2, 2, w - 2, ht - 2}, (float)dp(v, 6), 1.5f, p->on_accent);
        else
            ui_round_stroke(&s, (RECT){1, 1, w - 1, ht - 1}, (float)dp(v, 7), 1.5f, p->accent);
    }
    GdiFlush();
    BitBlt(item->hDC, 0, 0, w, ht, im.dc, 0, 0, SRCCOPY);
    img_destroy(&im);
}

static void draw_combo_row(View *v, const DRAWITEMSTRUCT *item)
{
    if ((int)item->itemID < 0) return;
    const TrPal *p = &v->pal;
    bool selected = (item->itemState & ODS_SELECTED) != 0;
    bool enabled = IsWindowEnabled(item->hwndItem);
    uint32_t bg = selected ? p->selected : p->card;
    uint32_t fg = !enabled ? p->muted : (selected && v->high) ? p->on_accent : p->ink;
    HBRUSH br = CreateSolidBrush(ui_cref(bg));
    FillRect(item->hDC, &item->rcItem, br);
    DeleteObject(br);
    int len = (int)SendMessageW(item->hwndItem, CB_GETLBTEXTLEN, item->itemID, 0);
    WCHAR txt[256];
    if (len >= 0 && len < COUNTOF(txt)) {
        SendMessageW(item->hwndItem, CB_GETLBTEXT, item->itemID, (LPARAM)txt);
        HGDIOBJ old = SelectObject(item->hDC, v->font);
        SetBkMode(item->hDC, TRANSPARENT);
        SetTextColor(item->hDC, ui_cref(fg));
        RECT tr = item->rcItem;
        tr.left += dp(v, 10); tr.right -= dp(v, 8);
        DrawTextW(item->hDC, txt, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(item->hDC, old);
    }
}

static void cancel(View *v)
{
    if (v->job) { SetEvent(v->job->cancel); v->job = NULL; }
    text_set(v, TR_SEND, T(TR_TRANSLATE));
}
static void changed(View *v)
{
    if (v->loading) return;
    cancel(v); text_set(v, TR_OUTPUT, L"");
    if (v->retry_id >= 0) { v->retry_id = -1; layout(v); }
    Str status = {0};
    int src = (int)SendMessageW(ctl(v, TR_SOURCE), CB_GETCURSEL, 0, 0);
    int dst = (int)SendMessageW(ctl(v, TR_TARGET), CB_GETCURSEL, 0, 0) + 1;
    if (src == 0 && dst >= 1 && dst < COUNTOF(codes)) {
        WCHAR sample[512] = {0};
        GetWindowTextW(ctl(v, TR_INPUT), sample, COUNTOF(sample));
        WCHAR eff_src[32], eff_dst[32];
        const WCHAR *det = NULL;
        bool flipped = false;
        tr_resolve_languages(sample, L"auto", codes[dst], true, eff_src, eff_dst, &det, &flipped);
        if (det)
            str_addf(&status, L"%s \x00B7 %s \x2192 %s", T(TR_READY),
                     tr_code_name(tr_code_index(det)), tr_code_name(tr_code_index(eff_dst)));
    }
    status_set(v, status.p ? status.p : T(TR_READY), 0);
    str_free(&status);
    EnableWindow(ctl(v, TR_COPY), FALSE);
}
static int selected_service(View *v)
{
    LRESULT i = SendMessageW(ctl(v, TR_SERVICE), CB_GETCURSEL, 0, 0);
    return i == CB_ERR ? -1 : (int)SendMessageW(ctl(v, TR_SERVICE), CB_GETITEMDATA, i, 0);
}
static void remember(View *v)
{
    int id = selected_service(v);
    int src = (int)SendMessageW(ctl(v, TR_SOURCE), CB_GETCURSEL, 0, 0);
    int dst = (int)SendMessageW(ctl(v, TR_TARGET), CB_GETCURSEL, 0, 0) + 1;
    if (id < 0 || src < 0 || dst < 1) return;
    WCHAR source[32], target[32];
    lstrcpyW(source, codes[src]); lstrcpyW(target, codes[dst]);
    if (!tr_preferences(&id, source, target, true)) status_set(v, T(SETTINGS_SAVE_FAILED), 2);
}
static void services(View *v, int id)
{
    v->loading = true;
    SendMessageW(ctl(v, TR_SERVICE), CB_RESETCONTENT, 0, 0);
    int ids[TR_LAST_ID + 1];
    int n = tr_service_order(ids, COUNTOF(ids));
    TrService *s = mem_alloc(sizeof *s);
    if (s) for (int j = 0; j < n; j++) {
        int k = ids[j];
        if (tr_load(k, s)) {
            LRESULT i = SendMessageW(ctl(v, TR_SERVICE), CB_ADDSTRING, 0, (LPARAM)s->name);
            SendMessageW(ctl(v, TR_SERVICE), CB_SETITEMDATA, i, k);
            if (k == id) SendMessageW(ctl(v, TR_SERVICE), CB_SETCURSEL, i, 0);
        }
    }
    mem_free(s); v->selected = id;
    if (!tr_load(id, &v->service)) { memset(&v->service, 0, sizeof v->service); v->service.id = -1; }
    v->loading = false;
    HWND cover = GetDlgItem(ctl(v, TR_SERVICE), TR_COMBO_COVER);
    if (cover) InvalidateRect(cover, NULL, FALSE);
}
static DWORD WINAPI worker(void *arg)
{
    Job *j = arg;
    if (j->install) tr_offline_install(j->source, j->target, j->cancel, &j->result);
    else tr_run(&j->service, j->text, j->source, j->target, j->cancel, &j->result);
    PostMessageW(hub, TR_DONE, 0, (LPARAM)j);
    return 0;
}
static void start_request(View *v, bool install)
{
    if (v->job) { cancel(v); status_set(v, T(TR_CANCELLED), 0); return; }
    if (v->retry_id >= 0) { v->retry_id = -1; layout(v); }
    Job *j = mem_alloc(sizeof *j); if (!j) return;
    j->install = install;
    bool ok = tr_load(selected_service(v), &j->service);
    if (!ok) { status_set(v, T(TR_CONFIG_ERROR), 2); mem_free(j); return; }
    if (memcmp(&j->service, &v->service, sizeof j->service)) {
        services(v, selected_service(v)); changed(v);
        status_set(v, T(TR_CONFIG_CHANGED), 2); mem_free(j); return;
    }
    j->text = text_get(v, TR_INPUT);
    int source = (int)SendMessageW(ctl(v, TR_SOURCE), CB_GETCURSEL, 0, 0);
    int target = (int)SendMessageW(ctl(v, TR_TARGET), CB_GETCURSEL, 0, 0) + 1;
    if (source < 0 || source >= COUNTOF(codes) || target < 1 || target >= COUNTOF(codes)) ok = false;
    else {
        lstrcpyW(j->source, codes[source]); lstrcpyW(j->target, codes[target]);
        int id = selected_service(v);
        if (!tr_preferences(&id, j->source, j->target, true)) status_set(v, T(SETTINGS_SAVE_FAILED), 2);
        if (install && arg_eq(j->source, L"auto") && j->text && *j->text) {
            WCHAR eff_src[32], eff_dst[32];
            tr_resolve_languages(j->text, j->source, j->target, true, eff_src, eff_dst, NULL, NULL);
            lstrcpyW(j->source, eff_src);
            lstrcpyW(j->target, eff_dst);
        }
    }
    j->window = v->hwnd; j->cancel = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!ok || !j->text || !j->cancel) {
        if (j->cancel) CloseHandle(j->cancel);
        mem_free(j->text); mem_free(j); return;
    }
    HANDLE t = CreateThread(NULL, 0, worker, j, 0, NULL);
    if (!t) { CloseHandle(j->cancel); mem_free(j->text); mem_free(j); status_set(v, T(TR_NETWORK), 2); return; }
    CloseHandle(t); jobs++; v->job = j;
    text_set(v, TR_OUTPUT, L"");
    EnableWindow(ctl(v, TR_COPY), FALSE);
    status_set(v, install ? T(TR_OFFLINE_INSTALLING) : T(TR_WORKING), 0);
    text_set(v, TR_SEND, T(TR_CANCEL));
}
static void start(View *v) { start_request(v, false); }
static LRESULT CALLBACK hub_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == TR_DONE) {
        Job *j = (Job *)lp;
        View *v = NULL;
        for (View *p = views; p; p = p->next) if (p->hwnd == j->window && p->job == j) { v = p; break; }
        if (v) {
            v->job = NULL;
            text_set(v, TR_SEND, T(TR_TRANSLATE));
            Str status = {0};
            int kind = 0;
            if (j->install && j->result.code == TR_OK) {
                str_add(&status, T(TR_OFFLINE_INSTALLED));
                kind = 1;
            } else if (j->result.code == TR_OK || j->result.code == TR_LAYOUT) {
                str_add(&status, j->result.code == TR_LAYOUT ? T(TR_PIC_LAYOUT) : T(TR_SUCCESS));
                if (j->result.code == TR_OK && j->result.detected[0]) {
                    const WCHAR *dst_code = j->result.target[0] ? j->result.target : j->target;
                    str_addf(&status, L" \x00B7 %s \x2192 %s",
                             tr_code_name(tr_code_index(j->result.detected)),
                             tr_code_name(tr_code_index(dst_code)));
                }
                str_add(&status, L" \x00B7 "); str_add_ms(&status, j->result.ms); str_add(&status, L" ms");
                text_set(v, TR_OUTPUT, j->result.text.p); EnableWindow(ctl(v, TR_COPY), TRUE);
                kind = j->result.code == TR_OK ? 1 : 0;
            } else {
                str_add(&status, tr_error(j->result.code));
                if (j->result.status) str_addf(&status, L" (HTTP %u)", j->result.status);
                else if (j->result.error) str_addf(&status, L" (%u)", j->result.error);
                kind = j->result.code == TR_CANCEL ? 0 : 2;
                if (!j->install && tr_can_switch_retry(j->service.id, j->result.code)) {
                    v->retry_id = tr_fallback_service(j->service.id);
                    WCHAR rtxt[64];
                    tr_retry_label(v->retry_id, rtxt, COUNTOF(rtxt));
                    text_set(v, TR_RETRY, rtxt);
                    layout(v);
                }
            }
            status_set(v, status.p ? status.p : L"", kind); str_free(&status);
        }
        str_free(&j->result.text); mem_free(j->text); CloseHandle(j->cancel); mem_free(j); jobs--;
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}
static LRESULT CALLBACK view_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    View *v = (View *)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (m == WM_NCCREATE) { v = ((CREATESTRUCTW *)lp)->lpCreateParams; v->hwnd = h; SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)v); }
    if (!v) return DefWindowProcW(h, m, wp, lp);
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC win = BeginPaint(h, &ps);
        paint_bg(v, win);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_MEASUREITEM: {
        MEASUREITEMSTRUCT *item = (MEASUREITEMSTRUCT *)lp;
        if (item->CtlType == ODT_COMBOBOX) { item->itemHeight = dp(v, 28); return TRUE; }
        break;
    }
    case WM_DRAWITEM: {
        const DRAWITEMSTRUCT *item = (const DRAWITEMSTRUCT *)lp;
        if (item->CtlType == ODT_BUTTON) { draw_btn(v, item); return TRUE; }
        if (item->CtlType == ODT_COMBOBOX) {
            if ((item->itemState & ODS_COMBOBOXEDIT) && GetDlgItem(item->hwndItem, TR_COMBO_COVER))
                InvalidateRect(GetDlgItem(item->hwndItem, TR_COMBO_COVER), NULL, FALSE);
            else
                draw_combo_row(v, item);
            return TRUE;
        }
        break;
    }
    case WM_CTLCOLORLISTBOX:
        SetTextColor((HDC)wp, ui_cref(v->pal.ink));
        SetBkColor((HDC)wp, ui_cref(v->pal.card));
        return (LRESULT)v->card_brush;
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)wp, ui_cref(v->pal.ink));
        SetBkColor((HDC)wp, ui_cref(v->pal.card));
        return (LRESULT)v->card_brush;
    case WM_CTLCOLORSTATIC: {
        int id = GetDlgCtrlID((HWND)lp);
        if (id == TR_STATUS_TEXT) {
            uint32_t fg = v->status_kind == 1 ? v->pal.ok : v->status_kind == 2 ? v->pal.error : v->pal.muted;
            SetTextColor((HDC)wp, ui_cref(fg));
            SetBkColor((HDC)wp, ui_cref(v->pal.paper));
            return (LRESULT)v->paper_brush;
        }
        uint32_t fg = (id == TR_LABEL) ? v->pal.muted : v->pal.ink;
        SetTextColor((HDC)wp, ui_cref(fg));
        SetBkColor((HDC)wp, ui_cref(v->pal.card));
        return (LRESULT)v->card_brush;
    }
    case WM_SETTINGCHANGE:
    case WM_THEMECHANGED:
        sync_theme(v);
        RedrawWindow(h, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE);
        return 0;
    case WM_SIZE: layout(v); return 0;
    case WM_DPICHANGED:
    case WM_DISPLAYCHANGE: {
        ui_dropdown_close();
        UINT dpi = (m == WM_DPICHANGED) ? HIWORD(wp) : GetDpiForWindow(h);
        float ns = (dpi ? dpi : 96) / 96.f;
        if (ns != v->scale) {
            v->scale = ns;
            new_font(v);
        }
        if (!IsZoomed(h) && !IsIconic(h))
            window_fit_work(h, m == WM_DPICHANGED ? (const RECT *)lp : NULL, 0);
        layout(v);
        RedrawWindow(h, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE);
        return 0;
    }
    case WM_GETMINMAXINFO:
        ((MINMAXINFO *)lp)->ptMinTrackSize.x = dp(v, 640);
        ((MINMAXINFO *)lp)->ptMinTrackSize.y = dp(v, 440); return 0;
    case WM_COMMAND: {
        int id = LOWORD(wp), notification = HIWORD(wp);
        if (v->loading) return 0;
        if (id == TR_SERVICE && notification == CBN_SELCHANGE) {
            cancel(v);
            tr_load(selected_service(v), &v->service); changed(v);
            text_set(v, TR_LABEL, v->service.type == TR_OFFLINE ? T(TR_OFFLINE_NOTICE) : T(TR_SERVICE_NOTICE)); layout(v);
        } else if ((id == TR_INPUT && notification == EN_CHANGE) ||
                   ((id == TR_SOURCE || id == TR_TARGET) && notification == CBN_SELCHANGE)) changed(v);
        else if (notification == BN_CLICKED) {
            if (id == TR_SEND) start(v);
            else if (id == TR_OFFLINE_GET) start_request(v, true);
            else if (id == TR_MANAGE) {
                cancel(v); translate_manage(h);
                /* OCR may replace its selection while the nested editor loop is running. */
                if ((View *)GetWindowLongPtrW(h, GWLP_USERDATA) != v) return 0;
                sync_theme(v);
                int selected; WCHAR src[32], dst[32]; tr_preferences(&selected, src, dst, false); services(v, selected); changed(v);
                text_set(v, TR_LABEL, v->service.type == TR_OFFLINE ? T(TR_OFFLINE_NOTICE) : T(TR_SERVICE_NOTICE)); layout(v);
            } else if (id == TR_COPY) {
                WCHAR *text = text_get(v, TR_OUTPUT);
                if (text && !clip_put_text(h, text)) status_set(v, T(COPY_FAILED), 2);
                mem_free(text);
            } else if (id == TR_SWAP) {
                int src = (int)SendMessageW(ctl(v, TR_SOURCE), CB_GETCURSEL, 0, 0);
                int dst = (int)SendMessageW(ctl(v, TR_TARGET), CB_GETCURSEL, 0, 0);
                if (src > 0) { SendMessageW(ctl(v, TR_SOURCE), CB_SETCURSEL, dst + 1, 0); SendMessageW(ctl(v, TR_TARGET), CB_SETCURSEL, src - 1, 0); changed(v); }
            } else if (id == TR_RETRY && v->retry_id >= 0) {
                int alt = v->retry_id;
                v->retry_id = -1;
                HWND cb = ctl(v, TR_SERVICE);
                int cnt = (int)SendMessageW(cb, CB_GETCOUNT, 0, 0);
                for (int i = 0; i < cnt; i++) {
                    if ((int)SendMessageW(cb, CB_GETITEMDATA, i, 0) == alt) {
                        SendMessageW(cb, CB_SETCURSEL, i, 0);
                        break;
                    }
                }
                HWND cover = GetDlgItem(cb, TR_COMBO_COVER);
                if (cover) InvalidateRect(cover, NULL, FALSE);
                v->selected = alt;
                tr_load(alt, &v->service);
                text_set(v, TR_LABEL, v->service.type == TR_OFFLINE ? T(TR_OFFLINE_NOTICE) : T(TR_SERVICE_NOTICE));
                layout(v);
                remember(v);
                start(v);
            } else if (id == IDCANCEL) { DestroyWindow(h); return 0; }
        }
        if (((id == TR_SERVICE || id == TR_SOURCE || id == TR_TARGET) && notification == CBN_SELCHANGE) ||
            (id == TR_SWAP && notification == BN_CLICKED)) remember(v);
        return 0;
    }
    case WM_CLOSE: DestroyWindow(h); return 0;
    case WM_DESTROY: {
        ui_dropdown_close();
        cancel(v);
        View **p = &views; while (*p && *p != v) p = &(*p)->next; if (*p) *p = v->next;
        if (v->font) DeleteObject(v->font);
        if (v->font_bold) DeleteObject(v->font_bold);
        if (v->font_small) DeleteObject(v->font_small);
        if (v->paper_brush) DeleteObject(v->paper_brush);
        if (v->card_brush) DeleteObject(v->card_brush);
        SetWindowLongPtrW(h, GWLP_USERDATA, 0); mem_free(v); return 0;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}
static View *create_view(HWND owner)
{
    HINSTANCE inst = GetModuleHandleW(NULL);
    WNDCLASSW wc = {0}; wc.hInstance = inst; wc.lpfnWndProc = hub_proc; wc.lpszClassName = L"Mica.translate.hub";
    RegisterClassW(&wc);
    if (!hub) hub = CreateWindowExW(0, wc.lpszClassName, NULL, 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, inst, NULL);
    if (!hub) return NULL;
    wc.lpfnWndProc = view_proc; wc.lpszClassName = TRANSLATE_CLASS; wc.hbrBackground = NULL;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW); wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(IDI_APP));
    RegisterClassW(&wc);
    View *v = mem_alloc(sizeof *v); if (!v) return NULL;
    v->retry_id = -1;
    POINT pt; GetCursorPos(&pt); v->scale = dpi_scale_at(pt);
    MONITORINFO mi = {sizeof mi}; GetMonitorInfoW(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), &mi);
    int width = MINI(dp(v, 840), mi.rcWork.right - mi.rcWork.left);
    int height = MINI(dp(v, 580), mi.rcWork.bottom - mi.rcWork.top);
    HWND h = CreateWindowExW(WS_EX_CONTROLPARENT, wc.lpszClassName, T(TR_TRANSLATE),
                             WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                             mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - width) / 2,
                             mi.rcWork.top + (mi.rcWork.bottom - mi.rcWork.top - height) / 2,
                             width, height, owner, NULL, inst, v);
    if (!h) { mem_free(v); return NULL; }
    SendMessageW(h, WM_SETICON, ICON_SMALL, (LPARAM)LoadIconW(inst, MAKEINTRESOURCEW(IDI_APP)));
    v->next = views; views = v; sync_theme(v); new_font(v); v->loading = true;
    combo(v, TR_SERVICE); label(v, TR_STATUS_TEXT, L"");
    label(v, TR_LABEL, T(TR_SERVICE_NOTICE)); label(v, TR_LABEL + 1, T(TR_ORIGINAL)); label(v, TR_LABEL + 2, T(TR_RESULT));
    button(v, TR_MANAGE, T(TR_SERVICES_LABEL)); combo(v, TR_SOURCE); combo(v, TR_TARGET); button(v, TR_SWAP, L"");
    for (int i = 0; i < COUNTOF(codes); i++) {
        const WCHAR *name = tr_code_name(i);
        SendMessageW(ctl(v, TR_SOURCE), CB_ADDSTRING, 0, (LPARAM)name);
        if (i) SendMessageW(ctl(v, TR_TARGET), CB_ADDSTRING, 0, (LPARAM)name);
    }
    /* Let the request boundary report oversize text instead of silently truncating a paste. */
    edit(v, TR_INPUT, true, 1024 * 1024); edit(v, TR_OUTPUT, true, 2 * 1024 * 1024);
    SendMessageW(ctl(v, TR_OUTPUT), EM_SETREADONLY, TRUE, 0);
    button(v, TR_OFFLINE_GET, T(TR_OFFLINE_GET));
    button(v, TR_RETRY, L""); ShowWindow(ctl(v, TR_RETRY), SW_HIDE);
    button(v, TR_SEND, T(TR_TRANSLATE)); button(v, TR_COPY, T(TR_COPY_RESULT)); EnableWindow(ctl(v, TR_COPY), FALSE);
    int id; WCHAR source[32], target[32]; tr_preferences(&id, source, target, false); services(v, id);
    SendMessageW(ctl(v, TR_SOURCE), CB_SETCURSEL, 0, 0); SendMessageW(ctl(v, TR_TARGET), CB_SETCURSEL, 0, 0);
    for (int i = 0; i < COUNTOF(codes); i++) {
        if (arg_eq(codes[i], source)) SendMessageW(ctl(v, TR_SOURCE), CB_SETCURSEL, i, 0);
        if (i && arg_eq(codes[i], target)) SendMessageW(ctl(v, TR_TARGET), CB_SETCURSEL, i - 1, 0);
    }
    text_set(v, TR_LABEL, v->service.type == TR_OFFLINE ? T(TR_OFFLINE_NOTICE) : T(TR_SERVICE_NOTICE));
    new_font(v);
    v->loading = false; layout(v); ShowWindow(h, SW_SHOWNORMAL); SetForegroundWindow(h);
    return v;
}
HWND translate_window(HWND owner, const WCHAR *text)
{
    View *v = create_view(owner); if (!v) return NULL;
    text_set(v, TR_INPUT, text ? text : L""); SetFocus(ctl(v, TR_INPUT)); return v->hwnd;
}
HWND translate_text(HWND owner, const WCHAR *text)
{
    HWND window = translate_window(owner, text);
    if (window) start((View *)GetWindowLongPtrW(window, GWLP_USERDATA));
    return window;
}
bool translate_busy(void) { return views || jobs; }
bool translate_message(MSG *m)
{
    for (View *v = views; v; v = v->next) if (m->hwnd == v->hwnd || IsChild(v->hwnd, m->hwnd)) {
        if (m->message == WM_KEYDOWN && GetKeyState(VK_CONTROL) < 0) {
            if (m->wParam == 'A') {
                WCHAR cls[20]; GetClassNameW(m->hwnd, cls, COUNTOF(cls));
                if (arg_eq(cls, L"Edit")) { SendMessageW(m->hwnd, EM_SETSEL, 0, -1); return true; }
            }
            if (m->wParam == VK_RETURN) { start(v); return true; }
        }
        return IsDialogMessageW(v->hwnd, m) != 0;
    }
    return false;
}
void translate_manage(HWND owner)
{
    settings_translate_manage(owner);
}
bool translate_launch(bool clipboard)
{
    WCHAR exe[MAX_PATH]; if (!helper_exe(L"--translate", exe, COUNTOF(exe))) return false;
    Str cmd = {0}; str_add_quoted(&cmd, exe); str_add(&cmd, clipboard ? L" --translate --clipboard" : L" --translate");
    STARTUPINFOW si = {sizeof si}; PROCESS_INFORMATION pi;
    bool ok = CreateProcessW(exe, cmd.p, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi) != 0;
    if (ok) { CloseHandle(pi.hThread); CloseHandle(pi.hProcess); }
    str_free(&cmd); return ok;
}
int translate_main(HINSTANCE inst, bool clipboard)
{
    Str text = {0};
    int code = clipboard ? tr_clipboard(&text) : EXIT_OK;
    HWND window = clipboard && code == EXIT_OK ? translate_text(NULL, text.p) : translate_window(NULL, NULL);
    str_free(&text);
    if (!window) return EXIT_FAIL;
    if (clipboard && code != EXIT_OK) {
        View *v = (View *)GetWindowLongPtrW(window, GWLP_USERDATA);
        if (v) status_set(v, code == EXIT_USAGE ? T(TR_LIMIT) : T(TR_CLIP_EMPTY), 2);
        else SetDlgItemTextW(window, TR_STATUS_TEXT, code == EXIT_USAGE ? T(TR_LIMIT) : T(TR_CLIP_EMPTY));
    }
    MSG msg;
    while (translate_busy() && GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (translate_message(&msg)) continue;
        TranslateMessage(&msg); DispatchMessageW(&msg);
    }
    return EXIT_OK;
}
