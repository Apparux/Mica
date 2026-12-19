/* Screenshot beautification engine: multi-focus mesh backdrops, dual shadows, live preview. */
#include "image/beautify_internal.h"

typedef struct {
    float x, y;
    float inv_r2; /* 1 / radius^2 */
    uint32_t rgb;
} MeshSpot;

typedef struct {
    uint32_t base;
    MeshSpot spot[3];
    bool alpha_bg;
} BgSpec;

static const BgSpec kBeautifyBg[BEAUTIFY_BG_COUNT] = {
    [BEAUTIFY_BG_TRANSPARENT] = {0x000000u, {{0}}, true},
    [BEAUTIFY_BG_WHITE] = {
        0xF7F9FCu,
        {{0.50f, 0.42f, 1.8f, 0xFFFFFFu}, {0.15f, 0.12f, 2.2f, 0xFFFFFFu}, {0.88f, 0.88f, 2.0f, 0xEEF2F7u}},
        false,
    },
    [BEAUTIFY_BG_SLATE] = {
        0x111620u,
        {{0.50f, 0.12f, 1.6f, 0x2A3548u}, {0.12f, 0.85f, 1.8f, 0x182130u}, {0.90f, 0.90f, 1.9f, 0x090D14u}},
        false,
    },
    [BEAUTIFY_BG_OCEAN] = {
        0xA3C3F5u,
        {{0.14f, 0.14f, 1.4f, 0xBCE8FAu}, {0.86f, 0.80f, 1.3f, 0x8A96EAu}, {0.48f, 0.92f, 1.8f, 0x9BBBF4u}},
        false,
    },
    [BEAUTIFY_BG_EMERALD] = {
        0x79C2A0u,
        {{0.14f, 0.16f, 1.4f, 0xC0E9D1u}, {0.86f, 0.86f, 1.3f, 0x3E7B67u}, {0.22f, 0.85f, 1.8f, 0x8CD1AFu}},
        false,
    },
    [BEAUTIFY_BG_SUNSET] = {
        0xE8A7AFu,
        {{0.16f, 0.15f, 1.4f, 0xF8D5B6u}, {0.84f, 0.88f, 1.2f, 0xAD7CA8u}, {0.85f, 0.18f, 1.7f, 0xECA3ADu}},
        false,
    },
    [BEAUTIFY_BG_VIOLET] = {
        0xA89BEBu,
        {{0.18f, 0.14f, 1.4f, 0xDCD8FBu}, {0.84f, 0.86f, 1.3f, 0x6B5FB5u}, {0.16f, 0.84f, 1.8f, 0x988CE2u}},
        false,
    },
    [BEAUTIFY_BG_DAWN] = {
        0xF3C9BEu,
        {{0.18f, 0.18f, 1.4f, 0xFBE4DCu}, {0.82f, 0.84f, 1.4f, 0xF2C29Eu}, {0.84f, 0.16f, 1.7f, 0xEAB3BCu}},
        false,
    },
    [BEAUTIFY_BG_AURORA] = {
        0x132E3Fu,
        {{0.18f, 0.18f, 1.4f, 0x1A6B6Eu}, {0.84f, 0.82f, 1.3f, 0x2B3766u}, {0.50f, 0.88f, 1.7f, 0x17485Au}},
        false,
    },
    [BEAUTIFY_BG_MIST] = {
        0xE4E9F0u,
        {{0.16f, 0.14f, 1.4f, 0xF7F9FCu}, {0.84f, 0.86f, 1.3f, 0xC8D1DEu}, {0.82f, 0.16f, 1.8f, 0xECEFF5u}},
        false,
    },
};

static const int8_t kBayer4[4][4] = {
    {-8,  0, -6,  2},
    { 4, -4,  6, -2},
    {-5,  3, -7,  1},
    { 7, -1,  5, -3},
};

void bt_sanitize_prefs(const BeautifyPrefs *in, BeautifyPrefs *out)
{
    out->enabled = in ? in->enabled : false;
    out->preset = in ? CLAMPI(in->preset, 0, BEAUTIFY_BG_COUNT - 1) : BEAUTIFY_BG_OCEAN;
    out->padding = in ? CLAMPI(in->padding, 0, BEAUTIFY_PAD_COUNT - 1) : BEAUTIFY_PAD_STANDARD;
    out->frame = in ? CLAMPI(in->frame, 0, BEAUTIFY_FRAME_COUNT - 1) : BEAUTIFY_FRAME_NONE;
    out->shadow = in ? in->shadow : true;
    out->round = in ? in->round : true;
}

