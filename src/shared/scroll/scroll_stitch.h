/* Long screenshots: frames of a scrolling region put together to one tall or wide picture.
 *
 *   scroll_state.rc = the region on the screen, .s = the screen's scaling (1 = 100%)
 *   scroll_stitch_start(w, h);
 *   scroll_track_open(area)          optional, once: helps with low regions and fast scrolling
 *   scroll_stitch_across()           optional, after it: sideways from the first frame on
 *   every tick:  im = scroll_frame(&at); read the screen at `at` into im; scroll_frame_done();
 *                scroll_stitch_frame(): did anything change? then scroll_thumb_update()
 *   scroll_stitch_finish();          the picture: scroll_picture(&w, &h)
 *   scroll_stitch_free();
 *
 * With scroll_track_open the first move decides whether the picture grows down or to the right,
 * unless scroll_stitch_across did.
 * Sideways (across), everything here is turned over the diagonal: w is the region's height, h
 * its width, rows count the picture's columns, and thumb is the turned copy as well. across may
 * change in scroll_stitch_frame as long as rows <= h; tw is 0 then, and thumb wants a new size.
 *
 * There is one long screenshot at a time, used from one thread. */
#pragma once
#include "../base.h"

typedef struct {
    uint32_t key; /* a row's hash; 0: free */
    int32_t n;    /* canvas rows that have it */
    int32_t row[3];
} ScrollSlot;

typedef struct {
    /* set by the program */
    RECT rc; /* the region on the screen */
    float s;
    RECT cover[4]; /* the program's own windows that stand outside the region and show up in what is read */
    int ncover;
    uint32_t *thumb; /* the canvas, small: tw wide, room for tcap rows; NULL when there is none */
    int tw, tcap;

    /* to be read by the program */
    bool first;       /* no frame yet */
    bool lost;        /* the last frame fits nowhere: scroll back a little */
    bool across;      /* the picture grows to the right */
    bool decided;     /* the program said so: no move changes it */
    int w, h;
    uint32_t *canvas; /* the picture; reserved for max_rows, committed as it grows */
    int rows, max_rows;
    int pos;          /* the canvas row at the top of the last frame that fitted */
    int trows;        /* finished rows of thumb */

    /* the stitcher's own */
    Img shot;         /* the frame just read */
    size_t committed; /* bytes */
    int max_cells;    /* pixels reserved: a program may lower max_rows */
    uint32_t *chash;  /* STRIPS hashes per canvas row */
    uint32_t *fhash, *phash; /* per row of this frame, of the last one that fitted */
    uint8_t *ctex, *ftex, *ptex; /* per row 8-bit non-flat strip mask */
    uint8_t *csig, *fsig, *psig; /* SIG_BINS luma signature per row */
    uint32_t *ref_px; /* reference frame pixels for static-element detection */
    int ref_pos;
    int gw, gh, chealed_stride;
    uint8_t *tile_stat, *tile_mask, *row_stat, *row_has_mask;
    uint16_t *csy;    /* screen row each canvas row originally came from */
    uint8_t *chealed; /* per-canvas-row bitset of healed grid columns */
    uint32_t *ty_bins; /* active SIG_BINS mask per tile row for place_fuzzy */
    int foot_est, head_est;
    bool healed_any;
    int x0, sw, nstrips; /* the strips: first column, width, active count (1..STRIPS) */
    int last_vel;        /* recent scroll delta for local search & continuity disambiguation */
    ScrollSlot *table;
    int tsize;
    int *vote;
} ScrollState;

extern ScrollState scroll_state;

/* True when a flat patch would erase existing textured pixels. */
bool scroll_flat_patch(const uint32_t *patch, int32_t patch_stride,
                       const uint32_t *existing, int32_t existing_stride,
                       int32_t width, int32_t height);

bool scroll_stitch_start(int w, int h); /* false: out of memory; free it all the same */
void scroll_stitch_free(void);
/* The page is known to scroll sideways. After scroll_track_open, before the first frame; false:
 * out of memory. */
bool scroll_stitch_across(void);
/* Adds the frame just read. False when it shows nothing new. */
bool scroll_stitch_frame(void);
void scroll_stitch_finish(void);
/* The picture the right way round, *w by *h: canvas itself, or when across a copy (NULL: out of
 * memory) that is not L's any more: mem_release it, 4 bytes a pixel. */
uint32_t *scroll_picture(int *w, int *h);
void scroll_thumb_update(void);

/* The picture to read the next frame into, and the part of the screen it stands for. */
Img *scroll_frame(RECT *at);
void scroll_frame_done(void);

/* The part of the screen worth reading for the region: itself when that is enough. */
RECT scroll_track_area(void);
/* Read area from now on: the one above, cut to the screen and to the window that scrolls.
 * True when it is more than the region: windows of the program there would hide the page. Put
 * them into cover, or leave them out of what is read. */
bool scroll_track_open(RECT area);
