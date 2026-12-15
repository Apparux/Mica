/* Fast SDF anti-aliased rounded chrome primitives on 32bpp BGRA/BGRX Surf targets.
 * Uses only SSE intrinsics and integer arithmetic (no CRT dependency). */
#include "ui/ui_chrome.h"
#include <math.h>
#include <xmmintrin.h>

static inline float uc_absf(float x) { return x < 0.f ? -x : x; }
static inline float uc_minf(float a, float b) { return a < b ? a : b; }
static inline float uc_maxf(float a, float b) { return a > b ? a : b; }
static inline float uc_clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }
static inline float uc_sqrtf(float x) { return _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(x > 0.f ? x : 0.f))); }
static inline int uc_floori(float x) { int i = (int)x; return (float)i > x ? i - 1 : i; }
static inline int uc_ceili(float x) { int i = (int)x; return (float)i < x ? i + 1 : i; }

/* Signed distance from pixel center (x+0.5, y+0.5) to rounded rect r.
 * Negative inside, 0 on boundary, positive outside. */
static inline float uc_sdf_round(int x, int y, float cx, float cy, float hw, float hh, float rad)
{
    float qx = uc_absf((float)x + 0.5f - cx) - (hw - rad);
    float qy = uc_absf((float)y + 0.5f - cy) - (hh - rad);
    if (qx > 0.f && qy > 0.f)
        return uc_sqrtf(qx * qx + qy * qy) - rad;
    return uc_maxf(qx, qy) - rad;
}

/* Porter-Duff S over D in premultiplied space (straight RGB input col, alpha 0..255). */
static inline void uc_pm_blend(uint32_t *dst, uint32_t col, int a)
{
    if (a <= 0)
        return;
    if (a >= 255) {
        *dst = 0xFF000000u | (col & 0xFFFFFFu);
        return;
    }
    uint32_t sr = (col >> 16) & 255u, sg = (col >> 8) & 255u, sb = col & 255u;
    uint32_t d = *dst;
    uint32_t da = d >> 24, dr = (d >> 16) & 255u, dg = (d >> 8) & 255u, db = d & 255u;
    uint32_t ia = (uint32_t)(255 - a);
    uint32_t oa = (uint32_t)a + (da * ia + 127u) / 255u;
    uint32_t or_ = (sr * (uint32_t)a + dr * ia + 127u) / 255u;
    uint32_t og = (sg * (uint32_t)a + dg * ia + 127u) / 255u;
    uint32_t ob = (sb * (uint32_t)a + db * ia + 127u) / 255u;
    *dst = (oa << 24) | (or_ << 16) | (og << 8) | ob;
}

static inline uint32_t uc_premul_mix(uint32_t c1, float w1, uint32_t c2, float w2, float a_tot)
{
    int a = (int)(a_tot * 255.f + 0.5f);
    if (a <= 0)
        return 0u;
    if (a > 255)
        a = 255;
    float r = (float)((c1 >> 16) & 255u) * w1 + (float)((c2 >> 16) & 255u) * w2;
    float g = (float)((c1 >> 8) & 255u) * w1 + (float)((c2 >> 8) & 255u) * w2;
    float b = (float)(c1 & 255u) * w1 + (float)(c2 & 255u) * w2;
    uint32_t ir = (uint32_t)CLAMPI((int)(r + 0.5f), 0, 255);
    uint32_t ig = (uint32_t)CLAMPI((int)(g + 0.5f), 0, 255);
    uint32_t ib = (uint32_t)CLAMPI((int)(b + 0.5f), 0, 255);
    return ((uint32_t)a << 24) | (ir << 16) | (ig << 8) | ib;
}

static void round_panel_ex(const Surf *s, RECT r, float radius, float border_w,
                           uint32_t fill, uint32_t border, bool dc_premul)
{
    if (!s || !s->px || rect_empty(&r))
        return;
    RECT cl = rect_isect(r, s->clip);
    if (rect_empty(&cl))
        return;

    float hw = (float)(r.right - r.left) * 0.5f;
    float hh = (float)(r.bottom - r.top) * 0.5f;
    float cx = (float)r.left + hw;
    float cy = (float)r.top + hh;
    float rad = uc_clampf(radius, 0.f, uc_minf(hw, hh));
    float bw = border_w > 0.f ? border_w : 0.f;

    uint32_t fill_px = 0xFF000000u | (fill & 0xFFFFFFu);
    uint32_t bdr_px = 0xFF000000u | (border & 0xFFFFFFu);

    int pad = uc_ceili(uc_maxf(rad, bw + 1.f));
    int y_in0 = CLAMPI(r.top + pad, cl.top, cl.bottom);
    int y_in1 = CLAMPI(r.bottom - pad, y_in0, cl.bottom);

    /* Fast path for purely interior rows if radius and border fit inside. */
    int bw_c = uc_ceili(bw + 0.5f);
    int x_mid0 = CLAMPI(r.left + bw_c, cl.left, cl.right);
    int x_mid1 = CLAMPI(r.right - bw_c, x_mid0, cl.right);

    for (int y = cl.top; y < cl.bottom; ++y) {
        uint32_t *row = surf_at(s, cl.left, y);
        bool mid_y = (y >= y_in0 && y < y_in1);

        for (int x = cl.left; x < cl.right; ++x, ++row) {
            if (mid_y && x == x_mid0 && x_mid1 > x_mid0) {
                int span = x_mid1 - x_mid0;
                for (int k = 0; k < span; ++k)
                    row[k] = fill_px;
                row += span - 1;
                x = x_mid1 - 1;
                continue;
            }
            float sd = uc_sdf_round(x, y, cx, cy, hw, hh, rad);
            float cov_out = uc_clampf(0.5f - sd, 0.f, 1.f);
            if (cov_out <= 0.f) {
                if (dc_premul)
                    *row = 0u;
                continue;
            }
            float cov_in = bw > 0.f ? uc_clampf(0.5f - bw - sd, 0.f, 1.f) : cov_out;
            if (cov_in >= 1.f) {
                *row = fill_px;
                continue;
            }
            float f_w = cov_in;
            float b_w = cov_out - cov_in;
            if (b_w <= 0.f && f_w >= 1.f) {
                *row = fill_px;
            } else if (f_w <= 0.f && b_w >= 1.f) {
                *row = bdr_px;
            } else if (dc_premul) {
                *row = uc_premul_mix(border, b_w, fill, f_w, cov_out);
            } else {
                uint32_t d = *row;
                float bg_w = 1.f - cov_out;
                float rr = (float)((border >> 16) & 255u) * b_w + (float)((fill >> 16) & 255u) * f_w +
                           (float)((d >> 16) & 255u) * bg_w;
                float gg = (float)((border >> 8) & 255u) * b_w + (float)((fill >> 8) & 255u) * f_w +
                           (float)((d >> 8) & 255u) * bg_w;
                float bb = (float)(border & 255u) * b_w + (float)(fill & 255u) * f_w +
                           (float)(d & 255u) * bg_w;
                uint32_t ir = (uint32_t)CLAMPI((int)(rr + 0.5f), 0, 255);
                uint32_t ig = (uint32_t)CLAMPI((int)(gg + 0.5f), 0, 255);
                uint32_t ib = (uint32_t)CLAMPI((int)(bb + 0.5f), 0, 255);
                *row = 0xFF000000u | (ir << 16) | (ig << 8) | ib;
            }
        }
    }
}

