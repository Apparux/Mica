/* The SSE2 operations the shared code uses, on every processor.
 *
 * x86-64 has them in <emmintrin.h>. Elsewhere (Apple silicon) the same names are written here
 * with the compiler's vector types, which it turns into the processor's own instructions. So an
 * algorithm has one source and gives the same pixels everywhere. An operation missing here is
 * added here, never replaced by a second copy of a loop. check_shared compares both forms. */
#pragma once

#if defined(__SSE2__) && !defined(MICA_PORTABLE)
#include <emmintrin.h>
#else
#include <stdint.h>
#include <string.h>

typedef float __m128 __attribute__((vector_size(16)));
typedef int64_t __m128i __attribute__((vector_size(16)));

typedef uint8_t SimdU8 __attribute__((vector_size(16)));
typedef int16_t SimdI16 __attribute__((vector_size(16)));
typedef uint16_t SimdU16 __attribute__((vector_size(16)));
typedef int32_t SimdI32 __attribute__((vector_size(16)));
typedef uint32_t SimdU32 __attribute__((vector_size(16)));

#define SIMD static inline __attribute__((always_inline, unused))

/* ---- load, store, set ---- */
SIMD __m128i _mm_loadu_si128(const __m128i *p) { __m128i v; memcpy(&v, p, 16); return v; }
SIMD __m128i _mm_loadl_epi64(const __m128i *p) { __m128i v = {0, 0}; memcpy(&v, p, 8); return v; }
SIMD void _mm_storeu_si128(__m128i *p, __m128i v) { memcpy(p, &v, 16); }
SIMD __m128 _mm_loadu_ps(const float *p) { __m128 v; memcpy(&v, p, 16); return v; }
SIMD void _mm_storeu_ps(float *p, __m128 v) { memcpy(p, &v, 16); }
SIMD void _mm_store_ss(float *p, __m128 v) { *p = v[0]; }
SIMD __m128i _mm_setzero_si128(void) { return (__m128i){0, 0}; }
SIMD __m128 _mm_setzero_ps(void) { return (__m128){0, 0, 0, 0}; }
SIMD __m128 _mm_set1_ps(float a) { return (__m128){a, a, a, a}; }
SIMD __m128 _mm_set_ss(float a) { return (__m128){a, 0, 0, 0}; }
SIMD __m128i _mm_set1_epi32(int a) { return (__m128i)(SimdI32){a, a, a, a}; }
SIMD __m128i _mm_set_epi32(int d, int c, int b, int a) { return (__m128i)(SimdI32){a, b, c, d}; }
SIMD __m128i _mm_set1_epi16(short a) { return (__m128i)(SimdI16){a, a, a, a, a, a, a, a}; }
SIMD __m128i _mm_set1_epi8(char a) { return (__m128i)((SimdU8){0} + (uint8_t)a); }
SIMD __m128i _mm_cvtsi32_si128(int a) { return (__m128i)(SimdI32){a, 0, 0, 0}; }
SIMD int _mm_cvtsi128_si32(__m128i a) { return ((SimdI32)a)[0]; }
SIMD float _mm_cvtss_f32(__m128 a) { return a[0]; }

/* ---- floats ---- */
SIMD __m128 _mm_add_ps(__m128 a, __m128 b) { return a + b; }
SIMD __m128 _mm_sub_ps(__m128 a, __m128 b) { return a - b; }
SIMD __m128 _mm_mul_ps(__m128 a, __m128 b) { return a * b; }
SIMD __m128 _mm_cmpgt_ps(__m128 a, __m128 b) { return (__m128)(a > b); }
SIMD __m128 _mm_castsi128_ps(__m128i a) { return (__m128)a; }
SIMD int _mm_movemask_ps(__m128 a)
{
    SimdU32 v = (SimdU32)a >> 31;
    return (int)(v[0] | v[1] << 1 | v[2] << 2 | v[3] << 3);
}
#define _mm_shuffle_ps(a, b, m) ((__m128){(a)[(m) & 3], (a)[(m) >> 2 & 3], (b)[(m) >> 4 & 3], (b)[(m) >> 6 & 3]})

/* Halves go to the even neighbour, as SSE rounds. */
SIMD int simd_nearest(float v) { return (int)__builtin_rintf(v); }
SIMD int _mm_cvtss_si32(__m128 a) { return simd_nearest(a[0]); }
SIMD __m128i _mm_cvtps_epi32(__m128 a)
{
    return (__m128i)(SimdI32){simd_nearest(a[0]), simd_nearest(a[1]), simd_nearest(a[2]), simd_nearest(a[3])};
}
SIMD __m128 _mm_cvtepi32_ps(__m128i a) { return __builtin_convertvector((SimdI32)a, __m128); }

