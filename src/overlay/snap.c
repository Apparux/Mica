/* The elements under the mouse while an area is chosen, when the setting is
 * DETECT_ELEMENTS: the window and its child windows at once, what UI Automation knows
 * inside them once it was asked (snap_tree.c), and the panels painted in the frozen
 * pixels, which fill gaps in that hierarchy for custom-drawn programs (snap_panels.c).
 *
 * A session lasts as long as the choosing. The neighbours of what is under the mouse are
 * remembered too, so an element is usually known by the time the mouse gets to it. */
#include "overlay/snap.h"
#include "overlay/snap_internal.h"
#include "overlay/ov_internal.h"

#define SNAP_INPUTS 48 /* elements and child windows considered: the ones under the mouse */
#define SNAP_COVERS 32

#define STATE(type, offset) (*(type *)(O + (offset)))

typedef struct {
    HWND h;
    RECT rc;
} Win; /* an entry of O.win */
_Static_assert(sizeof(Win) == WIN_BYTES && sizeof(RECT) == OV_CHAIN_BYTES, "the capture's layout");

typedef struct {
    SnapTree *tree;
    SnapPanels *panels;
    const PanelList *seen;
    RECT leaf, selected;
    bool manual, have_leaf;
    int ncached;
    SnapBox cached[SNAP_CACHE];
} Session;

Session *snap_session; /* while an area is chosen with elements; ov_show.S asks whether there is one */

static uint64_t area(const RECT *r)
{
    return (uint64_t)((int64_t)r->right - r->left) * (uint64_t)((int64_t)r->bottom - r->top);
}

static RECT moved(RECT r, int dx, int dy)
{
    return (RECT){r.left + dx, r.top + dy, r.right + dx, r.bottom + dy};
}

/* r, cut to clip, joins the candidates when it is under the point and not among them.
 * When they are full the largest gives way: a window with many elements under one
 * point keeps the finest. */
static void add_rect(RECT *rects, int *n, const RECT *r, const RECT *clip, POINT point)
{
    if (!rect_has(r, point.x, point.y))
        return;
    RECT cut = rect_isect(*r, *clip);
    if (!rect_has(&cut, point.x, point.y))
        return;
    for (int i = 0; i < *n; i++)
        if (rect_eq(&rects[i], &cut))
            return;
    if (*n < SNAP_INPUTS) {
        rects[(*n)++] = cut;
        return;
    }
    int largest = 0;
    for (int i = 1; i < *n; i++)
        if (area(&rects[i]) > area(&rects[largest]))
            largest = i;
    if (area(&cut) < area(&rects[largest]))
        rects[largest] = cut;
}

/* The chain from the candidates: smallest first, each inside the next. The window's
 * client area, the window and the monitor keep their places at the end however many
 * there are. The monitor comes last even when it does not hold the window: a window
 * can lie across two. */
static int merge_rects(RECT *out, RECT *rects, int n, RECT client, RECT window, RECT monitor, POINT point)
{
    for (int i = 1; i < n; i++) {
        RECT r = rects[i];
        int j = i;
        for (; j && area(&rects[j - 1]) > area(&r); j--)
            rects[j] = rects[j - 1];
        rects[j] = r;
    }
    int used = 0;
    for (int i = 0; i < n && used < MAX_CHAIN - 3; i++)
        if (!rect_eq(&rects[i], &client) && !rect_eq(&rects[i], &window) &&
            (!used || rect_holds(&rects[i], &out[used - 1])))
            out[used++] = rects[i];
    const RECT coarse[3] = {client, window, monitor};
    for (int i = 0; i < 3; i++) {
        const RECT *r = &coarse[i];
        /* between two displays the monitor is the nearest one: the point is not in it */
        if (rect_empty(r) || (i < 2 && !rect_has(r, point.x, point.y)))
            continue;
        bool repeat = false;
        for (int j = 0; j < used; j++)
            repeat |= rect_eq(&out[j], r);
        if (!repeat && (i == 2 || !used || rect_holds(r, &out[used - 1])))
            out[used++] = *r;
    }
    return used;
}

/* Insert visual levels only where they fit the existing chain. Never cut an
 * edge from another window to fit, evict a native level or replace an almost
 * identical control with its painted border. */
