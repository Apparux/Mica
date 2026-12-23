/* Wheel size focus preview and Quick-Mark preview overlay rasterizer (PASS_TOP & GDI). */
#include "overlay/ov_internal.h"
#include "capture/shot.h"
#include <math.h>
#include <xmmintrin.h>

static bool preview_on;
static POINT preview_pt;

static int floor_int(float x) { int n = (int)x; return n - (n > x); }
static int ceil_int(float x) { int n = (int)x; return n + (n < x); }
static float fast_sqrt(float x) { return _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(x > 0.f ? x : 0.f))); }

static bool preview_tool_ok(int tool)
{
    if (tool == T_MARKER)
        return ov_marker_mode() != MARKER_AREA;
    return (tool >= T_RECT && tool <= T_NUMBER) || tool == T_MOSAIC || tool == T_PEN ||
           tool == T_ARROW || tool == T_LINE || tool == T_TEXT;
}

void ov_preview_hide(void)
{
    if (!preview_on) return;
    preview_on = false;
    HWND h = ov_get_hwnd(OV_HWND);
    if (h) KillTimer(h, TIMER_PREVIEW);
    ov_put_int(OV_ACT_VER, ov_get_int(OV_ACT_VER) + 1);
}

void ov_preview_track(POINT p)
{
    if (!preview_on) return;
    RECT sel = ov_get_rc(OV_SEL);
    if (!rect_has(&sel, p.x, p.y) || tb_hit(p) != 0) {
        ov_preview_hide();
        return;
    }
    if (p.x != preview_pt.x || p.y != preview_pt.y) {
        preview_pt = p;
        ov_put_int(OV_ACT_VER, ov_get_int(OV_ACT_VER) + 1);
    }
}

void ov_preview_show_at(POINT p)
{
    if (!O[OV_TE_ON] && ov_get_int(OV_DRAG) == DR_NONE && ov_get_int(OV_PICK) < 0 && !O[OV_STYLE_PICK]) {
        int tool = ov_get_int(OV_TOOL);
        RECT sel = ov_get_rc(OV_SEL);
        if (preview_tool_ok(tool) && rect_has(&sel, p.x, p.y) && !tb_hit(p)) {
            preview_on = true;
            preview_pt = p;
            SetTimer(ov_get_hwnd(OV_HWND), TIMER_PREVIEW, 850, NULL);
            ov_put_int(OV_ACT_VER, ov_get_int(OV_ACT_VER) + 1);
            return;
        }
    }
    ov_preview_hide();
}

static inline void pm_blend(uint32_t *dst, uint32_t rgb, int a)
{
    if (a <= 0) return;
    if (a >= 255) {
        *dst = 0xFF000000u | (rgb & 0xFFFFFFu);
        return;
    }
    uint32_t sr = (rgb >> 16) & 255u, sg = (rgb >> 8) & 255u, sb = rgb & 255u;
    uint32_t d = *dst, da = d >> 24, dr = (d >> 16) & 255u, dg = (d >> 8) & 255u, db = d & 255u;
    uint32_t ia = (uint32_t)(255 - a);
    uint32_t oa = (uint32_t)a + (da * ia + 127u) / 255u;
    uint32_t or_ = (sr * (uint32_t)a + dr * ia + 127u) / 255u;
    uint32_t og = (sg * (uint32_t)a + dg * ia + 127u) / 255u;
    uint32_t ob = (sb * (uint32_t)a + db * ia + 127u) / 255u;
    *dst = (oa << 24) | (or_ << 16) | (og << 8) | ob;
}

static void pm_disc(const Surf *s, float cx, float cy, float r, uint32_t rgb, int alpha)
{
    int x0 = MAXI(s->clip.left, floor_int(cx - r - 1.f));
    int y0 = MAXI(s->clip.top, floor_int(cy - r - 1.f));
    int x1 = MINI(s->clip.right, ceil_int(cx + r + 1.f));
    int y1 = MINI(s->clip.bottom, ceil_int(cy + r + 1.f));
    for (int y = y0; y < y1; ++y) {
        float dy = y + .5f - cy;
        uint32_t *row = surf_at(s, x0, y);
        for (int x = x0; x < x1; ++x, ++row) {
            float dx = x + .5f - cx;
            float cov = CLAMPI(r + .5f - fast_sqrt(dx * dx + dy * dy), 0.f, 1.f);
            if (cov > 0.f) pm_blend(row, rgb, (int)(cov * alpha + .5f));
        }
    }
}

