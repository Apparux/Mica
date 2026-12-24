/* How far the page moved between two frames of a long screenshot.
 *
 * Frame against frame, cell by cell: what stands still or floats over the page has no say.
 * A small region shares few rows with the frame before it, so two or three wheel notches
 * carry the page past the overlap. The page around the region, inside the same window,
 * moves with it: the tracker reads that wider area too, and supplies the region's columns
 * for rows that scrolled past between two frames (above the region now, or below it in the
 * frame before).
 *
 * Mica's own frame, bar and preview may stand in that area and be part of what is
 * read: the cells they cover have hash 0 and take no part. Nothing outside the
 * region reaches the picture unless it lies in the region's columns and moved with it.
 *
 * There are two trackers over what is read: one for a page that scrolls up and down, one that
 * sees it turned over its diagonal, for a page that scrolls sideways. The one that agrees with
 * the way the picture grows does the work; the other looks on until something was stitched,
 * and its finding turns the stitcher (scroll_axis.c). */
#include "scroll_internal.h"
HOT_FILE

#define TRACK_W 480         /* the area's least width */
#define TRACK_H 1200        /* its height at 100 % */
#define TRACK_PIXELS 900000 /* and size: reading the screen must stay near one refresh */
#define TRACK_CELL 32       /* strip width */
#define TRACK_STRIPS 32
#define TRACK_PEAKS 6

typedef struct {
    bool on, has_ref;
    bool across;         /* sideways: rows here are columns of the screen, and all rectangles are turned as well */
    bool fresh;          /* cur is of the frame just read */
    bool partly;         /* the last look found a move that most of the region did not make */
    int fit;             /* percent of the cells that agreed with the last move found */
    Img wide;            /* the area as just read */
    RECT rc;             /* on the screen */
    int w, h;
    int rw, rh;          /* the region's size */
    int sx, sy;          /* the region inside it */
    int x0, cw, ns;      /* strips: first column, width, count */
    int rs0, rs1;        /* those inside the region */
    int top, bot;        /* rows at the area's ends that stay in place, in the region's columns */
    uint32_t *cur, *ref; /* ns hashes per row, now and in the last frame that fitted; 0: covered, odd: not flat */
    uint32_t *scur, *sref; /* one hash per row of the region's columns; 0: covered */
    uint32_t *refpx;     /* the region's columns of the last frame that fitted */
    ScrollSlot *table;
    int tsize;
    int *vote;
} ScrollTrack;

static ScrollTrack track_two[2]; /* up and down: the screen is read into its picture; sideways */
static ScrollTrack *track_now = track_two;
#define trk (*track_now)

static RECT track_turned(RECT r, bool across)
{
    return across ? (RECT){r.top, r.left, r.bottom, r.right} : r;
}

static void track_free(ScrollTrack *t)
{
    img_destroy(&t->wide);
    mem_free(t->cur);
    mem_free(t->ref);
    mem_free(t->scur);
    mem_free(t->sref);
    mem_free(t->refpx);
    mem_free(t->table);
    mem_free(t->vote);
    memset(t, 0, sizeof *t);
}

void scroll_track_close(void)
{
    track_free(&track_two[0]);
    track_free(&track_two[1]);
    track_now = track_two;
}

static ScrollTrack *track_other(void) { return &track_two[track_now == track_two]; }
void scroll_track_swap(void) { track_now = track_other(); }

