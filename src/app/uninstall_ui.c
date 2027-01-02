/* Dedicated native Mica Uninstaller window (Confirm -> Busy -> Done), matching Mica's
 * Slate + Emerald / Crimson design language across light, dark, high-contrast, and DPI. */
#include "core/common.h"
#include "core/install.h"
#include "core/lang.h"
#include "shared/draw/draw.h"
#include "ui/ui_chrome.h"
#include "resource.h"
#include <dwmapi.h>
#include <windowsx.h>
#include <xmmintrin.h>

#define WM_APP_UNINST_DONE (WM_APP + 1)

enum { UBTN_OK = 0, UBTN_CANCEL = 1 };

typedef struct {
    bool dark, high;
    uint32_t paper, card, card_bdr, card_shadow, hairline, win_bdr;
    uint32_t ink, muted;
    uint32_t well_bg, well_bdr, well_fg;
    uint32_t danger_well_bg, danger_well_bdr, danger_well_fg;
    uint32_t done_well_bg, done_well_bdr, done_well_fg;
    uint32_t sec_top, sec_bot, sec_bdr, sec_top_hot, sec_bot_hot, sec_bdr_hot, sec_top_dn, sec_bot_dn;
    uint32_t del_top, del_bot, del_bdr, del_top_hot, del_bot_hot, del_bdr_hot, del_top_dn, del_bot_dn;
    uint32_t busy_bg, busy_bdr, busy_fg;
    uint32_t ok_top, ok_bot, ok_bdr, ok_top_hot, ok_bot_hot, ok_bdr_hot, ok_top_dn, ok_bot_dn;
    uint32_t on_pri, focus_del, focus_ok, focus_sec;
} UninstColors;

static struct {
    HWND hwnd;
    UINT dpi;
    int theme, state, focus, hot, down, result;
    bool border, keys;
    const WCHAR *dir;
    void (*on_uninstall)(void *ctx);
    void *ctx;
    HANDLE worker;
    WCHAR title[128];
    const WCHAR *scope;
    WCHAR sub[64];
    HFONT f_title, f_body, f_small;
    RECT icon_rc, title_rc, sub_rc, card_rc;
    RECT row1_well, row1_lbl, row1_val, row2_well, row2_txt, btn[2];
    int card_div_y;
} U;

static inline float ui_absf(float x) { return x < 0.f ? -x : x; }
static inline float ui_minf(float a, float b) { return a < b ? a : b; }
static inline float ui_maxf(float a, float b) { return a > b ? a : b; }
static inline float ui_clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }
static inline float ui_sqrtf(float x) { return _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(x > 0.f ? x : 0.f))); }

static int dip(int v) { return MulDiv(v, U.dpi ? (int)U.dpi : 96, 96); }

static const UninstColors kUninstDark = {
    .dark = true, .paper = 0x0F172Au, .win_bdr = 0x334155u, .card = 0x1E293Bu,
    .card_bdr = 0x2E3D54u, .card_shadow = 0x0A101Du, .hairline = 0x283548u,
    .ink = 0xF1F5F9u, .muted = 0x94A3B8u,
    .well_bg = 0x253348u, .well_bdr = 0x33435Cu, .well_fg = 0x94A3B8u,
    .danger_well_bg = 0x2C161Du, .danger_well_bdr = 0x4C222Du, .danger_well_fg = 0xF87171u,
    .done_well_bg = 0x0F2E24u, .done_well_bdr = 0x1A4D3Bu, .done_well_fg = 0x34D399u,
    .sec_top = 0x263449u, .sec_bot = 0x1F2B3Eu, .sec_bdr = 0x394B66u,
    .sec_top_hot = 0x2E3F57u, .sec_bot_hot = 0x26354Bu, .sec_bdr_hot = 0x4B6080u,
    .sec_top_dn = 0x1B2637u, .sec_bot_dn = 0x172130u,
    .del_top = 0xD6393Eu, .del_bot = 0xBF2A2Fu, .del_bdr = 0xE5585Cu,
    .del_top_hot = 0xE0464Bu, .del_bot_hot = 0xCA3237u, .del_bdr_hot = 0xF26D71u,
    .del_top_dn = 0xB22429u, .del_bot_dn = 0x9E1E23u,
    .busy_bg = 0x1B2638u, .busy_bdr = 0x29374Du, .busy_fg = 0x64748Bu,
    .ok_top = 0x1AB278u, .ok_bot = 0x149664u, .ok_bdr = 0x2AC88Bu,
    .ok_top_hot = 0x21C083u, .ok_bot_hot = 0x17A36Du, .ok_bdr_hot = 0x34D399u,
    .ok_top_dn = 0x128759u, .ok_bot_dn = 0x0F744Cu,
    .on_pri = 0xFFFFFFu, .focus_del = 0xF87171u, .focus_ok = 0x34D399u, .focus_sec = 0x34D399u,
};

