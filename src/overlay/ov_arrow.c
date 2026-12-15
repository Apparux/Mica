/* Two points keep a straight arrow. A bent arrow stores P0, C1, C2, P3
 * in the same owned point array used by move, cancel and undo. */
#include "overlay/ov_style.h"
#include <math.h>

static POINT control(const OvAnno *a, int i)
{
    if (a->npt == 4) return a->pt[i];
    POINT start = a->pt[0], end = a->pt[a->npt - 1];
    return (POINT){start.x + (end.x - start.x) * i / 3,
                   start.y + (end.y - start.y) * i / 3};
}

int ov_arrow_handles(POINT *handles, int *codes, const OvAnno *a)
{
    handles[0] = a->pt[0];
    handles[1] = a->pt[a->npt - 1];
    handles[2] = control(a, 1);
    handles[3] = control(a, 2);
    codes[0] = END_A;
    codes[1] = END_B;
    codes[2] = CTRL_A;
    codes[3] = CTRL_B;
    return 4;
}

void ov_arrow_bend(OvAnno *a, const OvAnno *orig, int code, POINT delta)
{
    if (orig->npt == 2 && !delta.x && !delta.y) {
        a->pt[1] = orig->pt[1];
        a->npt = 2;
        return;
    }
    if (a->cap < 4) {
        POINT *pt = mem_grow(a->pt, 4 * sizeof *pt);
        if (!pt) return;
        a->pt = pt;
        a->cap = 4;
    }
    a->pt[3] = orig->pt[orig->npt - 1];
    a->pt[1] = control(orig, 1);
    a->pt[2] = control(orig, 2);
    int i = code == CTRL_A ? 1 : 2;
    a->pt[i].x += delta.x;
    a->pt[i].y += delta.y;
    a->pt[i] = ov_clamp_sel_pt(a->pt[i]);
    a->npt = 4;
}

typedef struct { float x, y; } Vec;
typedef struct {
    Vec tip, base, left, right, notch;
    int step; /* segment index carrying base (for tip: segment ending at step; for start: starting at step) */
} ArrowEnd;

typedef struct {
    Vec p[4];
    int steps;
    float reach;
    float arc_len;
    float head_len;
    float head_hw;
    float neck_hw;
    ArrowEnd tip;
    ArrowEnd start;
    Vec shaft_end;
    int shaft_end_step;
    Vec neck_c, neck_l, neck_r;
    int neck_step;
} ArrowPath;

typedef struct {
    bool dashed;
    bool ink;
    float left, dash, gap;
} DashState;

static int floor_int(float x) { int n = (int)x; return n - (n > x); }
static int ceil_int(float x) { int n = (int)x; return n + (n < x); }

static int arrow_head_kind(int stroke)
{
    int h = (stroke & STROKE_HEAD_MASK) >> STROKE_HEAD_SHIFT;
    return (h >= 0 && h < ARROW_HEAD_COUNT) ? h : ARROW_HEAD_TRIANGLE;
}

static bool is_tapered_kind(int kind)
{
    return kind == ARROW_HEAD_TAPERED || kind == ARROW_HEAD_TAPERED_HOLLOW;
}

static Vec lerp(Vec a, Vec b, float t)
{
    return (Vec){a.x + t * (b.x - a.x), a.y + t * (b.y - a.y)};
}

static Vec sample(const ArrowPath *path, int i)
{
    const Vec *p = path->p;
    if (!i) return p[0];
    if (i == path->steps) return p[3];
    float t = (float)i / path->steps, u = 1.f - t;
    float a = u*u*u, b = 3*u*u*t, c = 3*u*t*t, d = t*t*t;
    return (Vec){a*p[0].x + b*p[1].x + c*p[2].x + d*p[3].x,
                 a*p[0].y + b*p[1].y + c*p[2].y + d*p[3].y};
}

static float distance2(Vec a, Vec b)
{
    float x = b.x - a.x, y = b.y - a.y;
    return x*x + y*y;
}

static float segment_distance2(Vec p, Vec a, Vec b)
{
    float dx = b.x - a.x, dy = b.y - a.y, len2 = dx*dx + dy*dy;
    float t = len2 ? ((p.x - a.x)*dx + (p.y - a.y)*dy) / len2 : 0.f;
    return distance2(p, lerp(a, b, CLAMPI(t, 0.f, 1.f)));
}

