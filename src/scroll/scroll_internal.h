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
    RECT cover[3];    /* where those stand outside the region and show up in what is read */
    int ncover;
    bool clear;       /* a low region: all of them are excluded from capture, rows next to it are needed */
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

/* The preview: a card that hugs the small copy of the canvas and grows with it, upward
 * from a bottom edge that stays put, until it is as high as rc; then the copy moves up in it. */
typedef struct {
    RECT rc; /* the card at its highest, on the screen */
    int tw;  /* width of the small copy: never wider than the region */
} ScrollViewLayout;

static inline int scroll_view_pad(float s) { return scroll_px_s(6, s); }

static inline bool scroll_view_layout(RECT rc, RECT mon, RECT work, RECT bar_rc, int frame_t, float s,
                                      ScrollViewLayout *out)
{
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0)
        return false;
    int gap = frame_t + scroll_px_s(8, s), pad = scroll_view_pad(s);
    int vh = CLAMPI(h, scroll_px_s(320, s), scroll_px_s(560, s));
    /* wide enough to read, with what is on the screen now taking at most half the height */
    int whole = (int)((int64_t)(vh - 2 * pad) * w / h);
    int most = MAXI(whole / 2, MINI(whole, scroll_px_s(40, s)));
    int tw = MAXI(1, MINI(MINI(CLAMPI(w / 5, scroll_px_s(96, s), scroll_px_s(200, s)), most), w));
    int vw = tw + 2 * pad;
    int vx = rc.right + gap;
    if (vx + vw > mon.right)
        vx = rc.left - gap - vw;
    if (vx < mon.left) /* no room on either side: over the region */
        vx = CLAMPI(rc.right - scroll_px_s(12, s) - vw, mon.left, MAXI(mon.left, mon.right - vw));

    int y0 = MAXI(mon.top, MINI(work.top, rc.top)), y1 = MINI(mon.bottom, MAXI(work.bottom, rc.bottom));
    int bar_gap = scroll_px_s(6, s);
    if (bar_rc.right > bar_rc.left && vx < bar_rc.right && vx + vw > bar_rc.left) {
        int above = bar_rc.top - bar_gap - y0, below = y1 - bar_rc.bottom - bar_gap;
        bool up = bar_rc.bottom > rc.top; /* the side of the bar the region is on */
        int room = up ? above : below, other = up ? below : above;
        if (room < MINI(vh, scroll_px_s(160, s)) && other > room)
            up = !up;
        if (up)
            y1 = bar_rc.top - bar_gap;
        else
            y0 = bar_rc.bottom + bar_gap;
    }
    vh = MINI(vh, y1 - y0);
    if (vh <= 4 * pad || vw > mon.right - mon.left)
        return false;
    int bottom = CLAMPI((int)rc.bottom, y0 + vh, y1);
    out->rc = (RECT){vx, bottom - vh, vx + vw, bottom};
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
uint32_t scroll_strip_hash(const uint32_t *p, int n, bool *textured_out);

/* scroll_track.c: how far the page moved, from the region and the page around it */
bool scroll_track_open(void);
void scroll_track_close(void);
bool scroll_track_grab(HDC scr, bool *ok);
bool scroll_track_hash(void);
bool scroll_track_find(int *d_out);
bool scroll_track_allows(int d);
bool scroll_track_blind(void);
void scroll_track_keep(void);
const uint32_t *scroll_track_row(int now, int was);

/* scroll_render.c */
int scroll_bar_first(void);
RECT scroll_bar_button(int i);
void scroll_bar_update(void);
void scroll_bar_paint(HWND h);
void scroll_view_update(void);
void scroll_view_paint(HWND h);