void ui_round_fill(const Surf *s, RECT r, float radius, uint32_t col, int alpha)
{
    if (!s || !s->px || rect_empty(&r) || alpha <= 0)
        return;
    RECT cl = rect_isect(r, s->clip);
    if (rect_empty(&cl))
        return;

    int max_a = CLAMPI(alpha, 0, 255);
    float hw = (float)(r.right - r.left) * 0.5f;
    float hh = (float)(r.bottom - r.top) * 0.5f;
    float cx = (float)r.left + hw;
    float cy = (float)r.top + hh;
    float rad = uc_clampf(radius, 0.f, uc_minf(hw, hh));

    int pad = uc_ceili(rad);
    int x_in0 = CLAMPI(r.left + pad, cl.left, cl.right);
    int x_in1 = CLAMPI(r.right - pad, x_in0, cl.right);
    int y_in0 = CLAMPI(r.top + pad, cl.top, cl.bottom);
    int y_in1 = CLAMPI(r.bottom - pad, y_in0, cl.bottom);

    for (int y = cl.top; y < cl.bottom; ++y) {
        uint32_t *row = surf_at(s, cl.left, y);
        bool mid_y = (y >= y_in0 && y < y_in1);
        int inner_l = mid_y ? cl.left : x_in0;
        int inner_r = mid_y ? cl.right : x_in1;

        for (int x = cl.left; x < cl.right; ++x, ++row) {
            if (x == inner_l && inner_r > inner_l) {
                int span = inner_r - inner_l;
                if (max_a == 255) {
                    uint32_t px = 0xFF000000u | (col & 0xFFFFFFu);
                    for (int k = 0; k < span; ++k)
                        row[k] = px;
                } else {
                    for (int k = 0; k < span; ++k)
                        uc_pm_blend(row + k, col, max_a);
                }
                row += span - 1;
                x = inner_r - 1;
                continue;
            }
            float sd = uc_sdf_round(x, y, cx, cy, hw, hh, rad);
            float cov = uc_clampf(0.5f - sd, 0.f, 1.f);
            if (cov > 0.f)
                uc_pm_blend(row, col, (int)(cov * (float)max_a + 0.5f));
        }
    }
}

void ui_round_border(const Surf *s, RECT r, float radius, float width, uint32_t col, int alpha)
{
    if (!s || !s->px || rect_empty(&r) || width <= 0.f || alpha <= 0)
        return;
    RECT cl = rect_isect(r, s->clip);
    if (rect_empty(&cl))
        return;

    int max_a = CLAMPI(alpha, 0, 255);
    float hw = (float)(r.right - r.left) * 0.5f;
    float hh = (float)(r.bottom - r.top) * 0.5f;
    float cx = (float)r.left + hw;
    float cy = (float)r.top + hh;
    float rad = uc_clampf(radius, 0.f, uc_minf(hw, hh));

    int pad = uc_ceili(uc_maxf(rad, width + 1.f));
    int x_in0 = CLAMPI(r.left + pad, cl.left, cl.right);
    int x_in1 = CLAMPI(r.right - pad, x_in0, cl.right);
    int y_in0 = CLAMPI(r.top + pad, cl.top, cl.bottom);
    int y_in1 = CLAMPI(r.bottom - pad, y_in0, cl.bottom);

    for (int y = cl.top; y < cl.bottom; ++y) {
        uint32_t *row = surf_at(s, cl.left, y);
        bool mid_y = (y >= y_in0 && y < y_in1);
        for (int x = cl.left; x < cl.right; ++x, ++row) {
            if (mid_y && x == x_in0 && x_in1 > x_in0) {
                row += (x_in1 - x_in0) - 1;
                x = x_in1 - 1;
                continue;
            }
            float sd = uc_sdf_round(x, y, cx, cy, hw, hh, rad);
            float cov = uc_clampf(0.5f - sd, 0.f, 1.f) - uc_clampf(0.5f - width - sd, 0.f, 1.f);
            if (cov > 0.f)
                uc_pm_blend(row, col, (int)(cov * (float)max_a + 0.5f));
        }
    }
}

