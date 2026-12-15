/* Sequence number annotations: numbered circles, callout geometry, rendering, hit-testing, and styles. */
#include "overlay/ov_number_internal.h"
#include "core/lang.h"
#include <math.h>
#include <xmmintrin.h>

OvNumberState g_ov_num = {
    .style = NUM_STYLE_OUTLINE,
    .text_color = -1,
};

static inline float num_sqrt(float x) { return _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(x > 0.f ? x : 0.f))); }

static OvAnno *picked_num(int *out_idx)
{
    int n = 0, idx = ov_get_int(OV_PICK);
    OvAnno *ann = num_ann_list(&n);
    if (idx < 0 || idx >= n || !ann || ann[idx].tool != T_NUMBER)
        return NULL;
    if (out_idx)
        *out_idx = idx;
    return &ann[idx];
}

static int color_luma(uint32_t color)
{
    return (int)(((color >> 16) & 255u) * 3u + ((color >> 8) & 255u) * 6u + (color & 255u));
}

static uint32_t card_bg_for(uint32_t color)
{
    return color_luma(color) > 1600 ? 0x1E293Bu : 0xFFFFFFu;
}

int ov_num_font_px(int r)
{
    return MAXI(10, (int)lroundf((float)r * 1.45f));
}

static void box_pad_for(int r, int *out_px, int *out_py)
{
    *out_px = MAXI(6, (int)lroundf((float)r * 0.72f));
    *out_py = MAXI(4, (int)lroundf((float)r * 0.45f));
}

float ov_num_line_w(int r)
{
    float w = (float)r * 0.12f;
    return w < 1.5f ? 1.5f : w > 4.0f ? 4.0f : w;
}

static float corner_r_for(int r)
{
    float c = (float)r * 0.18f;
    return c < 2.0f ? 2.0f : c > 6.0f ? 6.0f : c;
}

RECT ov_num_callout_box(const WCHAR *t, int n, POINT text_pos, int r, int tstyle, uint16_t fid, bool empty_min)
{
    int fpx = ov_num_font_px(r), pad_x, pad_y, lh = 0;
    box_pad_for(r, &pad_x, &pad_y);
    RECT tr = text_box(t ? t : L"", n > 0 ? n : 0, text_pos, ov_text_pack(fpx, tstyle, fid), NULL, &lh);
    int w = tr.right - tr.left;
    if (n <= 0 && empty_min) {
        int min_w = MAXI(fpx * 3, (int)lroundf(44.f * ov_scale()));
        if (w < min_w) w = min_w;
    }
    if (w < 1) w = 1;
    int ital_r = (n > 0 && (tstyle & TEXT_ITALIC)) ? MAXI(2, fpx / 7) : 0;
    int h = MAXI(tr.bottom - tr.top, MAXI(lh, fpx));
    return (RECT){text_pos.x - pad_x, text_pos.y - pad_y, text_pos.x + w + ital_r + pad_x, text_pos.y + h + pad_y};
}

POINT ov_num_default_callout_pos(POINT c, int r)
{
    int pad_x, pad_y;
    box_pad_for(r, &pad_x, &pad_y);
    RECT empty_box = ov_num_callout_box(L"", 0, (POINT){0, 0}, r, ov_text_style(), ov_text_font(), true);
    int bw = empty_box.right - empty_box.left;
    int bh = empty_box.bottom - empty_box.top;
    int gap = MAXI(24, (int)lroundf((float)r * 2.0f));
    RECT sel = ov_get_rc(OV_SEL);
    int margin = 4;

    int bl = c.x + r + gap;
    if (bl + bw > sel.right - margin && c.x - r - gap - bw >= sel.left + margin)
        bl = c.x - r - gap - bw;
    int bt = c.y - bh / 2;

    int min_x = sel.left + margin, max_x = MAXI(min_x, sel.right - margin - bw);
    int min_y = sel.top + margin, max_y = MAXI(min_y, sel.bottom - margin - bh);
    bl = CLAMPI(bl, min_x, max_x);
    bt = CLAMPI(bt, min_y, max_y);
    return (POINT){bl + pad_x, bt + pad_y};
}

