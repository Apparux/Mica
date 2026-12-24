/* Regions followed frame by frame, with the page around them: synthetic screens, no desktop access. */
#include "core/common.h"
#include "shared/scroll/scroll_stitch.c"
#include "shared/scroll/scroll_track.c"
#include "shared/scroll/scroll_axis.c"
#include "core/util.c"
#include "core/platform_win.c"
#include "shared/base.c"
#include <stdio.h>

enum { SW = 900, SH = 900, DOC = 6000, SIDE = 200, HEAD = 40, INPUT_H = 90, LINE = 22 };
static int failures, checks;
static uint32_t *doc, *screen;
static RECT floater; /* something of the page's own that stays put on top of it: a button, a chat box */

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

/* A terminal: dark, a fixed line height, few glyph shapes, indented and empty lines, prompts that repeat. */
static void make_doc(void)
{
    for (int y = 0; y < DOC; y++) {
        int line = y / LINE, gy = y % LINE;
        uint32_t lh = hash32((uint32_t)line * 7919u);
        int kind = lh % 8, indent = 8 * (int)(lh >> 8 & 7), len = 20 + (int)(lh >> 12 & 63);
        for (int x = 0; x < SW; x++) {
            int col = x / 9, gx = x % 9;
            uint32_t px = 0xFF0C0C0Cu;
            if (kind > 1 && col >= indent / 9 && col < len && gy >= 4 && gy < 18 && gx < 8 && x < 830) {
                uint32_t glyph = kind == 2 ? (uint32_t)col % 11 : hash32((uint32_t)(line * 131 + col)) % 40;
                if (hash32(glyph * 977u + (uint32_t)(gy * 8 + gx)) & 1)
                    px = 0xFFCCCCCCu;
            }
            doc[(size_t)y * SW + x] = px;
        }
    }
}

/* What BitBlt reads: the page at a position, a fixed side bar, title, input box, Mica's own windows on top. */
static void draw_screen(int at, int tick)
{
    for (int y = 0; y < SH; y++) {
        uint32_t *row = screen + (size_t)y * SW;
        memcpy(row, doc + (size_t)(at + y) * SW, (size_t)SW * 4);
        for (int x = 0; x < SIDE; x++) {
            bool ink = y % 30 > 9 && y % 30 < 20 && x > 20 && x < 150 && (hash32((uint32_t)(y * 311 + x)) & 1);
            row[x] = ink ? 0xFF334155u : 0xFFF1F5F9u;
        }
        for (int x = SIDE; y < HEAD && x < SW; x++)
            row[x] = y > 12 && y < 26 && ((x ^ y) & 4) ? 0xFFFFFFFFu : 0xFF202020u;
        for (int x = SIDE; y >= SH - INPUT_H && x < SW; x++)
            row[x] = y == SH - INPUT_H                                  ? 0xFF808080u
                     : y > SH - 60 && y < SH - 46 && ((x * y) & 2) ? 0xFFE0E0E0u
                                                                   : 0xFF181818u;
    }
    for (int y = SH - 60; y < SH - 46; y++) /* a caret that blinks */
        for (int x = 700; x < 709; x++)
            screen[(size_t)y * SW + x] = tick & 1 ? 0xFFFFFFFFu : 0xFF181818u;
    for (int y = floater.top; y < floater.bottom; y++)
        for (int x = floater.left; x < floater.right; x++)
            screen[(size_t)y * SW + x] = hash32((uint32_t)(y * 77 + x)) & 3 ? 0xFF2F6FDEu : 0xFFFFFFFFu;
    for (int i = 0; i < L.ncover; i++) {
        RECT r = L.cover[i];
        for (int y = MAXI(0, (int)r.top); y < MINI(SH, (int)r.bottom); y++)
            for (int x = MAXI(0, (int)r.left); x < MINI(SW, (int)r.right); x++)
                if (x < L.rc.left || x >= L.rc.right || y < L.rc.top || y >= L.rc.bottom)
                    screen[(size_t)y * SW + x] = 0xFF2563C0u + (hash32((uint32_t)(x * y + tick)) & 0x1Fu);
    }
}

static bool alone; /* nothing around the region to read */
static bool can_exclude = true; /* Windows before 10 2004 cannot take a window out of the capture */

static void show(int at, int tick)
{
    draw_screen(at, tick);
    for (int y = 0; y < L.h; y++)
        memcpy(L.shot.px + (size_t)y * L.w, screen + (size_t)(L.rc.top + y) * SW + L.rc.left, (size_t)L.w * 4);
    for (int y = 0; trk.on && y < trk.h; y++)
        memcpy(trk.wide.px + (size_t)y * trk.w, screen + (size_t)(trk.rc.top + y) * SW + trk.rc.left,
               (size_t)trk.w * 4);
    scroll_stitch_frame();
}

