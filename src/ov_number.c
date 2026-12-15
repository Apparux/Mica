/* Sequence number annotations: numbered circles, optional leader callout boxes,
 * independent part dragging, inline text editing, and undoable auto-renumbering. */
#include "ov_style.h"
#include "ov_text.h"
#include "ui_chrome.h"
#include "lang.h"
#include <math.h>
#include <xmmintrin.h>

extern unsigned char O[OV_BYTES];
extern uint32_t kColors[9];
extern uint16_t ov_text_font(void);
extern bool anno_copy(OvAnno *dst, const OvAnno *src);
extern void anno_free(OvAnno *a);
extern bool anno_push(OvAnno *a, POINT p);
extern int anno_at(POINT p);
extern bool op_push(int kind, int index, OvAnno *old);
extern bool list_insert(int i, OvAnno *a);
extern void list_remove(int i, OvAnno *out);
extern void pick_set(int index);
extern void pick_clear(void);
extern void commit_anno(OvAnno *a, bool pick);
extern int S(int v);
extern RECT text_box(const WCHAR *t, int n, POINT pos, int px, POINT *caret, int *line_h);
extern void text_draw(HDC dc, const WCHAR *t, int n, POINT pos, int px, uint32_t color);
extern void text_caret_create(void);
extern void text_caret_at(POINT p, bool extend);

typedef struct {
    int kind;
    int idx;
    OvAnno a;
} OvOp;

_Static_assert(sizeof(OvOp) == OPR_BYTES, "op layout");
_Static_assert(offsetof(OvOp, a) == OPR_A, "op anno offset");

static int num_style = NUM_STYLE_OUTLINE;
static int num_next_override;
static int num_text_color = -1;
static bool te_num_fresh;
static bool te_was_blank_fresh;
static int te_num_radius;
static int te_num_val;
static bool te_num_card;
static bool te_num_tcolor_on;
static uint32_t te_num_tcolor;

static inline int num_val_of(int packed)
{
    return packed & AN_NUM_MASK;
}

static inline uint16_t num_font_of(int packed)
{
    return (uint16_t)(((unsigned)packed >> AN_FONT_SHIFT) & AN_FONT_MASK);
}

static inline int num_pack(int val, uint16_t fid)
{
    uint32_t v = ((uint32_t)val & AN_NUM_MASK) | (((uint32_t)fid & AN_FONT_MASK) << AN_FONT_SHIFT);
    int r;
    memcpy(&r, &v, sizeof r);
    return r;
}

static inline uint16_t te_font_get(void)
{
    uint16_t v;
    memcpy(&v, O + OV_TE_FONT, sizeof v);
    return (uint16_t)(v & AN_FONT_MASK);
}

static inline void te_font_put(uint16_t fid)
{
    uint16_t v = (uint16_t)(fid & AN_FONT_MASK);
    memcpy(O + OV_TE_FONT, &v, sizeof v);
}

static int num_meta_pack(bool card, int tstyle, bool has_tc, uint32_t tc)
{
    uint32_t v = (card ? (uint32_t)NUM_BOX_CARD : 0u) |
                 (((uint32_t)tstyle & TEXT_STYLE_MASK) << NUM_TEXT_STYLE_SHIFT) |
                 (has_tc ? ((uint32_t)NUM_TEXT_COLOR_ON | ((tc & 0xFFFFFFu) << NUM_TEXT_COLOR_SHIFT)) : 0u);
    int r;
    memcpy(&r, &v, sizeof r);
    return r;
}

static bool num_meta_card(const OvAnno *a)
{
    return a && (((uint32_t)a->radius & NUM_BOX_CARD) != 0);
}

static int num_meta_style(const OvAnno *a)
{
    return a ? (int)(((uint32_t)a->radius & NUM_TEXT_STYLE_MASK) >> NUM_TEXT_STYLE_SHIFT) : 0;
}

static bool num_meta_has_tcolor(const OvAnno *a)
{
    return a && (((uint32_t)a->radius & NUM_TEXT_COLOR_ON) != 0);
}

static uint32_t num_meta_tcolor(const OvAnno *a)
{
    if (!a)
        return 0;
    uint32_t u = (uint32_t)a->radius;
    return (u & NUM_TEXT_COLOR_ON) ? ((u >> NUM_TEXT_COLOR_SHIFT) & 0xFFFFFFu) : a->color;
}

