/* Pure-C geometry, smoothing, straightening, hit-testing, and multiply rasterizers for T_MARKER. */
#include "overlay/ov_style.h"
#include <math.h>

static int floor_int(float x)
{
    int n = (int)x;
    return n - (n > x);
}

static float round_extent(float half_w, float edge_y, float radius)
{
    if (edge_y < 0.f || half_w <= 0.f)
        return 0.f;
    if (edge_y >= radius)
        return half_w;
    float arc = edge_y * (2.f * radius - edge_y);
    return half_w - radius + __builtin_sqrtf(arc);
}

static float pixel_overlap(float y, float extent)
{
    return MAXI(0.f, MINI(y + 1.f, extent) - MAXI(y, -extent));
}

static inline uint32_t mul_rgb(uint32_t dst, uint32_t color)
{
    uint32_t r = (((dst >> 16) & 255u) * ((color >> 16) & 255u) + 127u) / 255u;
    uint32_t g = (((dst >> 8) & 255u) * ((color >> 8) & 255u) + 127u) / 255u;
    uint32_t b = ((dst & 255u) * (color & 255u) + 127u) / 255u;
    return (r << 16) | (g << 8) | b;
}

static inline void blend_mul_pixel(uint32_t *dst, uint32_t color, int eff_alpha)
{
    if (eff_alpha <= 0)
        return;
    uint32_t d = *dst;
    uint32_t mul = mul_rgb(d, color);
    if (eff_alpha >= 255) {
        *dst = 0xFF000000u | mul;
        return;
    }
    uint32_t ia = (uint32_t)(255 - eff_alpha);
    uint32_t a = (uint32_t)eff_alpha;
    uint32_t r = ((((d >> 16) & 255u) * ia) + (((mul >> 16) & 255u) * a) + 127u) / 255u;
    uint32_t g = ((((d >> 8) & 255u) * ia) + (((mul >> 8) & 255u) * a) + 127u) / 255u;
    uint32_t b = (((d & 255u) * ia) + ((mul & 255u) * a) + 127u) / 255u;
    *dst = 0xFF000000u | (r << 16) | (g << 8) | b;
}

static bool quad_axis_aligned(const POINT *q)
{
    return q[0].y == q[1].y && q[2].y == q[3].y && q[0].x == q[3].x && q[1].x == q[2].x;
}

static RECT quad_norm_rect(const POINT *q)
{
    return (RECT){MINI(q[0].x, q[1].x), MINI(q[0].y, q[2].y), MAXI(q[0].x, q[1].x), MAXI(q[0].y, q[2].y)};
}

static bool point_in_quad_f(const POINT *q, float px, float py)
{
    int pos = 0, neg = 0;
    for (int i = 0; i < 4; ++i) {
        int j = (i + 1) & 3;
        float cross = (float)(q[j].x - q[i].x) * (py - (float)q[i].y) -
                      (float)(q[j].y - q[i].y) * (px - (float)q[i].x);
        if (cross >= 0.f)
            pos++;
        if (cross <= 0.f)
            neg++;
    }
    return pos == 4 || neg == 4;
}

static float seg_dist_sq(float px, float py, POINT a, POINT b)
{
    float ax = (float)a.x, ay = (float)a.y;
    float vx = (float)(b.x - a.x), vy = (float)(b.y - a.y);
    float l2 = vx * vx + vy * vy;
    float t = l2 > 0.f ? CLAMPI(((px - ax) * vx + (py - ay) * vy) / l2, 0.f, 1.f) : 0.f;
    float dx = ax + t * vx - px, dy = ay + t * vy - py;
    return dx * dx + dy * dy;
}

void ov_marker_bounds(RECT *out, const OvAnno *a)
{
    if (!out)
        return;
    if (!a || a->npt <= 0 || !a->pt) {
        *out = (RECT){0, 0, 0, 0};
        return;
    }
    if (a->fill == MARKER_AREA) {
        *out = rect_inflate(rect_corners(a->pt[0], a->pt[a->npt - 1]), 2);
        return;
    }
    int minx = a->pt[0].x, maxx = minx;
    int miny = a->pt[0].y, maxy = miny;
    for (int i = 1; i < a->npt; ++i) {
        if (a->pt[i].x < minx) minx = a->pt[i].x;
        if (a->pt[i].x > maxx) maxx = a->pt[i].x;
        if (a->pt[i].y < miny) miny = a->pt[i].y;
        if (a->pt[i].y > maxy) maxy = a->pt[i].y;
    }
    int pad = a->fill == MARKER_TEXT ? 2 : (a->size / 2 + 3);
    *out = rect_inflate((RECT){minx, miny, maxx + 1, maxy + 1}, pad);
}