static bool point_in_tri(Vec p, Vec a, Vec b, Vec c)
{
    float d1 = (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
    float d2 = (c.x - b.x) * (p.y - b.y) - (c.y - b.y) * (p.x - b.x);
    float d3 = (a.x - c.x) * (p.y - c.y) - (a.y - c.y) * (p.x - c.x);
    bool has_neg = d1 < 0.f || d2 < 0.f || d3 < 0.f;
    bool has_pos = d1 > 0.f || d2 > 0.f || d3 > 0.f;
    return !(has_neg && has_pos);
}

static float max_reach2(const ArrowPath *path, bool from_tip, float stop_r)
{
    Vec anchor = from_tip ? path->p[3] : path->p[0];
    float reach2 = 0.f;
    float limit2 = stop_r * stop_r;
    if (from_tip) {
        for (int i = path->steps - 1; i >= 0; --i) {
            float d2 = distance2(anchor, sample(path, i));
            reach2 = MAXI(reach2, d2);
            if (reach2 >= limit2) break;
        }
    } else {
        for (int i = 1; i <= path->steps; ++i) {
            float d2 = distance2(anchor, sample(path, i));
            reach2 = MAXI(reach2, d2);
            if (reach2 >= limit2) break;
        }
    }
    return reach2;
}

/* Intersect the curve from tip (forward or backward) with circle of radius head. */
static bool find_end_head(const ArrowPath *path, bool from_tip, float head, float wing_ratio, ArrowEnd *out)
{
    Vec tip = from_tip ? path->p[3] : path->p[0];
    Vec inner = tip;
    int step_dir = from_tip ? -1 : 1;
    for (int i = from_tip ? path->steps : 0; from_tip ? (i > 0) : (i < path->steps); i += step_dir) {
        Vec outer = sample(path, i + step_dir);
        if (distance2(tip, outer) >= head * head) {
            float dx = outer.x - inner.x, dy = outer.y - inner.y;
            float x = inner.x - tip.x, y = inner.y - tip.y;
            float dot = dx*x + dy*y, len2 = dx*dx + dy*dy;
            if (len2 <= 0.f) return false;
            float disc = dot*dot + len2 * (head*head - x*x - y*y);
            float t = (sqrtf(MAXI(0.f, disc)) - dot) / len2;
            Vec base = lerp(inner, outer, CLAMPI(t, 0.f, 1.f));
            float nx = (tip.y - base.y) * wing_ratio, ny = (base.x - tip.x) * wing_ratio;
            out->tip = tip;
            out->base = base;
            out->left = (Vec){base.x + nx, base.y + ny};
            out->right = (Vec){base.x - nx, base.y - ny};
            out->notch = lerp(tip, base, 0.70f);
            out->step = i;
            return true;
        }
        inner = outer;
    }
    return false;
}

static bool arrow_path(ArrowPath *path, const OvAnno *a, int kind)
{
    Vec *p = path->p;
    for (int i = 0; i < a->npt; ++i)
        p[i] = (Vec){a->pt[i].x + .5f, a->pt[i].y + .5f};
    path->steps = 1;
    if (a->npt != 4) {
        p[3] = p[a->npt - 1];
    } else {
        /* Linear interpolation error <= max |B''| / (8 * steps^2).
         * The L1 norm bounds both endpoint second derivatives and their blend. */
        float bend = 0.f;
        for (int i = 0; i < 2; ++i) {
            float k = fabsf(p[i].x - 2*p[i+1].x + p[i+2].x)
                    + fabsf(p[i].y - 2*p[i+1].y + p[i+2].y);
            bend = MAXI(bend, k);
        }
        path->steps += (int)sqrtf(3.f * bend); /* at most 1/4 pixel error */
    }

    if (is_tapered_kind(kind)) {
        float arc = 0.f;
        Vec prev = p[0];
        for (int i = 1; i <= path->steps; ++i) {
            Vec cur = sample(path, i);
            arc += sqrtf(distance2(prev, cur));
            prev = cur;
        }
        if (arc < 1.f) return false;
        float tip_reach2 = max_reach2(path, true, arc);
        if (tip_reach2 < 1.f) return false;
        float reach = sqrtf(tip_reach2);
        path->arc_len = arc;
        path->reach = reach;

        float sz = (float)a->size;
        float min_h = MINI(0.55f * arc, MAXI(10.f, 1.5f * sz + 6.f));
        float max_h = MINI(0.55f * arc, 3.f * sz + 52.f);
        float raw_h = arc * 0.16f * (0.75f + 0.0625f * sz) + 1.2f * sz + 4.f;
        float head_len = CLAMPI(raw_h, min_h, MAXI(min_h, max_h));
        head_len = MINI(head_len, 0.85f * reach);
        if (head_len < 1.f) return false;

        if (!find_end_head(path, true, head_len, 0.52f, &path->tip)) return false;
        ArrowEnd neck_end;
        if (!find_end_head(path, true, 0.78f * head_len, 0.f, &neck_end)) return false;

        float head_hw = 0.52f * head_len;
        float neck_hw = CLAMPI(0.30f * head_hw, 1.2f, head_hw * 0.45f);
        Vec tip = path->tip.tip;
        float ndx = tip.x - neck_end.base.x, ndy = tip.y - neck_end.base.y;
        float nlen = sqrtf(ndx * ndx + ndy * ndy);
        float lnx = nlen > 0.f ? ndy / nlen : 0.f;
        float lny = nlen > 0.f ? -ndx / nlen : 0.f;

        path->head_len = head_len;
        path->head_hw = head_hw;
        path->neck_hw = neck_hw;
        path->neck_c = neck_end.base;
        path->neck_l = (Vec){neck_end.base.x + lnx * neck_hw, neck_end.base.y + lny * neck_hw};
        path->neck_r = (Vec){neck_end.base.x - lnx * neck_hw, neck_end.base.y - lny * neck_hw};
        path->neck_step = neck_end.step;
        path->shaft_end = neck_end.base;
        path->shaft_end_step = neck_end.step;
        path->start.base = p[0];
        path->start.step = 0;
        return true;
    }

    float base_head = 3.f * a->size + 8.f;
    if (kind == ARROW_HEAD_BARBED) base_head *= 1.12f;
    float tip_reach2 = max_reach2(path, true, base_head / 0.7f);
    if (tip_reach2 < 1.f) return false;
    float reach = sqrtf(tip_reach2);
    float head = MINI(base_head, 0.7f * reach);
    if (kind == ARROW_HEAD_DOUBLE) {
        float start_reach2 = max_reach2(path, false, base_head / 0.35f);
        if (start_reach2 < 1.f) return false;
        float min_reach = MINI(reach, sqrtf(start_reach2));
        head = MINI(head, 0.35f * min_reach);
    }
    path->reach = reach;

    float wing = 0.50f;
    if (kind == ARROW_HEAD_BARBED || kind == ARROW_HEAD_HOLLOW) wing = 0.52f;
    else if (kind == ARROW_HEAD_OPEN) wing = 0.55f;

    if (!find_end_head(path, true, head, wing, &path->tip)) return false;

    if (kind == ARROW_HEAD_DOUBLE) {
        if (!find_end_head(path, false, head, wing, &path->start)) return false;
    } else {
        path->start.base = p[0];
        path->start.step = 0;
    }

    /* Shaft endpoint near the tip depends on head geometry so caps never poke into hollow/open interiors. */
    path->shaft_end = path->tip.base;
    path->shaft_end_step = path->tip.step;
    if (kind == ARROW_HEAD_OPEN) {
        path->shaft_end = path->tip.tip;
        path->shaft_end_step = path->steps;
    } else if (kind == ARROW_HEAD_BARBED) {
        ArrowEnd tmp;
        if (find_end_head(path, true, 0.72f * head, 0.f, &tmp)) {
            path->shaft_end = tmp.base;
            path->shaft_end_step = tmp.step;
        }
    } else if (kind == ARROW_HEAD_HOLLOW) {
        float ow = CLAMPI(a->size * 0.85f, 1.5f, head * 0.24f);
        float extra = MAXI(0.f, a->size * 0.5f - ow * 0.45f);
        float r_stop = MINI(reach * 0.96f, head + extra);
        ArrowEnd tmp;
        if (find_end_head(path, true, r_stop, 0.f, &tmp)) {
            path->shaft_end = tmp.base;
            path->shaft_end_step = tmp.step;
        }
    }
    return true;
}

/* Work along the dominant axis so even a long diagonal only visits pixels
 * near the stroke. Color interpolates linearly from c0 at `from` to c1 at `to`. */
static void gradient_segment(const Surf *s, Vec from, Vec to, float radius,
                             float c0, float c1, float total, bool head)
{
    float dx = to.x - from.x, dy = to.y - from.y;
    bool vertical = fabsf(dy) > fabsf(dx);
    float major = vertical ? dy : dx, minor = vertical ? dx : dy;
    float origin = vertical ? from.y : from.x, side = vertical ? from.x : from.y;
    float len = sqrtf(dx*dx + dy*dy);
    float u = len ? major / len : 1.f, v = len ? minor / len : 0.f;
    float slope = major ? minor / major : 0.f;
    float pad = radius + 1.f, end = origin + major;
    int first = MAXI(vertical ? s->clip.top : s->clip.left, (int)(MINI(origin, end) - pad) - 1);
    int limit = MINI(vertical ? s->clip.bottom : s->clip.right, (int)(MAXI(origin, end) + pad) + 1);
    int low = vertical ? s->clip.left : s->clip.top, high = vertical ? s->clip.right : s->clip.bottom;
    float scale = total > 0.f ? 10000.f / total : 0.f;
    for (int i = first; i < limit; ++i) {
        float delta = i + .5f - origin;
        float center = side + slope * CLAMPI(delta, MINI(0.f, major), MAXI(0.f, major));
        float reach = 1.42f * pad;
        int min_j = MAXI(low, (int)(center - reach) - 1);
        int max_j = MINI(high, (int)(center + reach) + 1);
        for (int j = min_j; j < max_j; ++j) {
            float lateral = j + .5f - side;
            float along = u*delta + v*lateral, across = fabsf(v*delta - u*lateral);
            float pos = CLAMPI(along, 0.f, len);
            float coverage;
            if (head) {
                /* The base is one head length wide. These are signed distances
                 * to its base and the closer of its two sloping edges. */
                coverage = .5f + MINI(along, (len - along - 2.f*across) * .4472136f);
            } else {
                float over = along - pos;
                coverage = radius + .5f - sqrtf(over*over + across*across);
            }
            if (coverage <= 0.f) continue;
            float frac = len > 0.f ? pos / len : 0.f;
            float dist = c0 + frac * (c1 - c0);
            int t = CLAMPI((int)(dist * scale + .5f), 0, 10000);
            uint32_t c = ov_gradient_color(t, 10001);
            int x = vertical ? j : i, y = vertical ? i : j;
            if (coverage >= 1.f) *surf_at(s, x, y) = 0xFF000000u | c;
            else d_fill_alpha(s, (RECT){x, y, x+1, y+1}, c, (int)(255.f * coverage + .5f));
        }
    }
}

/* Linearly-tapered capsule along dominant axis (radius r0 at `from` -> r1 at `to`). */
static void tapered_segment(const Surf *s, Vec from, Vec to, float r0, float r1,
                            uint32_t color, bool grad, float c0, float c1, float total)
{
    float dx = to.x - from.x, dy = to.y - from.y;
    bool vertical = fabsf(dy) > fabsf(dx);
    float major = vertical ? dy : dx, minor = vertical ? dx : dy;
    float origin = vertical ? from.y : from.x, side = vertical ? from.x : from.y;
    float len = sqrtf(dx*dx + dy*dy);
    float u = len ? major / len : 1.f, v = len ? minor / len : 0.f;
    float slope = major ? minor / major : 0.f;
    float pad = MAXI(r0, r1) + 1.f, end = origin + major;
    int first = MAXI(vertical ? s->clip.top : s->clip.left, (int)(MINI(origin, end) - pad) - 1);
    int limit = MINI(vertical ? s->clip.bottom : s->clip.right, (int)(MAXI(origin, end) + pad) + 1);
    int low = vertical ? s->clip.left : s->clip.top, high = vertical ? s->clip.right : s->clip.bottom;
    float scale = total > 0.f ? 10000.f / total : 0.f;
    for (int i = first; i < limit; ++i) {
        float delta = i + .5f - origin;
        float center = side + slope * CLAMPI(delta, MINI(0.f, major), MAXI(0.f, major));
        float reach = 1.42f * pad;
        int min_j = MAXI(low, (int)(center - reach) - 1);
        int max_j = MINI(high, (int)(center + reach) + 1);
        for (int j = min_j; j < max_j; ++j) {
            float lateral = j + .5f - side;
            float along = u*delta + v*lateral, across = fabsf(v*delta - u*lateral);
            float pos = CLAMPI(along, 0.f, len);
            float frac = len > 0.f ? pos / len : 0.f;
            float over = along - pos;
            float local_r = r0 + frac * (r1 - r0);
            float coverage = local_r + .5f - sqrtf(over*over + across*across);
            if (coverage <= 0.f) continue;
            uint32_t c = color;
            if (grad) {
                float dist = c0 + frac * (c1 - c0);
                int t = CLAMPI((int)(dist * scale + .5f), 0, 10000);
                c = ov_gradient_color(t, 10001);
            }
            int x = vertical ? j : i, y = vertical ? i : j;
            if (coverage >= 1.f) *surf_at(s, x, y) = 0xFF000000u | c;
            else d_fill_alpha(s, (RECT){x, y, x+1, y+1}, c, (int)(255.f * coverage + .5f));
        }
    }
}

static void draw_poly_sdf(const Surf *s, const Vec *v, int nv, const Vec *tris, int ntri,
                          Vec g_from, Vec g_to, uint32_t color, bool grad, float c0, float c1, float total)
{
    float min_x = v[0].x, max_x = v[0].x, min_y = v[0].y, max_y = v[0].y;
    for (int i = 1; i < nv; ++i) {
        min_x = MINI(min_x, v[i].x);
        max_x = MAXI(max_x, v[i].x);
        min_y = MINI(min_y, v[i].y);
        max_y = MAXI(max_y, v[i].y);
    }
    int x0 = MAXI(s->clip.left, floor_int(min_x) - 1);
    int y0 = MAXI(s->clip.top, floor_int(min_y) - 1);
    int x1 = MINI(s->clip.right, ceil_int(max_x) + 1);
    int y1 = MINI(s->clip.bottom, ceil_int(max_y) + 1);

    float dx = g_to.x - g_from.x, dy = g_to.y - g_from.y;
    float glen = sqrtf(dx*dx + dy*dy);
    float scale = total > 0.f ? 10000.f / total : 0.f;

    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            Vec p = {x + .5f, y + .5f};
            bool inside = false;
            for (int k = 0; k < ntri; ++k) {
                if (point_in_tri(p, tris[k*3], tris[k*3 + 1], tris[k*3 + 2])) {
                    inside = true;
                    break;
                }
            }
            float d2 = 1e30f;
            for (int k = 0; k < nv; ++k) {
                float e2 = segment_distance2(p, v[k], v[(k + 1) % nv]);
                d2 = MINI(d2, e2);
            }
            float sd = inside ? sqrtf(d2) : -sqrtf(d2);
            float cov = CLAMPI(0.5f + sd, 0.f, 1.f);
            if (cov <= 0.f) continue;

            uint32_t c = color;
            if (grad) {
                float proj = glen > 0.f ? ((p.x - g_from.x)*dx + (p.y - g_from.y)*dy) / glen : 0.f;
                float frac = glen > 0.f ? CLAMPI(proj / glen, 0.f, 1.f) : 0.f;
                int t = CLAMPI((int)((c0 + frac * (c1 - c0)) * scale + .5f), 0, 10000);
                c = ov_gradient_color(t, 10001);
            }
            if (cov >= 1.f) *surf_at(s, x, y) = 0xFF000000u | c;
            else d_fill_alpha(s, (RECT){x, y, x + 1, y + 1}, c, (int)(255.f * cov + .5f));
        }
    }
}