bool bt_preset_is_alpha(int preset)
{
    int p = CLAMPI(preset, 0, BEAUTIFY_BG_COUNT - 1);
    return kBeautifyBg[p].alpha_bg;
}

void bt_render_checker(uint32_t *px, int stride, int w, int h, bool dark, int cell)
{
    uint32_t c_a = dark ? 0x262C37u : 0xF3F4F6u;
    uint32_t c_b = dark ? 0x1D222Bu : 0xE2E8F0u;
    if (cell < 3)
        cell = 3;
    for (int y = 0; y < h; y++) {
        uint32_t *row = px + (size_t)y * stride;
        int cy = y / cell;
        for (int x = 0; x < w; x++)
            row[x] = 0xFF000000u | ((((x / cell) + cy) & 1) ? c_b : c_a);
    }
}

void bt_render_bg(uint32_t *px, int stride, int w, int h, int preset)
{
    int p = CLAMPI(preset, 0, BEAUTIFY_BG_COUNT - 1);
    const BgSpec *bg = &kBeautifyBg[p];
    if (bg->alpha_bg) {
        for (int y = 0; y < h; y++)
            memset(px + (size_t)y * stride, 0, (size_t)w * 4u);
        return;
    }
    float br = (float)((bg->base >> 16) & 255u);
    float bgc = (float)((bg->base >> 8) & 255u);
    float bb = (float)(bg->base & 255u);
    float sr[3], sg[3], sb[3];
    for (int i = 0; i < 3; i++) {
        uint32_t c = bg->spot[i].rgb;
        sr[i] = (float)((c >> 16) & 255u);
        sg[i] = (float)((c >> 8) & 255u);
        sb[i] = (float)(c & 255u);
    }
    float inv_w = w > 1 ? 1.f / (float)(w - 1) : 0.f;
    float inv_h = h > 1 ? 1.f / (float)(h - 1) : 0.f;
    for (int y = 0; y < h; y++) {
        float v = (float)y * inv_h;
        float dy0 = v - bg->spot[0].y;
        float dy1 = v - bg->spot[1].y;
        float dy2 = v - bg->spot[2].y;
        float dy02 = dy0 * dy0 * bg->spot[0].inv_r2;
        float dy12 = dy1 * dy1 * bg->spot[1].inv_r2;
        float dy22 = dy2 * dy2 * bg->spot[2].inv_r2;
        const int8_t *bayer = kBayer4[y & 3];
        uint32_t *row = px + (size_t)y * stride;
        for (int x = 0; x < w; x++) {
            float u = (float)x * inv_w;
            float r = br, g = bgc, b = bb;
            float dx0 = u - bg->spot[0].x;
            float t0 = 1.f - (dx0 * dx0 * bg->spot[0].inv_r2 + dy02);
            if (t0 > 0.f) {
                t0 = t0 * t0 * (3.f - 2.f * t0);
                r += (sr[0] - r) * t0;
                g += (sg[0] - g) * t0;
                b += (sb[0] - b) * t0;
            }
            float dx1 = u - bg->spot[1].x;
            float t1 = 1.f - (dx1 * dx1 * bg->spot[1].inv_r2 + dy12);
            if (t1 > 0.f) {
                t1 = t1 * t1 * (3.f - 2.f * t1);
                r += (sr[1] - r) * t1;
                g += (sg[1] - g) * t1;
                b += (sb[1] - b) * t1;
            }
            float dx2 = u - bg->spot[2].x;
            float t2 = 1.f - (dx2 * dx2 * bg->spot[2].inv_r2 + dy22);
            if (t2 > 0.f) {
                t2 = t2 * t2 * (3.f - 2.f * t2);
                r += (sr[2] - r) * t2 * 0.72f;
                g += (sg[2] - g) * t2 * 0.72f;
                b += (sb[2] - b) * t2 * 0.72f;
            }
            int d = bayer[x & 3] >> 3;
            row[x] = 0xFF000000u |
                     ((uint32_t)bt_clamp_u8((int)(r + 0.5f) + d) << 16) |
                     ((uint32_t)bt_clamp_u8((int)(g + 0.5f) + d) << 8) |
                     bt_clamp_u8((int)(b + 0.5f) + d);
        }
    }
}

