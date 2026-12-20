/* Frame geometry and renderers for screenshot beautification (glass, macOS, browser, stack, MacBook Pro). */
#include "image/beautify_internal.h"
#include "render/draw.h"

/* Sample the title area inside any thin desktop border. */
static uint32_t sample_top(const uint32_t *src, int stride, int w, int h)
{
    int y0 = MINI(4, h / 3);
    int y1 = MINI(h, y0 + 4);
    int start = w / 10, step = MAXI(1, w / 48);
    uint32_t r = 0, g = 0, b = 0, n = 0;
    for (int y = y0; y < y1; y++) {
        const uint32_t *row = src + (size_t)y * stride;
        for (int x = start; x < w - start; x += step) {
            uint32_t c = row[x];
            r += (c >> 16) & 255;
            g += (c >> 8) & 255;
            b += c & 255;
            n++;
        }
    }
    return ((r / n) << 16) | ((g / n) << 8) | (b / n);
}

static bool dark_title(const uint32_t *src, int stride, int w, int h)
{
    uint32_t bg = sample_top(src, stride, w, h);
    return (bg >> 16) * 299 + ((bg >> 8) & 255) * 587 + (bg & 255) * 114 < 128000;
}

static inline float rbox_top_bot(float px, float py, float cx, float cy, float hx, float hy,
                                 float rad_top, float rad_bot)
{
    float rad = py < cy ? rad_top : rad_bot;
    return bt_sdf_rbox(px, py, cx, cy, hx, hy, rad);
}

