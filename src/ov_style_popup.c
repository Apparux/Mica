/* Anchored style popups for the annotation property bar: size slider/presets and arrow styles. */
#include "ov_style.h"
#include "ov_more.h"
#include "ui_chrome.h"
#include "lang.h"
#include <math.h>
#include <windowsx.h>

extern unsigned char O[OV_BYTES];
extern const uint32_t *ui_pal;
extern int tb_items(const void *vis, void *it);
extern void ensure_ui_font(void);
extern void refresh(void);

typedef struct { int id; RECT rc; } PopItem;
_Static_assert(sizeof(PopItem) == ITEM_BYTES, "item layout");

#define POP_CLASS L"Mica.stylepop"
enum { POP_NONE = 0, POP_SIZE = 1, POP_ARROW = 2 };
enum {
    SZ_HIT_NONE = -1,
    SZ_HIT_MINUS = 0,
    SZ_HIT_TRACK = 1,
    SZ_HIT_PLUS = 2,
    SZ_HIT_PRESET0 = 3,
    SZ_HIT_NUM_PLAIN = 7,
    SZ_HIT_NUM_OUTLINE = 8,
    SZ_HIT_NUM_CARD = 9,
    SZ_HIT_NUM_DEC = 10,
    SZ_HIT_NUM_INC = 11,
    SZ_HIT_FMT_B = 12,
    SZ_HIT_FMT_I = 13,
    SZ_HIT_FMT_U = 14,
    SZ_HIT_TC_AUTO = 15,
    SZ_HIT_TC_0 = 16,
    SZ_HIT_TC_CUSTOM = 22,
    SZ_HIT_COUNT = 23,
};

static const uint32_t kNumTextPalette[6] = {
    0x0F172Au, 0xFFFFFFu, 0xEF4444u, 0xF59E0Bu, 0x16A34Au, 0x2563EBu
};

static struct {
    HWND hwnd, owner;
    Img canvas;
    int kind;
    int w, h;
    int hover, down;
    bool dragging, drag_undo;
    bool num_mode, text_mode;
    float s, fmt_s;
    const WCHAR *const *fmt_tr;
    HFONT fmt_fonts[3];
    RECT sz_rc[SZ_HIT_COUNT];
    RECT track_line;
    RECT num_val_rc, num_label_rc;
    int div1_y, div2_y;
    RECT arrow_rc[ARROW_HEAD_COUNT];
} P;

static int get_int(int at) { int v; memcpy(&v, O + at, sizeof v); return v; }
static float get_float(int at) { float v; memcpy(&v, O + at, sizeof v); return v; }
static HWND get_hwnd(int at) { HWND h; memcpy(&h, O + at, sizeof h); return h; }
static HFONT get_font(int at) { HFONT f; memcpy(&f, O + at, sizeof f); return f; }
static int ps(int v) { return MAXI(1, (int)lroundf((float)v * P.s)); }
static COLORREF cref(uint32_t c) { return RGB((c >> 16) & 255, (c >> 8) & 255, c & 255); }

static void free_fmt_fonts(void)
{
    for (int i = 0; i < 3; i++) {
        if (P.fmt_fonts[i]) {
            DeleteObject(P.fmt_fonts[i]);
            P.fmt_fonts[i] = NULL;
        }
    }
    P.fmt_s = 0.f;
    P.fmt_tr = NULL;
}

