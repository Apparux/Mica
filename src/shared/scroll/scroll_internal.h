/* Between scroll_stitch.c, scroll_track.c and scroll_axis.c. */
#pragma once
#include "scroll_stitch.h"

#define L scroll_state

#define STRIPS 8
#define MAX_ROWS 32000        /* of the long picture */
#define MAX_PIXELS 40000000   /* and of its size: 160 MB */
#define TILE 8                /* static-occlusion grid tile size */
#define SIG_BINS 32           /* coarse luma bins per row for fuzzy fallback */

uint32_t scroll_strip_hash(const uint32_t *p, int n, bool *textured_out);
void scroll_stitch_first(void);   /* L.shot is the first frame */
void scroll_stitch_release(void); /* what scroll_stitch_start took, not the trackers */

/* scroll_axis.c: which way the picture grows */
/* While nothing was stitched, the first move decides; so it does again back at the start. */
static inline bool scroll_axis_open(void) { return !L.decided && L.rows <= L.h; }
/* The page moved the other way: start over that way from the last frame that fitted. True: the
 * frame just read is in L.shot again, turned, and lies moved rows further on. */
bool scroll_axis_turn(bool tracked, int *moved);
/* w by h pixels of src to h by w of dst, turned over the diagonal; strides in pixels. */
void scroll_transpose(uint32_t *dst, int dstride, const uint32_t *src, int sstride, int w, int h);

/* scroll_track.c: how far the page moved, from the region and the page around it */
void scroll_track_close(void);
bool scroll_track_across(void);
bool scroll_track_hash(void);
bool scroll_track_find(int *d_out);
bool scroll_track_turns(bool tracked, int *d_out);
bool scroll_track_partly(void);
void scroll_track_swap(void);
void scroll_track_shot(bool ref);
bool scroll_track_allows(int d);
bool scroll_track_blind(void);
void scroll_track_keep(void);
const uint32_t *scroll_track_row(int now, int was);
