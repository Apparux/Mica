/* Frame geometry and renderers for screenshot beautification (glass, macOS, browser, stack, MacBook Pro). */
#include "image/beautify_internal.h"

static bool top_is_dark(const uint32_t *src, int stride, int sw, int sh, uint32_t *avg_top)
{
    int rows = MINI(3, sh);
    int step = MAXI(1, sw / 32);
    uint64_t sr = 0, sg = 0, sb = 0, cnt = 0;
    for (int y = 0; y < rows; y++) {
        const uint32_t *row = src + (size_t)y * stride;
        for (int x = 0; x < sw; x += step) {
            uint32_t p = row[x];
            sr += (p >> 16) & 255u;
            sg += (p >> 8) & 255u;
            sb += p & 255u;
            cnt++;
        }
    }
    if (!cnt) {
        if (avg_top)
            *avg_top = 0x1E222Au;
        return true;
    }
    uint32_t r = (uint32_t)(sr / cnt), g = (uint32_t)(sg / cnt), b = (uint32_t)(sb / cnt);
    if (avg_top)
        *avg_top = (r << 16) | (g << 8) | b;
    return (r * 299u + g * 587u + b * 114u) < 128000u;
}

static inline float rbox_top_bot(float px, float py, float cx, float cy, float hx, float hy,
                                 float rad_top, float rad_bot)
{
    float rad = py < cy ? rad_top : rad_bot;
    return bt_sdf_rbox(px, py, cx, cy, hx, hy, rad);
}

void bt_draw_card(uint32_t *canvas, int cstride, int cw, int ch,
                  const uint32_t *src, int sstride, int sw, int sh,
                  int ox, int oy, float rad_top, float rad_bot, bool border)
{
    float max_r = (float)MINI(sw, sh) * 0.5f;
    if (rad_top > max_r) rad_top = max_r;
    if (rad_bot > max_r) rad_bot = max_r;
    int irad = (int)(MAXI(rad_top, rad_bot) + 2.f);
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
        if (mid_y && border && ox >= 0 && ox + sw <= cw) {
            uint32_t sl = srow[0], sr_p = srow[sw - 1];
            drow[ox] = bt_over_pixel(drow[ox],
                                     (((sl >> 16) & 255u) * 230u + 255u * 25u) / 255u,
                                     (((sl >> 8) & 255u) * 230u + 255u * 25u) / 255u,
                                     ((sl & 255u) * 230u + 255u * 25u) / 255u, 255u);
            for (int x = ox + 1; x < ox + sw - 1; x++)
                drow[x] = 0xFF000000u | (srow[x - ox] & 0xFFFFFFu);
            if (sw > 1)
                drow[ox + sw - 1] = bt_over_pixel(drow[ox + sw - 1],
                                                  (((sr_p >> 16) & 255u) * 230u + 255u * 25u) / 255u,
                                                  (((sr_p >> 8) & 255u) * 230u + 255u * 25u) / 255u,
                                                  ((sr_p & 255u) * 230u + 255u * 25u) / 255u, 255u);
            continue;
        }
        for (int x = x0; x < x1; x++) {
            int sx = CLAMPI(x - ox, 0, sw - 1);
            float d = rbox_top_bot((float)x + 0.5f, (float)y + 0.5f, cx, cy, hx, hy, rad_top, rad_bot);
            float covf = bt_clampf(0.5f - d, 0.f, 1.f);
            if (covf <= 0.f)
                continue;
            uint32_t cov = (uint32_t)(covf * 255.f + 0.5f);
            uint32_t p = srow[sx];
            uint32_t sr = (p >> 16) & 255u, sg = (p >> 8) & 255u, sb = p & 255u;
            if (border && d >= -1.25f) {
                float rim = (float)(y - oy) < (float)sh * 0.25f ? 0.20f : 0.10f;
                uint32_t wa = (uint32_t)(rim * 255.f);
                sr = (sr * (255u - wa) + 255u * wa) / 255u;
                sg = (sg * (255u - wa) + 255u * wa) / 255u;
                sb = (sb * (255u - wa) + 255u * wa) / 255u;
            }
            drow[x] = bt_over_pixel(drow[x], sr, sg, sb, cov);
        }
    }
}

