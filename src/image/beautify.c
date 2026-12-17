/* Lightweight screenshot beautification: adaptive padding, gradients, soft shadow, rounded frame. */
#include "image/beautify.h"
#include <xmmintrin.h>

typedef struct {
    uint32_t c0, c1, c2; /* 0xRRGGBB three-stop diagonal gradient */
    bool alpha_bg;
} BgSpec;

static const BgSpec kBeautifyBg[BEAUTIFY_BG_COUNT] = {
    [BEAUTIFY_BG_TRANSPARENT] = {0x000000u, 0x000000u, 0x000000u, true},
    [BEAUTIFY_BG_WHITE]       = {0xFFFFFFu, 0xFFFFFFu, 0xFFFFFFu, false},
    [BEAUTIFY_BG_SLATE]       = {0x2B384Du, 0x182235u, 0x0B1120u, false},
    [BEAUTIFY_BG_OCEAN]       = {0x67E8F9u, 0x38BDF8u, 0x4F46E5u, false},
    [BEAUTIFY_BG_EMERALD]     = {0xA7F3D0u, 0x2DD4BFu, 0x0F766Eu, false},
    [BEAUTIFY_BG_SUNSET]      = {0xFED7AAu, 0xFB7185u, 0x9333EAu, false},
    [BEAUTIFY_BG_VIOLET]      = {0xE9D5FFu, 0x8B5CF6u, 0x312E81u, false},
};

static const int8_t kBayer4[4][4] = {
    {-8,  0, -6,  2},
    { 4, -4,  6, -2},
    {-5,  3, -7,  1},
    { 7, -1,  5, -3},
};

static inline float fast_sqrtf(float x)
{
    return _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(x)));
}

