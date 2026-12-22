/* Pixel-centred reconstruction of the original pin, including dirty slices. */
#pragma GCC optimize("O2")
#include "pin/pin_internal.h"
#include <emmintrin.h>

bool pin_scale_preview(const Img *src, int w, int h)
{
    /* Small text snippets should never flash a nearest-neighbour preview. */
    return (w != src->w || h != src->h) && (int64_t)w * h > 1024 * 1024;
}

bool pin_scale_filtered(const Img *src, int w, int h)
{
    /* Keep 1:1 on BitBlt. Below 2/3 the low-pass filter needs more than
     * six taps. Leave that and oversized windows to GDI rather than create
     * a full composition bitmap larger than 64 MiB just for filtering. */
    return (w != src->w || h != src->h) && 3LL * w >= 2LL * src->w &&
           3LL * h >= 2LL * src->h && (int64_t)w * h <= 4096 * 4096;
}

typedef struct {
    int first;
    float weight[6];
} Sample;

/* Keys cubic, a = -0.75. The negative lobes preserve thin stroke contrast.
 * Do not clip intermediate values: a second pass can bring them in range. */
static float cubic(float t)
{
    if (t < 0.f) t = -t;
    if (t < 1.f) return 1.f + t * t * (1.25f * t - 2.25f);
    if (t < 2.f) return -.75f * (t - 1.f) * (t - 2.f) * (t - 2.f);
    return 0.f;
}

static Sample sample_at(int pos, int src, int dst)
{
    /* Use the window coordinate, never the local offset within a repaint.
     * Widen the kernel for reduction so that no input column is skipped. */
    double centre = (pos + .5) * src / dst - .5;
    int base = (int)centre - (centre < 0.);
    int radius = dst < src ? 3 : 2;
    float scale = dst < src ? (float)dst / src : 1.f;
    Sample s = {.first = base + 1 - radius};
    float sum = 0.f;
    for (int i = 0; i < 2 * radius; i++) {
        s.weight[i] = cubic((float)(s.first + i - centre) * scale);
        sum += s.weight[i];
    }
    for (int i = 0; i < 2 * radius; i++) s.weight[i] /= sum;
    return s;
}

static inline __m128 channels(uint32_t pixel)
{
    __m128i bytes = _mm_cvtsi32_si128((int)pixel);
    __m128i words = _mm_unpacklo_epi8(bytes, _mm_setzero_si128());
    return _mm_cvtepi32_ps(_mm_unpacklo_epi16(words, _mm_setzero_si128()));
}

/* Filter vertically first. Only one row of floating-point BGRA is needed,
 * even for a very tall pin. Clamp taps at the actual image edges. */
static void vertical(const Img *src, Sample sy, int taps, int x0, int x1, __m128 *row)
{
    const uint32_t *line[6];
    __m128 weight[6];
    for (int i = 0; i < taps; i++) {
        int y = CLAMPI(sy.first + i, 0, src->h - 1);
        line[i] = src->px + (size_t)y * src->w;
        weight[i] = _mm_set1_ps(sy.weight[i]);
    }
    for (int x = x0; x < x1; x++) {
        int k = CLAMPI(x, 0, src->w - 1);
        __m128 a = _mm_mul_ps(channels(line[0][k]), weight[0]);
        __m128 b = _mm_mul_ps(channels(line[1][k]), weight[1]);
        a = _mm_add_ps(a, _mm_mul_ps(channels(line[2][k]), weight[2]));
        b = _mm_add_ps(b, _mm_mul_ps(channels(line[3][k]), weight[3]));
        if (taps == 6) {
            a = _mm_add_ps(a, _mm_mul_ps(channels(line[4][k]), weight[4]));
            b = _mm_add_ps(b, _mm_mul_ps(channels(line[5][k]), weight[5]));
        }
        row[x - x0] = _mm_add_ps(a, b);
    }
}

static void horizontal(const __m128 *row, const Sample *map, int taps, int w, uint32_t *out)
{
    for (int x = 0; x < w; x++) {
        const __m128 *p = row + map[x].first;
        const float *weight = map[x].weight;
        __m128 a = _mm_mul_ps(p[0], _mm_set1_ps(weight[0]));
        __m128 b = _mm_mul_ps(p[1], _mm_set1_ps(weight[1]));
        a = _mm_add_ps(a, _mm_mul_ps(p[2], _mm_set1_ps(weight[2])));
        b = _mm_add_ps(b, _mm_mul_ps(p[3], _mm_set1_ps(weight[3])));
        if (taps == 6) {
            a = _mm_add_ps(a, _mm_mul_ps(p[4], _mm_set1_ps(weight[4])));
            b = _mm_add_ps(b, _mm_mul_ps(p[5], _mm_set1_ps(weight[5])));
        }
        __m128i rgb = _mm_cvtps_epi32(_mm_add_ps(a, b));
        __m128i words = _mm_packs_epi32(rgb, rgb);
        out[x] = 0xFF000000u | (uint32_t)_mm_cvtsi128_si32(_mm_packus_epi16(words, words));
    }
}