static int merge_panels(RECT *chain, int count, const PanelList *list, RECT window, POINT point)
{
    bool grouped = false;
    for (int i = 0; i < list->count && count < MAX_CHAIN; i++) {
        /* A group and its labelled row are alternatives at the same level.
         * From the group, the next wheel step should reach the whole card. */
        if (grouped && i >= list->row_start)
            break;
        const RECT *r = &list->boxes[i];
        if (!rect_has(r, point.x, point.y) || !rect_holds(&window, r))
            continue;
        int at = 0;
        while (at < count && rect_holds(r, &chain[at]))
            at++;
        if (at == count || !rect_holds(&chain[at], r))
            continue;
        RECT margin = rect_inflate(*r, 4);
        if (rect_holds(&margin, &chain[at]))
            continue;
        if (at) {
            margin = rect_inflate(chain[at - 1], 4);
            if (rect_holds(&margin, r))
                continue;
        }
        memmove(&chain[at + 1], &chain[at], (size_t)(count - at) * sizeof(RECT));
        chain[at] = *r;
        count++;
        if (i >= list->group_start && i < list->row_start)
            grouped = true;
    }
    return count;
}

/* The window of the capture's list at the point, the topmost one; NULL: none. */
static HWND window_at(POINT point, RECT *bounds)
{
    const Win *w = STATE(const Win *, OV_WIN);
    for (int i = 0; i < STATE(int, OV_NWIN); i++)
        if (rect_has(&w[i].rc, point.x, point.y)) {
            *bounds = w[i].rc;
            return w[i].h;
        }
    return NULL;
}

void snap_end(void)
{
    Session *s = snap_session;
    snap_session = NULL;
    if (s->panels)
        snap_panels_stop(s->panels);
    snap_tree_stop(s->tree);
    mem_free(s);
}

/* Called once when mapped pixels and an active session are both available.
 * GDI already has pixels at snap_begin. DXGI may finish mapping afterwards. */
void snap_pixels_ready(void)
{
    Session *s = snap_session;
    if (s && !s->panels && !STATE(bool, OV_RECORD))
        s->panels = snap_panels_start((const Shot *)(O + OV_SHOT), STATE(POINT, OV_CUR),
                                       STATE(HWND, OV_HWND));
}

void snap_begin(void)
{
    const Shot *shot = (const Shot *)(O + OV_SHOT);
    const POINT cur = STATE(POINT, OV_CUR), point = {cur.x + shot->vx, cur.y + shot->vy};
    RECT bounds = {0};
    HWND target = window_at(point, &bounds);
    Session *s = snap_session;
    if (s) {
        s->manual = s->have_leaf = false;
        if (snap_tree_ask(s->tree, target, &bounds, point))
            s->ncached = 0;
        return;
    }
    s = mem_alloc(sizeof *s);
    if (!s)
        return;
    s->tree = snap_tree_start(STATE(HWND, OV_HWND));
    if (!s->tree) { /* snap_update does without */
        mem_free(s);
        return;
    }
    snap_tree_ask(s->tree, target, &bounds, point); /* searched at once, not only after a move */
    s->leaf = moved(STATE(RECT, OV_CHAIN), shot->vx, shot->vy); /* update_chain's innermost: the wheel's choice holds on it */
    s->have_leaf = true;
    snap_session = s;
    if (STATE(bool, OV_PIXELS))
        snap_pixels_ready();
}

void snap_remember(void)
{
    Session *s = snap_session;
    const Shot *shot = (const Shot *)(O + OV_SHOT);
    if (!s)
        return;
    s->selected = moved(STATE(RECT, OV_HL), shot->vx, shot->vy);
    s->manual = true;
}

/* The session follows the mouse to this window and point: its cache is of one window,
 * what the wheel chose holds while the mouse is on the same innermost rectangle.
 * Returns how many elements are known if that is news, or -1. */
static int session_follow(Session *s, HWND target, const RECT *bounds, POINT point)
{
    bool new_target = snap_tree_ask(s->tree, target, bounds, point);
    if (new_target)
        s->ncached = 0;
    if (new_target || (s->have_leaf && !rect_has(&s->leaf, point.x, point.y)))
        s->manual = s->have_leaf = false;
    int received = snap_tree_take(s->tree, s->cached);
    if (received >= 0)
        s->ncached = received;
    return received;
}