bool bt_frame_layout(int sw, int sh, const BeautifyPrefs *prefs, int pad_override, BtLayout *lay)
{
    memset(lay, 0, sizeof *lay);
    int short_side = MINI(sw, sh);
    int pad = pad_override >= 0 ? pad_override
            : prefs->padding == BEAUTIFY_PAD_COMPACT ? CLAMPI((short_side * 7) / 100, 14, 52)
            : prefs->padding == BEAUTIFY_PAD_WIDE    ? CLAMPI((short_side * 17) / 100, 42, 136)
                                                     : CLAMPI((short_side * 11) / 100, 26, 88);
    if (pad < 4)
        pad = 4;
    lay->sw = sw;
    lay->sh = sh;
    lay->pad = pad;

    int fr = prefs->frame;
    float base_rad = prefs->round ? (float)CLAMPI(short_side / 24, 6, 20) : 0.f;
    if (base_rad > (float)short_side * 0.45f)
        base_rad = (float)short_side * 0.45f;

    if (fr == BEAUTIFY_FRAME_GLASS) {
        int g = CLAMPI(short_side / 36, 4, 22);
        lay->fw = sw + g * 2;
        lay->fh = sh + g * 2;
        lay->rad = prefs->round ? base_rad + (float)g * 0.45f : 0.f;
        lay->inner_rad = prefs->round ? base_rad : 0.f;
        lay->ow = lay->fw + pad * 2;
        lay->oh = lay->fh + pad * 2;
        lay->fx = pad;
        lay->fy = pad;
        lay->sx = pad + g;
        lay->sy = pad + g;
    } else if (fr == BEAUTIFY_FRAME_MACOS || fr == BEAUTIFY_FRAME_BROWSER) {
        int tb = fr == BEAUTIFY_FRAME_BROWSER ? CLAMPI(short_side / 12, 16, 52)
                                              : CLAMPI(short_side / 15, 13, 42);
        lay->bar_h = tb;
        lay->fw = sw;
        lay->fh = sh + tb;
        lay->rad = prefs->round ? base_rad : 0.f;
        lay->inner_rad = lay->rad;
        lay->ow = lay->fw + pad * 2;
        lay->oh = lay->fh + pad * 2;
        lay->fx = pad;
        lay->fy = pad;
        lay->sx = pad;
        lay->sy = pad + tb;
    } else if (fr == BEAUTIFY_FRAME_STACK) {
        int step = CLAMPI(short_side / 26, 4, 22);
        lay->stack_step = step;
        lay->fw = sw;
        lay->fh = sh;
        lay->rad = prefs->round ? base_rad : 0.f;
        lay->inner_rad = lay->rad;
        lay->ow = sw + pad * 2;
        lay->oh = sh + step * 2 + pad * 2;
        lay->fx = pad;
        lay->fy = pad + step * 2;
        lay->sx = pad;
        lay->sy = pad + step * 2;
    } else if (fr == BEAUTIFY_FRAME_MBP_BLACK || fr == BEAUTIFY_FRAME_MBP_SILVER) {
        /* Proportions matched 1:1 to Stitch MacBook Pro Frame Studio Study (lid 83.3% / base 100%). */
        int bez_x = CLAMPI(sw / 72, 4, 24);
        int bez_bot = MAXI(bez_x + 3, bez_x * 19 / 10);
        int safe_h = CLAMPI(bez_x * 12 / 10, 5, 32);
        int rim = CLAMPI(sw / 280, 2, 10);
        int gasket = CLAMPI(rim / 3, 1, 3);
        int hinge_h = CLAMPI(sw / 320, 2, 9);
        int lid_w = sw + (bez_x + gasket + rim) * 2;
        int lid_h = sh + safe_h + bez_x + bez_bot + (gasket + rim) * 2;
        int base_w = (lid_w * 120) / 100;
        int wing = (base_w - lid_w) / 2;
        int base_h = CLAMPI(base_w / 32, 7, 56);
        int deck_h = MAXI(4, (base_h * 56) / 100);
        int under_h = MAXI(3, base_h - deck_h);
        int foot_h = CLAMPI(under_h / 3, 1, 7);
        int pad_x = pad_override >= 0 ? pad_override
                  : prefs->padding == BEAUTIFY_PAD_COMPACT ? MAXI(pad, base_w * 6 / 100)
                  : prefs->padding == BEAUTIFY_PAD_WIDE    ? MAXI(pad, base_w * 15 / 100)
                                                           : MAXI(pad, base_w * 10 / 100);
        int pad_t = pad_override >= 0 ? pad_override : MAXI(pad, pad_x * 86 / 100);
        int pad_b = pad_override >= 0 ? pad_override : MAXI(pad, pad_x * 108 / 100);
        lay->pad = pad_x;
        lay->rim = rim;
        lay->gasket = gasket;
        lay->bez_x = bez_x;
        lay->hinge_h = hinge_h;
        lay->bar_h = safe_h;
        lay->fw = lid_w;
        lay->fh = lid_h;
        lay->base_w = base_w;
        lay->base_h = base_h;
        lay->deck_h = deck_h;
        lay->under_h = under_h;
        lay->foot_h = foot_h;
        lay->rad = (float)CLAMPI(bez_x + gasket + rim, 7, 36);
        lay->inner_rad = (float)CLAMPI(bez_x / 2, 2, 12);
        lay->ow = base_w + pad_x * 2;
        lay->oh = lid_h + hinge_h + base_h + foot_h + pad_t + pad_b;
        lay->fx = pad_x + wing;
        lay->fy = pad_t;
        lay->sx = lay->fx + rim + gasket + bez_x;
        lay->sy = lay->fy + rim + gasket + bez_x + safe_h;
        lay->base_x = pad_x;
        lay->base_y = lay->fy + lid_h + hinge_h;
    } else {
        lay->fw = sw;
        lay->fh = sh;
        lay->rad = base_rad;
        lay->inner_rad = base_rad;
        lay->ow = sw + pad * 2;
        lay->oh = sh + pad * 2;
        lay->fx = pad;
        lay->fy = pad;
        lay->sx = pad;
        lay->sy = pad;
    }

    if (pad_override < 0 && (lay->ow > 16384 || lay->oh > 16384))
        return false;
    return true;
}

void bt_frame_draw_shadow(uint32_t *canvas, int stride, const BtLayout *lay, const BeautifyPrefs *prefs)
{
    int cw = lay->ow, ch = lay->oh;
    if (prefs->frame == BEAUTIFY_FRAME_MBP_BLACK || prefs->frame == BEAUTIFY_FRAME_MBP_SILVER) {
        bool alpha_bg = bt_preset_is_alpha(prefs->preset);
        bool light_bg = prefs->preset == BEAUTIFY_BG_WHITE || prefs->preset == BEAUTIFY_BG_MIST;
        uint32_t rgb = 0x050810u;
        /* Tier 1: Soft wide ambient shadow behind the lid. */
        int r_amb = CLAMPI(lay->pad / 2, 5, 42);
        int dy_amb = CLAMPI(lay->pad / 4, 2, 26);
        bt_shadow_box(canvas, stride, cw, ch, lay->fx, lay->fy + dy_amb,
                      lay->fw, lay->fh, lay->rad, r_amb, light_bg ? 52 : 104, rgb, alpha_bg);
        /* Tier 3: Wide silky horizontal elliptical tabletop floor shadow. */
        float fcx = (float)lay->base_x + (float)lay->base_w * 0.5f;
        float foot_bot = (float)(lay->base_y + lay->base_h + lay->foot_h);
        float floor_ry = bt_clampf((float)lay->base_h * 0.65f, 8.f, 44.f);
        bt_shadow_ellipse(canvas, stride, cw, ch, fcx, foot_bot + floor_ry * 0.16f,
                          (float)lay->base_w * 0.55f, floor_ry,
                          light_bg ? 68 : 118, rgb, alpha_bg);
        /* Tier 2: Tight crisp contact occlusion seam directly beneath base & rubber feet. */
        float cnt_ry = bt_clampf((float)lay->foot_h * 1.4f, 2.5f, 8.f);
        bt_shadow_ellipse(canvas, stride, cw, ch, fcx, foot_bot - 0.5f,
                          (float)lay->base_w * 0.46f, cnt_ry,
                          light_bg ? 120 : 178, 0x000000u, alpha_bg);
        return;
    }
    bt_shadow_dual(canvas, stride, cw, ch, lay->fx, lay->fy, lay->fw, lay->fh, lay->rad, lay->pad, prefs->preset);
}

