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
    int x0, sw, nstrips; /* the strips: first column, width, active count (1..STRIPS) */
    int last_vel;        /* recent scroll delta for local search & continuity disambiguation */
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

static inline int scroll_px_s(float v, float s) { return (int)lroundf(v * s); }
static inline int scroll_px(float v) { return scroll_px_s(v, L.s); }

typedef struct {
    RECT rc;
    int tw;
} ScrollViewLayout;

static inline RECT scroll_view_well_s(int vw, int vh, float s)
{
    int pad = scroll_px_s(8, s);
    bool show_hdr = vh >= scroll_px_s(136, s);
    int hdr_h = show_hdr ? scroll_px_s(22, s) : 0;
    return (RECT){pad, show_hdr ? (pad + hdr_h + scroll_px_s(6, s)) : pad, vw - pad, vh - pad};
}

static inline RECT scroll_view_well(int vw, int vh) { return scroll_view_well_s(vw, vh, L.s); }

/* Place the preview card and pick a non-upscaling thumbnail width so at least ~1.5
 * capture heights fit inside the well without colliding with the control bar. */
static inline bool scroll_view_layout(RECT rc, RECT mon, RECT work, RECT bar_rc, int frame_t, float s,
                                      ScrollViewLayout *out)
{
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0)
        return false;
    int gap = frame_t + scroll_px_s(6, s), vpad = scroll_px_s(8, s);
    int vw = CLAMPI(w / 5, scroll_px_s(110, s), scroll_px_s(188, s));
    int vx = rc.right + gap;
    if (vx + vw > mon.right)
        vx = rc.left - gap - vw;
    if (vx < mon.left || vx + vw > mon.right) {
        /* No side lane fits: keep the full preview visible over the selection. */
        vw = MINI(vw, mon.right - mon.left);
        vx = CLAMPI(rc.right - vw, mon.left, mon.right - vw);
    }
    if (vw <= 2 * vpad || vx < mon.left || vx + vw > mon.right)
        return false;

    int bar_gap = scroll_px_s(6, s);
    int min_vh = scroll_px_s(220, s);
    int y_min = MAXI(mon.top, MINI(work.top, rc.top));
    int y_max = MINI(mon.bottom, MAXI(work.bottom, rc.bottom));
    bool bar_valid = bar_rc.right > bar_rc.left && bar_rc.bottom > bar_rc.top;
    if (bar_valid && vx < bar_rc.right && vx + vw > bar_rc.left) {
        int above_max = MINI(y_max, bar_rc.top - bar_gap);
        int below_min = MAXI(y_min, bar_rc.bottom + bar_gap);
        int pref_h = MINI(min_vh, MAXI(h, scroll_px_s(140, s)));
        if (bar_rc.top >= rc.bottom) {
            if (above_max - y_min >= pref_h || above_max - y_min >= y_max - below_min)
                y_max = above_max;
            else
                y_min = below_min;
        } else if (bar_rc.bottom <= rc.top) {
            if (y_max - below_min >= pref_h || y_max - below_min >= above_max - y_min)
                y_min = below_min;
            else
                y_max = above_max;
        } else if (above_max - y_min >= min_vh) {
            y_max = above_max;
        }
    }
    int avail_h = y_max - y_min;
    if (avail_h <= 2 * vpad) {
        y_min = mon.top;
        y_max = mon.bottom;
        avail_h = y_max - y_min;
    }
    int vh = MINI(MAXI(h, min_vh), avail_h);
    int vy = CLAMPI(rc.top, y_min, MAXI(y_min, y_max - vh));

    RECT well = scroll_view_well_s(vw, vh, s);
    int well_w = well.right - well.left;
    int well_h = well.bottom - well.top;
    if (well_w <= 4 || well_h <= 4)
        return false;

    int max_tw = MINI(well_w, w);
    int tw_fit = (int)(((int64_t)((well_h * 2) / 3) * w) / h);
    int min_tw = MINI(max_tw, 24);
    int tw = MAXI(1, CLAMPI(tw_fit, min_tw, max_tw));
    out->rc = (RECT){vx, vy, vx + vw, vy + vh};
    out->tw = tw;
    return true;
}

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
