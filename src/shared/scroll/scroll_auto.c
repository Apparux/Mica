/* Turning the wheel for a long screenshot: see scroll_auto.h. It only looks at where the stitcher
 * found the frames, so what flickers or plays on the page does not count as scrolling. */
#include "scroll_internal.h"
#include "scroll_auto.h"

#define NOTCH 120
#define FINEST 30        /* the smallest part of a notch worth trying */
#define MOST (10 * NOTCH)
#define STEP_PART 45     /* of the rows that scroll, in percent: most rows are seen twice */
#define STEP_MOST 60     /* the same, when notches are too large to come closer */
#define TURN_MS 200      /* between two turns at least: pages load pictures shortly before they are seen */
#define STILL_MS 80      /* no move for so long: a smooth scroll is over */
#define CALM_MS 60       /* and nothing else changes either, */
#define CALM_MAX_MS 400  /* unless it does all the time */
#define ANSWER_MS 400    /* a page that did not move by then may not have got the turn */
#define TRY_MS 300       /* the same while it is not known whether it ever will */
#define TRY_TURNS 2
#define END_MS 1200      /* no answer for so long is the end, not a page that loads more */
#define END_TURNS 3
#define MISS_MS 250      /* a frame in the middle of a move may fit nowhere for a moment */
#define MAX_BACKS 4
#define MAX_IDLE 8       /* turns that led nowhere new: a page that keeps jumping back */
#define SLACK 8          /* rows */

static const ScrollTurn NO_TURN;

void scroll_auto_start(ScrollAuto *a, int ways, bool sideways)
{
    bool grows = L.decided || L.rows > L.h;
    if (!a->known) {
        *a = (ScrollAuto){.limit = MOST, .least = FINEST};
        a->across = grows ? L.across : sideways;
        a->fixed = grows || sideways;
    } else if (!grows && sideways != a->across) { /* back at the start: the choice is open again */
        a->across = sideways, a->fixed = sideways, a->known = false, a->way = 0, a->rate = 0;
    }
    a->on = true, a->stop = SCROLL_STOP_NONE;
    a->ways = ways;
    a->other = a->back = a->lost = false;
    a->base = a->pos = a->best = L.pos;
    a->sent = a->turns = a->backs = a->idle = 0;
}

void scroll_auto_stop(ScrollAuto *a, ScrollStop why)
{
    a->on = false;
    a->stop = why;
}

void scroll_auto_sent(ScrollAuto *a, uint32_t now, ScrollTurn t)
{
    if (!t.delta)
        return;
    a->turned = now;
    if (t.delta < 0) {
        a->back = true, a->backs++;
        if (a->sent)
            a->limit = MAXI(FINEST, a->sent / 2);
        a->sent = a->turns = 0;
        return;
    }
    if (!a->turns++)
        a->began = now, a->first = t.delta, a->sent = 0;
    a->sent += t.delta;
}

/* The frame fits nowhere. Back to where one did, once it is clear that this is no passing state. */
static ScrollTurn turn_back(ScrollAuto *a, uint32_t now)
{
    if (!a->lost)
        a->lost = true, a->missed = now;
    if (a->turns)
        a->known = true; /* it did something */
    if (now - a->missed < MISS_MS || now - a->turned < MISS_MS)
        return NO_TURN;
    if (a->backs >= MAX_BACKS) {
        scroll_auto_stop(a, SCROLL_STOP_LOST);
        return NO_TURN;
    }
    return (ScrollTurn){-CLAMPI(a->sent, NOTCH, MOST), a->across, a->way};
}

