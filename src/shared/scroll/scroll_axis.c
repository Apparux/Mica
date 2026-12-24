/* Long screenshots of a page that scrolls sideways.
 *
 * Nobody says beforehand which way the page will go. While nothing was stitched, both trackers
 * watch; when the one that sees the page turned over its diagonal knows how far it moved, the
 * stitcher starts over, turned as well, from the last frame that fitted. What it knows about
 * rows, fixed headers and floating buttons then holds for columns, and the picture is turned
 * back at the end. Scrolling back to the start leaves the choice open again. */
#include "scroll_internal.h"
#include "../platform.h"
#include "../simd.h"
HOT_FILE

#define BLOCK 32 /* rows and columns at a time: they stay in the cache */

void scroll_transpose(uint32_t *dst, int dstride, const uint32_t *src, int sstride, int w, int h)
{
    size_t ds = (size_t)dstride, ss = (size_t)sstride;
    for (int by = 0; by < h; by += BLOCK) {
        int ye = MINI(h, by + BLOCK), y4 = by + ((ye - by) & ~3);
        for (int bx = 0; bx < w; bx += BLOCK) {
            int xe = MINI(w, bx + BLOCK), x4 = bx + ((xe - bx) & ~3);
            for (int y = by; y < y4; y += 4) {
                for (int x = bx; x < x4; x += 4) {
                    const uint32_t *s = src + (size_t)y * ss + x;
                    uint32_t *o = dst + (size_t)x * ds + y;
                    __m128i a = _mm_loadu_si128((const __m128i *)s);
                    __m128i b = _mm_loadu_si128((const __m128i *)(s + ss));
                    __m128i c = _mm_loadu_si128((const __m128i *)(s + 2 * ss));
                    __m128i d = _mm_loadu_si128((const __m128i *)(s + 3 * ss));
                    __m128i ab0 = _mm_unpacklo_epi32(a, b), ab1 = _mm_unpackhi_epi32(a, b);
                    __m128i cd0 = _mm_unpacklo_epi32(c, d), cd1 = _mm_unpackhi_epi32(c, d);
                    _mm_storeu_si128((__m128i *)o, _mm_unpacklo_epi64(ab0, cd0));
                    _mm_storeu_si128((__m128i *)(o + ds), _mm_unpackhi_epi64(ab0, cd0));
                    _mm_storeu_si128((__m128i *)(o + 2 * ds), _mm_unpacklo_epi64(ab1, cd1));
                    _mm_storeu_si128((__m128i *)(o + 3 * ds), _mm_unpackhi_epi64(ab1, cd1));
                }
            }
            for (int y = by; y < ye; y++)
                for (int x = y < y4 ? x4 : bx; x < xe; x++)
                    dst[(size_t)x * ds + y] = src[(size_t)y * ss + x];
        }
    }
}

bool scroll_axis_turn(bool tracked, int *moved)
{
    int d;
    if (!scroll_axis_open() || !scroll_track_turns(tracked, &d))
        return false;
    ScrollState was = L;
    L.shot = (Img){0};
    if (!scroll_stitch_start(was.h, was.w)) { /* no memory: on as before */
        scroll_stitch_release();
        L = was;
        return false;
    }
    ScrollState turned = L;
    L = was;
    scroll_stitch_release();
    L = turned;
    L.across = !was.across;
    L.tw = L.tcap = L.trows = 0;
    scroll_track_swap();
    scroll_track_shot(true);
    scroll_stitch_first();
    scroll_track_shot(false);
    *moved = d;
    return true;
}

bool scroll_stitch_across(void)
{
    int w = L.w, h = L.h;
    scroll_stitch_release();
    if (!scroll_stitch_start(h, w) || !scroll_track_across())
        return false;
    L.across = L.decided = true;
    return true;
}

uint32_t *scroll_picture(int *w, int *h)
{
    *w = L.across ? L.rows : L.w, *h = L.across ? L.w : L.rows;
    if (!L.across)
        return L.canvas;
    size_t bytes = (size_t)L.rows * L.w * 4;
    uint32_t *px = mem_reserve(bytes);
    if (px && !mem_commit(px, bytes)) {
        mem_release(px, bytes);
        px = NULL;
    }
    if (px)
        scroll_transpose(px, L.rows, L.canvas, L.w, L.w, L.rows);
    return px;
}
