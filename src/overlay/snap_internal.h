/* The two threads that look for elements while an area is chosen. Rectangles are in
 * physical screen coordinates. */
#pragma once
#include "capture/shot.h"
#include "overlay/ov_layout.inc"
#include "shared/detect/panels.h"

/* ---- snap_panels.c: the frozen pixels; one immutable result per monitor ---- */

typedef struct SnapPanels SnapPanels;

SnapPanels *snap_panels_start(const Shot *shot, POINT cur, HWND overlay);
const PanelList *snap_panels_get(SnapPanels *panels, int tile);
void snap_panels_stop(SnapPanels *panels);

/* ---- snap_tree.c: UI Automation ---- */

#define SNAP_CACHE 512 /* elements known of the window under the mouse */

typedef struct {
    RECT rc;
    bool container; /* it only holds others: nothing need be painted where it ends */
    enum { CUT_UNKNOWN, CUT_NOTHING, CUT_CONTENT } cut; /* what the pixels say, for the capture's thread */
} SnapBox;

typedef struct SnapTree SnapTree;

SnapTree *snap_tree_start(HWND overlay); /* posts WM_APP_SNAP_READY; NULL: no thread */
/* What is at the point of the window is wanted; a request not yet begun is replaced.
 * true: another window than before. */
bool snap_tree_ask(SnapTree *t, HWND target, const RECT *bounds, POINT point);
/* All that is known of the window, if that is news, into out[SNAP_CACHE]: how many; -1: no news. */
int snap_tree_take(SnapTree *t, SnapBox *out);
void snap_tree_stop(SnapTree *t); /* without waiting: the thread finishes the call it is in, then frees t */