static void layout_laptop(BtLayout *lay, const BeautifyPrefs *prefs, int pad, int pad_override,
                          float base_rad, int ix, int iy)
{
    int sw = lay->sw, sh = lay->sh;
    int screen_w = sw + ix * 2;
    int bez_x = CLAMPI(screen_w / 94, 3, 24);
    int bez_bot = MAXI(bez_x + 2, bez_x * 16 / 10);
    int safe_h = CLAMPI(screen_w / 60, 5, 38);
    int rim = CLAMPI(screen_w / 420, 1, 7);
    int gasket = CLAMPI(rim / 3, 1, 2);
    int hinge_h = rim;
    int lid_w = screen_w + (bez_x + gasket + rim) * 2;
    int lid_h = sh + iy * 2 + safe_h + bez_x + bez_bot + (gasket + rim) * 2;
    int base_w = (lid_w * 117) / 100;
    int wing = (base_w - lid_w) / 2;
    int base_h = CLAMPI(base_w / 42, 7, 52);
    int deck_h = MAXI(4, base_h * 55 / 100);
    int under_h = base_h - deck_h;
    int foot_h = CLAMPI(under_h / 4, 1, 5);
    int pad_x = pad_override >= 0 ? pad_override
              : prefs->padding == BEAUTIFY_PAD_COMPACT ? MAXI(pad, base_w * 5 / 100)
              : prefs->padding == BEAUTIFY_PAD_WIDE    ? MAXI(pad, base_w * 13 / 100)
                                                       : MAXI(pad, base_w * 8 / 100);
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
    lay->inset_x = ix;
    lay->inset_y = iy;
    lay->rad = (float)CLAMPI(bez_x + gasket + rim + bez_x / 2, 6, 40);
    lay->inner_rad = ix ? base_rad : (prefs->round ? (float)CLAMPI(bez_x / 4, 1, 4) : 0.f);
    lay->ow = base_w + pad_x * 2;
    lay->oh = lid_h + hinge_h + base_h + foot_h + pad_t + pad_b;
    lay->fx = pad_x + wing;
    lay->fy = pad_t;
    lay->sx = lay->fx + rim + gasket + bez_x + ix;
    lay->sy = lay->fy + rim + gasket + bez_x + safe_h + iy;
    lay->base_x = pad_x;
    lay->base_y = lay->fy + lid_h + hinge_h;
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
        lay->rad = prefs->round ? base_rad + (float)g : 0.f;
        lay->inner_rad = prefs->round ? base_rad : 0.f;
        lay->ow = lay->fw + pad * 2;
        lay->oh = lay->fh + pad * 2;
        lay->fx = pad;
        lay->fy = pad;
        lay->sx = pad + g;
        lay->sy = pad + g;
    } else if (fr == BEAUTIFY_FRAME_MACOS || fr == BEAUTIFY_FRAME_BROWSER) {
        int tb = fr == BEAUTIFY_FRAME_BROWSER ? CLAMPI(short_side / 12, 16, 50)
                                              : CLAMPI(short_side / 15, 13, 40);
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
        /* Fit non-widescreen windows on a desktop instead of stretching the
         * lid. Limit the extra canvas for panoramas and scrolling shots. */
        int ix = 0, iy = 0;
        if (short_side >= 96 && (sw * 10 < sh * 14 || sw * 10 > sh * 19)) {
            int gap = CLAMPI(short_side / 28, 5, 56);
            ix = CLAMPI(((sh + gap * 2) * 8 / 5 - sw) / 2, gap, sw / 4);
            iy = CLAMPI(((sw + gap * 2) * 5 / 8 - sh) / 2, gap, sh / 4);
        }
        layout_laptop(lay, prefs, pad, pad_override, base_rad, ix, iy);
        /* Keep large captures exportable if only the optional desktop overflows. */
        if (ix && pad_override < 0 && (lay->ow > 16384 || lay->oh > 16384))
            layout_laptop(lay, prefs, pad, pad_override, base_rad, 0, 0);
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
        /* Ambient shadow behind the lid. */
        int r_amb = CLAMPI(lay->pad / 2, 5, 42);
        int dy_amb = CLAMPI(lay->pad / 4, 2, 26);
        bt_shadow_box(canvas, stride, cw, ch, lay->fx, lay->fy + dy_amb,
                      lay->fw, lay->fh, lay->rad, r_amb, light_bg ? 34 : 54, rgb, alpha_bg);
        /* Floor shadow and contact shadow under the base. */
        float fcx = (float)lay->base_x + (float)lay->base_w * 0.5f;
        float foot_bot = (float)(lay->base_y + lay->base_h + lay->foot_h);
        float floor_ry = bt_clampf((float)lay->base_h * 0.65f, 8.f, 44.f);
        bt_shadow_ellipse(canvas, stride, cw, ch, fcx, foot_bot + floor_ry * 0.16f,
                          (float)lay->base_w * 0.55f, floor_ry,
                          light_bg ? 54 : 88, rgb, alpha_bg);
        float cnt_ry = bt_clampf((float)lay->foot_h * 1.4f, 2.5f, 8.f);
        bt_shadow_ellipse(canvas, stride, cw, ch, fcx, foot_bot - 0.5f,
                          (float)lay->base_w * 0.46f, cnt_ry,
                          light_bg ? 88 : 126, 0x000000u, alpha_bg);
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

static void browser_controls(uint32_t *canvas, int stride, const BtLayout *lay, int lights_end, bool dark)
{
    int h = lay->bar_h, w = lay->fw;
    int field_w = MINI(w * 48 / 100, 12 * h);
    field_w = MINI(field_w, w - 2 * (lights_end - lay->fx + h / 3));
    if (field_w < 2 * h)
        return;
    int field_h = MAXI(10, h * 3 / 5);
    int left = lay->fx + (w - field_w) / 2, top = lay->fy + (h - field_h) / 2;
    int right = left + field_w;
    float rad = field_h * .32f;
    bt_fill_rrect(canvas, stride, lay->ow, lay->oh, left - 1, top - 1, field_w + 2, field_h + 2,
                  rad + 1.f, dark ? 0x48505Du : 0xCFD5DFu, 190);
    bt_fill_rrect(canvas, stride, lay->ow, lay->oh, left, top, field_w, field_h,
                  rad, dark ? 0x20232Au : 0xFFFFFFu, 255);

    /* Use the same stroke icons as the application. Restrict BGRX drawing
     * and alpha restoration to the fully opaque part of the title bar. */
    RECT clip = {MAXI(0, lights_end), MAXI(0, top), MINI(lay->ow, right), MINI(lay->oh, top + field_h)};
    if (rect_empty(&clip))
        return;
    Surf surf = {canvas, stride, 0, 0, clip};
    float mid = top + field_h * .5f;
    uint32_t ink = dark ? 0xBDC5D1u : 0x656D7Bu;
    if (left - lights_end >= h * 2) {
        float arm = h * .12f, pen = MAXI(1.f, h * .04f);
        for (int i = 0; i < 2; i++) {
            float x = lights_end + h * (.60f + .65f * i);
            float dx = i ? -arm * .5f : arm * .5f;
            uint32_t col = i ? (dark ? 0x818893u : 0xA0A7B2u) : ink;
            d_line(&surf, x + dx, mid - arm, x - dx, mid, pen, col, 255);
            d_line(&surf, x - dx, mid, x + dx, mid + arm, pen, col, 255);
        }
    }
    float size = MAXI(8.f, field_h * .56f), pad = field_h * .29f;
    d_icon(&surf, IC_LENS, left + pad, mid - size * .5f, size, ink);
    d_icon(&surf, IC_REFRESH, right - pad - size, mid - size * .5f, size, ink);
    for (int y = clip.top; y < clip.bottom; y++) {
        uint32_t *row = canvas + (size_t)y * stride;
        for (int x = clip.left; x < clip.right; x++)
            row[x] |= 0xFF000000u;
    }
    float dot = MAXI(.85f, h * .04f);
    for (int i = -1; i <= 1; i++)
        bt_fill_circle(canvas, stride, lay->ow, lay->oh, lay->fx + w - h * .70f + i * dot * 3.6f,
                       mid, dot, ink, 235);
}

static void draw_window_bar(uint32_t *canvas, int stride, const BtLayout *lay,
                            const uint32_t *src, int sstride, bool browser)
{
    bool dark = dark_title(src, sstride, lay->sw, lay->sh);
    uint32_t c_top = dark ? 0x383C44u : 0xFAFBFCu;
    uint32_t c_bot = dark ? 0x30333Bu : 0xF0F2F5u;
    uint32_t sep_c = dark ? 0x202228u : 0xDDE1E7u;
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

    float dot_r = bt_clampf(lay->bar_h * (browser ? .13f : .16f), 1.8f, 6.f);
    int inset = MAXI(5, lay->bar_h * 36 / 100);
    int dot_x = lay->fx + inset;
    int lights_end = dot_x + (int)(dot_r * 8.3f + 1.f);
    if (lights_end + inset > lay->fx + lay->fw)
        return;
    draw_traffic_lights(canvas, stride, lay->ow, lay->oh, dot_x, lay->fy + lay->bar_h / 2, dot_r);
    if (browser)
        browser_controls(canvas, stride, lay, lights_end, dark);
}

static void draw_glass_frame(uint32_t *canvas, int stride, const BtLayout *lay,
                             const BeautifyPrefs *prefs)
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
        float shine = 0.76f - 0.36f * (float)(y - lay->fy) / lay->fh;
        for (int x = x0; x < x1; x++) {
            if (x == lay->sx + (int)lay->inner_rad + 1 && y > lay->sy && y < lay->sy + lay->sh - 1 &&
                lay->sw > 2 * ((int)lay->inner_rad + 1)) {
                x = lay->sx + lay->sw - (int)lay->inner_rad - 2;
                continue;
            }
            float d_out = bt_sdf_rbox(x + .5f, y + .5f, cx, cy, hx, hy, lay->rad);
            float c_out = bt_clampf(.5f - d_out, 0.f, 1.f);
            if (c_out <= 0.f)
                continue;
            float d_in = bt_sdf_rbox(x + .5f, y + .5f, icx, icy, ihx, ihy, lay->inner_rad);
            if (d_in < -1.f)
                continue;
            float edge = bt_clampf(1.5f + d_out, 0.f, 1.f);
            float light = fill_a + (255.f * shine - fill_a) * edge;
            light += (145.f - light) * bt_clampf(1.5f - d_in, 0.f, 1.f);
            uint32_t a = (uint32_t)(c_out * light + .5f);
            drow[x] = bt_over_pixel(drow[x], tr, tg, tb, a);
        }
    }
}

