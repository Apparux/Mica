/* Scrolls the page of a long screenshot by itself: when to turn the wheel, how far and which way.
 *
 *   scroll_auto_start(&a, ways, sideways)    goes on where the picture is now
 *   every tick, after scroll_stitch_frame:   t = scroll_auto_step(&a, now, changed)
 *     t.delta != 0: turn the wheel, then     scroll_auto_sent(&a, now, t)
 *     (not sent, as the page is covered or the mouse elsewhere: it is asked for again)
 *   until a.on is false; a.stop says why.    scroll_auto_stop(&a, SCROLL_STOP_ASKED) ends it before.
 *
 * Nothing is known about the page beforehand. The first notch shows how far one goes, later turns
 * move a little less than half the region. Each one waits for the page to stand still; a frame that
 * fits nowhere takes the page back and makes the next turns smaller. */
#pragma once
#include "scroll_stitch.h"

typedef enum {
    SCROLL_STOP_NONE,
    SCROLL_STOP_ASKED, /* by the program */
    SCROLL_STOP_BACK,  /* someone scrolled back */
    SCROLL_STOP_END,   /* no more page */
    SCROLL_STOP_FULL,  /* the picture is as long as it can get */
    SCROLL_STOP_STILL, /* the page never followed */
    SCROLL_STOP_LOST,  /* the frames do not fit, however small the turns */
} ScrollStop;

typedef struct {
    int delta;   /* 120 a notch; above 0 on through the page, down or to the right; 0: nothing now */
    bool across; /* the wheel that goes sideways */
    int way;     /* which of the program's ways to turn it */
} ScrollTurn;

typedef struct {
    /* to be read by the program */
    bool on;
    ScrollStop stop;
    bool known; /* the page followed: across and way are the ones that work, kept for the next start */

    /* its own */
    bool across, fixed; /* fixed: sideways or not is no longer tried */
    int way, ways;
    bool other;         /* the other wheel was tried where the page ended */
    bool back;          /* on the way back to a frame that fits */
    bool lost;
    int base, pos;      /* where the page last stood still, where it was in the last frame */
    int best;           /* the furthest it stood */
    int sent, turns;    /* since it stood still: the wheel altogether, in how many turns */
    int first;          /* the first of those */
    int rate;           /* rows a notch */
    int limit, least;   /* of one turn */
    int backs, idle;
    uint32_t began, turned, moved, changed, missed; /* when: the first turn and the last one, the page, any pixel, lost */
} ScrollAuto;

/* ways: how many ways the program has to turn the wheel, the best first. sideways: try only that,
 * unless the picture grows already. Clear *a before the first start for a region. */
void scroll_auto_start(ScrollAuto *a, int ways, bool sideways);
void scroll_auto_stop(ScrollAuto *a, ScrollStop why);
/* now in milliseconds, may wrap; changed: what scroll_stitch_frame said. */
ScrollTurn scroll_auto_step(ScrollAuto *a, uint32_t now, bool changed);
void scroll_auto_sent(ScrollAuto *a, uint32_t now, ScrollTurn t);
