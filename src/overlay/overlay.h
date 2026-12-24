/* The full-screen capture overlay: selection, annotation, output. */
#pragma once
#include "core/common.h"
#include "core/config.h"
#include <stddef.h>

/* Where the time from hotkey to visible overlay went (milliseconds). */
typedef struct {
    double total;   /* hotkey handler start -> overlay uncloaked (visible from the next DWM frame) */
    double grab;    /* screen capture; the overlay window is prepared during its GPU wait */
    double windows; /* window enumeration, runs in parallel with grab */
    double paint;   /* first full-screen paint */
    double focus;   /* activation after becoming visible (does not delay what you see) */
} OvTiming;

/* Layout must stay in sync with OVT_* in core/asm.inc. */
_Static_assert(offsetof(OvTiming, total) == 0 && offsetof(OvTiming, grab) == 8 &&
               offsetof(OvTiming, windows) == 16 && offsetof(OvTiming, paint) == 24 &&
               offsetof(OvTiming, focus) == 32 && sizeof(OvTiming) == 40,
               "OvTiming layout matches core/asm.inc");

extern uint8_t ov_auto_copy;
bool capture_privacy_whole_line(void);
bool ov_init(HINSTANCE inst, HWND daemon);
bool ov_begin(void);      /* start an interactive capture; false if busy or failed */
bool ov_begin_pick(void); /* the color picker: the same overlay, no selection */
bool ov_begin_ruler(void); /* the screen ruler: the same overlay, no selection */
bool ov_begin_record(void); /* pick an area, then record it to a video file */
/* im edited in place, its top-left at x, y on the screen, as a capture's selection is. done, once it is over: im with what
 * was drawn on it, which done takes, or NULL when it is to stay as it was. im is needed during the call only. */
bool ov_begin_picture(const Img *im, int x, int y, void (*done)(Img *img));
bool ov_active(void);
void ov_pin_hotkey(void); /* pin hotkey pressed while capturing */
void ruler_copy(void);    /* the ruler's readout as text, without leaving it */
void ov_cancel(void);
void enter_copy(const RECT *r);
void ov_live_text_set_enabled(bool on);
void ov_live_text_ocr_available(void);
bool ov_live_text_apply(int serial, const void *wire, size_t size);
void ov_qr_set_enabled(bool on);
void ov_qr_drain(void);
void ov_qr_layout_flush(void);
void ov_qr_on_panel_closed(void);
bool ov_last_timing(OvTiming *t); /* false before the first capture */
/* ov_toolbar.c: per-capture toolbar snapshot, tips, and shortcuts. */
extern int tb_order[], tb_count;
extern unsigned tb_enabled;
extern int tb_more_tools[T_LAST], tb_more_tools_count;
extern int tb_more_actions[TB_ACT_COUNT + 1], tb_more_actions_count;
extern uint32_t tb_tip_gen;
const WCHAR *ov_toolbar_tip(int id);
int ov_toolbar_hotkey(UINT vk, UINT mods);
void ov_toolbar_begin(void);

/* ov_dialogs.c: the user leaves (Esc, a close button) or enters exact selection geometry. */
void ov_leave(void);        /* the capture itself: asks when a selection is made */
bool leave_ok(HWND owner);  /* the question alone, above owner; true: leave */
bool size_ask(RECT *r);     /* the selection's position and size typed in; true: r is the new selection */
bool ov_dialog_asking(void); /* true while leave_ok or size_ask modal dialog is open */

/* Host hooks implemented by src/app/ for overlay toolbar and dialogs. */
const ToolbarLayout *ov_host_toolbar(const WCHAR **pin_hotkey_out);
int ov_host_theme(void);
bool ov_host_exit_ask(void);
void ov_host_disable_exit_ask(void);
void ov_host_beautify(BeautifyPrefs *out);
bool ov_beautify_alpha(void);
void color_hex_set(int on); /* main.c: keep the picker's HEX / RGB choice */
int pick_picked(uint32_t rgb, int sx, int sy); /* main.c: non-zero if `pick --wait` handled it and picker should close */
/* main.c: a capture was copied or pinned and is off the screen. While the settings say "also save",
 * its picture goes into a file too. x, y: the middle of where it was on the screen. */
void also_save(const uint32_t *px, int w, int h, int x, int y);
/* main.c: what came of a capture, for the caller of `capture` (capture_end). The capture tells the copy, the pin, a
 * file saved through the dialog, the text panel used (END_TEXT), a long screenshot begun with its selection (END_LONG),
 * that long screenshot over (END_LONG_DONE), and that it closes (capture_closing, from ov_cancel). Each capture_*
 * below does what the function it stands in for does, and tells it. */
enum { END_CANCEL, END_COPY, END_PIN, END_SAVE, END_TEXT, END_LONG, END_LONG_DONE };
void capture_note(int how, const WCHAR *file, bool ok);
void capture_closing(void);
/* clip_put_image; nothing yet when `capture` asked for outputs in place of the copy */
bool capture_copy(HWND owner, const uint32_t *px, int stride, int w, int h);
void capture_copied(const uint32_t *px, int w, int h, int x, int y); /* also_save, after the copy */
bool capture_pin(Img *img, int x, int y, bool at_cursor);             /* pin_add */
bool capture_saved(const WCHAR *path, const uint32_t *px, int stride, int w, int h); /* image_save */

#ifdef MICA_DEMO
/* README image generator only (tools/mkdemo.c). Tool ids follow the toolbar:
 * 1 rect, 2 ellipse, 3 line, 4 arrow, 5 pen, 6 marker, 7 mosaic, 8 text, 9 number. */
typedef struct {
    int tool, color_idx, size_idx;
    POINT a, b;
    const WCHAR *text;
} DemoAnno;

typedef struct {
    int phase;   /* 1: choosing (highlight + magnifier), 2: editing (toolbar), 3: annotated selection only */
    RECT sel;    /* phase 1: highlighted window; phase 2: selection */
    POINT cursor;
    int tool, color_idx, size_idx, hover; /* hover: toolbar id whose tooltip shows */
    int nanno;
    DemoAnno anno[16];
} DemoScene;

bool ov_demo_render(const Img *screen, float scale, const DemoScene *sc, Img *out);
#endif