static void render_quad_aa(const Surf *s, const POINT *q, int radius_px, uint32_t color)
{
    if (quad_axis_aligned(q)) {
        RECT r = quad_norm_rect(q);
        int w = r.right - r.left, h = r.bottom - r.top;
        if (w <= 0 || h <= 0)
            return;
        RECT clip = rect_isect(r, s->clip);
        if (rect_empty(&clip))
            return;
        float half_w = (float)w * 0.5f, cx = (float)r.left + half_w;
        int radius = CLAMPI(radius_px, 0, MINI(w, h) / 3);
        for (int y = clip.top; y < clip.bottom; ++y) {
            float outer[4], wide = 0.f, solid = half_w;
            for (int i = 0; i < 4; ++i) {
                float sy = (float)y + (i + 0.5f) * 0.25f;
                float edge = MINI(sy - (float)r.top, (float)r.bottom - sy);
                outer[i] = round_extent(half_w, edge, (float)radius);
                wide = MAXI(wide, outer[i]);
                solid = MINI(solid, outer[i]);
            }
            int end = MINI(clip.right, floor_int(cx + wide) + 1);
            int ink_end = MINI(end, floor_int(cx + solid));
            for (int x = MAXI(clip.left, floor_int(cx - wide)); x < end; ++x) {
                uint32_t *dst = surf_at(s, x, y);
                if ((float)x >= cx - solid && x < ink_end) {
                    for (; x < ink_end; ++x, ++dst)
                        blend_mul_pixel(dst, color, 230);
                    --x;
                    continue;
                }
                float left = (float)x - cx;
                float coverage = 0.f;
                for (int i = 0; i < 4; ++i)
                    coverage += pixel_overlap(left, outer[i]);
                int eff = (int)(coverage * 0.25f * 230.f + 0.5f);
                if (eff > 0)
                    blend_mul_pixel(dst, color, eff);
            }
        }
        return;
    }

    int minx = q[0].x, maxx = minx, miny = q[0].y, maxy = miny;
    for (int i = 1; i < 4; ++i) {
        if (q[i].x < minx) minx = q[i].x;
        if (q[i].x > maxx) maxx = q[i].x;
        if (q[i].y < miny) miny = q[i].y;
        if (q[i].y > maxy) maxy = q[i].y;
    }
    RECT box = rect_isect((RECT){minx, miny, maxx + 1, maxy + 1}, s->clip);
    for (int y = box.top; y < box.bottom; ++y) {
        uint32_t *dst = surf_at(s, box.left, y);
        for (int x = box.left; x < box.right; ++x, ++dst) {
            int hits = 0;
            for (int sy = 0; sy < 4; ++sy) {
                float py = (float)y + (sy + 0.5f) * 0.25f;
                for (int sx = 0; sx < 4; ++sx) {
                    float px = (float)x + (sx + 0.5f) * 0.25f;
                    if (point_in_quad_f(q, px, py))
                        hits++;
                }
            }
            if (hits) {
                int eff = (hits * 230 + 8) / 16;
                blend_mul_pixel(dst, color, eff);
            }
        }
    }
}

void ov_marker_render(const OvAnno *a, const Surf *s)
{
    if (!a || !s || a->npt <= 0 || !a->pt)
        return;
    if (a->fill == MARKER_AREA) {
        ov_style_region(a, s);
        return;
    }
    if (a->fill == MARKER_TEXT) {
        uint32_t color = a->color & 0xFFFFFFu;
        int nq = a->npt / 4;
        for (int k = 0; k < nq; ++k)
            render_quad_aa(s, a->pt + k * 4, a->radius, color);
    }
}

bool ov_marker_hit(const OvAnno *a, POINT p, int margin)
{
    if (!a || a->npt <= 0 || !a->pt)
        return false;
    if (a->fill == MARKER_AREA)
        return ov_style_hit(a, p, margin);
    if (a->fill == MARKER_TEXT) {
        int nq = a->npt / 4;
        float px = (float)p.x + 0.5f, py = (float)p.y + 0.5f;
        float m2 = (float)margin * (float)margin;
        for (int k = 0; k < nq; ++k) {
            const POINT *q = a->pt + k * 4;
            if (quad_axis_aligned(q)) {
                RECT r = rect_inflate(quad_norm_rect(q), margin);
                if (rect_has(&r, p.x, p.y))
                    return true;
                continue;
            }
            int minx = q[0].x, maxx = minx, miny = q[0].y, maxy = miny;
            for (int i = 1; i < 4; ++i) {
                if (q[i].x < minx) minx = q[i].x;
                if (q[i].x > maxx) maxx = q[i].x;
                if (q[i].y < miny) miny = q[i].y;
                if (q[i].y > maxy) maxy = q[i].y;
            }
            RECT bb = rect_inflate((RECT){minx, miny, maxx + 1, maxy + 1}, margin);
            if (!rect_has(&bb, p.x, p.y))
                continue;
            if (point_in_quad_f(q, px, py))
                return true;
            for (int i = 0; i < 4; ++i) {
                if (seg_dist_sq(px, py, q[i], q[(i + 1) & 3]) <= m2)
                    return true;
            }
        }
        return false;
    }
    return false;
}