void ui_round_panel(const Surf *s, RECT r, float radius, uint32_t fill, uint32_t border, bool dc_premul)
{
    round_panel_ex(s, r, radius, 1.0f, fill, border, dc_premul);
}

void ui_handle_draw(const Surf *s, RECT r, float radius, float border_w, uint32_t fill, uint32_t border,
                    bool dc_premul)
{
    (void)radius;
    if (!s || !s->px || rect_empty(&r))
        return;
    RECT cl = rect_isect(r, s->clip);
    if (rect_empty(&cl))
        return;

    float hw = (float)(r.right - r.left) * 0.5f;
    float hh = (float)(r.bottom - r.top) * 0.5f;
    float cx = (float)r.left + hw;
    float cy = (float)r.top + hh;
    float half = uc_minf(hw, hh);
    float sc = uc_maxf(0.75f, half / 6.0f);
    float r_knob = uc_maxf(2.0f, half - 1.5f * sc);
    float r_halo = half - 0.25f;
    float bw = uc_minf(border_w > 0.f ? border_w : 1.75f * sc, r_knob);
    float r_in = r_knob - bw;

    uint32_t fill_px = 0xFF000000u | (fill & 0xFFFFFFu);
    float fr = (float)((fill >> 16) & 255u);
    float fg = (float)((fill >> 8) & 255u);
    float fb = (float)(fill & 255u);
    float br = (float)((border >> 16) & 255u);
    float bg_c = (float)((border >> 8) & 255u);
    float bb = (float)(border & 255u);
    const float hr = 15.f, hg = 23.f, hb = 42.f;

    for (int y = cl.top; y < cl.bottom; ++y) {
        float dy = (float)y + 0.5f - cy;
        uint32_t *row = surf_at(s, cl.left, y);
        for (int x = cl.left; x < cl.right; ++x, ++row) {
            float dx = (float)x + 0.5f - cx;
            float d = uc_sqrtf(dx * dx + dy * dy);
            float cov_out = uc_clampf(r_knob + 0.5f - d, 0.f, 1.f);
            float cov_in = bw > 0.f ? uc_clampf(r_in + 0.5f - d, 0.f, 1.f) : cov_out;
            if (cov_in >= 1.f) {
                *row = fill_px;
                continue;
            }
            float halo_a = 0.f;
            if (d < r_halo && r_halo > r_knob) {
                float t = uc_clampf((r_halo - d) / (r_halo - r_knob), 0.f, 1.f);
                halo_a = 0.24f * t * t;
            }
            float h_w = (1.f - cov_out) * halo_a;
            float a_tot = cov_out + h_w;
            if (a_tot <= 0.f)
                continue;

            float f_w = cov_in;
            float b_w = cov_out - cov_in;
            float sr = fr * f_w + br * b_w + hr * h_w;
            float sg = fg * f_w + bg_c * b_w + hg * h_w;
            float sb = fb * f_w + bb * b_w + hb * h_w;
            uint32_t dst = *row;
            float inv_a = 1.f - a_tot;

            if (dc_premul) {
                uint32_t da = dst >> 24;
                float oa = a_tot * 255.f + (float)da * inv_a;
                int ia = CLAMPI((int)(oa + 0.5f), 0, 255);
                if (ia <= 0) {
                    *row = 0u;
                    continue;
                }
                int ir = CLAMPI((int)(sr + (float)((dst >> 16) & 255u) * inv_a + 0.5f), 0, ia);
                int ig = CLAMPI((int)(sg + (float)((dst >> 8) & 255u) * inv_a + 0.5f), 0, ia);
                int ib = CLAMPI((int)(sb + (float)(dst & 255u) * inv_a + 0.5f), 0, ia);
                *row = ((uint32_t)ia << 24) | ((uint32_t)ir << 16) | ((uint32_t)ig << 8) | (uint32_t)ib;
            } else {
                int ir = CLAMPI((int)(sr + (float)((dst >> 16) & 255u) * inv_a + 0.5f), 0, 255);
                int ig = CLAMPI((int)(sg + (float)((dst >> 8) & 255u) * inv_a + 0.5f), 0, 255);
                int ib = CLAMPI((int)(sb + (float)(dst & 255u) * inv_a + 0.5f), 0, 255);
                *row = 0xFF000000u | ((uint32_t)ir << 16) | ((uint32_t)ig << 8) | (uint32_t)ib;
            }
        }
    }
}