POINT ov_num_drag_callout_pos(POINT c, POINT cur, int r)
{
    int pad_x, pad_y;
    box_pad_for(r, &pad_x, &pad_y);
    RECT empty_box = ov_num_callout_box(L"", 0, (POINT){0, 0}, r, ov_text_style(), ov_text_font(), true);
    int bw = empty_box.right - empty_box.left;
    int bh = empty_box.bottom - empty_box.top;

    int dx = cur.x - c.x, dy = cur.y - c.y;
    int adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
    int bl, bt;
    if (adx >= ady) {
        bl = dx >= 0 ? cur.x : cur.x - bw;
        bt = cur.y - bh / 2;
    } else {
        bl = cur.x - bw / 2;
        bt = dy >= 0 ? cur.y : cur.y - bh;
    }

    if (ov_clip_selection()) {
        RECT sel = ov_get_rc(OV_SEL);
        if (!rect_empty(&sel)) {
            bl = CLAMPI(bl, sel.left, MAXI(sel.left, sel.right - bw));
            bt = CLAMPI(bt, sel.top, MAXI(sel.top, sel.bottom - bh));
            return (POINT){bl + pad_x, bt + pad_y};
        }
    }
    int vw = ov_get_int(OV_SHOT + SHOT_VW), vh = ov_get_int(OV_SHOT + SHOT_VH);
    bl = CLAMPI(bl, 0, MAXI(0, vw - bw));
    bt = CLAMPI(bt, 0, MAXI(0, vh - bh));
    return (POINT){bl + pad_x, bt + pad_y};
}

/* Nearest point on the rounded border center-line of `box` from circle center `c`. */
bool ov_num_connector_endpoints(POINT c, int r, RECT box, float *sx, float *sy, float *qx, float *qy)
{
    float cx = (float)c.x + 0.5f, cy = (float)c.y + 0.5f;
    float hw = (float)(box.right - box.left) * 0.5f;
    float hh = (float)(box.bottom - box.top) * 0.5f;
    if (hw <= 0.f || hh <= 0.f)
        return false;
    float bcx = (float)box.left + hw, bcy = (float)box.top + hh;
    float cr = corner_r_for(r);
    if (cr > hw) cr = hw;
    if (cr > hh) cr = hh;
    float lw = ov_num_line_w(r);
    float ix = hw - cr, iy = hh - cr;
    float relx = cx - bcx, rely = cy - bcy;
    float kx = relx < -ix ? -ix : relx > ix ? ix : relx;
    float ky = rely < -iy ? -iy : rely > iy ? iy : rely;
    float vx = relx - kx, vy = rely - ky;
    float vlen = num_sqrt(vx * vx + vy * vy);
    if (vlen <= cr)
        return false;

    float target_r = cr - lw * 0.5f;
    if (target_r < 0.f) target_r = 0.f;
    float px = bcx + kx + vx * (target_r / vlen);
    float py = bcy + ky + vy * (target_r / vlen);
    float dx = px - cx, dy = py - cy;
    float dist = num_sqrt(dx * dx + dy * dy);
    if (dist <= (float)r + 0.5f)
        return false;

    float start_r = (float)r > 0.5f ? (float)r - 0.5f : 0.f;
    *sx = cx + dx * (start_r / dist);
    *sy = cy + dy * (start_r / dist);
    *qx = px;
    *qy = py;
    return true;
}

static bool anno_has_box(const OvAnno *a)
{
    return a && a->npt >= 2 && (a->ntext > 0 || a == (const OvAnno *)(O + OV_ACT));
}

RECT ov_num_anno_box(const OvAnno *a)
{
    bool empty_min = (a == (const OvAnno *)(O + OV_ACT));
    return ov_num_callout_box(a->text, a->ntext, a->pt[1], a->size, num_meta_style(a), num_font_of(a->num), empty_min);
}

