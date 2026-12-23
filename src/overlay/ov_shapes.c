/* Shape/region rasterizers, corner-radius handle, hit-testing, and property-bar buttons. */
#include "overlay/ov_internal.h"
#include <math.h>
#include <xmmintrin.h>

static int floor_int(float x) { int n = (int)x; return n - (n > x); }

/* Upper sampling tools need a fully composited source when editing a lower
 * blur, or when the upper blur itself samples the live selection. */
bool ov_blur_stack_needed(void)
{
    const OvAnno *a = ov_picked();
    if (!a) return false;
    bool blur = a->tool == T_MOSAIC && a->fill == MOSAIC_BLUR;
    int remaining = ov_get_int(OV_NANN) - ov_get_int(OV_PICK) - 1;
    while (remaining-- > 0) {
        ++a;
        if (a->tool == T_MOSAIC && a->fill == MOSAIC_BLUR) return true;
        if (blur && (a->tool == T_MOSAIC || a->tool == T_LENS)) return true;
    }
    return false;
}

/* on_dblclick has selected the four-point arrow under the mouse. */
void ov_arrow_straighten(void)
{
    OvAnno *a = ov_picked();
    OvAnno old = {0};
    if (!anno_copy(&old, a) || !op_push(OP_EDIT, ov_get_int(OV_PICK), &old)) return;
    a->pt[1] = a->pt[3];
    a->npt = 2;
    ov_put_int(OV_ACT_VER, ov_get_int(OV_ACT_VER) + 1);
}

static void draw_chevron(const Surf *s, float cx, float cy, float sc, uint32_t col)
{
    float cw = 2.4f * sc, ch = 1.6f * sc, w = MAXI(1.2f, 1.3f * sc);
    d_line(s, cx - cw, cy - ch * 0.5f, cx, cy + ch * 0.6f, w, col, 255);
    d_line(s, cx, cy + ch * 0.6f, cx + cw, cy - ch * 0.5f, w, col, 255);
}

