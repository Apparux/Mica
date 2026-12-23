/* One immutable result per monitor. Rectangles are in physical screen coordinates. */
#pragma once
#include "capture/shot.h"
#include "shared/detect/panels.h"

typedef struct SnapPanels SnapPanels;

SnapPanels *snap_panels_start(const Shot *shot, POINT cur, HWND overlay);
const PanelList *snap_panels_get(SnapPanels *panels, int tile);
void snap_panels_stop(SnapPanels *panels);