void ui_round_mask_alpha(const Surf *s, RECT r, float radius, int max_alpha)
{
    if (!s || !s->px || rect_empty(&r))
        return;
    RECT cl = rect_isect(r, s->clip);
    if (rect_empty(&cl))
        return;

    int max_a = CLAMPI(max_alpha, 0, 255);
    float hw = (float)(r.right - r.left) * 0.5f;
    float hh = (float)(r.bottom - r.top) * 0.5f;
    float cx = (float)r.left + hw;
    float cy = (float)r.top + hh;
    float rad = uc_clampf(radius, 0.f, uc_minf(hw, hh));

    int pad = uc_ceili(rad);
    int x_in0 = CLAMPI(r.left + pad, cl.left, cl.right);
    int x_in1 = CLAMPI(r.right - pad, x_in0, cl.right);
    int y_in0 = CLAMPI(r.top + pad, cl.top, cl.bottom);
    int y_in1 = CLAMPI(r.bottom - pad, y_in0, cl.bottom);

    for (int y = cl.top; y < cl.bottom; ++y) {
        uint32_t *row = surf_at(s, cl.left, y);
        bool mid_y = (y >= y_in0 && y < y_in1);
        int inner_l = mid_y ? cl.left : x_in0;
        int inner_r = mid_y ? cl.right : x_in1;

        for (int x = cl.left; x < cl.right; ++x, ++row) {
            if (x == inner_l && inner_r > inner_l) {
                int span = inner_r - inner_l;
                if (max_a >= 255) {
                    for (int k = 0; k < span; ++k)
                        row[k] |= 0xFF000000u;
                } else {
                    for (int k = 0; k < span; ++k) {
                        uint32_t p = row[k];
                        uint32_t pr = (((p >> 16) & 255u) * (uint32_t)max_a + 127u) / 255u;
                        uint32_t pg = (((p >> 8) & 255u) * (uint32_t)max_a + 127u) / 255u;
                        uint32_t pb = ((p & 255u) * (uint32_t)max_a + 127u) / 255u;
                        row[k] = ((uint32_t)max_a << 24) | (pr << 16) | (pg << 8) | pb;
                    }
                }
                row += span - 1;
                x = inner_r - 1;
                continue;
            }
            float sd = uc_sdf_round(x, y, cx, cy, hw, hh, rad);
            float cov = uc_clampf(0.5f - sd, 0.f, 1.f);
            if (cov <= 0.f) {
                *row = 0u;
                continue;
            }
            if (cov >= 1.f) {
                if (max_a >= 255) {
                    *row |= 0xFF000000u;
                } else {
                    uint32_t p = *row;
                    uint32_t pr = (((p >> 16) & 255u) * (uint32_t)max_a + 127u) / 255u;
                    uint32_t pg = (((p >> 8) & 255u) * (uint32_t)max_a + 127u) / 255u;
                    uint32_t pb = ((p & 255u) * (uint32_t)max_a + 127u) / 255u;
                    *row = ((uint32_t)max_a << 24) | (pr << 16) | (pg << 8) | pb;
                }
                continue;
            }
            /* Corner AA pixel (0 < cov < 1): preserve already-premultiplied ui_round_panel
             * edge when 0 < da < 255; premultiply if GDI cleared alpha (da == 0) or an
             * opaque draw overwrote it (da == 255). */
            uint32_t p = *row;
            uint32_t da = p >> 24;
            if (da == 0u) {
                if (p == 0u) {
                    *row = 0u;
                } else {
                    uint32_t a = (uint32_t)(cov * (float)max_a + 0.5f);
                    uint32_t pr = (((p >> 16) & 255u) * a + 127u) / 255u;
                    uint32_t pg = (((p >> 8) & 255u) * a + 127u) / 255u;
                    uint32_t pb = ((p & 255u) * a + 127u) / 255u;
                    *row = (a << 24) | (pr << 16) | (pg << 8) | pb;
                }
            } else if (da == 255u) {
                uint32_t a = (uint32_t)(cov * (float)max_a + 0.5f);
                uint32_t pr = (((p >> 16) & 255u) * a + 127u) / 255u;
                uint32_t pg = (((p >> 8) & 255u) * a + 127u) / 255u;
                uint32_t pb = ((p & 255u) * a + 127u) / 255u;
                *row = (a << 24) | (pr << 16) | (pg << 8) | pb;
            } else if (max_a < 255) {
                uint32_t a = (da * (uint32_t)max_a + 127u) / 255u;
                uint32_t pr = (((p >> 16) & 255u) * (uint32_t)max_a + 127u) / 255u;
                uint32_t pg = (((p >> 8) & 255u) * (uint32_t)max_a + 127u) / 255u;
                uint32_t pb = ((p & 255u) * (uint32_t)max_a + 127u) / 255u;
                *row = (a << 24) | (pr << 16) | (pg << 8) | pb;
            }
        }
    }
}