/* dst covers [left,top .. left+dst->w,top+dst->h) in the w by h client.
 * The caller has checked pin_scale_filtered and supplies a fresh DIB. */
bool pin_resample(const Img *src, int w, int h, Img *dst, int left, int top)
{
    int nx = w < src->w ? 6 : 4, ny = h < src->h ? 6 : 4;
    Sample *map = mem_alloc((size_t)dst->w * sizeof *map);
    if (!map) return false;
    for (int x = 0; x < dst->w; x++)
        map[x] = sample_at(left + x, src->w, w);
    int x0 = map[0].first, x1 = map[dst->w - 1].first + nx;
    for (int x = 0; x < dst->w; x++) map[x].first -= x0;

    __m128 *row = mem_alloc((size_t)(x1 - x0) * sizeof *row);
    if (!row) {
        mem_free(map);
        return false;
    }
    GdiFlush();
    for (int y = 0; y < dst->h; y++) {
        Sample sy = sample_at(top + y, src->h, h);
        vertical(src, sy, ny, x0, x1, row);
        horizontal(row, map, nx, dst->w, dst->px + (size_t)y * dst->w);
    }
    mem_free(row);
    mem_free(map);
    return true;
}

/* ---- Interactive fast path: lazy 2x mipmaps + SSE2 7-bit bilinear ---- */

void pin_mip_free(Pin *p)
{
    if (!p) return;
    for (int i = 0; i < 3; i++) {
        mem_free(p->mip[i].px);
        p->mip[i].px = NULL;
        p->mip[i].w = p->mip[i].h = 0;
    }
}

static bool mip_downsample_2x(const uint32_t *src, int sw, int sh, PinMip *out)
{
    int dw = sw >> 1, dh = sh >> 1;
    if (dw < 1 || dh < 1) return false;
    uint32_t *dst = mem_alloc((size_t)dw * (size_t)dh * sizeof(uint32_t));
    if (!dst) return false;
    for (int y = 0; y < dh; y++) {
        const uint32_t *r0 = src + (size_t)(y * 2) * (size_t)sw;
        const uint32_t *r1 = r0 + sw;
        uint32_t *dr = dst + (size_t)y * (size_t)dw;
        int x = 0;
        for (; x + 1 < dw; x += 2) {
            __m128i a0 = _mm_loadu_si128((const __m128i *)(r0 + x * 2));
            __m128i a1 = _mm_loadu_si128((const __m128i *)(r1 + x * 2));
            __m128i v = _mm_avg_epu8(a0, a1);
            __m128i v_sh = _mm_srli_si128(v, 4);
            __m128i avg = _mm_avg_epu8(v, v_sh);
            dr[x] = 0xFF000000u | (uint32_t)_mm_cvtsi128_si32(avg);
            dr[x + 1] = 0xFF000000u | (uint32_t)_mm_cvtsi128_si32(_mm_srli_si128(avg, 8));
        }
        for (; x < dw; x++) {
            __m128i a0 = _mm_loadl_epi64((const __m128i *)(r0 + x * 2));
            __m128i a1 = _mm_loadl_epi64((const __m128i *)(r1 + x * 2));
            __m128i v = _mm_avg_epu8(a0, a1);
            __m128i avg = _mm_avg_epu8(v, _mm_srli_si128(v, 4));
            dr[x] = 0xFF000000u | (uint32_t)_mm_cvtsi128_si32(avg);
        }
    }
    out->px = dst;
    out->w = dw;
    out->h = dh;
    return true;
}

static void pick_mip_source(Pin *p, int w, int h, const uint32_t **px_out, int *sw_out, int *sh_out)
{
    const uint32_t *cur_px = p->img.px;
    int cur_w = p->img.w, cur_h = p->img.h;
    for (int lvl = 0; lvl < 3; lvl++) {
        if (cur_w < 32 || cur_h < 32 || w * 2 > cur_w || h * 2 > cur_h)
            break;
        if (!p->mip[lvl].px && !mip_downsample_2x(cur_px, cur_w, cur_h, &p->mip[lvl]))
            break;
        cur_px = p->mip[lvl].px;
        cur_w = p->mip[lvl].w;
        cur_h = p->mip[lvl].h;
    }
    *px_out = cur_px;
    *sw_out = cur_w;
    *sh_out = cur_h;
}

