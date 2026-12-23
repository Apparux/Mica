/* The rasterizer of draw.h in plain C, for every system but Windows.
 *
 * Windows has the same thing in assembly (src/render/draw.S, draw_aa.S), which is the reference:
 * check_shared draws with both and compares every pixel. Two rules keep them equal: floating point
 * is evaluated in the order written here (base.h keeps clang from fusing), and a change is made in both.
 * Drawing belongs to one thread, as the strokes share one mask. */
#include "draw.h"
#include <math.h>
HOT_FILE

#define OPAQUE 0xFF000000u

static uint8_t *mask_buf; /* coverage of the stroke being drawn, kept between calls */
static size_t mask_cap;

static float clamp01(float v)
{
    return v < 0.f ? 0.f : v > 1.f ? 1.f : v;
}

/* w: 0 keeps d, 256 gives c */
static inline uint32_t mix(uint32_t d, uint32_t c, uint32_t w)
{
    uint32_t rb = ((c & 0xFF00FFu) * w + (d & 0xFF00FFu) * (256 - w)) >> 8 & 0xFF00FFu;
    uint32_t g = ((c & 0xFF00u) * w + (d & 0xFF00u) * (256 - w)) >> 8 & 0xFF00u;
    return OPAQUE | rb | g;
}

static inline void plot(uint32_t *p, uint32_t c, float coverage, float alpha)
{
    int v = (int)(coverage * alpha + .5f);
    if (v >= 255)
        *p = OPAQUE | c;
    else if (v > 0)
        *p = mix(*p, c, (uint32_t)(v + (v >> 7)));
}

/* The pixels a shape with these bounds can touch: one more on every side, inside the clip. */
static RECT pixel_box(const Surf *s, float x0, float y0, float x1, float y1)
{
    return rect_isect((RECT){(int)floorf(x0), (int)floorf(y0), (int)ceilf(x1), (int)ceilf(y1)}, s->clip);
}

/* ---- plain rectangles ---- */

void d_dim_row(uint32_t *dst, const uint32_t *src, int n)
{
    for (int i = 0; i < n; i++)
        dst[i] = (src[i] >> 1 & 0x7F7F7Fu) + (src[i] >> 4 & 0x0F0F0Fu);
}

void d_fill(const Surf *s, RECT r, uint32_t c)
{
    r = rect_isect(r, s->clip);
    c |= OPAQUE;
    for (int y = r.top, w = r.right - r.left; y < r.bottom; y++) {
        uint32_t *p = surf_at(s, r.left, y);
        for (int x = 0; x < w; x++)
            p[x] = c;
    }
}

void d_fill_alpha(const Surf *s, RECT r, uint32_t c, int a)
{
    if (a <= 0)
        return;
    if (a >= 255) {
        d_fill(s, r, c);
        return;
    }
    r = rect_isect(r, s->clip);
    uint32_t weight = (uint32_t)(a + (a >> 7));
    for (int y = r.top, w = r.right - r.left; y < r.bottom; y++) {
        uint32_t *p = surf_at(s, r.left, y);
        for (int x = 0; x < w; x++)
            p[x] = mix(p[x], c, weight);
    }
}

void d_frame(const Surf *s, RECT r, int t, uint32_t c)
{
    if (rect_empty(&r) || t <= 0)
        return;
    if (2 * t >= r.right - r.left || 2 * t >= r.bottom - r.top) {
        d_fill(s, r, c);
        return;
    }
    d_fill(s, (RECT){r.left, r.top, r.right, r.top + t}, c);
    d_fill(s, (RECT){r.left, r.bottom - t, r.right, r.bottom}, c);
    d_fill(s, (RECT){r.left, r.top + t, r.left + t, r.bottom - t}, c);
    d_fill(s, (RECT){r.right - t, r.top + t, r.right, r.bottom - t}, c);
}

void d_dash_frame(const Surf *s, RECT r, uint32_t c1, uint32_t c2, int dash)
{
    dash = MAXI(dash, 1);
    for (int x = r.left, odd = 0; x < r.right; x += dash, odd ^= 1) {
        int end = MINI(x + dash, r.right);
        d_fill(s, (RECT){x, r.top, end, r.top + 1}, odd ? c2 : c1);
        d_fill(s, (RECT){x, r.bottom - 1, end, r.bottom}, odd ? c2 : c1);
    }
    for (int y = r.top, odd = 0; y < r.bottom; y += dash, odd ^= 1) {
        int end = MINI(y + dash, r.bottom);
        d_fill(s, (RECT){r.left, y, r.left + 1, end}, odd ? c2 : c1);
        d_fill(s, (RECT){r.right - 1, y, r.right, end}, odd ? c2 : c1);
    }
}