static void draw_stack_frame(uint32_t *canvas, int stride, const BtLayout *lay,
                             const BeautifyPrefs *prefs, bool dark)
{
    int step = lay->stack_step;
    int middle = lay->fy - step - step / 6;
    int inset = CLAMPI((lay->sw + 12) / 24, step * 3 / 2, step * 5 / 2);
    inset = MINI(inset, (lay->sw - 1) / 4);
    float cx = lay->fx + lay->sw * .5f;
    int blur = prefs->shadow ? MINI(step, lay->pad) : 0;
    uint32_t ink = bt_preset_is_alpha(prefs->preset) ? 0 : 0x102042u;

    /* Paint only the exposed ledge of each sheet. Overlapping translucent
     * fills would leave the narrower sheet visible through the wider one. */
    for (int layer = 2; layer >= 1; layer--) {
        bool back = layer == 2;
        int top = back ? lay->fy - 2 * step : middle;
        int end = back ? middle : lay->fy;
        int left = lay->fx + layer * inset, right = lay->fx + lay->sw - layer * inset;
        float hx = cx - left;
        float hy = (float)(end - top);
        float rad = MINI(hx, MINI(lay->rad, hy) * (back ? .80f : .92f));
        uint32_t face = dark ? (back ? 0x465670u : 0x303D53u) : (back ? 0xDBE9FFu : 0xF4F9FFu);
        int opacity = back ? 108 : 176;
        for (int y = MAXI(0, top - blur); y < end; y++) {
            uint32_t *row = canvas + (size_t)y * stride;
            float t = (y - top + .5f) / hy;
            uint32_t col = bt_blend_rgb(face, ink, (uint32_t)(t * t * (prefs->shadow ? 28.f : 10.f)));
            for (int x = MAXI(0, left - blur); x < MINI(lay->ow, right + blur); x++) {
                float d = bt_sdf_rbox(x + .5f, y + .5f, cx, end, hx, hy, rad);
                float cov = bt_clampf(.5f - d, 0.f, 1.f);
                if (blur && cov < 1.f && d < blur) {
                    float fall = 1.f - d / blur;
                    row[x] = bt_over_pixel(row[x], ink >> 16, (ink >> 8) & 255, ink & 255,
                                           (uint32_t)(fall * fall * (1.f - cov) * (back ? 13.f : 21.f)));
                }
                if (cov <= 0.f)
                    continue;
                float edge = bt_clampf(1.5f + d, 0.f, 1.f);
                uint32_t rgb = bt_blend_rgb(col, 0xFFFFFFu, (uint32_t)(edge * (dark ? 54.f : 180.f)));
                float a = opacity + edge * (dark ? 18.f : 58.f);
                row[x] = bt_over_pixel(row[x], (rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255,
                                       (uint32_t)(a * cov + .5f));
            }
        }
    }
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

/* The camera sits above the source. A single tone keeps text or stray
 * desktop pixels in the first scanline from streaking up into the bezel. */
static void draw_display(uint32_t *canvas, int stride, const BtLayout *lay,
                         const uint32_t *src, int sstride, const BeautifyPrefs *prefs)
{
    int x0 = lay->sx - lay->inset_x, y0 = lay->sy - lay->inset_y - lay->bar_h;
    int w = lay->sw + 2 * lay->inset_x, h = lay->sh + 2 * lay->inset_y + lay->bar_h;
    float hx = w * .5f, hy = h * .5f;
    float rad = MINI(lay->bez_x * .55f, MINI(hx, hy));
    bool desktop = lay->inset_x > 0;
    uint32_t top = desktop ? 0 : sample_top(src, sstride, lay->sw, lay->sh);
    int tint = bt_preset_is_alpha(prefs->preset) ? 0 : 116;
    int end = desktop ? y0 + h : lay->sy;
    float rx = lay->sw * .5f, ry = lay->sh * .5f;
    float blur = (float)CLAMPI(MINI(lay->inset_x, lay->inset_y), 4, 36);
    for (int y = MAXI(0, y0); y < MINI(lay->oh, end); y++) {
        uint32_t *row = canvas + (size_t)y * stride;
        uint32_t left = top, right = top;
        if (desktop) {
            /* Tint the display with the selected backdrop, leaving transparent
             * exports with a self-contained graphite screen. */
            int v = (y - y0) * 255 / h;
            left = bt_blend_rgb(bt_blend_rgb(0x3D506Du, 0x172131u, v), row[0], tint);
            right = bt_blend_rgb(bt_blend_rgb(0x1E2B43u, 0x39415Cu, v), row[lay->ow - 1], tint);
        }
        for (int x = MAXI(0, x0); x < MINI(lay->ow, x0 + w); x++) {
            if (y >= lay->sy && y < lay->sy + lay->sh && x == lay->sx + (int)lay->inner_rad + 1) {
                x = lay->sx + lay->sw - (int)lay->inner_rad - 2;
                continue;
            }
            float px = x + .5f, py = y + .5f;
            float d = rbox_top_bot(px, py, x0 + hx, y0 + hy, hx, hy, rad, MINI(rad, 3.f));
            uint32_t col = desktop ? bt_blend_rgb(left, right, (x - x0) * 255 / w) : top;
            if (desktop && prefs->shadow) {
                float edge = bt_sdf_rbox(px, py, lay->sx + rx, lay->sy + ry + blur * .2f, rx, ry, lay->inner_rad);
                float fall = bt_clampf(1.f - edge / blur, 0.f, 1.f);
                col = bt_blend_rgb(col, 0x040919u, (uint32_t)(fall * fall * 78.f));
            }
            row[x] = bt_over_pixel(row[x], (col >> 16) & 255, (col >> 8) & 255, col & 255,
                                   (uint32_t)(bt_clampf(.5f - d, 0.f, 1.f) * 255.f + .5f));
        }
    }
}

static void draw_mbp_frame(uint32_t *canvas, int stride, const BtLayout *lay,
                           const uint32_t *src, int sstride, const BeautifyPrefs *prefs)
{
    bool silver = prefs->frame == BEAUTIFY_FRAME_MBP_SILVER;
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

    /* Skip the opaque center of the display in all three layers. */
    int margin = rim + gasket + lay->bez_x * 2;
    int skip_left = fx + margin, skip_right = fx + fw - margin;
    int skip_top = fy + margin, skip_bottom = fy + fh - margin;

    /* Anodized aluminum rim with a centered highlight. */
    const ColorStop *lid_st = silver ? kLidSilver : kLidBlack;
    uint32_t top_hi_rgb = silver ? 0xFFFFFFu : 0xA4AEBEu;
    float top_hi_a = silver ? 0.94f : 0.58f;
    float bot_sh_a = silver ? 0.35f : 0.72f;
    for (int y = MAXI(0, fy - 1); y < MINI(ch, fy + fh + 1); y++) {
        uint32_t *row = canvas + (size_t)y * stride;
        float vy = fh > 1 ? (float)(y - fy) / (float)(fh - 1) : 0.f;
        float top_fade = bt_clampf(1.f - (float)(y - fy) / (float)MAXI(4, rim + 4), 0.f, 1.f);
        for (int x = MAXI(0, fx - 1); x < MINI(cw, fx + fw + 1); x++) {
            if (x == skip_left && skip_right > x && y >= skip_top && y < skip_bottom) {
                x = skip_right - 1;
                continue;
            }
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

    /* Recessed black rubber gasket. */
    int gx = fx + rim, gy = fy + rim, gw = fw - rim * 2, gh = fh - rim * 2;
    float gcx = (float)gx + (float)gw * 0.5f, gcy = (float)gy + (float)gh * 0.5f;
    for (int y = MAXI(0, gy - 1); y < MINI(ch, gy + gh + 1); y++) {
        uint32_t *row = canvas + (size_t)y * stride;
        for (int x = MAXI(0, gx - 1); x < MINI(cw, gx + gw + 1); x++) {
            if (x == skip_left && skip_right > x && y >= skip_top && y < skip_bottom) {
                x = skip_right - 1;
                continue;
            }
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

    /* Glass bezel with a subtle diagonal sheen. */
    int bx = gx + gasket, by = gy + gasket, bw = gw - gasket * 2, bh = gh - gasket * 2;
    float bcx = (float)bx + (float)bw * 0.5f, bcy = (float)by + (float)bh * 0.5f;
    for (int y = MAXI(0, by); y < MINI(ch, by + bh); y++) {
        float vy = bh > 1 ? (float)(y - by) / (float)(bh - 1) : 0.f;
        uint32_t *row = canvas + (size_t)y * stride;
        for (int x = MAXI(0, bx); x < MINI(cw, bx + bw); x++) {
            if (x == skip_left && skip_right > x && y >= skip_top && y < skip_bottom) {
                x = skip_right - 1;
                continue;
            }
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

    draw_display(canvas, stride, lay, src, sstride, prefs);

    /* Keep the camera and its fillets inside the reserved strip. */
    int safe_y = lay->sy - lay->inset_y - lay->bar_h;
    int screen_w = lay->sw + 2 * lay->inset_x;
    int nw = MINI(screen_w, CLAMPI(screen_w / 10, 12, 220));
    int nh = lay->bar_h - MAXI(1, lay->bar_h / 7);
    int nx = lay->sx - lay->inset_x + (screen_w - nw) / 2;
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
    float ring_r = bt_clampf((float)nh * .19f, 1.f, 5.f);
    float lens_r = bt_clampf(ring_r * 0.58f, 1.f, 3.6f);
    float opt_y = (float)safe_y + (float)nh * 0.49f;
    bt_fill_circle(canvas, stride, cw, ch, ncx, opt_y, ring_r + 0.5f, 0x242933u, 220);
    bt_fill_circle(canvas, stride, cw, ch, ncx, opt_y, ring_r, 0x101217u, 255);
    bt_fill_circle(canvas, stride, cw, ch, ncx, opt_y, lens_r, 0x13384Cu, 255);
    bt_fill_circle(canvas, stride, cw, ch, ncx - lens_r * 0.2f, opt_y - lens_r * 0.2f, lens_r * 0.65f, 0x2E6F7Eu, 138);
    if (lens_r >= 1.5f)
        bt_fill_circle(canvas, stride, cw, ch, ncx - lens_r * 0.3f, opt_y - lens_r * 0.3f,
                       bt_clampf(lens_r * 0.32f, 0.65f, 1.3f), 0xD2F0FFu, 160);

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

    /* Brushed aluminum deck. */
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
    int sw_notch = MINI(bww, CLAMPI((bww * 13) / 100, 14, 300));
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

    /* Round the underside tangentially into the flat base. */
    const ColorStop *under_st = silver ? kUnderSilver : kUnderBlack;
    int uy0 = bwy + deck_h;
    float max_inset = (float)bww * .038f;
    for (int y = MAXI(0, uy0); y < MINI(ch, uy0 + under_h); y++) {
        float vy = (y - uy0 + .5f) / under_h;
        uint32_t *row = canvas + (size_t)y * stride;
        for (int x = MAXI(0, bwx); x < MINI(cw, bwx + bww); x++) {
            float side = MINI(x - bwx, bwx + bww - 1 - x) + .5f;
            float cov = 1.f;
            if (side < max_inset) {
                float u = 1.f - side / max_inset;
                float bottom = under_h * bt_sqrtf(1.f - u * u);
                cov = bt_clampf(bottom - (y - uy0), 0.f, 1.f);
            }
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
    int foot_w = CLAMPI((bww * 36) / 1000, 4, 88);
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
    float top = lay->inner_rad, bottom = lay->inner_rad;
    bool native_window = false;
    switch (prefs->frame) {
    case BEAUTIFY_FRAME_GLASS:
        draw_glass_frame(canvas, cstride, lay, prefs);
        break;
    case BEAUTIFY_FRAME_MACOS:
    case BEAUTIFY_FRAME_BROWSER:
        draw_window_bar(canvas, cstride, lay, src, sstride, prefs->frame == BEAUTIFY_FRAME_BROWSER);
        top = 0.f;
        native_window = true;
        break;
    case BEAUTIFY_FRAME_STACK:
        draw_stack_frame(canvas, cstride, lay, prefs, dark_title(src, sstride, lay->sw, lay->sh));
        native_window = true;
        break;
    case BEAUTIFY_FRAME_MBP_BLACK:
    case BEAUTIFY_FRAME_MBP_SILVER:
        draw_mbp_frame(canvas, cstride, lay, src, sstride, prefs);
        top = lay->inset_x ? lay->inner_rad : 0.f;
        native_window = true;
        break;
    }
    bt_draw_card(canvas, cstride, lay, src, sstride, top, bottom, native_window);
}