bool ov_style_button(const Surf *s, int id, const RECT *button, const RECT *band)
{
    if (id == B_MORE) {
        float sc = ov_scale();
        float cx = (button->left + button->right) * 0.5f;
        float cy = (button->top + button->bottom) * 0.5f;
        float step = 4.6f * sc;
        float r = MAXI(1.3f, 1.5f * sc);
        uint32_t fg = ui_pal[ov_style_active(id) ? P_ICON_ON : P_ICON];
        d_disc(s, cx - step, cy, r, fg, 255);
        d_disc(s, cx, cy, r, fg, 255);
        d_disc(s, cx + step, cy, r, fg, 255);
        return true;
    }
    if (id == B_SIZE) {
        float sc = ov_scale();
        int min_v = 1, max_v = 30;
        bool is_lens = false;
        int sz = ov_style_size_info(&min_v, &max_v, NULL, NULL, &is_lens);
        if (sz <= 0)
            return true;
        bool active = ov_style_active(id);
        float t = max_v > min_v ? (float)(sz - min_v) / (float)(max_v - min_v) : 0.5f;
        t = t < 0.f ? 0.f : t > 1.f ? 1.f : t;
        float cy = (button->top + button->bottom) * 0.5f;
        float r = (1.6f + t * 3.0f) * sc;
        ui_size_dot_draw(s, (float)button->left + 9.5f * sc, cy, r,
                         ui_pal[P_ICON_ON], ui_pal[P_ON], 2.2f * sc, !active);
        RECT tr = {button->left + (int)lroundf(15.f * sc), button->top,
                   button->right - (int)lroundf(11.f * sc), button->bottom};
        WCHAR txt[16];
        wsprintfW(txt, is_lens ? L"\x00D7%d" : L"%d", sz);
        draw_text_in(band, &tr, txt, ui_pal[active ? P_ICON_ON : P_NOTE]);
        GdiFlush();
        draw_chevron(s, (float)button->right - 7.f * sc, cy, sc, ui_pal[active ? P_ICON_ON : P_ICON]);
        return true;
    }
    if (id == B_ARROW_HEAD) {
        float sc = ov_scale();
        bool active = ov_style_active(id);
        uint32_t ink = ui_pal[active ? P_ICON_ON : P_ICON];
        RECT pr = {button->left + (int)lroundf(3.f * sc), button->top + (int)lroundf(4.f * sc),
                   button->right - (int)lroundf(11.f * sc), button->bottom - (int)lroundf(4.f * sc)};
        ov_arrow_icon_draw(s, pr, ov_style_arrow_head(), ink, sc);
        draw_chevron(s, (float)button->right - 6.5f * sc, (button->top + button->bottom) * 0.5f, sc, ink);
        return true;
    }
    if (id == B_STROKE_GRADIENT) {
        int pad = (button->right - button->left) / 4;
        int left = button->left + pad, right = button->right - pad;
        int cy = (button->top + button->bottom) / 2, h = MAXI(1, pad / 3);
        for (int x = left; x < right; ++x)
            d_fill(s, (RECT){x, cy - h, x + 1, cy + h}, ov_gradient_color(x - left, right - left));
        return true;
    }
    if (id == B_ARROW_SOLID || id == B_ARROW_DASHED) {
        uint32_t ink = ui_pal[ov_style_active(id) ? P_ICON_ON : P_ICON];
        float pad = (button->right - button->left) * .25f;
        float left = button->left + pad, right = button->right - pad;
        float y = (button->top + button->bottom) * .5f, w = 2.f * ov_scale();
        if (id == B_ARROW_SOLID) d_line(s, left, y, right, y, w, ink, 255);
        else {
            float dash = (right - left) * .32f;
            d_line(s, left, y, left + dash, y, w, ink, 255);
            d_line(s, right - dash, y, right, y, w, ink, 255);
        }
        return true;
    }
    if (id >= B_PIXELATE && id <= B_MOSAIC_BRUSH) {
        uint32_t ink = ui_pal[ov_style_active(id) ? P_ICON_ON : P_ICON];
        float width = (float)(button->right - button->left);
        float cx = button->left + width * .5f, cy = (button->top + button->bottom) * .5f;
        if (id != B_BLUR) {
            d_icon(s, id == B_PIXELATE ? IC_MOSAIC : IC_PEN, cx - width * .3f, cy - width * .3f, width * .6f, ink);
        } else {
            for (int i = 5; i > 0; --i)
                d_disc(s, cx, cy, width * .065f * i, ink, (6 - i) * 25);
        }
        return true;
    }
    if (id == B_SPOT_MODE || id == B_HIGHLIGHT_MODE) {
        float cell = (float)(button->right - button->left), side = cell * .6f;
        float pad = (cell - side) * .5f;
        d_icon(s, id == B_SPOT_MODE ? IC_SPOT : IC_MARKER, button->left + pad,
               button->top + pad, side, ui_pal[ov_style_active(id) ? P_ICON_ON : P_ICON]);
        return true;
    }
    if (id != B_SAMPLE && id != B_CUSTOM && (id < B_FILL || id > B_FILL + SHAPE_GRADIENT)) return false;
    RECT r = *button;
    int pad = id == B_CUSTOM ? MAXI(3, (r.right - r.left) / 5) : MAXI(3, (r.right - r.left) / 4);
    r = rect_inflate(r, -pad);
    float sc = ov_scale();
    uint32_t color = ui_pal[ov_style_active(id) ? P_ICON_ON : P_ICON];
    if (id == B_CUSTOM) {
        int bw = button->right - button->left, bh = button->bottom - button->top;
        int want = (int)lroundf(15.f * sc);
        int lim = MINI(bw, bh) - 2;
        int side = MINI(lim, MAXI(5, want));
        int sx = button->left + (bw - side) / 2, sy = button->top + (bh - side) / 2;
        RECT sr = {sx, sy, sx + side, sy + side};
        bool active = ov_style_active(B_CUSTOM);
        uint32_t face = active ? ov_style_current_color() : ov_style_custom_color();
        ui_swatch_draw(s, sr, 4.f * sc, face, ui_pal[P_SWATCH],
                       ui_pal[P_BG], ui_pal[P_RING], active, sc);
        float x = (sr.left + sr.right) * .5f, y = (sr.top + sr.bottom) * .5f;
        uint32_t ink = ((face >> 16 & 255) * 3 + (face >> 8 & 255) * 6 + (face & 255)) > 1275 ? 0 : 0xFFFFFF;
        float arm = (sr.right - sr.left) * .25f;
        d_line(s, x - arm, y, x + arm, y, 1.5f * sc, ink, 255);
        d_line(s, x, y - arm, x, y + arm, 1.5f * sc, ink, 255);
        return true;
    }
    if (id == B_SAMPLE) {
        float bs = (float)(button->right - button->left), isz = bs * 0.6f, off = (bs - isz) * 0.5f;
        d_icon(s, IC_EYEDROPPER, (float)button->left + off, (float)button->top + off, isz, color);
        return true;
    }
    if (prop_tool() == T_MARKER)
        return ov_marker_draw_button(s, id, button);
    if (prop_tool() == T_NUMBER) {
        int style_idx = id - B_FILL;
        float cy = (button->top + button->bottom) * 0.5f;
        uint32_t cut = ui_pal[ov_style_active(id) ? P_ON : P_BG];
        if (style_idx == NUM_STYLE_PLAIN) {
            float cx = (button->left + button->right) * 0.5f;
            float rad = 6.2f * sc;
            d_disc(s, cx, cy, rad, color, 255);
            d_line(s, cx + 0.3f * sc, cy - 2.9f * sc, cx + 0.3f * sc, cy + 2.8f * sc, 1.5f * sc, cut, 255);
            d_line(s, cx - 1.6f * sc, cy - 1.5f * sc, cx + 0.3f * sc, cy - 2.9f * sc, 1.3f * sc, cut, 255);
            d_line(s, cx - 1.5f * sc, cy + 2.8f * sc, cx + 2.0f * sc, cy + 2.8f * sc, 1.3f * sc, cut, 255);
        } else {
            float cx = (float)button->left + 7.2f * sc;
            float cr = 3.2f * sc;
            int bl = (int)lroundf((float)button->left + 13.5f * sc);
            int br = (int)lroundf((float)button->right - 3.5f * sc);
            int bt = (int)lroundf(cy - 5.2f * sc);
            int bb = (int)lroundf(cy + 5.2f * sc);
            RECT box = {bl, bt, br, bb};
            d_disc(s, cx, cy, cr, color, 255);
            d_line(s, cx + cr - 0.3f * sc, cy, (float)bl + 0.5f * sc, cy, 1.4f * sc, color, 255);
            if (style_idx == NUM_STYLE_CARD) {
                ui_round_fill(s, box, 2.2f * sc, color, 255);
                float lx0 = (float)bl + 2.4f * sc;
                float lx1 = (float)br - 2.4f * sc;
                float lx2 = (float)bl + (float)(br - bl) * 0.62f;
                if (lx1 > lx0) {
                    d_line(s, lx0, cy - 1.7f * sc, lx1, cy - 1.7f * sc, 1.2f * sc, cut, 255);
                    d_line(s, lx0, cy + 1.7f * sc, lx2, cy + 1.7f * sc, 1.2f * sc, cut, 255);
                }
            } else {
                ui_round_border(s, box, 2.2f * sc, 1.6f * sc, color, 255);
            }
        }
        return true;
    }
    if (id == B_FILL + SHAPE_GRADIENT) {
        POINT pt[2] = {{r.left, r.top}, {r.right - 1, r.bottom - 1}};
        OvAnno a = {.tool = prop_tool(), .size = MAXI(2, pad / 3), .pt = pt, .npt = 2};
        ov_style_gradient(&a, s);
    } else if (prop_tool() == T_ELLIPSE) {
        if (id == B_FILL + SHAPE_SOLID) {
            POINT pt[2] = {{r.left, r.top}, {r.right - 1, r.bottom - 1}};
            OvAnno a = {.tool = T_ELLIPSE, .color = color, .pt = pt, .npt = 2, .fill = SHAPE_SOLID};
            ov_style_ellipse(&a, s);
        } else {
            d_ellipse(s, (r.left + r.right)*.5f, (r.top + r.bottom)*.5f,
                      (r.right - r.left)*.5f - 1, (r.bottom - r.top)*.5f - 1, 2, color, 255);
        }
    } else if (id == B_FILL + SHAPE_SOLID) {
        ui_round_fill(s, r, 2.5f * sc, color, 255);
    } else {
        ui_round_border(s, r, 2.5f * sc, 2.f * sc, color, 255);
    }
    return true;
}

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
    return ry * _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(1.f - v*v)));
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