/* ---- strokes ---- */

static uint8_t *mask_get(size_t n)
{
    if (n > mask_cap) {
        mem_free(mask_buf);
        mask_buf = mem_alloc(n);
        mask_cap = mask_buf ? n : 0;
    } else {
        memset(mask_buf, 0, n);
    }
    return mask_buf;
}

void draw_release(void)
{
    mem_free(mask_buf);
    mask_buf = NULL;
    mask_cap = 0;
}

/* Raises the mask of box to the coverage of one capsule: all points within r of the line a-b. */
static void mask_capsule(uint8_t *mask, RECT box, const float *a, const float *b, float r)
{
    float dx = b[0] - a[0], dy = b[1] - a[1], len2 = dx * dx + dy * dy;
    float inv = len2 > 1e-6f ? 1.f / len2 : 0.f;
    float lim = r + .5f, lim2 = lim * lim, in = r - .5f, in2 = in > 0.f ? in * in : 0.f;
    int width = box.right - box.left;
    int top = MAXI(box.top, (int)floorf(MINI(a[1], b[1]) - lim));
    int bottom = MINI(box.bottom, (int)ceilf(MAXI(a[1], b[1]) + lim));
    float left = MINI(a[0], b[0]) - lim, right = MAXI(a[0], b[0]) + lim;
    bool slanted = fabsf(dy) > 1e-3f;
    for (int y = top; y < bottom; y++) {
        float py = (float)y + .5f, x0 = left, x1 = right;
        if (slanted) { /* only the part of the line this row can reach */
            float t0 = clamp01((py - lim - a[1]) / dy), t1 = clamp01((py + lim - a[1]) / dy);
            float e0 = a[0] + t0 * dx, e1 = a[0] + t1 * dx;
            x0 = MINI(e0, e1) - lim - 1.f;
            x1 = MAXI(e0, e1) + lim + 1.f;
        }
        int from = MAXI(box.left, (int)floorf(x0)), to = MINI(box.right, (int)ceilf(x1));
        uint8_t *row = mask + (size_t)(y - box.top) * width - box.left;
        for (int x = from; x < to; x++) {
            float px = (float)x + .5f;
            float t = clamp01(((px - a[0]) * dx + (py - a[1]) * dy) * inv);
            float ex = px - (a[0] + t * dx), ey = py - (a[1] + t * dy), d2 = ex * ex + ey * ey;
            if (d2 >= lim2)
                continue;
            int v = d2 <= in2 ? 255 : (int)(clamp01(lim - sqrtf(d2)) * 255.f + .5f);
            if (v > row[x])
                row[x] = (uint8_t)v;
        }
    }
}

static inline uint32_t times(uint32_t a, uint32_t b)
{
    uint32_t v = a * b + 128;
    return (v + (v >> 8)) >> 8;
}

void d_polyline(const Surf *s, const float *xy, int n, float w, uint32_t c, int a, bool multiply)
{
    if (n <= 0 || a <= 0)
        return;
    float r = MAXI(w * .5f, .5f), lim = r + .5f;
    float x0 = xy[0], y0 = xy[1], x1 = x0, y1 = y0;
    for (int i = 1; i < n; i++) {
        x0 = MINI(x0, xy[2 * i]), x1 = MAXI(x1, xy[2 * i]);
        y0 = MINI(y0, xy[2 * i + 1]), y1 = MAXI(y1, xy[2 * i + 1]);
    }
    RECT box = pixel_box(s, x0 - lim, y0 - lim, x1 + lim, y1 + lim);
    if (rect_empty(&box))
        return;
    int width = box.right - box.left;
    uint8_t *mask = mask_get((size_t)width * (size_t)(box.bottom - box.top));
    if (!mask)
        return;
    if (n == 1)
        mask_capsule(mask, box, xy, xy, r);
    for (int i = 1; i < n; i++)
        mask_capsule(mask, box, xy + 2 * (i - 1), xy + 2 * i, r);

    for (int y = box.top; y < box.bottom; y++) {
        const uint8_t *m = mask + (size_t)(y - box.top) * width;
        uint32_t *p = surf_at(s, box.left, y);
        for (int x = 0; x < width; x++) {
            uint64_t eight;
            if (x + 8 <= width && (memcpy(&eight, m + x, 8), !eight)) {
                x += 7;
                continue;
            }
            int v = (m[x] * a + 127) / 255;
            if (v <= 0)
                continue;
            uint32_t ink = c, d = p[x];
            if (multiply)
                ink = times(d >> 16 & 255, c >> 16 & 255) << 16 | times(d >> 8 & 255, c >> 8 & 255) << 8 |
                      times(d & 255, c & 255);
            p[x] = v >= 255 ? OPAQUE | ink : mix(d, ink, (uint32_t)(v + (v >> 7)));
        }
    }
}

