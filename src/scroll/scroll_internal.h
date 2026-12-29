/* Private window state and internal declarations for src/scroll/. */
#pragma once
#include "scroll/scroll.h"
#include "shared/scroll/scroll_auto.h"
#include "shared/scroll/scroll_stitch.h"
#include "shared/scroll/scroll_layout.h"

#define L scroll_state

enum { BT_AUTO, BT_OCR, BT_OCRCOPY, BT_EDIT, BT_PIN, BT_SAVE, BT_CLOSE, BT_OK, BT_COUNT }; /* the bar's buttons, left to right */

typedef struct {
    bool on;
    bool reading; /* the text panel shows the picture's text: nothing is added meanwhile */
    bool locked;  /* true once scrolling produces extra rows: border is locked and click-through */
    RECT vscr_rc; /* virtual desktop bounds for border resize/move */
    int frame_t;
    int drag_edges;
    POINT drag_pt;
    RECT drag_rc0;
    HWND frame, bar, view, tip;
    WCHAR tip_text[96];
    bool wide;        /* the page around the region is read as well */
    bool clear;       /* a low region: all of them are excluded from capture, rows next to it are needed */
    int quiet;        /* ticks without a change */
    ULONGLONG last_ui_ms;
    bool ui_dirty;
    Img handleimg, barimg, viewimg;
    int hover, down;  /* the bar's button under the mouse, pressed; -1 none */
    ScrollAuto run;   /* the page scrolls by itself */
    bool want_mouse;  /* it would, were the mouse on the page */
    HWND target, root; /* the window it goes to, */
    RECT bounds;      /* where that one stands */
    POINT at, hand;   /* the point in it, and where the user scrolled by hand */
    bool by_hand;
} ScrollUi;

extern ScrollUi scroll_ui;
#define U scroll_ui

static inline int scroll_px(float v) { return scroll_px_s(v, L.s); }

/* scroll_grab.c */
bool scroll_grab_open(void); /* true when the page around the region is read as well */
bool scroll_grab(void);
bool scroll_target_ready(bool window_mode, HWND target, HWND root, POINT pt, const RECT *bounds);

/* scroll_drive.c */
bool scroll_drive_start(bool sideways); /* false: no page there */
void scroll_drive_stop(void);
void scroll_drive_tick(bool changed);
/* While it scrolls by itself it finds its way back alone. */
static inline bool scroll_shows_lost(void) { return L.lost && !U.run.on; }

/* scroll_render.c */
bool scroll_bar_has(int i);
int scroll_bar_count(void);
RECT scroll_bar_button(int i);
void scroll_bar_update(void);
void scroll_bar_paint(HWND h);
void scroll_view_update(void);
void scroll_view_paint(HWND h);
