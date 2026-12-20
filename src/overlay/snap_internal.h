/* One immutable result per monitor. Rectangles are in physical screen coordinates. */
#pragma once
#include "capture/shot.h"

typedef struct SnapPanels SnapPanels;
#define SNAP_PANEL_MAX 128
typedef struct {
    int count;
    int group_start, row_start; /* painted boxes, aligned groups, then form rows */
    RECT boxes[SNAP_PANEL_MAX];
} SnapPanelList;

static inline bool contains(const RECT *outer, const RECT *inner)
{
    return outer->left <= inner->left && outer->top <= inner->top && outer->right >= inner->right &&
           outer->bottom >= inner->bottom;
}

SnapPanels *snap_panels_start(const Shot *shot, POINT cur, HWND overlay);
const SnapPanelList *snap_panels_get(SnapPanels *panels, int tile);
void snap_panels_stop(SnapPanels *panels);
