/* Rasterizers and hit-testing of rectangles, ellipses and highlights. See anno.h. */
#include "anno.h"

static int floor_int(float x) { int n = (int)x; return n - (n > x); }

/* Reference swatches run left to right in the shape's own coordinate space. */
uint32_t ov_gradient_color(int offset, int width)
{
    static const struct { int pos, r, g, b; } stops[] = {
        {0, 0, 198, 255}, {20, 69, 160, 255}, {42, 234, 87, 233},
        {66, 255, 88, 95}, {100, 255, 164, 0}
    };
    int pos = offset * 100, span = MAXI(1, width - 1);
    int i = 1;
    while (pos > stops[i].pos * span) ++i;
    int den = (stops[i].pos - stops[i-1].pos) * span;
    int t = pos - stops[i-1].pos * span;
    int u = den - t;
    int r = (stops[i-1].r * u + stops[i].r * t + den / 2) / den;
    int g = (stops[i-1].g * u + stops[i].g * t + den / 2) / den;
    int b = (stops[i-1].b * u + stops[i].b * t + den / 2) / den;
    return (r << 16) | (g << 8) | b;
}

static float ellipse_height(float dx, float rx, float ry)
{
    if (dx <= -rx || dx >= rx || ry <= 0.f) return 0.f;
    float v = dx / rx;
    return ry * __builtin_sqrtf(1.f - v*v);
}

static float pixel_overlap(float y, float extent)
{
    return MAXI(0.f, MINI(y + 1.f, extent) - MAXI(y, -extent));
}

void ov_style_gradient(const OvAnno *a, const Surf *s)
{
    RECT r = rect_corners(a->pt[0], a->pt[a->npt - 1]);
    RECT clip = rect_isect(r, s->clip);
    if (rect_empty(&clip)) return;
    int width = r.right - r.left;
    float rx = width * .5f, ry = (r.bottom - r.top) * .5f;
    float cx = r.left + rx, cy = r.top + ry;
    for (int x = clip.left; x < clip.right; ++x) {
        uint32_t color = ov_gradient_color(x - r.left, width);
        if (a->tool == T_RECT) {
            RECT col = {x, clip.top, x + 1, clip.bottom};
            if (x < r.left + a->size || x >= r.right - a->size ||
                2 * a->size >= r.bottom - r.top) {
                d_fill(s, col, color);
            } else {
                col.bottom = MINI(clip.bottom, r.top + a->size);
                d_fill(s, col, color);
                col.top = MAXI(clip.top, r.bottom - a->size);
                col.bottom = clip.bottom;
                d_fill(s, col, color);
            }
            continue;
        }

        /* Four subpixel columns, each with an outer and inner ellipse.
         * Skip the entire hole and blend only the two visible arcs. */
        float outer[4], inner[4], extent = 0.f, hole = ry;
        for (int i = 0; i < 4; ++i) {
            float dx = x - cx + (i + .5f) * .25f;
            outer[i] = ellipse_height(dx, rx, ry);
            inner[i] = ellipse_height(dx, rx - a->size, ry - a->size);
            extent = MAXI(extent, outer[i]);
            hole = MINI(hole, inner[i]);
        }
        int end = MINI(clip.bottom, floor_int(cy + extent) + 1);
        int hole_start = floor_int(cy - hole) + 1, hole_end = floor_int(cy + hole);
        for (int y = MAXI(clip.top, floor_int(cy - extent)); y < end; ++y) {
            if (y >= hole_start && y < hole_end) { y = hole_end - 1; continue; }
            float coverage = 0.f;
            for (int i = 0; i < 4; ++i)
                coverage += pixel_overlap(y - cy, outer[i]) - pixel_overlap(y - cy, inner[i]);
            int alpha = (int)(coverage * 63.75f + .5f);
            if (alpha == 255) *surf_at(s, x, y) = 0xFF000000u | color;
            else if (alpha > 0) d_fill_alpha(s, (RECT){x, y, x + 1, y + 1}, color, alpha);
        }
    }
}