/* A page's layout has containers no one sees, like a third of an empty row that begins in
 * the middle of a button. One whose border runs through something painted is not offered.
 * The pixels are looked at once for each container the mouse comes to. */
static bool box_fits(SnapBox *box, HWND target, POINT point)
{
    if (!box->container || box->cut != CUT_UNKNOWN || !STATE(bool, OV_PIXELS))
        return box->cut != CUT_CONTENT;
    const Shot *shot = (const Shot *)(O + OV_SHOT);
    const Tile *tile = &shot->tile[shot_tile_at(shot, point.x - shot->vx, point.y - shot->vy)];
    const int dx = -shot->vx - tile->rc.left, dy = -shot->vy - tile->rc.top;
    const PanelPixels px = {tile->bits, tile->pitch, tile->rc.right - tile->rc.left, tile->rc.bottom - tile->rc.top};
    const Win *w = STATE(const Win *, OV_WIN);
    RECT covers[SNAP_COVERS]; /* the windows above say nothing about this one */
    int n = 0;
    for (int i = 0; i < STATE(int, OV_NWIN) && w[i].h != target && n < SNAP_COVERS; i++) {
        RECT cover = rect_isect(rect_inflate(w[i].rc, 1), rect_inflate(box->rc, 1));
        if (!rect_empty(&cover))
            covers[n++] = moved(cover, dx, dy);
    }
    box->cut = px.bits && panel_cuts(&px, moved(box->rc, dx, dy), covers, n) ? CUT_CONTENT : CUT_NOTHING;
    return box->cut == CUT_NOTHING;
}

/* The session's elements under the point join the candidates. */
static void add_elements(Session *s, HWND target, RECT *rects, int *n, const RECT *clip, POINT point)
{
    for (int i = 0; i < s->ncached; i++)
        if (rect_has(&s->cached[i].rc, point.x, point.y) && box_fits(&s->cached[i], target, point))
            add_rect(rects, n, &s->cached[i].rc, clip, point);
}

/* The level shown: the innermost, or the one the wheel chose. A choice outlives the
 * arrival of finer rectangles (received >= 0), not another change of the innermost. */
static int session_level(Session *s, const RECT *chain, int count, int received)
{
    int level = 0;
    if (received < 0 && !(s->have_leaf && rect_eq(&chain[0], &s->leaf)))
        s->manual = false;
    if (s->manual)
        for (int i = 0; i < count; i++)
            if (rect_eq(&chain[i], &s->selected)) {
                level = i;
                break;
            }
    s->leaf = chain[0];
    s->have_leaf = true;
    return level;
}

/* O.chain, O.nchain, O.level and O.hl for where the mouse is, as update_chain (ov_base.S)
 * leaves them. Without a session: from the window and its child windows alone. */
void snap_update(void)
{
    if (STATE(int, OV_PHASE) != PH_SELECT || STATE(bool, OV_LDOWN))
        return;
    Session *s = snap_session;
    const Shot *shot = (const Shot *)(O + OV_SHOT);
    const POINT cur = STATE(POINT, OV_CUR), point = {cur.x + shot->vx, cur.y + shot->vy};
    RECT desktop = {shot->vx, shot->vy, shot->vx + shot->vw, shot->vy + shot->vh};
    int tile = shot_tile_at(shot, cur.x, cur.y);
    RECT monitor = moved(shot->tile[tile].rc, shot->vx, shot->vy);
    RECT bounds = {0}, client = {0}, r;
    HWND target = window_at(point, &bounds);
    RECT window = rect_isect(bounds, desktop), clip = target ? window : desktop;

    RECT rects[SNAP_INPUTS]; /* what is under the mouse: of the session's elements, then the child windows */
    int n = 0, received = -1;
    if (s) {
        received = session_follow(s, target, &bounds, point);
        add_elements(s, target, rects, &n, &clip, point);
    }
    HWND child = target;
    for (int depth = 0; child && depth < 12; depth++) { /* as update_chain walks them */
        POINT local = point;
        if (!ScreenToClient(child, &local))
            break;
        HWND next = ChildWindowFromPointEx(child, local, CWP_SKIPINVISIBLE | CWP_SKIPTRANSPARENT);
        if (!next || next == child || !GetWindowRect(next, &r))
            break;
        add_rect(rects, &n, &r, &clip, point);
        child = next;
    }
    if (target && GetClientRect(target, &client))
        MapWindowPoints(target, NULL, (POINT *)&client, 2); /* right for a mirrored window too */

    RECT *chain = (RECT *)(O + OV_CHAIN);
    int count = merge_rects(chain, rects, n, rect_isect(client, clip), window, monitor, point);
    if (s && s->panels && target) {
        const PanelList *list = snap_panels_get(s->panels, tile);
        if (list && list->count) {
            count = merge_panels(chain, count, list, window, point);
            if (s->seen != list)
                received = 0; /* arriving pixels preserve an explicit wheel choice too */
            s->seen = list;
        }
    }
    int level = s ? session_level(s, chain, count, received) : CLAMPI(STATE(int, OV_LEVEL), 0, count - 1);
    for (int i = 0; i < count; i++)
        chain[i] = moved(chain[i], -shot->vx, -shot->vy);
    STATE(int, OV_NCHAIN) = count;
    STATE(int, OV_LEVEL) = level;
    STATE(RECT, OV_HL) = chain[level];
}