void ui_swatch_draw(const Surf *s, RECT r, float radius, uint32_t col, uint32_t border,
                    uint32_t ring_in, uint32_t ring_out, bool active, float scale)
{
    if (!s || !s->px || rect_empty(&r))
        return;
    float sc = scale > 0.f ? scale : 1.f;
    float ring_in_w = 2.0f * sc;
    float ring_out_w = 3.5f * sc;
    int expand = active ? uc_ceili(ring_out_w + 1.f) : 1;
    RECT cl = rect_isect(rect_inflate(r, expand), s->clip);
    if (rect_empty(&cl))
        return;

    float hw = (float)(r.right - r.left) * 0.5f;
    float hh = (float)(r.bottom - r.top) * 0.5f;
    float cx = (float)r.left + hw;
    float cy = (float)r.top + hh;
    float rad = uc_clampf(radius, 0.f, uc_minf(hw, hh));

    /* Use the theme border strongly for light/dark edge swatches matching the bar,
     * and a subtle slate tint for saturated swatches. */
    uint32_t cr = (col >> 16) & 255u, cg = (col >> 8) & 255u, cb = col & 255u;
    uint32_t luma = (cr * 3u + cg * 6u + cb) / 10u;
    uint32_t br = (border >> 16) & 255u, bg_c = (border >> 8) & 255u, bb = border & 255u;
    uint32_t edge_col;
    if (luma > 225u || luma < 32u) {
        edge_col = border & 0xFFFFFFu;
    } else {
        /* Blend 22% border tint into swatch color for clean non-chalky framing. */
        uint32_t er = (cr * 199u + br * 56u + 127u) / 255u;
        uint32_t eg = (cg * 199u + bg_c * 56u + 127u) / 255u;
        uint32_t eb = (cb * 199u + bb * 56u + 127u) / 255u;
        edge_col = (er << 16) | (eg << 8) | eb;
    }

    for (int y = cl.top; y < cl.bottom; ++y) {
        uint32_t *row = surf_at(s, cl.left, y);
        for (int x = cl.left; x < cl.right; ++x, ++row) {
            float sd = uc_sdf_round(x, y, cx, cy, hw, hh, rad);
            float cov_sw = uc_clampf(0.5f - sd, 0.f, 1.f);
            float cov_fill = uc_clampf(-0.5f - sd, 0.f, 1.f);
            float c_bdr = cov_sw - cov_fill;
            float c_in = 0.f, c_out = 0.f, cov_tot = cov_sw;

            if (active) {
                float cov_ring_in = uc_clampf(0.5f + ring_in_w - sd, 0.f, 1.f);
                float cov_ring_out = uc_clampf(0.5f + ring_out_w - sd, 0.f, 1.f);
                c_in = cov_ring_in - cov_sw;
                c_out = cov_ring_out - cov_ring_in;
                cov_tot = cov_ring_out;
            }
            if (cov_tot <= 0.f)
                continue;
            if (cov_fill >= 1.f) {
                *row = 0xFF000000u | (col & 0xFFFFFFu);
                continue;
            }

            uint32_t d = *row;
            float bg_w = 1.f - cov_tot;
            float rr = (float)cr * cov_fill + (float)((edge_col >> 16) & 255u) * c_bdr +
                       (float)((ring_in >> 16) & 255u) * c_in + (float)((ring_out >> 16) & 255u) * c_out +
                       (float)((d >> 16) & 255u) * bg_w;
            float gg = (float)cg * cov_fill + (float)((edge_col >> 8) & 255u) * c_bdr +
                       (float)((ring_in >> 8) & 255u) * c_in + (float)((ring_out >> 8) & 255u) * c_out +
                       (float)((d >> 8) & 255u) * bg_w;
            float bb_v = (float)cb * cov_fill + (float)(edge_col & 255u) * c_bdr +
                         (float)(ring_in & 255u) * c_in + (float)(ring_out & 255u) * c_out +
                         (float)(d & 255u) * bg_w;
            uint32_t ir = (uint32_t)CLAMPI((int)(rr + 0.5f), 0, 255);
            uint32_t ig = (uint32_t)CLAMPI((int)(gg + 0.5f), 0, 255);
            uint32_t ib = (uint32_t)CLAMPI((int)(bb_v + 0.5f), 0, 255);
            *row = 0xFF000000u | (ir << 16) | (ig << 8) | ib;
        }
    }
}

void ui_size_dot_draw(const Surf *s, float cx, float cy, float r, uint32_t col,
                      uint32_t halo_col, float halo_w, bool active)
{
    if (!s || !s->px || r <= 0.f)
        return;
    float hw = (active && halo_w > 0.f) ? halo_w : 0.f;
    float r_tot = r + hw;
    int x0 = MAXI(s->clip.left, uc_floori(cx - r_tot - 1.f));
    int y0 = MAXI(s->clip.top, uc_floori(cy - r_tot - 1.f));
    int x1 = MINI(s->clip.right, uc_ceili(cx + r_tot + 1.f));
    int y1 = MINI(s->clip.bottom, uc_ceili(cy + r_tot + 1.f));
    if (x0 >= x1 || y0 >= y1)
        return;

    for (int y = y0; y < y1; ++y) {
        float dy = (float)y + 0.5f - cy;
        uint32_t *row = surf_at(s, x0, y);
        for (int x = x0; x < x1; ++x, ++row) {
            float dx = (float)x + 0.5f - cx;
            float d = uc_sqrtf(dx * dx + dy * dy);
            float cov_dot = uc_clampf(r + 0.5f - d, 0.f, 1.f);
            float cov_tot = hw > 0.f ? uc_clampf(r_tot + 0.5f - d, 0.f, 1.f) : cov_dot;
            float cov_halo = cov_tot - cov_dot;
            if (cov_tot <= 0.f)
                continue;
            if (cov_dot >= 1.f) {
                *row = 0xFF000000u | (col & 0xFFFFFFu);
                continue;
            }
            uint32_t dst = *row;
            float bg_w = 1.f - cov_tot;
            float rr = (float)((col >> 16) & 255u) * cov_dot + (float)((halo_col >> 16) & 255u) * cov_halo +
                       (float)((dst >> 16) & 255u) * bg_w;
            float gg = (float)((col >> 8) & 255u) * cov_dot + (float)((halo_col >> 8) & 255u) * cov_halo +
                       (float)((dst >> 8) & 255u) * bg_w;
            float bb = (float)(col & 255u) * cov_dot + (float)(halo_col & 255u) * cov_halo +
                       (float)(dst & 255u) * bg_w;
            uint32_t ir = (uint32_t)CLAMPI((int)(rr + 0.5f), 0, 255);
            uint32_t ig = (uint32_t)CLAMPI((int)(gg + 0.5f), 0, 255);
            uint32_t ib = (uint32_t)CLAMPI((int)(bb + 0.5f), 0, 255);
            *row = 0xFF000000u | (ir << 16) | (ig << 8) | ib;
        }
    }
}

/* ---- shared opaque-surface and Img/ULW chrome primitives ------------------------ */

