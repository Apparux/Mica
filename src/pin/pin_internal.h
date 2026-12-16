/* Shared only by the pin window and its renderer. */
#pragma once
#include "pin/pin_text.h"

#define PIN_COL_ACCENT 0x2563EBu
#define WM_PIN_ZOOM_FRAME (WM_APP + 79)
#define PIN_TIMER_REST 2

typedef struct {
    HANDLE clock;
    PTP_WAIT wait;
    double last_ms, end_ms;
    POINT anchor;
    float fx, fy, target;
} PinWheel;

typedef struct Pin {
    int id;
    HWND hwnd; /* NULL: the window is gone, a save still holds the picture */
    Img img;
    PinText *text;
    bool selecting;
    PinPos focus;
    Img scaled_cache;
    const Img *resize_frame; /* borrowed during synchronous resize only */
    bool zoom_layer; /* UpdateLayeredWindow owns presentation until zoom settles */
    bool cache_rough;
    float zoom;
    PinWheel wheel;
    int alpha; /* percent, 10..100 */
    bool top;  /* this pin above other windows, whatever the setting for all of them says */
    bool drag;
    int resize_edge; /* bitmask of PIN_EDGE_* during edge/corner resize */
    POINT drag_pt, win_pt;
    RECT win_rc;
    bool esc_down;
    bool rough;    /* fast preview while resizing a large pin */
    bool shelf_over;
    bool hovered;
    bool win11_round;
    bool win11_border;
    DWORD corner_pref;
    uint32_t border_rgb;
    int saving;    /* save dialogs open for this pin */
    RECT label_rc; /* what the label covers; empty: none shows */
    float label_s; /* the scale label_rc was measured at */
    WCHAR label[32];
    struct Pin *next;
} Pin;

bool pin_is_active(const Pin *p);
uint32_t pin_border_rgb(const Pin *p);
HFONT pin_label_font(float s, const WCHAR *text);
bool pin_scale_preview(const Img *src, int w, int h);
bool pin_scale_filtered(const Img *src, int w, int h);
bool pin_resample(const Img *src, int w, int h, Img *dst, int left, int top);
void pin_wheel_input(Pin *p, int delta, POINT anchor);
void pin_wheel_tick(Pin *p);
void pin_wheel_cancel(Pin *p);
void pin_zoom_reset(Pin *p);
void pin_resize_zoom(Pin *p, float z, int x, int y, int w, int h);
void pin_resize(Pin *p, int x, int y, int w, int h, bool frame);
void pin_finish_resize(Pin *p, bool frame);
void pin_apply_alpha(Pin *p);
void pin_paint(Pin *p, bool frame);
