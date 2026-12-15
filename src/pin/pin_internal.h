/* Shared only by the pin window and its renderer. */
#pragma once
#include "pin/pin_text.h"

#define PIN_COL_ACCENT 0x2563EBu

typedef struct Pin {
    int id;
    HWND hwnd; /* NULL: the window is gone, a save still holds the picture */
    Img img;
    PinText *text;
    bool selecting;
    PinPos focus;
    Img scaled_cache;
    bool cache_rough;
    float zoom;
    int alpha; /* percent, 10..100 */
    bool top;  /* this pin above other windows, whatever the setting for all of them says */
    bool drag;
    int resize_edge; /* bitmask of PIN_EDGE_* during edge/corner resize */
    POINT drag_pt, win_pt;
    RECT win_rc;
    bool esc_down;
    bool rough;    /* shrunk while the wheel turns: stretched the fast way until it rests */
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
bool pin_enlarged(Pin *p, const RECT *rc);
void pin_paint(Pin *p, bool frame);