int ov_marker_smooth_points(const POINT *raw, int n, float scale, POINT *out)
{
    (void)scale;
    if (!raw || !out || n <= 0)
        return 0;
    if (n <= 2) {
        for (int i = 0; i < n; ++i)
            out[i] = raw[i];
        return n;
    }
    out[0] = raw[0];
    int k = 1;
    for (int i = 1; i < n - 1; ++i) {
        int sx, sy;
        if (i >= 2 && i <= n - 3) {
            sx = (int)lroundf(0.0625f * (float)raw[i - 2].x + 0.25f * (float)raw[i - 1].x +
                              0.375f * (float)raw[i].x + 0.25f * (float)raw[i + 1].x +
                              0.0625f * (float)raw[i + 2].x);
            sy = (int)lroundf(0.0625f * (float)raw[i - 2].y + 0.25f * (float)raw[i - 1].y +
                              0.375f * (float)raw[i].y + 0.25f * (float)raw[i + 1].y +
                              0.0625f * (float)raw[i + 2].y);
        } else {
            sx = (int)lroundf(0.25f * (float)raw[i - 1].x + 0.5f * (float)raw[i].x + 0.25f * (float)raw[i + 1].x);
            sy = (int)lroundf(0.25f * (float)raw[i - 1].y + 0.5f * (float)raw[i].y + 0.25f * (float)raw[i + 1].y);
        }
        if (sx != out[k - 1].x || sy != out[k - 1].y)
            out[k++] = (POINT){sx, sy};
    }
    if (raw[n - 1].x != out[k - 1].x || raw[n - 1].y != out[k - 1].y)
        out[k++] = raw[n - 1];
    return k;
}

bool ov_marker_try_straighten(const POINT *pts, int n, int stroke_px, float scale, POINT *out_a, POINT *out_b)
{
    if (!pts || n < 2 || !out_a || !out_b)
        return false;
    if (scale <= 0.f)
        scale = 1.f;
    int min_len = MAXI(24, (int)lroundf(32.f * scale));
    int tol = MINI((int)lroundf(14.f * scale), MAXI((int)lroundf(7.f * scale), (int)lroundf((float)stroke_px * 0.7f)));

    int xmin = pts[0].x, xmax = xmin, ymin = pts[0].y, ymax = ymin;
    double sum_w = 0.0, sum_wx = 0.0, sum_wy = 0.0;
    for (int i = 0; i < n; ++i) {
        if (pts[i].x < xmin) xmin = pts[i].x;
        if (pts[i].x > xmax) xmax = pts[i].x;
        if (pts[i].y < ymin) ymin = pts[i].y;
        if (pts[i].y > ymax) ymax = pts[i].y;
        if (i > 0) {
            double dx = (double)(pts[i].x - pts[i - 1].x);
            double dy = (double)(pts[i].y - pts[i - 1].y);
            double w = __builtin_sqrt(dx * dx + dy * dy);
            if (w > 0.0) {
                sum_w += w;
                sum_wx += w * 0.5 * (double)(pts[i - 1].x + pts[i].x);
                sum_wy += w * 0.5 * (double)(pts[i - 1].y + pts[i].y);
            }
        }
    }

    int dx_end = pts[n - 1].x - pts[0].x;
    int ax = dx_end < 0 ? -dx_end : dx_end;
    if (ax >= min_len && ax >= 4 * (ymax - ymin)) {
        int dir = dx_end > 0 ? 1 : -1;
        int rev_x = 0;
        for (int i = 1; i < n; ++i) {
            int step = (pts[i].x - pts[i - 1].x) * dir;
            if (step < 0)
                rev_x += -step;
        }
        int max_rev = MAXI((int)lroundf(8.f * scale), ax / 10);
        if (rev_x <= max_rev) {
            int y_mean = sum_w > 0.0 ? (int)lroundf((float)(sum_wy / sum_w)) : (pts[0].y + pts[n - 1].y) / 2;
            bool within = true;
            for (int i = 0; i < n; ++i) {
                int dev = pts[i].y - y_mean;
                if (dev < 0) dev = -dev;
                if (dev > tol) {
                    within = false;
                    break;
                }
            }
            if (within) {
                *out_a = (POINT){pts[0].x, y_mean};
                *out_b = (POINT){pts[n - 1].x, y_mean};
                return true;
            }
        }
    }

    int dy_end = pts[n - 1].y - pts[0].y;
    int ay = dy_end < 0 ? -dy_end : dy_end;
    if (ay >= min_len && ay >= 4 * (xmax - xmin)) {
        int dir = dy_end > 0 ? 1 : -1;
        int rev_y = 0;
        for (int i = 1; i < n; ++i) {
            int step = (pts[i].y - pts[i - 1].y) * dir;
            if (step < 0)
                rev_y += -step;
        }
        int max_rev = MAXI((int)lroundf(8.f * scale), ay / 10);
        if (rev_y <= max_rev) {
            int x_mean = sum_w > 0.0 ? (int)lroundf((float)(sum_wx / sum_w)) : (pts[0].x + pts[n - 1].x) / 2;
            bool within = true;
            for (int i = 0; i < n; ++i) {
                int dev = pts[i].x - x_mean;
                if (dev < 0) dev = -dev;
                if (dev > tol) {
                    within = false;
                    break;
                }
            }
            if (within) {
                *out_a = (POINT){x_mean, pts[0].y};
                *out_b = (POINT){x_mean, pts[n - 1].y};
                return true;
            }
        }
    }

    return false;
}
