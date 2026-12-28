/* Cases of check_shared: long screenshots that scroll by themselves, over pages that answer the
 * wheel in different ways. The stitcher is the real one, the page and the clock are not. */
#include "shared_cases.h"
#include "shared/platform.h"
#include "shared/scroll/scroll_auto.h"
#include <stdio.h>
#include <stdlib.h>

enum { TICK = 16, LONG_PAGE = 3600, SEEN = 300 };

typedef struct {
    const char *name;
    int notch;       /* rows a notch */
    int length;      /* rows of the page, along the way it scrolls */
    int more;        /* rows it loads when its end was reached, */
    int load_ms;     /* after so long */
    int smooth;      /* a move takes that many ticks */
    int late_ms;     /* before the page answers */
    bool whole;      /* only whole notches count */
    bool turned;     /* the page scrolls sideways, */
    bool either;     /* and does so whichever wheel is turned */
    int way;         /* the first of the program's ways it listens to */
    bool sideways;   /* asked for */
    int from;        /* where it stands at the beginning */
    int back_at;     /* someone scrolls back there */
    bool plays;      /* something on it keeps changing */
    int jump_at;     /* there it shows something else, whatever is done */
    ScrollStop stop; /* expected */
    int limit_ms;    /* expected: done by then */
} Page;

static void must(Hash *h, bool ok, const Page *p, const char *what)
{
    if (!ok) {
        fprintf(stderr, "scroll_auto, %s: %s\n", p->name, what);
        exit(1);
    }
    hash_int(h, ok);
}

/* A page along y; sideways it is turned over its diagonal. */
static uint32_t *s_page;

static bool page_make(void)
{
    s_page = mem_alloc((size_t)LONG_PAGE * SEEN * 4);
    if (!s_page)
        return false;
    Dice d = {424242};
    for (int i = 0; i < LONG_PAGE * SEEN; i++)
        s_page[i] = 0xF8F8F8;
    for (int y = 8; y < LONG_PAGE - 16; y += 19)
        for (int x = 5; x < SEEN - 45;) {
            int w = between(&d, 8, 40), t = between(&d, 6, 12);
            uint32_t c = roll(&d) & 0x5F5F5F;
            for (int j = 0; j < t; j++)
                for (int i = 0; i < w; i++)
                    if (roll(&d) & 3) /* strokes, not a bar */
                        s_page[(size_t)(y + j) * SEEN + x + i] = c;
            x += w + between(&d, 5, 12);
        }
    return true;
}

static void show(const Page *p, int at, int tick)
{
    RECT where;
    Img *im = scroll_frame(&where);
    for (int y = 0; y < im->h; y++)
        for (int x = 0; x < im->w; x++) {
            int along = at + (p->turned ? x : y), over = p->turned ? y : x;
            if (p->jump_at && at > p->jump_at)
                along = (along * 7 + 1901) % LONG_PAGE;
            im->px[(size_t)y * im->w + x] = s_page[(size_t)along * SEEN + over];
        }
    for (int y = 40; p->plays && y < 60; y++)
        for (int x = 40; x < 60; x++)
            im->px[(size_t)y * im->w + x] = (uint32_t)(tick * 7919 + x * y) & 0xFFFFFF;
    scroll_frame_done();
}

/* Is the picture the page, pixel by pixel, from where it began? */
static bool same_as_page(const Page *p, int begun)
{
    int w, h, bad = 0;
    uint32_t *px = scroll_picture(&w, &h);
    for (int y = 0; px && y < h; y++)
        for (int x = 0; x < w; x++) {
            int along = begun + (p->turned ? x : y), over = p->turned ? y : x;
            bad += along >= LONG_PAGE || px[(size_t)y * w + x] != s_page[(size_t)along * SEEN + over];
        }
    bool ok = px && !bad;
    if (px && px != scroll_state.canvas)
        mem_release(px, (size_t)w * h * 4);
    return ok;
}

