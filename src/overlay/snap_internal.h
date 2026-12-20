/* One immutable result per monitor. Rectangles are in physical screen coordinates. */
#pragma once
#include "capture/shot.h"

typedef struct SnapPanels SnapPanels;
typedef struct {
    int count;
    RECT boxes[128];
} SnapPanelList;

SnapPanels *snap_panels_start(const Shot *shot, POINT cur, HWND overlay);
const SnapPanelList *snap_panels_get(SnapPanels *panels, int tile);
void snap_panels_stop(SnapPanels *panels);