/* Four vertical samples give a smooth boundary, with solid spans in between. */
void ov_style_ellipse(const OvAnno *a, const Surf *s)
{
    if (a->npt < 2) return;
    RECT r = rect_corners(a->pt[0], a->pt[a->npt - 1]);
    RECT clip = rect_isect(r, s->clip);
    if (rect_empty(&clip)) return;
    float rx = (r.right - r.left)*.5f, ry = (r.bottom - r.top)*.5f;
    float cx = (r.left + r.right)*.5f, cy = (r.top + r.bottom)*.5f;
    for (int y = clip.top; y < clip.bottom; ++y) {
        float spans[4], narrow = rx, wide = 0;
        for (int i = 0; i < 4; ++i) {
            float v = (y + (i + .5f)*.25f - cy) / ry;
            float w = MAXI(0.f, 1.f - v*v);
            spans[i] = rx * __builtin_sqrtf(w);
            narrow = MINI(narrow, spans[i]);
            wide = MAXI(wide, spans[i]);
        }
        int left = MAXI(clip.left, floor_int(cx - wide));
        int right = MINI(clip.right, (int)(cx + wide) + 1);
        int inner_l = CLAMPI((int)(cx - narrow) + 1, left, right);
        int inner_r = CLAMPI((int)(cx + narrow), inner_l, right);
        RECT span = {inner_l, y, inner_r, y + 1};
        d_fill(s, span, a->color);
        for (int x = left; x < right; ++x) {
            if (x == inner_l && inner_r > inner_l) { x = inner_r - 1; continue; }
            float coverage = 0;
            for (int i = 0; i < 4; ++i)
                coverage += MAXI(0.f, MINI((float)x + 1, cx + spans[i]) - MAXI((float)x, cx - spans[i]));
            int alpha = CLAMPI((int)(coverage * 63.75f + .5f), 0, 255);
            if (alpha) {
                RECT pixel = {x, y, x + 1, y + 1};
                d_fill_alpha(s, pixel, a->color, alpha);
            }
        }
    }
}

int ov_max_radius(RECT r)
{
    return MINI(r.right - r.left, r.bottom - r.top) / 2;
}

/* Half-width of one horizontal slice through the rounded box. */
static float round_extent(float half_w, float edge_y, float radius)
{
    if (edge_y < 0.f || half_w <= 0.f) return 0.f;
    if (edge_y >= radius) return half_w;
    float arc = edge_y * (2.f * radius - edge_y);
    return half_w - radius + __builtin_sqrtf(arc);
}

static uint32_t multiply_pixel(uint32_t pixel, uint32_t color)
{
    uint32_t r = ((pixel >> 16 & 255) * (color >> 16 & 255) + 127) / 255;
    uint32_t g = ((pixel >> 8 & 255) * (color >> 8 & 255) + 127) / 255;
    uint32_t b = ((pixel & 255) * (color & 255) + 127) / 255;
    return (r << 16) | (g << 8) | b;
}

