/* Multi-monitor top-edge trigger strips, fullscreen suppression, and closed-state edge watcher. */
#include "shelf/shelf_internal.h"
#include <math.h>

static bool mon_has_top_neighbor(HMONITOR mon, const RECT *mon_rc, const ShelfEdge *all, int n)
{
    for (int i = 0; i < n; i++) {
        if (all[i].mon == mon)
            continue;
        const RECT *o = &all[i].mon_rc;
        if (o->left < mon_rc->right && o->right > mon_rc->left) {
            int diff = o->bottom - mon_rc->top;
            if (diff >= -2 && diff <= 2)
                return true;
        }
    }
    return false;
}

typedef struct {
    HMONITOR target;
    RECT rc;
    bool has;
} TopNeighborCtx;

static BOOL CALLBACK top_neighbor_cb(HMONITOR m, HDC dc, LPRECT r, LPARAM lp)
{
    (void)dc;
    (void)r;
    TopNeighborCtx *c = (TopNeighborCtx *)lp;
    if (m == c->target)
        return TRUE;
    MONITORINFO mi = {sizeof mi};
    if (GetMonitorInfoW(m, &mi)) {
        if (mi.rcMonitor.left < c->rc.right && mi.rcMonitor.right > c->rc.left) {
            int diff = mi.rcMonitor.bottom - c->rc.top;
            if (diff >= -2 && diff <= 2) {
                c->has = true;
                return FALSE;
            }
        }
    }
    return TRUE;
}

bool shelf_point_has_top_neighbor(HMONITOR target, const RECT *target_rc)
{
    TopNeighborCtx ctx = {target, *target_rc, false};
    EnumDisplayMonitors(NULL, NULL, top_neighbor_cb, (LPARAM)&ctx);
    return ctx.has;
}

bool shelf_any_btn_down(void)
{
    return ((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON) | GetAsyncKeyState(VK_MBUTTON)) & 0x8000) != 0;
}

static bool shelf_any_active_edge(void)
{
    if (g_shelf.count <= 0)
        return false;
    for (int i = 0; i < g_shelf.edge_count; i++) {
        const ShelfEdge *e = &g_shelf.edges[i];
        if (!e->fs_hidden && !rect_empty(&e->edge_rc))
            return true;
    }
    return false;
}

void shelf_sync_watch_timer(void)
{
    if (!g_shelf.hwnd)
        return;
    UINT want = 0;
    if (shelf_is_open())
        want = 60;
    else if (g_shelf.edge_hover_idx >= 0)
        want = 50;
    else if (shelf_any_active_edge())
        want = 120;

    if (want == g_shelf.watch_ms)
        return;
    if (want)
        SetTimer(g_shelf.hwnd, SHELF_TIMER_WATCH, want, NULL);
    else
        KillTimer(g_shelf.hwnd, SHELF_TIMER_WATCH);
    g_shelf.watch_ms = want;
}

static bool fg_is_fullscreen(HWND w, HMONITOR *out_mon)
{
    if (!w || !IsWindowVisible(w))
        return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (!pid || pid == GetCurrentProcessId())
        return false;
    DWORD shell = 0;
    GetWindowThreadProcessId(GetShellWindow(), &shell);
    if (pid == shell)
        return false;
    WCHAR cls[32];
    if (!GetClassNameW(w, cls, COUNTOF(cls)) || !lstrcmpW(cls, L"Windows.UI.Core.CoreWindow"))
        return false;
    bool is_mica = !wcsncmp(cls, L"Mica.", 5);
    if ((GetWindowLongW(w, GWL_STYLE) & WS_MAXIMIZE) ||
        (!is_mica && (GetWindowLongW(w, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)))
        return false;
    RECT r;
    MONITORINFO mi = {sizeof mi};
    HMONITOR m = MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST);
    if (!m || !GetClientRect(w, &r) || !GetMonitorInfoW(m, &mi))
        return false;
    MapWindowPoints(w, NULL, (POINT *)&r, 2);
    if (r.left <= mi.rcMonitor.left && r.top <= mi.rcMonitor.top && r.right >= mi.rcMonitor.right &&
        r.bottom >= mi.rcMonitor.bottom) {
        *out_mon = m;
        return true;
    }
    return false;
}

void shelf_check_fullscreen(void)
{
    HMONITOR fs_mon = NULL;
    bool fs = fg_is_fullscreen(GetForegroundWindow(), &fs_mon);
    bool changed = false;
    for (int i = 0; i < g_shelf.edge_count; i++) {
        bool hide = fs && g_shelf.edges[i].mon == fs_mon;
        if (g_shelf.edges[i].fs_hidden != hide) {
            g_shelf.edges[i].fs_hidden = hide;
            changed = true;
        }
    }
    if (fs && g_shelf.active_mon == fs_mon && g_shelf.target_expand > 0.f && !g_shelf.drop_cue &&
        !g_shelf.pinned_open)
        shelf_close();
    if (changed)
        shelf_sync_watch_timer();
}