static bool track_alloc(RECT area, RECT region)
{
    int w = area.right - area.left, h = area.bottom - area.top;
    trk.rc = area, trk.w = w, trk.h = h;
    trk.rw = region.right - region.left, trk.rh = region.bottom - region.top;
    trk.sx = region.left - area.left, trk.sy = region.top - area.top;
    trk.cw = MAXI(TRACK_CELL, (w + TRACK_STRIPS - 1) / TRACK_STRIPS);
    trk.x0 = trk.sx % trk.cw; /* a strip begins where the region does: none there is half covered */
    trk.ns = MINI((w - trk.x0) / trk.cw, TRACK_STRIPS);
    trk.rs0 = (trk.sx - trk.x0) / trk.cw, trk.rs1 = MINI(trk.rs0 + trk.rw / trk.cw, trk.ns);
    if (trk.rs1 <= trk.rs0)
        return false;
    for (trk.tsize = 1024; trk.tsize < 2 * h; trk.tsize *= 2)
        ;
    size_t cells = (size_t)h * trk.ns * sizeof(uint32_t), rows = (size_t)h * sizeof(uint32_t);
    trk.cur = mem_alloc(cells);
    trk.ref = mem_alloc(cells);
    trk.scur = mem_alloc(rows);
    trk.sref = mem_alloc(rows);
    trk.refpx = mem_alloc((size_t)h * trk.rw * 4);
    trk.table = mem_alloc((size_t)trk.tsize * sizeof(ScrollSlot));
    trk.vote = mem_alloc((size_t)(2 * h + 1) * sizeof(int));
    trk.on = trk.cur && trk.ref && trk.scur && trk.sref && trk.refpx &&
             trk.table && trk.vote && img_create(&trk.wide, w, h);
    if (!trk.on)
        track_free(&trk);
    return trk.on;
}

RECT scroll_track_area(void)
{
    RECT rc = L.rc;
    int tall = (int)(TRACK_H * CLAMPI((int)(L.s * 100.f), 100, 150) / 100);
    int mx = MAXI(0, (TRACK_W - L.w + 1) / 2);
    int my = MAXI(0, MINI(tall - L.h, TRACK_PIXELS / (L.w + 2 * mx) - L.h) / 2);
    if (my < 32 && mx < 32)
        return rc;
    return (RECT){rc.left - mx, rc.top - my, rc.right + mx, rc.bottom + my};
}

/* Without memory the stitcher works alone, and only up and down. */
bool scroll_track_open(RECT area)
{
    scroll_track_close();
    if (!track_alloc(area, L.rc))
        return false;
    /* Sideways: no more above and below the region than tells how far it went. */
    RECT rc = L.rc, side = area;
    int my = MAXI(0, (TRACK_W - (int)(rc.bottom - rc.top) + 1) / 2);
    side.top = MAXI(area.top, rc.top - my), side.bottom = MINI(area.bottom, rc.bottom + my);
    scroll_track_swap();
    if (track_alloc(track_turned(side, true), track_turned(rc, true)))
        trk.across = true;
    scroll_track_swap();
    return trk.w > L.w || trk.h > L.h;
}

/* The sideways tracker does the work from now on. False when there is none. */
bool scroll_track_across(void)
{
    track_now = &track_two[1];
    return trk.on;
}

Img *scroll_frame(RECT *at)
{
    *at = trk.on ? track_two[0].rc : L.rc;
    return trk.on ? &track_two[0].wide : &L.shot;
}

/* The sideways tracker's view of what was read. */
static void track_turn_in(void)
{
    const ScrollTrack *t = &track_two[0];
    if (trk.across)
        scroll_transpose(trk.wide.px, trk.w,
                         t->wide.px + (size_t)(trk.rc.left - t->rc.top) * t->w + (trk.rc.top - t->rc.left), t->w,
                         trk.h, trk.w);
}

/* The region's pixels, cut out of the wider area so both show the same moment: as read just
 * now, or as they were in the last frame that fitted. */
void scroll_track_shot(bool ref)
{
    for (int y = 0; trk.on && y < L.h; y++)
        memcpy(L.shot.px + (size_t)y * L.w,
               ref ? trk.refpx + (size_t)(trk.sy + y) * L.w : trk.wide.px + (size_t)(trk.sy + y) * trk.w + trk.sx,
               (size_t)L.w * 4);
}

void scroll_frame_done(void)
{
    img_sync();
    track_turn_in();
    scroll_track_shot(false);
}

/* Take out what Mica's windows cover. They never cover the region itself while captured. */
static void track_mask(void)
{
    for (int i = 0; i < L.ncover; i++) {
        RECT c = track_turned(L.cover[i], trk.across);
        int l = c.left - trk.rc.left, r = c.right - trk.rc.left;
        int t = MAXI(0, (int)(c.top - trk.rc.top)), b = MINI(trk.h, (int)(c.bottom - trk.rc.top));
        for (int s = -1; s < trk.ns; s++) { /* -1: the region's columns */
            int xa = s < 0 ? trk.sx : trk.x0 + s * trk.cw, xb = s < 0 ? trk.sx + trk.rw : xa + trk.cw;
            if (xb <= l || xa >= r)
                continue;
            bool inside = xa >= trk.sx && xb <= trk.sx + trk.rw;
            for (int y = t; y < b; y++) {
                if (inside && y >= trk.sy && y < trk.sy + trk.rh)
                    continue;
                if (s < 0)
                    trk.scur[y] = 0;
                else
                    trk.cur[(size_t)y * trk.ns + s] = 0;
            }
        }
    }
}