void d_line(const Surf *s, float x0, float y0, float x1, float y1, float w, uint32_t c, int a)
{
    d_polyline(s, (float[]){x0, y0, x1, y1}, 2, w, c, a, false);
}

/* ---- ellipses ---- */

/* Half the width of the row dy from the center of an ellipse; 0 when it does not reach it. */
static float ellipse_half(float dy, float rx, float ry)
{
    if (rx <= 0.f || ry <= 0.f)
        return 0.f;
    float v = 1.f - dy * dy / (ry * ry);
    return v > 0.f ? sqrtf(v) * rx : 0.f;
}

void d_ellipse(const Surf *s, float cx, float cy, float rx, float ry, float w, uint32_t c, int a)
{
    if (rx < .75f || ry < .75f) {
        d_line(s, cx - rx, cy - ry, cx + rx, cy + ry, w, c, a);
        return;
    }
    float hw = MAXI(w * .5f, .5f), ox = rx + hw + 1.f, oy = ry + hw + 1.f;
    float irx2 = 1.f / (rx * rx), iry2 = 1.f / (ry * ry);
    RECT box = pixel_box(s, cx - ox, cy - oy, cx + ox, cy + oy);
    for (int y = box.top; y < box.bottom; y++) {
        float dy = (float)y + .5f - cy, qy = dy * dy * iry2, gy = qy * iry2;
        float out = ellipse_half(dy, ox, oy), in = ellipse_half(dy, rx - hw - 1.f, ry - hw - 1.f);
        if (out <= 0.f)
            continue;
        /* a row crosses the ring twice, or once where it has no hole */
        float span[4] = {cx - out, cx - in, cx + in, cx + out};
        if (in <= 0.f)
            span[1] = span[3];
        uint32_t *row = surf_at(s, box.left, y) - box.left;
        for (int k = 0; k < (in > 0.f ? 4 : 2); k += 2) {
            int x = MAXI((int)floorf(span[k] - .5f), box.left), end = MINI((int)ceilf(span[k + 1] + .5f), box.right);
            for (; x < end; x++) {
                float dx = (float)x + .5f - cx, qx = dx * dx * irx2;
                float k0 = sqrtf(qx + qy), k1 = sqrtf(qx * irx2 + gy);
                if (k1 >= 1e-9f)
                    plot(row + x, c, clamp01(hw + .5f - fabsf((k0 - 1.f) * k0 / k1)), (float)a);
            }
        }
    }
}

void d_disc(const Surf *s, float cx, float cy, float r, uint32_t c, int a)
{
    float lim = r + .5f, lim2 = lim * lim, in = r - .5f, in2 = in > 0.f ? in * in : 0.f, alpha = (float)a;
    RECT box = pixel_box(s, cx - r - 1.f, cy - r - 1.f, cx + r + 1.f, cy + r + 1.f);
    for (int y = box.top; y < box.bottom; y++) {
        float dy = (float)y + .5f - cy;
        uint32_t *row = surf_at(s, box.left, y) - box.left;
        for (int x = box.left; x < box.right; x++) {
            float dx = (float)x + .5f - cx, d2 = dx * dx + dy * dy;
            if (d2 < lim2)
                plot(row + x, c, d2 <= in2 ? 1.f : clamp01(lim - sqrtf(d2)), alpha);
        }
    }
}

/* ---- polygons ---- */