void ov_num_draw_circle(const Surf *s, HDC dc, POINT c, int r, int num, uint32_t color)
{
    d_disc(s, (float)c.x + 0.5f, (float)c.y + 0.5f, (float)r, color, 255);
    if (!dc)
        return;

    WCHAR nbuf[16];
    int len = wsprintfW(nbuf, L"%d", num);
    float mult = len > 1 ? 1.05f : 1.25f;
    int px = MAXI(8, (int)((float)r * mult));
    uint32_t tc = color_luma(color) > 1600 ? 0x000000u : 0xFFFFFFu;
    RECT tr = {c.x - r, c.y - r, c.x + r + 1, c.y + r + 1};
    ov_text_draw_centered(dc, nbuf, len, tr, px, TEXT_BOLD, ui_font_face(), tc);
    GdiFlush();
}

void ov_num_draw_box_chrome(const Surf *s, RECT box, int r, uint32_t border_col, uint32_t text_col, bool card)
{
    float cr = corner_r_for(r);
    float lw = ov_num_line_w(r);
    if (card)
        ui_round_fill(s, box, cr, card_bg_for(text_col), 255);
    ui_round_border(s, box, cr, lw, border_col, 255);
}

static float seg_dist_pt(POINT p, float ax, float ay, float bx, float by)
{
    float px = (float)p.x + 0.5f, py = (float)p.y + 0.5f;
    float vx = bx - ax, vy = by - ay, l2 = vx * vx + vy * vy;
    float t = l2 > 0.f ? ((px - ax) * vx + (py - ay) * vy) / l2 : 0.f;
    if (t < 0.f) t = 0.f;
    else if (t > 1.f) t = 1.f;
    float dx = ax + t * vx - px, dy = ay + t * vy - py;
    return num_sqrt(dx * dx + dy * dy);
}

static int hit_part(const OvAnno *a, POINT p, int margin)
{
    if (!a || a->npt <= 0)
        return 0;
    POINT c = a->pt[0];
    float dx = (float)(p.x - c.x), dy = (float)(p.y - c.y);
    float lim = (float)(a->size + margin);
    bool has_box = a->npt >= 2 && a->ntext > 0;
    if (dx * dx + dy * dy <= lim * lim)
        return has_box ? END_A : 1;
    if (!has_box)
        return 0;

    RECT box = ov_num_anno_box(a);
    RECT hit_box = rect_inflate(box, margin);
    if (rect_has(&hit_box, p.x, p.y))
        return END_B;

    float sx, sy, qx, qy;
    if (ov_num_connector_endpoints(c, a->size, box, &sx, &sy, &qx, &qy)) {
        float tol = ov_num_line_w(a->size) * 0.5f + (float)margin + 1.f;
        if (seg_dist_pt(p, sx, sy, qx, qy) <= tol)
            return 1;
    }
    return 0;
}

/* ---- public interface: styles, stepping, bounds, rendering, hit-testing -------------- */

void ov_number_reset(void)
{
    g_ov_num.next_override = 0;
    g_ov_num.te_fresh = false;
    g_ov_num.te_was_blank_fresh = false;
    g_ov_num.te_radius = 0;
    g_ov_num.te_val = 0;
    g_ov_num.te_card = false;
    g_ov_num.te_tcolor_on = false;
    g_ov_num.te_tcolor = 0;
}

bool ov_number_te_was_blank_fresh(void)
{
    bool v = g_ov_num.te_was_blank_fresh;
    g_ov_num.te_was_blank_fresh = false;
    return v;
}

uint16_t ov_number_active_font(void)
{
    if (ov_number_te_active())
        return num_te_font_get();
    const OvAnno *a = picked_num(NULL);
    if (a)
        return num_font_of(a->num);
    return ov_text_font();
}

