/* Between scroll_stitch.c and scroll_track.c. */
#pragma once
#include "scroll_stitch.h"

#define L scroll_state

#define STRIPS 8
#define MAX_ROWS 32000        /* of the long picture */
#define MAX_PIXELS 40000000   /* and of its size: 160 MB */
#define TILE 8                /* static-occlusion grid tile size */
#define SIG_BINS 32           /* coarse luma bins per row for fuzzy fallback */

uint32_t scroll_strip_hash(const uint32_t *p, int n, bool *textured_out);

/* scroll_track.c: how far the page moved, from the region and the page around it */
void scroll_track_close(void);
bool scroll_track_hash(void);
bool scroll_track_find(int *d_out);
bool scroll_track_allows(int d);
bool scroll_track_blind(void);
void scroll_track_keep(void);
const uint32_t *scroll_track_row(int now, int was);