void beautify_render_swatch(uint32_t *px, int stride, int w, int h, int preset, bool dark)
{
    if (!px || w <= 0 || h <= 0 || stride < w)
        return;
    int p = CLAMPI(preset, 0, BEAUTIFY_BG_COUNT - 1);
    if (kBeautifyBg[p].alpha_bg)
        bt_render_checker(px, stride, w, h, dark, MAXI(4, MINI(w, h) / 6));
    else
        bt_render_bg(px, stride, w, h, p);
}

static void box_blur_h(const uint8_t *src, uint8_t *dst, int w, int h, int rad)
{
    if (rad <= 0 || w <= 1) {
        memcpy(dst, src, (size_t)w * (size_t)h);
        return;
    }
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
    if (rad <= 0 || h <= 1) {
        memcpy(dst, src, (size_t)w * (size_t)h);
        return;
    }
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

static void composite_shadow_mask(uint32_t *canvas, int stride, int cw, int ch,
                                  const uint8_t *mask, int mw, int mh, int scale,
                                  int max_alpha, uint32_t shadow_rgb, bool alpha_bg)
{
    uint32_t sr_c = alpha_bg ? 0u : ((shadow_rgb >> 16) & 255u);
    uint32_t sg_c = alpha_bg ? 0u : ((shadow_rgb >> 8) & 255u);
    uint32_t sb_c = alpha_bg ? 0u : (shadow_rgb & 255u);
    for (int y = 0; y < ch; y++) {
        uint32_t *drow = canvas + (size_t)y * stride;
        int ey = MINI(y, ch - 1 - y);
        int my0 = scale == 1 ? y : y / 2;
        int my1 = scale == 1 ? y : MINI(mh - 1, my0 + 1);
        int wy = scale == 1 ? 0 : (y & 1);
        const uint8_t *r0 = mask + (size_t)my0 * mw;
        const uint8_t *r1 = mask + (size_t)my1 * mw;
        for (int x = 0; x < cw; x++) {
            uint32_t val;
            if (scale == 1) {
                val = r0[x];
            } else {
                int mx0 = x / 2;
                int mx1 = MINI(mw - 1, mx0 + 1);
                int wx = x & 1;
                uint32_t top = wx ? (uint32_t)(r0[mx0] + r0[mx1]) >> 1 : r0[mx0];
                if (wy) {
                    uint32_t bot = wx ? (uint32_t)(r1[mx0] + r1[mx1]) >> 1 : r1[mx0];
                    val = (top + bot) >> 1;
                } else {
                    val = top;
                }
            }
            uint32_t sa = (val * (uint32_t)max_alpha + 127u) / 255u;
            if (!sa)
                continue;
            int e = MINI(ey, MINI(x, cw - 1 - x));
            if (e < 2)
                sa = (sa * (uint32_t)(e + 1)) / 3u;
            drow[x] = bt_over_pixel(drow[x], sr_c, sg_c, sb_c, sa);
        }
    }
}

void bt_shadow_box(uint32_t *canvas, int stride, int cw, int ch,
                   int bx, int by, int bw, int bh, float rad,
                   int blur_r, int max_alpha, uint32_t shadow_rgb, bool alpha_bg)
{
    if (cw <= 0 || ch <= 0 || bw <= 0 || bh <= 0 || max_alpha <= 0)
        return;
    int scale = (cw > 1100 || ch > 1100) && blur_r >= 4 ? 2 : 1;
    int mw = (cw + scale - 1) / scale;
    int mh = (ch + scale - 1) / scale;
    int br = MAXI(1, blur_r / scale);
    float inv_s = 1.f / (float)scale;
    float sbx = (float)bx * inv_s, sby = (float)by * inv_s;
    float sbw = (float)bw * inv_s, sbh = (float)bh * inv_s;
    float srad = rad * inv_s;
    size_t npx = (size_t)mw * (size_t)mh;
    uint8_t *a = mem_alloc(npx);
    uint8_t *b = mem_alloc(npx);
    uint16_t *col = mem_alloc((size_t)mw * sizeof *col);
    if (!a || !b || !col) {
        mem_free(a);
        mem_free(b);
        mem_free(col);
        return;
    }
    memset(a, 0, npx);
    int irad = (int)(srad + 1.f);
    float cx = sbx + sbw * 0.5f, cy = sby + sbh * 0.5f;
    float hx = sbw * 0.5f, hy = sbh * 0.5f;
    int y0 = MAXI(0, (int)sby - 1), y1 = MINI(mh, (int)(sby + sbh) + 2);
    int x0 = MAXI(0, (int)sbx - 1), x1 = MINI(mw, (int)(sbx + sbw) + 2);
    int ibx = MAXI(0, (int)sbx), ibx1 = MINI(mw, (int)(sbx + sbw));
    for (int y = y0; y < y1; y++) {
        uint8_t *row = a + (size_t)y * mw;
        if (y >= (int)sby + irad && y < (int)(sby + sbh) - irad && ibx1 > ibx && sbx >= 0.f && sbx + sbw <= (float)mw) {
            memset(row + ibx, 255, (size_t)(ibx1 - ibx));
            continue;
        }
        for (int x = x0; x < x1; x++) {
            float d = bt_sdf_rbox((float)x + 0.5f, (float)y + 0.5f, cx, cy, hx, hy, srad);
            float cov = bt_clampf(0.5f - d, 0.f, 1.f);
            row[x] = (uint8_t)(cov * 255.f + 0.5f);
        }
    }
    for (int pass = 0; pass < 3; pass++) {
        box_blur_h(a, b, mw, mh, br);
        box_blur_v(b, a, mw, mh, br, col);
    }
    composite_shadow_mask(canvas, stride, cw, ch, a, mw, mh, scale, max_alpha, shadow_rgb, alpha_bg);
    mem_free(a);
    mem_free(b);
    mem_free(col);
}

void bt_shadow_ellipse(uint32_t *canvas, int stride, int cw, int ch,
                       float cx, float cy, float rx, float ry,
                       int max_alpha, uint32_t shadow_rgb, bool alpha_bg)
{
    if (cw <= 0 || ch <= 0 || rx <= 0.5f || ry <= 0.5f || max_alpha <= 0)
        return;
    uint32_t sr = alpha_bg ? 0u : ((shadow_rgb >> 16) & 255u);
    uint32_t sg = alpha_bg ? 0u : ((shadow_rgb >> 8) & 255u);
    uint32_t sb = alpha_bg ? 0u : (shadow_rgb & 255u);
    float inv_rx2 = 1.f / (rx * rx);
    float inv_ry2 = 1.f / (ry * ry);
    int y0 = MAXI(0, (int)(cy - ry - 1.f));
    int y1 = MINI(ch, (int)(cy + ry + 2.f));
    int x0 = MAXI(0, (int)(cx - rx - 1.f));
    int x1 = MINI(cw, (int)(cx + rx + 2.f));
    for (int y = y0; y < y1; y++) {
        float dy = (float)y + 0.5f - cy;
        float dy2 = dy * dy * inv_ry2;
        if (dy2 >= 1.f)
            continue;
        int ey = MINI(y, ch - 1 - y);
        uint32_t *drow = canvas + (size_t)y * stride;
        for (int x = x0; x < x1; x++) {
            float dx = (float)x + 0.5f - cx;
            float d2 = dx * dx * inv_rx2 + dy2;
            if (d2 >= 1.f)
                continue;
            float t = 1.f - d2;
            float fall = t * t * t;
            uint32_t sa = (uint32_t)(fall * (float)max_alpha + 0.5f);
            if (!sa)
                continue;
            int e = MINI(ey, MINI(x, cw - 1 - x));
            if (e < 2)
                sa = (sa * (uint32_t)(e + 1)) / 3u;
            drow[x] = bt_over_pixel(drow[x], sr, sg, sb, sa);
        }
    }
}

void bt_shadow_dual(uint32_t *canvas, int stride, int cw, int ch,
                    int bx, int by, int bw, int bh, float rad,
                    int pad, int preset)
{
    bool alpha_bg = bt_preset_is_alpha(preset);
    bool light_bg = preset == BEAUTIFY_BG_WHITE || preset == BEAUTIFY_BG_MIST;
    uint32_t rgb = 0x0A101Eu;
    int r_amb = CLAMPI(pad / 3, 4, 32);
    int dy_amb = CLAMPI(pad / 4, 3, 22);
    int a_amb = light_bg ? 58 : preset == BEAUTIFY_BG_SLATE || preset == BEAUTIFY_BG_AURORA ? 128 : 96;
    bt_shadow_box(canvas, stride, cw, ch, bx, by + dy_amb, bw, bh, rad, r_amb, a_amb, rgb, alpha_bg);

    int r_cnt = CLAMPI(pad / 14, 2, 6);
    int dy_cnt = CLAMPI(pad / 14, 1, 5);
    int a_cnt = light_bg ? 48 : 82;
    bt_shadow_box(canvas, stride, cw, ch, bx, by + dy_cnt, bw, bh, rad, r_cnt, a_cnt, rgb, alpha_bg);
}

bool beautify_apply(const uint32_t *px, int stride, int w, int h, const BeautifyPrefs *prefs_in,
                    Img *out, bool *has_alpha)
{
    if (!px || !out || w <= 0 || h <= 0 || stride < w)
        return false;
    BeautifyPrefs prefs;
    bt_sanitize_prefs(prefs_in, &prefs);
    BtLayout lay;
    if (!bt_frame_layout(w, h, &prefs, -1, &lay))
        return false;
    if (!img_create(out, lay.ow, lay.oh))
        return false;
    bt_render_bg(out->px, lay.ow, lay.ow, lay.oh, prefs.preset);
    if (prefs.shadow)
        bt_frame_draw_shadow(out->px, lay.ow, &lay, &prefs);
    bt_frame_draw(out->px, lay.ow, &lay, px, stride, &prefs);
    if (has_alpha)
        *has_alpha = bt_preset_is_alpha(prefs.preset);
    return true;
}

static void build_mock_shot(uint32_t *buf, int mw, int mh, bool dark)
{
    uint32_t bg = dark ? 0x161B24u : 0xFFFFFFu;
    uint32_t side = dark ? 0x1B212Du : 0xF5F7FAu;
    uint32_t sep = dark ? 0x293242u : 0xE5E9F0u;
    uint32_t pill = dark ? 0x273142u : 0xEBF1F6u;
    uint32_t c_kw = dark ? 0x4ADE80u : 0x15AC70u;
    uint32_t c_fn = dark ? 0x60A5FAu : 0x2563EBu;
    uint32_t c_str = dark ? 0xFCD34Du : 0xD97706u;
    uint32_t c_dim = dark ? 0x526076u : 0x94A3B8u;
    uint32_t c_txt = dark ? 0xCBD5E1u : 0x334155u;

    for (int i = 0; i < mw * mh; i++)
        buf[i] = 0xFF000000u | bg;

    int sb = mw * 29 / 100;
    for (int y = 0; y < mh; y++) {
        uint32_t *row = buf + (size_t)y * mw;
        for (int x = 0; x < sb; x++)
            row[x] = 0xFF000000u | side;
        if (sb < mw)
            row[sb] = 0xFF000000u | sep;
    }

    int pad_x = MAXI(6, sb / 6);
    int bar_h = MAXI(5, mh / 16);
    bt_fill_rrect(buf, mw, mw, mh, pad_x, mh * 14 / 100, sb - pad_x * 2, bar_h + 4, 3.f, pill, 255);
    bt_fill_rrect(buf, mw, mw, mh, pad_x + 4, mh * 14 / 100 + 3, (sb - pad_x * 2) * 65 / 100, bar_h - 2, 2.f, c_txt, 220);
    bt_fill_rrect(buf, mw, mw, mh, pad_x, mh * 33 / 100, (sb - pad_x * 2) * 78 / 100, bar_h - 1, 2.f, c_dim, 160);
    bt_fill_rrect(buf, mw, mw, mh, pad_x, mh * 46 / 100, (sb - pad_x * 2) * 60 / 100, bar_h - 1, 2.f, c_dim, 130);
    bt_fill_rrect(buf, mw, mw, mh, pad_x, mh * 59 / 100, (sb - pad_x * 2) * 70 / 100, bar_h - 1, 2.f, c_dim, 110);

    int cx = sb + MAXI(8, mw / 18);
    int cw = mw - cx - MAXI(8, mw / 18);
    int lh = MAXI(4, mh / 17);
    int ry = mh * 16 / 100;
    int gap = MAXI(6, mh / 9);
    bt_fill_rrect(buf, mw, mw, mh, cx, ry, cw * 22 / 100, lh, lh * 0.5f, c_kw, 240);
    bt_fill_rrect(buf, mw, mw, mh, cx + cw * 26 / 100, ry, cw * 34 / 100, lh, lh * 0.5f, c_fn, 235);
    ry += gap;
    bt_fill_rrect(buf, mw, mw, mh, cx + cw * 8 / 100, ry, cw * 30 / 100, lh, lh * 0.5f, c_txt, 210);
    bt_fill_rrect(buf, mw, mw, mh, cx + cw * 42 / 100, ry, cw * 34 / 100, lh, lh * 0.5f, c_str, 230);
    ry += gap;
    bt_fill_rrect(buf, mw, mw, mh, cx + cw * 8 / 100, ry, cw * 52 / 100, lh, lh * 0.5f, c_dim, 190);
    ry += gap;
    bt_fill_rrect(buf, mw, mw, mh, cx + cw * 8 / 100, ry, cw * 24 / 100, lh, lh * 0.5f, c_fn, 220);
    bt_fill_rrect(buf, mw, mw, mh, cx + cw * 36 / 100, ry, cw * 40 / 100, lh, lh * 0.5f, c_str, 210);
    ry += gap;
    bt_fill_rrect(buf, mw, mw, mh, cx, ry, cw * 16 / 100, lh, lh * 0.5f, c_kw, 215);

    int st_y = mh - MAXI(10, mh / 10);
    bt_fill_circle(buf, mw, mw, mh, (float)cx + 3.f, (float)st_y, 2.6f, c_kw, 255);
    bt_fill_rrect(buf, mw, mw, mh, cx + 10, st_y - lh / 2, cw * 28 / 100, MAXI(3, lh - 1), 1.5f, c_dim, 190);
}

void beautify_render_preview(uint32_t *px, int stride, int w, int h, const BeautifyPrefs *prefs_in, bool dark)
{
    if (!px || w < 16 || h < 16 || stride < w)
        return;
    BeautifyPrefs prefs;
    bt_sanitize_prefs(prefs_in, &prefs);
    if (bt_preset_is_alpha(prefs.preset))
        bt_render_checker(px, stride, w, h, dark, MAXI(6, h / 16));
    else
        bt_render_bg(px, stride, w, h, prefs.preset);

    int pad_y = prefs.padding == BEAUTIFY_PAD_COMPACT ? MAXI(6, h * 7 / 100)
              : prefs.padding == BEAUTIFY_PAD_WIDE    ? MAXI(14, h * 20 / 100)
                                                      : MAXI(10, h * 13 / 100);
    int avail_h = MAXI(20, h - pad_y * 2);
    int avail_w = MAXI(32, w - pad_y * 2);
    bool is_mbp = prefs.frame == BEAUTIFY_FRAME_MBP_BLACK || prefs.frame == BEAUTIFY_FRAME_MBP_SILVER;
    bool has_bar = prefs.frame == BEAUTIFY_FRAME_MACOS || prefs.frame == BEAUTIFY_FRAME_BROWSER;
    int mh = avail_h - (is_mbp ? MAXI(18, avail_h * 26 / 100) : has_bar ? MAXI(12, avail_h * 18 / 100) : 0);
    if (prefs.frame == BEAUTIFY_FRAME_GLASS)
        mh -= MAXI(8, avail_h * 12 / 100);
    else if (prefs.frame == BEAUTIFY_FRAME_STACK)
        mh -= MAXI(8, avail_h * 12 / 100);
    mh = CLAMPI(mh, 20, h - 8);
    int mw = CLAMPI(mh * 175 / 100, 32, is_mbp ? avail_w * 78 / 100 : avail_w * 88 / 100);
    if (mw * 100 / 175 < mh)
        mh = MAXI(20, mw * 100 / 175);

    uint32_t *mock = mem_alloc((size_t)mw * (size_t)mh * 4u);
    if (!mock)
        return;
    bool mock_dark = is_mbp ? true : dark;
    build_mock_shot(mock, mw, mh, mock_dark);

    BtLayout lay;
    if (bt_frame_layout(mw, mh, &prefs, pad_y, &lay)) {
        int ox = (w - lay.ow) / 2;
        int oy = MAXI(2, (h - lay.oh) / 2 - MAXI(4, h / 20));
        lay.sx += ox; lay.sy += oy;
        lay.fx += ox; lay.fy += oy;
        lay.base_x += ox; lay.base_y += oy;
        lay.ow = w; lay.oh = h;
        if (prefs.shadow)
            bt_frame_draw_shadow(px, stride, &lay, &prefs);
        bt_frame_draw(px, stride, &lay, mock, mw, &prefs);
    }
    mem_free(mock);
}