void ov_number_set_font(uint16_t fid)
{
    fid &= AN_FONT_MASK;
    if (ov_number_te_active()) {
        if (num_te_font_get() != fid) {
            num_te_font_put(fid);
            DestroyCaret();
            text_caret_create();
            num_bump_act_ver();
        }
        return;
    }
    int idx = -1;
    OvAnno *a = picked_num(&idx);
    if (a) {
        int next_num = num_pack(num_val_of(a->num), fid);
        if (a->num != next_num) {
            OvAnno old = {0};
            if (!anno_copy(&old, a) || !op_push(OP_EDIT, idx, &old))
                return;
            a->num = next_num;
            num_bump_act_ver();
        }
    }
}

void ov_number_text_color_load(int rgb_or_neg1)
{
    g_ov_num.text_color = (rgb_or_neg1 >= 0 && rgb_or_neg1 <= 0xFFFFFF) ? rgb_or_neg1 : -1;
}

int ov_number_text_color_default(void)
{
    return g_ov_num.text_color;
}

int ov_number_active_text_color(void)
{
    if (ov_number_te_active())
        return g_ov_num.te_tcolor_on ? (int)(g_ov_num.te_tcolor & 0xFFFFFFu) : -1;
    const OvAnno *a = picked_num(NULL);
    if (a && a->ntext > 0)
        return num_meta_has_tcolor(a) ? (int)num_meta_tcolor(a) : -1;
    return g_ov_num.text_color;
}

void ov_number_set_text_color(int rgb_or_neg1)
{
    int tc = (rgb_or_neg1 >= 0 && rgb_or_neg1 <= 0xFFFFFF) ? rgb_or_neg1 : -1;
    g_ov_num.text_color = tc;
    if (ov_number_te_active()) {
        g_ov_num.te_tcolor_on = (tc >= 0);
        g_ov_num.te_tcolor = tc >= 0 ? ((uint32_t)tc & 0xFFFFFFu) : 0u;
        num_bump_act_ver();
        return;
    }
    int idx = -1;
    OvAnno *a = picked_num(&idx);
    if (a && a->ntext > 0) {
        int nr = num_meta_pack(num_meta_card(a), num_meta_style(a), tc >= 0, (uint32_t)(tc >= 0 ? tc : 0));
        if (a->radius != nr) {
            OvAnno old = {0};
            if (!anno_copy(&old, a) || !op_push(OP_EDIT, idx, &old))
                return;
            a->radius = nr;
            num_bump_act_ver();
        }
    }
}

bool ov_number_choose_text_color(HWND hw)
{
    int cur = ov_number_active_text_color();
    uint32_t init = cur >= 0 ? (uint32_t)cur : (ov_number_te_active() ? (uint32_t)ov_get_int(OV_TE_COLOR) :
                    (picked_num(NULL) ? picked_num(NULL)->color : ov_style_active_color()));
    uint32_t chosen = 0;
    if (!ov_style_choose_color(hw, init, &chosen))
        return false;
    ov_number_set_text_color((int)(chosen & 0xFFFFFFu));
    return true;
}

int ov_number_active_text_style(void)
{
    if (ov_number_te_active())
        return O[OV_TE_STYLE] & TEXT_STYLE_MASK;
    const OvAnno *a = picked_num(NULL);
    if (a && a->ntext > 0)
        return num_meta_style(a);
    return ov_text_style();
}

void ov_number_toggle_text_style(int bit)
{
    bit &= TEXT_STYLE_MASK;
    if (!bit)
        return;
    int idx = -1;
    OvAnno *a = picked_num(&idx);
    if (!a || a->ntext <= 0)
        return;
    int next_st = num_meta_style(a) ^ bit;
    int nr = num_meta_pack(num_meta_card(a), next_st, num_meta_has_tcolor(a), num_meta_tcolor(a));
    if (a->radius != nr) {
        OvAnno old = {0};
        if (!anno_copy(&old, a) || !op_push(OP_EDIT, idx, &old))
            return;
        a->radius = nr;
        num_bump_act_ver();
    }
}