static void pm_ring(const Surf *s, float cx, float cy, float r_in, float r_out, uint32_t rgb, int alpha,
                    bool grad, float gx0, float gw)
{
    int x0 = MAXI(s->clip.left, floor_int(cx - r_out - 1.f));
    int y0 = MAXI(s->clip.top, floor_int(cy - r_out - 1.f));
    int x1 = MINI(s->clip.right, ceil_int(cx + r_out + 1.f));
    int y1 = MINI(s->clip.bottom, ceil_int(cy + r_out + 1.f));
    int wgrad = MAXI(1, (int)lroundf(gw));
    for (int y = y0; y < y1; ++y) {
        float dy = y + .5f - cy;
        uint32_t *row = surf_at(s, x0, y);
        for (int x = x0; x < x1; ++x, ++row) {
            float dx = x + .5f - cx;
            float d = fast_sqrt(dx * dx + dy * dy);
            float cov = CLAMPI(r_out + .5f - d, 0.f, 1.f) - (r_in > 0.f ? CLAMPI(r_in + .5f - d, 0.f, 1.f) : 0.f);
            if (cov > 0.f) {
                uint32_t c = grad ? ov_gradient_color(CLAMPI((int)lroundf((float)x - gx0), 0, wgrad - 1), wgrad) : rgb;
                pm_blend(row, c, (int)(cov * alpha + .5f));
            }
        }
    }
}

static void pm_line(const Surf *s, float ax, float ay, float bx, float by, float half_w, uint32_t rgb, int alpha,
                    bool grad, float gx0, float gw)
{
    float vx = bx - ax, vy = by - ay, len2 = vx * vx + vy * vy;
    int x0 = MAXI(s->clip.left, floor_int(MINI(ax, bx) - half_w - 1.f));
    int y0 = MAXI(s->clip.top, floor_int(MINI(ay, by) - half_w - 1.f));
    int x1 = MINI(s->clip.right, ceil_int(MAXI(ax, bx) + half_w + 1.f));
    int y1 = MINI(s->clip.bottom, ceil_int(MAXI(ay, by) + half_w + 1.f));
    int wgrad = MAXI(1, (int)lroundf(gw));
    for (int y = y0; y < y1; ++y) {
        float py = y + .5f;
        uint32_t *row = surf_at(s, x0, y);
        for (int x = x0; x < x1; ++x, ++row) {
            float px = x + .5f;
            float t = len2 > 0.f ? CLAMPI(((px - ax) * vx + (py - ay) * vy) / len2, 0.f, 1.f) : 0.f;
            float dx = ax + t * vx - px, dy = ay + t * vy - py;
            float cov = CLAMPI(half_w + .5f - fast_sqrt(dx * dx + dy * dy), 0.f, 1.f);
            if (cov > 0.f) {
                uint32_t c = grad ? ov_gradient_color(CLAMPI((int)lroundf((float)x - gx0), 0, wgrad - 1), wgrad) : rgb;
                pm_blend(row, c, (int)(cov * alpha + .5f));
            }
        }
    }
}