typedef struct {
    float nx[8], ny[8], k[8]; /* outward normals; nx*x + ny*y - k is the distance from an edge */
    int n;
} Convex;

static bool convex_open(Convex *v, const float *xy, int n)
{
    float mx = 0.f, my = 0.f;
    for (int i = 0; i < n; i++)
        mx += xy[2 * i], my += xy[2 * i + 1];
    mx /= (float)n, my /= (float)n;
    v->n = 0;
    for (int i = 0; i < n; i++) {
        const float *a = xy + 2 * i, *b = xy + 2 * ((i + 1) % n);
        float ex = b[0] - a[0], ey = b[1] - a[1], len = sqrtf(ex * ex + ey * ey);
        if (len < 1e-4f)
            continue;
        float nx = ey / len, ny = -ex / len, k = nx * a[0] + ny * a[1];
        if (nx * mx + ny * my - k > 0.f)
            nx = -nx, ny = -ny, k = -k;
        v->nx[v->n] = nx, v->ny[v->n] = ny, v->k[v->n++] = k;
    }
    return v->n >= 3;
}

static inline float convex_distance(const Convex *v, float x, float y)
{
    float d = v->nx[0] * x + v->ny[0] * y - v->k[0];
    for (int i = 1; i < v->n; i++) {
        float e = v->nx[i] * x + v->ny[i] * y - v->k[i];
        d = MAXI(d, e);
    }
    return d;
}

/* The columns of row y within a pixel of the polygon; from >= to when there are none. */
static void convex_span(const Convex *v, float py, RECT box, int *from, int *to)
{
    float x0 = (float)box.left, x1 = (float)box.right;
    for (int i = 0; i < v->n; i++) {
        float rest = v->k[i] + 1.f - v->ny[i] * py;
        if (v->nx[i] > 1e-3f)
            x1 = MINI(x1, rest / v->nx[i] + 1.f);
        else if (v->nx[i] < -1e-3f)
            x0 = MAXI(x0, rest / v->nx[i] - 1.f);
    }
    *from = x0 < x1 ? MAXI(box.left, (int)floorf(x0)) : box.right;
    *to = x0 < x1 ? MINI(box.right, (int)ceilf(x1)) : box.right;
}

static RECT points_box(const Surf *s, const float *xy, int n)
{
    float x0 = xy[0], y0 = xy[1], x1 = x0, y1 = y0;
    for (int i = 1; i < n; i++) {
        x0 = MINI(x0, xy[2 * i]), x1 = MAXI(x1, xy[2 * i]);
        y0 = MINI(y0, xy[2 * i + 1]), y1 = MAXI(y1, xy[2 * i + 1]);
    }
    return pixel_box(s, x0 - 1.f, y0 - 1.f, x1 + 1.f, y1 + 1.f);
}

void d_convex(const Surf *s, const float *xy, int n, uint32_t c, int a)
{
    Convex v;
    if (n < 3 || n > 8 || !convex_open(&v, xy, n))
        return;
    RECT box = points_box(s, xy, n);
    for (int y = box.top; y < box.bottom; y++) {
        float py = (float)y + .5f;
        uint32_t *row = surf_at(s, box.left, y) - box.left;
        int from, to;
        convex_span(&v, py, box, &from, &to);
        for (int x = from; x < to; x++)
            plot(row + x, c, clamp01(.5f - convex_distance(&v, (float)x + .5f, py)), (float)a);
    }
}