static bool track_hash(void)
{
    uint32_t was = 0, now = 0;
    const uint32_t *prev = L.lost ? trk.cur : trk.ref;
    size_t cells = (size_t)trk.h * trk.ns;
    for (size_t i = 0; i < cells; i++)
        was = (was ^ prev[i]) * 0x9E3779B1u;
    for (int y = 0; y < trk.h; y++) {
        const uint32_t *row = trk.wide.px + (size_t)y * trk.w;
        bool textured = false;
        for (int s = 0; s < trk.ns; s++) {
            uint32_t v = scroll_strip_hash(row + trk.x0 + s * trk.cw, trk.cw, &textured);
            trk.cur[(size_t)y * trk.ns + s] = textured ? v | 1u : (v | 3u) - 1u;
        }
        trk.scur[y] = scroll_strip_hash(row + trk.sx, trk.rw, NULL);
    }
    track_mask();
    for (size_t i = 0; i < cells; i++)
        now = (now ^ trk.cur[i]) * 0x9E3779B1u;
    trk.fresh = true;
    return !trk.has_ref || was != now;
}

static void track_keep(void)
{
    uint32_t *c = trk.cur; trk.cur = trk.ref; trk.ref = c;
    uint32_t *s = trk.scur; trk.scur = trk.sref; trk.sref = s;
    for (int y = 0; y < trk.h; y++)
        memcpy(trk.refpx + (size_t)y * trk.rw, trk.wide.px + (size_t)y * trk.w + trk.sx, (size_t)trk.rw * 4);
    trk.has_ref = true;
    trk.fresh = false;
}

/* Hash the area just read. True when it differs from the one before. */
bool scroll_track_hash(void)
{
    if (!trk.on)
        return false;
    bool changed = track_hash();
    ScrollTrack *o = track_other();
    o->fresh = false;
    if (!scroll_axis_open()) {
        o->has_ref = false; /* out of date by the time it is asked again */
    } else if (o->on && (changed || (!o->has_ref && !L.lost))) {
        scroll_track_swap();
        track_turn_in();
        track_hash();
        if (!changed) /* the page still stands where the last frame that fitted shows it */
            track_keep();
        scroll_track_swap();
    }
    return changed;
}

/* The frame fitted: the next one is measured against it. */
void scroll_track_keep(void)
{
    if (!trk.on)
        return;
    track_keep();
    if (track_other()->fresh) {
        scroll_track_swap();
        track_keep();
        scroll_track_swap();
    }
}

/* Of the cells of strips s0..s1 that have a counterpart after a move by d, how many match it.
 * Neither side may have stood still where it is (a title, something floating, or background
 * by chance), and background on background says nothing. */
static void track_score(int d, int s0, int s1, int *good, int *total)
{
    int g = 0, n = 0;
    for (int y = MAXI(0, -d), y1 = MINI(trk.h, trk.h - d); y < y1; y++) {
        const uint32_t *c = trk.cur + (size_t)y * trk.ns, *still = trk.ref + (size_t)y * trk.ns;
        const uint32_t *r = trk.ref + (size_t)(y + d) * trk.ns, *stays = trk.cur + (size_t)(y + d) * trk.ns;
        for (int s = s0; s < s1; s++) {
            if (!c[s] || !r[s] || c[s] == still[s] || r[s] == stays[s] || !((c[s] | r[s]) & 1u))
                continue;
            n++;
            g += c[s] == r[s];
        }
    }
    *good = g, *total = n;
}

/* Whether the region's columns, over the whole height of the area, clearly contradict a move
 * by d. Something in them may stand still or float over the page: only a poor match counts. */
bool scroll_track_allows(int d)
{
    if (!trk.on || !trk.has_ref || !d)
        return true;
    int good, total;
    track_score(d, trk.rs0, trk.rs1, &good, &total);
    return total < 24 || good * 4 >= total;
}