static void draw_traffic_lights(uint32_t *canvas, int stride, int cw, int ch, int x0, int y_mid, float r)
{
    static const uint32_t kCols[3] = {0xFF5F56u, 0xFFBD2Eu, 0x27C93Fu};
    static const uint32_t kRims[3] = {0xE0443Eu, 0xDEA123u, 0x1AAB29u};
    float gap = r * 3.15f;
    for (int i = 0; i < 3; i++) {
        float cx = (float)x0 + r + (float)i * gap;
        bt_fill_circle(canvas, stride, cw, ch, cx, (float)y_mid, r + 0.45f, kRims[i], 210);
        bt_fill_circle(canvas, stride, cw, ch, cx, (float)y_mid, r, kCols[i], 255);
    }
}

static void draw_window_bar(uint32_t *canvas, int stride, const BtLayout *lay,
                            const uint32_t *src, int sstride, bool browser)
{
    uint32_t avg_top = 0;
    bool dark = top_is_dark(src, sstride, lay->sw, lay->sh, &avg_top);
    uint32_t c_top = dark ? 0x2B303Au : 0xF9FAFCu;
    uint32_t c_bot = dark ? 0x1F242Du : 0xECEFF4u;
    uint32_t sep_c = dark ? 0x0F1218u : 0xD6DBE3u;
    float cx = (float)lay->fx + (float)lay->fw * 0.5f;
    float cy = (float)lay->fy + (float)lay->fh * 0.5f;
    float hx = (float)lay->fw * 0.5f, hy = (float)lay->fh * 0.5f;
    int y_end = MINI(lay->oh, lay->fy + lay->bar_h);
    for (int y = MAXI(0, lay->fy - 1); y < y_end; y++) {
        float t = lay->bar_h > 1 ? bt_clampf((float)(y - lay->fy) / (float)(lay->bar_h - 1), 0.f, 1.f) : 0.f;
        uint32_t rgb = bt_blend_rgb(c_top, c_bot, (uint32_t)(t * 255.f + 0.5f));
        if (y == lay->fy + lay->bar_h - 1)
            rgb = sep_c;
        uint32_t sr = (rgb >> 16) & 255u, sg = (rgb >> 8) & 255u, sb = rgb & 255u;
        uint32_t *drow = canvas + (size_t)y * stride;
        for (int x = MAXI(0, lay->fx - 1); x < MINI(lay->ow, lay->fx + lay->fw + 1); x++) {
            float d = bt_sdf_rbox((float)x + 0.5f, (float)y + 0.5f, cx, cy, hx, hy, lay->rad);
            float cov = bt_clampf(0.5f - d, 0.f, 1.f);
            if (cov <= 0.f)
                continue;
            uint32_t r = sr, g = sg, b = sb;
            if (y == lay->fy && d >= -1.5f) {
                uint32_t hi = dark ? 42u : 180u;
                r = (r * (255u - hi) + 255u * hi) / 255u;
                g = (g * (255u - hi) + 255u * hi) / 255u;
                b = (b * (255u - hi) + 255u * hi) / 255u;
            }
            drow[x] = bt_over_pixel(drow[x], r, g, b, (uint32_t)(cov * 255.f + 0.5f));
        }
    }

    float dot_r = bt_clampf((float)lay->bar_h * (browser ? 0.145f : 0.175f), 2.1f, 6.2f);
    int dot_x = lay->fx + MAXI(7, lay->bar_h * 42 / 100);
    int y_mid = lay->fy + lay->bar_h / 2;
    draw_traffic_lights(canvas, stride, lay->ow, lay->oh, dot_x, y_mid, dot_r);

    if (browser) {
        int pill_w = CLAMPI(lay->fw * 46 / 100, 40, 420);
        int pill_h = MAXI(7, lay->bar_h * 56 / 100);
        int px = lay->fx + (lay->fw - pill_w) / 2;
        int py = lay->fy + (lay->bar_h - pill_h) / 2;
        uint32_t well_bg = dark ? 0x161A22u : 0xFFFFFFu;
        uint32_t well_bd = dark ? 0x353C49u : 0xD3DAE4u;
        bt_fill_rrect(canvas, stride, lay->ow, lay->oh, px - 1, py - 1, pill_w + 2, pill_h + 2,
                      (float)(pill_h + 2) * 0.5f, well_bd, 210);
        bt_fill_rrect(canvas, stride, lay->ow, lay->oh, px, py, pill_w, pill_h,
                      (float)pill_h * 0.5f, well_bg, 255);
        int bar_w = CLAMPI(pill_w * 42 / 100, 14, 150);
        int bar_h = MAXI(2, pill_h / 5);
        bt_fill_rrect(canvas, stride, lay->ow, lay->oh,
                      px + (pill_w - bar_w) / 2, py + (pill_h - bar_h) / 2, bar_w, bar_h,
                      (float)bar_h * 0.5f, dark ? 0x64748Bu : 0x94A3B8u, 165);
    }
    bt_draw_card(canvas, stride, lay->ow, lay->oh, src, sstride, lay->sw, lay->sh,
                 lay->sx, lay->sy, 0.f, lay->inner_rad, false);
}

