/* Cases of check_shared: drawing, annotations, the ruler. */
#include "shared_cases.h"
#include "shared/annotate/anno.h"
#include "shared/annotate/ruler.h"

enum { W = 160, H = 120, OX = -7, OY = 5, ROUNDS = 400 };

static uint32_t canvas[W * H], other[W * H];

void paint_scene(uint32_t *px, int w, int h, uint32_t seed)
{
    Dice d = {seed | 1};
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint32_t noise = roll(&d) & 0x070707u;
            uint32_t c = (uint32_t)(x * 200 / w + 20) << 16 | (uint32_t)(y * 180 / h + 40) << 8 | 0x60u;
            if ((x / 11 + y / 7) % 5 == 0)
                c ^= 0x808080u;
            px[(size_t)y * w + x] = 0xFF000000u | (c ^ noise);
        }
}

static RECT some_rect(Dice *d)
{
    int x = between(d, OX - 30, OX + W), y = between(d, OY - 30, OY + H);
    int w = between(d, 1, 90), h = between(d, 1, 70);
    return (RECT){x, y, x + w, y + h};
}

static uint32_t some_color(Dice *d) { return roll(d) & 0xFFFFFFu; }
static int some_alpha(Dice *d) { return roll(d) & 1 ? 255 : between(d, 0, 260); }

static void some_points(Dice *d, float *xy, int n)
{
    for (int i = 0; i < n; i++) {
        xy[2 * i] = part(d, OX - 40, OX + W + 40);
        xy[2 * i + 1] = part(d, OY - 40, OY + H + 40);
    }
}

/* Many small drawings on one canvas, each with another clip; half of those that read a picture
 * read the canvas itself. Every step is hashed. The arguments of a call are drawn one by one:
 * C does not say in which order they are evaluated. */
typedef void (*DrawOne)(const Surf *s, const Surf *src, Dice *d);

static void draw_rounds(Hash *h, DrawOne one)
{
    Dice d = {2463534242u};
    paint_scene(other, W, H, 99);
    for (int i = 0; i < ROUNDS; i++) {
        if (i % 16 == 0)
            paint_scene(canvas, W, H, (uint32_t)i + 7);
        Surf s = {canvas, W, OX, OY, {OX, OY, OX + W, OY + H}};
        if (roll(&d) & 1) {
            s.clip.left += between(&d, 0, W / 2);
            s.clip.top += between(&d, 0, H / 2);
            s.clip.right -= between(&d, 0, W / 2 - 1);
            s.clip.bottom -= between(&d, 0, H / 2 - 1);
        }
        Surf src = s;
        src.px = roll(&d) & 1 ? other : canvas;
        one(&s, &src, &d);
        hash_px(h, canvas, W * H);
    }
}