static void begin(RECT rc, const char *tag)
{
    memset(&L, 0, sizeof L);
    L.rc = rc, L.s = 1.f;
    check(scroll_stitch_start(rc.right - rc.left, rc.bottom - rc.top), "stitch_start", tag);
    L.cover[L.ncover++] = (RECT){rc.left - 8, rc.top - 8, rc.right + 8, rc.bottom + 8};
    L.cover[L.ncover++] = (RECT){rc.left - 380, rc.bottom + 14, rc.left + 80, rc.bottom + 56};
    L.cover[L.ncover++] = (RECT){rc.right + 16, rc.bottom - 320, rc.right + 116, rc.bottom};
    if (can_exclude)
        L.ncover = 0;
    int mx = MAXI(0, (480 - L.w) / 2);
    RECT area = {MAXI(0, (int)rc.left - mx), MAXI(0, (int)rc.top - 480), MINI(SW, (int)rc.right + mx),
                 MINI(SH, (int)rc.bottom + 480)};
    if (alone)
        area = rc;
    scroll_track_open(area);
    check(trk.on, "tracker starts", tag);
}

static void verify(int from, int to, const char *tag)
{
    int want = to - from + L.h, diff = 0;
    scroll_stitch_finish();
    if (L.rows != want)
        fprintf(stderr, "  [%s] rows %d, want %d\n", tag, L.rows, want);
    check(L.rows == want, "height is what scrolled past", tag);
    for (int y = 0; y < MINI(L.rows, want); y++) {
        const uint32_t *page = doc + (size_t)(from + L.rc.top + y) * SW + L.rc.left;
        if (memcmp(L.canvas + (size_t)y * L.w, page, (size_t)L.w * 4) && !diff++)
            fprintf(stderr, "  [%s] first wrong row %d of %d\n", tag, y, L.rows);
    }
    if (diff)
        fprintf(stderr, "  [%s] %d wrong rows\n", tag, diff);
    check(!diff, "every row is the page's", tag);
}

/* Steps of up to max rows, down, with some back when asked; all of them must be followed.
 * Something floating inside the region is part of the picture: the rows are then not compared. */
static void run_steps(RECT rc, int max, bool back, const char *tag)
{
    begin(rc, tag);
    int from = 500, at = from, end = from, lost = 0;
    show(at, 0);
    for (int i = 1; i <= 24; i++) {
        int step = LINE * (1 + (int)(hash32((uint32_t)i * 37u) % (unsigned)(max / LINE)));
        if (back && i % 5 == 0)
            step = -step / 2;
        if (at + step > DOC - SH - 10)
            break;
        at += step;
        end = MAXI(end, at);
        show(at, i);
        if (L.lost || L.pos != at - from) {
            fprintf(stderr, "  [%s] step %d by %d: lost=%d pos=%d want %d\n", tag, i, step, L.lost, L.pos, at - from);
            lost++;
        }
    }
    check(!lost, "every step is followed", tag);
    RECT over = rect_isect(floater, rc);
    if (rect_empty(&over))
        verify(from, end, tag);
    scroll_stitch_free();
}

static void test_blank_region(void)
{
    const char *tag = "blank region";
    begin((RECT){840, 300, 890, 420}, tag); /* right of all text */
    show(500, 0);
    show(500 + 3 * LINE, 1);
    show(500 + 9 * LINE, 2);
    check(!L.lost && L.pos == 9 * LINE, "moves with the page though nothing in it changes", tag);
    show(500 + 9 * LINE + 2000, 3);
    check(L.lost && L.pos == 9 * LINE, "a jump past everything is reported, not swallowed", tag);
    show(500 + 12 * LINE, 4);
    check(!L.lost && L.pos == 12 * LINE, "and recovers on the way back", tag);
    verify(500, 500 + 12 * LINE, tag);
    scroll_stitch_free();
}

static void test_jump(void)
{
    const char *tag = "jump";
    begin((RECT){300, 400, 388, 616}, tag);
    show(500, 0);
    show(500 + 2500, 1);
    check(L.lost && L.rows == L.h, "too far even for the wider area", tag);
    check(!scroll_stitch_frame() && L.lost, "the same frame again changes nothing", tag);
    show(500, 2);
    check(!L.lost && L.pos == 0, "back where it was", tag);
    show(500 + 440, 3);
    check(!L.lost && L.pos == 440, "twice the region's height at once", tag);
    verify(500, 940, tag);
    scroll_stitch_free();
}