static void ensure_fmt_fonts(void)
{
    if (P.fmt_fonts[0] && P.fmt_s == P.s && P.fmt_tr == g_tr)
        return;
    free_fmt_fonts();
    int px = MAXI(10, ps(12));
    const WCHAR *face = (g_tr && g_tr[S_FONT]) ? g_tr[S_FONT] : L"Segoe UI";
    for (int i = 0; i < 3; i++) {
        P.fmt_fonts[i] = CreateFontW(-px, 0, 0, 0, i == 0 ? FW_BOLD : FW_NORMAL,
                                     i == 1 ? 1 : 0, i == 2 ? 1 : 0, 0,
                                     DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                     CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
    }
    P.fmt_s = P.s;
    P.fmt_tr = g_tr;
}

bool ov_style_popup_visible(void)
{
    return P.hwnd && IsWindowVisible(P.hwnd) && P.kind != POP_NONE;
}

int ov_style_popup_kind(void)
{
    return ov_style_popup_visible() ? P.kind : POP_NONE;
}

void ov_style_popup_hide(void)
{
    P.kind = POP_NONE;
    P.hover = P.down = -1;
    P.dragging = P.drag_undo = false;
    if (!P.hwnd)
        return;
    if (GetCapture() == P.hwnd)
        ReleaseCapture();
    if (IsWindowVisible(P.hwnd))
        ShowWindow(P.hwnd, SW_HIDE);
}

void ov_popup_hide_all(void)
{
    ov_more_hide();
    ov_style_popup_hide();
}

void ov_popup_hide_except(int id)
{
    if (id != B_MORE)
        ov_more_hide();
    int keep = id == B_SIZE ? POP_SIZE : id == B_ARROW_HEAD ? POP_ARROW : POP_NONE;
    if (keep != P.kind)
        ov_style_popup_hide();
}

bool ov_popup_dismiss_top(void)
{
    if (ov_style_popup_visible()) {
        ov_style_popup_hide();
        return true;
    }
    if (ov_more_visible()) {
        ov_more_hide();
        return true;
    }
    return false;
}

static int hit_test(POINT pt)
{
    if (P.kind == POP_SIZE) {
        for (int i = 0; i < SZ_HIT_COUNT; i++)
            if (!IsRectEmpty(&P.sz_rc[i]) && PtInRect(&P.sz_rc[i], pt))
                return i;
    } else if (P.kind == POP_ARROW) {
        for (int i = 0; i < ARROW_HEAD_COUNT; i++)
            if (PtInRect(&P.arrow_rc[i], pt))
                return i;
    }
    return -1;
}

static int slider_val_from_x(int x)
{
    int min_v = 1, max_v = 30, step = 1, presets[4];
    bool lens = false;
    ov_style_size_info(&min_v, &max_v, &step, presets, &lens);
    int x0 = P.track_line.left, x1 = P.track_line.right;
    if (x1 <= x0)
        return min_v;
    float t = CLAMPI((float)(x - x0) / (float)(x1 - x0), 0.f, 1.f);
    int v = min_v + (int)lroundf(t * (float)(max_v - min_v));
    if (step > 1) {
        int off = ((v - min_v + step / 2) / step) * step;
        v = CLAMPI(min_v + off, min_v, max_v);
    }
    return v;
}

static void render_popup(const POINT *pos)
{
    if (!P.hwnd || P.kind == POP_NONE || P.w <= 0 || P.h <= 0)
        return;
    if (P.canvas.w != P.w || P.canvas.h != P.h) {
        img_destroy(&P.canvas);
        img_create(&P.canvas, P.w, P.h);
    }
    if (!P.canvas.px)
        return;

    RECT rc = {0, 0, P.w, P.h};
    Surf s = surf_img(&P.canvas, 0, 0);
    float card_rad = 10.f * P.s, btn_rad = 7.f * P.s;
    ui_round_panel(&s, rc, card_rad, ui_pal[P_BG], ui_pal[P_EDGE], true);

    HFONT font = get_font(OV_FONT_UI);
    if (!font)
        font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    HGDIOBJ old_font = SelectObject(P.canvas.dc, font);
    SetBkMode(P.canvas.dc, TRANSPARENT);

    if (P.kind == POP_SIZE) {
        int min_v = 1, max_v = 30, step = 1, presets[4] = {2, 4, 8, 16};
        bool lens = false;
        int cur = ov_style_size_info(&min_v, &max_v, &step, presets, &lens);

        /* Stepper buttons (- / +) */
        for (int b = 0; b < 2; b++) {
            int idx = b == 0 ? SZ_HIT_MINUS : SZ_HIT_PLUS;
            RECT br = P.sz_rc[idx];
            bool dis = (b == 0 && cur <= min_v) || (b == 1 && cur >= max_v);
            bool hov = !dis && P.hover == idx;
            bool dn = !dis && P.down == idx && hov;
            if (hov || dn)
                ui_round_fill(&s, br, btn_rad, ui_pal[dn ? P_DOWN : P_HOVER], 255);
            float cx = (br.left + br.right) * 0.5f, cy = (br.top + br.bottom) * 0.5f;
            float arm = 4.2f * P.s;
            float w = MAXI(1.5f, 1.5f * P.s);
            uint32_t fg = ui_pal[dis ? P_ICON_OFF : P_ICON];
            d_line(&s, cx - arm, cy, cx + arm, cy, w, fg, 255);
            if (b == 1)
                d_line(&s, cx, cy - arm, cx, cy + arm, w, fg, 255);
        }

        /* Slider track & thumb */
        float t = max_v > min_v ? CLAMPI((float)(cur - min_v) / (float)(max_v - min_v), 0.f, 1.f) : 0.f;
        int x0 = P.track_line.left, x1 = P.track_line.right;
        int ty = (P.track_line.top + P.track_line.bottom) / 2;
        int th = MAXI(2, ps(4));
        RECT tr_bg = {x0, ty - th / 2, x1, ty - th / 2 + th};
        ui_round_fill(&s, tr_bg, (float)th * 0.5f, ui_pal[P_SEP], 255);
        int tx = x0 + (int)lroundf(t * (float)(x1 - x0));
        if (tx > x0) {
            RECT tr_fg = {x0, tr_bg.top, tx, tr_bg.bottom};
            ui_round_fill(&s, tr_fg, (float)th * 0.5f, ui_pal[P_ICON_ON], 255);
        }
        float thumb_r = (P.dragging || P.hover == SZ_HIT_TRACK) ? 6.5f * P.s : 5.8f * P.s;
        d_disc(&s, (float)tx, (float)ty, thumb_r + 1.2f * P.s, ui_pal[P_BG], 255);
        d_disc(&s, (float)tx, (float)ty, thumb_r, ui_pal[P_ICON_ON], 255);
        d_disc(&s, (float)tx, (float)ty, thumb_r * 0.42f, 0xFFFFFF, 255);

        /* Numeric readout */
        WCHAR val_txt[16];
        wsprintfW(val_txt, lens ? L"\x00D7%d" : L"%dpx", cur);
        RECT vr = {P.sz_rc[SZ_HIT_PLUS].right + ps(4), P.sz_rc[SZ_HIT_PLUS].top,
                   P.w - ps(8), P.sz_rc[SZ_HIT_PLUS].bottom};
        SetTextColor(P.canvas.dc, cref(ui_pal[P_NOTE]));
        DrawTextW(P.canvas.dc, val_txt, -1, &vr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

        /* Preset pills */
        for (int i = 0; i < 4; i++) {
            int idx = SZ_HIT_PRESET0 + i;
            RECT pr = P.sz_rc[idx];
            bool act = cur == presets[i];
            bool hov = P.hover == idx;
            bool dn = P.down == idx && hov;
            uint32_t bg = act ? ui_pal[P_ON] : dn ? ui_pal[P_DOWN] : hov ? ui_pal[P_HOVER] : ui_pal[P_SEP];
            int alpha = (act || hov || dn) ? 255 : 95;
            ui_round_fill(&s, pr, btn_rad, bg, alpha);
            WCHAR ptxt[12];
            wsprintfW(ptxt, lens ? L"\x00D7%d" : L"%d", presets[i]);
            SetTextColor(P.canvas.dc, cref(ui_pal[act ? P_ICON_ON : P_ICON]));
            DrawTextW(P.canvas.dc, ptxt, -1, &pr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }

        if (P.text_mode || P.num_mode) {
            ensure_fmt_fonts();
            int pad = ps(8);
            d_fill(&s, (RECT){pad, P.div1_y, P.w - pad, P.div1_y + 1}, ui_pal[P_SEP]);
        }

        if (P.num_mode) {
            int cur_style = ov_number_active_style();
            static const int kStyleIds[3] = {S_NUM_STYLE_PLAIN, S_NUM_STYLE_OUTLINE, S_NUM_STYLE_CARD};
            for (int i = 0; i < 3; i++) {
                int idx = SZ_HIT_NUM_PLAIN + i;
                RECT sr = P.sz_rc[idx];
                bool act = (cur_style == i);
                bool hov = P.hover == idx;
                bool dn = P.down == idx && hov;
                uint32_t bg = act ? ui_pal[P_ON] : dn ? ui_pal[P_DOWN] : hov ? ui_pal[P_HOVER] : ui_pal[P_SEP];
                int alpha = (act || hov || dn) ? 255 : 95;
                ui_round_fill(&s, sr, btn_rad, bg, alpha);
                SetTextColor(P.canvas.dc, cref(ui_pal[act ? P_ICON_ON : P_ICON]));
                DrawTextW(P.canvas.dc, g_tr[kStyleIds[i]], -1, &sr,
                          DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
            }
        }

        if (P.text_mode || P.num_mode) {
            int tstyle = ov_text_active_style();
            static const WCHAR *const kFmtLabels[3] = {L"B", L"I", L"U"};
            for (int i = 0; i < 3; i++) {
                int idx = SZ_HIT_FMT_B + i;
                RECT fr = P.sz_rc[idx];
                bool act = (tstyle & (1 << i)) != 0;
                bool hov = P.hover == idx;
                bool dn = P.down == idx && hov;
                uint32_t bg = act ? ui_pal[P_ON] : dn ? ui_pal[P_DOWN] : hov ? ui_pal[P_HOVER] : ui_pal[P_SEP];
                int alpha = (act || hov || dn) ? 255 : 95;
                ui_round_fill(&s, fr, btn_rad, bg, alpha);
                HGDIOBJ f_prev = P.fmt_fonts[i] ? SelectObject(P.canvas.dc, P.fmt_fonts[i]) : NULL;
                SetTextColor(P.canvas.dc, cref(ui_pal[act ? P_ICON_ON : P_ICON]));
                DrawTextW(P.canvas.dc, kFmtLabels[i], -1, &fr,
                          DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                if (f_prev)
                    SelectObject(P.canvas.dc, f_prev);
            }
        }

        if (P.num_mode) {
            int pad = ps(8);
            int cur_tc = ov_number_active_text_color();
            RECT ar = P.sz_rc[SZ_HIT_TC_AUTO];
            bool a_act = (cur_tc < 0);
            bool a_hov = P.hover == SZ_HIT_TC_AUTO;
            bool a_dn = P.down == SZ_HIT_TC_AUTO && a_hov;
            uint32_t abg = a_act ? ui_pal[P_ON] : a_dn ? ui_pal[P_DOWN] : a_hov ? ui_pal[P_HOVER] : ui_pal[P_SEP];
            ui_round_fill(&s, ar, btn_rad, abg, (a_act || a_hov || a_dn) ? 255 : 95);
            SetTextColor(P.canvas.dc, cref(ui_pal[a_act ? P_ICON_ON : P_ICON]));
            DrawTextW(P.canvas.dc, g_tr[S_NUM_TEXT_AUTO], -1, &ar,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);

            bool matched_preset = false;
            int sw_side = ps(15);
            for (int i = 0; i < 6; i++) {
                int idx = SZ_HIT_TC_0 + i;
                RECT cell = P.sz_rc[idx];
                bool sel = (cur_tc >= 0 && (uint32_t)cur_tc == kNumTextPalette[i]);
                if (sel) matched_preset = true;
                if (P.hover == idx || P.down == idx)
                    ui_round_fill(&s, cell, btn_rad, ui_pal[P.down == idx ? P_DOWN : P_HOVER], 255);
                int sx = (cell.left + cell.right - sw_side) / 2;
                int sy = (cell.top + cell.bottom - sw_side) / 2;
                RECT sr = {sx, sy, sx + sw_side, sy + sw_side};
                ui_swatch_draw(&s, sr, 4.f * P.s, kNumTextPalette[i], ui_pal[P_SWATCH],
                               ui_pal[P_BG], ui_pal[P_RING], sel, P.s);
            }
            {
                RECT cell = P.sz_rc[SZ_HIT_TC_CUSTOM];
                bool c_sel = (cur_tc >= 0 && !matched_preset);
                uint32_t c_col = c_sel ? (uint32_t)cur_tc : 0x7C3AEDu;
                if (P.hover == SZ_HIT_TC_CUSTOM || P.down == SZ_HIT_TC_CUSTOM)
                    ui_round_fill(&s, cell, btn_rad, ui_pal[P.down == SZ_HIT_TC_CUSTOM ? P_DOWN : P_HOVER], 255);
                int sx = (cell.left + cell.right - sw_side) / 2;
                int sy = (cell.top + cell.bottom - sw_side) / 2;
                RECT sr = {sx, sy, sx + sw_side, sy + sw_side};
                ui_swatch_draw(&s, sr, 4.f * P.s, c_col, ui_pal[P_SWATCH],
                               ui_pal[P_BG], ui_pal[P_RING], c_sel, P.s);
                float cx = (sr.left + sr.right) * 0.5f, cy = (sr.top + sr.bottom) * 0.5f;
                int lum = (int)(((c_col >> 16) & 255u) * 3u + ((c_col >> 8) & 255u) * 6u + (c_col & 255u));
                uint32_t ink = lum > 1275 ? 0u : 0xFFFFFFu;
                float arm = (float)(sr.right - sr.left) * 0.25f;
                d_line(&s, cx - arm, cy, cx + arm, cy, 1.5f * P.s, ink, 255);
                d_line(&s, cx, cy - arm, cx, cy + arm, 1.5f * P.s, ink, 255);
            }

            d_fill(&s, (RECT){pad, P.div2_y, P.w - pad, P.div2_y + 1}, ui_pal[P_SEP]);
            SetTextColor(P.canvas.dc, cref(ui_pal[P_NOTE]));
            DrawTextW(P.canvas.dc, g_tr[S_NUM_VALUE_LABEL], -1, &P.num_label_rc,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);

            int nval = ov_number_display_val();
            for (int b = 0; b < 2; b++) {
                int idx = b == 0 ? SZ_HIT_NUM_DEC : SZ_HIT_NUM_INC;
                RECT br = P.sz_rc[idx];
                bool dis = (b == 0 && nval <= 1) || (b == 1 && nval >= 999);
                bool hov = !dis && P.hover == idx;
                bool dn = !dis && P.down == idx && hov;
                uint32_t bg = dn ? ui_pal[P_DOWN] : hov ? ui_pal[P_HOVER] : ui_pal[P_SEP];
                int alpha = (hov || dn) ? 255 : 95;
                ui_round_fill(&s, br, btn_rad, bg, alpha);
                float cx = (br.left + br.right) * 0.5f, cy = (br.top + br.bottom) * 0.5f;
                float arm = 4.0f * P.s;
                float w = MAXI(1.5f, 1.5f * P.s);
                uint32_t fg = ui_pal[dis ? P_ICON_OFF : P_ICON];
                d_line(&s, cx - arm, cy, cx + arm, cy, w, fg, 255);
                if (b == 1)
                    d_line(&s, cx, cy - arm, cx, cy + arm, w, fg, 255);
            }
            WCHAR ntxt[16];
            wsprintfW(ntxt, L"%d", nval);
            SetTextColor(P.canvas.dc, cref(ui_pal[P_ICON]));
            DrawTextW(P.canvas.dc, ntxt, -1, &P.num_val_rc,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
    } else if (P.kind == POP_ARROW) {
        int cur_head = ov_style_arrow_head();
        int icon_w = ps(34), pad_x = ps(10), gap = ps(8);
        for (int i = 0; i < ARROW_HEAD_COUNT; i++) {
            RECT r = P.arrow_rc[i];
            bool act = i == cur_head;
            bool hov = P.hover == i;
            bool dn = P.down == i && hov;
            if (act || hov || dn)
                ui_round_fill(&s, r, btn_rad, ui_pal[act ? P_ON : dn ? P_DOWN : P_HOVER], 255);
            uint32_t fg = ui_pal[act ? P_ICON_ON : P_ICON];
            RECT ir = {r.left + pad_x, r.top + ps(4), r.left + pad_x + icon_w, r.bottom - ps(4)};
            ov_arrow_icon_draw(&s, ir, i, fg, P.s);
            RECT tr = {ir.right + gap, r.top, r.right - pad_x, r.bottom};
            SetTextColor(P.canvas.dc, cref(fg));
            DrawTextW(P.canvas.dc, g_tr[S_ARROW_HEAD_0 + i], -1, &tr,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        }
    }

    GdiFlush();
    SelectObject(P.canvas.dc, old_font);
    ui_round_mask_alpha(&s, rc, card_rad, 255);
    SIZE sz = {P.w, P.h};
    POINT src = {0, 0};
    BLENDFUNCTION bf = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(P.hwnd, NULL, (POINT *)pos, &sz, P.canvas.dc, &src, 0, &bf, ULW_ALPHA);
}

void ov_style_popup_sync(void)
{
    if (ov_style_popup_visible() && P.kind == POP_SIZE)
        render_popup(NULL);
}

static LRESULT CALLBACK pop_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps_paint;
        BeginPaint(h, &ps_paint);
        EndPaint(h, &ps_paint);
        return 0;
    }
    case WM_MOUSEMOVE: {
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (P.dragging && P.kind == POP_SIZE) {
            int cur = ov_style_prop_size();
            int v = slider_val_from_x(pt.x);
            if (v != cur) {
                ov_style_set_size(v, !P.drag_undo);
                P.drag_undo = true;
                refresh();
                render_popup(NULL);
            }
            return 0;
        }
        int at = hit_test(pt);
        if (at != P.hover) {
            P.hover = at;
            render_popup(NULL);
        }
        TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (!P.dragging && P.hover != -1) {
            P.hover = -1;
            render_popup(NULL);
        }
        return 0;
    case WM_LBUTTONDOWN: {
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        int at = hit_test(pt);
        P.down = at;
        if (P.kind == POP_SIZE && at == SZ_HIT_TRACK) {
            P.dragging = true;
            P.drag_undo = false;
            SetCapture(h);
            int cur = ov_style_prop_size();
            int v = slider_val_from_x(pt.x);
            if (v != cur) {
                ov_style_set_size(v, true);
                P.drag_undo = true;
                refresh();
            }
            render_popup(NULL);
            return 0;
        }
        if (at >= 0)
            SetCapture(h);
        render_popup(NULL);
        return 0;
    }
    case WM_LBUTTONUP: {
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (P.dragging) {
            P.dragging = false;
            P.drag_undo = false;
            P.down = -1;
            if (GetCapture() == h)
                ReleaseCapture();
            P.hover = hit_test(pt);
            render_popup(NULL);
            return 0;
        }
        int was = P.down, at = hit_test(pt);
        P.down = -1;
        if (GetCapture() == h)
            ReleaseCapture();
        if (was >= 0 && was == at) {
            if (P.kind == POP_SIZE) {
                if (at == SZ_HIT_MINUS) {
                    ov_style_size_step(-1);
                    refresh();
                    render_popup(NULL);
                } else if (at == SZ_HIT_PLUS) {
                    ov_style_size_step(1);
                    refresh();
                    render_popup(NULL);
                } else if (at >= SZ_HIT_PRESET0 && at < SZ_HIT_PRESET0 + 4) {
                    int min_v = 1, max_v = 30, step = 1, presets[4] = {2, 4, 8, 16};
                    bool lens = false;
                    ov_style_size_info(&min_v, &max_v, &step, presets, &lens);
                    ov_style_set_size(presets[at - SZ_HIT_PRESET0], true);
                    ov_style_popup_hide();
                    refresh();
                } else if (P.num_mode && at >= SZ_HIT_NUM_PLAIN && at <= SZ_HIT_NUM_CARD) {
                    bool keep_open = ov_number_set_style(at - SZ_HIT_NUM_PLAIN);
                    if (!keep_open)
                        ov_style_popup_hide();
                    refresh();
                    if (keep_open)
                        render_popup(NULL);
                } else if (P.num_mode && (at == SZ_HIT_NUM_DEC || at == SZ_HIT_NUM_INC)) {
                    ov_number_step(at == SZ_HIT_NUM_INC ? 1 : -1);
                    refresh();
                    render_popup(NULL);
                } else if ((P.text_mode || P.num_mode) && at >= SZ_HIT_FMT_B && at <= SZ_HIT_FMT_U) {
                    ov_text_toggle_style(1 << (at - SZ_HIT_FMT_B));
                    refresh();
                    render_popup(NULL);
                } else if (P.num_mode && at == SZ_HIT_TC_AUTO) {
                    ov_number_set_text_color(-1);
                    refresh();
                    render_popup(NULL);
                } else if (P.num_mode && at >= SZ_HIT_TC_0 && at < SZ_HIT_TC_CUSTOM) {
                    ov_number_set_text_color((int)kNumTextPalette[at - SZ_HIT_TC_0]);
                    refresh();
                    render_popup(NULL);
                } else if (P.num_mode && at == SZ_HIT_TC_CUSTOM) {
                    HWND own = P.owner ? P.owner : get_hwnd(OV_HWND);
                    ov_style_popup_hide();
                    if (ov_number_choose_text_color(own))
                        refresh();
                }
            } else if (P.kind == POP_ARROW) {
                ov_style_set_arrow_head(at);
                ov_style_popup_hide();
                refresh();
            }
        } else {
            render_popup(NULL);
        }
        return 0;
    }
    case WM_RBUTTONUP:
        ov_style_popup_hide();
        refresh();
        return 0;
    case WM_MOUSEWHEEL: {
        if (P.kind == POP_SIZE) {
            int delta = GET_WHEEL_DELTA_WPARAM(wp);
            if (delta != 0) {
                ov_style_size_step(delta > 0 ? 1 : -1);
                refresh();
                render_popup(NULL);
            }
            return 0;
        }
        break;
    }
    case WM_CAPTURECHANGED:
        P.down = -1;
        P.dragging = false;
        P.drag_undo = false;
        render_popup(NULL);
        return 0;
    case WM_DESTROY:
        P.hwnd = NULL;
        P.owner = NULL;
        P.kind = POP_NONE;
        free_fmt_fonts();
        img_destroy(&P.canvas);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

static bool build_layout(int kind)
{
    P.s = get_float(OV_S);
    if (P.s <= 0.f)
        P.s = 1.f;
    ensure_ui_font();

    if (kind == POP_SIZE) {
        extern int prop_tool(void);
        memset(P.sz_rc, 0, sizeof P.sz_rc);
        P.num_mode = get_int(OV_TE_ON) ? ov_number_te_active() : (prop_tool() == T_NUMBER);
        P.text_mode = get_int(OV_TE_ON) ? !ov_number_te_active() : (prop_tool() == T_TEXT);
        int pad = ps(8), gap = ps(6), row_h = ps(28), btn_w = ps(24);
        P.w = P.num_mode ? ps(250) : ps(218);
        int y0 = pad, y1 = pad + row_h + ps(8);
        P.sz_rc[SZ_HIT_MINUS] = (RECT){pad, y0, pad + btn_w, y0 + row_h};
        int track_l = P.sz_rc[SZ_HIT_MINUS].right + gap;
        int track_w = P.num_mode ? ps(136) : ps(104);
        P.sz_rc[SZ_HIT_TRACK] = (RECT){track_l, y0, track_l + track_w, y0 + row_h};
        int thumb_pad = ps(7);
        P.track_line = (RECT){track_l + thumb_pad, y0, track_l + track_w - thumb_pad, y0 + row_h};
        int plus_l = P.sz_rc[SZ_HIT_TRACK].right + gap;
        P.sz_rc[SZ_HIT_PLUS] = (RECT){plus_l, y0, plus_l + btn_w, y0 + row_h};

        int pw = (P.w - pad * 2 - gap * 3) / 4;
        int px = pad;
        for (int i = 0; i < 4; i++) {
            int r = (i == 3) ? (P.w - pad) : (px + pw);
            P.sz_rc[SZ_HIT_PRESET0 + i] = (RECT){px, y1, r, y1 + row_h};
            px += pw + gap;
        }
        if (P.num_mode) {
            P.div1_y = y1 + row_h + ps(7);
            int y2 = P.div1_y + 1 + ps(7);
            int sgap = ps(5);
            int sw = (P.w - pad * 2 - sgap * 2) / 3;
            int sx = pad;
            for (int i = 0; i < 3; i++) {
                int r = (i == 2) ? (P.w - pad) : (sx + sw);
                P.sz_rc[SZ_HIT_NUM_PLAIN + i] = (RECT){sx, y2, r, y2 + row_h};
                sx += sw + sgap;
            }
            int y3 = y2 + row_h + ps(6);
            int fmt_h = ps(26);
            int fx = pad;
            for (int i = 0; i < 3; i++) {
                int r = (i == 2) ? (P.w - pad) : (fx + sw);
                P.sz_rc[SZ_HIT_FMT_B + i] = (RECT){fx, y3, r, y3 + fmt_h};
                fx += sw + sgap;
            }
            int y4 = y3 + fmt_h + ps(6);
            int tc_h = ps(24), auto_w = ps(44), cell_w = ps(22), tc_gap = ps(4);
            P.sz_rc[SZ_HIT_TC_AUTO] = (RECT){pad, y4, pad + auto_w, y4 + tc_h};
            int cx = P.w - pad - cell_w * 7 - tc_gap * 6;
            for (int i = 0; i < 7; i++) {
                P.sz_rc[SZ_HIT_TC_0 + i] = (RECT){cx, y4, cx + cell_w, y4 + tc_h};
                cx += cell_w + tc_gap;
            }
            P.div2_y = y4 + tc_h + ps(7);
            int y5 = P.div2_y + 1 + ps(7);
            int ngap = ps(4), vw = ps(36);
            int inc_l = P.w - pad - btn_w;
            P.sz_rc[SZ_HIT_NUM_INC] = (RECT){inc_l, y5, P.w - pad, y5 + row_h};
            P.num_val_rc = (RECT){inc_l - ngap - vw, y5, inc_l - ngap, y5 + row_h};
            P.sz_rc[SZ_HIT_NUM_DEC] = (RECT){P.num_val_rc.left - ngap - btn_w, y5, P.num_val_rc.left - ngap, y5 + row_h};
            P.num_label_rc = (RECT){pad + ps(2), y5, P.sz_rc[SZ_HIT_NUM_DEC].left - ps(6), y5 + row_h};
            P.h = y5 + row_h + pad;
        } else if (P.text_mode) {
            P.div1_y = y1 + row_h + ps(7);
            int y2 = P.div1_y + 1 + ps(7);
            int fmt_h = ps(26), sgap = ps(6);
            int sw = (P.w - pad * 2 - sgap * 2) / 3;
            int fx = pad;
            for (int i = 0; i < 3; i++) {
                int r = (i == 2) ? (P.w - pad) : (fx + sw);
                P.sz_rc[SZ_HIT_FMT_B + i] = (RECT){fx, y2, r, y2 + fmt_h};
                fx += sw + sgap;
            }
            P.h = y2 + fmt_h + pad;
        } else {
            P.h = pad * 2 + row_h * 2 + ps(8);
        }
        return true;
    }

    if (kind == POP_ARROW) {
        HFONT font = get_font(OV_FONT_UI);
        if (!font)
            font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        HDC dc = GetDC(NULL);
        HGDIOBJ old = dc ? SelectObject(dc, font) : NULL;
        int max_text = ps(68);
        for (int i = 0; i < ARROW_HEAD_COUNT; i++) {
            const WCHAR *name = g_tr[S_ARROW_HEAD_0 + i];
            if (dc && name) {
                SIZE sz = {0};
                if (GetTextExtentPoint32W(dc, name, lstrlenW(name), &sz) && sz.cx > max_text)
                    max_text = sz.cx;
            }
        }
        if (dc) {
            SelectObject(dc, old);
            ReleaseDC(NULL, dc);
        }
        int pad = ps(6), row_h = ps(30), icon_w = ps(34), pad_x = ps(10), gap = ps(8);
        P.w = CLAMPI(pad * 2 + pad_x * 2 + icon_w + gap + max_text, ps(148), ps(260));
        int y = pad;
        for (int i = 0; i < ARROW_HEAD_COUNT; i++) {
            P.arrow_rc[i] = (RECT){pad, y, P.w - pad, y + row_h};
            y += row_h;
        }
        P.h = y + pad;
        return true;
    }
    return false;
}

static bool overlaps_any(RECT r, RECT a, RECT b)
{
    RECT tmp;
    if (!IsRectEmpty(&a) && IntersectRect(&tmp, &r, &a))
        return true;
    if (!IsRectEmpty(&b) && IntersectRect(&tmp, &r, &b))
        return true;
    return false;
}

void ov_style_popup_toggle(int kind)
{
    if (ov_style_popup_visible() && P.kind == kind) {
        ov_style_popup_hide();
        return;
    }
    ov_more_hide();
    HWND owner = get_hwnd(OV_HWND);
    if (!owner || !build_layout(kind))
        return;
    if (P.hwnd && P.owner != owner)
        DestroyWindow(P.hwnd);
    if (!P.hwnd) {
        HINSTANCE inst = GetModuleHandleW(NULL);
        WNDCLASSW wc = {0};
        wc.lpfnWndProc = pop_proc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
        wc.lpszClassName = POP_CLASS;
        RegisterClassW(&wc);
        P.hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST, POP_CLASS, NULL,
                                 WS_POPUP, 0, 0, 0, 0, owner, NULL, inst, NULL);
        if (!P.hwnd)
            return;
        P.owner = owner;
    }

    int target_id = kind == POP_SIZE ? B_SIZE : B_ARROW_HEAD;
    PopItem items[TB_ITEMS + 24];
    int n = tb_items(O + OV_VIS, items);
    RECT btn = {0}, tb = {0}, pb = {0};
    memcpy(&tb, O + OV_VIS + VIS_TB, sizeof tb);
    memcpy(&pb, O + OV_VIS + VIS_PB, sizeof pb);
    for (int i = 0; i < n; i++) {
        if (items[i].id == target_id) {
            btn = items[i].rc;
            break;
        }
    }
    if (IsRectEmpty(&btn))
        btn = !IsRectEmpty(&pb) ? pb : tb;
    int vx = get_int(OV_SHOT + SHOT_VX), vy = get_int(OV_SHOT + SHOT_VY);
    OffsetRect(&btn, vx, vy);
    OffsetRect(&tb, vx, vy);
    if (!IsRectEmpty(&pb))
        OffsetRect(&pb, vx, vy);

    MONITORINFO mi = {sizeof mi};
    GetMonitorInfoW(MonitorFromRect(&btn, MONITOR_DEFAULTTONEAREST), &mi);
    RECT work = mi.rcWork;
    int gap = ps(6);
    int x = CLAMPI(btn.left, work.left + gap, MAXI(work.left + gap, work.right - gap - P.w));
    int cand_y[4], nc = 0;
    if (!IsRectEmpty(&pb) && pb.top >= tb.bottom) {
        cand_y[nc++] = pb.bottom + gap;
        cand_y[nc++] = tb.top - gap - P.h;
        cand_y[nc++] = pb.top - gap - P.h;
    } else if (!IsRectEmpty(&pb) && pb.bottom <= tb.top) {
        cand_y[nc++] = pb.top - gap - P.h;
        cand_y[nc++] = tb.bottom + gap;
        cand_y[nc++] = pb.bottom + gap;
    } else {
        cand_y[nc++] = pb.bottom + gap;
        cand_y[nc++] = pb.top - gap - P.h;
    }
    int y = CLAMPI(cand_y[0], work.top + gap, MAXI(work.top + gap, work.bottom - gap - P.h));
    for (int i = 0; i < nc; i++) {
        RECT r = {x, cand_y[i], x + P.w, cand_y[i] + P.h};
        if (r.top >= work.top + gap && r.bottom <= work.bottom - gap && !overlaps_any(r, tb, pb)) {
            y = r.top;
            break;
        }
    }

    P.kind = kind;
    P.hover = P.down = -1;
    P.dragging = P.drag_undo = false;
    POINT pos = {x, y};
    render_popup(&pos);
    SetWindowPos(P.hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}