static void pm_tri(const Surf *s, float ax, float ay, float bx, float by, float cx, float cy,
                   uint32_t rgb, int alpha, bool grad, float gx0, float gw)
{
    if ((bx - ax) * (cy - ay) - (by - ay) * (cx - ax) < 0.f) {
        float tx = bx, ty = by;
        bx = cx; by = cy; cx = tx; cy = ty;
    }
    int x0 = MAXI(s->clip.left, floor_int(MINI(ax, MINI(bx, cx))));
    int y0 = MAXI(s->clip.top, floor_int(MINI(ay, MINI(by, cy))));
    int x1 = MINI(s->clip.right, ceil_int(MAXI(ax, MAXI(bx, cx))) + 1);
    int y1 = MINI(s->clip.bottom, ceil_int(MAXI(ay, MAXI(by, cy))) + 1);
    int wgrad = MAXI(1, (int)lroundf(gw));
    for (int y = y0; y < y1; ++y) {
        uint32_t *row = surf_at(s, x0, y);
        for (int x = x0; x < x1; ++x, ++row) {
            int hits = 0;
            for (int sy = 0; sy < 4; ++sy) {
                float py = (float)y + (sy + .5f) * .25f;
                for (int sx = 0; sx < 4; ++sx) {
                    float px = (float)x + (sx + .5f) * .25f;
                    if ((bx - ax) * (py - ay) - (by - ay) * (px - ax) >= 0.f &&
                        (cx - bx) * (py - by) - (cy - by) * (px - bx) >= 0.f &&
                        (ax - cx) * (py - cy) - (ay - cy) * (px - cx) >= 0.f)
                        hits++;
                }
            }
            if (hits) {
                uint32_t c = grad ? ov_gradient_color(CLAMPI((int)lroundf((float)x - gx0), 0, wgrad - 1), wgrad) : rgb;
                pm_blend(row, c, (hits * alpha + 8) / 16);
            }
        }
    }
}

static void pm_round_box(const Surf *s, RECT r, float rad, float ring, uint32_t rgb, int alpha)
{
    float l = (float)r.left, t = (float)r.top, ri = (float)r.right, b = (float)r.bottom;
    float cx = (l + ri) * .5f, cy = (t + b) * .5f, hw = (ri - l) * .5f, hh = (b - t) * .5f;
    rad = CLAMPI(rad, 0.f, MINI(hw, hh));
    int x0 = MAXI(s->clip.left, r.left - 1), y0 = MAXI(s->clip.top, r.top - 1);
    int x1 = MINI(s->clip.right, r.right + 1), y1 = MINI(s->clip.bottom, r.bottom + 1);
    for (int y = y0; y < y1; ++y) {
        float qy = fabsf(y + .5f - cy) - (hh - rad);
        uint32_t *row = surf_at(s, x0, y);
        for (int x = x0; x < x1; ++x, ++row) {
            float qx = fabsf(x + .5f - cx) - (hw - rad), d;
            if (qx <= 0.f && qy <= 0.f) d = MAXI(qx, qy) - rad;
            else {
                float u = MAXI(qx, 0.f), v = MAXI(qy, 0.f);
                d = fast_sqrt(u * u + v * v) - rad;
            }
            float cov = CLAMPI(.5f - d, 0.f, 1.f);
            if (ring > 0.f) cov -= CLAMPI(.5f - d - ring, 0.f, 1.f);
            if (cov > 0.f) pm_blend(row, rgb, (int)(cov * alpha + .5f));
        }
    }
}

static void pm_rect(const Surf *s, RECT r, uint32_t rgb, int alpha)
{
    RECT cl = rect_isect(r, s->clip);
    for (int y = cl.top; y < cl.bottom; ++y) {
        uint32_t *row = surf_at(s, cl.left, y);
        for (int x = cl.left; x < cl.right; ++x, ++row)
            pm_blend(row, rgb, alpha);
    }
}

static void pm_digit(const Surf *s, int x0, int y0, int ps, int d, uint32_t rgb, int alpha)
{
    static const uint16_t kGlyph[10] = {075557, 026227, 071747, 071717, 055711, 074717, 074757, 071122, 075757, 075717};
    uint16_t bits = kGlyph[CLAMPI(d, 0, 9)];
    for (int r = 0; r < 5; ++r)
        for (int c = 0; c < 3; ++c)
            if (bits & (1u << (14 - (r * 3 + c))))
                pm_rect(s, (RECT){x0 + c * ps, y0 + r * ps, x0 + (c + 1) * ps, y0 + (r + 1) * ps}, rgb, alpha);
}

typedef struct {
    int tool, px, sz, style, ps;
    int px0, py0;
    float sc, cx, cy;
    uint32_t color;
    bool blur, dashed, grad, solid;
    RECT shape, badge, total;
} PreviewGeom;