uint32_t ui_mix_rgb(uint32_t bg, uint32_t fg, float t)
{
    if (t <= 0.f) return bg;
    if (t >= 1.f) return fg;
    int a = (int)(t * 255.f + 0.5f), ia = 255 - a;
    uint32_t r = (((bg >> 16) & 255u) * (uint32_t)ia + ((fg >> 16) & 255u) * (uint32_t)a + 127u) / 255u;
    uint32_t g = (((bg >> 8) & 255u) * (uint32_t)ia + ((fg >> 8) & 255u) * (uint32_t)a + 127u) / 255u;
    uint32_t b = ((bg & 255u) * (uint32_t)ia + (fg & 255u) * (uint32_t)a + 127u) / 255u;
    return (r << 16) | (g << 8) | b;
}

void ui_apply_edit_theme(HWND edit, bool dark, bool high_contrast)
{
    typedef HRESULT(WINAPI *PFN_SetWindowTheme)(HWND, LPCWSTR, LPCWSTR);
    static PFN_SetWindowTheme fn;
    static bool tried;
    if (!tried) {
        tried = true;
        HMODULE u = LoadLibraryW(L"uxtheme.dll");
        if (u)
            fn = (PFN_SetWindowTheme)(void *)GetProcAddress(u, "SetWindowTheme");
    }
    if (fn && !high_contrast)
        fn(edit, dark ? L"DarkMode_Explorer" : L"Explorer", NULL);
}

static void uc_round_sdf_opaque(const Surf *s, RECT r, float radius, float border_w,
                                uint32_t fill, uint32_t border, bool stroke_only)
{
    if (!s || !s->px || r.right <= r.left || r.bottom <= r.top)
        return;
    GdiFlush();
    float cx = (float)(r.left + r.right) * 0.5f, cy = (float)(r.top + r.bottom) * 0.5f;
    float hw = (float)(r.right - r.left) * 0.5f, hh = (float)(r.bottom - r.top) * 0.5f;
    float rad = uc_clampf(radius, 0.f, uc_minf(hw, hh));
    int x0 = MAXI(s->clip.left, (int)r.left - 1), y0 = MAXI(s->clip.top, (int)r.top - 1);
    int x1 = MINI(s->clip.right, (int)r.right + 1), y1 = MINI(s->clip.bottom, (int)r.bottom + 1);
    if (x0 >= x1 || y0 >= y1)
        return;
    for (int y = y0; y < y1; y++) {
        uint32_t *row = surf_at(s, x0, y);
        for (int x = x0; x < x1; x++, row++) {
            float d = uc_sdf_round(x, y, cx, cy, hw, hh, rad);
            float cov_out = uc_clampf(0.5f - d, 0.f, 1.f);
            if (cov_out <= 0.002f)
                continue;
            float cov_in = border_w > 0.f ? uc_clampf(0.5f - d - border_w, 0.f, 1.f) : cov_out;
            uint32_t bg = *row & 0xFFFFFFu;
            if (stroke_only) {
                float ring = cov_out - cov_in;
                if (ring <= 0.002f)
                    continue;
                *row = 0xFF000000u | ui_mix_rgb(bg, border, ring);
            } else {
                uint32_t target = border_w > 0.f ? ui_mix_rgb(border, fill, cov_in / cov_out) : fill;
                *row = 0xFF000000u | ui_mix_rgb(bg, target, cov_out);
            }
        }
    }
}

void ui_round_box(const Surf *s, RECT r, float radius, float border_w, uint32_t fill, uint32_t border)
{
    uc_round_sdf_opaque(s, r, radius, border_w, fill, border, false);
}

void ui_round_stroke(const Surf *s, RECT r, float radius, float width, uint32_t col)
{
    uc_round_sdf_opaque(s, r, radius, width, 0, col, true);
}

