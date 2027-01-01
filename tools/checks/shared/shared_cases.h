/* What check_shared does with the shared code. See main.c. */
#pragma once
#include "shared/base.h"

/* base.h's pragma does not propagate across Clang's MicaCore module boundary. */
#ifdef __clang__
#pragma STDC FP_CONTRACT OFF
#endif

typedef struct {
    uint64_t v;
} Hash;

typedef struct {
    const char *name;
    void (*run)(Hash *h);
} SharedCase;

extern const SharedCase kDrawCases[], kPictureCases[], kTextCases[], kHistoryCases[], kScrollCases[], kS9Cases[]; /* each ends with a NULL name */

static inline void hash_bytes(Hash *h, const void *p, size_t n)
{
    const uint8_t *b = p;
    for (size_t i = 0; i < n; i++)
        h->v = (h->v ^ b[i]) * 0x100000001B3ull;
}
static inline void hash_int(Hash *h, int64_t v) { hash_bytes(h, &v, sizeof v); }
static inline void hash_rect(Hash *h, RECT r)
{
    int32_t v[4] = {r.left, r.top, r.right, r.bottom};
    hash_bytes(h, v, sizeof v);
}
static inline void hash_px(Hash *h, const uint32_t *px, size_t n)
{
    for (size_t i = 0; i < n; i++)
        h->v = (h->v ^ px[i]) * 0x100000001B3ull;
}
static inline void hash_text(Hash *h, const WCHAR *s, int n) { hash_bytes(h, s, (size_t)n * sizeof *s); }
/* For numbers that went through a system's exp or log, which differ in the last bit. */
static inline void hash_about(Hash *h, double v) { hash_int(h, (int64_t)(v * 4096. + (v < 0 ? -.5 : .5))); }

/* The same numbers everywhere. */
typedef struct {
    uint32_t v;
} Dice;
static inline uint32_t roll(Dice *d)
{
    d->v ^= d->v << 13;
    d->v ^= d->v >> 17;
    d->v ^= d->v << 5;
    return d->v;
}
static inline int between(Dice *d, int lo, int hi) { return lo + (int)(roll(d) % (uint32_t)(hi - lo + 1)); }
static inline float part(Dice *d, int lo, int hi) { return (float)between(d, lo * 16, hi * 16) / 16.f; }

/* shared_draw.c: a picture that looks like something: soft colors, edges, a little noise */
void paint_scene(uint32_t *px, int w, int h, uint32_t seed);