static void draw_glass_frame(uint32_t *canvas, int stride, const BtLayout *lay,
                             const uint32_t *src, int sstride, const BeautifyPrefs *prefs)
{
    bool alpha_bg = bt_preset_is_alpha(prefs->preset);
    bool dark_bg = prefs->preset == BEAUTIFY_BG_SLATE || prefs->preset == BEAUTIFY_BG_AURORA;
    uint32_t tint = dark_bg ? 0xDCE8FFu : 0xFFFFFFu;
    uint32_t fill_a = alpha_bg ? 115u : dark_bg ? 48u : 92u;
    float cx = (float)lay->fx + (float)lay->fw * 0.5f;
    float cy = (float)lay->fy + (float)lay->fh * 0.5f;
    float hx = (float)lay->fw * 0.5f, hy = (float)lay->fh * 0.5f;
    float icx = (float)lay->sx + (float)lay->sw * 0.5f;
    float icy = (float)lay->sy + (float)lay->sh * 0.5f;
    float ihx = (float)lay->sw * 0.5f, ihy = (float)lay->sh * 0.5f;

    int y0 = MAXI(0, lay->fy - 1), y1 = MINI(lay->oh, lay->fy + lay->fh + 1);
    int x0 = MAXI(0, lay->fx - 1), x1 = MINI(lay->ow, lay->fx + lay->fw + 1);
    uint32_t tr = (tint >> 16) & 255u, tg = (tint >> 8) & 255u, tb = tint & 255u;
    for (int y = y0; y < y1; y++) {
        uint32_t *drow = canvas + (size_t)y * stride;
        bool top_half = (float)(y - lay->fy) < (float)lay->fh * 0.35f;
        for (int x = x0; x < x1; x++) {
            float d_out = bt_sdf_rbox((float)x + 0.5f, (float)y + 0.5f, cx, cy, hx, hy, lay->rad);
            float c_out = bt_clampf(0.5f - d_out, 0.f, 1.f);
            if (c_out <= 0.f)
                continue;
            float d_in = bt_sdf_rbox((float)x + 0.5f, (float)y + 0.5f, icx, icy, ihx, ihy, lay->inner_rad);
            if (d_in < -1.f)
                continue;
            uint32_t a = (uint32_t)(c_out * (float)fill_a + 0.5f);
            if (d_out >= -1.6f)
                a = (uint32_t)(c_out * (top_half ? 195.f : 120.f) + 0.5f);
            else if (d_in >= -0.8f && d_in <= 0.8f)
                a = (uint32_t)(c_out * 145.f + 0.5f);
            drow[x] = bt_over_pixel(drow[x], tr, tg, tb, a);
        }
    }
    bt_draw_card(canvas, stride, lay->ow, lay->oh, src, sstride, lay->sw, lay->sh,
                 lay->sx, lay->sy, lay->inner_rad, lay->inner_rad, true);
}

static void draw_stack_frame(uint32_t *canvas, int stride, const BtLayout *lay,
                             const uint32_t *src, int sstride, const BeautifyPrefs *prefs)
{
    bool dark_bg = prefs->preset == BEAUTIFY_BG_SLATE || prefs->preset == BEAUTIFY_BG_AURORA;
    int step = lay->stack_step;
    int w2 = lay->sw * 86 / 100;
    int x2 = lay->fx + (lay->sw - w2) / 2;
    int y2 = lay->fy - step * 2;
    int h2 = MAXI(12, step * 2 + (int)lay->rad + 8);
    bt_fill_rrect(canvas, stride, lay->ow, lay->oh, x2 - 1, y2 - 1, w2 + 2, h2 + 2, lay->rad + 1.f,
                  dark_bg ? 0x64748Bu : 0xFFFFFFu, dark_bg ? 60 : 125);
    bt_fill_rrect(canvas, stride, lay->ow, lay->oh, x2, y2, w2, h2, lay->rad,
                  dark_bg ? 0x334155u : 0xFFFFFFu, dark_bg ? 115 : 105);

    int w1 = lay->sw * 93 / 100;
    int x1 = lay->fx + (lay->sw - w1) / 2;
    int y1 = lay->fy - step;
    int h1 = MAXI(12, step + (int)lay->rad + 8);
    bt_fill_rrect(canvas, stride, lay->ow, lay->oh, x1 - 1, y1 - 1, w1 + 2, h1 + 2, lay->rad + 1.f,
                  dark_bg ? 0x94A3B8u : 0xFFFFFFu, dark_bg ? 82 : 170);
    bt_fill_rrect(canvas, stride, lay->ow, lay->oh, x1, y1, w1, h1, lay->rad,
                  dark_bg ? 0x263042u : 0xFFFFFFu, dark_bg ? 175 : 165);

    bt_draw_card(canvas, stride, lay->ow, lay->oh, src, sstride, lay->sw, lay->sh,
                 lay->sx, lay->sy, lay->inner_rad, lay->inner_rad, true);
}

typedef struct {
    float pos;
    uint32_t rgb;
} ColorStop;

static uint32_t sample_stops(const ColorStop *st, int n, float t)
{
    t = bt_clampf(t, 0.f, 1.f);
    if (t <= st[0].pos)
        return 0xFF000000u | st[0].rgb;
    for (int i = 1; i < n; i++) {
        if (t <= st[i].pos) {
            float span = st[i].pos - st[i - 1].pos;
            float f = span > 0.f ? (t - st[i - 1].pos) / span : 0.f;
            return bt_blend_rgb(st[i - 1].rgb, st[i].rgb, (uint32_t)(f * 255.f + 0.5f));
        }
    }
    return 0xFF000000u | st[n - 1].rgb;
}