uint32_t ov_number_te_text_color(void)
{
    if (g_ov_num.te_tcolor_on)
        return g_ov_num.te_tcolor & 0xFFFFFFu;
    return (uint32_t)ov_get_int(OV_TE_COLOR);
}

uint32_t ov_te_text_color(void)
{
    if (ov_number_te_active())
        return ov_number_te_text_color();
    return (uint32_t)ov_get_int(OV_TE_COLOR);
}

void ov_number_clear_override(void)
{
    g_ov_num.next_override = 0;
}

void ov_number_style_load(int style)
{
    g_ov_num.style = CLAMPI(style, NUM_STYLE_PLAIN, NUM_STYLE_CARD);
}

int ov_number_style(void)
{
    return g_ov_num.style;
}

int ov_number_active_style(void)
{
    if (ov_number_te_active())
        return g_ov_num.te_card ? NUM_STYLE_CARD : NUM_STYLE_OUTLINE;
    const OvAnno *a = picked_num(NULL);
    if (a) {
        if (a->ntext <= 0)
            return NUM_STYLE_PLAIN;
        return num_meta_card(a) ? NUM_STYLE_CARD : NUM_STYLE_OUTLINE;
    }
    return g_ov_num.style;
}

bool ov_number_card_default(void)
{
    return g_ov_num.style == NUM_STYLE_CARD;
}

bool ov_number_set_style(int style)
{
    int s = CLAMPI(style, NUM_STYLE_PLAIN, NUM_STYLE_CARD);
    g_ov_num.style = s;

    if (ov_number_te_active()) {
        if (s == NUM_STYLE_PLAIN) {
            ov_put_int(OV_TE_LEN, 0);
            ov_number_te_end(true);
            g_ov_num.te_was_blank_fresh = false;
            return false;
        }
        bool card = (s == NUM_STYLE_CARD);
        if (g_ov_num.te_card != card) {
            g_ov_num.te_card = card;
            num_bump_act_ver();
        }
        return true;
    }

    int idx = -1;
    OvAnno *a = picked_num(&idx);
    if (a) {
        if (s == NUM_STYLE_PLAIN) {
            if (a->ntext > 0 || a->npt > 1 || a->radius != 0) {
                OvAnno old = {0};
                if (!anno_copy(&old, a) || !op_push(OP_EDIT, idx, &old))
                    return true;
                mem_free(a->text);
                a->text = NULL;
                a->ntext = 0;
                a->npt = 1;
                a->radius = 0;
                num_bump_act_ver();
            }
            return true;
        }
        int flag = num_meta_pack(s == NUM_STYLE_CARD, num_meta_style(a),
                                 num_meta_has_tcolor(a), num_meta_tcolor(a));
        if (a->ntext > 0) {
            if (a->radius != flag) {
                OvAnno old = {0};
                if (!anno_copy(&old, a) || !op_push(OP_EDIT, idx, &old))
                    return true;
                a->radius = flag;
                num_bump_act_ver();
            }
            return true;
        }
        ov_num_te_begin(idx, false, NULL);
        return false;
    }
    return true;
}

int ov_number_next(void)
{
    if (g_ov_num.next_override > 0)
        return g_ov_num.next_override;
    int n = 0, max_v = 0;
    const OvAnno *ann = num_ann_list(&n);
    for (int i = 0; i < n; i++) {
        if (ann[i].tool == T_NUMBER) {
            int v = num_val_of(ann[i].num);
            if (v > max_v)
                max_v = v;
        }
    }
    return max_v + 1;
}

int ov_number_display_val(void)
{
    if (ov_number_te_active())
        return g_ov_num.te_val;
    const OvAnno *a = picked_num(NULL);
    if (a)
        return num_val_of(a->num);
    return ov_number_next();
}

