/* Panel candidates for custom-drawn UIs. Sample along edges, never across them:
 * even a one-pixel divider survives. All coordinates in the scanner are relative
 * to the tile and refer to the gap between pixels (half-open rectangles). */
#include "panels.h"

#define STEP 4
#define MIN_RUN 48
#define MIN_SIDE 80
#define CONTROL_MIN_HEIGHT 20
#define CONTROL_MAX_HEIGHT 128
#define MAX_LINES 1024
#define BORDER 8 /* merge the two edges of a scaled outline */

typedef struct {
    int at, from, to;
} Line;

typedef struct {
    Line horizontal[MAX_LINES], vertical[MAX_LINES];
    int nh, nv;
    int column[]; /* starting row of each open vertical run */
} Scan;

static inline int distance(int a, int b)
{
    return a > b ? a - b : b - a;
}

/* The two sides of a dark panel may differ by just three levels. Ignore
 * capture alpha. Text is rejected by length and geometry, not brightness. */
static inline bool edge(uint32_t a, uint32_t b)
{
    if (!((a ^ b) & 0xffffff))
        return false;
    return distance(a & 255, b & 255) >= 3 || distance((a >> 8) & 255, (b >> 8) & 255) >= 3 ||
           distance((a >> 16) & 255, (b >> 16) & 255) >= 3;
}

static inline const uint32_t *row(const PanelTile *tile, int y)
{
    return (const uint32_t *)(tile->bits + (size_t)y * tile->pitch);
}

/* The pixels are borrowed for one small stripe or one border check at a time. No
 * allocations or searches for matching lines meanwhile. */
static bool borrow_pixels(const PanelTile *tile)
{
    return !tile->borrow || tile->borrow(tile->arg);
}

static void return_pixels(const PanelTile *tile)
{
    if (tile->give_back)
        tile->give_back(tile->arg);
}

static void save_line(Line *lines, int *count, int at, int from, int to)
{
    if (to - from >= MIN_RUN && *count < MAX_LINES)
        lines[(*count)++] = (Line){at, from, to};
}

static void scan_row(Scan *s, const PanelTile *tile, int y)
{
    const uint32_t *cur = row(tile, y), *prev = row(tile, y - 1);
    int from = 0;
    /* Split a run when both sides change. Otherwise a photo next to a
     * window can exhaust the line budget before we even reach the window. */
    for (int x = STEP / 2; x < tile->width; x += STEP) {
        bool hit = edge(cur[x], prev[x]);
        if (from && (!hit || (edge(cur[x], cur[x - STEP]) && edge(prev[x], prev[x - STEP])))) {
            save_line(s->horizontal, &s->nh, y, from, x);
            from = 0;
        }
        if (hit && !from)
            from = x;
    }
    if (from)
        save_line(s->horizontal, &s->nh, y, from, tile->width);
    if (y % STEP != STEP / 2)
        return;
    const uint32_t *above = y >= STEP ? row(tile, y - STEP) : cur;
    for (int x = 1; x < tile->width; x++) {
        bool hit = edge(cur[x], cur[x - 1]);
        if (s->column[x] && (!hit || (edge(cur[x], above[x]) && edge(cur[x - 1], above[x - 1])))) {
            save_line(s->vertical, &s->nv, x, s->column[x], y);
            s->column[x] = 0;
        }
        if (hit && !s->column[x])
            s->column[x] = y;
    }
}

static bool extract(Scan *s, const PanelTile *tile)
{
    for (int y = 1; y < tile->height;) {
        if (!borrow_pixels(tile))
            return false;
        int end = MINI(y + 16, tile->height);
        for (; y < end; y++)
            scan_row(s, tile, y);
        return_pixels(tile);
        if (s->nh == MAX_LINES || s->nv == MAX_LINES)
            return false; /* too much texture to trust a partial line list */
    }
    for (int x = 1; x < tile->width; x++)
        if (s->column[x])
            save_line(s->vertical, &s->nv, x, s->column[x], tile->height);
    return s->nv < MAX_LINES;
}