static void draw_mbp_frame(uint32_t *canvas, int stride, const BtLayout *lay,
                           const uint32_t *src, int sstride, bool silver)
{
    /* Exact color stops ported 1:1 from Stitch MacBook Pro Frame Studio Study. */
    static const ColorStop kLidSilver[] = {
        {0.00f, 0x9EA5B0u}, {0.10f, 0xDCE1E8u}, {0.32f, 0xF4F6F9u}, {0.50f, 0xFFFFFFu},
        {0.68f, 0xF4F6F9u}, {0.90f, 0xDCE1E8u}, {1.00f, 0x9EA5B0u},
    };
    static const ColorStop kLidBlack[] = {
        {0.00f, 0x17191Eu}, {0.12f, 0x343842u}, {0.34f, 0x474D59u}, {0.50f, 0x575E6Cu},
        {0.66f, 0x474D59u}, {0.88f, 0x343842u}, {1.00f, 0x17191Eu},
    };
    static const ColorStop kDeckSilver[] = {
        {0.000f, 0x7B828Du}, {0.035f, 0xE8ECF2u}, {0.090f, 0xC5CBD4u}, {0.200f, 0xB1B8C3u},
        {0.380f, 0xE4E8EEu}, {0.500f, 0xF3F5F8u}, {0.620f, 0xE4E8EEu}, {0.800f, 0xB1B8C3u},
        {0.910f, 0xC5CBD4u}, {0.965f, 0xE8ECF2u}, {1.000f, 0x7B828Du},
    };
    static const ColorStop kDeckBlack[] = {
        {0.000f, 0x121418u}, {0.035f, 0x484E5Au}, {0.090f, 0x2C3039u}, {0.200f, 0x21252Cu},
        {0.380f, 0x3B414Cu}, {0.500f, 0x4A515Eu}, {0.620f, 0x3B414Cu}, {0.800f, 0x21252Cu},
        {0.910f, 0x2C3039u}, {0.965f, 0x484E5Au}, {1.000f, 0x121418u},
    };
    static const ColorStop kUnderSilver[] = {
        {0.00f, 0x6A717Cu}, {0.06f, 0xA8B0BCu}, {0.22f, 0x969EA9u}, {0.50f, 0xC8CED7u},
        {0.78f, 0x969EA9u}, {0.94f, 0xA8B0BCu}, {1.00f, 0x6A717Cu},
    };
    static const ColorStop kUnderBlack[] = {
        {0.00f, 0x0D0F13u}, {0.06f, 0x2D323Bu}, {0.22f, 0x1D2027u}, {0.50f, 0x353B46u},
        {0.78f, 0x1D2027u}, {0.94f, 0x2D323Bu}, {1.00f, 0x0D0F13u},
    };

    int fx = lay->fx, fy = lay->fy, fw = lay->fw, fh = lay->fh;
    int cw = lay->ow, ch = lay->oh;
    int rim = lay->rim, gasket = lay->gasket;
    float lrad = lay->rad;
    float grad = MAXI(2.f, lrad - (float)rim);
    float brad = MAXI(2.f, grad - (float)gasket);
    float cx = (float)fx + (float)fw * 0.5f, cy = (float)fy + (float)fh * 0.5f;
    float hx = (float)fw * 0.5f, hy = (float)fh * 0.5f;
    float lid_bot_r = bt_clampf(lrad * 0.2f, 2.f, 6.f);

    /* Layer 1: Outer CNC anodized aluminum rim with centered top specular highlight. */
    const ColorStop *lid_st = silver ? kLidSilver : kLidBlack;
    uint32_t top_hi_rgb = silver ? 0xFFFFFFu : 0xA4AEBEu;
    float top_hi_a = silver ? 0.94f : 0.58f;
    float bot_sh_a = silver ? 0.35f : 0.72f;
    for (int y = MAXI(0, fy - 1); y < MINI(ch, fy + fh + 1); y++) {
        uint32_t *row = canvas + (size_t)y * stride;
        float vy = fh > 1 ? (float)(y - fy) / (float)(fh - 1) : 0.f;
        float top_fade = bt_clampf(1.f - (float)(y - fy) / (float)MAXI(4, rim + 4), 0.f, 1.f);
        for (int x = MAXI(0, fx - 1); x < MINI(cw, fx + fw + 1); x++) {
            float d = rbox_top_bot((float)x + 0.5f, (float)y + 0.5f, cx, cy, hx, hy, lrad, lid_bot_r);
            float cov = bt_clampf(0.5f - d, 0.f, 1.f);
            if (cov <= 0.f)
                continue;
            float ux = fw > 1 ? (float)(x - fx) / (float)(fw - 1) : 0.5f;
            uint32_t col = sample_stops(lid_st, 7, ux);
            if (top_fade > 0.f) {
                float dx = (ux - 0.5f) / 0.34f;
                float g = 1.f - dx * dx;
                if (g > 0.f)
                    col = bt_blend_rgb(col, top_hi_rgb, (uint32_t)(g * top_fade * top_hi_a * 255.f));
            }
            if (y == fy && d >= -1.5f)
                col = bt_blend_rgb(col, 0xFFFFFFu, silver ? 235u : 68u);
            else if (vy > 0.985f)
                col = bt_blend_rgb(col, silver ? 0x5A6270u : 0x000000u, (uint32_t)(bot_sh_a * 255.f));
            row[x] = bt_over_pixel(row[x], (col >> 16) & 255u, (col >> 8) & 255u, col & 255u,
                                   (uint32_t)(cov * 255.f + 0.5f));
        }
    }

    /* Layer 2: Ultra-thin recessed black rubber gasket seam. */
    int gx = fx + rim, gy = fy + rim, gw = fw - rim * 2, gh = fh - rim * 2;
    float gcx = (float)gx + (float)gw * 0.5f, gcy = (float)gy + (float)gh * 0.5f;
    for (int y = MAXI(0, gy - 1); y < MINI(ch, gy + gh + 1); y++) {
        uint32_t *row = canvas + (size_t)y * stride;
        for (int x = MAXI(0, gx - 1); x < MINI(cw, gx + gw + 1); x++) {
            float d = rbox_top_bot((float)x + 0.5f, (float)y + 0.5f, gcx, gcy,
                                   (float)gw * 0.5f, (float)gh * 0.5f, grad, 2.f);
            float cov = bt_clampf(0.5f - d, 0.f, 1.f);
            if (cov <= 0.f)
                continue;
            uint32_t col = d >= -1.f ? 0x16181Eu : 0x07080Au;
            row[x] = bt_over_pixel(row[x], (col >> 16) & 255u, (col >> 8) & 255u, col & 255u,
                                   (uint32_t)(cov * 255.f + 0.5f));
        }
    }

    /* Layer 3: Glossy deep black glass display bezel (#06070A) + 1.9x bottom chin + faint sheen. */
    int bx = gx + gasket, by = gy + gasket, bw = gw - gasket * 2, bh = gh - gasket * 2;
    float bcx = (float)bx + (float)bw * 0.5f, bcy = (float)by + (float)bh * 0.5f;
    for (int y = MAXI(0, by); y < MINI(ch, by + bh); y++) {
        float vy = bh > 1 ? (float)(y - by) / (float)(bh - 1) : 0.f;
        uint32_t *row = canvas + (size_t)y * stride;
        for (int x = MAXI(0, bx); x < MINI(cw, bx + bw); x++) {
            float d = rbox_top_bot((float)x + 0.5f, (float)y + 0.5f, bcx, bcy,
                                   (float)bw * 0.5f, (float)bh * 0.5f, brad, 2.f);
            float cov = bt_clampf(0.5f - d, 0.f, 1.f);
            if (cov <= 0.f)
                continue;
            float ux = bw > 1 ? (float)(x - bx) / (float)(bw - 1) : 0.f;
            float diag = 0.62f * ux + 0.38f * vy;
            uint32_t sr = 6u, sg = 7u, sb = 10u;
            if (diag < 0.52f) {
                float sheen = (1.f - diag / 0.52f) * 0.055f * 255.f;
                uint32_t sh = (uint32_t)(sheen + 0.5f);
                sr = MINI(255u, sr + sh);
                sg = MINI(255u, sg + sh);
                sb = MINI(255u, sb + sh);
            }
            row[x] = bt_over_pixel(row[x], sr, sg, sb, (uint32_t)(cov * 255.f + 0.5f));
        }
    }

    /* Safe top menu strip: seamlessly extend each top-row screenshot column upward. */
    int safe_y = lay->sy - lay->bar_h;
    float scx = (float)lay->sx + (float)lay->sw * 0.5f;
    float scy = (float)safe_y + (float)(lay->sh + lay->bar_h) * 0.5f;
    for (int y = MAXI(0, safe_y); y < MINI(ch, lay->sy); y++) {
        uint32_t *row = canvas + (size_t)y * stride;
        for (int x = MAXI(0, lay->sx); x < MINI(cw, lay->sx + lay->sw); x++) {
            float d = rbox_top_bot((float)x + 0.5f, (float)y + 0.5f, scx, scy,
                                   (float)lay->sw * 0.5f, (float)(lay->sh + lay->bar_h) * 0.5f,
                                   lay->inner_rad, 0.f);
            float cov = bt_clampf(0.5f - d, 0.f, 1.f);
            if (cov > 0.f) {
                uint32_t sp = src[CLAMPI(x - lay->sx, 0, lay->sw - 1)];
                row[x] = bt_over_pixel(row[x], (sp >> 16) & 255u, (sp >> 8) & 255u, sp & 255u,
                                       (uint32_t)(cov * 255.f + 0.5f));
            }
        }
    }
    bt_draw_card(canvas, stride, cw, ch, src, sstride, lay->sw, lay->sh, lay->sx, lay->sy, 0.f, 3.f, false);

    /* Centered camera notch with concave upper fillets & 3-layer concentric coated optics. */
    int nw = CLAMPI(lay->sw * 12 / 100, 18, 220);
    int nh = lay->bar_h;
    int nx = lay->sx + (lay->sw - nw) / 2;
    float nrad = bt_clampf((float)nh * 0.36f, 2.f, 9.f);
    float fillet = bt_clampf((float)nh * 0.28f, 1.5f, 6.f);
    float ncx = (float)nx + (float)nw * 0.5f, ncy = (float)safe_y + (float)nh * 0.5f;
    for (int y = MAXI(0, safe_y - 1); y < MINI(ch, safe_y + nh + 1); y++) {
        uint32_t *row = canvas + (size_t)y * stride;
        for (int x = MAXI(0, nx - (int)fillet - 1); x < MINI(cw, nx + nw + (int)fillet + 1); x++) {
            float px = (float)x + 0.5f, py = (float)y + 0.5f;
            float d = rbox_top_bot(px, py, ncx, ncy, (float)nw * 0.5f, (float)nh * 0.5f, 0.f, nrad);
            float cov = bt_clampf(0.5f - d, 0.f, 1.f);
            if (y >= safe_y && py <= (float)safe_y + fillet) {
                float lx = px - ((float)nx - fillet);
                float rx = ((float)nx + (float)nw + fillet) - px;
                float dy = py - ((float)safe_y + fillet);
                if (px < (float)nx && lx >= 0.f) {
                    float fc = bt_clampf(bt_sqrtf(lx * lx + dy * dy) - fillet + 0.5f, 0.f, 1.f);
                    if (fc > cov) cov = fc;
                } else if (px > (float)(nx + nw) && rx >= 0.f) {
                    float fc = bt_clampf(bt_sqrtf(rx * rx + dy * dy) - fillet + 0.5f, 0.f, 1.f);
                    if (fc > cov) cov = fc;
                }
            }
            if (cov > 0.f)
                row[x] = bt_over_pixel(row[x], 6u, 7u, 10u, (uint32_t)(cov * 255.f + 0.5f));
        }
    }
    float ring_r = bt_clampf((float)nh * 0.27f, 1.6f, 6.f);
    float lens_r = bt_clampf(ring_r * 0.58f, 1.f, 3.6f);
    float opt_y = (float)safe_y + (float)nh * 0.49f;
    bt_fill_circle(canvas, stride, cw, ch, ncx, opt_y, ring_r + 0.5f, 0x242933u, 220);
    bt_fill_circle(canvas, stride, cw, ch, ncx, opt_y, ring_r, 0x101217u, 255);
    bt_fill_circle(canvas, stride, cw, ch, ncx, opt_y, lens_r, 0x13384Cu, 255);
    bt_fill_circle(canvas, stride, cw, ch, ncx - lens_r * 0.2f, opt_y - lens_r * 0.2f, lens_r * 0.65f, 0x2E6F7Eu, 210);
    if (lens_r >= 1.5f)
        bt_fill_circle(canvas, stride, cw, ch, ncx - lens_r * 0.3f, opt_y - lens_r * 0.3f,
                       bt_clampf(lens_r * 0.32f, 0.65f, 1.3f), 0xD2F0FFu, 220);

    /* Distinct recessed dark hinge slot separating lid and lower aluminum deck. */
    int hin_inset = (fw * 28) / 1000;
    int hnx = fx + hin_inset, hnw = fw - hin_inset * 2;
    int hny = fy + fh, hnh = lay->hinge_h;
    for (int y = MAXI(0, hny); y < MINI(ch, hny + hnh); y++) {
        float vy = hnh > 1 ? (float)(y - hny) / (float)(hnh - 1) : 0.5f;
        uint32_t col = vy <= 0.52f ? bt_blend_rgb(0x050608u, 0x171A21u, (uint32_t)(vy / 0.52f * 255.f))
                                   : bt_blend_rgb(0x171A21u, 0x08090Cu, (uint32_t)((vy - 0.52f) / 0.48f * 255.f));
        uint32_t *row = canvas + (size_t)y * stride;
        for (int x = MAXI(0, hnx); x < MINI(cw, hnx + hnw); x++) {
            float ux = hnw > 1 ? (float)(x - hnx) / (float)(hnw - 1) : 0.5f;
            float side = bt_clampf(MINI(ux, 1.f - ux) / 0.04f, 0.f, 1.f);
            uint32_t c = bt_blend_rgb(0x030406u, col, (uint32_t)(side * 255.f));
            row[x] = 0xFF000000u | (c & 0xFFFFFFu);
        }
    }

    /* Two-tier CNC aluminum base: Tier 1 flat brushed deck front face (56%). */
    const ColorStop *deck_st = silver ? kDeckSilver : kDeckBlack;
    int bwx = lay->base_x, bwy = lay->base_y, bww = lay->base_w;
    int deck_h = lay->deck_h, under_h = lay->under_h;
    float deck_top_r = bt_clampf((float)deck_h * 0.22f, 1.f, 4.f);
    float dcx = (float)bwx + (float)bww * 0.5f, dcy = (float)bwy + (float)deck_h * 0.5f;
    for (int y = MAXI(0, bwy); y < MINI(ch, bwy + deck_h); y++) {
        uint32_t *row = canvas + (size_t)y * stride;
        bool top_lip = (y == bwy);
        for (int x = MAXI(0, bwx - 1); x < MINI(cw, bwx + bww + 1); x++) {
            float d = rbox_top_bot((float)x + 0.5f, (float)y + 0.5f, dcx, dcy,
                                   (float)bww * 0.5f, (float)deck_h * 0.5f, deck_top_r, 0.f);
            float cov = bt_clampf(0.5f - d, 0.f, 1.f);
            if (cov <= 0.f)
                continue;
            float ux = bww > 1 ? (float)(x - bwx) / (float)(bww - 1) : 0.5f;
            uint32_t col = sample_stops(deck_st, 11, ux);
            if (top_lip)
                col = bt_blend_rgb(col, 0xFFFFFFu, silver ? 235u : 66u);
            row[x] = bt_over_pixel(row[x], (col >> 16) & 255u, (col >> 8) & 255u, col & 255u,
                                   (uint32_t)(cov * 255.f + 0.5f));
        }
    }

    /* Sculpted center thumb scoop with shaded walls & 1px bottom specular lip. */
    int sw_notch = CLAMPI((bww * 15) / 100, 18, 280);
    int sh_notch = CLAMPI((deck_h * 62) / 100, 3, 24);
    int snx = bwx + (bww - sw_notch) / 2;
    float snrad = bt_clampf((float)sh_notch * 0.72f, 2.f, 12.f);
    float sncx = (float)snx + (float)sw_notch * 0.5f, sncy = (float)bwy + (float)sh_notch * 0.5f;
    for (int y = MAXI(0, bwy); y < MINI(ch, bwy + sh_notch + 2); y++) {
        float vy = sh_notch > 1 ? bt_clampf((float)(y - bwy) / (float)(sh_notch - 1), 0.f, 1.f) : 0.f;
        uint32_t *row = canvas + (size_t)y * stride;
        for (int x = MAXI(0, snx - 1); x < MINI(cw, snx + sw_notch + 1); x++) {
            float d = rbox_top_bot((float)x + 0.5f, (float)y + 0.5f, sncx, sncy,
                                   (float)sw_notch * 0.5f, (float)sh_notch * 0.5f, 0.f, snrad);
            if (d > 0.f && d <= 1.15f && y >= bwy + sh_notch - 2) {
                float lip_cov = bt_clampf(1.f - bt_absf(d - 0.5f), 0.f, 1.f);
                row[x] = bt_over_pixel(row[x], 0xFFu, 0xFFu, 0xFFu,
                                       (uint32_t)(lip_cov * (silver ? 215.f : 62.f)));
                continue;
            }
            float cov = bt_clampf(0.5f - d, 0.f, 1.f);
            if (cov <= 0.f)
                continue;
            uint32_t col;
            if (silver) {
                col = vy <= 0.48f ? bt_blend_rgb(0x6E7580u, 0x9FA6B2u, (uint32_t)(vy / 0.48f * 255.f))
                                  : bt_blend_rgb(0x9FA6B2u, 0xCFD4DCu, (uint32_t)((vy - 0.48f) / 0.52f * 255.f));
            } else {
                col = vy <= 0.52f ? bt_blend_rgb(0x090A0Du, 0x171A20u, (uint32_t)(vy / 0.52f * 255.f))
                                  : bt_blend_rgb(0x171A20u, 0x2B3039u, (uint32_t)((vy - 0.52f) / 0.48f * 255.f));
            }
            float edge = bt_clampf(bt_absf(d) / 3.f, 0.f, 1.f);
            col = bt_blend_rgb(silver ? 0x3A414Cu : 0x030406u, col, (uint32_t)((0.55f + 0.45f * edge) * 255.f));
            row[x] = bt_over_pixel(row[x], (col >> 16) & 255u, (col >> 8) & 255u, col & 255u,
                                   (uint32_t)(cov * 255.f + 0.5f));
        }
    }

    /* Tier 2: Smooth tapered curved underbody (M0,0 H960 C956,6 938,12 912,12 H48 ...). */
    const ColorStop *under_st = silver ? kUnderSilver : kUnderBlack;
    int uy0 = bwy + deck_h;
    float max_inset = (float)bww * 0.050f; /* 48 / 960 = 5% taper each end */
    for (int y = MAXI(0, uy0); y < MINI(ch, uy0 + under_h); y++) {
        float vy = under_h > 1 ? (float)(y - uy0) / (float)(under_h - 1) : 1.f;
        /* Smooth S-curve matching cubic taper profile from Stitch SVG. */
        float inset = max_inset * (vy * vy * (1.8f - 0.8f * vy));
        float xl = (float)bwx + inset;
        float xr = (float)(bwx + bww) - inset;
        uint32_t *row = canvas + (size_t)y * stride;
        for (int x = MAXI(0, bwx); x < MINI(cw, bwx + bww); x++) {
            float px = (float)x + 0.5f;
            float cov = bt_clampf(MINI(px - xl, xr - px) + 0.5f, 0.f, 1.f);
            if (cov <= 0.f)
                continue;
            float ux = bww > 1 ? (float)(x - bwx) / (float)(bww - 1) : 0.5f;
            uint32_t col = sample_stops(under_st, 7, ux);
            if (vy < 0.25f) {
                col = bt_blend_rgb(col, 0xFFFFFFu, (uint32_t)((1.f - vy / 0.25f) * (silver ? 46.f : 20.f)));
            } else {
                float vt = (vy - 0.25f) / 0.75f;
                col = bt_blend_rgb(col, silver ? 0x10141Cu : 0x000000u,
                                   (uint32_t)(vt * (silver ? 132.f : 185.f)));
            }
            row[x] = bt_over_pixel(row[x], (col >> 16) & 255u, (col >> 8) & 255u, col & 255u,
                                   (uint32_t)(cov * 255.f + 0.5f));
        }
    }

    /* Subtle rounded rubber feet nestled cleanly beneath the tapered underbody. */
    int foot_w = CLAMPI((bww * 36) / 1000, 10, 88);
    int foot_off = (bww * 90) / 1000;
    int fy_pos = uy0 + under_h - 1;
    bt_fill_rrect(canvas, stride, cw, ch, bwx + foot_off, fy_pos, foot_w, lay->foot_h + 1,
                  (float)lay->foot_h * 0.85f, 0x0E1014u, 245);
    bt_fill_rrect(canvas, stride, cw, ch, bwx + bww - foot_off - foot_w, fy_pos, foot_w, lay->foot_h + 1,
                  (float)lay->foot_h * 0.85f, 0x0E1014u, 245);
}