static void scroll_page(Hash *h, const Page *p, int view)
{
    ScrollState *s = &scroll_state;
    ScrollAuto a = {0};
    memset(s, 0, sizeof *s);
    s->rc = p->turned ? (RECT){0, 0, view, SEEN} : (RECT){0, 0, SEEN, view};
    s->s = 1.f;
    int length = p->length, end = length - view, at = p->from, to = at, part = 0;
    int ready = -1, ended = -1, turns = 0, tick = 0, ways_seen = 0;
    bool went_back = false;
    if (!scroll_stitch_start(s->rc.right, s->rc.bottom) || (scroll_track_open(s->rc), false)) {
        must(h, false, p, "memory");
        return;
    }
    scroll_auto_start(&a, p->way + 1, p->sideways);
    for (; a.on && tick * TICK < 60000; tick++) {
        uint32_t now = 0xFFFFF000u + (uint32_t)(tick * TICK); /* the clock wraps on the way */
        if (at >= end && ended < 0)
            ended = tick;
        if (ended >= 0 && p->more && length == p->length && (tick - ended) * TICK >= p->load_ms)
            length += p->more, end = length - view, ended = -1;
        if (ready >= 0 && tick >= ready && at != to) {
            int left = abs(to - at), go = p->smooth > 1 ? MAXI(1, MINI(left, (left + p->smooth - 1) / p->smooth + 2)) : left;
            at += to > at ? go : -go;
        }
        if (p->back_at && !went_back && at >= p->back_at)
            went_back = true, to = at = at - 160;
        show(p, at, tick);
        bool changed = scroll_stitch_frame();
        ScrollTurn t = scroll_auto_step(&a, now, changed);
        if (!t.delta)
            continue;
        ways_seen = MAXI(ways_seen, t.way);
        scroll_auto_sent(&a, now, t);
        turns++;
        if (t.way < p->way || (t.across != p->turned && !p->either))
            continue;
        part += t.delta;
        int notches = p->whole ? part / 120 * 120 : part;
        part -= notches;
        if (at == to)
            ready = tick + 1 + p->late_ms / TICK;
        to = CLAMPI(to + notches * p->notch / 120, 0, end);
    }
    if (a.stop != p->stop)
        fprintf(stderr, "stop %d after %d ms, %d turns, at %d of %d, rows %d\n", a.stop, tick * TICK, turns, at, end, s->rows);
    must(h, a.stop == p->stop, p, "why it stopped");
    must(h, tick * TICK <= p->limit_ms, p, "how long it took");
    must(h, ways_seen <= p->way, p, "no way is tried that is not needed");
    if (a.stop == SCROLL_STOP_END) {
        scroll_stitch_finish();
        must(h, at == end && s->rows == length - p->from, p, "all of the page is there");
        must(h, s->across == p->turned, p, "the way the picture grows");
        must(h, p->plays || same_as_page(p, p->from), p, "it is the page pixel by pixel");
        must(h, a.known, p, "what works is known");
    }
    hash_int(h, turns);
    hash_int(h, s->rows);
    hash_int(h, tick);
    scroll_stitch_free();
}