static inline uint32_t uc_blend_rgb(uint32_t dst, uint32_t src, int alpha)
{
    int inv = 255 - alpha;
    uint32_t dr = (dst >> 16) & 0xFFu, dg = (dst >> 8) & 0xFFu, db = dst & 0xFFu;
    uint32_t sr = (src >> 16) & 0xFFu, sg = (src >> 8) & 0xFFu, sb = src & 0xFFu;
    uint32_t r = (dr * (uint32_t)inv + sr * (uint32_t)alpha + 127u) / 255u;
    uint32_t g = (dg * (uint32_t)inv + sg * (uint32_t)alpha + 127u) / 255u;
    uint32_t b = (db * (uint32_t)inv + sb * (uint32_t)alpha + 127u) / 255u;
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

static inline uint32_t uc_premul_rgb(uint32_t rgb, int alpha)
{
    if (alpha <= 0)
        return 0u;
    if (alpha >= 255)
        return 0xFF000000u | (rgb & 0xFFFFFFu);
    uint32_t r = (((rgb >> 16) & 0xFFu) * (uint32_t)alpha + 127u) / 255u;
    uint32_t g = (((rgb >> 8) & 0xFFu) * (uint32_t)alpha + 127u) / 255u;
    uint32_t b = ((rgb & 0xFFu) * (uint32_t)alpha + 127u) / 255u;
    return ((uint32_t)alpha << 24) | (r << 16) | (g << 8) | b;
}

static inline float uc_sdf_rrect4(float x, float y, float cx, float cy, float hx, float hy,
                                  float r_tl, float r_tr, float r_bl, float r_br)
{
    float px = x + 0.5f - cx;
    float py = y + 0.5f - cy;
    float rad = (px < 0.f) ? ((py < 0.f) ? r_tl : r_bl) : ((py < 0.f) ? r_tr : r_br);
    float qx = uc_absf(px) - (hx - rad);
    float qy = uc_absf(py) - (hy - rad);
    if (qx > 0.f && qy > 0.f)
        return uc_sqrtf(qx * qx + qy * qy) - rad;
    return uc_maxf(qx, qy) - rad;
}

static inline RECT uc_clamp_clip(const Img *buf, const RECT *clip)
{
    RECT cl = {0, 0, buf->w, buf->h};
    if (clip) {
        if (clip->left > cl.left) cl.left = clip->left;
        if (clip->top > cl.top) cl.top = clip->top;
        if (clip->right < cl.right) cl.right = clip->right;
        if (clip->bottom < cl.bottom) cl.bottom = clip->bottom;
    }
    return cl;
}

void ui_img_rrect_ex(Img *buf, const RECT *clip, float l, float t, float r, float b,
                     float r_tl, float r_tr, float r_bl, float r_br,
                     float ring, uint32_t col, int alpha)
{
    if (!buf || !buf->px || r <= l || b <= t || alpha <= 0)
        return;
    GdiFlush();
    RECT cl = uc_clamp_clip(buf, clip);
    int x0 = MAXI(cl.left, (int)l - 1), y0 = MAXI(cl.top, (int)t - 1);
    int x1 = MINI(cl.right, (int)r + 2), y1 = MINI(cl.bottom, (int)b + 2);
    if (x0 >= x1 || y0 >= y1)
        return;
    float cx = (l + r) * 0.5f, cy = (t + b) * 0.5f;
    float hx = (r - l) * 0.5f, hy = (b - t) * 0.5f;
    float rmax = uc_minf(hx, hy);
    r_tl = uc_clampf(r_tl, 0.f, rmax);
    r_tr = uc_clampf(r_tr, 0.f, rmax);
    r_bl = uc_clampf(r_bl, 0.f, rmax);
    r_br = uc_clampf(r_br, 0.f, rmax);
    int a_max = CLAMPI(alpha, 0, 255);
    uint32_t rgb = col & 0xFFFFFFu;
    for (int y = y0; y < y1; y++) {
        uint32_t *row = buf->px + (size_t)y * (size_t)buf->w;
        for (int x = x0; x < x1; x++) {
            float d = uc_sdf_rrect4((float)x, (float)y, cx, cy, hx, hy, r_tl, r_tr, r_bl, r_br);
            float cov = uc_clampf(0.5f - d, 0.f, 1.f);
            if (ring > 0.f)
                cov -= uc_clampf(0.5f - d - ring, 0.f, 1.f);
            if (cov <= 0.002f)
                continue;
            int a = (int)lroundf(cov * (float)a_max);
            if (a >= 255)
                row[x] = 0xFF000000u | rgb;
            else if (a > 0)
                row[x] = uc_blend_rgb(row[x], rgb, a);
        }
    }
}

void ui_img_round_dash_ring(Img *buf, const RECT *clip, float l, float t, float r, float b,
                            float radius, float width, int dash, int gap, uint32_t col, int alpha)
{
    if (!buf || !buf->px || r <= l || b <= t || width <= 0.f || alpha <= 0)
        return;
    GdiFlush();
    RECT cl = uc_clamp_clip(buf, clip);
    int x0 = MAXI(cl.left, (int)l - 1), y0 = MAXI(cl.top, (int)t - 1);
    int x1 = MINI(cl.right, (int)r + 2), y1 = MINI(cl.bottom, (int)b + 2);
    if (x0 >= x1 || y0 >= y1)
        return;
    float cx = (l + r) * 0.5f, cy = (t + b) * 0.5f;
    float hx = (r - l) * 0.5f, hy = (b - t) * 0.5f;
    float rad = uc_clampf(radius, 0.f, uc_minf(hx, hy));
    int period = MAXI(2, dash + gap);
    int a_max = CLAMPI(alpha, 0, 255);
    uint32_t rgb = col & 0xFFFFFFu;
    for (int y = y0; y < y1; y++) {
        uint32_t *row = buf->px + (size_t)y * (size_t)buf->w;
        float py = (float)y + 0.5f;
        for (int x = x0; x < x1; x++) {
            float d = uc_sdf_rrect4((float)x, (float)y, cx, cy, hx, hy, rad, rad, rad, rad);
            float cov = uc_clampf(0.5f - d, 0.f, 1.f) - uc_clampf(0.5f - d - width, 0.f, 1.f);
            if (cov <= 0.002f)
                continue;
            float px = (float)x + 0.5f;
            int pos = (px >= l + rad && px <= r - rad) ? (int)(px - l)
                    : (py >= t + rad && py <= b - rad) ? (int)(py - t)
                                                       : (int)(uc_absf(px - cx) + uc_absf(py - cy));
            if ((pos % period) >= dash)
                continue;
            int a = (int)lroundf(cov * (float)a_max);
            if (a >= 255)
                row[x] = 0xFF000000u | rgb;
            else if (a > 0)
                row[x] = uc_blend_rgb(row[x], rgb, a);
        }
    }
}

void ui_img_round_mask_outside(Img *buf, const RECT *clip, float l, float t, float r, float b,
                               float radius, uint32_t bg_col)
{
    if (!buf || !buf->px || r <= l || b <= t)
        return;
    GdiFlush();
    RECT cl = uc_clamp_clip(buf, clip);
    int x0 = MAXI(cl.left, (int)l), y0 = MAXI(cl.top, (int)t);
    int x1 = MINI(cl.right, (int)r + 1), y1 = MINI(cl.bottom, (int)b + 1);
    if (x0 >= x1 || y0 >= y1)
        return;
    float cx = (l + r) * 0.5f, cy = (t + b) * 0.5f;
    float hx = (r - l) * 0.5f, hy = (b - t) * 0.5f;
    float rad = uc_clampf(radius, 0.f, uc_minf(hx, hy));
    uint32_t rgb = bg_col & 0xFFFFFFu;
    for (int y = y0; y < y1; y++) {
        uint32_t *row = buf->px + (size_t)y * (size_t)buf->w;
        bool mid_y = ((float)y + 0.5f) >= t + rad + 1.f && ((float)y + 0.5f) <= b - rad - 1.f;
        for (int x = x0; x < x1; x++) {
            if (mid_y && ((float)x + 0.5f) >= l + 1.f && ((float)x + 0.5f) <= r - 1.f) {
                x = MINI(x1, (int)(r - 1.f)) - 1;
                continue;
            }
            float d = uc_sdf_rrect4((float)x, (float)y, cx, cy, hx, hy, rad, rad, rad, rad);
            if (d <= -0.5f)
                continue;
            if (d >= 0.5f) {
                row[x] = 0xFF000000u | rgb;
            } else {
                int a = CLAMPI((int)lroundf((d + 0.5f) * 255.f), 0, 255);
                if (a >= 255)
                    row[x] = 0xFF000000u | rgb;
                else if (a > 0)
                    row[x] = uc_blend_rgb(row[x], rgb, a);
            }
        }
    }
}

void ui_img_panel_finish_ex(Img *buf, float l, float t, float r, float b,
                            float r_tl, float r_tr, float r_bl, float r_br,
                            float border_w, uint32_t border_col, int inner_alpha)
{
    if (!buf || !buf->px || buf->w <= 0 || buf->h <= 0)
        return;
    GdiFlush();
    float cx = (l + r) * 0.5f, cy = (t + b) * 0.5f;
    float hx = (r - l) * 0.5f, hy = (b - t) * 0.5f;
    float rmax = uc_minf(hx, hy);
    r_tl = uc_clampf(r_tl, 0.f, rmax);
    r_tr = uc_clampf(r_tr, 0.f, rmax);
    r_bl = uc_clampf(r_bl, 0.f, rmax);
    r_br = uc_clampf(r_br, 0.f, rmax);
    float r_top = uc_maxf(r_tl, r_tr), r_bot = uc_maxf(r_bl, r_br);
    uint32_t br = (border_col >> 16) & 0xFFu;
    uint32_t bg = (border_col >> 8) & 0xFFu;
    uint32_t bb = border_col & 0xFFu;
    float in_pad = border_w + 1.5f;
    int ia = CLAMPI(inner_alpha, 0, 255);
    for (int y = 0; y < buf->h; y++) {
        uint32_t *row = buf->px + (size_t)y * (size_t)buf->w;
        bool mid_y = ((float)y + 0.5f) >= t + r_top + in_pad && ((float)y + 0.5f) <= b - r_bot - in_pad;
        for (int x = 0; x < buf->w; x++) {
            if (mid_y && ((float)x + 0.5f) >= l + in_pad && ((float)x + 0.5f) <= r - in_pad) {
                row[x] = ia >= 255 ? (row[x] | 0xFF000000u) : uc_premul_rgb(row[x], ia);
                continue;
            }
            float d = uc_sdf_rrect4((float)x, (float)y, cx, cy, hx, hy, r_tl, r_tr, r_bl, r_br);
            if (d >= 0.5f) {
                row[x] = 0u;
            } else if (d <= -0.5f - border_w) {
                row[x] = ia >= 255 ? (row[x] | 0xFF000000u) : uc_premul_rgb(row[x], ia);
            } else {
                float cov_out = uc_clampf(0.5f - d, 0.f, 1.f);
                float cov_in = border_w > 0.f ? uc_clampf(0.5f - d - border_w, 0.f, 1.f) : cov_out;
                float cov_b = cov_out - cov_in;
                if (cov_out <= 0.002f) {
                    row[x] = 0u;
                    continue;
                }
                uint32_t dst = row[x];
                uint32_t dr = (dst >> 16) & 0xFFu, dg = (dst >> 8) & 0xFFu, db = dst & 0xFFu;
                float cr = ((float)dr * cov_in + (float)br * cov_b) / cov_out;
                float cg = ((float)dg * cov_in + (float)bg * cov_b) / cov_out;
                float cb = ((float)db * cov_in + (float)bb * cov_b) / cov_out;
                float eff_a = ia >= 255 ? cov_out * 255.f : cov_in * (float)ia + cov_b * 255.f;
                int a = CLAMPI((int)lroundf(eff_a), 0, 255);
                uint32_t rgb = ((uint32_t)CLAMPI((int)lroundf(cr), 0, 255) << 16) |
                               ((uint32_t)CLAMPI((int)lroundf(cg), 0, 255) << 8) |
                               (uint32_t)CLAMPI((int)lroundf(cb), 0, 255);
                row[x] = uc_premul_rgb(rgb, a);
            }
        }
    }
}

void ui_ulw_commit(HWND hwnd, const Img *im, const POINT *pt_dst, BYTE alpha)
{
    if (!hwnd || !IsWindow(hwnd) || !im || !im->dc || im->w <= 0 || im->h <= 0)
        return;
    SIZE sz = {im->w, im->h};
    POINT pt_src = {0, 0};
    BLENDFUNCTION bf = {AC_SRC_OVER, 0, alpha, AC_SRC_ALPHA};
    UpdateLayeredWindow(hwnd, NULL, (POINT *)pt_dst, &sz, im->dc, &pt_src, 0, &bf, ULW_ALPHA);
}
