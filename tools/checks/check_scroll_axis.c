/* Regions of a page that scrolls both ways, followed sideways: synthetic screens, no desktop access. */
#include "core/common.h"
#include "shared/scroll/scroll_layout.h"
#include "shared/scroll/scroll_stitch.c"
#include "shared/scroll/scroll_track.c"
#include "shared/scroll/scroll_axis.c"
#include "core/util.c"
#include "core/platform_win.c"
#include "shared/base.c"
#include <stdio.h>

enum { SW = 1000, SH = 800, PW = 4600, PH = 3000, FROZEN = 90 };
static int failures, checks;
static uint32_t *page;
static bool frozen;   /* a column at the left of the screen that stays, as in a spreadsheet */
static RECT slider;   /* a strip on the screen that slides by itself */
static int slid;
static bool decided;  /* sideways from the start, not by the first move */
static int torn = -1, torn_from; /* caught while the page repaints: rows from torn on still stand at torn_from */

static void check(bool ok, const char *what, const char *tag)
{
    checks++;
    if (!ok) {
        fprintf(stderr, "FAIL [%s]: %s\n", tag, what);
        failures++;
    }
}

static uint32_t hash32(uint32_t x)
{
    x ^= x >> 16, x *= 0x7FEB352Du;
    x ^= x >> 15, x *= 0x846CA68Bu;
    return x ^ x >> 16;
}

static bool glyph_px(uint32_t glyph, int gx, int gy) { return hash32(glyph * 977u + (uint32_t)(gy * 8 + gx)) & 1; }

/* A sheet: every column 80 wide, rows 24 high, thin lines, cells with short numbers, some empty. */
static void make_sheet(void)
{
    for (int y = 0; y < PH; y++)
        for (int x = 0; x < PW; x++) {
            int c = x / 80, r = y / 24, cx = x % 80, cy = y % 24;
            uint32_t px = cx == 79 || cy == 23 ? 0xFFD9D9D9u : 0xFFFFFFFFu;
            uint32_t cell = hash32((uint32_t)(r * 4099 + c));
            int gl = (cx - 8) / 8, digits = (int)(cell % 7);
            if (cx >= 8 && gl < digits && cy >= 6 && cy < 17 && (cx - 8) % 8 < 7 &&
                glyph_px(hash32(cell + (uint32_t)gl) % 10, (cx - 8) % 8, cy - 6))
                px = 0xFF202020u;
            page[(size_t)y * PW + x] = px;
        }
}

/* A plan: bars on few rows, plain or with a label. Most of it is empty. */
static void make_plan(bool labels)
{
    for (int y = 0; y < PH; y++)
        for (int x = 0; x < PW; x++) {
            int r = y / 40, cy = y % 40;
            uint32_t px = cy == 39 ? 0xFFE5E7EBu : 0xFFFFFFFFu, h = hash32((uint32_t)r * 131u);
            int from = (int)(h % 300), len = 60 + (int)(h >> 9 & 127), period = 420 + (int)(h >> 16 & 255);
            if (cy >= 10 && cy < 30 && (x + from) % period < len)
                px = 0xFF000000u | (hash32(h + (uint32_t)((x + from) / period)) & 0x7F7F7Fu);
            int in = (x + from) % period - 6;
            if (labels && in >= 0 && in < 48 && in % 8 < 7 && cy >= 14 && cy < 25 &&
                glyph_px(hash32(h + (uint32_t)((x + from) / period * 8 + in / 8)) % 26, in % 8, cy - 14))
                px = 0xFFFFFFFFu;
            page[(size_t)y * PW + x] = px;
        }
}

static void read_screen(int ax, int ay)
{
    RECT at;
    Img *im = scroll_frame(&at);
    for (int y = at.top; y < at.bottom; y++) {
        uint32_t *row = im->px + (size_t)(y - at.top) * im->w - at.left;
        for (int x = at.left; x < at.right; x++) {
            uint32_t px = page[(size_t)(ay + y) * PW + (torn >= 0 && y >= torn ? torn_from : ax) + x];
            if (frozen && x < FROZEN)
                px = x == FROZEN - 1                             ? 0xFF808080u
                     : y % 24 > 6 && y % 24 < 17 && x > 10 && x < 60 && glyph_px((uint32_t)(ay + y) / 24, x % 8, y % 24) ? 0xFF000000u
                                                                 : 0xFFF3F4F6u;
            if (x >= slider.left && x < slider.right && y >= slider.top && y < slider.bottom)
                px = page[(size_t)(2000 + y) * PW + 1500 + x + slid];
            row[x] = px;
        }
    }
    scroll_frame_done();
    scroll_stitch_frame();
}

