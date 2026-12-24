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

/* The same for a picture that grows to the right: a card above or below the region, on the side
 * the bar is not, that grows to the left from the region's right edge. tw is the copy's height. */
static inline bool scroll_view_layout_across(RECT rc, RECT mon, RECT work, RECT bar_rc, int frame_t, float s,
                                             ScrollViewLayout *out)
{
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0)
        return false;
    int gap = frame_t + scroll_px_s(8, s), bar_gap = scroll_px_s(6, s), pad = scroll_view_pad(s);
    int vw = MINI(CLAMPI(w, scroll_px_s(320, s), scroll_px_s(720, s)), (int)(mon.right - mon.left));
    int whole = (int)((int64_t)(vw - 2 * pad) * h / w);
    int most = MAXI(whole / 2, MINI(whole, scroll_px_s(40, s)));
    int tw = MAXI(1, MINI(MINI(CLAMPI(h / 5, scroll_px_s(72, s), scroll_px_s(160, s)), most), h));
    int vh = tw + 2 * pad;
    if (vw <= 4 * pad)
        return false;
    int right = CLAMPI((int)rc.right, mon.left + vw, mon.right);
    int y0 = MAXI(mon.top, MINI(work.top, rc.top)), y1 = MINI(mon.bottom, MAXI(work.bottom, rc.bottom));
    /* next to the region, else past the bar, else over the region's upper edge */
    int tops[] = {rc.top - gap - vh, rc.bottom + gap, bar_rc.top - bar_gap - vh, bar_rc.bottom + bar_gap,
                  CLAMPI((int)rc.top + scroll_px_s(12, s), y0, MAXI(y0, y1 - vh))};
    for (int i = 0; i < COUNTOF(tops); i++) {
        RECT v = {right - vw, tops[i], right, tops[i] + vh};
        RECT on_bar = rect_isect(v, bar_rc), on_region = rect_isect(v, rc);
        if (v.top < y0 || v.bottom > y1 || !rect_empty(&on_bar) || (i < 4 && !rect_empty(&on_region)))
            continue;
        out->rc = v;
        out->tw = tw;
        return true;
    }
    return false;
}
