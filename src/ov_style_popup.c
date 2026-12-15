/* Anchored style popups for the annotation property bar: size slider/presets and arrow styles. */
#include "ov_style.h"
#include "ov_more.h"
#include "ui_chrome.h"
#include "lang.h"
#include "font_list.h"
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
    SZ_HIT_FONT = 23,
    SZ_HIT_COUNT = 24,
    FP_HIT_BACK = 1000,
    FP_HIT_PILL0 = 1001,
    FP_HIT_PILL1 = 1002,
    FP_HIT_PILL2 = 1003,
    FP_HIT_SB = 1004,
    FP_HIT_ROW_BASE = 2000,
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
    bool font_view;
    int font_filter;
    bool font_has_script;
    int *font_idx;
    int font_idx_cap;
    int font_count;
    int font_rec_count;
    int font_scroll;
    int font_max_scroll;
    int font_content_h;
    int font_row_h;
    int font_sep_h;
    bool font_sb_drag;
    int font_sb_drag_y0;
    int font_sb_scroll0;
    float s, fmt_s;
    uint32_t fmt_gen;
    HFONT fmt_fonts[3];
    RECT sz_rc[SZ_HIT_COUNT];
    RECT track_line;
    RECT num_val_rc, num_label_rc;
    int div1_y, div2_y;
    RECT fp_back_rc, fp_title_rc;
    RECT fp_pill_rc[3];
    int fp_pill_filter[3];
    int fp_pill_cnt;
    int fp_hdr_div_y;
    RECT fp_list_rc;
    RECT fp_sb_track_rc;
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
    P.fmt_gen = 0;
}

