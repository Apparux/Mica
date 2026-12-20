/* Private helpers shared exclusively between beautify.c and beautify_frame.c. */
#pragma once
#include "image/beautify.h"
#include <xmmintrin.h>

typedef struct {
    int pad;
    int ow, oh;
    int sx, sy, sw, sh; /* source screenshot placement */
    int fx, fy, fw, fh; /* main window/bezel body bounds */
    float rad;          /* outer frame corner radius */
    float inner_rad;    /* inner screenshot corner radius */
    int bar_h;          /* top bar / safe notch zone height */
    int rim;            /* outer aluminum rim thickness (MBP) */
    int gasket;         /* recessed black rubber gasket thickness (MBP) */
    int inset_x, inset_y; /* desktop visible around a non-widescreen capture */
    int bez_x;          /* glass bezel side/top thickness (MBP) */
    int hinge_h;        /* recessed dark hinge slot height (MBP) */
    int base_x, base_y, base_w, base_h;
    int deck_h, under_h; /* upper flat front face & lower tapered underbody (MBP) */
    int foot_h;
    int stack_step;
} BtLayout;

static inline float bt_sqrtf(float x)
{
    return _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(x)));
}

static inline float bt_absf(float x) { return x < 0.f ? -x : x; }
static inline float bt_clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline uint8_t bt_clamp_u8(int v) { return (uint8_t)CLAMPI(v, 0, 255); }

static inline float bt_sdf_rbox(float px, float py, float cx, float cy, float hx, float hy, float rad)
{
    if (rad < 0.f)
        rad = 0.f;
    float qx = bt_absf(px - cx) - (hx - rad);
    float qy = bt_absf(py - cy) - (hy - rad);
    float ox = qx > 0.f ? qx : 0.f;
    float oy = qy > 0.f ? qy : 0.f;
    float inside = qx > qy ? qx : qy;
    if (inside > 0.f)
        inside = 0.f;
    return bt_sqrtf(ox * ox + oy * oy) + inside - rad;
}

static inline uint32_t bt_blend_rgb(uint32_t bg, uint32_t fg, uint32_t a)
{
    if (a >= 255u)
        return 0xFF000000u | (fg & 0xFFFFFFu);
    if (!a)
        return bg;
    uint32_t inv = 255u - a;
    uint32_t r = (((fg >> 16) & 255u) * a + ((bg >> 16) & 255u) * inv + 127u) / 255u;
    uint32_t g = (((fg >> 8) & 255u) * a + ((bg >> 8) & 255u) * inv + 127u) / 255u;
    uint32_t b = ((fg & 255u) * a + (bg & 255u) * inv + 127u) / 255u;
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

static inline uint32_t bt_over_pixel(uint32_t dst, uint32_t sr, uint32_t sg, uint32_t sb, uint32_t cov)
{
    if (cov >= 255u)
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

static inline void bt_fill_rrect(uint32_t *px, int stride, int w, int h, int bx, int by, int bw, int bh,
                                 float rad, uint32_t rgb, uint32_t alpha)
{
    if (bw <= 0 || bh <= 0 || alpha == 0)
        return;
    float mr = (float)MINI(bw, bh) * 0.5f;
    if (rad > mr)
        rad = mr;
    float cx = (float)bx + (float)bw * 0.5f, cy = (float)by + (float)bh * 0.5f;
    float hx = (float)bw * 0.5f, hy = (float)bh * 0.5f;
    uint32_t sr = (rgb >> 16) & 255u, sg = (rgb >> 8) & 255u, sb = rgb & 255u;
    int y0 = MAXI(0, by - 1), y1 = MINI(h, by + bh + 1);
    int x0 = MAXI(0, bx - 1), x1 = MINI(w, bx + bw + 1);
    for (int y = y0; y < y1; y++) {
        uint32_t *row = px + (size_t)y * stride;
        for (int x = x0; x < x1; x++) {
            float d = bt_sdf_rbox((float)x + 0.5f, (float)y + 0.5f, cx, cy, hx, hy, rad);
            float cov = bt_clampf(0.5f - d, 0.f, 1.f);
            if (cov > 0.f) {
                uint32_t a = (uint32_t)(cov * (float)alpha + 0.5f);
                row[x] = bt_over_pixel(row[x], sr, sg, sb, a);
            }
        }
    }
}

static inline void bt_fill_circle(uint32_t *px, int stride, int w, int h,
                                  float cx, float cy, float r, uint32_t rgb, uint32_t alpha)
{
    if (r <= 0.f || alpha == 0)
        return;
    uint32_t sr = (rgb >> 16) & 255u, sg = (rgb >> 8) & 255u, sb = rgb & 255u;
    int y0 = MAXI(0, (int)(cy - r - 1.5f)), y1 = MINI(h, (int)(cy + r + 2.f));
    int x0 = MAXI(0, (int)(cx - r - 1.5f)), x1 = MINI(w, (int)(cx + r + 2.f));
    for (int y = y0; y < y1; y++) {
        float dy = (float)y + 0.5f - cy;
        uint32_t *row = px + (size_t)y * stride;
        for (int x = x0; x < x1; x++) {
            float dx = (float)x + 0.5f - cx;
            float d = bt_sqrtf(dx * dx + dy * dy) - r;
            float cov = bt_clampf(0.5f - d, 0.f, 1.f);
            if (cov > 0.f) {
                uint32_t a = (uint32_t)(cov * (float)alpha + 0.5f);
                row[x] = bt_over_pixel(row[x], sr, sg, sb, a);
            }
        }
    }
}

/* beautify.c */
void bt_sanitize_prefs(const BeautifyPrefs *in, BeautifyPrefs *out);
bool bt_preset_is_alpha(int preset);
void bt_render_bg(uint32_t *px, int stride, int w, int h, int preset);
void bt_render_checker(uint32_t *px, int stride, int w, int h, bool dark, int cell);
void bt_shadow_box(uint32_t *canvas, int stride, int cw, int ch,
                   int bx, int by, int bw, int bh, float rad,
                   int blur_r, int max_alpha, uint32_t shadow_rgb, bool alpha_bg);
void bt_shadow_ellipse(uint32_t *canvas, int stride, int cw, int ch,
                       float cx, float cy, float rx, float ry,
                       int max_alpha, uint32_t shadow_rgb, bool alpha_bg);
void bt_shadow_dual(uint32_t *canvas, int stride, int cw, int ch,
                    int bx, int by, int bw, int bh, float rad,
                    int pad, int preset);

void bt_draw_card(uint32_t *canvas, int stride, const BtLayout *lay, const uint32_t *src, int sstride,
                  float rad_top, float rad_bot, bool native_window);

/* beautify_frame.c */
bool bt_frame_layout(int sw, int sh, const BeautifyPrefs *prefs, int pad_override, BtLayout *lay);
void bt_frame_draw_shadow(uint32_t *canvas, int stride, const BtLayout *lay, const BeautifyPrefs *prefs);
void bt_frame_draw(uint32_t *canvas, int cstride, const BtLayout *lay,
                   const uint32_t *src, int sstride, const BeautifyPrefs *prefs);