static int pack_font_arg(int fpx, int tstyle, uint16_t fid)
{
    return ov_text_pack(fpx, tstyle, fid);
}

static int get_int(int at) { int v; memcpy(&v, O + at, sizeof v); return v; }
static void put_int(int at, int v) { memcpy(O + at, &v, sizeof v); }
static POINT get_pt(int at) { POINT p; memcpy(&p, O + at, sizeof p); return p; }
static void put_pt(int at, POINT p) { memcpy(O + at, &p, sizeof p); }
static RECT get_rc(int at) { RECT r; memcpy(&r, O + at, sizeof r); return r; }
static HWND get_hwnd(int at) { HWND h; memcpy(&h, O + at, sizeof h); return h; }
static HIMC get_himc(int at) { HIMC h; memcpy(&h, O + at, sizeof h); return h; }

static float ov_scale(void)
{
    float s;
    memcpy(&s, O + OV_S, sizeof s);
    return s > 0.f ? s : 1.f;
}

static inline float num_absf(float x) { return x < 0.f ? -x : x; }
static inline float num_sqrt(float x) { return _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(x > 0.f ? x : 0.f))); }

static OvAnno *ann_list(int *out_n)
{
    OvAnno *ann;
    memcpy(&ann, O + OV_ANN, sizeof ann);
    if (out_n) *out_n = get_int(OV_NANN);
    return ann;
}

static OvAnno *picked_num(int *out_idx)
{
    int n = 0, idx = get_int(OV_PICK);
    OvAnno *ann = ann_list(&n);
    if (idx < 0 || idx >= n || !ann || ann[idx].tool != T_NUMBER)
        return NULL;
    if (out_idx) *out_idx = idx;
    return &ann[idx];
}

static void bump_act_ver(void)
{
    put_int(OV_ACT_VER, get_int(OV_ACT_VER) + 1);
}

static int color_luma(uint32_t color)
{
    return (int)(((color >> 16) & 255u) * 3u + ((color >> 8) & 255u) * 6u + (color & 255u));
}

static uint32_t card_bg_for(uint32_t color)
{
    return color_luma(color) > 1600 ? 0x1E293Bu : 0xFFFFFFu;
}

static int font_px_for(int r)
{
    return MAXI(10, (int)lroundf((float)r * 1.45f));
}

static void box_pad_for(int r, int *out_px, int *out_py)
{
    *out_px = MAXI(6, (int)lroundf((float)r * 0.72f));
    *out_py = MAXI(4, (int)lroundf((float)r * 0.45f));
}

static float line_w_for(int r)
{
    float w = (float)r * 0.12f;
    return w < 1.5f ? 1.5f : w > 4.0f ? 4.0f : w;
}

static float corner_r_for(int r)
{
    float c = (float)r * 0.18f;
    return c < 2.0f ? 2.0f : c > 6.0f ? 6.0f : c;
}