void ov_style_region(const OvAnno *a, const Surf *s)
{
    RECT r = rect_corners(a->pt[0], a->pt[a->npt - 1]);
    RECT clip = rect_isect(r, s->clip);
    if (rect_empty(&clip)) return;
    int width = r.right - r.left;
    float half_w = width * .5f, cx = r.left + half_w;
    int radius = MINI(a->radius, ov_max_radius(r));
    bool highlight = a->tool == T_HIGHLIGHT || (a->tool == T_MARKER && a->fill == MARKER_AREA);
    bool outline = !highlight && a->fill != SHAPE_SOLID;
    /* Mix the ink with white before multiplying, preserving dark lettering. */
    uint32_t ink = ((a->color & 0xFEFEFEu) >> 1) + 0x808080u;
    for (int y = clip.top; y < clip.bottom; ++y) {
        float outer[4], inner[4], wide = 0, solid = half_w, hole = half_w, hole_edge = 0;
        for (int i = 0; i < 4; ++i) {
            float sy = y + (i + .5f) * .25f;
            float edge = MINI(sy - r.top, r.bottom - sy);
            outer[i] = round_extent(half_w, edge, radius);
            inner[i] = outline ? round_extent(half_w - a->size, edge - a->size,
                                               MAXI(0, radius - a->size)) : 0.f;
            wide = MAXI(wide, outer[i]);
            solid = MINI(solid, outer[i]);
            hole = MINI(hole, inner[i]);
            hole_edge = MAXI(hole_edge, inner[i]);
        }
        int end = MINI(clip.right, floor_int(cx + wide) + 1);
        int skip = floor_int(cx + hole);
        int ink_end = MINI(end, floor_int(cx + solid));
        for (int x = MAXI(clip.left, floor_int(cx - wide)); x < end; ++x) {
            if (x >= cx - hole && x < skip) { x = skip - 1; continue; }
            uint32_t *dst = surf_at(s, x, y);
            if (highlight && x >= cx - solid && x < ink_end) {
                /* The fully covered span only needs the channel multiply. */
                for (; x < ink_end; ++x, ++dst)
                    *dst = 0xFF000000u | multiply_pixel(*dst, ink);
                --x;
                continue;
            }
            uint32_t c = highlight ? multiply_pixel(*dst, ink) :
                         a->fill == SHAPE_GRADIENT ? ov_gradient_color(x - r.left, width) : a->color;
            float left = x - cx;
            if (left >= -solid && left + 1.f <= solid &&
                (!outline || hole_edge == 0.f || left >= hole_edge || left + 1.f <= -hole_edge)) {
                *dst = 0xFF000000u | c;
            } else {
                float coverage = 0.f;
                for (int i = 0; i < 4; ++i)
                    coverage += pixel_overlap(left, outer[i]) - pixel_overlap(left, inner[i]);
                int alpha = (int)(coverage * 63.75f + .5f);
                if (alpha) d_fill_alpha(s, (RECT){x, y, x+1, y+1}, c, alpha);
            }
        }
    }
}

static bool in_round_box(RECT r, int radius, POINT p, int expand)
{
    r = rect_inflate(r, expand);
    if (!rect_has(&r, p.x, p.y)) return false;
    if (!radius) return true;
    float rad = CLAMPI(radius + expand, 0, ov_max_radius(r));
    float x = p.x + .5f, y = p.y + .5f;
    float dx = MAXI(0.f, MAXI(r.left + rad - x, x - (r.right - rad)));
    float dy = MAXI(0.f, MAXI(r.top + rad - y, y - (r.bottom - rad)));
    return dx*dx + dy*dy <= rad*rad;
}

bool ov_style_hit(const OvAnno *a, POINT p, int margin)
{
    if (a->npt < 2) return false;
    RECT r = rect_corners(a->pt[0], a->pt[a->npt - 1]);
    bool is_hl = a->tool == T_HIGHLIGHT || (a->tool == T_MARKER && a->fill == MARKER_AREA);
    if (a->tool == T_RECT || is_hl) {
        int rad = MINI(a->radius, ov_max_radius(r));
        if (!in_round_box(r, rad, p, margin)) return false;
        return is_hl || a->fill == SHAPE_SOLID ||
               !in_round_box(r, rad, p, -a->size - margin);
    }
    RECT outer = rect_inflate(r, margin);
    if (!rect_has(&outer, p.x, p.y)) return false;
    float rx = (r.right - r.left)*.5f + margin, ry = (r.bottom - r.top)*.5f + margin;
    float dx = (p.x + .5f - (r.left + r.right)*.5f) / rx;
    float dy = (p.y + .5f - (r.top + r.bottom)*.5f) / ry;
    return dx*dx + dy*dy <= 1.f;
}