static void preview_geom(PreviewGeom *g)
{
    g->tool = ov_get_int(OV_TOOL);
    g->px = ov_style_tool_px(g->tool);
    g->sz = ov_style_prop_size();
    g->style = ov_style_fill_mode();
    g->sc = ov_scale();
    g->ps = MAXI(1, (int)lroundf(g->sc));
    g->px0 = preview_pt.x;
    g->py0 = preview_pt.y;
    g->cx = g->px0 + .5f;
    g->cy = g->py0 + .5f;
    g->color = ov_style_current_color();
    g->blur = g->tool == T_MOSAIC && g->style == MOSAIC_BLUR;
    g->dashed = g->tool == T_ARROW && (g->style & STROKE_DASHED) != 0;
    g->grad = ((g->tool == T_ARROW || g->tool == T_LINE) && (g->style & STROKE_GRADIENT) != 0) ||
              ((g->tool == T_RECT || g->tool == T_ELLIPSE) && g->style == SHAPE_GRADIENT);
    g->solid = (g->tool == T_RECT || g->tool == T_ELLIPSE) && g->style == SHAPE_SOLID;

    if (g->tool == T_PEN || g->tool == T_MARKER || g->tool == T_NUMBER) {
        float r = g->tool == T_NUMBER ? (float)g->px : MAXI(.5f, g->px * .5f);
        int e = ceil_int(r + 2.5f);
        g->shape = (RECT){g->px0 - e, g->py0 - e, g->px0 + e + 1, g->py0 + e + 1};
    } else if (g->tool == T_LINE) {
        float r = MAXI(.5f, g->px * .5f), hl = MAXI(14.f * g->sc, g->px * 1.25f);
        int hw = ceil_int(hl + r + 2.5f), hh = ceil_int(r + 2.5f);
        g->shape = (RECT){g->px0 - hw, g->py0 - hh, g->px0 + hw + 1, g->py0 + hh + 1};
    } else if (g->tool == T_ARROW) {
        int hk = (g->style & STROKE_HEAD_MASK) >> STROKE_HEAD_SHIFT;
        float r = MAXI(.5f, g->px * .5f), head = (3.f * g->px + 8.f) * (hk == ARROW_HEAD_BARBED ? 1.12f : 1.f);
        float shaft = MAXI(20.f * g->sc, head * .7f), hr = head * .55f;
        int hw = ceil_int((shaft + head) * .5f + head * .3f + r + 2.5f);
        int hh = ceil_int(MAXI(hr, r) + 2.5f);
        g->shape = (RECT){g->px0 - hw, g->py0 - hh, g->px0 + hw + 1, g->py0 + hh + 1};
    } else if (g->tool == T_RECT || g->tool == T_ELLIPSE) {
        float half = MAXI(14.f * g->sc, g->px + 6.f * g->sc);
        int e = ceil_int(half + 2.5f);
        g->shape = (RECT){g->px0 - e, g->py0 - e, g->px0 + e + 1, g->py0 + e + 1};
    } else if (g->tool == T_MOSAIC) {
        if (g->blur) {
            float r = MAXI(10.f * g->sc, g->px * .85f);
            int e = ceil_int(r + 2.5f);
            g->shape = (RECT){g->px0 - e, g->py0 - e, g->px0 + e + 1, g->py0 + e + 1};
        } else {
            g->shape = (RECT){g->px0 - g->px - 1, g->py0 - g->px - 1, g->px0 + g->px + 2, g->py0 + g->px + 2};
        }
    } else {
        float hh = MAXI(5.f, g->px * .5f), lw = MAXI(1.f, g->sc);
        int ex = ceil_int(4.f * g->sc + lw + 2.5f), ey = ceil_int(hh + lw + 2.5f);
        g->shape = (RECT){g->px0 - ex, g->py0 - ey, g->px0 + ex + 1, g->py0 + ey + 1};
    }

    int digits = g->sz >= 100 ? 3 : g->sz >= 10 ? 2 : 1;
    int tw = digits * 3 * g->ps + (digits - 1) * g->ps, th = 5 * g->ps;
    int bw = tw + 8 * g->ps, bh = th + 4 * g->ps;
    int gap = MAXI(3, (int)lroundf(4.f * g->sc));
    int bt = g->shape.bottom + gap;
    int vh = ov_get_int(OV_SHOT + SHOT_VH);
    if (bt + bh + 2 > vh && g->shape.top - gap - bh >= 0)
        bt = g->shape.top - gap - bh;
    int bl = g->px0 - bw / 2;
    g->badge = (RECT){bl, bt, bl + bw, bt + bh};
    UnionRect(&g->total, &g->shape, &g->badge);
    InflateRect(&g->total, 2, 2);
}

