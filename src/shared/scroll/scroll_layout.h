/* Where the preview of a long screenshot stands. s: the screen's scaling (1 = 100%). */
#pragma once
#include "../base.h"
#include <math.h>

static inline int scroll_px_s(float v, float s) { return (int)lroundf(v * s); }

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