static void draw_barbed_head(const Surf *s, const ArrowEnd *e, uint32_t color,
                             bool grad, float walked, float total)
{
    Vec v[4] = {e->tip, e->left, e->notch, e->right};
    Vec tris[6] = {e->tip, e->left, e->notch, e->tip, e->notch, e->right};
    draw_poly_sdf(s, v, 4, tris, 2, e->notch, e->tip, color, grad, walked, total, total);
}

static void draw_tapered_head(const Surf *s, const ArrowPath *path, uint32_t color,
                              bool grad, float walked, float total)
{
    Vec v[5] = {path->tip.tip, path->tip.left, path->neck_l, path->neck_r, path->tip.right};
    Vec tris[9] = {
        path->tip.tip, path->tip.left, path->neck_l,
        path->tip.tip, path->neck_l, path->neck_r,
        path->tip.tip, path->neck_r, path->tip.right,
    };
    draw_poly_sdf(s, v, 5, tris, 3, path->neck_c, path->tip.tip, color, grad, walked, total, total);
}

static void draw_filled_tri(const Surf *s, const ArrowEnd *e, uint32_t color)
{
    float tri[6] = {e->tip.x, e->tip.y, e->left.x, e->left.y, e->right.x, e->right.y};
    d_convex(s, tri, 3, color, 255);
}