static RECT callout_box_for(const WCHAR *t, int n, POINT text_pos, int r, int tstyle, uint16_t fid, bool empty_min)
{
    int fpx = font_px_for(r), pad_x, pad_y, lh = 0;
    box_pad_for(r, &pad_x, &pad_y);
    RECT tr = text_box(t ? t : L"", n > 0 ? n : 0, text_pos, pack_font_arg(fpx, tstyle, fid), NULL, &lh);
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

static POINT default_callout_pos(POINT c, int r)
{
    int pad_x, pad_y;
    box_pad_for(r, &pad_x, &pad_y);
    RECT empty_box = callout_box_for(L"", 0, (POINT){0, 0}, r, ov_text_style(), ov_text_font(), true);
    int bw = empty_box.right - empty_box.left;
    int bh = empty_box.bottom - empty_box.top;
    int gap = MAXI(24, (int)lroundf((float)r * 2.0f));
    RECT sel = get_rc(OV_SEL);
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

static POINT drag_callout_pos(POINT c, POINT cur, int r)
{
    int pad_x, pad_y;
    box_pad_for(r, &pad_x, &pad_y);
    RECT empty_box = callout_box_for(L"", 0, (POINT){0, 0}, r, ov_text_style(), ov_text_font(), true);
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
        RECT sel = get_rc(OV_SEL);
        if (!rect_empty(&sel)) {
            bl = CLAMPI(bl, sel.left, MAXI(sel.left, sel.right - bw));
            bt = CLAMPI(bt, sel.top, MAXI(sel.top, sel.bottom - bh));
            return (POINT){bl + pad_x, bt + pad_y};
        }
    }
    int vw = get_int(OV_SHOT + SHOT_VW), vh = get_int(OV_SHOT + SHOT_VH);
    bl = CLAMPI(bl, 0, MAXI(0, vw - bw));
    bt = CLAMPI(bt, 0, MAXI(0, vh - bh));
    return (POINT){bl + pad_x, bt + pad_y};
}

/* Nearest point on the rounded border center-line of `box` from circle center `c`. */
static bool connector_endpoints(POINT c, int r, RECT box, float *sx, float *sy, float *qx, float *qy)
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
    float lw = line_w_for(r);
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

static RECT anno_box(const OvAnno *a)
{
    bool empty_min = (a == (const OvAnno *)(O + OV_ACT));
    return callout_box_for(a->text, a->ntext, a->pt[1], a->size, num_meta_style(a), num_font_of(a->num), empty_min);
}

static void draw_circle_and_num(const Surf *s, HDC dc, POINT c, int r, int num, uint32_t color)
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

static void draw_box_chrome(const Surf *s, RECT box, int r, uint32_t border_col, uint32_t text_col, bool card)
{
    float cr = corner_r_for(r);
    float lw = line_w_for(r);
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

    RECT box = anno_box(a);
    RECT hit_box = rect_inflate(box, margin);
    if (rect_has(&hit_box, p.x, p.y))
        return END_B;

    float sx, sy, qx, qy;
    if (connector_endpoints(c, a->size, box, &sx, &sy, &qx, &qy)) {
        float tol = line_w_for(a->size) * 0.5f + (float)margin + 1.f;
        if (seg_dist_pt(p, sx, sy, qx, qy) <= tol)
            return 1;
    }
    return 0;
}

static bool num_te_begin(int idx, bool fresh, const POINT *click_pt)
{
    int n = 0;
    OvAnno *ann = ann_list(&n);
    if (idx < 0 || idx >= n || !ann || ann[idx].tool != T_NUMBER)
        return false;
    OvAnno *a = &ann[idx];
    int need = a->ntext + 1;
    if (need > TEXT_MAX)
        return false;
    if (need > get_int(OV_TE_CAP)) {
        void *buf;
        memcpy(&buf, O + OV_TE_BUF, sizeof buf);
        buf = mem_grow(buf, (size_t)need * sizeof(WCHAR));
        if (!buf)
            return false;
        memcpy(O + OV_TE_BUF, &buf, sizeof buf);
        put_int(OV_TE_CAP, need);
    }

    pick_set(idx);
    ann = ann_list(&n);
    a = &ann[idx];

    te_num_fresh = fresh;
    te_num_radius = a->size;
    te_num_val = num_val_of(a->num);
    te_num_card = (a->ntext > 0 || fresh) ? num_meta_card(a) : (num_style == NUM_STYLE_CARD);
    int te_style = (a->ntext > 0 || fresh) ? num_meta_style(a) : ov_text_style();
    uint16_t te_font = (a->ntext > 0 || fresh) ? num_font_of(a->num) : ov_text_font();
    if (a->ntext > 0 || fresh) {
        te_num_tcolor_on = num_meta_has_tcolor(a);
        te_num_tcolor = te_num_tcolor_on ? num_meta_tcolor(a) : 0u;
    } else {
        te_num_tcolor_on = (num_text_color >= 0);
        te_num_tcolor = te_num_tcolor_on ? ((uint32_t)num_text_color & 0xFFFFFFu) : 0u;
    }

    POINT pos = (a->npt >= 2) ? a->pt[1] : default_callout_pos(a->pt[0], a->size);
    put_pt(OV_TE_POS, pos);
    put_int(OV_TE_PX, font_px_for(te_num_radius));
    put_int(OV_TE_COLOR, (int)a->color);
    O[OV_TE_ON] = 1;
    O[OV_TE_STYLE] = (unsigned char)(te_style & TEXT_STYLE_MASK);
    te_font_put(te_font);
    put_int(OV_TE_EDIT1, idx + 1);
    put_int(OV_TE_LEN, a->ntext);
    uint32_t caret = ((uint32_t)a->ntext << 16) | (uint32_t)a->ntext;
    put_int(OV_TE_CARET, (int)caret);

    WCHAR *tbuf;
    memcpy(&tbuf, O + OV_TE_BUF, sizeof tbuf);
    if (a->ntext > 0 && a->text)
        memcpy(tbuf, a->text, (size_t)a->ntext * sizeof(WCHAR));

    ImmAssociateContext(get_hwnd(OV_HWND), get_himc(OV_HIMC));
    text_caret_create();
    bump_act_ver();
    if (click_pt)
        text_caret_at(*click_pt, false);
    return true;
}

/* ---- public interface ---------------------------------------------------------------- */

void ov_number_reset(void)
{
    num_next_override = 0;
    te_num_fresh = false;
    te_was_blank_fresh = false;
    te_num_radius = 0;
    te_num_val = 0;
    te_num_card = false;
    te_num_tcolor_on = false;
    te_num_tcolor = 0;
}

bool ov_number_te_was_blank_fresh(void)
{
    bool v = te_was_blank_fresh;
    te_was_blank_fresh = false;
    return v;
}

uint16_t ov_number_active_font(void)
{
    if (ov_number_te_active())
        return te_font_get();
    const OvAnno *a = picked_num(NULL);
    if (a)
        return num_font_of(a->num);
    return ov_text_font();
}

void ov_number_set_font(uint16_t fid)
{
    fid &= AN_FONT_MASK;
    if (ov_number_te_active()) {
        if (te_font_get() != fid) {
            te_font_put(fid);
            DestroyCaret();
            text_caret_create();
            bump_act_ver();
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
            bump_act_ver();
        }
    }
}

void ov_number_text_color_load(int rgb_or_neg1)
{
    num_text_color = (rgb_or_neg1 >= 0 && rgb_or_neg1 <= 0xFFFFFF) ? rgb_or_neg1 : -1;
}

int ov_number_text_color_default(void)
{
    return num_text_color;
}

int ov_number_active_text_color(void)
{
    if (ov_number_te_active())
        return te_num_tcolor_on ? (int)(te_num_tcolor & 0xFFFFFFu) : -1;
    const OvAnno *a = picked_num(NULL);
    if (a && a->ntext > 0)
        return num_meta_has_tcolor(a) ? (int)num_meta_tcolor(a) : -1;
    return num_text_color;
}

void ov_number_set_text_color(int rgb_or_neg1)
{
    int tc = (rgb_or_neg1 >= 0 && rgb_or_neg1 <= 0xFFFFFF) ? rgb_or_neg1 : -1;
    num_text_color = tc;
    if (ov_number_te_active()) {
        te_num_tcolor_on = (tc >= 0);
        te_num_tcolor = tc >= 0 ? ((uint32_t)tc & 0xFFFFFFu) : 0u;
        bump_act_ver();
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
            bump_act_ver();
        }
    }
}