/* The page stands still after a turn: what did it do? */
static void turn_done(ScrollAuto *a)
{
    int step = L.pos - a->base;
    if (!a->turns && !a->back) { /* someone else moved it */
        a->base = L.pos, a->best = MAXI(a->best, L.pos);
        return;
    }
    if (!a->back && step > 0) {
        /* The last turn before the end goes less far than the others: a smaller step counts less. */
        int rate = MAXI(1, (int)((int64_t)step * NOTCH / a->sent));
        a->rate = rate >= a->rate ? rate : (3 * a->rate + rate) / 4;
        if (a->turns > 1 && a->first < NOTCH)
            a->least = NOTCH; /* this page waits for whole notches */
        a->limit = MINI(MOST, a->limit + MAXI(FINEST, a->limit / 4));
    }
    a->known = true, a->other = false, a->back = false;
    a->idle++;
    if (L.pos > a->best)
        a->best = L.pos, a->backs = a->idle = 0;
    a->base = L.pos;
    a->sent = a->turns = 0;
}

/* The page did not answer. False: nothing is left to try. */
static bool try_other(ScrollAuto *a)
{
    if (a->known) { /* it scrolls sideways when the other wheel is turned, or the other way round */
        if (a->other)
            a->across = !a->across; /* it was the first one after all */
        if (a->other || a->across == L.across)
            return false;
        a->other = true, a->across = L.across;
    } else if (!a->across && !a->fixed) {
        a->across = true;
    } else if (a->way + 1 < a->ways) {
        a->way++;
        a->across = a->fixed && a->across;
    } else {
        return false;
    }
    a->sent = a->turns = 0;
    return true;
}

static int next_delta(const ScrollAuto *a)
{
    if (a->turns)
        return a->known ? MINI(NOTCH, a->first << MINI(a->turns, 3)) : NOTCH;
    int delta = NOTCH;
    if (a->rate) {
        int rows = MAXI(16, L.h - L.head_est - L.foot_est);
        int want = (int)((int64_t)rows * STEP_PART / 100 * NOTCH / a->rate), notches = (want + NOTCH / 2) / NOTCH;
        if (notches > 1 && (int64_t)notches * a->rate * 100 > (int64_t)rows * STEP_MOST)
            notches--;
        delta = notches ? notches * NOTCH : a->rate <= rows * 3 / 4 ? NOTCH : want;
    }
    return CLAMPI(MINI(delta, a->limit), a->least, MOST);
}

ScrollTurn scroll_auto_step(ScrollAuto *a, uint32_t now, bool changed)
{
    if (!a->on || L.first)
        return NO_TURN;
    if (changed)
        a->changed = now;
    if (L.lost)
        return turn_back(a, now);
    if (a->lost)
        a->lost = false, a->moved = now;
    if (L.pos != a->pos)
        a->pos = L.pos, a->moved = now;
    if (L.rows >= L.max_rows) {
        scroll_auto_stop(a, SCROLL_STOP_FULL);
        return NO_TURN;
    }
    if (!a->back && L.pos < a->base - SLACK) {
        scroll_auto_stop(a, SCROLL_STOP_BACK);
        return NO_TURN;
    }
    if (a->back || L.pos != a->base) {
        if (now - a->moved < STILL_MS || now - a->turned < TURN_MS ||
            (now - a->changed < CALM_MS && now - a->moved < CALM_MAX_MS))
            return NO_TURN;
        bool enough = a->back && a->backs >= MAX_BACKS;
        turn_done(a);
        if (enough || a->idle >= MAX_IDLE) {
            scroll_auto_stop(a, enough ? SCROLL_STOP_LOST : SCROLL_STOP_END);
            return NO_TURN;
        }
    } else if (a->turns) {
        if (now - a->turned < (a->known ? ANSWER_MS : TRY_MS))
            return NO_TURN;
        bool enough = a->known ? a->turns >= END_TURNS && now - a->began >= END_MS : a->turns >= TRY_TURNS;
        if (enough && !try_other(a)) {
            scroll_auto_stop(a, a->known ? SCROLL_STOP_END : SCROLL_STOP_STILL);
            return NO_TURN;
        }
    }
    return (ScrollTurn){next_delta(a), a->across, a->way};
}