typedef struct {
    int x0, x1;
    uint16_t w;
} FastTap;

static inline void bilinear_tap(int pos, int src, int dst, int *i0, int *i1, int *w_out)
{
    double c = ((double)pos + 0.5) * (double)src / (double)dst - 0.5;
    if (c <= 0.0) {
        *i0 = *i1 = 0;
        *w_out = 0;
        return;
    }
    int max_i = src - 1;
    if (c >= (double)max_i) {
        *i0 = *i1 = max_i;
        *w_out = 0;
        return;
    }
    int k = (int)c;
    int w = (int)((c - (double)k) * 128.0 + 0.5);
    *i0 = k;
    *i1 = k + 1;
    *w_out = w;
}

/* Pixel-centered SSE2 bilinear resample into dst_px (stride dst_stride pixels).
 * Keeps the stack frame under 4 KiB; wider outputs spill tap tables to the heap. */
bool pin_resample_fast(Pin *p, int w, int h, uint32_t *dst_px, int dst_stride, int left, int top, int slice_w,
                       int slice_h)
{
    if (!p || !p->img.px || !dst_px || w <= 0 || h <= 0 || slice_w <= 0 || slice_h <= 0)
        return false;
    if ((int64_t)w * h > 4096LL * 4096LL)
        return false;

    const uint32_t *src_px;
    int sw, sh;
    pick_mip_source(p, w, h, &src_px, &sw, &sh);

    if (w == sw && h == sh) {
        for (int y = 0; y < slice_h; y++) {
            const uint32_t *sr = src_px + (size_t)(top + y) * (size_t)sw + left;
            uint32_t *dr = dst_px + (size_t)y * (size_t)dst_stride;
            for (int x = 0; x < slice_w; x++)
                dr[x] = sr[x] | 0xFF000000u;
        }
        return true;
    }

    FastTap stack_xm[256];
    FastTap *xm = (slice_w <= 256) ? stack_xm : mem_alloc((size_t)slice_w * sizeof *xm);
    if (!xm)
        return false;

    for (int x = 0; x < slice_w; x++) {
        int i0, i1, wt;
        bilinear_tap(left + x, sw, w, &i0, &i1, &wt);
        xm[x].x0 = i0;
        xm[x].x1 = i1;
        xm[x].w = (uint16_t)wt;
    }

    const __m128i zero = _mm_setzero_si128();
    const __m128i rnd = _mm_set1_epi16(64);
    for (int y = 0; y < slice_h; y++) {
        int y0, y1, wy;
        bilinear_tap(top + y, sh, h, &y0, &y1, &wy);
        const uint32_t *r0 = src_px + (size_t)y0 * (size_t)sw;
        const uint32_t *r1 = src_px + (size_t)y1 * (size_t)sw;
        uint32_t *dr = dst_px + (size_t)y * (size_t)dst_stride;
        __m128i vy = _mm_set1_epi16((short)wy);
        __m128i ivy = _mm_set1_epi16((short)(128 - wy));
        for (int x = 0; x < slice_w; x++) {
            int x0 = xm[x].x0, x1 = xm[x].x1;
            short wx = (short)xm[x].w;
            __m128i c0 = _mm_unpacklo_epi8(_mm_set_epi32(0, 0, (int)r1[x0], (int)r0[x0]), zero);
            __m128i c1 = _mm_unpacklo_epi8(_mm_set_epi32(0, 0, (int)r1[x1], (int)r0[x1]), zero);
            __m128i vwx = _mm_set1_epi16(wx);
            __m128i ivwx = _mm_set1_epi16((short)(128 - wx));
            __m128i hor = _mm_srli_epi16(
                _mm_add_epi16(_mm_add_epi16(_mm_mullo_epi16(c0, ivwx), _mm_mullo_epi16(c1, vwx)), rnd), 7);
            __m128i hor1 = _mm_srli_si128(hor, 8);
            __m128i ver = _mm_srli_epi16(
                _mm_add_epi16(_mm_add_epi16(_mm_mullo_epi16(hor, ivy), _mm_mullo_epi16(hor1, vy)), rnd), 7);
            __m128i packed = _mm_packus_epi16(ver, ver);
            dr[x] = 0xFF000000u | (uint32_t)_mm_cvtsi128_si32(packed);
        }
    }

    if (xm != stack_xm)
        mem_free(xm);
    return true;
}