/* The area may hold panes that scroll by themselves: the region has to have moved, and by d.
 * Sideways most of it has to: a strip of pictures that slides by itself is not the page, and of a
 * window read while it repaints some rows are old, which here is not some of the rows but a part
 * of every one: counted again when the rest arrives, the move would be twice as far. */
static bool track_region_agrees(int d)
{
    int still = 0, moved = 0;
    for (int y = trk.sy; y < trk.sy + trk.rh; y++) {
        const uint32_t *c = trk.cur + (size_t)y * trk.ns, *r = trk.ref + (size_t)y * trk.ns;
        const uint32_t *from = y + d >= 0 && y + d < trk.h ? trk.ref + (size_t)(y + d) * trk.ns : NULL;
        for (int s = trk.rs0; s < trk.rs1; s++) {
            if (!((c[s] | r[s]) & 1u))
                continue;
            if (c[s] != r[s])
                moved++;
            else if (from && from[s] != c[s])
                still++; /* not where the move would show the same, as along an upright edge */
        }
    }
    return (trk.across || L.across ? still * 3 <= moved * 2 : still <= moved * 6) && scroll_track_allows(d);
}

/* A row of the region's columns: 0 unchanged, 1 but for one cell (a blinking caret), 2 changed. */
static int track_row_change(int y)
{
    if (!trk.scur[y] || !trk.sref[y])
        return 2;
    if (trk.scur[y] == trk.sref[y])
        return 0;
    int n = trk.rs1 - trk.rs0 < 4; /* one of so few cells may well be all there is */
    for (int s = trk.rs0; s < trk.rs1; s++)
        n += trk.cur[(size_t)y * trk.ns + s] != trk.ref[(size_t)y * trk.ns + s];
    return n > 1 ? 2 : 1;
}

/* Rows at one end (step 1: the top, -1: the bottom) with a header or footer that stays:
 * unchanged from the edge on, and not plain background. */
static int track_fixed_end(int step)
{
    int found = 0;
    for (int i = 1, y = step > 0 ? 1 : trk.h - 2, was = track_row_change(y - step); i < trk.h / 3; i++, y += step) {
        int now = track_row_change(y);
        if (was > 1 || now > 1)
            break;
        if (!was && !now && trk.scur[y] != trk.scur[y - step])
            found = i + 1;
        was = now;
    }
    return found;
}

/* What a cell is found again by. The columns of a plain bar are all the same, only its ends tell
 * them apart: sideways, where such bars are common, the row before counts as well. */
static uint32_t track_key(const uint32_t *cells, int y, int s)
{
    const uint32_t *c = cells + (size_t)y * trk.ns + s;
    return !*c || !trk.across || !y ? *c : ((*c ^ c[-trk.ns] * 0x85EBCA6Bu) * 0x9E3779B1u) | 1u;
}

/* How many rows the page moved since the last frame that fitted. False when it cannot be told. */
bool scroll_track_find(int *d_out)
{
    if (!trk.on || !trk.has_ref)
        return false;
    int h = trk.h, nbin = 2 * h + 1;
    unsigned mask = (unsigned)trk.tsize - 1;
    memset(trk.vote, 0, (size_t)nbin * sizeof(int));
    for (int s = 0; s < trk.ns; s++) {
        memset(trk.table, 0, (size_t)trk.tsize * sizeof(ScrollSlot));
        for (int y = 0; y < h; y++) {
            uint32_t key = track_key(trk.ref, y, s);
            if (!key)
                continue;
            unsigned i = key & mask;
            while (trk.table[i].key && trk.table[i].key != key)
                i = (i + 1) & mask;
            ScrollSlot *e = &trk.table[i];
            e->key = key;
            if (e->n < 3)
                e->row[e->n] = y;
            e->n++;
        }
        for (int y = 0; y < h; y++) {
            uint32_t key = track_key(trk.cur, y, s);
            if (!key || key == track_key(trk.ref, y, s))
                continue;
            unsigned i = key & mask;
            while (trk.table[i].key && trk.table[i].key != key)
                i = (i + 1) & mask;
            const ScrollSlot *e = &trk.table[i];
            for (int j = 0; e->key && e->n <= 3 && j < e->n; j++)
                trk.vote[e->row[j] - y + h]++;
        }
    }
    int best_d = 0, best = 0, second = 0;
    trk.fit = 0, trk.partly = false;
    for (int k = 0; k < TRACK_PEAKS; k++) {
        int at = 0, good, total;
        for (int i = 1; i < nbin; i++)
            if (trk.vote[i] > trk.vote[at])
                at = i;
        if (trk.vote[at] < 12)
            break;
        trk.vote[at] = 0;
        int d = at - h;
        if (!d || h - (d < 0 ? -d : d) < h / 8)
            continue;
        track_score(d, 0, trk.ns, &good, &total);
        if (good < 24 || good * 100 < total * 60)
            continue;
        if (good > best)
            second = best, best = good, best_d = d, trk.fit = good * 100 / total;
        else if (good > second)
            second = good;
    }
    if (!best || second * 100 > best * 85)
        return false;
    trk.partly = !track_region_agrees(best_d);
    if (trk.partly)
        return false;
    trk.top = track_fixed_end(1), trk.bot = track_fixed_end(-1);
    *d_out = best_d;
    return true;
}