static inline float abs_f(float x) { return x < 0.f ? -x : x; }
static inline float clamp_f(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

static void sanitize_prefs(const BeautifyPrefs *in, BeautifyPrefs *out)
{
    out->enabled = in ? in->enabled : false;
    out->preset = in ? CLAMPI(in->preset, 0, BEAUTIFY_BG_COUNT - 1) : BEAUTIFY_BG_OCEAN;
    out->padding = in ? CLAMPI(in->padding, 0, BEAUTIFY_PAD_COUNT - 1) : BEAUTIFY_PAD_STANDARD;
    out->shadow = in ? in->shadow : true;
    out->round = in ? in->round : true;
}

/* Signed distance to a rounded rectangle [rx, ry, rx+rw, ry+rh] centered half-extents. Negative = inside. */
static inline float sdf_rbox(float px, float py, float cx, float cy, float hx, float hy, float rad)
{
    float qx = abs_f(px - cx) - (hx - rad);
    float qy = abs_f(py - cy) - (hy - rad);
    float ox = qx > 0.f ? qx : 0.f;
    float oy = qy > 0.f ? qy : 0.f;
    float inside = qx > qy ? qx : qy;
    if (inside > 0.f)
        inside = 0.f;
    return fast_sqrtf(ox * ox + oy * oy) + inside - rad;
}

static inline uint8_t clamp_u8(int v) { return (uint8_t)CLAMPI(v, 0, 255); }

static uint32_t sample_bg_dither(const BgSpec *bg, int x, int y, int w, int h)
{
    if (bg->alpha_bg)
        return 0;
    if (bg->c0 == bg->c1 && bg->c1 == bg->c2)
        return 0xFF000000u | bg->c0;
    float u = w > 1 ? (float)x / (float)(w - 1) : 0.5f;
    float v = h > 1 ? (float)y / (float)(h - 1) : 0.5f;
    float t = clamp_f(0.56f * u + 0.44f * v, 0.f, 1.f);
    uint32_t a, b;
    float lt;
    if (t <= 0.5f) {
        a = bg->c0, b = bg->c1;
        lt = t * 2.f;
    } else {
        a = bg->c1, b = bg->c2;
        lt = (t - 0.5f) * 2.f;
    }
    int d = kBayer4[y & 3][x & 3];
    int r0 = (int)((a >> 16) & 255u), g0 = (int)((a >> 8) & 255u), b0 = (int)(a & 255u);
    int r1 = (int)((b >> 16) & 255u), g1 = (int)((b >> 8) & 255u), b1 = (int)(b & 255u);
    int r = (int)((float)r0 + ((float)(r1 - r0)) * lt + 0.5f) + (d >> 3);
    int g = (int)((float)g0 + ((float)(g1 - g0)) * lt + 0.5f) + (d >> 3);
    int bl = (int)((float)b0 + ((float)(b1 - b0)) * lt + 0.5f) + (d >> 3);
    return 0xFF000000u | ((uint32_t)clamp_u8(r) << 16) | ((uint32_t)clamp_u8(g) << 8) | clamp_u8(bl);
}

static void box_blur_h(const uint8_t *src, uint8_t *dst, int w, int h, int rad)
{
    int k = rad * 2 + 1;
    uint32_t mul = (0x80000000u + (uint32_t)k / 2u) / (uint32_t)k;
    for (int y = 0; y < h; y++) {
        const uint8_t *s = src + (size_t)y * w;
        uint8_t *d = dst + (size_t)y * w;
        int sum = (int)s[0] * (rad + 1);
        for (int i = 1; i <= rad; i++)
            sum += s[MINI(i, w - 1)];
        for (int x = 0; x < w; x++) {
            d[x] = (uint8_t)(((uint64_t)(unsigned)sum * mul + 0x40000000u) >> 31);
            int sub_i = x - rad;
            int add_i = x + rad + 1;
            sum -= sub_i < 0 ? s[0] : s[sub_i];
            sum += add_i >= w ? s[w - 1] : s[add_i];
        }
    }
}

static void box_blur_v(const uint8_t *src, uint8_t *dst, int w, int h, int rad, uint16_t *col_sum)
{
    int k = rad * 2 + 1;
    uint32_t mul = (0x80000000u + (uint32_t)k / 2u) / (uint32_t)k;
    for (int x = 0; x < w; x++)
        col_sum[x] = (uint16_t)(src[x] * (rad + 1));
    for (int i = 1; i <= rad; i++) {
        const uint8_t *row = src + (size_t)MINI(i, h - 1) * w;
        for (int x = 0; x < w; x++)
            col_sum[x] += row[x];
    }
    for (int y = 0; y < h; y++) {
        uint8_t *d = dst + (size_t)y * w;
        for (int x = 0; x < w; x++)
            d[x] = (uint8_t)(((uint64_t)col_sum[x] * mul + 0x40000000u) >> 31);
        int sub_y = y - rad;
        int add_y = y + rad + 1;
        const uint8_t *s_sub = src + (size_t)(sub_y < 0 ? 0 : sub_y) * w;
        const uint8_t *s_add = src + (size_t)(add_y >= h ? h - 1 : add_y) * w;
        for (int x = 0; x < w; x++)
            col_sum[x] = (uint16_t)(col_sum[x] - s_sub[x] + s_add[x]);
    }
}

static void composite_shadow_box(uint32_t *canvas, int stride, int cw, int ch,
                                 int bx, int by, int bw, int bh, float rad, int blur_r, int max_alpha)
{
    size_t npx = (size_t)cw * (size_t)ch;
    uint8_t *a = mem_alloc(npx);
    uint8_t *b = mem_alloc(npx);
    uint16_t *col = mem_alloc((size_t)cw * sizeof *col);
    if (!a || !b || !col) {
        mem_free(a);
        mem_free(b);
        mem_free(col);
        return;
    }
    memset(a, 0, npx);
    int irad = (int)(rad + 1.f);
    float cx = (float)bx + (float)bw * 0.5f;
    float cy = (float)by + (float)bh * 0.5f;
    float hx = (float)bw * 0.5f, hy = (float)bh * 0.5f;
    int y0 = MAXI(0, by - 1), y1 = MINI(ch, by + bh + 1);
    int x0 = MAXI(0, bx - 1), x1 = MINI(cw, bx + bw + 1);
    for (int y = y0; y < y1; y++) {
        uint8_t *row = a + (size_t)y * cw;
        bool mid_y = y >= by + irad && y < by + bh - irad;
        if (mid_y && bx >= 0 && bx + bw <= cw) {
            memset(row + bx, 255, (size_t)bw);
            continue;
        }
        for (int x = x0; x < x1; x++) {
            float d = sdf_rbox((float)x + 0.5f, (float)y + 0.5f, cx, cy, hx, hy, rad);
            float cov = clamp_f(0.5f - d, 0.f, 1.f);
            row[x] = (uint8_t)(cov * 255.f + 0.5f);
        }
    }
    for (int pass = 0; pass < 3; pass++) {
        box_blur_h(a, b, cw, ch, blur_r);
        box_blur_v(b, a, cw, ch, blur_r, col);
    }
    for (int y = 0; y < ch; y++) {
        const uint8_t *srow = a + (size_t)y * cw;
        uint32_t *drow = canvas + (size_t)y * stride;
        int ey = MINI(y, ch - 1 - y);
        for (int x = 0; x < cw; x++) {
            uint32_t sa = ((uint32_t)srow[x] * (uint32_t)max_alpha + 127u) / 255u;
            if (!sa)
                continue;
            int e = MINI(ey, MINI(x, cw - 1 - x));
            if (e < 2)
                sa = (sa * (uint32_t)(e + 1)) / 3u;
            uint32_t dst = drow[x];
            uint32_t da = dst >> 24;
            if (!da) {
                drow[x] = sa << 24;
            } else {
                uint32_t inv = 255u - sa;
                uint32_t r = (((dst >> 16) & 255u) * inv + 127u) / 255u;
                uint32_t g = (((dst >> 8) & 255u) * inv + 127u) / 255u;
                uint32_t bl = ((dst & 255u) * inv + 127u) / 255u;
                drow[x] = 0xFF000000u | (r << 16) | (g << 8) | bl;
            }
        }
    }
    mem_free(a);
    mem_free(b);
    mem_free(col);
}

static inline uint32_t over_pixel(uint32_t dst, uint32_t sr, uint32_t sg, uint32_t sb, uint32_t cov)
{
    if (cov == 255u)
        return 0xFF000000u | (sr << 16) | (sg << 8) | sb;
    if (!cov)
        return dst;
    uint32_t da = dst >> 24;
    if (da == 255u) {
        uint32_t inv = 255u - cov;
        uint32_t r = (sr * cov + ((dst >> 16) & 255u) * inv + 127u) / 255u;
        uint32_t g = (sg * cov + ((dst >> 8) & 255u) * inv + 127u) / 255u;
        uint32_t b = (sb * cov + (dst & 255u) * inv + 127u) / 255u;
        return 0xFF000000u | (r << 16) | (g << 8) | b;
    }
    uint32_t inv = 255u - cov;
    uint32_t dw = (da * inv + 127u) / 255u;
    uint32_t oa = cov + dw;
    if (!oa)
        return 0;
    uint32_t r = (sr * cov + ((dst >> 16) & 255u) * dw + oa / 2u) / oa;
    uint32_t g = (sg * cov + ((dst >> 8) & 255u) * dw + oa / 2u) / oa;
    uint32_t b = (sb * cov + (dst & 255u) * dw + oa / 2u) / oa;
    return (oa << 24) | (r << 16) | (g << 8) | b;
}

static void draw_card_frame(uint32_t *canvas, int cstride, int cw, int ch,
                            const uint32_t *src, int sstride, int sw, int sh,
                            int ox, int oy, float rad, bool border)
{
    int irad = (int)(rad + 2.f);
    float cx = (float)ox + (float)sw * 0.5f;
    float cy = (float)oy + (float)sh * 0.5f;
    float hx = (float)sw * 0.5f, hy = (float)sh * 0.5f;
    int y0 = MAXI(0, oy - 1), y1 = MINI(ch, oy + sh + 1);
    int x0 = MAXI(0, ox - 1), x1 = MINI(cw, ox + sw + 1);
    for (int y = y0; y < y1; y++) {
        uint32_t *drow = canvas + (size_t)y * cstride;
        int sy = CLAMPI(y - oy, 0, sh - 1);
        const uint32_t *srow = src + (size_t)sy * sstride;
        bool mid_y = y >= oy + irad && y < oy + sh - irad;
        if (mid_y && !border && ox >= 0 && ox + sw <= cw) {
            for (int x = ox; x < ox + sw; x++)
                drow[x] = 0xFF000000u | (srow[x - ox] & 0xFFFFFFu);
            continue;
        }
        if (mid_y && border && ox >= 1 && ox + sw < cw) {
            drow[ox] = over_pixel(drow[ox],
                                  (((srow[0] >> 16) & 255u) * 235u + 255u * 20u) / 255u,
                                  (((srow[0] >> 8) & 255u) * 235u + 255u * 20u) / 255u,
                                  ((srow[0] & 255u) * 235u + 255u * 20u) / 255u, 255u);
            for (int x = ox + 1; x < ox + sw - 1; x++)
                drow[x] = 0xFF000000u | (srow[x - ox] & 0xFFFFFFu);
            uint32_t sr = srow[sw - 1];
            drow[ox + sw - 1] = over_pixel(drow[ox + sw - 1],
                                            (((sr >> 16) & 255u) * 235u + 255u * 20u) / 255u,
                                            (((sr >> 8) & 255u) * 235u + 255u * 20u) / 255u,
                                            ((sr & 255u) * 235u + 255u * 20u) / 255u, 255u);
            continue;
        }
        for (int x = x0; x < x1; x++) {
            int sx = CLAMPI(x - ox, 0, sw - 1);
            float d = sdf_rbox((float)x + 0.5f, (float)y + 0.5f, cx, cy, hx, hy, rad);
            float covf = clamp_f(0.5f - d, 0.f, 1.f);
            if (covf <= 0.f)
                continue;
            uint32_t cov = (uint32_t)(covf * 255.f + 0.5f);
            uint32_t p = srow[sx];
            uint32_t sr = (p >> 16) & 255u, sg = (p >> 8) & 255u, sb = p & 255u;
            if (border && d >= -1.2f) {
                /* Subtle glass inner sheen along edge (stronger near top) plus mild contrast rim. */
                float rim = (float)(y - oy) < (float)sh * 0.25f ? 0.16f : 0.08f;
                uint32_t w_a = (uint32_t)(rim * 255.f);
                sr = (sr * (255u - w_a) + 255u * w_a) / 255u;
                sg = (sg * (255u - w_a) + 255u * w_a) / 255u;
                sb = (sb * (255u - w_a) + 255u * w_a) / 255u;
            }
            drow[x] = over_pixel(drow[x], sr, sg, sb, cov);
        }
    }
}

bool beautify_apply(const uint32_t *px, int stride, int w, int h, const BeautifyPrefs *prefs_in,
                    Img *out, bool *has_alpha)
{
    if (!px || !out || w <= 0 || h <= 0 || stride < w)
        return false;
    BeautifyPrefs prefs;
    sanitize_prefs(prefs_in, &prefs);
    const BgSpec *bg = &kBeautifyBg[prefs.preset];
    int short_side = MINI(w, h);
    int pad = prefs.padding == BEAUTIFY_PAD_COMPACT ? CLAMPI((short_side * 7) / 100, 14, 52)
            : prefs.padding == BEAUTIFY_PAD_WIDE    ? CLAMPI((short_side * 17) / 100, 42, 136)
                                                    : CLAMPI((short_side * 11) / 100, 26, 88);
    int max_px = (16384 - w) / 2, max_py = (16384 - h) / 2;
    pad = MINI(pad, MINI(max_px, max_py));
    if (pad < 4)
        pad = 4;
    int ow = w + pad * 2, oh = h + pad * 2;
    if (!img_create(out, ow, oh))
        return false;

    float rad = prefs.round ? (float)CLAMPI(short_side / 24, 6, 20) : 0.f;
    float max_rad = (float)short_side * 0.45f;
    if (rad > max_rad)
        rad = max_rad;

    if (bg->alpha_bg) {
        memset(out->px, 0, (size_t)ow * (size_t)oh * 4u);
    } else {
        for (int y = 0; y < oh; y++) {
            uint32_t *drow = out->px + (size_t)y * ow;
            for (int x = 0; x < ow; x++)
                drow[x] = sample_bg_dither(bg, x, y, ow, oh);
        }
    }

    if (prefs.shadow && pad >= 8) {
        int blur_r = CLAMPI(pad / 5, 2, 20);
        int dy = CLAMPI(pad / 6, 1, 14);
        int max_a = prefs.preset == BEAUTIFY_BG_WHITE ? 72 : 108;
        composite_shadow_box(out->px, ow, ow, oh, pad, pad + dy, w, h, rad, blur_r, max_a);
    }

    draw_card_frame(out->px, ow, ow, oh, px, stride, w, h, pad, pad, rad, true);
    if (has_alpha)
        *has_alpha = bg->alpha_bg;
    return true;
}

static uint32_t blend_rgb(uint32_t bg, uint32_t fg, uint32_t a)
{
    uint32_t inv = 255u - a;
    uint32_t r = (((fg >> 16) & 255u) * a + ((bg >> 16) & 255u) * inv + 127u) / 255u;
    uint32_t g = (((fg >> 8) & 255u) * a + ((bg >> 8) & 255u) * inv + 127u) / 255u;
    uint32_t b = ((fg & 255u) * a + (bg & 255u) * inv + 127u) / 255u;
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

static void fill_rrect(uint32_t *px, int stride, int w, int h, int bx, int by, int bw, int bh,
                       float rad, uint32_t rgb, uint32_t alpha)
{
    float cx = (float)bx + (float)bw * 0.5f, cy = (float)by + (float)bh * 0.5f;
    float hx = (float)bw * 0.5f, hy = (float)bh * 0.5f;
    int y0 = MAXI(0, by - 1), y1 = MINI(h, by + bh + 1);
    int x0 = MAXI(0, bx - 1), x1 = MINI(w, bx + bw + 1);
    for (int y = y0; y < y1; y++) {
        uint32_t *row = px + (size_t)y * stride;
        for (int x = x0; x < x1; x++) {
            float d = sdf_rbox((float)x + 0.5f, (float)y + 0.5f, cx, cy, hx, hy, rad);
            float cov = clamp_f(0.5f - d, 0.f, 1.f);
            if (cov > 0.f) {
                uint32_t a = (uint32_t)(cov * (float)alpha + 0.5f);
                row[x] = blend_rgb(row[x], rgb, a);
            }
        }
    }
}

void beautify_render_preview(uint32_t *px, int stride, int w, int h, const BeautifyPrefs *prefs_in, bool dark)
{
    if (!px || w < 16 || h < 16 || stride < w)
        return;
    BeautifyPrefs prefs;
    sanitize_prefs(prefs_in, &prefs);
    const BgSpec *bg = &kBeautifyBg[prefs.preset];
    if (bg->alpha_bg) {
        uint32_t c_a = dark ? 0x252B36u : 0xF3F4F6u;
        uint32_t c_b = dark ? 0x1B2029u : 0xE2E8F0u;
        int cell = MAXI(6, h / 14);
        for (int y = 0; y < h; y++) {
            uint32_t *row = px + (size_t)y * stride;
            int cy = y / cell;
            for (int x = 0; x < w; x++)
                row[x] = 0xFF000000u | ((((x / cell) + cy) & 1) ? c_b : c_a);
        }
    } else {
        for (int y = 0; y < h; y++) {
            uint32_t *row = px + (size_t)y * stride;
            for (int x = 0; x < w; x++)
                row[x] = sample_bg_dither(bg, x, y, w, h);
        }
    }

    int py = prefs.padding == BEAUTIFY_PAD_COMPACT ? MAXI(8, h * 9 / 100)
           : prefs.padding == BEAUTIFY_PAD_WIDE    ? MAXI(18, h * 25 / 100)
                                                   : MAXI(12, h * 17 / 100);
    int cw = MAXI(32, w - py * 2 - w / 4);
    int ch = MAXI(24, h - py * 2);
    int cx = (w - cw) / 2, cy = (h - ch) / 2;
    float rad = prefs.round ? (float)CLAMPI(ch / 8, 4, 10) : 0.f;

    if (prefs.shadow && py >= 6) {
        int blur_r = CLAMPI(py / 4, 2, 10);
        int dy = CLAMPI(py / 5, 1, 6);
        int max_a = prefs.preset == BEAUTIFY_BG_WHITE ? 64 : 100;
        composite_shadow_box(px, stride, w, h, cx, cy + dy, cw, ch, rad, blur_r, max_a);
    }

    uint32_t win_bg = dark ? 0x1E2430u : 0xFFFFFFu;
    uint32_t bar_bg = dark ? 0x262E3Du : 0xF1F5F9u;
    uint32_t ink_hi = dark ? 0x94A3B8u : 0x64748Bu;
    uint32_t ink_lo = dark ? 0x334155u : 0xE2E8F0u;
    uint32_t accent = 0x38BDF8u;

    fill_rrect(px, stride, w, h, cx, cy, cw, ch, rad, win_bg, 255);
    /* Miniature top window bar and mock UI skeleton inside clipped card bounds. */
    int tb_h = MAXI(10, ch / 4);
    for (int y = cy; y < cy + tb_h && y < h; y++) {
        uint32_t *row = px + (size_t)y * stride;
        for (int x = cx; x < cx + cw && x < w; x++) {
            float d = sdf_rbox((float)x + 0.5f, (float)y + 0.5f,
                               (float)cx + cw * 0.5f, (float)cy + ch * 0.5f,
                               cw * 0.5f, ch * 0.5f, rad);
            float cov = clamp_f(0.5f - d, 0.f, 1.f);
            if (cov > 0.f)
                row[x] = blend_rgb(row[x], bar_bg, (uint32_t)(cov * 235.f));
        }
    }
    int dr = MAXI(2, tb_h / 5);
    int dcy = cy + tb_h / 2 - dr;
    static const uint32_t dots[3] = {0xFB7185u, 0xFBBF24u, 0x34D399u};
    for (int i = 0; i < 3; i++)
        fill_rrect(px, stride, w, h, cx + dr * 3 + i * dr * 3, dcy, dr * 2, dr * 2, (float)dr, dots[i], 255);

    int mx = cx + MAXI(8, cw / 10), mw = cw - MAXI(16, cw / 5);
    int r1y = cy + tb_h + MAXI(6, ch / 8), lh = MAXI(4, ch / 12);
    if (r1y + lh < cy + ch - 4)
        fill_rrect(px, stride, w, h, mx, r1y, mw * 2 / 3, lh, (float)lh * 0.5f, accent, 210);
    int r2y = r1y + lh + MAXI(5, ch / 11);
    if (r2y + lh < cy + ch - 4)
        fill_rrect(px, stride, w, h, mx, r2y, mw, lh, (float)lh * 0.5f, ink_hi, 140);
    int r3y = r2y + lh + MAXI(4, ch / 12);
    if (r3y + lh < cy + ch - 4)
        fill_rrect(px, stride, w, h, mx, r3y, mw * 3 / 4, lh, (float)lh * 0.5f, ink_lo, 200);
}
