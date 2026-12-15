/* Cached 32bpp alpha HCURSOR for the pencil tool (crosshair + brush circle). */
#include "overlay/ov_cursor.h"
#include "core/config.h"
#include <math.h>
#include <xmmintrin.h>

static HCURSOR g_pen_cur;
static int g_pen_mode = -1;
static int g_pen_px = -1;
static uint32_t g_pen_rgb;
static int g_pen_scale_q = -1;

static float cur_sqrt(float x)
{
    return _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(x > 0.f ? x : 0.f)));
}

static float clamp01(float x)
{
    return x < 0.f ? 0.f : x > 1.f ? 1.f : x;
}

typedef struct {
    float r, g, b, a; /* premultiplied while compositing */
} CurPx;

static void cur_over(CurPx *dst, uint32_t rgb, float alpha)
{
    alpha = clamp01(alpha);
    if (alpha <= 0.001f)
        return;
    float sr = (float)((rgb >> 16) & 0xFFu) * (1.f / 255.f);
    float sg = (float)((rgb >> 8) & 0xFFu) * (1.f / 255.f);
    float sb = (float)(rgb & 0xFFu) * (1.f / 255.f);
    float inv = 1.f - alpha;
    dst->r = sr * alpha + dst->r * inv;
    dst->g = sg * alpha + dst->g * inv;
    dst->b = sb * alpha + dst->b * inv;
    dst->a = alpha + dst->a * inv;
}

static uint32_t cur_pack_bgra(CurPx p)
{
    int a = (int)lroundf(clamp01(p.a) * 255.f);
    if (a <= 0)
        return 0;
    float inv_a = p.a > 1e-4f ? (1.f / p.a) : 0.f;
    int r = CLAMPI((int)lroundf(clamp01(p.r * inv_a) * 255.f), 0, 255);
    int g = CLAMPI((int)lroundf(clamp01(p.g * inv_a) * 255.f), 0, 255);
    int b = CLAMPI((int)lroundf(clamp01(p.b * inv_a) * 255.f), 0, 255);
    return ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

void ov_pen_cursor_free(void)
{
    if (g_pen_cur) {
        DestroyIcon(g_pen_cur);
        g_pen_cur = NULL;
    }
    g_pen_mode = -1;
    g_pen_px = -1;
    g_pen_scale_q = -1;
}

HCURSOR ov_pen_cursor_get(int mode, int phys_px, uint32_t rgb, float scale)
{
    if (mode == ANNO_CUR_CROSS)
        return NULL;
    if (mode != ANNO_CUR_CROSS_DOT && mode != ANNO_CUR_DOT)
        mode = ANNO_CUR_CROSS_DOT;
    if (scale <= 0.f)
        scale = 1.f;

    int diam = CLAMPI(phys_px, 4, 128);
    rgb &= 0xFFFFFFu;
    int scale_q = (int)lroundf(scale * 100.f);
    if (g_pen_cur && g_pen_mode == mode && g_pen_px == diam && g_pen_rgb == rgb && g_pen_scale_q == scale_q)
        return g_pen_cur;

    ov_pen_cursor_free();

    int arm = (mode == ANNO_CUR_CROSS_DOT) ? CLAMPI((int)lroundf(8.f * scale), 6, 20) : 0;
    int half = MAXI(diam / 2 + 3, arm + 2);
    if (half > 72)
        half = 72;
    int side = half * 2 + 1;

    BITMAPINFO bi = {0};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = side;
    bi.bmiHeader.biHeight = -side;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    uint32_t *bits = NULL;
    HBITMAP color_bmp = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
    if (!color_bmp || !bits) {
        if (color_bmp)
            DeleteObject(color_bmp);
        return NULL;
    }

    int mask_stride = ((side + 15) / 16) * 2;
    uint8_t *mask_bits = mem_alloc((size_t)mask_stride * (size_t)side);
    if (!mask_bits) {
        DeleteObject(color_bmp);
        return NULL;
    }

    float cx = (float)half + 0.5f;
    float cy = (float)half + 0.5f;
    float rad = (float)diam * 0.5f;

    for (int y = 0; y < side; ++y) {
        float dy = ((float)y + 0.5f) - cy;
        int iy = y - half;
        int ay = iy < 0 ? -iy : iy;
        uint32_t *row = bits + (size_t)y * (size_t)side;
        for (int x = 0; x < side; ++x) {
            float dx = ((float)x + 0.5f) - cx;
            int ix = x - half;
            int ax = ix < 0 ? -ix : ix;
            float dist = cur_sqrt(dx * dx + dy * dy);
            CurPx px = {0};

            /* Outer dark contrast ring + crisp white ring + subtle stroke-color inner tint. */
            float d_dark = fabsf(dist - (rad + 0.9f));
            if (d_dark < 1.15f)
                cur_over(&px, 0x000000u, (1.15f - d_dark) * 0.82f);

            float d_light = fabsf(dist - rad);
            if (d_light < 1.05f)
                cur_over(&px, 0xFFFFFFu, (1.05f - d_light) * 0.94f);

            if (rad >= 3.f) {
                float d_tint = fabsf(dist - (rad - 1.0f));
                if (d_tint < 0.95f)
                    cur_over(&px, rgb, (0.95f - d_tint) * 0.65f);
            } else if (dist < rad + 0.35f) {
                cur_over(&px, rgb, clamp01(rad + 0.35f - dist) * 0.72f);
            }

            if (mode == ANNO_CUR_CROSS_DOT) {
                bool on_h_halo = (ay <= 1 && ax <= arm + 1);
                bool on_v_halo = (ax <= 1 && ay <= arm + 1);
                if (on_h_halo || on_v_halo)
                    cur_over(&px, 0x000000u, 0.78f);

                bool on_h_core = (ay == 0 && ax <= arm);
                bool on_v_core = (ax == 0 && ay <= arm);
                if (on_h_core || on_v_core)
                    cur_over(&px, 0xFFFFFFu, 0.98f);
            }

            row[x] = cur_pack_bgra(px);
        }
    }

    HBITMAP mask_bmp = CreateBitmap(side, side, 1, 1, mask_bits);
    mem_free(mask_bits);
    if (!mask_bmp) {
        DeleteObject(color_bmp);
        return NULL;
    }

    ICONINFO ii = {0};
    ii.fIcon = FALSE;
    ii.xHotspot = (DWORD)half;
    ii.yHotspot = (DWORD)half;
    ii.hbmMask = mask_bmp;
    ii.hbmColor = color_bmp;
    HCURSOR hcur = (HCURSOR)CreateIconIndirect(&ii);
    DeleteObject(mask_bmp);
    DeleteObject(color_bmp);

    if (hcur) {
        g_pen_cur = hcur;
        g_pen_mode = mode;
        g_pen_px = diam;
        g_pen_rgb = rgb;
        g_pen_scale_q = scale_q;
    }
    return hcur;
}