static const UninstColors kUninstLight = {
    .paper = 0xF8FAFCu, .win_bdr = 0xCBD5E1u, .card = 0xFFFFFFu,
    .card_bdr = 0xE2E8F0u, .card_shadow = 0xEBF0F6u, .hairline = 0xF1F5F9u,
    .ink = 0x0F172Au, .muted = 0x64748Bu,
    .well_bg = 0xF1F5F9u, .well_bdr = 0xE2E8F0u, .well_fg = 0x475569u,
    .danger_well_bg = 0xFEF2F2u, .danger_well_bdr = 0xFECACAu, .danger_well_fg = 0xDC2626u,
    .done_well_bg = 0xECFDF5u, .done_well_bdr = 0xA7F3D0u, .done_well_fg = 0x15AC70u,
    .sec_top = 0xFFFFFFu, .sec_bot = 0xF6F8FBu, .sec_bdr = 0xD2DAE4u,
    .sec_top_hot = 0xF8FAFCu, .sec_bot_hot = 0xEFF3F8u, .sec_bdr_hot = 0xB8C4D4u,
    .sec_top_dn = 0xEBEEF3u, .sec_bot_dn = 0xE2E8F0u,
    .del_top = 0xE03E43u, .del_bot = 0xCE2E34u, .del_bdr = 0xB8252Bu,
    .del_top_hot = 0xE84B50u, .del_bot_hot = 0xD6353Bu, .del_bdr_hot = 0xB32228u,
    .del_top_dn = 0xC2282Eu, .del_bot_dn = 0xB32228u,
    .busy_bg = 0xF1F5F9u, .busy_bdr = 0xE2E8F0u, .busy_fg = 0x94A3B8u,
    .ok_top = 0x18B878u, .ok_bot = 0x129963u, .ok_bdr = 0x0F8756u,
    .ok_top_hot = 0x1AC480u, .ok_bot_hot = 0x14A36Au, .ok_bdr_hot = 0x108E5Bu,
    .ok_top_dn = 0x108E5Bu, .ok_bot_dn = 0x0D7A4Eu,
    .on_pri = 0xFFFFFFu, .focus_del = 0xDC2626u, .focus_ok = 0x15AC70u, .focus_sec = 0x15AC70u,
};

static void uninst_colors(UninstColors *c, int theme)
{
    HIGHCONTRASTW hc = {sizeof hc};
    SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof hc, &hc, 0);
    if ((hc.dwFlags & HCF_HIGHCONTRASTON) != 0) {
        memset(c, 0, sizeof *c);
        c->high = true;
        c->paper = c->card = c->card_shadow = c->well_bg = c->danger_well_bg = c->done_well_bg =
            c->busy_bg = ui_sys_rgb(COLOR_WINDOW);
        c->ink = c->muted = c->card_bdr = c->hairline = c->win_bdr = c->well_bdr = c->well_fg =
            c->danger_well_bdr = c->danger_well_fg = c->done_well_bdr = c->done_well_fg =
                c->sec_bdr = c->sec_bdr_hot = c->del_bdr = c->del_bdr_hot = c->ok_bdr = c->ok_bdr_hot =
                    c->busy_bdr = c->focus_del = c->focus_ok = c->focus_sec = ui_sys_rgb(COLOR_WINDOWTEXT);
        c->busy_fg = ui_sys_rgb(COLOR_GRAYTEXT);
        c->sec_top = c->sec_bot = c->sec_top_hot = c->sec_bot_hot = c->sec_top_dn = c->sec_bot_dn =
            ui_sys_rgb(COLOR_BTNFACE);
        c->del_top = c->del_bot = c->del_top_hot = c->del_bot_hot = c->del_top_dn = c->del_bot_dn =
            c->ok_top = c->ok_bot = c->ok_top_hot = c->ok_bot_hot = c->ok_top_dn = c->ok_bot_dn =
                ui_sys_rgb(COLOR_HIGHLIGHT);
        c->on_pri = ui_sys_rgb(COLOR_HIGHLIGHTTEXT);
        return;
    }
    *c = theme_is_dark(theme) ? kUninstDark : kUninstLight;
}

static HFONT make_font(int size, int weight)
{
    LOGFONTW lf = {0};
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfOutPrecision = OUT_DEFAULT_PRECIS;
    lf.lfClipPrecision = CLIP_DEFAULT_PRECIS;
    lf.lfQuality = CLEARTYPE_QUALITY;
    lf.lfPitchAndFamily = DEFAULT_PITCH;
    lstrcpynW(lf.lfFaceName, ui_font_face(), LF_FACESIZE);
    lf.lfHeight = -dip(size);
    lf.lfWeight = weight;
    return CreateFontIndirectW(&lf);
}

static void uninst_free_fonts(void)
{
    HFONT *all[] = {&U.f_title, &U.f_body, &U.f_small};
    for (int i = 0; i < COUNTOF(all); i++) {
        if (*all[i]) {
            DeleteObject(*all[i]);
            *all[i] = NULL;
        }
    }
}

static void uninst_fonts(void)
{
    uninst_free_fonts();
    U.f_title = make_font(19, FW_SEMIBOLD);
    U.f_body = make_font(13, FW_NORMAL);
    U.f_small = make_font(12, FW_NORMAL);
}

static void uninst_parse_copy(void)
{
    const WCHAR *raw = T(UNINST_CONFIRM);
    const WCHAR *nl = wcschr(raw, L'\n');
    if (nl && nl > raw && (size_t)(nl - raw) < COUNTOF(U.title)) {
        size_t n = (size_t)(nl - raw);
        memcpy(U.title, raw, n * sizeof(WCHAR));
        U.title[n] = 0;
        U.scope = nl + 1;
    } else {
        lstrcpynW(U.title, T(UNINST_TITLE), COUNTOF(U.title));
        U.scope = raw;
    }
    wsprintfW(U.sub, L"Mica %s", MICA_VERSION);
}