/* A region in the side bar: the page beside it moves, the region does not. */
static void test_other_pane(void)
{
    const char *tag = "other pane";
    begin((RECT){30, 300, 130, 500}, tag);
    show(500, 0);
    for (int i = 1; i < 6; i++)
        show(500 + i * 5 * LINE, i);
    check(!L.lost && L.pos == 0 && L.rows == L.h, "stays put", tag);
    scroll_stitch_free();
}

/* What floats over the page in the region's columns must not veto the right step. */
static void test_floaters(void)
{
    floater = (RECT){330, 700, 380, 750};
    run_steps((RECT){300, 400, 388, 616}, 440, false, "button below the region");
    floater = (RECT){310, 150, 420, 330};
    run_steps((RECT){300, 400, 388, 616}, 440, false, "box above the region");
    floater = (RECT){340, 560, 388, 608};
    run_steps((RECT){300, 400, 388, 616}, 440, false, "button inside a small region");
    floater = (RECT){620, 620, 800, 760};
    run_steps((RECT){220, 200, 820, 780}, 330, true, "chat box inside a large region");
    alone = true;
    run_steps((RECT){220, 200, 820, 780}, 400, true, "chat box inside a large region alone");
    floater = (RECT){0};
    run_steps((RECT){220, 200, 820, 780}, 440, true, "large region alone");
    alone = false;
}

/* All rows of the region look the same, yet not blank: along the side of a coloured block. */
static void test_upright_edge(void)
{
    const char *tag = "upright edge";
    for (int y = 900; y < 1300; y++)
        for (int x = 240; x < 455; x++)
            doc[(size_t)y * SW + x] = 0xFF7FB3D5u;
    for (int y = 900; y < 1300; y++)
        for (int x = 455; x < SW; x++)
            doc[(size_t)y * SW + x] = 0xFF0C0C0Cu;
    begin((RECT){300, 400, 600, 460}, tag);
    show(540, 0);
    for (int i = 1; i <= 6; i++) {
        show(540 + i * 13, i);
        check(!L.lost && L.pos == i * 13, "followed by what is above and below", tag);
    }
    verify(540, 540 + 6 * 13, tag);
    scroll_stitch_free();
}

/* The page around the region changes first, then all of it moves. */
static void test_change_around(void)
{
    const char *tag = "change around";
    begin((RECT){300, 400, 388, 616}, tag);
    show(500, 0);
    floater = (RECT){300, 640, 520, 860};
    show(500, 1);
    check(!L.lost && L.pos == 0, "nothing moved", tag);
    show(500 + 12 * LINE, 2);
    check(!L.lost && L.pos == 12 * LINE, "then followed", tag);
    verify(500, 500 + 12 * LINE, tag);
    scroll_stitch_free();
    floater = (RECT){0};
}

/* Where the windows cannot be excluded, a step may be refused, but never put in wrong. */
static void test_always_covered(void)
{
    const char *tag = "always covered";
    can_exclude = false;
    begin((RECT){300, 400, 388, 616}, tag);
    int at = 500, lost = 0;
    show(at, 0);
    for (int i = 1; i < 14; i++) {
        at += i == 6 ? 10 * LINE : (5 + i % 4) * LINE; /* 220 rows: some are hidden before and after */
        show(at, i);
        lost += L.lost;
        check(L.lost || L.pos == at - 500, "refused or right", tag);
    }
    check(lost <= 2 && !L.lost, "the next steps make up for it", tag);
    verify(500, at, tag);
    scroll_stitch_free();
    can_exclude = true;
}

int main(void)
{
    doc = mem_alloc((size_t)DOC * SW * 4);
    screen = mem_alloc((size_t)SH * SW * 4);
    if (!doc || !screen)
        return 1;
    make_doc();
    run_steps((RECT){300, 400, 388, 616}, 440, false, "88x216");
    run_steps((RECT){300, 400, 388, 616}, 440, true, "88x216 with rollback");
    run_steps((RECT){260, 420, 292, 452}, 330, false, "32x32");
    run_steps((RECT){300, 380, 700, 440}, 330, false, "400x60");
    run_steps((RECT){210, 60, 260, 300}, 400, false, "50x240 under the title");
    run_steps((RECT){400, 560, 520, 800}, 200, false, "120x240 above the input box");
    test_blank_region();
    test_jump();
    test_other_pane();
    test_always_covered();
    test_floaters();
    test_change_around();
    test_upright_edge();
    check(!trk.on && !trk.wide.px && !L.canvas, "everything freed", "cleanup");
    mem_free(doc);
    mem_free(screen);
    printf("Scroll track checks: %d checks, %d failures.\n", checks, failures);
    return failures ? 1 : 0;
}