bool ov_number_choose_text_color(HWND hw)
{
    int cur = ov_number_active_text_color();
    uint32_t init = cur >= 0 ? (uint32_t)cur : (ov_number_te_active() ? (uint32_t)get_int(OV_TE_COLOR) :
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
        bump_act_ver();
    }
}

uint32_t ov_number_te_text_color(void)
{
    if (te_num_tcolor_on)
        return te_num_tcolor & 0xFFFFFFu;
    return (uint32_t)get_int(OV_TE_COLOR);
}

uint32_t ov_te_text_color(void)
{
    if (ov_number_te_active())
        return ov_number_te_text_color();
    return (uint32_t)get_int(OV_TE_COLOR);
}

void ov_number_clear_override(void)
{
    num_next_override = 0;
}

void ov_number_style_load(int style)
{
    num_style = CLAMPI(style, NUM_STYLE_PLAIN, NUM_STYLE_CARD);
}

int ov_number_style(void)
{
    return num_style;
}

int ov_number_active_style(void)
{
    if (ov_number_te_active())
        return te_num_card ? NUM_STYLE_CARD : NUM_STYLE_OUTLINE;
    const OvAnno *a = picked_num(NULL);
    if (a) {
        if (a->ntext <= 0)
            return NUM_STYLE_PLAIN;
        return num_meta_card(a) ? NUM_STYLE_CARD : NUM_STYLE_OUTLINE;
    }
    return num_style;
}