void CALLBACK shelf_fg_hook(HWINEVENTHOOK hook, DWORD event, HWND w, LONG obj, LONG child, DWORD tid, DWORD t)
{
    (void)hook;
    (void)event;
    (void)w;
    (void)obj;
    (void)child;
    (void)tid;
    (void)t;
    shelf_check_fullscreen();
}

static BOOL CALLBACK enum_edge_cb(HMONITOR mon, HDC dc, LPRECT rc, LPARAM lp)
{
    (void)dc;
    (void)rc;
    (void)lp;
    if (g_shelf.edge_count >= SHELF_MAX_EDGES)
        return FALSE;
    MONITORINFO mi = {sizeof mi};
    if (!GetMonitorInfoW(mon, &mi))
        return TRUE;
    ShelfEdge *e = &g_shelf.edges[g_shelf.edge_count++];
    memset(e, 0, sizeof *e);
    e->mon = mon;
    e->mon_rc = mi.rcMonitor;
    e->work_rc = mi.rcWork;
    return TRUE;
}

void shelf_destroy_edges(void)
{
    g_shelf.edge_count = 0;
    g_shelf.edge_hover_idx = -1;
}

void shelf_rebuild_edges(void)
{
    shelf_destroy_edges();
    EnumDisplayMonitors(NULL, NULL, enum_edge_cb, 0);
    for (int i = 0; i < g_shelf.edge_count; i++) {
        ShelfEdge *e = &g_shelf.edges[i];
        if (mon_has_top_neighbor(e->mon, &e->mon_rc, g_shelf.edges, g_shelf.edge_count))
            continue;
        int w = e->work_rc.right - e->work_rc.left;
        float sc = dpi_scale_of(e->mon);
        if (sc < 1.f)
            sc = 1.f;
        int zone_w = (int)lroundf(260.f * sc);
        int max_w = w * 25 / 100;
        if (zone_w > max_w)
            zone_w = max_w;
        if (zone_w < 80)
            zone_w = MINI(w, 80);
        int cx = e->work_rc.left + w / 2;
        SetRect(&e->edge_rc, cx - zone_w / 2, e->work_rc.top,
                cx + zone_w / 2, e->work_rc.top + 2);
    }
    shelf_check_fullscreen();
    shelf_sync_watch_timer();
}

void shelf_watch_closed(void)
{
    if (g_shelf.count <= 0 || g_shelf.drop_cue || (g_shelf.hwnd && IsWindowVisible(g_shelf.hwnd))) {
        g_shelf.edge_hover_idx = -1;
        shelf_sync_watch_timer();
        return;
    }

    POINT pt;
    GetCursorPos(&pt);

    int hit = -1;
    for (int i = 0; i < g_shelf.edge_count; i++) {
        const ShelfEdge *e = &g_shelf.edges[i];
        if (!e->fs_hidden && !rect_empty(&e->edge_rc) && PtInRect(&e->edge_rc, pt)) {
            hit = i;
            break;
        }
    }

    if (g_shelf.edge_rearm) {
        bool still_near = false;
        for (int i = 0; i < g_shelf.edge_count; i++) {
            const ShelfEdge *e = &g_shelf.edges[i];
            if (e->fs_hidden || rect_empty(&e->edge_rc))
                continue;
            if (pt.x >= e->edge_rc.left - 16 && pt.x < e->edge_rc.right + 16 &&
                pt.y >= e->edge_rc.top && pt.y < e->edge_rc.bottom + 12) {
                still_near = true;
                break;
            }
        }
        if (still_near)
            return;
        g_shelf.edge_rearm = false;
    }

    if (shelf_any_btn_down()) {
        if (hit >= 0 || g_shelf.edge_hover_idx >= 0) {
            g_shelf.edge_hover_idx = -1;
            g_shelf.edge_rearm = true;
            shelf_sync_watch_timer();
        }
        return;
    }

    if (hit < 0) {
        if (g_shelf.edge_hover_idx >= 0) {
            g_shelf.edge_hover_idx = -1;
            shelf_sync_watch_timer();
        }
        return;
    }

    DWORD now = GetTickCount();
    if (g_shelf.edge_hover_idx != hit) {
        g_shelf.edge_hover_idx = hit;
        g_shelf.edge_hover_pt = pt;
        g_shelf.edge_hover_tick = now;
        shelf_sync_watch_timer();
        return;
    }

    int dx = pt.x - g_shelf.edge_hover_pt.x;
    if (dx < 0)
        dx = -dx;
    float sc = dpi_scale_of(g_shelf.edges[hit].mon);
    if (sc < 1.f)
        sc = 1.f;
    if (dx > (int)lroundf(18.f * sc)) {
        g_shelf.edge_hover_pt = pt;
        g_shelf.edge_hover_tick = now;
        return;
    }

    if ((DWORD)(now - g_shelf.edge_hover_tick) >= 420u) {
        shelf_check_fullscreen();
        if (hit < g_shelf.edge_count && !g_shelf.edges[hit].fs_hidden &&
            g_shelf.count > 0 && !g_shelf.drop_cue) {
            g_shelf.edge_hover_idx = -1;
            shelf_open_on(g_shelf.edges[hit].mon, false, false);
        } else {
            g_shelf.edge_hover_idx = -1;
            shelf_sync_watch_timer();
        }
    }
}
