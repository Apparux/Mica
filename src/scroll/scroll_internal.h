/* Private stitcher state and internal declarations for src/scroll/. */
#pragma once
#include "scroll/scroll.h"
#include <math.h>

#define STRIPS 8
#define MAX_ROWS 32000        /* of the long picture */
#define MAX_PIXELS 40000000   /* and of its size: 160 MB */
#define TILE 8                /* static-occlusion grid tile size */
#define SIG_BINS 32           /* coarse luma bins per row for fuzzy fallback */

typedef struct {
    uint32_t key; /* a row's hash; 0: free */
    int32_t n;    /* canvas rows that have it */
    int32_t row[3];
} ScrollSlot;

enum { BT_OCR, BT_OCRCOPY, BT_EDIT, BT_PIN, BT_SAVE, BT_CLOSE, BT_OK, BT_COUNT }; /* the bar's buttons, left to right */

typedef struct {
    bool on, first, lost;
    bool reading; /* the text panel shows the picture's text: nothing is added meanwhile */
    bool locked;  /* true once scrolling produces extra rows: border is locked and click-through */
    bool frame_excluded; /* true when WDA_EXCLUDEFROMCAPTURE succeeded on L.frame */
    bool bar_excluded; /* current WDA_EXCLUDEFROMCAPTURE state of L.bar */
    RECT rc; /* the region on the screen */
    RECT vscr_rc; /* virtual desktop bounds for border resize/move */
    int w, h;
    float s;
    int frame_t;
    int drag_edges;
    POINT drag_pt;
    RECT drag_rc0;
    HWND frame, bar, view;
    Img shot;         /* the frame just read */
    uint32_t *canvas; /* reserved for max_rows, committed as it grows */
    size_t committed; /* bytes */
    int rows, max_rows;
    int pos;          /* the canvas row at the top of the last frame that fitted */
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
    int x0, sw;       /* the strips: first column, width */
    ScrollSlot *table;
    int tsize;
    int *vote;
    int quiet;        /* ticks without a change */
    ULONGLONG last_ui_ms;
    bool ui_dirty;
    uint32_t *thumb;  /* the canvas, small: tw wide */
    int tw, trows, tcap;
    Img handleimg, barimg, viewimg;
    int hover, down;  /* the bar's button under the mouse, pressed; -1 none */
} ScrollState;

extern ScrollState L;

static inline int scroll_px(float v) { return (int)lroundf(v * L.s); }

/* scroll_stitch.c */
bool scroll_stitch_start(int w, int h);
void scroll_stitch_free(void);
bool scroll_stitch_frame(void);
void scroll_stitch_finish(void);
void scroll_thumb_update(void);
bool scroll_grab(void);

/* scroll_render.c */
int scroll_bar_first(void);
RECT scroll_bar_button(int i);
void scroll_bar_update(void);
void scroll_bar_paint(HWND h);
void scroll_view_update(void);
void scroll_view_paint(HWND h);