void d_arrow(const Surf *s, float x0, float y0, float x1, float y1, float w, uint32_t c)
{
    float dx = x1 - x0, dy = y1 - y0, len = sqrtf(dx * dx + dy * dy);
    if (len < 1.f)
        return;
    float ux = dx / len, uy = dy / len;
    float head = MINI(w * 3.f + 8.f, len * .7f), half = head * .5f;
    float t0 = MAXI(.6f, w * .2f), t1 = MAXI(t0, w * .5f);
    float bx = x1 - ux * head, by = y1 - uy * head;                       /* the head's base */
    float sx = x1 - ux * head * .6f, sy = y1 - uy * head * .6f;           /* the shaft ends inside the head */
    float px = -uy, py = ux;
    float xy[14] = {x0 + px * t0, y0 + py * t0, sx + px * t1, sy + py * t1,
                    sx - px * t1, sy - py * t1, x0 - px * t0, y0 - py * t0,
                    x1, y1, bx + px * half, by + py * half, bx - px * half, by - py * half};
    Convex part[2];
    bool shaft = convex_open(&part[0], xy, 4), tip = convex_open(&part[1], xy + 8, 3);
    if (!shaft || !tip)
        return;
    RECT box = points_box(s, xy, 7);
    for (int y = box.top; y < box.bottom; y++) {
        float cy = (float)y + .5f;
        uint32_t *row = surf_at(s, box.left, y) - box.left;
        int from, to, from2, to2;
        convex_span(&part[0], cy, box, &from, &to);
        convex_span(&part[1], cy, box, &from2, &to2);
        if (from >= to)
            from = from2, to = to2;
        else if (from2 < to2)
            from = MINI(from, from2), to = MAXI(to, to2);
        for (int x = from; x < to; x++) {
            float cx = (float)x + .5f;
            float d0 = convex_distance(&part[0], cx, cy), d1 = convex_distance(&part[1], cx, cy);
            plot(row + x, c, clamp01(.5f - MINI(d0, d1)), 255.f);
        }
    }
}

/* ---- pictures of pictures ---- */

void d_mosaic(const Surf *dst, const Surf *src, RECT r, int block)
{
    RECT in = rect_isect(r, src->clip), out = rect_isect(in, dst->clip);
    block = MAXI(block, 2);
    if (rect_empty(&out))
        return;
    for (int by = out.top - (out.top - r.top) % block; by < out.bottom; by += block)
        for (int bx = out.left - (out.left - r.left) % block; bx < out.right; bx += block) {
            RECT cell = {bx, by, bx + block, by + block}, from = rect_isect(cell, in);
            uint64_t red = 0, green = 0, blue = 0;
            for (int y = from.top; y < from.bottom; y++) {
                const uint32_t *p = surf_at(src, from.left, y);
                for (int x = 0; x < from.right - from.left; x++)
                    red += p[x] >> 16 & 255, green += p[x] >> 8 & 255, blue += p[x] & 255;
            }
            uint64_t n = (uint64_t)(from.right - from.left) * (uint64_t)(from.bottom - from.top), half = n / 2;
            uint32_t c = (uint32_t)((red + half) / n << 16 | (green + half) / n << 8 | (blue + half) / n);
            d_fill(dst, rect_isect(cell, out), c);
        }
}

void d_lens(const Surf *dst, const Surf *src, RECT r, int z)
{
    RECT out = rect_isect(r, dst->clip);
    if (rect_empty(&out))
        return;
    z = MAXI(z, 2);
    int w = r.right - r.left, h = r.bottom - r.top, sw = (w + z - 1) / z, sh = (h + z - 1) / z;
    int sx = r.left + (w - sw) / 2, sy = r.top + (h - sh) / 2;
    /* src may be dst: rows and columns go towards the middle, where the picture is taken from, so
     * nothing is written that is still to be read */
    int first = out.top, last = out.bottom - 1;
    while (first <= last) {
        int y = sy + (first - r.top) / z > first ? first++ : last--;
        int from = sy + (y - r.top) / z;
        if (from < src->clip.top || from >= src->clip.bottom)
            continue;
        const uint32_t *in = surf_at(src, 0, from);
        uint32_t *to = surf_at(dst, 0, y);
        int left = out.left, right = out.right - 1;
        while (left <= right) {
            int x = sx + (left - r.left) / z > left ? left++ : right--;
            int col = sx + (x - r.left) / z;
            if (col >= src->clip.left && col < src->clip.right)
                to[x] = in[col];
        }
    }
}

void d_spot(const Surf *s, const RECT *holes, int n)
{
    for (int y = s->clip.top; y < s->clip.bottom; y++) {
        uint32_t *row = surf_at(s, 0, y);
        for (int x = s->clip.left; x < s->clip.right;) {
            int end = s->clip.right, inside = x;
            for (int i = 0; i < n; i++)
                if (rect_has(&holes[i], x, y))
                    inside = MAXI(inside, holes[i].right);
                else if (y >= holes[i].top && y < holes[i].bottom && holes[i].left > x && !rect_empty(&holes[i]))
                    end = MINI(end, holes[i].left);
            if (inside > x) {
                x = inside;
                continue;
            }
            d_dim_row(row + x, row + x, end - x);
            x = end;
        }
    }
}