void ov_preview_bounds(RECT *out)
{
    RECT r = {0};
    if (preview_on) {
        PreviewGeom g;
        preview_geom(&g);
        r = g.total;
    }
    RECT qm_rc;
    if (ov_quick_mark_box(&qm_rc)) {
        int pad = ceil_int(3.f * ov_scale()) + 2;
        RECT qr = rect_inflate(qm_rc, pad);
        r = rect_empty(&r) ? qr : rect_union(r, qr);
    }
    *out = r;
}

void ov_preview_draw(const Surf *s)
{
    RECT qm_rc;
    if (ov_quick_mark_box(&qm_rc)) {
        float sc = ov_scale();
        int pad = ceil_int(3.f * sc) + 2;
        RECT qr = rect_inflate(qm_rc, pad);
        RECT ov = rect_isect(qr, s->clip);
        if (!rect_empty(&ov)) {
            uint32_t accent = ui_pal[P_RING];
            pm_rect(s, qm_rc, accent, 28);
            pm_round_box(s, rect_inflate(qm_rc, 1), 2.f * sc, MAXI(1.5f, 1.8f * sc), accent, 235);
            d_dash_frame(s, qm_rc, 0xFFFFFFu, 0x0F172Au, MAXI(4, (int)lroundf(4.f * sc)));
        }
    }
    if (!preview_on) return;
    PreviewGeom g;
    preview_geom(&g);
    RECT ov = rect_isect(g.total, s->clip);
    if (rect_empty(&ov)) return;

    int luma = (int)(((g.color >> 16) & 255u) * 3u + ((g.color >> 8) & 255u) * 6u + (g.color & 255u));
    uint32_t contrast = luma > 1275 ? 0x000000 : 0xFFFFFF;

    switch (g.tool) {
    case T_PEN: {
        float r = MAXI(.5f, g.px * .5f);
        pm_disc(s, g.cx, g.cy, r, g.color, 255);
        pm_ring(s, g.cx, g.cy, r, r + 1.f, 0x000000, 150, false, 0.f, 0.f);
        pm_ring(s, g.cx, g.cy, r + 1.f, r + 2.f, 0xFFFFFF, 210, false, 0.f, 0.f);
        break;
    }
    case T_MARKER: {
        float r = MAXI(1.f, g.px * .5f);
        pm_disc(s, g.cx, g.cy, r, g.color, 145);
        pm_ring(s, g.cx, g.cy, MAXI(0.f, r - 1.f), r, g.color, 225, false, 0.f, 0.f);
        pm_ring(s, g.cx, g.cy, r, r + 1.2f, 0xFFFFFF, 175, false, 0.f, 0.f);
        break;
    }
    case T_LINE: {
        float r = MAXI(.5f, g.px * .5f), hl = MAXI(14.f * g.sc, g.px * 1.25f);
        float x0 = g.cx - hl, x1 = g.cx + hl;
        if (g.px <= 3)
            pm_line(s, x0, g.cy, x1, g.cy, r + 1.2f, g.grad ? 0x000000 : contrast, 130, false, 0.f, 0.f);
        pm_line(s, x0, g.cy, x1, g.cy, r, g.color, 255, g.grad, x0, x1 - x0);
        break;
    }
    case T_ARROW: {
        int hk = (g.style & STROKE_HEAD_MASK) >> STROKE_HEAD_SHIFT;
        float r = MAXI(.5f, g.px * .5f), head = (3.f * g.px + 8.f) * (hk == ARROW_HEAD_BARBED ? 1.12f : 1.f);
        float shaft = MAXI(20.f * g.sc, head * .7f), tot = shaft + head;
        float x0 = g.cx - tot * .5f, tip = g.cx + tot * .5f, base = tip - head, hr = head * .5f;
        if (hk == ARROW_HEAD_TAPERED) {
            float notch = tip - head * .78f, nhr = CLAMPI(hr * .32f, 1.5f, hr * .45f);
            pm_tri(s, x0, g.cy, notch, g.cy - nhr, notch, g.cy + nhr, g.color, 255, g.grad, x0, tot);
            pm_tri(s, tip, g.cy, base, g.cy - hr, notch, g.cy - nhr, g.color, 255, g.grad, x0, tot);
            pm_tri(s, tip, g.cy, notch, g.cy - nhr, notch, g.cy + nhr, g.color, 255, g.grad, x0, tot);
            pm_tri(s, tip, g.cy, notch, g.cy + nhr, base, g.cy + hr, g.color, 255, g.grad, x0, tot);
            break;
        }
        if (hk == ARROW_HEAD_TAPERED_HOLLOW) {
            float ow = CLAMPI(g.px * 0.34f + 0.3f, 0.9f, hr * 0.25f);
            float notch = tip - head * .78f, nhr = CLAMPI(hr * .32f, 1.5f, hr * .45f);
            pm_line(s, x0, g.cy, notch, g.cy - nhr, ow, g.color, 255, g.grad, x0, tot);
            pm_line(s, notch, g.cy - nhr, base, g.cy - hr, ow, g.color, 255, g.grad, x0, tot);
            pm_line(s, base, g.cy - hr, tip, g.cy, ow, g.color, 255, g.grad, x0, tot);
            pm_line(s, x0, g.cy, notch, g.cy + nhr, ow, g.color, 255, g.grad, x0, tot);
            pm_line(s, notch, g.cy + nhr, base, g.cy + hr, ow, g.color, 255, g.grad, x0, tot);
            pm_line(s, base, g.cy + hr, tip, g.cy, ow, g.color, 255, g.grad, x0, tot);
            break;
        }
        float shaft_s = x0, shaft_e = base + 2.f;
        if (hk == ARROW_HEAD_OPEN) shaft_e = tip;
        else if (hk == ARROW_HEAD_BARBED) shaft_e = tip - head * .70f;
        else if (hk == ARROW_HEAD_HOLLOW) shaft_e = MAXI(x0, base - r);
        else if (hk == ARROW_HEAD_DOUBLE) {
            float dh = MINI(head * .78f, tot * .32f);
            shaft_s = x0 + dh - 2.f;
            shaft_e = tip - dh + 2.f;
            float dhr = dh * .5f;
            pm_tri(s, x0, g.cy, x0 + dh, g.cy + dhr, x0 + dh, g.cy - dhr, g.color, 255, g.grad, x0, tot);
            pm_tri(s, tip, g.cy, tip - dh, g.cy + dhr, tip - dh, g.cy - dhr, g.color, 255, g.grad, x0, tot);
        } else if (hk == ARROW_HEAD_DOT) {
            float dr = MAXI(g.px * 1.15f, r + 2.5f);
            pm_disc(s, x0 + dr * .4f, g.cy, dr, g.grad ? ov_gradient_color(0, 10001) : g.color, 255);
            shaft_s = x0 + dr * .4f;
        }
        if (shaft_e > shaft_s) {
            if (g.dashed) {
                float seg = MAXI(2.f, (shaft_e - shaft_s) * .42f);
                pm_line(s, shaft_s, g.cy, shaft_s + seg, g.cy, r, g.color, 255, g.grad, x0, tot);
                if (shaft_e - (shaft_s + seg * 1.45f) > 1.f)
                    pm_line(s, shaft_s + seg * 1.45f, g.cy, shaft_e, g.cy, r, g.color, 255, g.grad, x0, tot);
            } else {
                pm_line(s, shaft_s, g.cy, shaft_e, g.cy, r, g.color, 255, g.grad, x0, tot);
            }
        }
        if (hk == ARROW_HEAD_BARBED) {
            float notch = tip - head * .70f;
            pm_tri(s, tip, g.cy, base, g.cy - hr, notch, g.cy, g.color, 255, g.grad, x0, tot);
            pm_tri(s, tip, g.cy, notch, g.cy, base, g.cy + hr, g.color, 255, g.grad, x0, tot);
        } else if (hk == ARROW_HEAD_HOLLOW) {
            float ow = CLAMPI(g.px * 0.42f, 0.8f, head * 0.12f);
            pm_line(s, base, g.cy - hr, base, g.cy + hr, ow, g.color, 255, g.grad, x0, tot);
            pm_line(s, base, g.cy - hr, tip, g.cy, ow, g.color, 255, g.grad, x0, tot);
            pm_line(s, base, g.cy + hr, tip, g.cy, ow, g.color, 255, g.grad, x0, tot);
        } else if (hk == ARROW_HEAD_OPEN) {
            pm_line(s, base, g.cy - hr, tip, g.cy, r, g.color, 255, g.grad, x0, tot);
            pm_line(s, base, g.cy + hr, tip, g.cy, r, g.color, 255, g.grad, x0, tot);
        } else if (hk != ARROW_HEAD_DOUBLE) {
            pm_tri(s, tip, g.cy, base, g.cy + hr, base, g.cy - hr, g.color, 255, g.grad, x0, tot);
        }
        break;
    }
    case T_RECT: {
        int half = MAXI(14, (int)lroundf(MAXI(14.f * g.sc, g.px + 6.f * g.sc)));
        RECT box = {g.px0 - half, g.py0 - half, g.px0 + half + 1, g.py0 + half + 1};
        int bw = box.right - box.left;
        if (g.grad) {
            for (int x = MAXI(box.left, s->clip.left); x < MINI(box.right, s->clip.right); ++x) {
                uint32_t col = ov_gradient_color(x - box.left, bw);
                if (x < box.left + g.px || x >= box.right - g.px || 2 * g.px >= box.bottom - box.top) {
                    pm_rect(s, (RECT){x, box.top, x + 1, box.bottom}, col, 255);
                } else {
                    pm_rect(s, (RECT){x, box.top, x + 1, box.top + g.px}, col, 255);
                    pm_rect(s, (RECT){x, box.bottom - g.px, x + 1, box.bottom}, col, 255);
                }
            }
        } else if (g.solid) {
            pm_rect(s, box, g.color, 255);
        } else {
            int t = MINI(g.px, half);
            pm_rect(s, (RECT){box.left, box.top, box.right, box.top + t}, g.color, 255);
            pm_rect(s, (RECT){box.left, box.bottom - t, box.right, box.bottom}, g.color, 255);
            pm_rect(s, (RECT){box.left, box.top + t, box.left + t, box.bottom - t}, g.color, 255);
            pm_rect(s, (RECT){box.right - t, box.top + t, box.right, box.bottom - t}, g.color, 255);
        }
        break;
    }
    case T_ELLIPSE: {
        float outer = MAXI(14.f * g.sc, g.px + 6.f * g.sc);
        float inner = g.solid ? 0.f : MAXI(0.f, outer - g.px);
        pm_ring(s, g.cx, g.cy, inner, outer, g.color, 255, g.grad, g.cx - outer, outer * 2.f);
        break;
    }
    case T_MOSAIC:
        if (g.style == MOSAIC_BRUSH) {
            float r = g.px * .5f;
            pm_ring(s, g.cx, g.cy, MAXI(0.f, r - 1.f), r, 0x1C1C1E, 220, false, 0.f, 0.f);
            pm_ring(s, g.cx, g.cy, r, r + 1.f, 0xFFFFFF, 220, false, 0.f, 0.f);
        } else if (g.blur) {
            float r = MAXI(10.f * g.sc, g.px * .85f);
            for (int i = 4; i >= 1; --i)
                pm_disc(s, g.cx, g.cy, r * i * .25f, 0xD8D8DE, 45);
            pm_ring(s, g.cx, g.cy, r, r + 1.f, 0xFFFFFF, 190, false, 0.f, 0.f);
        } else {
            int d = g.px;
            pm_rect(s, (RECT){g.px0 - d, g.py0 - d, g.px0, g.py0}, 0xE5E5EA, 215);
            pm_rect(s, (RECT){g.px0, g.py0 - d, g.px0 + d, g.py0}, 0x6E6E73, 215);
            pm_rect(s, (RECT){g.px0 - d, g.py0, g.px0, g.py0 + d}, 0x6E6E73, 215);
            pm_rect(s, (RECT){g.px0, g.py0, g.px0 + d, g.py0 + d}, 0xE5E5EA, 215);
            pm_rect(s, (RECT){g.px0 - d - 1, g.py0 - d - 1, g.px0 + d + 1, g.py0 - d}, 0x1C1C1E, 180);
            pm_rect(s, (RECT){g.px0 - d - 1, g.py0 + d, g.px0 + d + 1, g.py0 + d + 1}, 0x1C1C1E, 180);
            pm_rect(s, (RECT){g.px0 - d - 1, g.py0 - d, g.px0 - d, g.py0 + d}, 0x1C1C1E, 180);
            pm_rect(s, (RECT){g.px0 + d, g.py0 - d, g.px0 + d + 1, g.py0 + d}, 0x1C1C1E, 180);
        }
        break;
    case T_NUMBER: {
        float r = (float)g.px;
        pm_disc(s, g.cx, g.cy, r, g.color, 255);
        pm_ring(s, g.cx, g.cy, r, r + 1.2f, 0xFFFFFF, 210, false, 0.f, 0.f);
        int ds = MAXI(1, (int)lroundf(r * .14f));
        pm_digit(s, g.px0 - (3 * ds) / 2, g.py0 - (5 * ds) / 2, ds, 1, contrast, 255);
        break;
    }
    case T_TEXT: {
        float hh = MAXI(5.f, g.px * .5f), serif = 4.f * g.sc, lw = MAXI(1.f, g.sc);
        pm_line(s, g.cx, g.cy - hh, g.cx, g.cy + hh, lw + 1.f, contrast, 170, false, 0.f, 0.f);
        pm_line(s, g.cx - serif, g.cy - hh, g.cx + serif, g.cy - hh, lw + .8f, contrast, 170, false, 0.f, 0.f);
        pm_line(s, g.cx - serif, g.cy + hh, g.cx + serif, g.cy + hh, lw + .8f, contrast, 170, false, 0.f, 0.f);
        pm_line(s, g.cx, g.cy - hh, g.cx, g.cy + hh, lw, g.color, 255, false, 0.f, 0.f);
        pm_line(s, g.cx - serif, g.cy - hh, g.cx + serif, g.cy - hh, lw * .85f, g.color, 255, false, 0.f, 0.f);
        pm_line(s, g.cx - serif, g.cy + hh, g.cx + serif, g.cy + hh, lw * .85f, g.color, 255, false, 0.f, 0.f);
        break;
    }
    }

    float rad = (g.badge.bottom - g.badge.top) * .45f;
    pm_round_box(s, g.badge, rad, 0.f, 0x0F172A, 235);
    pm_round_box(s, g.badge, rad, 1.f, 0x334155, 255);
    int digits = g.sz >= 100 ? 3 : g.sz >= 10 ? 2 : 1;
    int tx = g.badge.left + 4 * g.ps, ty = g.badge.top + 2 * g.ps;
    if (digits == 3) {
        pm_digit(s, tx, ty, g.ps, g.sz / 100, 0xFFFFFF, 255);
        tx += 4 * g.ps;
    }
    if (digits >= 2) {
        pm_digit(s, tx, ty, g.ps, (g.sz / 10) % 10, 0xFFFFFF, 255);
        tx += 4 * g.ps;
    }
    pm_digit(s, tx, ty, g.ps, g.sz % 10, 0xFFFFFF, 255);
}