static void scroll_auto(Hash *h)
{
    static const Page pages[] = {
        {.name = "plain", .notch = 100, .length = 3000, .smooth = 1, .stop = SCROLL_STOP_END, .limit_ms = 9000},
        {.name = "smooth", .notch = 100, .length = 3000, .smooth = 8, .stop = SCROLL_STOP_END, .limit_ms = 16000},
        {.name = "small notches", .notch = 19, .length = 2000, .smooth = 1, .stop = SCROLL_STOP_END, .limit_ms = 9000},
        {.name = "slow to answer", .notch = 60, .length = 1500, .smooth = 1, .late_ms = 260, .stop = SCROLL_STOP_END, .limit_ms = 12000},
        {.name = "loads more", .notch = 100, .length = 1500, .more = 1200, .load_ms = 900, .smooth = 1, .stop = SCROLL_STOP_END, .limit_ms = 12000},
        {.name = "sideways", .notch = 80, .length = 2400, .smooth = 1, .turned = true, .stop = SCROLL_STOP_END, .limit_ms = 12000},
        {.name = "sideways, asked for", .notch = 80, .length = 2400, .smooth = 1, .turned = true, .sideways = true,
         .stop = SCROLL_STOP_END, .limit_ms = 11000},
        {.name = "sideways by either wheel", .notch = 80, .length = 2400, .smooth = 1, .turned = true, .either = true,
         .stop = SCROLL_STOP_END, .limit_ms = 14000},
        {.name = "the second way", .notch = 100, .length = 2000, .smooth = 1, .way = 1, .stop = SCROLL_STOP_END, .limit_ms = 9000},
        {.name = "large notches", .notch = 700, .length = 2600, .smooth = 1, .stop = SCROLL_STOP_END, .limit_ms = 14000},
        {.name = "something plays", .notch = 100, .length = 2000, .smooth = 4, .plays = true, .stop = SCROLL_STOP_END, .limit_ms = 14000},
        {.name = "from the middle", .notch = 100, .length = 2500, .from = 900, .smooth = 1, .stop = SCROLL_STOP_END, .limit_ms = 8000},
        {.name = "at the end already", .notch = 100, .length = 1200, .from = 900, .smooth = 1, .stop = SCROLL_STOP_STILL, .limit_ms = 1500},
        {.name = "someone scrolls back", .notch = 100, .length = 3000, .smooth = 1, .back_at = 1100, .stop = SCROLL_STOP_BACK, .limit_ms = 5000},
        {.name = "whole notches larger than the region", .notch = 700, .length = 3000, .smooth = 1, .whole = true,
         .stop = SCROLL_STOP_LOST, .limit_ms = 9000},
        {.name = "never fits", .notch = 100, .length = 3000, .smooth = 1, .jump_at = 800, .stop = SCROLL_STOP_LOST, .limit_ms = 9000},
    };
    if (page_make())
        for (int i = 0; i < COUNTOF(pages); i++)
            scroll_page(h, &pages[i], 300);
    mem_free(s_page);
}

/* Paused, moved by hand, on again; and what the program could not send is asked for again. */
static void scroll_auto_again(Hash *h)
{
    static const Page p = {.name = "again", .notch = 100, .length = 3000, .smooth = 1};
    ScrollState *s = &scroll_state;
    ScrollAuto a = {0};
    if (!page_make())
        return;
    memset(s, 0, sizeof *s);
    s->rc = (RECT){0, 0, SEEN, 300};
    s->s = 1.f;
    must(h, scroll_stitch_start(SEEN, 300), &p, "memory");
    scroll_auto_start(&a, 1, false);
    int at = 0, asked = 0;
    bool paused = false;
    for (int tick = 0; tick < 2000 && a.on; tick++) {
        show(&p, at, tick);
        bool changed = scroll_stitch_frame();
        ScrollTurn t = scroll_auto_step(&a, (uint32_t)(tick * TICK), changed);
        if (!t.delta || (tick < 40 && ++asked)) /* the page is covered for a while */
            continue;
        scroll_auto_sent(&a, (uint32_t)(tick * TICK), t);
        at = MINI(2700, at + t.delta * p.notch / 120);
        if (at > 900 && !paused) {
            paused = true;
            scroll_auto_stop(&a, SCROLL_STOP_ASKED);
            must(h, !scroll_auto_step(&a, (uint32_t)(tick * TICK) + 5000, false).delta, &p, "nothing is turned while it is off");
            at -= 200; /* by hand */
            show(&p, at, tick);
            scroll_stitch_frame();
            int rate = a.rate;
            scroll_auto_start(&a, 1, false);
            must(h, a.on && a.known && a.rate == rate, &p, "it still knows the page");
        }
    }
    scroll_stitch_finish();
    must(h, asked > 30 && a.stop == SCROLL_STOP_END && s->rows == 3000 && same_as_page(&p, 0), &p, "the whole page");
    s->max_rows = s->rows;
    scroll_auto_start(&a, 1, false);
    scroll_auto_step(&a, 0, false);
    must(h, !a.on && a.stop == SCROLL_STOP_FULL, &p, "no room for more");
    scroll_stitch_free();
    mem_free(s_page);
}

const SharedCase kScrollCases[] = {{"scroll_auto", scroll_auto}, {"scroll_auto_again", scroll_auto_again}, {NULL, NULL}};
