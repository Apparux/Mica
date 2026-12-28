/* Reads the screen for a long screenshot: the region, and the page around it when that helps. */
#include "scroll/scroll_internal.h"

/* The part of the screen to read: as much of the window under the region as helps, or the
 * region alone when it is large enough by itself or nothing can be added. */
static RECT page_area(RECT rc)
{
    RECT area = scroll_track_area();
    if (rect_eq(&area, &rc))
        return rc;
    POINT mid = {(rc.left + rc.right) / 2, (rc.top + rc.bottom) / 2};
    HWND under = WindowFromPoint(mid);
    if (!under || under == U.frame || under == U.bar || under == U.view)
        return rc;
    RECT pane;
    for (;;) { /* the innermost window that holds the region: a list, a page, else the whole window */
        if (!GetClientRect(under, &pane))
            return rc;
        MapWindowPoints(under, NULL, (POINT *)&pane, 2);
        HWND up = GetAncestor(under, GA_PARENT);
        if ((pane.left <= rc.left && pane.top <= rc.top && pane.right >= rc.right && pane.bottom >= rc.bottom) ||
            !up || up == GetDesktopWindow())
            break;
        under = up;
    }
    MONITORINFO mi = {sizeof mi};
    if (!GetMonitorInfoW(MonitorFromRect(&rc, MONITOR_DEFAULTTONEAREST), &mi))
        return rc;
    return rect_union(rect_isect(rect_isect(area, pane), mi.rcMonitor), rc);
}

bool scroll_grab_open(void)
{
    RECT area = page_area(L.rc);
    bool wide = scroll_track_open(area);
    LOGF("scroll", "track area=(%d,%d,%d,%d) wide=%d", (int)area.left, (int)area.top, (int)area.right,
         (int)area.bottom, wide);
    return wide;
}

bool scroll_grab(void)
{
    HDC scr = GetDC(NULL);
    if (!scr)
        return false;
    /* DWM hands out layered windows with or without CAPTUREBLT: Mica's own must stay clear
       of the region or be excluded from capture (scroll_ui.c, cover_sync). */
    RECT at;
    Img *im = scroll_frame(&at);
    BOOL ok = BitBlt(im->dc, 0, 0, im->w, im->h, scr, at.left, at.top, SRCCOPY);
    ReleaseDC(NULL, scr);
    if (ok)
        scroll_frame_done();
    return ok != 0;
}

/* Keep the target stationary and unminimized without requiring foreground focus; screen mode also checks occlusion. */
bool scroll_target_ready(bool window_mode, HWND target, HWND root, POINT pt, const RECT *bounds)
{
    RECT now;
    if (!IsWindow(target) || !IsWindow(root) || !IsWindowVisible(root) || IsIconic(root) ||
        !GetWindowRect(root, &now) || !EqualRect(&now, bounds))
        return false;
    return window_mode || GetAncestor(WindowFromPoint(pt), GA_ROOT) == root;
}