static void begin(RECT rc, const char *tag)
{
    memset(&L, 0, sizeof L);
    L.rc = rc, L.s = 1.f;
    check(scroll_stitch_start(rc.right - rc.left, rc.bottom - rc.top), "stitch_start", tag);
    scroll_track_open(rect_isect(scroll_track_area(), (RECT){0, 0, SW, SH}));
    check(track_two[0].on && track_two[1].on, "both trackers start", tag);
    if (decided)
        check(scroll_stitch_across() && L.w == rc.bottom - rc.top && L.h == rc.right - rc.left, "starts turned", tag);
}

/* The picture is the page from (px, py) on, w by h. */
static void verify(int px, int py, int w, int h, const char *tag)
{
    int gw, gh, bad = 0;
    scroll_stitch_finish();
    uint32_t *got = scroll_picture(&gw, &gh);
    if (gw != w || gh != h)
        fprintf(stderr, "  [%s] picture %d x %d, want %d x %d\n", tag, gw, gh, w, h);
    check(got && gw == w && gh == h, "size is what scrolled past", tag);
    for (int y = 0; got && y < MINI(h, gh); y++)
        for (int x = 0; x < MINI(w, gw); x++)
            bad += got[(size_t)y * gw + x] != page[(size_t)(py + y) * PW + px + x];
    if (bad)
        fprintf(stderr, "  [%s] %d wrong pixels\n", tag, bad);
    check(!bad, "every pixel is the page's", tag);
    if (got != L.canvas)
        mem_release(got, (size_t)gw * gh * 4);
}

static void run_right(RECT rc, int max, bool back, const char *tag)
{
    begin(rc, tag);
    int from = 300, at = from, end = from, lost = 0, waits = 0;
    read_screen(at, 400);
    for (int i = 1; i <= 24; i++) {
        int step = 1 + (int)(hash32((uint32_t)i * 37u) % (unsigned)max);
        if (back && i % 5 == 0)
            step = -step / 2;
        at += step, end = MAXI(end, at);
        read_screen(at, 400);
        if (L.lost && max < 8) { /* too little changed to tell: the next frame is measured from the same one */
            waits++;
        } else if (L.lost || !L.across || L.pos != at - from) {
            fprintf(stderr, "  [%s] step %d by %d: lost=%d across=%d pos=%d want %d\n", tag, i, step, L.lost, L.across,
                    L.pos, at - from);
            lost++;
        }
    }
    check(!lost && waits <= 6, "every step is followed", tag);
    verify(from + rc.left, 400 + rc.top, end - from + rc.right - rc.left, rc.bottom - rc.top, tag);
    scroll_stitch_free();
}

static void run_down(RECT rc, const char *tag)
{
    begin(rc, tag);
    int at = 100, bad = 0;
    read_screen(600, at);
    for (int i = 1; i <= 16; i++) {
        at += 1 + (int)(hash32((uint32_t)i * 41u) % 130u);
        read_screen(600, at);
        bad += L.lost || L.across;
    }
    check(!bad, "a page that goes down still grows down", tag);
    verify(600 + rc.left, 100 + rc.top, rc.right - rc.left, at - 100 + rc.bottom - rc.top, tag);
    scroll_stitch_free();
}

/* Right, back to the start, then down; and to the left before it goes right. */
static void test_choose_again(void)
{
    const char *tag = "choose again";
    RECT rc = {200, 150, 700, 550};
    begin(rc, tag);
    read_screen(600, 400);
    read_screen(680, 400);
    read_screen(800, 400);
    check(L.across && L.rows == 700, "right", tag);
    read_screen(800, 460);
    check(L.lost && L.across && L.rows == 700, "down does not fit a wide picture", tag);
    read_screen(700, 400);
    read_screen(600, 400);
    check(L.across && !L.lost && L.rows == L.h, "back at the start", tag);
    read_screen(600, 400);
    read_screen(600, 490);
    check(!L.across && !L.lost && L.pos == 90 && L.w == 500 && L.h == 400, "down", tag);
    read_screen(600, 600);
    verify(600 + rc.left, 400 + rc.top, 500, 600, tag);
    scroll_stitch_free();

    tag = "left, then right";
    begin(rc, tag);
    read_screen(600, 400);
    read_screen(520, 400);
    check(L.across && !L.lost && L.rows == L.h, "left of the start nothing is added", tag);
    read_screen(610, 400);
    read_screen(750, 400);
    verify(600 + rc.left, 400 + rc.top, 650, 400, tag);
    scroll_stitch_free();
}