bool ov_number_card_default(void)
{
    return num_style == NUM_STYLE_CARD;
}

bool ov_number_set_style(int style)
{
    int s = CLAMPI(style, NUM_STYLE_PLAIN, NUM_STYLE_CARD);
    num_style = s;

    if (ov_number_te_active()) {
        if (s == NUM_STYLE_PLAIN) {
            put_int(OV_TE_LEN, 0);
            ov_number_te_end(true);
            te_was_blank_fresh = false;
            return false;
        }
        bool card = (s == NUM_STYLE_CARD);
        if (te_num_card != card) {
            te_num_card = card;
            bump_act_ver();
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
                bump_act_ver();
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
                bump_act_ver();
            }
            return true;
        }
        num_te_begin(idx, false, NULL);
        return false;
    }
    return true;
}

int ov_number_next(void)
{
    if (num_next_override > 0)
        return num_next_override;
    int n = 0, max_v = 0;
    const OvAnno *ann = ann_list(&n);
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
        return te_num_val;
    const OvAnno *a = picked_num(NULL);
    if (a)
        return num_val_of(a->num);
    return ov_number_next();
}

void ov_number_step(int dir)
{
    int step = dir > 0 ? 1 : -1;
    if (ov_number_te_active()) {
        int v = CLAMPI(te_num_val + step, 1, 999);
        if (v != te_num_val) {
            te_num_val = v;
            bump_act_ver();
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
            num_next_override = 0;
            bump_act_ver();
        }
        return;
    }
    num_next_override = CLAMPI(ov_number_next() + step, 1, 999);
}