void bt_frame_draw(uint32_t *canvas, int cstride, const BtLayout *lay,
                   const uint32_t *src, int sstride, const BeautifyPrefs *prefs)
{
    switch (prefs->frame) {
    case BEAUTIFY_FRAME_GLASS:
        draw_glass_frame(canvas, cstride, lay, src, sstride, prefs);
        break;
    case BEAUTIFY_FRAME_MACOS:
        draw_window_bar(canvas, cstride, lay, src, sstride, false);
        break;
    case BEAUTIFY_FRAME_BROWSER:
        draw_window_bar(canvas, cstride, lay, src, sstride, true);
        break;
    case BEAUTIFY_FRAME_STACK:
        draw_stack_frame(canvas, cstride, lay, src, sstride, prefs);
        break;
    case BEAUTIFY_FRAME_MBP_BLACK:
        draw_mbp_frame(canvas, cstride, lay, src, sstride, false);
        break;
    case BEAUTIFY_FRAME_MBP_SILVER:
        draw_mbp_frame(canvas, cstride, lay, src, sstride, true);
        break;
    default:
        bt_draw_card(canvas, cstride, lay->ow, lay->oh, src, sstride, lay->sw, lay->sh,
                     lay->sx, lay->sy, lay->rad, lay->rad, true);
        break;
    }
}