static void test_frozen(void)
{
    const char *tag = "frozen column";
    frozen = true;
    begin((RECT){0, 100, 800, 500}, tag);
    for (int i = 0; i <= 10; i++)
        read_screen(300 + 80 * i, 400); /* whole columns, as a spreadsheet does */
    check(L.across && !L.lost && L.pos == 800, "followed", tag);
    int w, h, seen = 0, bad = 0;
    scroll_stitch_finish();
    uint32_t *got = scroll_picture(&w, &h);
    check(got && w == 1600 && h == 400, "size", tag);
    for (int x = 0; got && x < w; x++) {
        seen += got[x] == 0xFF808080u && got[(size_t)(h - 1) * w + x] == 0xFF808080u;
        for (int y = 0; x >= FROZEN && y < h; y++)
            bad += got[(size_t)y * w + x] != page[(size_t)(500 + y) * PW + 300 + x];
    }
    check(seen == 1, "the column that stays is there once", tag);
    check(!bad, "the rest is the page's", tag);
    mem_release(got, (size_t)w * h * 4);
    scroll_stitch_free();
    frozen = false;
}

/* Told to go sideways: nothing turns the picture back, and a page that goes down is lost. */
static void test_decided(void)
{
    const char *tag = "decided";
    decided = true;
    begin((RECT){200, 150, 700, 550}, tag);
    read_screen(600, 400);
    read_screen(600, 490);
    check(L.across && L.rows == L.h && L.lost, "down is not followed", tag);
    read_screen(600, 400);
    read_screen(700, 400);
    read_screen(780, 400);
    verify(800, 550, 680, 400, tag);
    scroll_stitch_free();
    run_right((RECT){200, 150, 700, 550}, 150, true, "decided 500x400");
    run_right((RECT){300, 300, 420, 340}, 60, false, "decided 120x40");
    test_frozen();
    decided = false;
}

/* A strip of pictures that slides by itself does not make the picture wide. */
static void test_slider(void)
{
    const char *tag = "slider";
    slider = (RECT){150, 200, 850, 360};
    begin((RECT){100, 100, 900, 700}, tag);
    read_screen(600, 100);
    for (int i = 1; i <= 5; i++) {
        slid = i * 40;
        read_screen(600, 100);
        check(!L.across, "no turn", tag);
    }
    slider = (RECT){0}, slid = 0;
    scroll_stitch_free();
}

/* A window that paints slowly is read half done. What such a frame shows wrong stays, but it
 * does not lead the ones after it astray. */
static void test_torn(RECT rc, const char *tag)
{
    for (int part = 1; part < 8; part++) {
        begin(rc, tag);
        read_screen(600, 400);
        torn = rc.top + (rc.bottom - rc.top) * part / 8, torn_from = 600;
        read_screen(697, 400);
        torn = -1;
        read_screen(697, 400);
        read_screen(794, 400);
        read_screen(891, 400);
        if (!L.across || L.lost || L.pos != 291)
            fprintf(stderr, "  [%s] %d/8 done: across=%d lost=%d pos=%d\n", tag, part, L.across, L.lost, L.pos);
        check(L.across && !L.lost && L.pos == 291, "followed all the same", tag);
        scroll_stitch_finish();
        check(L.rows == L.h + 291, "size is what scrolled past", tag);
        scroll_stitch_free();
    }
}

static void test_alone(void)
{
    const char *tag = "no tracker";
    memset(&L, 0, sizeof L);
    L.rc = (RECT){200, 150, 700, 550}, L.s = 1.f;
    check(scroll_stitch_start(500, 400), "stitch_start", tag);
    read_screen(600, 400);
    read_screen(680, 400);
    check(!L.across && L.w == 500 && L.h == 400, "never turns", tag);
    scroll_stitch_free();
}

static void test_layout(RECT rc, RECT bar, bool beside, const char *tag)
{
    RECT mon = {0, 0, 1920, 1080}, work = {0, 0, 1920, 1032}, common;
    ScrollViewLayout vl;
    if (!scroll_view_layout_across(rc, mon, work, bar, 8, 1.f, &vl)) {
        check(false, "layout succeeds", tag);
        return;
    }
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    check(vl.tw >= 1 && vl.tw <= h, "never upscales", tag);
    check(vl.rc.bottom - vl.rc.top == vl.tw + 2 * scroll_view_pad(1.f), "card hugs the copy", tag);
    check((int64_t)w * vl.tw / h <= vl.rc.right - vl.rc.left - 2 * scroll_view_pad(1.f), "the current view fits", tag);
    common = rect_isect(vl.rc, bar);
    check(rect_empty(&common), "clears the control bar", tag);
    common = rect_isect(vl.rc, mon);
    check(rect_eq(&common, &vl.rc), "stays on the monitor", tag);
    common = rect_isect(vl.rc, rc);
    check(rect_empty(&common) == beside, "beside the region when there is room", tag);
}