void ov_number_step(int dir)
{
    int step = dir > 0 ? 1 : -1;
    if (ov_number_te_active()) {
        int v = CLAMPI(g_ov_num.te_val + step, 1, 999);
        if (v != g_ov_num.te_val) {
            g_ov_num.te_val = v;
            num_bump_act_ver();
        }
        return;
    }
    int idx = -1;
    OvAnno *a = picked_num(&idx);
    if (a) {
        int cur_v = num_val_of(a->num);
        int v = CLAMPI(cur_v + step, 1, 999);
        if (v != cur_v) {
            OvAnno old = {0};
            if (!anno_copy(&old, a) || !op_push(OP_EDIT, idx, &old))
                return;
            a->num = num_pack(v, num_font_of(a->num));
            g_ov_num.next_override = 0;
            num_bump_act_ver();
        }
        return;
    }
    g_ov_num.next_override = CLAMPI(ov_number_next() + step, 1, 999);
}

bool ov_number_key(UINT vk, unsigned mods)
{
    if (ov_get_int(OV_PHASE) != PH_EDIT || O[OV_TE_ON] || ov_get_int(OV_DRAG) != DR_NONE)
        return false;
    if (mods & (MOD_CONTROL | MOD_ALT | MOD_WIN))
        return false;
    bool has_target = (picked_num(NULL) != NULL) || (ov_get_int(OV_PICK) < 0 && ov_get_int(OV_TOOL) == T_NUMBER);
    if (!has_target)
        return false;

    int dir = 0;
    if (vk == VK_OEM_PLUS || vk == VK_ADD || vk == VK_OEM_6)
        dir = 1;
    else if (vk == VK_OEM_MINUS || vk == VK_SUBTRACT || vk == VK_OEM_4)
        dir = -1;
    if (!dir)
        return false;

    ov_number_step(dir);
    ov_style_popup_sync();
    return true;
}

void ov_number_bounds(RECT *out, const OvAnno *a)
{
    if (!out || !a || a->npt <= 0) {
        if (out) memset(out, 0, sizeof *out);
        return;
    }
    POINT c = a->pt[0];
    int m = a->size + 3;
    RECT r = {c.x - m, c.y - m, c.x + m + 1, c.y + m + 1};
    if (anno_has_box(a)) {
        RECT box = ov_num_anno_box(a);
        int fpx = ov_num_font_px(a->size);
        int bm = MAXI(4, fpx / 4 + 3);
        r = rect_union(r, rect_inflate(box, bm));
    }
    *out = r;
}

void ov_number_render(const OvAnno *a, const Surf *s, HDC dc)
{
    if (!a || !s || a->npt <= 0)
        return;
    bool has_box = anno_has_box(a);
    RECT box = {0};
    if (has_box) {
        box = ov_num_anno_box(a);
        float sx, sy, qx, qy;
        if (ov_num_connector_endpoints(a->pt[0], a->size, box, &sx, &sy, &qx, &qy))
            d_line(s, sx, sy, qx, qy, ov_num_line_w(a->size), a->color, 255);
    }

    ov_num_draw_circle(s, dc, a->pt[0], a->size, num_val_of(a->num), a->color);

    if (has_box) {
        uint32_t tcol = num_meta_tcolor(a);
        int tstyle = num_meta_style(a);
        ov_num_draw_box_chrome(s, box, a->size, a->color, tcol, num_meta_card(a));
        if (dc && a->ntext > 0 && a->text) {
            text_draw(dc, a->text, a->ntext, a->pt[1],
                      ov_text_pack(ov_num_font_px(a->size), tstyle, num_font_of(a->num)), tcol);
            GdiFlush();
        }
    }
}

bool ov_number_hit(const OvAnno *a, POINT p, int margin)
{
    return hit_part(a, p, margin) != 0;
}

int ov_number_at(POINT p)
{
    int mode = ov_reedit_mode();
    if (mode == ANNO_REEDIT_NEVER)
        return -1;
    int idx = anno_at(p);
    if (idx < 0)
        return -1;
    if (mode != ANNO_REEDIT_ON && idx != ov_get_int(OV_PICK))
        return -1;
    int n = 0;
    const OvAnno *ann = num_ann_list(&n);
    return (idx < n && ann[idx].tool == T_NUMBER) ? idx : -1;
}