/* ---- integers ---- */
SIMD __m128i _mm_and_si128(__m128i a, __m128i b) { return a & b; }
SIMD __m128i _mm_or_si128(__m128i a, __m128i b) { return a | b; }
SIMD __m128i _mm_add_epi32(__m128i a, __m128i b) { return (__m128i)((SimdU32)a + (SimdU32)b); }
SIMD __m128i _mm_sub_epi32(__m128i a, __m128i b) { return (__m128i)((SimdU32)a - (SimdU32)b); }
SIMD __m128i _mm_add_epi16(__m128i a, __m128i b) { return (__m128i)((SimdU16)a + (SimdU16)b); }
SIMD __m128i _mm_mullo_epi16(__m128i a, __m128i b) { return (__m128i)((SimdU16)a * (SimdU16)b); }
SIMD __m128i _mm_srli_epi16(__m128i a, int n) { return (__m128i)((SimdU16)a >> (uint16_t)n); }
SIMD __m128i _mm_srli_epi32(__m128i a, int n) { return (__m128i)((SimdU32)a >> (uint32_t)n); }
SIMD __m128i _mm_cmpeq_epi32(__m128i a, __m128i b) { return (__m128i)((SimdI32)a == (SimdI32)b); }
SIMD __m128i _mm_subs_epu8(__m128i a, __m128i b)
{
    SimdU8 x = (SimdU8)a, y = (SimdU8)b;
    return (__m128i)((x - y) & (SimdU8)(x > y));
}
SIMD __m128i _mm_avg_epu8(__m128i a, __m128i b)
{
    SimdU8 x = (SimdU8)a, y = (SimdU8)b;
    return (__m128i)((x | y) - ((x ^ y) >> 1)); /* (x + y + 1) / 2 without a wider type */
}
SIMD __m128i _mm_madd_epi16(__m128i a, __m128i b)
{
    SimdI16 x = (SimdI16)a, y = (SimdI16)b;
    return (__m128i)(SimdI32){x[0] * y[0] + x[1] * y[1], x[2] * y[2] + x[3] * y[3], x[4] * y[4] + x[5] * y[5],
                              x[6] * y[6] + x[7] * y[7]};
}

/* ---- packing ---- */
SIMD __m128i _mm_unpacklo_epi8(__m128i a, __m128i b)
{
    SimdU8 x = (SimdU8)a, y = (SimdU8)b;
    return (__m128i)(SimdU8){x[0], y[0], x[1], y[1], x[2], y[2], x[3], y[3],
                             x[4], y[4], x[5], y[5], x[6], y[6], x[7], y[7]};
}
SIMD __m128i _mm_unpacklo_epi16(__m128i a, __m128i b)
{
    SimdU16 x = (SimdU16)a, y = (SimdU16)b;
    return (__m128i)(SimdU16){x[0], y[0], x[1], y[1], x[2], y[2], x[3], y[3]};
}
SIMD __m128i _mm_unpacklo_epi32(__m128i a, __m128i b)
{
    SimdU32 x = (SimdU32)a, y = (SimdU32)b;
    return (__m128i)(SimdU32){x[0], y[0], x[1], y[1]};
}
SIMD __m128i _mm_unpackhi_epi32(__m128i a, __m128i b)
{
    SimdU32 x = (SimdU32)a, y = (SimdU32)b;
    return (__m128i)(SimdU32){x[2], y[2], x[3], y[3]};
}
SIMD __m128i _mm_unpacklo_epi64(__m128i a, __m128i b) { return (__m128i){a[0], b[0]}; }
SIMD __m128i _mm_unpackhi_epi64(__m128i a, __m128i b) { return (__m128i){a[1], b[1]}; }
SIMD short simd_i16(int v) { return (short)(v < -32768 ? -32768 : v > 32767 ? 32767 : v); }
SIMD uint8_t simd_u8(int v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }
SIMD __m128i _mm_packs_epi32(__m128i a, __m128i b)
{
    SimdI32 x = (SimdI32)a, y = (SimdI32)b;
    return (__m128i)(SimdI16){simd_i16(x[0]), simd_i16(x[1]), simd_i16(x[2]), simd_i16(x[3]),
                              simd_i16(y[0]), simd_i16(y[1]), simd_i16(y[2]), simd_i16(y[3])};
}
SIMD __m128i _mm_packus_epi16(__m128i a, __m128i b)
{
    SimdI16 x = (SimdI16)a, y = (SimdI16)b;
    return (__m128i)(SimdU8){simd_u8(x[0]), simd_u8(x[1]), simd_u8(x[2]), simd_u8(x[3]),
                             simd_u8(x[4]), simd_u8(x[5]), simd_u8(x[6]), simd_u8(x[7]),
                             simd_u8(y[0]), simd_u8(y[1]), simd_u8(y[2]), simd_u8(y[3]),
                             simd_u8(y[4]), simd_u8(y[5]), simd_u8(y[6]), simd_u8(y[7])};
}
/* The shared code shifts by whole 32-bit lanes only. */
#define _mm_srli_si128(a, bytes) simd_shift_lanes((a), (bytes) / 4 + 0 * sizeof(char[(bytes) % 4 ? -1 : 1]))
SIMD __m128i simd_shift_lanes(__m128i a, int n)
{
    SimdI32 x = (SimdI32)a, r = {0, 0, 0, 0};
    for (int i = 0; i + n < 4; i++)
        r[i] = x[i + n];
    return (__m128i)r;
}
#undef SIMD
#endif