#define DRAW_CASE(name)                                              \
    static void name##_one(const Surf *s, const Surf *src, Dice *d); \
    static void name(Hash *h) { draw_rounds(h, name##_one); }        \
    static void name##_one(const Surf *s, const Surf *src, Dice *d)

DRAW_CASE(fill)
{
    RECT r = some_rect(d);
    d_fill(s, r, some_color(d));
}

DRAW_CASE(fill_alpha)
{
    RECT r = some_rect(d);
    uint32_t c = some_color(d);
    d_fill_alpha(s, r, c, some_alpha(d));
}

DRAW_CASE(frame)
{
    RECT r = some_rect(d);
    int t = between(d, 0, 20);
    d_frame(s, r, t, some_color(d));
}

DRAW_CASE(dash_frame)
{
    RECT r = some_rect(d);
    uint32_t c1 = some_color(d), c2 = some_color(d);
    d_dash_frame(s, r, c1, c2, between(d, 0, 9));
}

DRAW_CASE(line)
{
    float xy[4], w = part(d, 0, 24);
    uint32_t c = some_color(d);
    some_points(d, xy, 2);
    if (!(roll(d) & 3))
        xy[3] = xy[1]; /* level */
    d_line(s, xy[0], xy[1], xy[2], xy[3], w, c, some_alpha(d));
}

DRAW_CASE(polyline)
{
    float xy[24], w = part(d, 0, 30);
    int n = between(d, 0, 12), a = some_alpha(d);
    uint32_t c = some_color(d);
    some_points(d, xy, 12);
    d_polyline(s, xy, n, w, c, a, roll(d) & 1);
}

DRAW_CASE(ellipse)
{
    float at[2], rx = part(d, 0, 70), ry = part(d, 0, 50), w = part(d, 0, 12);
    uint32_t c = some_color(d);
    some_points(d, at, 1);
    d_ellipse(s, at[0], at[1], rx, ry, w, c, some_alpha(d));
}

DRAW_CASE(disc)
{
    float at[2], r = part(d, 0, 40);
    uint32_t c = some_color(d);
    some_points(d, at, 1);
    d_disc(s, at[0], at[1], r, c, some_alpha(d));
}

DRAW_CASE(convex)
{
    float at[2], r = part(d, 1, 50), lean = part(d, -4, 4);
    int n = between(d, 3, 4);
    uint32_t c = some_color(d);
    some_points(d, at, 1);
    float xy[8] = {at[0] - r, at[1], at[0], at[1] - r * .7f, at[0] + r * .9f, at[1] + lean, at[0] + r * .2f, at[1] + r};
    d_convex(s, xy, n, c, some_alpha(d));
}

DRAW_CASE(arrow)
{
    float xy[4], w = part(d, 0, 16);
    some_points(d, xy, 2);
    d_arrow(s, xy[0], xy[1], xy[2], xy[3], w, some_color(d));
}

DRAW_CASE(mosaic)
{
    RECT r = some_rect(d);
    d_mosaic(s, src, r, between(d, 0, 24));
}

DRAW_CASE(mosaic_brush)
{
    float xy[10];
    POINT pt[5];
    int n = between(d, 0, 5);
    some_points(d, xy, 5);
    for (int i = 0; i < 5; i++)
        pt[i] = (POINT){(int)xy[2 * i], (int)xy[2 * i + 1]};
    d_mosaic_brush(s, src, pt, n, between(d, 1, 40));
}

DRAW_CASE(gaussian)
{
    RECT r = some_rect(d);
    d_gaussian_blur(s, src, r, between(d, 1, 16));
}

DRAW_CASE(lens)
{
    RECT r = some_rect(d);
    d_lens(s, src, r, between(d, 2, 6));
}

DRAW_CASE(spot)
{
    RECT r[4];
    for (int i = 0; i < 4; i++)
        r[i] = some_rect(d);
    d_spot(s, r, between(d, 0, 4));
}

DRAW_CASE(dim_row)
{
    int to = between(d, 0, 500), from = between(d, 0, 500);
    d_dim_row(s->px + to, other + from, between(d, 0, 700));
}

DRAW_CASE(icon)
{
    float at[2], size = part(d, 8, 48);
    int id = between(d, 0, IC_EXTERNAL);
    some_points(d, at, 1);
    d_icon(s, id, at[0], at[1], size, some_color(d));
}

/* ---- annotations ---- */

static OvAnno some_anno(Dice *d, POINT *pt, int npt)
{
    float xy[8];
    some_points(d, xy, npt);
    for (int i = 0; i < npt; i++)
        pt[i] = (POINT){(int)xy[2 * i], (int)xy[2 * i + 1]};
    OvAnno a = {.pt = pt, .npt = npt, .cap = npt};
    a.color = some_color(d);
    a.size = between(d, 1, 14);
    return a;
}

DRAW_CASE(shapes)
{
    static const int tools[] = {T_RECT, T_ELLIPSE, T_HIGHLIGHT};
    POINT pt[2];
    OvAnno a = some_anno(d, pt, 2);
    a.tool = tools[between(d, 0, 2)];
    a.fill = between(d, 0, SHAPE_GRADIENT);
    a.radius = between(d, 0, 30);
    if (a.tool != T_ELLIPSE)
        ov_style_region(&a, s);
    else if (a.fill == SHAPE_SOLID)
        ov_style_ellipse(&a, s);
    else
        ov_style_gradient(&a, s);
}

DRAW_CASE(strokes)
{
    POINT pt[4];
    OvAnno a = some_anno(d, pt, roll(d) & 1 ? 2 : 4);
    int head = between(d, 0, ARROW_HEAD_COUNT - 1);
    a.tool = T_ARROW;
    a.stroke = between(d, 0, STROKE_DASHED | STROKE_GRADIENT) | head << STROKE_HEAD_SHIFT;
    ov_stroke_draw(&a, s);
}

DRAW_CASE(arrow_icon)
{
    RECT r = some_rect(d);
    int head = between(d, 0, ARROW_HEAD_COUNT - 1);
    uint32_t c = some_color(d);
    ov_arrow_icon_draw(s, r, head, c, part(d, 1, 3));
}

static void hits(Hash *h)
{
    Dice d = {88172645u};
    for (int i = 0; i < 300; i++) {
        POINT pt[4], corner[2];
        OvAnno a = some_anno(&d, pt, roll(&d) & 1 ? 2 : 4), b = some_anno(&d, corner, 2);
        a.tool = T_ARROW;
        a.stroke = between(&d, 0, ARROW_HEAD_COUNT - 1) << STROKE_HEAD_SHIFT;
        b.tool = between(&d, T_RECT, T_ELLIPSE);
        b.fill = between(&d, 0, 1);
        b.radius = between(&d, 0, 20);
        for (int y = OY; y < OY + H; y += 9)
            for (int x = OX; x < OX + W; x += 9)
                hash_int(h, ov_arrow_hit(&a, (POINT){x, y}, 4) | ov_style_hit(&b, (POINT){x, y}, 4) << 1);
    }
}

/* Areas and marked lines of text: four corners each, upright or leaning. */
static OvAnno some_marker(Dice *d, POINT *pt)
{
    int quads = between(d, 1, 3);
    OvAnno a = some_anno(d, pt, 2);
    a.tool = T_MARKER;
    a.fill = roll(d) & 1 ? MARKER_AREA : MARKER_TEXT;
    a.radius = between(d, 0, 20);
    if (a.fill == MARKER_TEXT) {
        for (int i = 0; i < quads; i++) {
            RECT r = some_rect(d);
            int lean = roll(d) & 1 ? between(d, -12, 12) : 0;
            pt[4 * i] = (POINT){r.left, r.top};
            pt[4 * i + 1] = (POINT){r.right, r.top + lean};
            pt[4 * i + 2] = (POINT){r.right - lean, r.bottom + lean};
            pt[4 * i + 3] = (POINT){r.left - lean, r.bottom};
        }
        a.npt = a.cap = 4 * quads;
    }
    return a;
}

DRAW_CASE(marker)
{
    POINT pt[12];
    OvAnno a = some_marker(d, pt);
    ov_marker_render(&a, s);
}

static void marker_lines(Hash *h)
{
    Dice d = {362436069u};
    for (int i = 0; i < 300; i++) {
        POINT pt[12], raw[24], smooth[24], a = {0, 0}, b = {0, 0};
        RECT box;
        OvAnno m = some_marker(&d, pt);
        ov_marker_bounds(&box, &m);
        hash_rect(h, box);
        for (int k = 0; k < 40; k++) {
            int x = between(&d, OX - 20, OX + W + 20), y = between(&d, OY - 20, OY + H + 20);
            hash_int(h, ov_marker_hit(&m, (POINT){x, y}, 4));
        }
        int n = between(&d, 1, 24), shake = between(&d, 0, 9), width = between(&d, 4, 40);
        float scale = part(&d, 1, 3);
        for (int k = 0; k < n; k++) {
            int along = k * 9 + between(&d, 0, 6), aside = between(&d, -shake, shake);
            raw[k] = i & 1 ? (POINT){along, aside} : (POINT){aside, -along};
        }
        n = ov_marker_smooth_points(raw, n, scale, smooth);
        for (int k = 0; k < n; k++)
            hash_int(h, (int64_t)smooth[k].x * 65536 + smooth[k].y);
        hash_int(h, ov_marker_try_straighten(smooth, n, width, scale, &a, &b));
        hash_rect(h, (RECT){a.x, a.y, b.x, b.y});
    }
}

static void callout(Hash *h)
{
    Dice d = {521288629u};
    for (int i = 0; i < 500; i++) {
        float at[2], v[5] = {0};
        int r = between(&d, 4, 40), px, py;
        RECT box = some_rect(&d);
        uint32_t color = some_color(&d);
        some_points(&d, at, 1);
        POINT c = {(int)at[0], (int)at[1]};
        ov_num_box_pad(r, &px, &py);
        hash_int(h, ov_num_connector_endpoints(c, r, box, &v[0], &v[1], &v[2], &v[3]));
        v[4] = ov_num_line_distance(c, v[0], v[1], v[2], v[3]);
        hash_bytes(h, v, sizeof v);
        hash_int(h, px << 20 | py << 10 | ov_num_font_px(r));
        hash_int(h, ov_num_ink(color) ^ ov_num_card_bg(color));
    }
}

static RulerGeom some_ruler(Dice *d)
{
    float p[6];
    int drag = between(d, 0, 2), shift = between(d, 0, 1), alt = between(d, 0, 1);
    some_points(d, p, 3);
    RulerGeom g = {(int)p[0], (int)p[1], (int)p[2], (int)p[3], 0, 0, (int)p[4], (int)p[5]};
    g.cx = (g.ax + g.bx) / 2;
    g.cy = (g.ay + g.by) / 2;
    ruler_move(&g, drag, shift, alt);
    return g;
}

DRAW_CASE(ruler)
{
    RulerGeom g = some_ruler(d);
    ruler_draw(s, &g, part(d, 1, 3));
}

static void ruler_text(Hash *h)
{
    Dice d = {77u};
    for (int i = 0; i < 300; i++) {
        WCHAR label[64];
        RulerGeom g = some_ruler(&d);
        int scale = between(&d, 100, 4000), apart = between(&d, 3, 90);
        hash_text(h, label, ruler_label(label, COUNTOF(label), &g));
        hash_int(h, ruler_tick_step(scale, apart));
    }
}

const SharedCase kDrawCases[] = {
    {"draw_fill", fill}, {"draw_fill_alpha", fill_alpha}, {"draw_frame", frame}, {"draw_dash_frame", dash_frame},
    {"draw_line", line}, {"draw_polyline", polyline}, {"draw_ellipse", ellipse}, {"draw_disc", disc},
    {"draw_convex", convex}, {"draw_arrow", arrow}, {"draw_mosaic", mosaic}, {"draw_mosaic_brush", mosaic_brush},
    {"draw_gaussian", gaussian}, {"draw_lens", lens}, {"draw_spot", spot}, {"draw_dim_row", dim_row},
    {"draw_icon", icon}, {"anno_shapes", shapes}, {"anno_strokes", strokes}, {"anno_arrow_icon", arrow_icon},
    {"anno_hits", hits}, {"anno_marker", marker}, {"anno_marker_lines", marker_lines}, {"anno_callout", callout},
    {"ruler_draw", ruler}, {"ruler_text", ruler_text},
    {NULL, NULL},
};