int ov_number_grab_code_for(int idx, POINT p)
{
    int n = 0;
    const OvAnno *ann = num_ann_list(&n);
    if (idx < 0 || idx >= n || ann[idx].tool != T_NUMBER)
        return 0;
    int part = hit_part(&ann[idx], p, S(3));
    return (part == END_A || part == END_B) ? part : 0;
}

void ov_number_grab(OvAnno *a, const OvAnno *orig, int code, POINT delta)
{
    if (!a || !orig || orig->npt <= 0)
        return;
    bool shift = GetKeyState(VK_SHIFT) < 0;
    if (code == END_A) {
        POINT np = {orig->pt[0].x + delta.x, orig->pt[0].y + delta.y};
        if (shift && a->npt >= 2) {
            RECT box = ov_num_anno_box(a);
            int bcx = (box.left + box.right) / 2, bcy = (box.top + box.bottom) / 2;
            int dx = np.x - bcx, dy = np.y - bcy;
            if ((dx < 0 ? -dx : dx) < (dy < 0 ? -dy : dy))
                np.x = bcx;
            else
                np.y = bcy;
        }
        a->pt[0] = ov_clamp_sel_pt(np);
    } else if (code == END_B && a->npt >= 2 && orig->npt >= 2) {
        POINT np = {orig->pt[1].x + delta.x, orig->pt[1].y + delta.y};
        if (shift) {
            RECT obox = ov_num_anno_box(orig);
            int obcx = (obox.left + obox.right) / 2, obcy = (obox.top + obox.bottom) / 2;
            int dx = (obcx + delta.x) - a->pt[0].x;
            int dy = (obcy + delta.y) - a->pt[0].y;
            if ((dx < 0 ? -dx : dx) < (dy < 0 ? -dy : dy))
                np.x -= dx;
            else
                np.y -= dy;
        }
        if (ov_clip_selection()) {
            RECT sel = ov_get_rc(OV_SEL);
            if (!rect_empty(&sel)) {
                RECT obox = ov_num_anno_box(orig);
                int ox = obox.left - orig->pt[1].x, oy = obox.top - orig->pt[1].y;
                int bw = obox.right - obox.left, bh = obox.bottom - obox.top;
                int bl = np.x + ox, bt = np.y + oy;
                if (bw <= sel.right - sel.left)
                    bl = CLAMPI(bl, sel.left, sel.right - bw);
                else
                    bl = CLAMPI(np.x, sel.left, sel.right - 1) + ox;
                if (bh <= sel.bottom - sel.top)
                    bt = CLAMPI(bt, sel.top, sel.bottom - bh);
                else
                    bt = CLAMPI(np.y, sel.top, sel.bottom - 1) + oy;
                np.x = bl - ox;
                np.y = bt - oy;
            }
        }
        a->pt[1] = np;
    }
}

void ov_number_draw_pick(const Surf *s, const OvAnno *a)
{
    if (!s || !a || a->npt <= 0)
        return;
    float sc = ov_scale();
    int pad = S(3);
    POINT c = a->pt[0];
    int rad = a->size + pad;
    RECT cr = {c.x - rad, c.y - rad, c.x + rad + 1, c.y + rad + 1};
    float ring_r = (float)rad + 0.5f;
    ui_round_border(s, rect_inflate(cr, 1), ring_r + 1.0f, 1.2f * sc, 0xFFFFFF, 220);
    ui_round_border(s, cr, ring_r, 1.5f * sc, ACCENT, 255);
    if (a->npt >= 2 && a->ntext > 0) {
        RECT box = rect_inflate(ov_num_anno_box(a), S(2));
        d_dash_frame(s, box, 0, 0xFFFFFF, S(3));
    }
}