bool ov_number_key(UINT vk, unsigned mods)
{
    if (get_int(OV_PHASE) != PH_EDIT || O[OV_TE_ON] || get_int(OV_DRAG) != DR_NONE)
        return false;
    if (mods & (MOD_CONTROL | MOD_ALT | MOD_WIN))
        return false;
    bool has_target = (picked_num(NULL) != NULL) || (get_int(OV_PICK) < 0 && get_int(OV_TOOL) == T_NUMBER);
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
        RECT box = anno_box(a);
        int fpx = font_px_for(a->size);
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
        box = anno_box(a);
        float sx, sy, qx, qy;
        if (connector_endpoints(a->pt[0], a->size, box, &sx, &sy, &qx, &qy))
            d_line(s, sx, sy, qx, qy, line_w_for(a->size), a->color, 255);
    }

    draw_circle_and_num(s, dc, a->pt[0], a->size, num_val_of(a->num), a->color);

    if (has_box) {
        uint32_t tcol = num_meta_tcolor(a);
        int tstyle = num_meta_style(a);
        draw_box_chrome(s, box, a->size, a->color, tcol, num_meta_card(a));
        if (dc && a->ntext > 0 && a->text) {
            text_draw(dc, a->text, a->ntext, a->pt[1],
                      pack_font_arg(font_px_for(a->size), tstyle, num_font_of(a->num)), tcol);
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
    if (mode != ANNO_REEDIT_ON && idx != get_int(OV_PICK))
        return -1;
    int n = 0;
    const OvAnno *ann = ann_list(&n);
    return (idx < n && ann[idx].tool == T_NUMBER) ? idx : -1;
}

int ov_number_grab_code_for(int idx, POINT p)
{
    int n = 0;
    const OvAnno *ann = ann_list(&n);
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
            RECT box = anno_box(a);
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
            RECT obox = anno_box(orig);
            int obcx = (obox.left + obox.right) / 2, obcy = (obox.top + obox.bottom) / 2;
            int dx = (obcx + delta.x) - a->pt[0].x;
            int dy = (obcy + delta.y) - a->pt[0].y;
            if ((dx < 0 ? -dx : dx) < (dy < 0 ? -dy : dy))
                np.x -= dx;
            else
                np.y -= dy;
        }
        if (ov_clip_selection()) {
            RECT sel = get_rc(OV_SEL);
            if (!rect_empty(&sel)) {
                RECT obox = anno_box(orig);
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
        RECT box = rect_inflate(anno_box(a), S(2));
        d_dash_frame(s, box, 0, 0xFFFFFF, S(3));
    }
}

void ov_number_drag_update(POINT p)
{
    if (!O[OV_HAS_ACT])
        return;
    OvAnno *act = (OvAnno *)(O + OV_ACT);
    if (act->tool != T_NUMBER || act->npt <= 0)
        return;
    int thresh = MAXI(act->size, S(8));
    int dx = p.x - act->pt[0].x, dy = p.y - act->pt[0].y;
    if (act->npt < 2 && dx * dx + dy * dy <= thresh * thresh)
        return;
    POINT tpos = drag_callout_pos(act->pt[0], p, act->size);
    if (act->npt < 2) {
        if (!anno_push(act, tpos))
            return;
        act->radius = num_meta_pack(num_style == NUM_STYLE_CARD, ov_text_style(),
                                    num_text_color >= 0, (uint32_t)(num_text_color >= 0 ? num_text_color : 0));
    } else {
        act->pt[1] = tpos;
    }
    bump_act_ver();
}

void ov_number_end_draw(bool interactive)
{
    put_int(OV_DRAG, DR_NONE);
    if (!O[OV_HAS_ACT])
        return;
    OvAnno *act = (OvAnno *)(O + OV_ACT);
    O[OV_HAS_ACT] = 0;
    bump_act_ver();
    act->num = num_pack(num_val_of(act->num), ov_text_font());
    if (num_next_override > 0) {
        num_next_override++;
        if (num_next_override > 999)
            num_next_override = 999;
    }
    bool want_callout = interactive && (act->npt >= 2 || num_style != NUM_STYLE_PLAIN);
    if (want_callout) {
        if (act->npt < 2) {
            if (!anno_push(act, default_callout_pos(act->pt[0], act->size))) {
                commit_anno(act, false);
                return;
            }
        }
        act->radius = num_meta_pack(num_style == NUM_STYLE_CARD, ov_text_style(),
                                    num_text_color >= 0, (uint32_t)(num_text_color >= 0 ? num_text_color : 0));
        commit_anno(act, true);
        int idx = get_int(OV_NANN) - 1;
        if (!num_te_begin(idx, true, NULL)) {
            int n = 0;
            OvAnno *ann = ann_list(&n);
            if (idx >= 0 && idx < n) {
                ann[idx].npt = 1;
                ann[idx].radius = 0;
            }
            pick_clear();
        }
    } else {
        if (act->npt > 1)
            act->npt = 1;
        act->radius = 0;
        commit_anno(act, false);
    }
}

void ov_number_dblclick(int idx, POINT p)
{
    int n = 0;
    const OvAnno *ann = ann_list(&n);
    if (idx < 0 || idx >= n || ann[idx].tool != T_NUMBER)
        return;
    bool in_box = false;
    if (ann[idx].npt >= 2 && ann[idx].ntext > 0) {
        RECT box = rect_inflate(anno_box(&ann[idx]), S(2));
        in_box = rect_has(&box, p.x, p.y);
    }
    num_te_begin(idx, false, in_box ? &p : NULL);
}

bool ov_number_te_active(void)
{
    if (!O[OV_TE_ON])
        return false;
    int e = get_int(OV_TE_EDIT1) - 1, n = 0;
    const OvAnno *ann = ann_list(&n);
    return e >= 0 && e < n && ann && ann[e].tool == T_NUMBER;
}

int ov_number_te_radius(void)
{
    return te_num_radius > 0 ? te_num_radius : ov_style_tool_px(T_NUMBER);
}

void ov_number_te_set_radius(int px)
{
    if (!ov_number_te_active() || px <= 0 || px == te_num_radius)
        return;
    te_num_radius = px;
    put_int(OV_TE_PX, font_px_for(px));
    DestroyCaret();
    text_caret_create();
    bump_act_ver();
}

bool ov_number_te_box(RECT *out)
{
    if (!ov_number_te_active())
        return false;
    const WCHAR *tbuf;
    memcpy(&tbuf, O + OV_TE_BUF, sizeof tbuf);
    int len = get_int(OV_TE_LEN);
    int tstyle = (int)(O[OV_TE_STYLE] & TEXT_STYLE_MASK);
    RECT box = callout_box_for(tbuf, len, get_pt(OV_TE_POS), ov_number_te_radius(), tstyle, te_font_get(), true);
    if (out) *out = box;
    return true;
}

bool ov_number_te_bounds(RECT *out)
{
    if (!ov_number_te_active())
        return false;
    int e = get_int(OV_TE_EDIT1) - 1, n = 0;
    const OvAnno *ann = ann_list(&n);
    if (e < 0 || e >= n)
        return false;
    int r = ov_number_te_radius();
    POINT c = ann[e].pt[0];
    int m = r + 3;
    RECT cr = {c.x - m, c.y - m, c.x + m + 1, c.y + m + 1};
    RECT box = {0};
    ov_number_te_box(&box);
    int fpx = font_px_for(r);
    int bm = MAXI(4, fpx / 4 + 3);
    if (out) *out = rect_union(cr, rect_inflate(box, bm));
    return true;
}

bool ov_number_te_hit(POINT p)
{
    RECT box = {0};
    if (!ov_number_te_box(&box))
        return false;
    RECT hit = rect_inflate(box, S(2));
    return rect_has(&hit, p.x, p.y);
}

void ov_number_te_draw_chrome(const Surf *s, HDC dc)
{
    if (!ov_number_te_active() || !s)
        return;
    int e = get_int(OV_TE_EDIT1) - 1, n = 0;
    const OvAnno *ann = ann_list(&n);
    if (e < 0 || e >= n)
        return;

    int r = ov_number_te_radius();
    uint32_t col = (uint32_t)get_int(OV_TE_COLOR);
    POINT c = ann[e].pt[0];
    RECT box = {0};
    ov_number_te_box(&box);

    float sx, sy, qx, qy;
    if (connector_endpoints(c, r, box, &sx, &sy, &qx, &qy))
        d_line(s, sx, sy, qx, qy, line_w_for(r), col, 255);
    draw_circle_and_num(s, dc, c, r, te_num_val, col);
    draw_box_chrome(s, box, r, col, ov_number_te_text_color(), te_num_card);
}

void ov_number_te_end(bool keep)
{
    te_was_blank_fresh = false;
    if (!O[OV_TE_ON])
        return;
    O[OV_TE_ON] = 0;
    DestroyCaret();
    KillTimer(get_hwnd(OV_HWND), TIMER_CARET);
    ImmAssociateContext(get_hwnd(OV_HWND), NULL);

    int e = get_int(OV_TE_EDIT1) - 1;
    put_int(OV_TE_EDIT1, 0);

    const WCHAR *tbuf;
    memcpy(&tbuf, O + OV_TE_BUF, sizeof tbuf);
    int len = get_int(OV_TE_LEN);
    bool blank = true;
    for (int i = 0; i < len; i++) {
        if (tbuf[i] != L' ' && tbuf[i] != L'\n') {
            blank = false;
            break;
        }
    }

    int n = 0;
    OvAnno *ann = ann_list(&n);
    if (e >= 0 && e < n && ann && ann[e].tool == T_NUMBER) {
        OvAnno *a = &ann[e];
        uint32_t te_col = (uint32_t)get_int(OV_TE_COLOR);
        int te_r = ov_number_te_radius();
        POINT te_pos = get_pt(OV_TE_POS);
        int packed_num = num_pack(te_num_val, te_font_get());
        int new_rad = num_meta_pack(te_num_card, (int)(O[OV_TE_STYLE] & TEXT_STYLE_MASK),
                                    te_num_tcolor_on, te_num_tcolor);

        if (te_num_fresh) {
            a->size = te_r;
            a->color = te_col;
            a->num = packed_num;
            if (!keep || blank) {
                if (keep && blank)
                    te_was_blank_fresh = true;
                mem_free(a->text);
                a->text = NULL;
                a->ntext = 0;
                a->npt = 1;
                a->radius = 0;
            } else {
                WCHAR *dup = wcs_dup(tbuf, len);
                if (dup) {
                    mem_free(a->text);
                    a->text = dup;
                    a->ntext = len;
                    if (a->npt >= 2)
                        a->pt[1] = te_pos;
                    a->radius = new_rad;
                } else {
                    a->npt = 1;
                    a->radius = 0;
                }
            }
        } else if (keep) {
            if (blank) {
                bool had_box = a->ntext > 0 || a->npt >= 2 || a->radius != 0;
                bool meta_changed = a->size != te_r || a->color != te_col || a->num != packed_num;
                if (had_box || meta_changed) {
                    OvAnno old = {0};
                    if (anno_copy(&old, a) && op_push(OP_EDIT, e, &old)) {
                        mem_free(a->text);
                        a->text = NULL;
                        a->ntext = 0;
                        a->npt = 1;
                        a->radius = 0;
                        a->size = te_r;
                        a->color = te_col;
                        a->num = packed_num;
                    }
                }
            } else {
                bool changed = a->npt < 2 || a->pt[1].x != te_pos.x || a->pt[1].y != te_pos.y ||
                               a->ntext != len || a->size != te_r || a->color != te_col ||
                               a->num != packed_num || a->radius != new_rad ||
                               (a->text && memcmp(a->text, tbuf, (size_t)len * sizeof(WCHAR)) != 0);
                if (changed) {
                    WCHAR *dup = wcs_dup(tbuf, len);
                    OvAnno old = {0};
                    if (dup && anno_copy(&old, a)) {
                        if (a->cap < 2) {
                            POINT *pt = mem_grow(a->pt, 2 * sizeof *pt);
                            if (pt) {
                                a->pt = pt;
                                a->cap = 2;
                            }
                        }
                        if (a->cap >= 2 && op_push(OP_EDIT, e, &old)) {
                            mem_free(a->text);
                            a->text = dup;
                            a->ntext = len;
                            a->pt[1] = te_pos;
                            a->npt = 2;
                            a->size = te_r;
                            a->color = te_col;
                            a->num = packed_num;
                            a->radius = new_rad;
                            dup = NULL;
                        } else {
                            anno_free(&old);
                        }
                    }
                    mem_free(dup);
                }
            }
        }
    }

    te_num_fresh = false;
    te_num_tcolor_on = false;
    te_num_tcolor = 0;
    if (get_int(OV_PICK) == e)
        pick_clear();
    put_int(OV_TE_LEN, 0);
    bump_act_ver();
}

bool ov_number_on_delete(const OvAnno *removed)
{
    if (!removed || removed->tool != T_NUMBER)
        return false;
    num_next_override = 0;

    int d = num_val_of(removed->num), n = 0;
    OvAnno *ann = ann_list(&n);
    bool any_higher = false;
    for (int i = 0; i < n; i++) {
        if (ann[i].tool != T_NUMBER)
            continue;
        int v = num_val_of(ann[i].num);
        if (v == d)
            return false;
        if (v > d)
            any_higher = true;
    }
    if (!any_higher)
        return false;
    for (int i = 0; i < n; i++) {
        if (ann[i].tool == T_NUMBER) {
            int v = num_val_of(ann[i].num);
            if (v > d)
                ann[i].num = num_pack(v - 1, num_font_of(ann[i].num));
        }
    }
    return true;
}

void ov_number_apply_del_renum(void *op_raw, bool back)
{
    OvOp *op = (OvOp *)op_raw;
    if (!op)
        return;
    int n = 0;
    OvAnno *ann;
    if (back) {
        int d = num_val_of(op->a.num);
        if (!list_insert(op->idx, &op->a))
            return;
        ann = ann_list(&n);
        for (int i = 0; i < n; i++) {
            if (i != op->idx && ann[i].tool == T_NUMBER) {
                int v = num_val_of(ann[i].num);
                if (v >= d)
                    ann[i].num = num_pack(v + 1, num_font_of(ann[i].num));
            }
        }
    } else {
        list_remove(op->idx, &op->a);
        int d = num_val_of(op->a.num);
        ann = ann_list(&n);
        for (int i = 0; i < n; i++) {
            if (ann[i].tool == T_NUMBER) {
                int v = num_val_of(ann[i].num);
                if (v > d)
                    ann[i].num = num_pack(v - 1, num_font_of(ann[i].num));
            }
        }
    }
}