static void stroke_seg_plain(const Surf *s, Vec from, Vec to, float width, uint32_t color,
                             bool grad, float c0, float c1, float total)
{
    if (grad)
        gradient_segment(s, from, to, width * .5f, c0, c1, total, false);
    else
        d_line(s, from.x, from.y, to.x, to.y, width, color, 255);
}

static void stroke_seg_dashed(const Surf *s, Vec from, Vec to, float width, uint32_t color,
                              bool grad, float c0, float c1, float total, DashState *ds)
{
    if (!ds || !ds->dashed) {
        stroke_seg_plain(s, from, to, width, color, grad, c0, c1, total);
        return;
    }
    float len = sqrtf(distance2(from, to));
    if (len <= 0.f) return;
    for (float at = 0.f; at < len;) {
        float advance = MINI(ds->left, len - at);
        if (ds->ink) {
            float t0 = at / len, t1 = (at + advance) / len;
            Vec s0 = lerp(from, to, t0), s1 = lerp(from, to, t1);
            float dc0 = c0 + t0 * (c1 - c0), dc1 = c0 + t1 * (c1 - c0);
            stroke_seg_plain(s, s0, s1, width, color, grad, dc0, dc1, total);
        }
        at += advance;
        ds->left -= advance;
        if (ds->left <= 0.f) {
            ds->ink = !ds->ink;
            ds->left = ds->ink ? ds->dash : ds->gap;
        }
    }
}