static bool vertical_edge(const PanelTile *tile, int x, int y)
{
    const uint32_t *p = row(tile, y);
    return edge(p[x - 1], p[x]);
}

/* A narrow outline may have a broken outer edge and a continuous inner one. */
static int outer_edge(const PanelTile *tile, int x, int top, int bottom, int sign)
{
    for (int step = 3; step > 0; step--) {
        int test = x + sign * step, hits = 0;
        if (test <= 0 || test >= tile->width)
            continue;
        for (int i = 1; i <= 32; i++)
            hits += vertical_edge(tile, test, top + (bottom - top) * i / 33);
        if (hits >= 26)
            return test;
    }
    return x;
}

/* A divider crossing two continuing sides usually separates rows of a form. */
static bool continues(const PanelTile *tile, int x, int y, int sign)
{
    int hits = 0;
    for (int step = 8; step <= 28; step += STEP) {
        int test = y + sign * step;
        if (test < 0 || test >= tile->height)
            break;
        hits += vertical_edge(tile, x, test);
    }
    return hits >= 4;
}

/* Vertical editor guides can touch the same full-width horizontal rules.
 * Verify that the rules actually end at the proposed corners. */
static bool crosses_both(const PanelTile *tile, RECT r, int y)
{
    const uint32_t *a = row(tile, y), *b = row(tile, y - 1);
    if (r.left < BORDER || r.right + BORDER > tile->width)
        return false;
    for (int i = 0; i < BORDER; i++) {
        int l = r.left - 1 - i, h = r.right + i;
        if (!edge(a[l], b[l]) || !edge(a[h], b[h]))
            return false;
    }
    return true;
}

static void keep_panel(PanelTile *tile, RECT r)
{
    PanelList *list = &tile->list;
    for (int i = 0; i < list->count; i++) {
        RECT *a = &list->boxes[i];
        if (distance(a->left, r.left) <= BORDER && distance(a->right, r.right) <= BORDER &&
            distance(a->top, r.top) <= BORDER && distance(a->bottom, r.bottom) <= BORDER) {
            *a = rect_union(*a, r);
            return;
        }
    }
    if (list->count < COUNTOF(list->boxes))
        list->boxes[list->count++] = r;
}

/* Vertical runs are emitted in order of their last row. Look only at the
 * narrow band of endpoints near the lower corners, including rounded ones. */