static void uninst_apply_chrome(HWND h)
{
    UninstColors c;
    uninst_colors(&c, U.theme);
    DWORD round = 2; /* DWMWCP_ROUND */
    bool rounded = SUCCEEDED(DwmSetWindowAttribute(h, 33, &round, sizeof round));
    U.border = !rounded || c.high;
    BOOL dark = c.dark;
    DwmSetWindowAttribute(h, 20, &dark, sizeof dark);
    COLORREF bcol = c.high ? 0xFFFFFFFF : ui_cref(c.win_bdr);
    DwmSetWindowAttribute(h, 34, &bcol, sizeof bcol);
    COLORREF cap = c.high ? 0xFFFFFFFF : ui_cref(c.paper);
    DwmSetWindowAttribute(h, 35, &cap, sizeof cap);
}

static int measure_w(HDC dc, HFONT font, const WCHAR *text)
{
    RECT rc = {0};
    HGDIOBJ old = SelectObject(dc, font);
    DrawTextW(dc, text, -1, &rc, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, old);
    return rc.right;
}

static void uninst_layout(HWND h, UINT dpi, const RECT *suggested, bool keep_center)
{
    if (!dpi)
        dpi = GetDpiForWindow(h);
    if (!dpi)
        dpi = 96;
    if (U.dpi != dpi) {
        U.dpi = dpi;
        uninst_fonts();
    }

    MONITORINFO mi = {sizeof mi};
    HMONITOR mon = suggested ? MonitorFromRect(suggested, MONITOR_DEFAULTTONEAREST)
                             : MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST);
    if (!GetMonitorInfoW(mon, &mi))
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &mi.rcWork, 0);
    RECT work = mi.rcWork;
    int work_w = MAXI(1, work.right - work.left);

    bool done = U.state == UNINST_ST_DONE;
    bool has_dir = U.dir && U.dir[0];
    int pad_x = dip(24), pad_top = dip(14), pad_bot = dip(18);
    int icon_sz = dip(44), hdr_gap = dip(14);
    int well_sz = dip(28), well_gap = dip(12), card_px = dip(14), card_py = dip(13);
    int btn_h = dip(30), btn_gap = dip(8);

    int cancel_w = dip(72), confirm_w = dip(76), ok_w = done ? dip(72) : dip(76);
    HDC dc = GetDC(h);
    if (dc) {
        int del_w = measure_w(dc, U.f_body, T(UNINST_BTN)) + dip(13) + dip(5);
        int rem_w = measure_w(dc, U.f_body, T(UNINST_REMOVING));
        int can_w = measure_w(dc, U.f_body, T(TR_CANCEL));
        int ok_lbl_w = measure_w(dc, U.f_body, T(OK_BTN));
        cancel_w = MAXI(dip(72), can_w + dip(28));
        confirm_w = MAXI(dip(76), del_w + dip(28));
        ok_w = done ? MAXI(dip(72), ok_lbl_w + dip(28))
                    : (U.state == UNINST_ST_BUSY ? MAXI(confirm_w, rem_w + dip(24)) : confirm_w);
    }

    int btn_row_w = ok_w + (done ? 0 : cancel_w + btn_gap);
    int max_cw = MAXI(dip(300), work_w - dip(48));
    int inner_w = MAXI(dip(380), btn_row_w);
    int client_w = MINI(inner_w + pad_x * 2, max_cw);
    inner_w = client_w - pad_x * 2;

    const WCHAR *headline = done ? T(UNINST_DONE) : U.title;
    int hdr_tx = pad_x + icon_sz + hdr_gap;
    int hdr_tw = MAXI(1, client_w - pad_x - hdr_tx);
    int title_h = dip(24), sub_h = dip(16), scope_h = dip(20), lbl_h = dip(16), val_h = dip(18);
    if (dc) {
        HGDIOBJ old = SelectObject(dc, U.f_title);
        RECT tr = {0, 0, hdr_tw, 0};
        DrawTextW(dc, headline, -1, &tr, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        title_h = MAXI(tr.bottom, dip(24));

        SelectObject(dc, U.f_small);
        RECT sr = {0, 0, hdr_tw, 0};
        DrawTextW(dc, U.sub, -1, &sr, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
        sub_h = MAXI(sr.bottom, dip(16));

        RECT lr = {0, 0, MAXI(1, inner_w - card_px * 2 - well_sz - well_gap), 0};
        DrawTextW(dc, T(UNINST_LOCATION), -1, &lr, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
        lbl_h = MAXI(lr.bottom, dip(15));

        SelectObject(dc, U.f_body);
        RECT vr = {0, 0, MAXI(1, inner_w - card_px * 2 - well_sz - well_gap), 0};
        DrawTextW(dc, has_dir ? U.dir : L"M", -1, &vr, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
        val_h = MAXI(vr.bottom, dip(18));

        RECT scr = {0, 0, MAXI(1, inner_w - card_px * 2 - well_sz - well_gap), 0};
        DrawTextW(dc, U.scope, -1, &scr, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        scope_h = MAXI(scr.bottom, dip(18));

        SelectObject(dc, old);
        ReleaseDC(h, dc);
    }

    int hdr_text_h = title_h + dip(3) + sub_h;
    int hdr_h = MAXI(icon_sz, hdr_text_h);
    U.icon_rc = (RECT){pad_x, pad_top + (hdr_h - icon_sz) / 2, pad_x + icon_sz, pad_top + (hdr_h - icon_sz) / 2 + icon_sz};
    int ty = pad_top + (hdr_h - hdr_text_h) / 2;
    U.title_rc = (RECT){hdr_tx, ty, client_w - pad_x, ty + title_h};
    U.sub_rc = (RECT){hdr_tx, U.title_rc.bottom + dip(3), client_w - pad_x, U.title_rc.bottom + dip(3) + sub_h};

    int y = pad_top + hdr_h + dip(18);
    int tx_left = pad_x + card_px + well_sz + well_gap;
    int tx_right = client_w - pad_x - card_px;
    U.card_div_y = 0;
    U.row1_well = U.row1_lbl = U.row1_val = U.row2_well = U.row2_txt = (RECT){0};

    if (!done || has_dir) {
        int cy = y;
        if (has_dir) {
            int row1_th = lbl_h + dip(2) + val_h;
            int row1_h = MAXI(well_sz, row1_th);
            int r1_top = cy + card_py;
            U.row1_well = (RECT){pad_x + card_px, r1_top + (row1_h - well_sz) / 2,
                                 pad_x + card_px + well_sz, r1_top + (row1_h - well_sz) / 2 + well_sz};
            int r1_ty = r1_top + (row1_h - row1_th) / 2;
            U.row1_lbl = (RECT){tx_left, r1_ty, tx_right, r1_ty + lbl_h};
            U.row1_val = (RECT){tx_left, r1_ty + lbl_h + dip(2), tx_right, r1_ty + row1_th};
            cy = r1_top + row1_h + card_py;
            if (!done) {
                U.card_div_y = cy;
                cy += 1;
            }
        }
        if (!done) {
            int row2_h = MAXI(well_sz, scope_h);
            int r2_top = cy + card_py;
            U.row2_well = (RECT){pad_x + card_px, r2_top + (row2_h - well_sz) / 2,
                                 pad_x + card_px + well_sz, r2_top + (row2_h - well_sz) / 2 + well_sz};
            int r2_ty = r2_top + (row2_h - scope_h) / 2;
            U.row2_txt = (RECT){tx_left, r2_ty, tx_right, r2_ty + scope_h};
            cy = r2_top + row2_h + card_py;
        }
        U.card_rc = (RECT){pad_x, y, client_w - pad_x, cy};
        y = cy + dip(16);
    } else {
        U.card_rc = (RECT){0};
    }

    U.btn[UBTN_OK] = (RECT){client_w - pad_x - ok_w, y, client_w - pad_x, y + btn_h};
    U.btn[UBTN_CANCEL] = done ? (RECT){0}
                              : (RECT){U.btn[UBTN_OK].left - btn_gap - cancel_w, y, U.btn[UBTN_OK].left - btn_gap, y + btn_h};
    int client_h = y + btn_h + pad_bot;

    RECT frame = {0, 0, client_w, client_h};
    DWORD style = (DWORD)GetWindowLongW(h, GWL_STYLE), ex = (DWORD)GetWindowLongW(h, GWL_EXSTYLE);
    int win_w, win_h;
    if (AdjustWindowRectExForDpi(&frame, style, FALSE, ex, dpi)) {
        win_w = frame.right - frame.left;
        win_h = frame.bottom - frame.top;
    } else {
        RECT wr, cr;
        GetWindowRect(h, &wr);
        GetClientRect(h, &cr);
        win_w = client_w + (wr.right - wr.left) - (cr.right - cr.left);
        win_h = client_h + (wr.bottom - wr.top) - (cr.bottom - cr.top);
    }

    int x, wy;
    if (suggested) {
        x = (suggested->left + suggested->right - win_w) / 2;
        wy = (suggested->top + suggested->bottom - win_h) / 2;
    } else if (keep_center) {
        RECT cur;
        GetWindowRect(h, &cur);
        x = (cur.left + cur.right - win_w) / 2;
        wy = (cur.top + cur.bottom - win_h) / 2;
    } else {
        x = (work.left + work.right - win_w) / 2;
        wy = (work.top + work.bottom - win_h) / 2;
    }
    x = CLAMPI(x, work.left, MAXI(work.left, work.right - win_w));
    wy = CLAMPI(wy, work.top, MAXI(work.top, work.bottom - win_h));
    SetWindowPos(h, NULL, x, wy, win_w, win_h, SWP_NOZORDER | SWP_NOACTIVATE);
    InvalidateRect(h, NULL, FALSE);
}

static void uninst_draw_button(const Surf *s, RECT r, float radius, uint32_t top_col, uint32_t bot_col,
                               uint32_t bdr_col, float sheen, bool high)
{
    if (high) {
        ui_round_box(s, r, radius, 1.f, top_col, bdr_col);
        return;
    }
    if (!s || !s->px || r.right <= r.left || r.bottom <= r.top)
        return;
    GdiFlush();
    float cx = (float)(r.left + r.right) * 0.5f, cy = (float)(r.top + r.bottom) * 0.5f;
    float hw = (float)(r.right - r.left) * 0.5f, hh = (float)(r.bottom - r.top) * 0.5f;
    float rad = ui_clampf(radius, 0.f, ui_minf(hw, hh));
    float h_px = (float)(r.bottom - r.top);
    int x0 = MAXI(s->clip.left, (int)r.left - 1), y0 = MAXI(s->clip.top, (int)r.top - 1);
    int x1 = MINI(s->clip.right, (int)r.right + 1), y1 = MINI(s->clip.bottom, (int)r.bottom + 1);
    for (int y = y0; y < y1; y++) {
        uint32_t *row = surf_at(s, x0, y);
        float py = (float)y + 0.5f;
        float grad_t = h_px > 0.f ? ui_clampf((py - (float)r.top) / h_px, 0.f, 1.f) : 0.f;
        uint32_t fill_base = ui_mix_rgb(top_col, bot_col, grad_t);
        float top_fade = rad > 0.f ? ui_clampf(1.f - (py - ((float)r.top + 1.5f)) / rad, 0.f, 1.f)
                                   : (py < (float)r.top + 2.f ? 1.f : 0.f);
        float qy = ui_absf(py - cy) - (hh - rad);
        for (int x = x0; x < x1; x++, row++) {
            float qx = ui_absf((float)x + 0.5f - cx) - (hw - rad);
            float d = (qx > 0.f && qy > 0.f) ? (ui_sqrtf(qx * qx + qy * qy) - rad) : (ui_maxf(qx, qy) - rad);
            float cov_out = ui_clampf(0.5f - d, 0.f, 1.f);
            if (cov_out <= 0.002f)
                continue;
            float cov_in = ui_clampf(-0.5f - d, 0.f, 1.f);
            uint32_t fill = fill_base;
            if (sheen > 0.f && top_fade > 0.f && cov_in > 0.f) {
                float rim = cov_in - ui_clampf(-1.5f - d, 0.f, 1.f);
                if (rim > 0.002f)
                    fill = ui_mix_rgb(fill, 0xFFFFFFu, sheen * rim * top_fade);
            }
            uint32_t target = ui_mix_rgb(bdr_col, fill, cov_in / cov_out);
            uint32_t bg = *row & 0xFFFFFFu;
            *row = 0xFF000000u | ui_mix_rgb(bg, target, cov_out);
        }
    }
}

static void uninst_paint(HWND h, HDC target)
{
    RECT r;
    GetClientRect(h, &r);
    if (r.right <= 0 || r.bottom <= 0)
        return;
    Img im = {0};
    if (!img_create(&im, r.right, r.bottom))
        return;
    Surf s = surf_img(&im, 0, 0);
    UninstColors c;
    uninst_colors(&c, U.theme);
    float sc = (float)(U.dpi ? U.dpi : 96) / 96.f;
    bool done = U.state == UNINST_ST_DONE, busy = U.state == UNINST_ST_BUSY;
    bool has_dir = U.dir && U.dir[0];

    d_fill(&s, r, c.paper);

    if (done) {
        ui_round_box(&s, U.icon_rc, 11.f * sc, 1.f, c.done_well_bg, c.done_well_bdr);
        float csz = (float)dip(22);
        d_icon(&s, IC_CHECK, (float)(U.icon_rc.left + U.icon_rc.right) * 0.5f - csz * 0.5f,
               (float)(U.icon_rc.top + U.icon_rc.bottom) * 0.5f - csz * 0.5f, csz, c.done_well_fg);
    }

    if (U.card_rc.right > U.card_rc.left) {
        float card_rad = 12.f * sc;
        if (!c.high) {
            RECT sh = {U.card_rc.left, U.card_rc.top + 1, U.card_rc.right, U.card_rc.bottom + 1};
            ui_round_box(&s, sh, card_rad, 0.f, c.card_shadow, c.card_shadow);
        }
        ui_round_box(&s, U.card_rc, card_rad, 1.f, c.card, c.card_bdr);
        if (has_dir) {
            ui_round_box(&s, U.row1_well, 7.f * sc, 1.f,
                         done ? c.done_well_bg : c.well_bg, done ? c.done_well_bdr : c.well_bdr);
            float fsz = (float)dip(15);
            d_icon(&s, IC_FOLDER_CLOSED, (float)(U.row1_well.left + U.row1_well.right) * 0.5f - fsz * 0.5f,
                   (float)(U.row1_well.top + U.row1_well.bottom) * 0.5f - fsz * 0.5f, fsz,
                   done ? c.done_well_fg : c.well_fg);
        }
        if (U.card_div_y > 0) {
            RECT dv = {U.card_rc.left + dip(14), U.card_div_y, U.card_rc.right - dip(14), U.card_div_y + 1};
            d_fill(&s, dv, c.hairline);
        }
        if (!done) {
            ui_round_box(&s, U.row2_well, 7.f * sc, 1.f, c.danger_well_bg, c.danger_well_bdr);
            float tsz = (float)dip(15);
            d_icon(&s, IC_TRASH, (float)(U.row2_well.left + U.row2_well.right) * 0.5f - tsz * 0.5f,
                   (float)(U.row2_well.top + U.row2_well.bottom) * 0.5f - tsz * 0.5f, tsz, c.danger_well_fg);
        }
    }

    float brad = 6.5f * sc;
    float ring_w = 1.5f * sc < 1.5f ? 1.5f : 1.5f * sc;
    for (int i = 0; i < (done ? 1 : 2); i++) {
        RECT b = U.btn[i];
        bool lit = !busy && U.hot == i, pressed = lit && U.down == i;
        if (!c.high && !(i == UBTN_OK && busy)) {
            RECT bsh = {b.left, b.top + 1, b.right, b.bottom + 1};
            ui_round_box(&s, bsh, brad, 0.f, c.card_shadow, c.card_shadow);
        }
        if (i == UBTN_OK && busy) {
            ui_round_box(&s, b, brad, 1.f, c.busy_bg, c.busy_bdr);
        } else if (i == UBTN_OK && done) {
            uint32_t top = pressed ? c.ok_top_dn : lit ? c.ok_top_hot : c.ok_top;
            uint32_t bot = pressed ? c.ok_bot_dn : lit ? c.ok_bot_hot : c.ok_bot;
            uint32_t bdr = pressed ? c.ok_bot : lit ? c.ok_bdr_hot : c.ok_bdr;
            uninst_draw_button(&s, b, brad, top, bot, bdr, c.dark ? 0.12f : 0.16f, c.high);
        } else if (i == UBTN_OK) {
            uint32_t top = pressed ? c.del_top_dn : lit ? c.del_top_hot : c.del_top;
            uint32_t bot = pressed ? c.del_bot_dn : lit ? c.del_bot_hot : c.del_bot;
            uint32_t bdr = pressed ? c.del_bot : lit ? c.del_bdr_hot : c.del_bdr;
            uninst_draw_button(&s, b, brad, top, bot, bdr, c.dark ? 0.10f : 0.14f, c.high);
        } else {
            uint32_t top = busy ? c.busy_bg : pressed ? c.sec_top_dn : lit ? c.sec_top_hot : c.sec_top;
            uint32_t bot = busy ? c.busy_bg : pressed ? c.sec_bot_dn : lit ? c.sec_bot_hot : c.sec_bot;
            uint32_t bdr = busy ? c.busy_bdr : pressed ? c.sec_bdr : lit ? c.sec_bdr_hot : c.sec_bdr;
            uninst_draw_button(&s, b, brad, top, bot, bdr, c.dark ? 0.08f : 0.0f, c.high);
        }
        if (!busy && U.keys && U.focus == i) {
            RECT fr = b;
            int pf = dip(2);
            InflateRect(&fr, pf, pf);
            uint32_t fc = (i == UBTN_CANCEL) ? c.focus_sec : done ? c.focus_ok : c.focus_del;
            ui_round_stroke(&s, fr, brad + (float)pf, ring_w, fc);
        }
    }

    int del_tw = 0, icon_sz = dip(13), icon_gap = dip(5);
    if (!done && !busy) {
        HGDIOBJ tmp_f = SelectObject(im.dc, U.f_body);
        RECT tr = {0};
        DrawTextW(im.dc, T(UNINST_BTN), -1, &tr, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
        del_tw = tr.right;
        SelectObject(im.dc, tmp_f);
        RECT b0 = U.btn[UBTN_OK];
        int gx = (b0.left + b0.right - (icon_sz + icon_gap + del_tw)) / 2;
        d_icon(&s, IC_TRASH, (float)gx, (float)(b0.top + b0.bottom) * 0.5f - (float)icon_sz * 0.5f,
               (float)icon_sz, c.on_pri);
    }

    if (U.border)
        d_frame(&s, r, 1, c.win_bdr);

    GdiFlush();
    if (!done) {
        int side = U.icon_rc.right - U.icon_rc.left;
        HICON app_ic = (HICON)LoadImageW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, side, side, 0);
        if (app_ic) {
            DrawIconEx(im.dc, U.icon_rc.left, U.icon_rc.top, app_ic, side, side, 0, NULL, DI_NORMAL);
            DestroyIcon(app_ic);
        }
    }

    HGDIOBJ old_font = SelectObject(im.dc, U.f_title);
    SetBkMode(im.dc, TRANSPARENT);
    SetTextColor(im.dc, ui_cref(c.ink));
    RECT tr = U.title_rc;
    DrawTextW(im.dc, done ? T(UNINST_DONE) : U.title, -1, &tr, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);

    SelectObject(im.dc, U.f_small);
    SetTextColor(im.dc, ui_cref(c.muted));
    RECT sr = U.sub_rc;
    DrawTextW(im.dc, U.sub, -1, &sr, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);

    if (U.card_rc.right > U.card_rc.left) {
        if (has_dir) {
            RECT r1l = U.row1_lbl;
            DrawTextW(im.dc, T(UNINST_LOCATION), -1, &r1l, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
            SelectObject(im.dc, U.f_body);
            SetTextColor(im.dc, ui_cref(c.ink));
            RECT r1v = U.row1_val;
            DrawTextW(im.dc, U.dir, -1, &r1v, DT_LEFT | DT_SINGLELINE | DT_PATH_ELLIPSIS | DT_NOPREFIX);
        }
        if (!done) {
            SelectObject(im.dc, U.f_body);
            SetTextColor(im.dc, ui_cref(c.ink));
            RECT r2t = U.row2_txt;
            DrawTextW(im.dc, U.scope, -1, &r2t, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
        }
    }

    SelectObject(im.dc, U.f_body);
    for (int i = 0; i < (done ? 1 : 2); i++) {
        RECT b = U.btn[i];
        if (i == UBTN_OK && !done && !busy) {
            int gx = (b.left + b.right - (icon_sz + icon_gap + del_tw)) / 2;
            RECT lr = {gx + icon_sz + icon_gap, b.top, b.right, b.bottom};
            SetTextColor(im.dc, ui_cref(c.on_pri));
            DrawTextW(im.dc, T(UNINST_BTN), -1, &lr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        } else {
            const WCHAR *lbl = (i == UBTN_CANCEL) ? T(TR_CANCEL)
                             : done               ? T(OK_BTN)
                                                  : T(UNINST_REMOVING);
            uint32_t fg = busy ? c.busy_fg : (i == UBTN_OK) ? c.on_pri : c.ink;
            SetTextColor(im.dc, ui_cref(fg));
            DrawTextW(im.dc, lbl, -1, &b, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
    }

    GdiFlush();
    BitBlt(target, 0, 0, r.right, r.bottom, im.dc, 0, 0, SRCCOPY);
    SelectObject(im.dc, old_font);
    img_destroy(&im);
}

static int uninst_hit(LPARAM l)
{
    if (U.state == UNINST_ST_BUSY)
        return -1;
    POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    int n = (U.state == UNINST_ST_DONE) ? 1 : 2;
    for (int i = 0; i < n; i++)
        if (PtInRect(&U.btn[i], p))
            return i;
    return -1;
}

static DWORD WINAPI uninst_worker(void *param)
{
    (void)param;
    if (U.on_uninstall)
        U.on_uninstall(U.ctx);
    if (U.hwnd && IsWindow(U.hwnd))
        PostMessageW(U.hwnd, WM_APP_UNINST_DONE, 0, 0);
    return 0;
}

static void uninst_begin(HWND h)
{
    if (U.state != UNINST_ST_CONFIRM)
        return;
    U.state = UNINST_ST_BUSY;
    U.hot = U.down = -1;
    U.keys = false;
    HMENU sys = GetSystemMenu(h, FALSE);
    if (sys)
        EnableMenuItem(sys, SC_CLOSE, MF_BYCOMMAND | MF_GRAYED);
    InvalidateRect(h, NULL, FALSE);
    UpdateWindow(h);
    U.worker = CreateThread(NULL, 0, uninst_worker, NULL, 0, NULL);
    if (!U.worker) {
        if (U.on_uninstall)
            U.on_uninstall(U.ctx);
        PostMessageW(h, WM_APP_UNINST_DONE, 0, 0);
    }
}

static LRESULT CALLBACK uninst_wnd_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_DPICHANGED:
        uninst_layout(h, HIWORD(w), (const RECT *)l, false);
        return 0;
    case WM_DISPLAYCHANGE:
        uninst_layout(h, 0, NULL, true);
        return 0;
    case WM_SETTINGCHANGE:
        if (!l || !lstrcmpW((const WCHAR *)l, L"ImmersiveColorSet") || w == SPI_SETHIGHCONTRAST) {
            uninst_apply_chrome(h);
            InvalidateRect(h, NULL, FALSE);
            return 0;
        }
        break;
    case WM_PAINT:
    case WM_PRINTCLIENT: {
        PAINTSTRUCT ps;
        HDC dc = m == WM_PAINT ? BeginPaint(h, &ps) : (HDC)w;
        uninst_paint(h, dc);
        if (m == WM_PAINT)
            EndPaint(h, &ps);
        return 0;
    }
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT && (HWND)w == h) {
            if (U.state == UNINST_ST_BUSY) {
                SetCursor(LoadCursorW(NULL, IDC_WAIT));
            } else {
                POINT p;
                GetCursorPos(&p);
                ScreenToClient(h, &p);
                SetCursor(LoadCursorW(NULL, uninst_hit(MAKELPARAM(p.x, p.y)) >= 0 ? IDC_HAND : IDC_ARROW));
            }
            return TRUE;
        }
        break;
    case WM_MOUSEMOVE: {
        int hot = uninst_hit(l);
        if (hot != U.hot) {
            U.hot = hot;
            TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
            TrackMouseEvent(&t);
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        if (U.hot != -1) {
            U.hot = -1;
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_LBUTTONDOWN: {
        bool had_keys = U.keys;
        U.down = uninst_hit(l);
        U.keys = false;
        if (U.down >= 0) {
            U.focus = U.down;
            SetCapture(h);
            InvalidateRect(h, NULL, FALSE);
        } else {
            if (had_keys)
                InvalidateRect(h, NULL, FALSE);
            if (U.state != UNINST_ST_BUSY)
                SendMessageW(h, WM_NCLBUTTONDOWN, HTCAPTION, 0);
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        int was = U.down;
        U.down = -1;
        if (GetCapture() == h)
            ReleaseCapture();
        if (was >= 0 && uninst_hit(l) == was) {
            if (U.state == UNINST_ST_DONE)
                U.result = IDOK;
            else if (was == UBTN_CANCEL)
                U.result = IDCANCEL;
            else if (was == UBTN_OK)
                uninst_begin(h);
        }
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    case WM_CAPTURECHANGED:
        U.down = -1;
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_KEYDOWN:
        if (U.state == UNINST_ST_BUSY)
            return 0;
        if (U.state == UNINST_ST_DONE) {
            if (w == VK_ESCAPE || w == VK_RETURN || w == VK_SPACE)
                U.result = IDOK;
            return 0;
        }
        if (w == VK_ESCAPE) {
            U.result = IDCANCEL;
        } else if (w == VK_RETURN || w == VK_SPACE) {
            if (U.focus == UBTN_OK)
                uninst_begin(h);
            else
                U.result = IDCANCEL;
        } else if (w == VK_TAB || w == VK_LEFT || w == VK_RIGHT) {
            U.focus ^= 1;
            U.keys = true;
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_APP_UNINST_DONE: {
        if (U.worker) {
            WaitForSingleObject(U.worker, INFINITE);
            CloseHandle(U.worker);
            U.worker = NULL;
        }
        HMENU sys = GetSystemMenu(h, FALSE);
        if (sys)
            EnableMenuItem(sys, SC_CLOSE, MF_BYCOMMAND | MF_ENABLED);
        U.state = UNINST_ST_DONE;
        U.focus = UBTN_OK;
        U.hot = U.down = -1;
        U.keys = false;
        uninst_layout(h, 0, NULL, true);
        UpdateWindow(h);
        MessageBeep(MB_ICONINFORMATION);
        return 0;
    }
    case WM_CLOSE:
        if (U.state == UNINST_ST_BUSY)
            return 0;
        U.result = (U.state == UNINST_ST_DONE) ? IDOK : IDCANCEL;
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

#ifdef PREF_TEST
void uninstall_ui_test_probe(int *state, int *focus, bool *keys, RECT *card, RECT btn[2])
{
    if (state) *state = U.state;
    if (focus) *focus = U.focus;
    if (keys) *keys = U.keys;
    if (card) *card = U.card_rc;
    if (btn) {
        btn[0] = U.btn[0];
        btn[1] = U.btn[1];
    }
}
#endif

bool uninstall_ui_run(int theme, const WCHAR *dir, void (*on_uninstall)(void *ctx), void *ctx)
{
    HINSTANCE inst = GetModuleHandleW(NULL);
    WNDCLASSW wc = {0, uninst_wnd_proc, 0, 0, inst, NULL, LoadCursorW(NULL, IDC_ARROW), NULL, NULL, UNINSTALL_CLASS};
    RegisterClassW(&wc);

    memset(&U, 0, sizeof U);
    U.theme = theme;
    U.dir = dir;
    U.on_uninstall = on_uninstall;
    U.ctx = ctx;
    U.state = UNINST_ST_CONFIRM;
    U.focus = UBTN_CANCEL;
    U.hot = U.down = -1;
    uninst_parse_copy();

    DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    HWND w = CreateWindowExW(WS_EX_APPWINDOW, UNINSTALL_CLASS, T(UNINST_TITLE), style,
                             0, 0, 1, 1, NULL, NULL, inst, NULL);
    if (!w) {
        if (MessageBoxW(NULL, T(UNINST_CONFIRM), T(UNINST_TITLE), MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES)
            return false;
        if (on_uninstall)
            on_uninstall(ctx);
        MessageBoxW(NULL, T(UNINST_DONE), T(UNINST_TITLE), MB_OK | MB_ICONINFORMATION);
        return true;
    }
    U.hwnd = w;
    uninst_layout(w, 0, NULL, false);
    uninst_apply_chrome(w);

    UINT dpi = U.dpi ? U.dpi : 96;
    HICON big_ic = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON,
                                     GetSystemMetricsForDpi(SM_CXICON, dpi),
                                     GetSystemMetricsForDpi(SM_CYICON, dpi), 0);
    HICON small_ic = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON,
                                       GetSystemMetricsForDpi(SM_CXSMICON, dpi),
                                       GetSystemMetricsForDpi(SM_CYSMICON, dpi), 0);
    if (big_ic)
        SendMessageW(w, WM_SETICON, ICON_BIG, (LPARAM)big_ic);
    if (small_ic)
        SendMessageW(w, WM_SETICON, ICON_SMALL, (LPARAM)small_ic);

    ShowWindow(w, SW_SHOW);
    SetForegroundWindow(w);
    MessageBeep(MB_ICONQUESTION);

    MSG msg;
    while (!U.result) {
        BOOL got = GetMessageW(&msg, NULL, 0, 0);
        if (got <= 0) {
            if (!got)
                PostQuitMessage((int)msg.wParam);
            U.result = (U.state == UNINST_ST_DONE) ? IDOK : IDCANCEL;
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (U.worker) {
        WaitForSingleObject(U.worker, INFINITE);
        CloseHandle(U.worker);
        U.worker = NULL;
    }
    DestroyWindow(w);
    if (big_ic)
        DestroyIcon(big_ic);
    if (small_ic)
        DestroyIcon(small_ic);
    uninst_free_fonts();
    bool ok = U.result == IDOK;
    memset(&U, 0, sizeof U);
    return ok;
}