static void draw_tapered_arrow(const OvAnno *a, const Surf *s, const ArrowPath *path, int kind)
{
    bool grad = (a->stroke & STROKE_GRADIENT) != 0;
    bool dashed = (a->stroke & STROKE_DASHED) != 0;
    float shaft_len = 0.f;
    Vec prev = path->p[0];
    for (int i = 1; i <= path->neck_step; ++i) {
        Vec next = (i == path->neck_step) ? path->neck_c : sample(path, i);
        shaft_len += sqrtf(distance2(prev, next));
        prev = next;
    }
    float head_nt = sqrtf(distance2(path->neck_c, path->tip.tip));
    float total = shaft_len + head_nt;

    if (kind == ARROW_HEAD_TAPERED) {
        if (a->npt != 4 && !dashed) {
            Vec v[6] = {
                path->p[0], path->neck_l, path->tip.left,
                path->tip.tip, path->tip.right, path->neck_r
            };
            Vec tris[12] = {
                path->p[0], path->neck_l, path->neck_r,
                path->tip.tip, path->tip.left, path->neck_l,
                path->tip.tip, path->neck_l, path->neck_r,
                path->tip.tip, path->neck_r, path->tip.right,
            };
            draw_poly_sdf(s, v, 6, tris, 4, path->p[0], path->tip.tip, a->color, grad, 0.f, total, total);
            return;
        }
        float tail_r = 0.35f;
        float walked = 0.f;
        float dash = MAXI(5.f, 3.f * a->size), gap = MAXI(4.f, 2.f * a->size);
        bool ink = true;
        float left = dash;
        Vec from = path->p[0];
        for (int i = 1; i <= path->neck_step; ++i) {
            Vec to = (i == path->neck_step) ? path->neck_c : sample(path, i);
            float seg_len = sqrtf(distance2(from, to));
            float r_from = shaft_len > 0.f ? tail_r + (walked / shaft_len) * (path->neck_hw - tail_r) : tail_r;
            float r_to = shaft_len > 0.f ? tail_r + ((walked + seg_len) / shaft_len) * (path->neck_hw - tail_r) : path->neck_hw;
            if (!dashed) {
                tapered_segment(s, from, to, r_from, r_to, a->color, grad, walked, walked + seg_len, total);
            } else if (seg_len > 0.f) {
                for (float at = 0.f; at < seg_len;) {
                    float advance = MINI(left, seg_len - at);
                    if (ink) {
                        float t0 = at / seg_len, t1 = (at + advance) / seg_len;
                        Vec s0 = lerp(from, to, t0), s1 = lerp(from, to, t1);
                        float sr0 = r_from + t0 * (r_to - r_from), sr1 = r_from + t1 * (r_to - r_from);
                        tapered_segment(s, s0, s1, sr0, sr1, a->color, grad, walked + at, walked + at + advance, total);
                    }
                    at += advance;
                    left -= advance;
                    if (left <= 0.f) {
                        ink = !ink;
                        left = ink ? dash : gap;
                    }
                }
            }
            walked += seg_len;
            from = to;
        }
        draw_tapered_head(s, path, a->color, grad, walked, total);
        return;
    }

    /* ARROW_HEAD_TAPERED_HOLLOW: continuous hollow perimeter around wedge shaft + barbed head. */
    float ow = CLAMPI(a->size * 0.65f + 0.6f, 1.8f, MAXI(1.8f, path->neck_hw * 0.72f));
    float dash = MAXI(5.f, 3.f * a->size), gap = MAXI(4.f, 2.f * a->size);
    DashState ds_u = {dashed, true, dash, dash, gap};
    DashState ds_d = {dashed, true, dash, dash, gap};
    Vec prev_c = path->p[0], prev_u = path->p[0], prev_d = path->p[0];
    float walked = 0.f;

    for (int i = 1; i <= path->neck_step; ++i) {
        Vec cur_c = (i == path->neck_step) ? path->neck_c : sample(path, i);
        float seg_len = sqrtf(distance2(prev_c, cur_c));
        Vec cur_u, cur_d;
        if (i == path->neck_step) {
            cur_u = path->neck_l;
            cur_d = path->neck_r;
        } else {
            Vec next_c = (i + 1 == path->neck_step) ? path->neck_c : sample(path, i + 1);
            Vec tang = {next_c.x - prev_c.x, next_c.y - prev_c.y};
            float tlen = sqrtf(tang.x * tang.x + tang.y * tang.y);
            float lnx = tlen > 0.f ? tang.y / tlen : 0.f;
            float lny = tlen > 0.f ? -tang.x / tlen : 0.f;
            float hw = shaft_len > 0.f ? ((walked + seg_len) / shaft_len) * path->neck_hw : 0.f;
            cur_u = (Vec){cur_c.x + lnx * hw, cur_c.y + lny * hw};
            cur_d = (Vec){cur_c.x - lnx * hw, cur_c.y - lny * hw};
        }
        stroke_seg_dashed(s, prev_u, cur_u, ow, a->color, grad, walked, walked + seg_len, total, &ds_u);
        stroke_seg_dashed(s, prev_d, cur_d, ow, a->color, grad, walked, walked + seg_len, total, &ds_d);
        walked += seg_len;
        prev_c = cur_c;
        prev_u = cur_u;
        prev_d = cur_d;
    }

    float wing_pos = MAXI(0.f, total - path->head_len);
    stroke_seg_dashed(s, path->neck_l, path->tip.left, ow, a->color, grad, walked, wing_pos, total, &ds_u);
    stroke_seg_dashed(s, path->tip.left, path->tip.tip, ow, a->color, grad, wing_pos, total, total, &ds_u);
    stroke_seg_dashed(s, path->neck_r, path->tip.right, ow, a->color, grad, walked, wing_pos, total, &ds_d);
    stroke_seg_dashed(s, path->tip.right, path->tip.tip, ow, a->color, grad, wing_pos, total, total, &ds_d);
}