void snap_edit_follow(POINT cur)
{
    Session *s = snap_session;
    if (!s || STATE(int, OV_PHASE) != PH_EDIT || STATE(uint8_t, OV_DETECT) != DETECT_ELEMENTS)
        return;
    const Shot *shot = (const Shot *)(O + OV_SHOT);
    const POINT point = {cur.x + shot->vx, cur.y + shot->vy};
    RECT bounds = {0};
    HWND target = window_at(point, &bounds);
    session_follow(s, target, &bounds, point);
}

bool snap_query_rect(POINT cur, RECT clip, RECT *out)
{
    if (!out || rect_empty(&clip))
        return false;
    const Shot *shot = (const Shot *)(O + OV_SHOT);
    const POINT point = {cur.x + shot->vx, cur.y + shot->vy};
    RECT desktop = {shot->vx, shot->vy, shot->vx + shot->vw, shot->vy + shot->vh};
    RECT clip_scr = moved(clip, shot->vx, shot->vy);
    if (!rect_has(&clip_scr, point.x, point.y))
        return false;

    RECT bounds = {0}, client = {0}, r;
    HWND target = window_at(point, &bounds);
    RECT window = rect_empty(&desktop) ? bounds : rect_isect(bounds, desktop);
    RECT win_clip = !rect_empty(&window) ? window : clip_scr;

    RECT rects[SNAP_INPUTS];
    int n = 0;
    int detect = STATE(uint8_t, OV_DETECT);
    Session *s = snap_session;
    if (detect == DETECT_ELEMENTS && s) {
        session_follow(s, target, &bounds, point);
        add_elements(s, target, rects, &n, &win_clip, point);
    }
    if (detect != DETECT_WINDOWS && target) {
        HWND child = target;
        for (int depth = 0; child && depth < 12; depth++) {
            POINT local = point;
            if (!ScreenToClient(child, &local))
                break;
            HWND next = ChildWindowFromPointEx(child, local, CWP_SKIPINVISIBLE | CWP_SKIPTRANSPARENT);
            if (!next || next == child || !GetWindowRect(next, &r))
                break;
            add_rect(rects, &n, &r, &win_clip, point);
            child = next;
        }
    }
    if (target && GetClientRect(target, &client)) {
        MapWindowPoints(target, NULL, (POINT *)&client, 2);
        add_rect(rects, &n, &client, &win_clip, point);
    }
    if (!rect_empty(&window))
        add_rect(rects, &n, &window, &win_clip, point);

    bool found = false;
    RECT best = {0};
    uint64_t best_area = 0;
    for (int i = 0; i < n; i++) {
        RECT c = rect_isect(rects[i], clip_scr);
        if (!rect_has(&c, point.x, point.y))
            continue;
        if (c.right - c.left < 2 || c.bottom - c.top < 2)
            continue;
        uint64_t a = area(&c);
        if (!found || a < best_area) {
            best = c;
            best_area = a;
            found = true;
        }
    }
    if (!found)
        return false;
    *out = moved(best, -shot->vx, -shot->vy);
    return true;
}