/* Four vertical samples give a smooth boundary, with solid spans in between.
 * sqrtss is available on every x64 CPU and needs no C runtime. */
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
            spans[i] = rx * _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(w)));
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

static int max_radius(RECT r)
{
    return MINI(r.right - r.left, r.bottom - r.top) / 2;
}

static bool radius_handle(POINT *center, int *dot)
{
    const OvAnno *a = ov_picked();
    if (!a || (a->tool != T_RECT && a->tool != T_HIGHLIGHT &&
               !(a->tool == T_MARKER && a->fill == MARKER_AREA)) || a->npt < 2)
        return false;
    RECT r = rect_corners(a->pt[0], a->pt[a->npt - 1]);
    int limit = max_radius(r);
    if (limit < 4) return false;
    int size = (int)lroundf(4.f * ov_scale());
    *dot = CLAMPI(size, 1, limit / 3);
    int pad = MINI(*dot * 3, limit - 1);
    center->x = r.right - 1 - pad - MINI(a->radius, limit);
    center->y = r.top + pad;
    return true;
}

void ov_radius_draw(const Surf *s)
{
    POINT p;
    int dot;
    if (!radius_handle(&p, &dot)) return;
    float sc = ov_scale();
    int half_i = dot + MAXI(1, (int)lroundf(1.f * sc));
    RECT box = {p.x - half_i, p.y - half_i, p.x + half_i + 1, p.y + half_i + 1};
    ui_handle_draw(s, box, (float)half_i + 0.5f, 1.5f * sc, 0xFFFFFF, ACCENT, O[OV_DC] != 0);
}

bool ov_radius_hit(POINT p)
{
    POINT center;
    int dot;
    if (!radius_handle(&center, &dot)) return false;
    int d = dot + MAXI(1, (int)lroundf(1.5f * ov_scale()));
    int dx = p.x - center.x, dy = p.y - center.y;
    return dx >= -d && dx <= d && dy >= -d && dy <= d;
}

void ov_radius_drag(OvAnno *a, int dx)
{
    RECT r = rect_corners(a->pt[0], a->pt[a->npt - 1]);
    int limit = max_radius(r);
    const OvAnno *orig = (const OvAnno *)(O + OV_ORIG);
    a->radius = CLAMPI(MINI(orig->radius, limit) - dx, 0, limit);
}

/* Half-width of one horizontal slice through the rounded box. */
static float round_extent(float half_w, float edge_y, float radius)
{
    if (edge_y < 0.f || half_w <= 0.f) return 0.f;
    if (edge_y >= radius) return half_w;
    float arc = edge_y * (2.f * radius - edge_y);
    return half_w - radius + _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(arc)));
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
    int radius = MINI(a->radius, max_radius(r));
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
    float rad = CLAMPI(radius + expand, 0, max_radius(r));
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
        int rad = MINI(a->radius, max_radius(r));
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