static void shaft_segment(const Surf *s, const OvAnno *a, Vec from, Vec to, float at, float total)
{
    if (a->stroke & STROKE_GRADIENT) {
        float len = sqrtf(distance2(from, to));
        gradient_segment(s, from, to, a->size * .5f, at, at + len, total, false);
    } else {
        d_line(s, from.x, from.y, to.x, to.y, a->size, a->color, 255);
    }
}

void ov_stroke_draw(const OvAnno *a, const Surf *s)
{
    if (a->tool == T_LINE) {
        Vec from = {a->pt[0].x + .5f, a->pt[0].y + .5f};
        POINT end = a->pt[a->npt - 1];
        Vec to = {end.x + .5f, end.y + .5f};
        float len = sqrtf(distance2(from, to));
        gradient_segment(s, from, to, a->size * .5f, 0.f, len, len, false);
        return;
    }
    int kind = arrow_head_kind(a->stroke);
    if (a->npt != 4 && !a->stroke) {
        POINT from = a->pt[0], to = a->pt[a->npt - 1];
        d_arrow(s, from.x + .5f, from.y + .5f, to.x + .5f, to.y + .5f, a->size, a->color);
        return;
    }
    ArrowPath path;
    if (!arrow_path(&path, a, kind)) return;

    if (is_tapered_kind(kind)) {
        draw_tapered_arrow(a, s, &path, kind);
        return;
    }

    int start_step = path.start.step;
    int end_step = path.shaft_end_step;
    bool draw_shaft = true;
    if (kind == ARROW_HEAD_DOUBLE) {
        if (start_step >= end_step)
            draw_shaft = false;
        else if (start_step + 1 == end_step &&
                 distance2(path.p[0], path.shaft_end) <= distance2(path.p[0], path.start.base))
            draw_shaft = false;
    }

    float start_head_len = kind == ARROW_HEAD_DOUBLE ? sqrtf(distance2(path.start.base, path.p[0])) : 0.f;
    float tip_head_len = sqrtf(distance2(path.tip.base, path.tip.tip));
    if (kind == ARROW_HEAD_BARBED)
        tip_head_len = sqrtf(distance2(path.shaft_end, path.tip.tip));

    float shaft_len = 0.f;
    if (draw_shaft) {
        Vec prev = path.start.base;
        for (int i = start_step + 1; i <= end_step; ++i) {
            Vec next = (i == end_step) ? path.shaft_end : sample(&path, i);
            shaft_len += sqrtf(distance2(prev, next));
            prev = next;
        }
    }

    float total = start_head_len + shaft_len;
    if (kind != ARROW_HEAD_OPEN)
        total += tip_head_len;

    bool grad = (a->stroke & STROKE_GRADIENT) != 0;
    bool dashed = (a->stroke & STROKE_DASHED) != 0;
    float walked = start_head_len;

    if (draw_shaft) {
        Vec from = path.start.base;
        float dash = MAXI(5.f, 3.f * a->size), gap = MAXI(4.f, 2.f * a->size);
        bool ink = true;
        float left = dash;
        for (int i = start_step + 1; i <= end_step; ++i) {
            Vec to = (i == end_step) ? path.shaft_end : sample(&path, i);
            float len = (grad || dashed) ? sqrtf(distance2(from, to)) : 0.f;
            if (!dashed) {
                shaft_segment(s, a, from, to, walked, total);
            } else if (len > 0.f) {
                for (float at = 0.f; at < len;) {
                    float advance = MINI(left, len - at);
                    if (ink) {
                        Vec s0 = lerp(from, to, at / len);
                        Vec s1 = lerp(from, to, (at + advance) / len);
                        shaft_segment(s, a, s0, s1, walked + at, total);
                    }
                    at += advance;
                    left -= advance;
                    if (left <= 0.f) {
                        ink = !ink;
                        left = ink ? dash : gap;
                    }
                }
            }
            walked += len;
            from = to;
        }
    }

    /* Draw start embellishment (double head or dot). */
    if (kind == ARROW_HEAD_DOUBLE) {
        if (grad)
            gradient_segment(s, path.start.base, path.p[0], start_head_len * .5f, start_head_len, 0.f, total, true);
        else
            draw_filled_tri(s, &path.start, a->color);
    } else if (kind == ARROW_HEAD_DOT) {
        float dr = MAXI(a->size * 1.15f, a->size * 0.5f + 2.5f);
        uint32_t dot_col = grad ? ov_gradient_color(0, 10001) : a->color;
        d_disc(s, path.p[0].x, path.p[0].y, dr, dot_col, 255);
    }

    /* Draw tip arrowhead. */
    if (kind == ARROW_HEAD_BARBED) {
        draw_barbed_head(s, &path.tip, a->color, grad, walked, total);
    } else if (kind == ARROW_HEAD_HOLLOW) {
        float head = tip_head_len;
        float ow = CLAMPI(a->size * 0.85f, 1.5f, head * 0.24f);
        if (grad) {
            float edge_len = sqrtf(distance2(path.tip.left, path.tip.tip));
            float scale_e = head > 0.f ? edge_len / head : 1.f;
            int bt = total > 0.f ? CLAMPI((int)(walked * 10000.f / total + .5f), 0, 10000) : 0;
            d_line(s, path.tip.left.x, path.tip.left.y, path.tip.right.x, path.tip.right.y,
                   ow, ov_gradient_color(bt, 10001), 255);
            gradient_segment(s, path.tip.left, path.tip.tip, ow * .5f,
                             walked * scale_e, total * scale_e, total * scale_e, false);
            gradient_segment(s, path.tip.right, path.tip.tip, ow * .5f,
                             walked * scale_e, total * scale_e, total * scale_e, false);
        } else {
            d_line(s, path.tip.left.x, path.tip.left.y, path.tip.right.x, path.tip.right.y, ow, a->color, 255);
            d_line(s, path.tip.left.x, path.tip.left.y, path.tip.tip.x, path.tip.tip.y, ow, a->color, 255);
            d_line(s, path.tip.right.x, path.tip.right.y, path.tip.tip.x, path.tip.tip.y, ow, a->color, 255);
        }
    } else if (kind == ARROW_HEAD_OPEN) {
        if (grad) {
            float edge_len = sqrtf(distance2(path.tip.left, path.tip.tip));
            float scale_e = tip_head_len > 0.f ? edge_len / tip_head_len : 1.f;
            float base_at = MAXI(0.f, total - tip_head_len);
            gradient_segment(s, path.tip.left, path.tip.tip, a->size * .5f,
                             base_at * scale_e, total * scale_e, total * scale_e, false);
            gradient_segment(s, path.tip.right, path.tip.tip, a->size * .5f,
                             base_at * scale_e, total * scale_e, total * scale_e, false);
        } else {
            d_line(s, path.tip.left.x, path.tip.left.y, path.tip.tip.x, path.tip.tip.y, a->size, a->color, 255);
            d_line(s, path.tip.right.x, path.tip.right.y, path.tip.tip.x, path.tip.tip.y, a->size, a->color, 255);
        }
    } else {
        if (grad)
            gradient_segment(s, path.tip.base, path.tip.tip, tip_head_len * .5f, walked, total, total, true);
        else
            draw_filled_tri(s, &path.tip, a->color);
    }
}