static void ensure_fmt_fonts(void)
{
    if (P.fmt_fonts[0] && P.fmt_s == P.s && P.fmt_gen == g_ui_font_gen)
        return;
    free_fmt_fonts();
    int px = MAXI(10, ps(12));
    const WCHAR *face = ui_font_face();
    if (!face || !face[0])
        face = L"Segoe UI";
    for (int i = 0; i < 3; i++) {
        P.fmt_fonts[i] = CreateFontW(-px, 0, 0, 0, i == 0 ? FW_BOLD : FW_NORMAL,
                                     i == 1 ? 1 : 0, i == 2 ? 1 : 0, 0,
                                     DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                     CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
    }
    P.fmt_s = P.s;
    P.fmt_gen = g_ui_font_gen;
}

static bool fp_has_divider(void)
{
    return P.font_rec_count > 0 && P.font_count > P.font_rec_count;
}

static int fp_row_y(int row)
{
    int y = row * P.font_row_h;
    if (fp_has_divider() && row > P.font_rec_count)
        y += P.font_sep_h;
    return y;
}

static int fp_div_y(void)
{
    return (1 + P.font_rec_count) * P.font_row_h + P.font_sep_h / 2;
}

static int fp_row_at_content_y(int cy)
{
    if (cy < 0 || cy >= P.font_content_h || P.font_row_h <= 0)
        return -1;
    if (fp_has_divider()) {
        int div_top = (1 + P.font_rec_count) * P.font_row_h;
        if (cy >= div_top && cy < div_top + P.font_sep_h)
            return -1;
        if (cy >= div_top + P.font_sep_h)
            cy -= P.font_sep_h;
    }
    int r = cy / P.font_row_h;
    return (r >= 0 && r <= P.font_count) ? r : -1;
}

static RECT fp_sb_thumb(void)
{
    if (P.font_max_scroll <= 0)
        return (RECT){0};
    int th = P.fp_sb_track_rc.bottom - P.fp_sb_track_rc.top;
    int vh = P.fp_list_rc.bottom - P.fp_list_rc.top;
    if (th <= 0 || vh <= 0)
        return (RECT){0};
    int thumb_h = MAXI(ps(22), (int)((int64_t)th * (int64_t)vh / MAXI(1, P.font_content_h)));
    if (thumb_h > th)
        thumb_h = th;
    int range = th - thumb_h;
    int ty = P.fp_sb_track_rc.top + (range > 0 ? (int)((int64_t)P.font_scroll * (int64_t)range / P.font_max_scroll) : 0);
    int pad_x = ps(2);
    return (RECT){P.fp_sb_track_rc.left + pad_x, ty, P.fp_sb_track_rc.right - pad_x, ty + thumb_h};
}

static void fp_reload_list(void)
{
    P.font_has_script = (font_lang_script_cap() != FONT_CAP_LATIN);
    if (!P.font_has_script && P.font_filter == 1)
        P.font_filter = 2;
    int total_cat = 0;
    font_list_get(&total_cat);
    if (total_cat > P.font_idx_cap) {
        int ncap = MAXI(total_cat, 64);
        int *ni = mem_grow(P.font_idx, (size_t)ncap * sizeof *ni);
        if (ni) {
            P.font_idx = ni;
            P.font_idx_cap = ncap;
        }
    }
    P.font_rec_count = 0;
    P.font_count = (P.font_idx && P.font_idx_cap > 0)
                       ? font_list_order(false, P.font_filter, P.font_idx, P.font_idx_cap, &P.font_rec_count)
                       : 0;
    P.font_content_h = (1 + P.font_count) * P.font_row_h + (fp_has_divider() ? P.font_sep_h : 0);
    int list_h = P.fp_list_rc.bottom - P.fp_list_rc.top;
    P.font_max_scroll = MAXI(0, P.font_content_h - list_h);
    P.font_scroll = CLAMPI(P.font_scroll, 0, P.font_max_scroll);
}

static int fp_active_row(void)
{
    uint16_t fid = ov_text_active_font();
    if (fid == 0)
        return 0;
    const WCHAR *name = annot_font_name(fid);
    if (!name || !name[0])
        return 0;
    int total_cat = 0;
    const FontEntry *entries = font_list_get(&total_cat);
    if (!entries || total_cat <= 0)
        return -1;
    for (int i = 0; i < P.font_count; i++) {
        int ci = P.font_idx[i];
        if (ci >= 0 && ci < total_cat && CompareStringOrdinal(entries[ci].face, -1, name, -1, TRUE) == CSTR_EQUAL)
            return i + 1;
    }
    return -1;
}

static void fp_scroll_to_active(void)
{
    int r = fp_active_row();
    if (r < 0) {
        P.font_scroll = 0;
        return;
    }
    int ry = fp_row_y(r);
    int list_h = P.fp_list_rc.bottom - P.fp_list_rc.top;
    if (ry < P.font_scroll || ry + P.font_row_h > P.font_scroll + list_h)
        P.font_scroll = CLAMPI(ry - (list_h - P.font_row_h) / 2, 0, P.font_max_scroll);
}

static void format_font_label(uint16_t fid, WCHAR *out, int cap)
{
    if (!out || cap <= 0)
        return;
    if (fid == 0) {
        WCHAR tmp[128];
        const WCHAR *def = ui_font_face();
        wsprintfW(tmp, T(ANNO_FONT_DEFAULT), (def && def[0]) ? def : L"Segoe UI");
        lstrcpynW(out, tmp, cap);
    } else {
        const WCHAR *name = annot_font_name(fid);
        if (!name || !name[0])
            name = ui_font_face();
        lstrcpynW(out, (name && name[0]) ? name : L"Segoe UI", cap);
    }
}

static void draw_pop_chevron(const Surf *s, float cx, float cy, uint32_t col)
{
    float cw = 2.6f * P.s, ch = 1.7f * P.s, w = MAXI(1.2f, 1.3f * P.s);
    d_line(s, cx - cw, cy - ch * 0.5f, cx, cy + ch * 0.6f, w, col, 255);
    d_line(s, cx, cy + ch * 0.6f, cx + cw, cy - ch * 0.5f, w, col, 255);
}

static void draw_back_arrow(const Surf *s, float cx, float cy, uint32_t col)
{
    float aw = 3.6f * P.s, ah = 3.2f * P.s, w = MAXI(1.3f, 1.4f * P.s);
    d_line(s, cx - aw, cy, cx + aw, cy, w, col, 255);
    d_line(s, cx - aw, cy, cx - aw + ah, cy - ah, w, col, 255);
    d_line(s, cx - aw, cy, cx - aw + ah, cy + ah, w, col, 255);
}

static void draw_check_mark(const Surf *s, float cx, float cy, uint32_t col)
{
    float w = MAXI(1.4f, 1.5f * P.s);
    d_line(s, cx - 3.6f * P.s, cy + 0.2f * P.s, cx - 1.0f * P.s, cy + 2.9f * P.s, w, col, 255);
    d_line(s, cx - 1.0f * P.s, cy + 2.9f * P.s, cx + 4.0f * P.s, cy - 2.6f * P.s, w, col, 255);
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
    P.font_view = false;
    P.hover = P.down = -1;
    P.dragging = P.drag_undo = P.font_sb_drag = false;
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
        if (P.font_view) {
            if (PtInRect(&P.fp_back_rc, pt))
                return FP_HIT_BACK;
            for (int i = 0; i < P.fp_pill_cnt; i++)
                if (PtInRect(&P.fp_pill_rc[i], pt))
                    return FP_HIT_PILL0 + i;
            if (P.font_max_scroll > 0 && PtInRect(&P.fp_sb_track_rc, pt))
                return FP_HIT_SB;
            if (PtInRect(&P.fp_list_rc, pt)) {
                int right_lim = P.font_max_scroll > 0 ? P.fp_sb_track_rc.left : P.fp_list_rc.right;
                if (pt.x < right_lim) {
                    int row = fp_row_at_content_y(pt.y - P.fp_list_rc.top + P.font_scroll);
                    if (row >= 0)
                        return FP_HIT_ROW_BASE + row;
                }
            }
            return -1;
        }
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

    if (P.kind == POP_SIZE && P.font_view) {
        int pad = ps(8);
        /* Header: Back button + Font title */
        {
            bool hov = P.hover == FP_HIT_BACK;
            bool dn = P.down == FP_HIT_BACK && hov;
            if (hov || dn)
                ui_round_fill(&s, P.fp_back_rc, btn_rad, ui_pal[dn ? P_DOWN : P_HOVER], 255);
            float cy = (P.fp_back_rc.top + P.fp_back_rc.bottom) * 0.5f;
            uint32_t fg = ui_pal[P_ICON];
            draw_back_arrow(&s, (float)(P.fp_back_rc.left + ps(10)), cy, fg);
            RECT btr = {P.fp_back_rc.left + ps(19), P.fp_back_rc.top, P.fp_back_rc.right - ps(3), P.fp_back_rc.bottom};
            SetTextColor(P.canvas.dc, cref(fg));
            DrawTextW(P.canvas.dc, T(ANNO_FONT_BACK), -1, &btr,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
            SetTextColor(P.canvas.dc, cref(ui_pal[P_NOTE]));
            DrawTextW(P.canvas.dc, T(ANNO_FONT), -1, &P.fp_title_rc,
                      DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        }

        /* Filter pills (Recommended / Script / All) */
        for (int i = 0; i < P.fp_pill_cnt; i++) {
            int hit = FP_HIT_PILL0 + i;
            int filt = P.fp_pill_filter[i];
            RECT pr = P.fp_pill_rc[i];
            bool act = (P.font_filter == filt);
            bool hov = P.hover == hit;
            bool dn = P.down == hit && hov;
            uint32_t bg = act ? ui_pal[P_ON] : dn ? ui_pal[P_DOWN] : hov ? ui_pal[P_HOVER] : ui_pal[P_SEP];
            int alpha = (act || hov || dn) ? 255 : 95;
            ui_round_fill(&s, pr, btn_rad, bg, alpha);
            const WCHAR *plbl = filt == 0 ? T(ANNO_FONT_REC) : filt == 1 ? T(ANNO_FONT_SCRIPT) : T(ANNO_FONT_ALL);
            SetTextColor(P.canvas.dc, cref(ui_pal[act ? P_ICON_ON : P_ICON]));
            DrawTextW(P.canvas.dc, plbl, -1, &pr,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        }

        d_fill(&s, (RECT){pad, P.fp_hdr_div_y, P.w - pad, P.fp_hdr_div_y + 1}, ui_pal[P_SEP]);

        /* Clipped scrollable font list */
        int total_cat = 0;
        const FontEntry *entries = font_list_get(&total_cat);
        int active_row = fp_active_row();
        int row_right = P.font_max_scroll > 0 ? (P.fp_sb_track_rc.left - ps(2)) : P.fp_list_rc.right;

        GdiFlush();
        Surf s_list = s;
        s_list.clip = P.fp_list_rc;
        int saved_dc = SaveDC(P.canvas.dc);
        IntersectClipRect(P.canvas.dc, P.fp_list_rc.left, P.fp_list_rc.top, P.fp_list_rc.right, P.fp_list_rc.bottom);

        for (int r = 0; r <= P.font_count; r++) {
            int ry = P.fp_list_rc.top + fp_row_y(r) - P.font_scroll;
            if (ry + P.font_row_h <= P.fp_list_rc.top)
                continue;
            if (ry >= P.fp_list_rc.bottom)
                break;
            RECT rr = {P.fp_list_rc.left, ry, row_right, ry + P.font_row_h};
            bool act = (r == active_row);
            bool hov = P.hover == (FP_HIT_ROW_BASE + r);
            bool dn = P.down == (FP_HIT_ROW_BASE + r) && hov;
            if (act || hov || dn) {
                RECT pill = {rr.left, rr.top + 1, rr.right, rr.bottom - 1};
                ui_round_fill(&s_list, pill, btn_rad, ui_pal[act ? P_ON : dn ? P_DOWN : P_HOVER], 255);
            }
            WCHAR def_lbl[128];
            const WCHAR *txt = L"";
            if (r == 0) {
                format_font_label(0, def_lbl, COUNTOF(def_lbl));
                txt = def_lbl;
            } else if (entries && r - 1 < P.font_count) {
                int ci = P.font_idx[r - 1];
                if (ci >= 0 && ci < total_cat)
                    txt = entries[ci].face;
            }
            RECT tr = {rr.left + ps(8), rr.top, rr.right - ps(20), rr.bottom};
            SetTextColor(P.canvas.dc, cref(ui_pal[act ? P_ICON_ON : P_ICON]));
            DrawTextW(P.canvas.dc, txt, -1, &tr,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
            if (act)
                draw_check_mark(&s_list, (float)(rr.right - ps(10)), (float)(rr.top + rr.bottom) * 0.5f,
                                ui_pal[P_ICON_ON]);
        }
        if (fp_has_divider()) {
            int dy = P.fp_list_rc.top + fp_div_y() - P.font_scroll;
            if (dy >= P.fp_list_rc.top && dy < P.fp_list_rc.bottom)
                d_fill(&s_list, (RECT){P.fp_list_rc.left + ps(6), dy, row_right - ps(6), dy + 1}, ui_pal[P_SEP]);
        }

        GdiFlush();
        RestoreDC(P.canvas.dc, saved_dc);

        /* Right-edge scrollbar thumb */
        if (P.font_max_scroll > 0) {
            RECT thumb = fp_sb_thumb();
            if (!IsRectEmpty(&thumb)) {
                bool sb_hot = P.font_sb_drag || P.hover == FP_HIT_SB;
                ui_round_fill(&s, thumb, (float)(thumb.right - thumb.left) * 0.5f,
                              ui_pal[sb_hot ? P_NOTE : P_SEP], sb_hot ? 220 : 180);
            }
        }
    } else if (P.kind == POP_SIZE) {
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
            /* Annotation font selector row */
            RECT ftr = P.sz_rc[SZ_HIT_FONT];
            if (!IsRectEmpty(&ftr)) {
                bool fhov = P.hover == SZ_HIT_FONT;
                bool fdn = P.down == SZ_HIT_FONT && fhov;
                uint32_t fbg = fdn ? ui_pal[P_DOWN] : fhov ? ui_pal[P_HOVER] : ui_pal[P_SEP];
                ui_round_fill(&s, ftr, btn_rad, fbg, (fhov || fdn) ? 255 : 95);
                const WCHAR *flbl = T(ANNO_FONT);
                SIZE lsz = {0};
                if (flbl && flbl[0])
                    GetTextExtentPoint32W(P.canvas.dc, flbl, lstrlenW(flbl), &lsz);
                int lbl_w = CLAMPI(lsz.cx + ps(2), ps(24), (ftr.right - ftr.left) / 2);
                RECT lr = {ftr.left + ps(8), ftr.top, ftr.left + ps(8) + lbl_w, ftr.bottom};
                SetTextColor(P.canvas.dc, cref(ui_pal[P_NOTE]));
                DrawTextW(P.canvas.dc, flbl, -1, &lr,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
                WCHAR cur_face[128];
                format_font_label(ov_text_active_font(), cur_face, COUNTOF(cur_face));
                RECT vr = {lr.right + ps(6), ftr.top, ftr.right - ps(18), ftr.bottom};
                SetTextColor(P.canvas.dc, cref(ui_pal[P_ICON]));
                DrawTextW(P.canvas.dc, cur_face, -1, &vr,
                          DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
                draw_pop_chevron(&s, (float)(ftr.right - ps(10)), (float)(ftr.top + ftr.bottom) * 0.5f,
                                 ui_pal[P_NOTE]);
            }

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

bool ov_style_popup_wheel(int dir, POINT screen)
{
    if (!ov_style_popup_visible())
        return false;
    RECT wr = {0};
    if (!GetWindowRect(P.hwnd, &wr) || !PtInRect(&wr, screen))
        return false;
    if (P.kind == POP_SIZE && P.font_view) {
        if (dir != 0 && P.font_max_scroll > 0) {
            int step = (dir > 0 ? -1 : 1) * P.font_row_h * 3;
            int ns = CLAMPI(P.font_scroll + step, 0, P.font_max_scroll);
            if (ns != P.font_scroll) {
                P.font_scroll = ns;
                POINT pt = screen;
                ScreenToClient(P.hwnd, &pt);
                P.hover = hit_test(pt);
                render_popup(NULL);
            }
        }
        return true;
    }
    if (P.kind == POP_SIZE) {
        if (dir != 0) {
            ov_style_size_step(dir > 0 ? 1 : -1);
            render_popup(NULL);
        }
        return true;
    }
    return true;
}

static bool build_layout(int kind);
static POINT position_popup(int kind);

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
        if (P.font_sb_drag && P.kind == POP_SIZE && P.font_view) {
            RECT thumb = fp_sb_thumb();
            int th = P.fp_sb_track_rc.bottom - P.fp_sb_track_rc.top;
            int thumb_h = thumb.bottom - thumb.top;
            int range = MAXI(1, th - thumb_h);
            int dy = pt.y - P.font_sb_drag_y0;
            int ns = CLAMPI(P.font_sb_scroll0 + (int)((int64_t)dy * (int64_t)P.font_max_scroll / range),
                            0, P.font_max_scroll);
            if (ns != P.font_scroll) {
                P.font_scroll = ns;
                render_popup(NULL);
            }
            return 0;
        }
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
        if (!P.dragging && !P.font_sb_drag && P.hover != -1) {
            P.hover = -1;
            render_popup(NULL);
        }
        return 0;
    case WM_LBUTTONDOWN: {
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        int at = hit_test(pt);
        P.down = at;
        if (P.kind == POP_SIZE && P.font_view && at == FP_HIT_SB && P.font_max_scroll > 0) {
            RECT thumb = fp_sb_thumb();
            int th = P.fp_sb_track_rc.bottom - P.fp_sb_track_rc.top;
            int thumb_h = thumb.bottom - thumb.top;
            int range = MAXI(1, th - thumb_h);
            if (pt.y < thumb.top || pt.y >= thumb.bottom) {
                int new_top = CLAMPI(pt.y - thumb_h / 2, P.fp_sb_track_rc.top, P.fp_sb_track_rc.bottom - thumb_h);
                P.font_scroll = CLAMPI((int)((int64_t)(new_top - P.fp_sb_track_rc.top) *
                                             (int64_t)P.font_max_scroll / range),
                                       0, P.font_max_scroll);
            }
            P.font_sb_drag = true;
            P.font_sb_drag_y0 = pt.y;
            P.font_sb_scroll0 = P.font_scroll;
            SetCapture(h);
            render_popup(NULL);
            return 0;
        }
        if (P.kind == POP_SIZE && !P.font_view && at == SZ_HIT_TRACK) {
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
        if (P.font_sb_drag) {
            P.font_sb_drag = false;
            P.down = -1;
            if (GetCapture() == h)
                ReleaseCapture();
            P.hover = hit_test(pt);
            render_popup(NULL);
            return 0;
        }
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
            if (P.kind == POP_SIZE && P.font_view) {
                if (at == FP_HIT_BACK) {
                    P.font_view = false;
                    P.hover = P.down = -1;
                    P.font_sb_drag = false;
                    build_layout(POP_SIZE);
                    POINT pos = position_popup(POP_SIZE);
                    render_popup(&pos);
                } else if (at >= FP_HIT_PILL0 && at < FP_HIT_PILL0 + P.fp_pill_cnt) {
                    P.font_filter = P.fp_pill_filter[at - FP_HIT_PILL0];
                    P.font_scroll = 0;
                    fp_reload_list();
                    fp_scroll_to_active();
                    P.hover = hit_test(pt);
                    render_popup(NULL);
                } else if (at >= FP_HIT_ROW_BASE) {
                    int row = at - FP_HIT_ROW_BASE;
                    uint16_t fid = 0;
                    if (row > 0 && row <= P.font_count) {
                        int total_cat = 0;
                        const FontEntry *entries = font_list_get(&total_cat);
                        int ci = P.font_idx[row - 1];
                        if (entries && ci >= 0 && ci < total_cat)
                            fid = annot_font_intern(entries[ci].face);
                    }
                    ov_text_set_font(fid);
                }
            } else if (P.kind == POP_SIZE) {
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
                } else if ((P.text_mode || P.num_mode) && at == SZ_HIT_FONT) {
                    P.font_view = true;
                    P.font_filter = 2;
                    P.font_scroll = 0;
                    P.hover = P.down = -1;
                    P.dragging = P.drag_undo = P.font_sb_drag = false;
                    build_layout(POP_SIZE);
                    fp_scroll_to_active();
                    POINT pos = position_popup(POP_SIZE);
                    render_popup(&pos);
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
        if (P.kind == POP_SIZE && P.font_view) {
            int delta = GET_WHEEL_DELTA_WPARAM(wp);
            if (delta != 0 && P.font_max_scroll > 0) {
                int step = -(delta * P.font_row_h * 3) / WHEEL_DELTA;
                if (step == 0)
                    step = delta > 0 ? -P.font_row_h : P.font_row_h;
                int ns = CLAMPI(P.font_scroll + step, 0, P.font_max_scroll);
                if (ns != P.font_scroll) {
                    P.font_scroll = ns;
                    POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
                    ScreenToClient(h, &pt);
                    P.hover = hit_test(pt);
                    render_popup(NULL);
                }
            }
            return 0;
        }
        if (P.kind == POP_SIZE) {
            int delta = GET_WHEEL_DELTA_WPARAM(wp);
            if (delta != 0) {
                ov_style_size_step(delta > 0 ? 1 : -1);
                refresh();
                render_popup(NULL);
            }
            return 0;
        }
        if (P.kind == POP_ARROW)
            return 0;
        break;
    }
    case WM_FONTCHANGE:
        font_list_invalidate();
        if (ov_style_popup_visible() && P.kind == POP_SIZE && P.font_view) {
            fp_reload_list();
            render_popup(NULL);
        }
        return 0;
    case WM_CAPTURECHANGED:
        P.down = -1;
        P.dragging = false;
        P.drag_undo = false;
        P.font_sb_drag = false;
        render_popup(NULL);
        return 0;
    case WM_DESTROY:
        P.hwnd = NULL;
        P.owner = NULL;
        P.kind = POP_NONE;
        P.font_view = false;
        mem_free(P.font_idx);
        P.font_idx = NULL;
        P.font_idx_cap = 0;
        P.font_count = 0;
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
        if (P.font_view && (P.text_mode || P.num_mode)) {
            int pad = ps(8), gap = ps(5), hdr_h = ps(26), pill_h = ps(24);
            P.w = ps(268);
            int y0 = pad;
            P.fp_back_rc = (RECT){pad, y0, pad + ps(74), y0 + hdr_h};
            P.fp_title_rc = (RECT){P.fp_back_rc.right + ps(6), y0, P.w - pad - ps(2), y0 + hdr_h};

            int y1 = y0 + hdr_h + ps(6);
            P.font_has_script = (font_lang_script_cap() != FONT_CAP_LATIN);
            if (P.font_has_script) {
                P.fp_pill_cnt = 3;
                P.fp_pill_filter[0] = 0;
                P.fp_pill_filter[1] = 1;
                P.fp_pill_filter[2] = 2;
            } else {
                P.fp_pill_cnt = 2;
                P.fp_pill_filter[0] = 0;
                P.fp_pill_filter[1] = 2;
            }
            int avail_w = P.w - pad * 2 - gap * (P.fp_pill_cnt - 1);
            int pw = avail_w / P.fp_pill_cnt;
            int px = pad;
            for (int i = 0; i < P.fp_pill_cnt; i++) {
                int r = (i == P.fp_pill_cnt - 1) ? (P.w - pad) : (px + pw);
                P.fp_pill_rc[i] = (RECT){px, y1, r, y1 + pill_h};
                px += pw + gap;
            }

            P.fp_hdr_div_y = y1 + pill_h + ps(6);
            int list_top = P.fp_hdr_div_y + 1 + ps(5);
            P.font_row_h = ps(26);
            P.font_sep_h = ps(9);
            int list_h = P.font_row_h * 8 + ps(12);
            int sb_w = ps(10);
            P.fp_list_rc = (RECT){pad, list_top, P.w - pad, list_top + list_h};
            P.fp_sb_track_rc = (RECT){P.fp_list_rc.right - sb_w, list_top + ps(2),
                                      P.fp_list_rc.right, list_top + list_h - ps(2)};
            P.h = list_top + list_h + pad;
            fp_reload_list();
            return true;
        }
        P.font_view = false;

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
            int y_font = y2 + row_h + ps(6);
            int font_h = ps(26);
            P.sz_rc[SZ_HIT_FONT] = (RECT){pad, y_font, P.w - pad, y_font + font_h};
            int y3 = y_font + font_h + ps(6);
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
            int y_font = P.div1_y + 1 + ps(7);
            int font_h = ps(26);
            P.sz_rc[SZ_HIT_FONT] = (RECT){pad, y_font, P.w - pad, y_font + font_h};
            int y2 = y_font + font_h + ps(6);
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

static POINT position_popup(int kind)
{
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
    return (POINT){x, y};
}

void ov_style_popup_toggle(int kind)
{
    if (ov_style_popup_visible() && P.kind == kind) {
        ov_style_popup_hide();
        return;
    }
    ov_more_hide();
    HWND owner = get_hwnd(OV_HWND);
    P.font_view = false;
    P.font_sb_drag = false;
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

    POINT pos = position_popup(kind);
    P.kind = kind;
    P.hover = P.down = -1;
    P.dragging = P.drag_undo = P.font_sb_drag = false;
    render_popup(&pos);
    SetWindowPos(P.hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}
