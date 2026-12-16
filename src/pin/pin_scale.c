/* Pixel-centred reconstruction of the original pin, including dirty slices. */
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