static bool hit_tri(const ArrowEnd *e, Vec p, float margin)
{
    if (point_in_tri(p, e->tip, e->left, e->right)) return true;
    float m2 = margin * margin;
    return segment_distance2(p, e->tip, e->left) <= m2 ||
           segment_distance2(p, e->left, e->right) <= m2 ||
           segment_distance2(p, e->right, e->tip) <= m2;
}

bool ov_arrow_hit(const OvAnno *a, POINT point, int margin)
{
    int kind = arrow_head_kind(a->stroke);
    float pad = (is_tapered_kind(kind) ? 4.f * a->size + 52.f : 3.5f * a->size + 16.f) + margin;
    RECT bounds = {a->pt[0].x, a->pt[0].y, a->pt[0].x, a->pt[0].y};
    for (int i = 1; i < a->npt; ++i) {
        bounds.left = MINI(bounds.left, a->pt[i].x);
        bounds.top = MINI(bounds.top, a->pt[i].y);
        bounds.right = MAXI(bounds.right, a->pt[i].x);
        bounds.bottom = MAXI(bounds.bottom, a->pt[i].y);
    }
    if (point.x < bounds.left-pad || point.x > bounds.right+pad ||
        point.y < bounds.top-pad || point.y > bounds.bottom+pad) return false;

    ArrowPath path;
    if (!arrow_path(&path, a, kind)) return false;

    Vec p = {point.x + .5f, point.y + .5f};

    if (is_tapered_kind(kind)) {
        float shaft_len = 0.f;
        Vec prev = path.p[0];
        for (int i = 1; i <= path.neck_step; ++i) {
            Vec next = (i == path.neck_step) ? path.neck_c : sample(&path, i);
            shaft_len += sqrtf(distance2(prev, next));
            prev = next;
        }
        float walked = 0.f;
        Vec from = path.p[0];
        for (int i = 1; i <= path.neck_step; ++i) {
            Vec to = (i == path.neck_step) ? path.neck_c : sample(&path, i);
            float dx = to.x - from.x, dy = to.y - from.y, len2 = dx*dx + dy*dy;
            float seg_len = sqrtf(len2);
            float t = len2 > 0.f ? CLAMPI(((p.x - from.x)*dx + (p.y - from.y)*dy) / len2, 0.f, 1.f) : 0.f;
            float hw = shaft_len > 0.f ? ((walked + t * seg_len) / shaft_len) * path.neck_hw : path.neck_hw;
            float tol = hw + margin + 1.5f;
            if (distance2(p, lerp(from, to, t)) <= tol * tol) return true;
            walked += seg_len;
            from = to;
        }
        if (point_in_tri(p, path.tip.tip, path.tip.left, path.neck_l) ||
            point_in_tri(p, path.tip.tip, path.neck_l, path.neck_r) ||
            point_in_tri(p, path.tip.tip, path.neck_r, path.tip.right))
            return true;
        float m2 = (float)(margin + 2) * (margin + 2);
        return segment_distance2(p, path.tip.tip, path.tip.left) <= m2 ||
               segment_distance2(p, path.tip.left, path.neck_l) <= m2 ||
               segment_distance2(p, path.neck_r, path.tip.right) <= m2 ||
               segment_distance2(p, path.tip.right, path.tip.tip) <= m2;
    }

    float tol = margin + .5f * a->size + .5f;
    float tol2 = tol * tol;

    Vec from = path.start.base;
    for (int i = path.start.step + 1; i <= path.shaft_end_step; ++i) {
        Vec to = (i == path.shaft_end_step) ? path.shaft_end : sample(&path, i);
        if (segment_distance2(p, from, to) <= tol2) return true;
        from = to;
    }

    if (kind == ARROW_HEAD_OPEN) {
        return segment_distance2(p, path.tip.left, path.tip.tip) <= tol2 ||
               segment_distance2(p, path.tip.right, path.tip.tip) <= tol2;
    }
    if (kind == ARROW_HEAD_BARBED) {
        if (point_in_tri(p, path.tip.tip, path.tip.left, path.tip.notch) ||
            point_in_tri(p, path.tip.tip, path.tip.notch, path.tip.right))
            return true;
        float m2 = (float)margin * margin;
        if (segment_distance2(p, path.tip.tip, path.tip.left) <= m2 ||
            segment_distance2(p, path.tip.left, path.tip.notch) <= m2 ||
            segment_distance2(p, path.tip.notch, path.tip.right) <= m2 ||
            segment_distance2(p, path.tip.right, path.tip.tip) <= m2)
            return true;
    } else if (hit_tri(&path.tip, p, (float)margin)) {
        return true;
    }

    if (kind == ARROW_HEAD_DOUBLE && hit_tri(&path.start, p, (float)margin))
        return true;
    if (kind == ARROW_HEAD_DOT) {
        float dr = MAXI(a->size * 1.15f, a->size * 0.5f + 2.5f) + margin;
        if (distance2(p, path.p[0]) <= dr * dr) return true;
    }
    return false;
}

