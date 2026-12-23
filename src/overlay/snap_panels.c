/* Looks for panels in the frozen screens on a thread of its own (shared/detect/panels.c). */
#include "overlay/snap_internal.h"
#include "overlay/ov_layout.inc"

typedef struct {
    PanelTile look;
    POINT origin;
    bool ready;
} ScreenTile;

struct SnapPanels {
    LONG refs;
    SRWLOCK lock;
    bool stopped;
    HWND overlay;
    int first, count;
    ScreenTile tiles[];
};

/* The shot owns the pixels. Stop takes this lock exclusively before shot_free
 * may unmap them. */
static bool borrow(void *arg)
{
    SnapPanels *panels = arg;
    AcquireSRWLockShared(&panels->lock);
    if (!panels->stopped)
        return true;
    ReleaseSRWLockShared(&panels->lock);
    return false;
}

static void give_back(void *arg)
{
    ReleaseSRWLockShared(&((SnapPanels *)arg)->lock);
}

static void release_panels(SnapPanels *panels)
{
    if (!InterlockedDecrement(&panels->refs))
        mem_free(panels);
}

static DWORD WINAPI panel_worker(void *arg)
{
    SnapPanels *panels = arg;
    for (int i = 0; i < panels->count; i++) {
        ScreenTile *tile = &panels->tiles[(panels->first + i) % panels->count];
        PanelList *list = &tile->look.list;
        panel_detect(&tile->look);
        for (int k = 0; k < list->count; k++)
            OffsetRect(&list->boxes[k], tile->origin.x, tile->origin.y);
        AcquireSRWLockExclusive(&panels->lock);
        bool stopped = panels->stopped;
        tile->ready = !stopped;
        ReleaseSRWLockExclusive(&panels->lock);
        if (stopped)
            break;
        if (list->count)
            PostMessageW(panels->overlay, WM_APP_SNAP_READY, 0, 0);
    }
    release_panels(panels);
    return 0;
}

SnapPanels *snap_panels_start(const Shot *shot, POINT cur, HWND overlay)
{
    if (!shot->ntile)
        return NULL;
    SnapPanels *panels = mem_alloc(sizeof *panels + (size_t)shot->ntile * sizeof(ScreenTile));
    if (!panels)
        return NULL;
    panels->refs = 2;
    panels->overlay = overlay;
    panels->first = shot_tile_at(shot, cur.x, cur.y);
    panels->count = shot->ntile;
    for (int i = 0; i < shot->ntile; i++) {
        const Tile *src = &shot->tile[i];
        ScreenTile *tile = &panels->tiles[i];
        tile->look = (PanelTile){.bits = src->bits, .pitch = src->pitch, .width = src->rc.right - src->rc.left,
                                 .height = src->rc.bottom - src->rc.top, .borrow = borrow, .give_back = give_back,
                                 .arg = panels};
        tile->origin = (POINT){shot->vx + src->rc.left, shot->vy + src->rc.top};
    }
    HANDLE thread = CreateThread(NULL, 0, panel_worker, panels, 0, NULL);
    if (!thread) {
        mem_free(panels);
        return NULL;
    }
    CloseHandle(thread);
    return panels;
}

const PanelList *snap_panels_get(SnapPanels *panels, int tile)
{
    AcquireSRWLockShared(&panels->lock);
    const ScreenTile *t = &panels->tiles[tile];
    const PanelList *list = t->ready ? &t->look.list : NULL;
    ReleaseSRWLockShared(&panels->lock);
    return list;
}

void snap_panels_stop(SnapPanels *panels)
{
    AcquireSRWLockExclusive(&panels->lock);
    panels->stopped = true;
    ReleaseSRWLockExclusive(&panels->lock);
    release_panels(panels);
}