static int first_ending(const Scan *s, int y)
{
    int lo = 0, hi = s->nv;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (s->vertical[mid].to < y)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

static bool match_sides(const Scan *s, Line top, Line bottom, RECT *r, int *budget)
{
    int start = MAXI(top.from, bottom.from), end = MINI(top.to, bottom.to);
    int gap = MINI(36, MINI(end - start, bottom.at - top.at) / 4 + STEP);
    int left = 0, right = INT32_MAX;
    for (int k = first_ending(s, bottom.at - gap); k < s->nv; k++) {
        Line side = s->vertical[k];
        if (side.to > bottom.at + 6)
            break;
        if (--*budget <= 0)
            return false;
        int x = side.at, dt = side.from - top.at, db = bottom.at - side.to;
        if (dt < -5 || dt > gap)
            continue;
        /* Choose the nearest side, so adjacent panes never share the gutter. */
        if (x >= start - gap && x <= start + 5 && x > left &&
            (top.from < x || distance(top.from - x, dt) <= 14) &&
            (bottom.from < x || distance(bottom.from - x, db) <= 14))
            left = x;
        if (x <= end + gap && x >= end - 6 && x < right &&
            (top.to > x || distance(x - top.to, dt) <= 14) &&
            (bottom.to > x || distance(x - bottom.to, db) <= 14))
            right = x;
    }
    if (!left || right == INT32_MAX || left >= right)
        return false;
    *r = (RECT){left, top.at, right, bottom.at};
    return true;
}

/* A 32-pixel input has less than 24 pixels of straight vertical edge after
 * rounding. Only probe for these short sides at the ends of two matching
 * horizontal runs. Keeping all short vertical runs would include every glyph. */
static int control_side(const PanelTile *tile, int x, int top, int height, int sign)
{
    int limit = MINI(36, height / 2 + STEP), side = 0;
    for (int i = -STEP; i <= limit; i++) {
        int test = x + sign * i;
        if (test <= 0 || test >= tile->width || !vertical_edge(tile, test, top + height / 2))
            continue;
        /* A button inside a footer must not double as the footer's side. */
        int k = 2;
        while (k <= 8 && vertical_edge(tile, test, top + height * k / 10))
            k++;
        if (k <= 8)
            continue;
        if (!side)
            limit = MINI(limit, i + 3); /* keep the outside of a thin stroke */
        side = test;
    }
    return side;
}

static bool control_rect(const PanelTile *tile, Line top, Line bottom, RECT *r)
{
    int h = bottom.at - top.at;
    int left = control_side(tile, MAXI(top.from, bottom.from), top.at, h, -1);
    if (!left)
        return false;
    int right = control_side(tile, MINI(top.to, bottom.to), top.at, h, 1);
    if (right - left < MAXI(MIN_RUN, h))
        return false;
    *r = (RECT){left, top.at, right, bottom.at};
    if (crosses_both(tile, *r, top.at) || crosses_both(tile, *r, bottom.at))
        return false;
    /* Reject a slice between rules on two uninterrupted panel sides. */
    int above = top.at - 2, below = bottom.at + 1;
    return !(above >= 0 && vertical_edge(tile, left, above) && vertical_edge(tile, right, above)) &&
           !(below < tile->height && vertical_edge(tile, left, below) && vertical_edge(tile, right, below));
}

static void detect_controls(const Scan *s, PanelTile *tile)
{
    int budget = 4096; /* bound pixel probes on dense tables */
    for (int i = 0; i < s->nh; i++) {
        Line top = s->horizontal[i];
        for (int j = i + 1; j < s->nh; j++) {
            Line bottom = s->horizontal[j];
            int h = bottom.at - top.at;
            if (h > CONTROL_MAX_HEIGHT)
                break;
            if (h < CONTROL_MIN_HEIGHT || distance(top.from, bottom.from) > 2 * STEP ||
                distance(top.to, bottom.to) > 2 * STEP)
                continue;
            if (--budget < 0 || !borrow_pixels(tile))
                return;
            RECT r;
            bool found = control_rect(tile, top, bottom, &r);
            return_pixels(tile);
            if (found)
                keep_panel(tile, r);
            if (tile->list.count == COUNTOF(tile->list.boxes))
                return;
        }
    }
}

static void detect_panels(const Scan *s, PanelTile *tile)
{
    if (s->nv < 2)
        return;
    int budget = 512 * 1024; /* bound work on dense grids with many equal endpoints */
    for (int i = 0; i < s->nh; i++) {
        Line top = s->horizontal[i];
        for (int j = i + 1; j < s->nh && budget > 0; j++) {
            Line bottom = s->horizontal[j];
            if (bottom.at - top.at < MIN_SIDE || distance(top.from, bottom.from) > 32 ||
                distance(top.to, bottom.to) > 32)
                continue;
            RECT r;
            if (!match_sides(s, top, bottom, &r, &budget))
                continue;
            if (!borrow_pixels(tile))
                return;
            r.left = outer_edge(tile, r.left, r.top, r.bottom, -1);
            r.right = outer_edge(tile, r.right, r.top, r.bottom, 1);
            bool divider = crosses_both(tile, r, r.top) || crosses_both(tile, r, r.bottom) ||
                           (continues(tile, r.left, r.top, -1) && continues(tile, r.right, r.top, -1)) ||
                           (continues(tile, r.left, r.bottom, 1) && continues(tile, r.right, r.bottom, 1));
            return_pixels(tile);
            if (!divider && r.right - r.left >= MIN_SIDE) {
                keep_panel(tile, r);
                if (tile->list.count == COUNTOF(tile->list.boxes))
                    return;
            }
        }
    }
}

typedef struct {
    int parent, next;
    bool control, has_previous;
} Field;

/* Only adjacent siblings can form a group. A row of buttons can have
 * different widths. Stacked fields must line up on both sides. */
static int neighbour_gap(RECT a, RECT b, bool column)
{
    int h = a.bottom - a.top;
    if (distance(h, b.bottom - b.top) > STEP)
        return 0;
    if (column) {
        int gap = b.top - a.bottom;
        if (gap > 0 && gap <= h + h / 4 && distance(a.left, b.left) <= STEP &&
            distance(a.right, b.right) <= STEP)
            return gap;
    } else {
        int gap = b.left - a.right;
        if (gap > 0 && gap <= h && distance(a.top, b.top) <= STEP && distance(a.bottom, b.bottom) <= STEP)
            return gap;
    }
    return 0;
}

static void group_siblings(PanelTile *tile, Field *fields, int n, bool column)
{
    const RECT *boxes = tile->list.boxes;
    for (int i = 0; i < n; i++) {
        fields[i].next = -1;
        fields[i].has_previous = false;
    }
    for (int i = 0; i < n; i++) {
        if (!fields[i].control)
            continue;
        int best = INT32_MAX;
        for (int j = 0; j < n; j++) {
            if (!fields[j].control || fields[j].parent != fields[i].parent)
                continue;
            int gap = neighbour_gap(boxes[i], boxes[j], column);
            if (gap && gap < best) {
                best = gap;
                fields[i].next = j;
            }
        }
        if (fields[i].next >= 0)
            fields[fields[i].next].has_previous = true;
    }
    for (int i = 0; i < n; i++) {
        if (fields[i].has_previous || fields[i].next < 0)
            continue;
        RECT group = boxes[i];
        /* Each step moves strictly right or down. Emit only the full run. */
        for (int j = fields[i].next; j >= 0; j = fields[j].next)
            group = rect_union(group, boxes[j]);
        keep_panel(tile, group);
    }
}

/* A horizontal rule is evidence for a row only inside a confirmed panel,
 * when it spans the panel and the row actually contains a field. */
static void form_row(const Scan *s, PanelTile *tile, RECT panel, RECT field)
{
    RECT r = panel;
    int upper = panel.top, lower = panel.bottom;
    for (int i = 0; i < s->nh; i++) {
        Line line = s->horizontal[i];
        if (line.at <= panel.top + BORDER || line.at >= panel.bottom - BORDER ||
            distance(line.from, panel.left) > BORDER + STEP || distance(line.to, panel.right) > BORDER + STEP)
            continue;
        if (line.at <= field.top) {
            if (line.at - upper > BORDER)
                upper = line.at;
            r.top = line.at;
        } else if (line.at >= field.bottom) {
            if (r.bottom == panel.bottom)
                r.bottom = line.at;
            if (line.at - r.bottom > BORDER)
                break;
            lower = line.at;
        }
    }
    /* Split multi-pixel separators down the middle, with no unselectable gap. */
    r.top = (r.top + upper) / 2;
    r.bottom = (r.bottom + lower) / 2;
    int h = field.bottom - field.top;
    if (!rect_eq(&r, &panel) && r.bottom - r.top <= 3 * h &&
        distance(field.top - r.top, r.bottom - field.bottom) <= h / 2)
        keep_panel(tile, r);
}

static void detect_groups(const Scan *s, PanelTile *tile)
{
    const RECT *boxes = tile->list.boxes;
    int n = tile->list.count;
    tile->list.group_start = tile->list.row_start = n;
    if (n < 2 || n == PANEL_MAX)
        return;
    Field fields[PANEL_MAX];
    for (int i = 0; i < n; i++) {
        int h = boxes[i].bottom - boxes[i].top;
        fields[i].control = h <= CONTROL_MAX_HEIGHT && boxes[i].right - boxes[i].left >= h;
        fields[i].parent = -1;
    }
    for (int i = 0; i < n; i++) {
        RECT r = boxes[i];
        int parent = -1;
        for (int j = 0; j < n; j++) {
            if (i == j || !rect_holds(&boxes[j], &r))
                continue;
            fields[j].control = false;
            if (parent < 0 || rect_holds(&boxes[parent], &boxes[j]))
                parent = j;
        }
        fields[i].parent = parent;
    }
    /* Infer levels only from the original boxes, never from another group. */
    group_siblings(tile, fields, n, false);
    group_siblings(tile, fields, n, true);
    tile->list.row_start = tile->list.count;
    for (int i = 0; i < n; i++)
        if (fields[i].control && fields[i].parent >= 0)
            form_row(s, tile, boxes[fields[i].parent], boxes[i]);
}

void panel_detect(PanelTile *tile)
{
    if (!tile->bits || tile->width < MIN_RUN || tile->height < CONTROL_MIN_HEIGHT)
        return;
    Scan *s = mem_alloc(sizeof *s + (size_t)tile->width * sizeof(int));
    if (!s)
        return;
    if (extract(s, tile)) {
        detect_panels(s, tile);
        detect_controls(s, tile);
        detect_groups(s, tile);
    }
    mem_free(s);
}

static bool differs(uint32_t a, uint32_t b, int by)
{
    return distance(a & 255, b & 255) > by || distance((a >> 8) & 255, (b >> 8) & 255) > by ||
           distance((a >> 16) & 255, (b >> 16) & 255) > by;
}

/* Around a border, one pixel inside it and one outside at a time. Where both are the same the
 * border runs through something. Two such stretches next to each other in clearly different colors:
 * it runs through the end of one thing on another. A thin line, text or a slow gradient makes no
 * stretch of its own. */
typedef struct {
    uint32_t color, before; /* of the last stretch; the pixel before */
    int run, gap;           /* steps through; steps since the last stretch, or more than any gap */
} Walk;

enum { WALK_STRETCH = 4, WALK_SAME = 12, WALK_CLEAR = 48, WALK_GAP = 8, WALK_CORNER = 32, WALK_FAR = 1 << 20 };

static bool walk_step(Walk *w, uint32_t in, uint32_t out, int gap)
{
    if (differs(in, out, WALK_SAME))
        w->run = 0;
    else
        w->run = w->run && !differs(in, w->before, WALK_SAME) ? w->run + 1 : 1;
    w->before = in;
    w->gap = MINI(w->gap + 1, WALK_FAR);
    if (w->run < WALK_STRETCH)
        return false;
    bool cut = w->run == WALK_STRETCH && w->gap - WALK_STRETCH <= gap && differs(in, w->color, WALK_CLEAR);
    w->color = in;
    w->gap = 0;
    return cut;
}

bool panel_cuts(const PanelPixels *px, RECT r, const RECT *covers, int count)
{
    int width = r.right - r.left, height = r.bottom - r.top;
    const struct {
        POINT from, step, out;
        int n;
    } side[4] = {
        {{r.left, r.top}, {1, 0}, {0, -1}, width},
        {{r.right - 1, r.top}, {0, 1}, {1, 0}, height},
        {{r.right - 1, r.bottom - 1}, {-1, 0}, {0, 1}, width},
        {{r.left, r.bottom - 1}, {0, -1}, {-1, 0}, height},
    };
    Walk w = {.gap = WALK_FAR};
    for (int i = 0; i < 5; i++) { /* the first side once more, for the last corner */
        POINT p = side[i % 4].from;
        const POINT step = side[i % 4].step, out = side[i % 4].out;
        w.run = 0;
        for (int k = 0; k < side[i % 4].n && (i < 4 || k < 2 * WALK_CORNER); k++, p.x += step.x, p.y += step.y) {
            const POINT q = {p.x + out.x, p.y + out.y};
            bool known = MINI(p.x, q.x) >= 0 && MINI(p.y, q.y) >= 0 && MAXI(p.x, q.x) < px->width &&
                         MAXI(p.y, q.y) < px->height;
            for (int c = 0; c < count && known; c++)
                known = !rect_has(&covers[c], p.x, p.y);
            if (!known)
                w = (Walk){.gap = WALK_FAR};
            else if (walk_step(&w, *(const uint32_t *)(px->bits + (size_t)p.y * px->pitch + (size_t)p.x * 4),
                               *(const uint32_t *)(px->bits + (size_t)q.y * px->pitch + (size_t)q.x * 4),
                               k < WALK_CORNER ? WALK_CORNER : WALK_GAP))
                return true;
        }
    }
    return false;
}