void ov_arrow_icon_draw(const Surf *s, RECT r, int head, uint32_t ink, float sc)
{
    if (!s || !s->px || rect_empty(&r)) return;
    float w = (float)(r.right - r.left), h = (float)(r.bottom - r.top);
    float cy = (r.top + r.bottom) * 0.5f;
    float pad = MAXI(2.f, w * 0.12f);
    float x0 = r.left + pad, x1 = r.right - pad;
    float len = x1 - x0;
    if (len < 6.f) return;

    float sw = CLAMPI(1.6f * sc, 1.4f, 2.5f);
    float hlen = CLAMPI(len * 0.36f, 5.f, h * 0.58f);
    float hh = hlen * 0.54f;

    switch (head) {
    case ARROW_HEAD_TAPERED: {
        float bx = x1 - hlen, nx = x1 - hlen * 0.78f, nhh = hh * 0.34f;
        Vec v[6] = {{x0, cy}, {nx, cy - nhh}, {bx, cy - hh}, {x1, cy}, {bx, cy + hh}, {nx, cy + nhh}};
        Vec tris[12] = {
            v[0], v[1], v[5],
            v[3], v[2], v[1],
            v[3], v[1], v[5],
            v[3], v[5], v[4],
        };
        draw_poly_sdf(s, v, 6, tris, 4, v[0], v[3], ink, false, 0.f, 0.f, 0.f);
        break;
    }
    case ARROW_HEAD_TAPERED_HOLLOW: {
        float ow = CLAMPI(1.25f * sc, 1.1f, 1.85f);
        float bx = x1 - hlen, nx = x1 - hlen * 0.78f, nhh = hh * 0.38f;
        d_line(s, x0, cy, nx, cy - nhh, ow, ink, 255);
        d_line(s, nx, cy - nhh, bx, cy - hh, ow, ink, 255);
        d_line(s, bx, cy - hh, x1, cy, ow, ink, 255);
        d_line(s, x0, cy, nx, cy + nhh, ow, ink, 255);
        d_line(s, nx, cy + nhh, bx, cy + hh, ow, ink, 255);
        d_line(s, bx, cy + hh, x1, cy, ow, ink, 255);
        break;
    }
    case ARROW_HEAD_BARBED: {
        float bh = MINI(len * 0.44f, hlen * 1.18f);
        float bhh = bh * 0.52f;
        float bx = x1 - bh, nx = x1 - bh * 0.68f;
        d_line(s, x0, cy, nx, cy, sw, ink, 255);
        ArrowEnd e = {.tip = {x1, cy}, .base = {bx, cy}, .left = {bx, cy - bhh},
                      .right = {bx, cy + bhh}, .notch = {nx, cy}};
        draw_barbed_head(s, &e, ink, false, 0.f, 0.f);
        break;
    }
    case ARROW_HEAD_HOLLOW: {
        float ow = CLAMPI(1.35f * sc, 1.2f, 2.0f);
        float bx = x1 - hlen;
        d_line(s, x0, cy, MAXI(x0, bx - ow * 0.4f), cy, sw, ink, 255);
        d_line(s, bx, cy - hh, bx, cy + hh, ow, ink, 255);
        d_line(s, bx, cy - hh, x1, cy, ow, ink, 255);
        d_line(s, bx, cy + hh, x1, cy, ow, ink, 255);
        break;
    }
    case ARROW_HEAD_OPEN:
        d_line(s, x0, cy, x1, cy, sw, ink, 255);
        d_line(s, x1 - hlen, cy - hh, x1, cy, sw, ink, 255);
        d_line(s, x1 - hlen, cy + hh, x1, cy, sw, ink, 255);
        break;
    case ARROW_HEAD_DOUBLE: {
        float dh = MINI(hlen * 0.90f, len * 0.30f), dhh = dh * 0.56f;
        d_line(s, x0 + dh - 0.5f, cy, x1 - dh + 0.5f, cy, sw, ink, 255);
        float t0[6] = {x0, cy, x0 + dh, cy - dhh, x0 + dh, cy + dhh};
        float t1[6] = {x1, cy, x1 - dh, cy - dhh, x1 - dh, cy + dhh};
        d_convex(s, t0, 3, ink, 255);
        d_convex(s, t1, 3, ink, 255);
        break;
    }
    case ARROW_HEAD_DOT: {
        float dr = CLAMPI(2.3f * sc, 2.0f, h * 0.22f);
        float cx = x0 + dr * 0.5f;
        d_disc(s, cx, cy, dr, ink, 255);
        d_line(s, cx, cy, x1 - hlen + 0.5f, cy, sw, ink, 255);
        float tri[6] = {x1, cy, x1 - hlen, cy - hh, x1 - hlen, cy + hh};
        d_convex(s, tri, 3, ink, 255);
        break;
    }
    default: {
        d_line(s, x0, cy, x1 - hlen + 0.5f, cy, sw, ink, 255);
        float tri[6] = {x1, cy, x1 - hlen, cy - hh, x1 - hlen, cy + hh};
        d_convex(s, tri, 3, ink, 255);
        break;
    }
    }
}