/* How far the page moved the other way than the picture grows. tracked: a move along the picture
 * was found too, as in a pattern; then this one has to explain clearly more. */
bool scroll_track_turns(bool tracked, int *d_out)
{
    int fit = tracked ? trk.fit + 15 : 0;
    if (!track_other()->on || !track_other()->fresh)
        return false;
    scroll_track_swap();
    bool ok = scroll_track_find(d_out) && trk.fit >= fit;
    scroll_track_swap();
    return ok;
}

/* After scroll_track_turns: a part of the region moved the other way, too little to follow it. */
bool scroll_track_partly(void) { return track_other()->fresh && track_other()->partly; }

/* The region shows only background while most of what is around it changed, by an unknown
 * amount: "nothing moved" would be a guess that drops rows. */
bool scroll_track_blind(void)
{
    if (!trk.on || !trk.has_ref)
        return false;
    for (int y = trk.sy; y < trk.sy + L.h; y++)
        if (trk.scur[y] != trk.scur[trk.sy] || trk.sref[y] != trk.scur[trk.sy])
            return false;
    int changed = 0, all = 0;
    for (size_t i = 0, n = (size_t)trk.h * trk.ns; i < n; i++) {
        if (!trk.cur[i] || !trk.ref[i] || !((trk.cur[i] | trk.ref[i]) & 1u))
            continue;
        all++;
        changed += trk.cur[i] != trk.ref[i];
    }
    return changed > 24 && changed * 2 > all;
}

/* Row c now and row r before should show the same line of the page and do not: whether c is
 * the one with more on it, where they differ, that stands still while the page moves. With
 * nothing to tell by, it is when the whole row stood still, as in the plain part of a title. */
static bool track_row_stays(int c, int r)
{
    const uint32_t *cc = trk.cur + (size_t)c * trk.ns, *rc = trk.ref + (size_t)c * trk.ns;
    const uint32_t *cr = trk.cur + (size_t)r * trk.ns, *rr = trk.ref + (size_t)r * trk.ns;
    int n = 0;
    for (int s = trk.rs0, e = MINI(trk.ns, (trk.sx - trk.x0 + L.w + trk.cw - 1) / trk.cw); s < e; s++)
        if (cc[s] != rr[s])
            n += (cc[s] == rc[s] && (cc[s] & 1u)) - (cr[s] == rr[s] && (rr[s] & 1u));
    return n > 0 || (!n && trk.scur[c] == trk.sref[c]);
}

/* Pixels of a row of the page, in the region's columns: now is its place relative to the
 * region's top in this frame, was in the last one that fitted. NULL when neither shows it. */
const uint32_t *scroll_track_row(int now, int was)
{
    int c = trk.sy + now, r = trk.sy + was;
    bool has_c = c >= trk.top && c < trk.h - trk.bot && trk.scur[c];
    bool has_r = r >= trk.top && r < trk.h - trk.bot && trk.sref[r];
    if (has_c && has_r && trk.scur[c] != trk.sref[r] && track_row_stays(c, r))
        has_c = false;
    if (has_c)
        return trk.wide.px + (size_t)c * trk.w + trk.sx;
    return has_r ? trk.refpx + (size_t)r * L.w : NULL;
}