static void test_layouts(void)
{
    test_layout((RECT){400, 200, 1200, 800}, (RECT){740, 814, 1200, 856}, true, "above, the bar below");
    test_layout((RECT){400, 60, 1200, 800}, (RECT){740, 814, 1200, 856}, true, "no room above: under the bar");
    test_layout((RECT){400, 300, 1200, 1020}, (RECT){740, 244, 1200, 286}, true, "bar above: over it");
    test_layout((RECT){0, 0, 1920, 1080}, (RECT){1460, 984, 1920, 1026}, false, "fullscreen");
    test_layout((RECT){20, 300, 60, 700}, (RECT){0, 714, 460, 756}, true, "narrow at the left edge");
    test_layout((RECT){100, 500, 1800, 532}, (RECT){1340, 546, 1800, 588}, true, "low and wide");
}

static void test_transpose(void)
{
    enum { TW = 71, TH = 38, DS = 45 };
    static uint32_t out[TW * DS];
    int bad = 0;
    scroll_transpose(out, DS, page, PW, TW, TH);
    for (int y = 0; y < TH; y++)
        for (int x = 0; x < TW; x++)
            bad += out[x * DS + y] != page[(size_t)y * PW + x];
    for (int x = 0; x < TW; x++)
        for (int y = TH; y < DS; y++)
            bad += out[x * DS + y] != 0;
    check(!bad, "odd sizes, nothing outside", "transpose");
}

static void time_transpose(void)
{
    enum { TW = 3840, TH = 2000, N = 20 };
    uint32_t *out = mem_alloc((size_t)TW * TH * 4);
    LARGE_INTEGER f, a, b;
    if (!out)
        return;
    scroll_transpose(out, TH, page, PW, TW, TH);
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&a);
    for (int i = 0; i < N; i++)
        scroll_transpose(out, TH, page, PW, TW, TH);
    QueryPerformanceCounter(&b);
    printf("Turning %dx%d takes %.1f ms.\n", TW, TH, (double)(b.QuadPart - a.QuadPart) * 1000. / (double)f.QuadPart / N);
    mem_free(out);
}

int main(void)
{
    page = mem_alloc((size_t)PW * PH * 4);
    if (!page)
        return 1;
    make_sheet();
    test_transpose();
    run_right((RECT){200, 150, 700, 550}, 150, false, "sheet 500x400");
    run_right((RECT){200, 150, 700, 550}, 150, true, "sheet 500x400 with rollback");
    run_right((RECT){100, 50, 900, 750}, 200, true, "sheet 800x700");
    run_right((RECT){300, 300, 500, 560}, 90, true, "sheet 200x260");
    run_right((RECT){300, 300, 420, 340}, 60, false, "sheet 120x40");
    run_down((RECT){200, 150, 700, 550}, "sheet down 500x400");
    run_down((RECT){300, 300, 420, 600}, "sheet down 120x300");
    test_choose_again();
    test_frozen();
    test_slider();
    test_torn((RECT){200, 150, 700, 550}, "torn 500x400");
    test_torn((RECT){300, 200, 460, 400}, "torn 160x200");
    test_torn((RECT){100, 50, 900, 750}, "torn 800x700");
    test_alone();
    test_decided();
    make_plan(false);
    run_right((RECT){100, 100, 900, 700}, 120, true, "plan 800x600");
    run_right((RECT){100, 100, 900, 700}, 6, false, "plan 800x600, slowly");
    make_plan(true);
    run_right((RECT){100, 100, 900, 700}, 120, true, "labelled plan 800x600");
    run_down((RECT){100, 100, 900, 700}, "labelled plan down 800x600");
    test_layouts();
    time_transpose();
    check(!track_two[0].on && !track_two[1].on && !track_two[1].wide.px && !L.canvas, "everything freed", "cleanup");
    mem_free(page);
    printf("Scroll axis checks: %d checks, %d failures.\n", checks, failures);
    return failures ? 1 : 0;
}
