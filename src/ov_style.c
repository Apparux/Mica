/* Fill styles and drawing colors. Capture, rendering and undo still use the
 * overlay's annotations; screen sampling reads the frozen shot, never the UI. */
#include "ov_style.h"
#include "ov_cursor.h"
#include "ov_more.h"
#include "snap.h"
#include "ui_chrome.h"
#include "privacy.h"
#include "shot.h"
#include "lang.h"
#include "font_list.h"
#include <commdlg.h>
#include <math.h>
#include <xmmintrin.h>

extern unsigned char O[OV_BYTES];
extern uint32_t kColors[9];
extern const uint32_t *ui_pal;
extern unsigned tb_enabled;
extern bool anno_copy(OvAnno *dst, const OvAnno *src);
extern bool op_push(int kind, int index, OvAnno *old);
extern void pick_clear(void);
extern int prop_tool(void);
extern int prop_color_idx(void);
extern int anno_at(POINT p);
extern int tb_hit(POINT p);
extern void pick_set(int index);
extern bool canvas_rebuild(void);
extern void pick_style(int size_idx, int color_idx);
extern void text_caret_create(void);
extern RECT text_box(const WCHAR *t, int n, POINT pos, int px_packed, POINT *caret, int *line_h);
extern HCURSOR cursor_for(POINT p);
extern void refresh(void);
extern void draw_text_in(const RECT *B, const RECT *r, const WCHAR *t, uint32_t color);

_Static_assert(sizeof(POINT) == 8, "POINT passed/returned in GP register");
_Static_assert(OV_REEDIT_ON == ANNO_REEDIT_ON && OV_REEDIT_OFF == ANNO_REEDIT_OFF &&
               OV_REEDIT_NEVER == ANNO_REEDIT_NEVER && OV_REEDIT_TEXT_ONLY == ANNO_REEDIT_TEXT_ONLY,
               "reedit enum matches ov_layout.inc");

typedef struct {
    int min, max, def, step;
} SizeSpec;

enum { SZ_STROKE, SZ_MARKER, SZ_MOSAIC, SZ_TEXT, SZ_NUMBER, SZ_LENS, SZ_COUNT };

static const SizeSpec kSizeSpec[SZ_COUNT] = {
    [SZ_STROKE] = {1, 30, 4, 1},
    [SZ_MARKER] = {4, 60, 16, 2},
    [SZ_MOSAIC] = {3, 40, 10, 1},
    [SZ_TEXT]   = {10, 72, 24, 2},
    [SZ_NUMBER] = {8, 32, 13, 1},
    [SZ_LENS]   = {2, 6, 3, 1},
};
_Static_assert((int)SZ_COUNT == (int)ANNO_SZ_COUNT, "size categories match config");
_Static_assert(S_ARROW_HEAD_7 - S_ARROW_HEAD_0 == ARROW_HEAD_COUNT - 1, "arrow head strings");
_Static_assert(S_COLOR_CYAN - S_COLOR_RED == 7, "swatch color strings match kColors");

static const int kSizePresets[SZ_COUNT][4] = {
    [SZ_STROKE] = {2, 4, 8, 16},
    [SZ_MARKER] = {8, 16, 28, 44},
    [SZ_MOSAIC] = {6, 10, 18, 30},
    [SZ_TEXT]   = {14, 20, 28, 42},
    [SZ_NUMBER] = {10, 13, 18, 24},
    [SZ_LENS]   = {2, 3, 4, 6},
};

static const uint32_t kDefaultSwatches[8] = {
    0xEF4444u, 0xF59E0Bu, 0x16A34Au, 0x2563EBu, 0x7C3AEDu, 0x0F172Au, 0xFFFFFFu, 0x06B6D4u
};

static int tool_size[SZ_COUNT] = {4, 16, 10, 24, 13, 3};
static int mosaic_style;
static int text_style;
static uint16_t text_font;
static uint32_t shared_color = 0xEF4444u;
static uint32_t tool_color[T_COUNT];
static unsigned tool_color_set;
static uint32_t marker_color = 0xFFFF00u;
static uint32_t custom_color = 0x2563EBu;
static int last_tool = T_NONE;
static int reedit_override = -1;
static AnnoStyle saved_style;
static AnnoPrefs anno_prefs;
static bool style_loaded;
static bool anno_prefs_loaded;
static unsigned color_revision;
static unsigned palette_revision;
static COLORREF custom_colors[16];
static bool preview_on;
static POINT preview_pt;
static bool qm_active;
static bool qm_valid;
static RECT qm_rc;
static WCHAR swatch_hex_tip[16];

static int get_int(int at) { int v; memcpy(&v, O + at, sizeof v); return v; }
static void put_int(int at, int v) { memcpy(O + at, &v, sizeof v); }
static uint16_t get_u16(int at) { uint16_t v; memcpy(&v, O + at, sizeof v); return v; }
static void put_u16(int at, uint16_t v) { memcpy(O + at, &v, sizeof v); }

/* Reserve everything before committing the first mask. Each mask then uses
 * the normal annotation undo, rendering and export paths. */
static bool reserve_list(int ptr, int cap, int needed, size_t stride)
{
    if (get_int(cap) >= needed) return true;
    void *items;
    memcpy(&items, O + ptr, sizeof items);
    items = mem_grow(items, (size_t)needed * stride);
    if (!items) return false;
    memcpy(O + ptr, &items, sizeof items);
    put_int(cap, needed);
    return true;
}

bool ov_privacy_add(const RECT *boxes, int count, RECT selection)
{
    extern void commit_anno(OvAnno *a, bool pick);
    extern void canvas_cover_sel(int mode);
    if (!reserve_list(OV_ANN, OV_ANN_CAP, get_int(OV_NANN) + count, AN_BYTES) ||
        !reserve_list(OV_OPS, OV_OPS_CAP, get_int(OV_NOPS) + count, OPR_BYTES)) return false;
    OvAnno *ann = mem_alloc((size_t)count * sizeof *ann);
    if (!ann) return false;
    int n = 0;
    for (; n < count; ++n) {
        RECT box = boxes[n];
        POINT *pt = mem_alloc(2 * sizeof *pt);
        if (!pt) break;
        pt[0] = (POINT){selection.left + box.left, selection.top + box.top};
        pt[1] = (POINT){selection.left + box.right - 1, selection.top + box.bottom - 1};
        ann[n] = (OvAnno){.tool = T_MOSAIC, .size = privacy_block(box), .pt = pt, .cap = 2, .npt = 2};
    }
    if (n == count) canvas_cover_sel(1);
    bool ready = n == count && O[OV_CANVAS_OK];
    if (ready) {
        for (int i = 0; i < count; ++i) commit_anno(&ann[i], false);
    } else {
        for (int i = 0; i < n; ++i) mem_free(ann[i].pt);
    }
    mem_free(ann);
    return ready;
}
static HWND owner(void) { HWND h; memcpy(&h, O + OV_HWND, sizeof h); return h; }
static int floor_int(float x) { int n = (int)x; return n - (n > x); }
static int ceil_int(float x) { int n = (int)x; return n + (n < x); }
static float fast_sqrt(float x) { return _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(x > 0.f ? x : 0.f))); }

static bool preview_tool_ok(int tool)
{
    return (tool >= T_RECT && tool <= T_NUMBER) || tool == T_MOSAIC || tool == T_PEN || tool == T_MARKER ||
           tool == T_ARROW || tool == T_LINE || tool == T_TEXT;
}

void ov_preview_hide(void)
{
    if (!preview_on) return;
    preview_on = false;
    HWND h = owner();
    if (h) KillTimer(h, TIMER_PREVIEW);
    put_int(OV_ACT_VER, get_int(OV_ACT_VER) + 1);
}

void ov_preview_track(POINT p)
{
    if (!preview_on) return;
    RECT sel;
    memcpy(&sel, O + OV_SEL, sizeof sel);
    if (!rect_has(&sel, p.x, p.y) || tb_hit(p) != 0) {
        ov_preview_hide();
        return;
    }
    if (p.x != preview_pt.x || p.y != preview_pt.y) {
        preview_pt = p;
        put_int(OV_ACT_VER, get_int(OV_ACT_VER) + 1);
    }
}

static float ov_scale(void)
{
    float s;
    memcpy(&s, O + OV_S, sizeof s);
    return s > 0.f ? s : 1.f;
}

static int size_cat(int tool)
{
    switch (tool) {
    case T_MARKER: return SZ_MARKER;
    case T_MOSAIC: return SZ_MOSAIC;
    case T_TEXT:   return SZ_TEXT;
    case T_NUMBER: return SZ_NUMBER;
    case T_LENS:   return SZ_LENS;
    case T_RECT:
    case T_ELLIPSE:
    case T_LINE:
    case T_ARROW:
    case T_PEN:    return SZ_STROKE;
    default:       return -1;
    }
}

static OvAnno *picked(void);
static void sync_pen_cursor(void);

static bool is_marker_palette_tool(int tool)
{
    return tool == T_MARKER || tool == T_HIGHLIGHT;
}

static int active_draw_tool(void)
{
    int tool = get_int(OV_TOOL);
    if (tool == T_SPOT && O[OV_HIGHLIGHT])
        return T_HIGHLIGHT;
    return tool;
}

static int active_color_tool(void)
{
    if (O[OV_TE_ON])
        return ov_number_te_active() ? T_NUMBER : T_TEXT;
    const OvAnno *a = picked();
    if (a)
        return a->tool;
    return active_draw_tool();
}

static const uint32_t *palette_for_tool(int tool, int *out_count)
{
    const AnnoPrefs *pr = ov_style_prefs();
    if (is_marker_palette_tool(tool)) {
        if (out_count)
            *out_count = CLAMPI(pr->marker_palette_count, ANNO_PALETTE_MIN, ANNO_PALETTE_MAX);
        return pr->marker_palette;
    }
    if (out_count)
        *out_count = CLAMPI(pr->palette_count, ANNO_PALETTE_MIN, ANNO_PALETTE_MAX);
    return pr->palette;
}

static uint32_t color_for_tool(int tool)
{
    if (is_marker_palette_tool(tool))
        return marker_color & 0xFFFFFFu;
    if (!ov_style_prefs()->same_color && tool >= T_RECT && tool < T_COUNT && (tool_color_set & (1u << tool)))
        return tool_color[tool] & 0xFFFFFFu;
    return shared_color & 0xFFFFFFu;
}

static void store_color_for_tool(int tool, uint32_t rgb)
{
    rgb &= 0xFFFFFFu;
    if (is_marker_palette_tool(tool)) {
        marker_color = rgb;
        return;
    }
    if (!ov_style_prefs()->same_color && tool >= T_RECT && tool < T_COUNT) {
        tool_color[tool] = rgb;
        tool_color_set |= (1u << tool);
        return;
    }
    shared_color = rgb;
}

static void mirror_legacy_kcolors(const AnnoPrefs *p)
{
    int n = CLAMPI(p->palette_count, ANNO_PALETTE_MIN, ANNO_PALETTE_MAX);
    for (int i = 0; i < 8; ++i)
        kColors[i] = (i < n ? p->palette[i] : kDefaultSwatches[i]) & 0xFFFFFFu;
    kColors[8] = custom_color & 0xFFFFFFu;
}

void ov_style_apply_prefs(const AnnoPrefs *p)
{
    if (!p) return;
    anno_prefs = *p;
    anno_prefs.palette_count = CLAMPI(anno_prefs.palette_count, ANNO_PALETTE_MIN, ANNO_PALETTE_MAX);
    anno_prefs.marker_palette_count = CLAMPI(anno_prefs.marker_palette_count, ANNO_PALETTE_MIN, ANNO_PALETTE_MAX);
    anno_prefs_loaded = true;
    ++palette_revision;
    mirror_legacy_kcolors(&anno_prefs);
    if (!style_loaded) {
        shared_color = anno_prefs.palette[0] & 0xFFFFFFu;
        marker_color = anno_prefs.marker_palette[0] & 0xFFFFFFu;
    }
}

const AnnoPrefs *ov_style_prefs(void)
{
    if (!anno_prefs_loaded) {
        Config d;
        config_defaults(&d);
        anno_prefs = d.anno_prefs;
        anno_prefs_loaded = true;
        mirror_legacy_kcolors(&anno_prefs);
    }
    return &anno_prefs;
}

uint32_t ov_style_active_color(void)
{
    return color_for_tool(active_draw_tool());
}

int ov_style_palette_count(void)
{
    int n = ANNO_PALETTE_DEF;
    palette_for_tool(active_color_tool(), &n);
    return n;
}

uint32_t ov_style_swatch_color(int idx)
{
    int n = 0;
    const uint32_t *pal = palette_for_tool(active_color_tool(), &n);
    if (idx >= 0 && idx < n)
        return pal[idx] & 0xFFFFFFu;
    return custom_color & 0xFFFFFFu;
}

int ov_style_prop_color_idx(void)
{
    int tool = active_color_tool();
    if (tool == T_NONE || tool == T_MOSAIC || tool == T_SPOT)
        return -1;
    uint32_t col;
    if (O[OV_TE_ON])
        col = (uint32_t)get_int(OV_TE_COLOR) & 0xFFFFFFu;
    else {
        const OvAnno *a = picked();
        col = a ? (a->color & 0xFFFFFFu) : color_for_tool(tool);
    }
    int n = 0;
    const uint32_t *pal = palette_for_tool(tool, &n);
    for (int i = 0; i < n; ++i)
        if ((pal[i] & 0xFFFFFFu) == col)
            return i;
    return ANNO_PALETTE_MAX;
}

void ov_style_on_tool_change(int tool)
{
    (void)tool;
    ++color_revision;
    int idx = ov_style_prop_color_idx();
    put_int(OV_COLOR_IDX, idx >= 0 && idx < 8 ? idx : 8);
    sync_pen_cursor();
}

void ov_style_set_last_tool(int tool)
{
    if (tool >= T_RECT && tool <= T_LAST)
        last_tool = tool;
}

int ov_style_restore_last_tool(void)
{
    if (!ov_style_prefs()->capture_remember_tool)
        return T_NONE;
    if (last_tool >= T_RECT && last_tool <= T_LAST && (tb_enabled & (1u << last_tool)))
        return last_tool;
    return T_NONE;
}

void ov_reedit_reset(void)
{
    reedit_override = -1;
}

int ov_reedit_mode(void)
{
    if (reedit_override >= 0)
        return reedit_override;
    return CLAMPI(ov_style_prefs()->reedit, ANNO_REEDIT_ON, ANNO_REEDIT_TEXT_ONLY);
}

bool ov_reedit_toggle(void)
{
    int cur = ov_reedit_mode();
    if (cur == ANNO_REEDIT_ON || cur == ANNO_REEDIT_TEXT_ONLY) {
        reedit_override = ANNO_REEDIT_NEVER;
        if (get_int(OV_PICK) >= 0)
            pick_clear();
        return false;
    }
    reedit_override = ANNO_REEDIT_ON;
    return true;
}

HCURSOR ov_style_pen_cursor(void)
{
    int mode = CLAMPI(ov_style_prefs()->pen_cursor, ANNO_CUR_CROSS_DOT, ANNO_CUR_DOT);
    if (mode == ANNO_CUR_CROSS)
        return NULL;
    return ov_pen_cursor_get(mode, ov_style_tool_px(T_PEN), color_for_tool(T_PEN), ov_scale());
}

static void sync_pen_cursor(void)
{
    if (!O[OV_ACTIVE] || get_int(OV_PHASE) != PH_EDIT || get_int(OV_TOOL) != T_PEN)
        return;
    POINT cur;
    memcpy(&cur, O + OV_CUR, sizeof cur);
    HCURSOR c = cursor_for(cur);
    if (c)
        SetCursor(c);
}

bool ov_clip_selection(void)
{
    return ov_style_prefs()->clip_selection;
}

POINT ov_clamp_sel_pt(POINT p)
{
    if (!ov_clip_selection())
        return p;
    RECT sel;
    memcpy(&sel, O + OV_SEL, sizeof sel);
    if (rect_empty(&sel))
        return p;
    return (POINT){CLAMPI(p.x, sel.left, sel.right - 1), CLAMPI(p.y, sel.top, sel.bottom - 1)};
}

POINT ov_clamp_sel_constrain(POINT a, POINT b, int tool)
{
    if (!ov_clip_selection())
        return b;
    RECT sel;
    memcpy(&sel, O + OV_SEL, sizeof sel);
    if (rect_empty(&sel) || rect_has(&sel, b.x, b.y))
        return b;
    if (GetKeyState(VK_SHIFT) < 0) {
        int dx = b.x - a.x, dy = b.y - a.y;
        int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
        if (ax > 0 && ay > 0 && ax == ay &&
            (tool == T_RECT || tool == T_ELLIPSE || tool == T_MOSAIC || tool == T_SPOT ||
             tool == T_LENS || tool == T_HIGHLIGHT || tool == T_LINE || tool == T_ARROW)) {
            int mx = dx > 0 ? (sel.right - 1 - a.x) : (a.x - sel.left);
            int my = dy > 0 ? (sel.bottom - 1 - a.y) : (a.y - sel.top);
            int m = MINI(ax, MINI(MAXI(0, mx), MAXI(0, my)));
            return (POINT){a.x + (dx > 0 ? m : -m), a.y + (dy > 0 ? m : -m)};
        }
    }
    return ov_clamp_sel_pt(b);
}

POINT ov_clamp_sel_delta(const OvAnno *orig, POINT delta)
{
    if (!ov_clip_selection() || !orig || orig->npt <= 0)
        return delta;
    RECT sel;
    memcpy(&sel, O + OV_SEL, sizeof sel);
    if (rect_empty(&sel))
        return delta;

    RECT b;
    if (orig->tool == T_TEXT) {
        int px_packed = (orig->size & TEXT_PX_MASK) |
                        ((orig->style & TEXT_STYLE_MASK) << TEXT_STYLE_SHIFT) |
                        ((((unsigned)orig->style >> AN_FONT_SHIFT) & TEXT_FONT_MASK) << TEXT_FONT_SHIFT);
        b = text_box(orig->text ? orig->text : L"", orig->ntext, orig->pt[0], px_packed, NULL, NULL);
        if (rect_empty(&b))
            b = (RECT){orig->pt[0].x, orig->pt[0].y, orig->pt[0].x + 1, orig->pt[0].y + 1};
    } else if (orig->tool == T_NUMBER) {
        ov_number_bounds(&b, orig);
        if (b.right - b.left > 6 && b.bottom - b.top > 6)
            b = rect_inflate(b, -3);
    } else {
        int minx = orig->pt[0].x, maxx = minx;
        int miny = orig->pt[0].y, maxy = miny;
        for (int i = 1; i < orig->npt; ++i) {
            if (orig->pt[i].x < minx) minx = orig->pt[i].x;
            if (orig->pt[i].x > maxx) maxx = orig->pt[i].x;
            if (orig->pt[i].y < miny) miny = orig->pt[i].y;
            if (orig->pt[i].y > maxy) maxy = orig->pt[i].y;
        }
        b = (RECT){minx, miny, maxx + 1, maxy + 1};
    }

    int dx = delta.x, dy = delta.y;
    if (b.right - b.left <= sel.right - sel.left)
        dx = CLAMPI(dx, sel.left - b.left, sel.right - b.right);
    else
        dx = CLAMPI(dx, sel.left - orig->pt[0].x, sel.right - 1 - orig->pt[0].x);

    if (b.bottom - b.top <= sel.bottom - sel.top)
        dy = CLAMPI(dy, sel.top - b.top, sel.bottom - b.bottom);
    else
        dy = CLAMPI(dy, sel.top - orig->pt[0].y, sel.bottom - 1 - orig->pt[0].y);

    return (POINT){dx, dy};
}

POINT ov_clamp_sel_text_pos(POINT pos, int line_h)
{
    if (!ov_clip_selection())
        return pos;
    RECT sel;
    memcpy(&sel, O + OV_SEL, sizeof sel);
    if (rect_empty(&sel))
        return pos;
    int max_y = (line_h > 0 && sel.bottom - sel.top >= line_h) ? (sel.bottom - line_h) : (sel.bottom - 1);
    return (POINT){CLAMPI(pos.x, sel.left, sel.right - 1), CLAMPI(pos.y, sel.top, MAXI(sel.top, max_y))};
}

void ov_clamp_sel_box(RECT *r)
{
    if (!ov_clip_selection() || !r)
        return;
    RECT sel;
    memcpy(&sel, O + OV_SEL, sizeof sel);
    if (sel.right - sel.left < 2 || sel.bottom - sel.top < 2)
        return;
    r->left = CLAMPI(r->left, sel.left, sel.right - 2);
    r->right = CLAMPI(r->right, r->left + 2, sel.right);
    r->top = CLAMPI(r->top, sel.top, sel.bottom - 2);
    r->bottom = CLAMPI(r->bottom, r->top + 2, sel.bottom);
}

bool ov_tool_is_freehand(void)
{
    int tool = get_int(OV_TOOL);
    return tool == T_PEN || tool == T_MARKER ||
           (tool == T_MOSAIC && mosaic_style == MOSAIC_BRUSH);
}

bool ov_quick_mark_enabled(void)
{
    return ov_style_prefs()->quick_mark == ANNO_QUICK_ON;
}

bool ov_quick_mark_tool_ok(void)
{
    int tool = get_int(OV_TOOL);
    if (tool == T_RECT || tool == T_ELLIPSE || tool == T_SPOT || tool == T_LENS)
        return true;
    if (tool == T_MOSAIC)
        return mosaic_style != MOSAIC_BRUSH;
    return false;
}

bool ov_quick_mark_active(void)
{
    return qm_active;
}

bool ov_quick_mark_down(POINT p)
{
    if (!ov_quick_mark_enabled() || !ov_quick_mark_tool_ok())
        return false;
    if (get_int(OV_PHASE) != PH_EDIT || O[OV_TE_ON] || get_int(OV_PICK) >= 0 ||
        get_int(OV_DRAG) != DR_NONE || O[OV_STYLE_PICK] || O[OV_EXPANDING] ||
        O[OV_PICKER] || O[OV_RULER])
        return false;
    if (ov_style_popup_visible() || ov_more_visible())
        return false;
    RECT sel;
    memcpy(&sel, O + OV_SEL, sizeof sel);
    if (!rect_has(&sel, p.x, p.y) || tb_hit(p) != 0)
        return false;
    RECT rc = {0};
    if (!snap_query_rect(p, sel, &rc))
        return false;
    ov_preview_hide();
    qm_active = true;
    qm_valid = true;
    qm_rc = rc;
    put_int(OV_ACT_VER, get_int(OV_ACT_VER) + 1);
    return true;
}

bool ov_quick_mark_move(POINT p)
{
    if (!qm_active)
        return false;
    RECT sel;
    memcpy(&sel, O + OV_SEL, sizeof sel);
    RECT rc = {0};
    bool valid = rect_has(&sel, p.x, p.y) && snap_query_rect(p, sel, &rc);
    if (valid != qm_valid || (valid && !rect_eq(&rc, &qm_rc))) {
        qm_valid = valid;
        qm_rc = valid ? rc : (RECT){0};
        put_int(OV_ACT_VER, get_int(OV_ACT_VER) + 1);
    }
    return true;
}

bool ov_quick_mark_up(POINT p, RECT *out_commit)
{
    if (out_commit)
        *out_commit = (RECT){0};
    if (!qm_active)
        return false;
    RECT sel;
    memcpy(&sel, O + OV_SEL, sizeof sel);
    RECT rc = {0};
    bool ok = rect_has(&sel, p.x, p.y) && snap_query_rect(p, sel, &rc);
    if (!ok && qm_valid && rect_has(&sel, p.x, p.y)) {
        rc = qm_rc;
        ok = true;
    }
    qm_active = false;
    qm_valid = false;
    qm_rc = (RECT){0};
    put_int(OV_ACT_VER, get_int(OV_ACT_VER) + 1);
    if (ok && out_commit && rc.right - rc.left >= 2 && rc.bottom - rc.top >= 2)
        *out_commit = rc;
    return true;
}

bool ov_quick_mark_cancel(void)
{
    if (!qm_active)
        return false;
    qm_active = false;
    qm_valid = false;
    qm_rc = (RECT){0};
    put_int(OV_ACT_VER, get_int(OV_ACT_VER) + 1);
    return true;
}

bool ov_quick_mark_on_snap(void)
{
    if (get_int(OV_PHASE) != PH_EDIT || !ov_quick_mark_enabled())
        return false;
    POINT cur;
    memcpy(&cur, O + OV_CUR, sizeof cur);
    snap_edit_follow(cur);
    if (!qm_active)
        return false;
    RECT old_rc = qm_rc;
    bool old_v = qm_valid;
    ov_quick_mark_move(cur);
    return qm_valid != old_v || (qm_valid && !rect_eq(&old_rc, &qm_rc));
}

void ov_style_load(const AnnoStyle *a)
{
    if (!a) return;
    const AnnoPrefs *pr = ov_style_prefs();
    for (int i = 0; i < SZ_COUNT; ++i)
        tool_size[i] = CLAMPI(a->size[i], kSizeSpec[i].min, kSizeSpec[i].max);
    mosaic_style = CLAMPI(a->mosaic, 0, MOSAIC_BRUSH);
    O[OV_HIGHLIGHT] = a->highlight ? 1 : 0;
    put_int(OV_FILL, CLAMPI(a->fill, 0, SHAPE_GRADIENT));
    int head = (a->stroke & STROKE_HEAD_MASK) >> STROKE_HEAD_SHIFT;
    if (head < 0 || head >= ARROW_HEAD_COUNT) head = ARROW_HEAD_TRIANGLE;
    put_int(OV_STROKE, (a->stroke & (STROKE_DASHED | STROKE_GRADIENT)) | (head << STROKE_HEAD_SHIFT));
    custom_color = a->custom_color & 0xFFFFFFu;
    kColors[8] = custom_color;
    int pal_n = CLAMPI(pr->palette_count, ANNO_PALETTE_MIN, ANNO_PALETTE_MAX);
    if (a->color_idx >= 0 && a->color_idx < pal_n)
        shared_color = pr->palette[a->color_idx] & 0xFFFFFFu;
    else
        shared_color = custom_color;
    for (int i = 0; i < T_COUNT; ++i)
        tool_color[i] = a->tool_color[i] & 0xFFFFFFu;
    tool_color_set = a->tool_color_set;
    marker_color = a->marker_color & 0xFFFFFFu;
    last_tool = (a->last_tool >= T_RECT && a->last_tool <= T_LAST) ? a->last_tool : T_NONE;
    int ov_cidx = (a->color_idx >= 0 && a->color_idx < 8) ? a->color_idx : 8;
    put_int(OV_COLOR_IDX, ov_cidx);
    ov_number_style_load(a->number_style);
    text_style = a->text_style & TEXT_STYLE_MASK;
    ov_number_text_color_load(a->number_text_color);
    text_font = (uint16_t)(annot_font_intern(a->text_font) & AN_FONT_MASK);
    ++color_revision;
    memset(&saved_style, 0, sizeof saved_style);
    for (int i = 0; i < SZ_COUNT; ++i)
        saved_style.size[i] = tool_size[i];
    int match = -1;
    for (int i = 0; i < pal_n; ++i) {
        if ((pr->palette[i] & 0xFFFFFFu) == shared_color) {
            match = i;
            break;
        }
    }
    saved_style.color_idx = match;
    saved_style.custom_color = (match < 0) ? shared_color : custom_color;
    saved_style.fill = get_int(OV_FILL);
    saved_style.stroke = get_int(OV_STROKE);
    saved_style.mosaic = mosaic_style;
    saved_style.highlight = O[OV_HIGHLIGHT] != 0;
    saved_style.number_style = ov_number_style();
    saved_style.text_style = text_style;
    saved_style.number_text_color = ov_number_text_color_default();
    lstrcpynW(saved_style.text_font, annot_font_name(text_font), COUNTOF(saved_style.text_font));
    memcpy(saved_style.tool_color, tool_color, sizeof saved_style.tool_color);
    saved_style.tool_color_set = tool_color_set;
    saved_style.marker_color = marker_color;
    saved_style.last_tool = last_tool;
    style_loaded = true;
}

void ov_style_flush(void)
{
    const AnnoPrefs *pr = ov_style_prefs();
    int pal_n = CLAMPI(pr->palette_count, ANNO_PALETTE_MIN, ANNO_PALETTE_MAX);
    AnnoStyle cur;
    if (style_loaded)
        cur = saved_style;
    else
        memset(&cur, 0, sizeof cur);
    for (int i = 0; i < SZ_COUNT; ++i)
        cur.size[i] = CLAMPI(tool_size[i], kSizeSpec[i].min, kSizeSpec[i].max);
    int match = -1;
    for (int i = 0; i < pal_n; ++i) {
        if ((pr->palette[i] & 0xFFFFFFu) == (shared_color & 0xFFFFFFu)) {
            match = i;
            break;
        }
    }
    cur.color_idx = match;
    cur.custom_color = (match < 0 ? shared_color : custom_color) & 0xFFFFFFu;
    cur.fill = CLAMPI(get_int(OV_FILL), 0, SHAPE_GRADIENT);
    cur.stroke = get_int(OV_STROKE);
    cur.mosaic = CLAMPI(mosaic_style, 0, MOSAIC_BRUSH);
    cur.highlight = O[OV_HIGHLIGHT] != 0;
    cur.number_style = ov_number_style();
    cur.text_style = text_style & TEXT_STYLE_MASK;
    cur.number_text_color = ov_number_text_color_default();
    lstrcpynW(cur.text_font, annot_font_name(text_font), COUNTOF(cur.text_font));
    memcpy(cur.tool_color, tool_color, sizeof cur.tool_color);
    cur.tool_color_set = tool_color_set;
    cur.marker_color = marker_color & 0xFFFFFFu;
    cur.last_tool = (last_tool >= T_RECT && last_tool <= T_LAST) ? last_tool : T_NONE;
    if (!style_loaded || memcmp(&cur, &saved_style, sizeof cur) != 0) {
        config_set_anno_style(&cur);
        saved_style = cur;
        style_loaded = true;
    }
}

void ov_style_reset(void)
{
    ov_preview_hide();
    ov_quick_mark_cancel();
    ov_style_popup_hide();
    ov_number_reset();
    ov_reedit_reset();
    if (!style_loaded) {
        const AnnoPrefs *pr = ov_style_prefs();
        mosaic_style = 0;
        O[OV_HIGHLIGHT] = 0;
        put_int(OV_FILL, 0);
        put_int(OV_STROKE, 0);
        put_int(OV_COLOR_IDX, 0);
        shared_color = pr->palette[0] & 0xFFFFFFu;
        marker_color = pr->marker_palette[0] & 0xFFFFFFu;
        for (int i = 0; i < SZ_COUNT; ++i)
            tool_size[i] = kSizeSpec[i].def;
        ov_number_style_load(NUM_STYLE_OUTLINE);
        text_style = 0;
        text_font = 0;
        ov_number_text_color_load(-1);
    }
}

int ov_style_tool_px(int tool)
{
    int cat = size_cat(tool);
    if (cat < 0) return 0;
    if (tool == T_LENS) return tool_size[SZ_LENS];
    return MAXI(1, (int)lroundf((float)tool_size[cat] * ov_scale()));
}

static OvAnno *picked(void)
{
    int index = get_int(OV_PICK);
    OvAnno *ann;
    memcpy(&ann, O + OV_ANN, sizeof ann);
    return index >= 0 && index < get_int(OV_NANN) ? ann + index : NULL;
}

int ov_style_prop_size(void)
{
    if (O[OV_TE_ON]) {
        if (ov_number_te_active()) {
            const SizeSpec *sp = &kSizeSpec[SZ_NUMBER];
            return CLAMPI((int)lroundf((float)ov_number_te_radius() / ov_scale()), sp->min, sp->max);
        }
        const SizeSpec *sp = &kSizeSpec[SZ_TEXT];
        return CLAMPI((int)lroundf((float)get_int(OV_TE_PX) / ov_scale()), sp->min, sp->max);
    }
    const OvAnno *a = picked();
    if (a) {
        int cat = size_cat(a->tool);
        if (cat < 0) return 0;
        const SizeSpec *sp = &kSizeSpec[cat];
        if (a->tool == T_LENS) return CLAMPI(a->size, sp->min, sp->max);
        return CLAMPI((int)lroundf((float)a->size / ov_scale()), sp->min, sp->max);
    }
    int cat = size_cat(get_int(OV_TOOL));
    return cat >= 0 ? tool_size[cat] : 0;
}

int ov_style_size_info(int *out_min, int *out_max, int *out_step, int *out_presets, bool *out_is_lens)
{
    int tool = O[OV_TE_ON] ? (ov_number_te_active() ? T_NUMBER : T_TEXT) : prop_tool();
    int cat = size_cat(tool);
    if (cat < 0) cat = SZ_STROKE;
    const SizeSpec *sp = &kSizeSpec[cat];
    if (out_min) *out_min = sp->min;
    if (out_max) *out_max = sp->max;
    if (out_step) *out_step = sp->step;
    if (out_is_lens) *out_is_lens = (tool == T_LENS);
    if (out_presets)
        memcpy(out_presets, kSizePresets[cat], sizeof kSizePresets[cat]);
    return ov_style_prop_size();
}

void ov_style_set_size(int val, bool push_undo)
{
    float s = ov_scale();
    if (O[OV_TE_ON]) {
        if (ov_number_te_active()) {
            const SizeSpec *sp = &kSizeSpec[SZ_NUMBER];
            int v = CLAMPI(val, sp->min, sp->max);
            tool_size[SZ_NUMBER] = v;
            int px = MAXI(1, (int)lroundf((float)v * s));
            ov_number_te_set_radius(px);
            return;
        }
        const SizeSpec *sp = &kSizeSpec[SZ_TEXT];
        int v = CLAMPI(val, sp->min, sp->max);
        tool_size[SZ_TEXT] = v;
        int px = MAXI(1, (int)lroundf((float)v * s));
        if (px != get_int(OV_TE_PX)) {
            put_int(OV_TE_PX, px);
            DestroyCaret();
            text_caret_create();
            put_int(OV_ACT_VER, get_int(OV_ACT_VER) + 1);
        }
        return;
    }
    int tool = prop_tool();
    int cat = size_cat(tool);
    if (cat < 0) return;
    const SizeSpec *sp = &kSizeSpec[cat];
    int v = CLAMPI(val, sp->min, sp->max);
    tool_size[cat] = v;
    OvAnno *a = picked();
    if (a && get_int(OV_DRAG) == DR_NONE) {
        int px = (tool == T_LENS) ? v : MAXI(1, (int)lroundf((float)v * s));
        if (px != a->size) {
            if (push_undo) {
                OvAnno old = {0};
                if (!anno_copy(&old, a) || !op_push(OP_EDIT, get_int(OV_PICK), &old)) return;
            }
            a->size = px;
            put_int(OV_ACT_VER, get_int(OV_ACT_VER) + 1);
        }
    } else if (get_int(OV_DRAG) == DR_DRAW && O[OV_HAS_ACT]) {
        OvAnno *act = (OvAnno *)(O + OV_ACT);
        act->size = ov_style_tool_px(act->tool);
        put_int(OV_ACT_VER, get_int(OV_ACT_VER) + 1);
    }
    sync_pen_cursor();
}

void ov_style_size_step(int dir)
{
    int min_v = 1, max_v = 30, step = 1;
    int cur = ov_style_size_info(&min_v, &max_v, &step, NULL, NULL);
    ov_style_set_size(cur + (dir > 0 ? 1 : -1) * step, true);
}

static void ov_style_wheel(int dir)
{
    ov_style_size_step(dir);
    ov_style_popup_sync();
}

void ov_style_wheel_at(int dir, POINT screen)
{
    if (ov_style_popup_wheel(dir, screen))
        return;
    if (!O[OV_TE_ON] && get_int(OV_DRAG) == DR_NONE) {
        POINT p = {screen.x - get_int(OV_SHOT + SHOT_VX), screen.y - get_int(OV_SHOT + SHOT_VY)};
        if (!tb_hit(p)) {
            int rmode = ov_reedit_mode();
            int cur_pick = get_int(OV_PICK);
            int index = anno_at(p);
            OvAnno *ann;
            memcpy(&ann, O + OV_ANN, sizeof ann);
            if (index >= 0 && ann[index].tool == T_MOSAIC && ann[index].fill == MOSAIC_BLUR &&
                (rmode == ANNO_REEDIT_ON || (rmode != ANNO_REEDIT_NEVER && index == cur_pick))) {
                const OvAnno *a = &ann[index];
                RECT r = rect_corners(a->pt[0], a->pt[a->npt - 1]);
                if (rect_has(&r, p.x, p.y)) {
                    if (index != cur_pick)
                        pick_set(index);
                    ov_style_wheel(dir);
                    return;
                }
            }
            const OvAnno *a = picked();
            if (a && a->tool == T_MOSAIC && a->fill == MOSAIC_BLUR) return;
        }
    }
    ov_style_wheel(dir);
    if (!O[OV_TE_ON] && get_int(OV_DRAG) == DR_NONE && get_int(OV_PICK) < 0 && !O[OV_STYLE_PICK]) {
        int tool = get_int(OV_TOOL);
        POINT p = {screen.x - get_int(OV_SHOT + SHOT_VX), screen.y - get_int(OV_SHOT + SHOT_VY)};
        RECT sel;
        memcpy(&sel, O + OV_SEL, sizeof sel);
        if (preview_tool_ok(tool) && rect_has(&sel, p.x, p.y) && !tb_hit(p)) {
            preview_on = true;
            preview_pt = p;
            SetTimer(owner(), TIMER_PREVIEW, 850, NULL);
            put_int(OV_ACT_VER, get_int(OV_ACT_VER) + 1);
            return;
        }
    }
    ov_preview_hide();
}

bool ov_style_disabled(int id)
{
    return false;
}

static bool is_shape(const OvAnno *a) { return a && (a->tool == T_RECT || a->tool == T_ELLIPSE); }

static int fill_style(void)
{
    const OvAnno *a = picked();
    int tool = prop_tool();
    if (tool == T_ARROW) return a ? a->stroke : get_int(OV_STROKE);
    if (tool == T_LINE) return (a ? a->stroke : get_int(OV_STROKE)) & STROKE_GRADIENT;
    if (tool == T_MOSAIC) return a ? a->fill : mosaic_style;
    if (tool == T_NUMBER) return ov_number_active_style();
    return is_shape(a) ? a->fill : get_int(OV_FILL);
}

/* Upper sampling tools need a fully composited source when editing a lower
 * blur, or when the upper blur itself samples the live selection. */
bool ov_blur_stack_needed(void)
{
    const OvAnno *a = picked();
    if (!a) return false;
    bool blur = a->tool == T_MOSAIC && a->fill == MOSAIC_BLUR;
    int remaining = get_int(OV_NANN) - get_int(OV_PICK) - 1;
    while (remaining-- > 0) {
        ++a;
        if (a->tool == T_MOSAIC && a->fill == MOSAIC_BLUR) return true;
        if (blur && (a->tool == T_MOSAIC || a->tool == T_LENS)) return true;
    }
    return false;
}

void ov_style_begin(OvAnno *a)
{
    if (a->tool == T_ARROW) a->stroke = get_int(OV_STROKE);
    if (a->tool == T_LINE) a->stroke = get_int(OV_STROKE) & STROKE_GRADIENT;
    if (is_shape(a)) a->fill = get_int(OV_FILL);
    if (a->tool == T_MOSAIC) a->fill = mosaic_style;
    if (a->tool == T_NUMBER) {
        a->num = (ov_number_next() & AN_NUM_MASK) | (((int)text_font & AN_FONT_MASK) << AN_FONT_SHIFT);
        a->radius = ov_number_card_default() ? NUM_BOX_CARD : 0;
    }
    if (a->tool == T_SPOT && O[OV_HIGHLIGHT]) {
        a->tool = T_HIGHLIGHT;
        a->radius = (int)lroundf(4.f * ov_scale());
    }
}

static uint32_t current_color(void)
{
    if (O[OV_TE_ON]) return (uint32_t)get_int(OV_TE_COLOR) & 0xFFFFFFu;
    const OvAnno *a = picked();
    return a ? (a->color & 0xFFFFFFu) : ov_style_active_color();
}

static void apply_color_rgb(uint32_t color, bool is_custom)
{
    color &= 0xFFFFFFu;
    if (is_custom) {
        custom_color = color;
        kColors[8] = color;
    }
    ++color_revision;
    store_color_for_tool(active_color_tool(), color);
    if (O[OV_TE_ON]) {
        put_int(OV_TE_COLOR, (int)color);
        put_int(OV_ACT_VER, get_int(OV_ACT_VER) + 1);
    } else {
        OvAnno *a = picked();
        if (a && a->tool != T_MOSAIC && (a->color & 0xFFFFFFu) != color) {
            OvAnno old = {0};
            if (anno_copy(&old, a) && op_push(OP_EDIT, get_int(OV_PICK), &old)) {
                a->color = color;
                put_int(OV_ACT_VER, get_int(OV_ACT_VER) + 1);
            }
        }
    }
    int idx = ov_style_prop_color_idx();
    put_int(OV_COLOR_IDX, idx >= 0 && idx < 8 ? idx : 8);
    sync_pen_cursor();
}

static void apply_color(uint32_t color)
{
    apply_color_rgb(color, true);
}

int ov_style_arrow_head(void)
{
    int st = fill_style();
    int h = (st & STROKE_HEAD_MASK) >> STROKE_HEAD_SHIFT;
    return (h >= 0 && h < ARROW_HEAD_COUNT) ? h : ARROW_HEAD_TRIANGLE;
}

void ov_style_set_arrow_head(int head)
{
    if (head < 0 || head >= ARROW_HEAD_COUNT)
        head = ARROW_HEAD_TRIANGLE;
    if (prop_tool() != T_ARROW)
        return;
    int fill = (fill_style() & ~STROKE_HEAD_MASK) | (head << STROKE_HEAD_SHIFT);
    OvAnno *a = picked();
    if (a && a->stroke != fill) {
        OvAnno old = {0};
        if (!anno_copy(&old, a) || !op_push(OP_EDIT, get_int(OV_PICK), &old))
            return;
        a->stroke = fill;
        put_int(OV_ACT_VER, get_int(OV_ACT_VER) + 1);
    }
    put_int(OV_STROKE, (get_int(OV_STROKE) & ~STROKE_HEAD_MASK) | (fill & STROKE_HEAD_MASK));
}

bool ov_style_choose_color(HWND hw, uint32_t init, uint32_t *out)
{
    HMODULE dll = LoadLibraryW(L"comdlg32.dll");
    if (!dll) return false;
    BOOL (WINAPI *choose)(LPCHOOSECOLORW) = (void *)GetProcAddress(dll, "ChooseColorW");
    CHOOSECOLORW cc = {0};
    cc.lStructSize = sizeof cc;
    cc.hwndOwner = hw ? hw : owner();
    cc.rgbResult = RGB((init >> 16) & 255, (init >> 8) & 255, init & 255);
    cc.lpCustColors = custom_colors;
    cc.Flags = CC_FULLOPEN | CC_RGBINIT;
    bool ok = choose && choose(&cc);
    if (ok && out)
        *out = ((uint32_t)GetRValue(cc.rgbResult) << 16) |
               ((uint32_t)GetGValue(cc.rgbResult) << 8) |
               (uint32_t)GetBValue(cc.rgbResult);
    FreeLibrary(dll);
    return ok;
}

bool ov_style_command(int id)
{
    if (id == B_MORE) {
        ov_more_toggle();
        return true;
    }
    if (id == B_SPOT_MODE || id == B_HIGHLIGHT_MODE) {
        /* Choose the tool for the next drag, leaving existing regions in place. */
        pick_clear();
        put_int(OV_TOOL, T_SPOT);
        O[OV_HIGHLIGHT] = id == B_HIGHLIGHT_MODE;
        ov_style_on_tool_change(id == B_HIGHLIGHT_MODE ? T_HIGHLIGHT : T_SPOT);
        return true;
    }
    if (id == B_SIZE) {
        ov_style_popup_toggle(1);
        return true;
    }
    if (id == B_ARROW_HEAD) {
        ov_style_popup_toggle(2);
        return true;
    }
    if (id >= B_COLOR && id < B_COLOR + ANNO_PALETTE_MAX) {
        int idx = id - B_COLOR;
        int n = 0;
        const uint32_t *pal = palette_for_tool(active_color_tool(), &n);
        if (idx < n)
            apply_color_rgb(pal[idx], false);
        return true;
    }
    if (id == B_CUSTOM) {
        uint32_t chosen = 0;
        if (ov_style_choose_color(owner(), current_color(), &chosen))
            apply_color(chosen);
        return true;
    }
    if (id == B_SAMPLE) {
        O[OV_STYLE_PICK] = !O[OV_STYLE_PICK];
        O[OV_STYLE_SKIP] = 0;
        put_int(OV_HOVER, 0);
        put_int(OV_TIP, 0);
        return true;
    }
    bool mosaic = id >= B_PIXELATE && id <= B_MOSAIC_BRUSH;
    bool arrow = id == B_ARROW_SOLID || id == B_ARROW_DASHED;
    bool gradient = id == B_STROKE_GRADIENT;
    if (gradient || arrow || mosaic || (id >= B_FILL && id <= B_FILL + SHAPE_GRADIENT)) {
        int tool = prop_tool();
        int fill;
        int mask = gradient ? STROKE_GRADIENT : STROKE_DASHED;
        if (gradient) {
            if (tool != T_ARROW && tool != T_LINE) return true;
            fill = fill_style() ^ mask;
        } else if (arrow) {
            if (tool != T_ARROW) return true;
            fill = (fill_style() & ~STROKE_DASHED) | (id == B_ARROW_DASHED ? STROKE_DASHED : 0);
        } else if (mosaic) {
            if (tool != T_MOSAIC) return true;
            fill = id - B_PIXELATE;
        } else {
            if (tool == T_NUMBER) {
                ov_number_set_style(id - B_FILL);
                ov_style_popup_sync();
                return true;
            }
            if (tool != T_RECT && tool != T_ELLIPSE) return true;
            fill = id - B_FILL;
        }
        OvAnno *a = picked();
        if (a && mosaic && (a->fill == MOSAIC_BRUSH) != (fill == MOSAIC_BRUSH)) {
            pick_clear();
            put_int(OV_TOOL, T_MOSAIC);
            a = NULL;
        }
        if (a && a->fill != fill) {
            OvAnno old = {0};
            if (!anno_copy(&old, a) || !op_push(OP_EDIT, get_int(OV_PICK), &old)) return true;
            a->fill = fill;
            put_int(OV_ACT_VER, get_int(OV_ACT_VER) + 1);
            if (mosaic && !get_int(OV_BLUR_STACK) && ov_blur_stack_needed()) canvas_rebuild();
        }
        if (gradient || arrow) put_int(OV_STROKE, (get_int(OV_STROKE) & ~mask) | (fill & mask));
        else if (mosaic) mosaic_style = fill;
        else put_int(OV_FILL, fill);
        return true;
    }
    return false;
}

int ov_text_style(void)
{
    return text_style & TEXT_STYLE_MASK;
}

int ov_text_active_style(void)
{
    if (O[OV_TE_ON])
        return O[OV_TE_STYLE] & TEXT_STYLE_MASK;
    const OvAnno *a = picked();
    if (a && a->tool == T_TEXT)
        return a->style & TEXT_STYLE_MASK;
    if (a && a->tool == T_NUMBER)
        return ov_number_active_text_style();
    return text_style & TEXT_STYLE_MASK;
}

void ov_text_toggle_style(int bit)
{
    bit &= TEXT_STYLE_MASK;
    if (!bit)
        return;
    if (O[OV_TE_ON]) {
        int next = ((int)O[OV_TE_STYLE] ^ bit) & TEXT_STYLE_MASK;
        O[OV_TE_STYLE] = (unsigned char)next;
        text_style = next;
        DestroyCaret();
        text_caret_create();
        put_int(OV_ACT_VER, get_int(OV_ACT_VER) + 1);
        return;
    }
    OvAnno *a = picked();
    if (a && a->tool == T_TEXT) {
        int next_bits = (a->style ^ bit) & TEXT_STYLE_MASK;
        int next = (a->style & ~TEXT_STYLE_MASK) | next_bits;
        OvAnno old = {0};
        if (!anno_copy(&old, a) || !op_push(OP_EDIT, get_int(OV_PICK), &old))
            return;
        a->style = next;
        text_style = next_bits;
        put_int(OV_ACT_VER, get_int(OV_ACT_VER) + 1);
        return;
    }
    if (a && a->tool == T_NUMBER) {
        ov_number_toggle_text_style(bit);
        text_style = ov_number_active_text_style();
        return;
    }
    text_style = (text_style ^ bit) & TEXT_STYLE_MASK;
}

bool ov_text_key(UINT vk, unsigned mods)
{
    if (get_int(OV_PHASE) != PH_EDIT || get_int(OV_DRAG) != DR_NONE)
        return false;
    if (mods != MOD_CONTROL)
        return false;
    const OvAnno *a = picked();
    bool editable = O[OV_TE_ON] != 0 ||
                    (a && (a->tool == T_TEXT || a->tool == T_NUMBER)) ||
                    (!a && (get_int(OV_TOOL) == T_TEXT || get_int(OV_TOOL) == T_NUMBER));
    if (!editable)
        return false;
    int bit = 0;
    if (vk == 0x42) bit = TEXT_BOLD;
    else if (vk == 0x49) bit = TEXT_ITALIC;
    else if (vk == 0x55) bit = TEXT_UNDERLINE;
    if (!bit)
        return false;
    ov_text_toggle_style(bit);
    ov_style_popup_sync();
    return true;
}

uint16_t ov_text_font(void)
{
    return (uint16_t)(text_font & AN_FONT_MASK);
}

uint16_t ov_text_active_font(void)
{
    if (O[OV_TE_ON]) {
        if (ov_number_te_active())
            return ov_number_active_font();
        return (uint16_t)(get_u16(OV_TE_FONT) & AN_FONT_MASK);
    }
    const OvAnno *a = picked();
    if (a && a->tool == T_TEXT)
        return (uint16_t)(((unsigned)a->style >> AN_FONT_SHIFT) & AN_FONT_MASK);
    if (a && a->tool == T_NUMBER)
        return ov_number_active_font();
    return ov_text_font();
}

void ov_text_set_font(uint16_t fid)
{
    fid = (uint16_t)(fid & AN_FONT_MASK);
    text_font = fid;
    if (O[OV_TE_ON]) {
        if (ov_number_te_active()) {
            ov_number_set_font(fid);
        } else if ((get_u16(OV_TE_FONT) & AN_FONT_MASK) != fid) {
            put_u16(OV_TE_FONT, fid);
            DestroyCaret();
            text_caret_create();
            put_int(OV_ACT_VER, get_int(OV_ACT_VER) + 1);
        }
    } else {
        OvAnno *a = picked();
        if (a && a->tool == T_TEXT) {
            int next = (a->style & TEXT_STYLE_MASK) | ((int)fid << AN_FONT_SHIFT);
            if (a->style != next) {
                OvAnno old = {0};
                if (anno_copy(&old, a) && op_push(OP_EDIT, get_int(OV_PICK), &old)) {
                    a->style = next;
                    put_int(OV_ACT_VER, get_int(OV_ACT_VER) + 1);
                }
            }
        } else if (a && a->tool == T_NUMBER) {
            ov_number_set_font(fid);
        }
    }
    refresh();
    ov_style_popup_sync();
}

/* on_dblclick has selected the four-point arrow under the mouse. */
void ov_arrow_straighten(void)
{
    OvAnno *a = picked();
    OvAnno old = {0};
    if (!anno_copy(&old, a) || !op_push(OP_EDIT, get_int(OV_PICK), &old)) return;
    a->pt[1] = a->pt[3];
    a->npt = 2;
    put_int(OV_ACT_VER, get_int(OV_ACT_VER) + 1);
}

void ov_style_sample(POINT p)
{
    const Shot *shot = (const Shot *)(O + OV_SHOT);
    /* A virtual desktop can contain gaps between monitors. They have no color. */
    for (int i = 0; i < shot->ntile; ++i) {
        if (shot->tile[i].bits && rect_has(&shot->tile[i].rc, p.x, p.y)) {
            apply_color(shot_pixel(shot, p.x, p.y));
            O[OV_STYLE_PICK] = 0;
            O[OV_STYLE_SKIP] = 1;
            return;
        }
    }
}

uint64_t ov_style_key(void)
{
    /* Bits 0..38 belong to place_toolbar. High bits track style, popup and size changes too. */
    int ctool = active_color_tool();
    int pal_n = 0;
    palette_for_tool(ctool, &pal_n);
    uint32_t ch = (color_revision * 2654435761u) ^ (palette_revision * 2246822519u) ^ current_color();
    ch ^= (uint32_t)(pal_n * 2 + (is_marker_palette_tool(ctool) ? 1 : 0)) * 0x517CC1B7u;
    ch ^= (uint32_t)(ov_number_active_style() + 1) * 0x45D9F3Bu;
    ch ^= (uint32_t)(ov_text_active_style() + 1) * 0x119DE1F3u;
    ch ^= (uint32_t)(ov_text_active_font() + 1u) * 0x9E3779B1u;
    ch ^= (uint32_t)(ov_number_active_text_color() + 2) * 0x27D4EB2Du;
    if (ov_more_visible()) ch ^= 0x9E3779B9u;
    if (ov_more_has_tool(get_int(OV_TOOL))) ch ^= 0x85EBCA6Bu;
    uint32_t color_tag = (ch ^ (ch >> 16)) & 0x3FFu;
    uint32_t sz = (uint32_t)ov_style_prop_size() & 0x7Fu;
    uint32_t pop = (uint32_t)ov_style_popup_kind() & 3u;
    return ((uint64_t)(fill_style() & 0x1Fu) << 39) |
           ((uint64_t)(O[OV_STYLE_PICK] != 0) << 44) |
           ((uint64_t)pop << 45) |
           ((uint64_t)color_tag << 47) |
           ((uint64_t)sz << 57);
}

bool ov_style_active(int id)
{
    if (id == B_MORE) return ov_more_visible() || ov_more_has_tool(get_int(OV_TOOL));
    if (id == B_SIZE) return ov_style_popup_kind() == 1;
    if (id == B_ARROW_HEAD) return ov_style_popup_kind() == 2;
    if (id == B_STROKE_GRADIENT) return (fill_style() & STROKE_GRADIENT) != 0;
    if (id == B_ARROW_SOLID || id == B_ARROW_DASHED) return !!(fill_style() & STROKE_DASHED) == (id == B_ARROW_DASHED);
    if (id >= B_PIXELATE && id <= B_MOSAIC_BRUSH) return fill_style() == id - B_PIXELATE;
    if (id == B_SPOT_MODE || id == B_HIGHLIGHT_MODE) {
        const OvAnno *a = picked();
        bool highlight = a ? a->tool == T_HIGHLIGHT : O[OV_HIGHLIGHT] != 0;
        return highlight == (id == B_HIGHLIGHT_MODE);
    }
    if (id == B_CUSTOM) return ov_style_prop_color_idx() == ANNO_PALETTE_MAX;
    if (id >= B_FILL && id <= B_FILL + SHAPE_GRADIENT)
        return prop_tool() == T_NUMBER ? ov_number_active_style() == id - B_FILL : fill_style() == id - B_FILL;
    return id == B_SAMPLE && O[OV_STYLE_PICK];
}

const WCHAR *ov_style_tip(int id)
{
    if (id >= B_COLOR && id < B_COLOR + ANNO_PALETTE_MAX) {
        uint32_t rgb = ov_style_swatch_color(id - B_COLOR);
        for (int i = 0; i < 8; ++i)
            if (rgb == kDefaultSwatches[i])
                return g_tr[S_COLOR_RED + i];
        wsprintfW(swatch_hex_tip, L"#%06X", rgb);
        return swatch_hex_tip;
    }
    switch (id) {
    case B_STROKE_GRADIENT: return T(GRADIENT_STROKE);
    case B_ARROW_HEAD: return T(ARROW_STYLE);
    case B_ARROW_SOLID: return T(ARROW_SOLID);
    case B_ARROW_DASHED: return T(ARROW_DASHED);
    case B_PIXELATE: return T(MOSAIC_PIXELATE);
    case B_MOSAIC_BRUSH: return T(MOSAIC_BRUSH_LABEL);
    case B_BLUR: return T(MOSAIC_GAUSSIAN);
    case B_SPOT_MODE: return T(TIP_TOOL10);
    case B_HIGHLIGHT_MODE: return T(AREA_HIGHLIGHTER);
    case B_CUSTOM: return T(COLOR_CUSTOM);
    case B_SAMPLE: return T(COLOR_SAMPLE);
    case B_FILL: return prop_tool() == T_NUMBER ? T(NUM_STYLE_PLAIN) : T(SHAPE_OUTLINE);
    case B_FILL + SHAPE_SOLID: return prop_tool() == T_NUMBER ? T(NUM_STYLE_OUTLINE) : T(SHAPE_FILL);
    case B_FILL + SHAPE_GRADIENT: return prop_tool() == T_NUMBER ? T(NUM_STYLE_CARD) : T(SHAPE_GRADIENT_OUTLINE);
    case B_MORE: return T(TIP_MORE);
    default: return L"";
    }
}

static void draw_chevron(const Surf *s, float cx, float cy, float sc, uint32_t col)
{
    float cw = 2.4f * sc, ch = 1.6f * sc, w = MAXI(1.2f, 1.3f * sc);
    d_line(s, cx - cw, cy - ch * 0.5f, cx, cy + ch * 0.6f, w, col, 255);
    d_line(s, cx, cy + ch * 0.6f, cx + cw, cy - ch * 0.5f, w, col, 255);
}

bool ov_style_button(const Surf *s, int id, const RECT *button, const RECT *band)
{
    if (id == B_MORE) {
        float sc = ov_scale();
        float cx = (button->left + button->right) * 0.5f;
        float cy = (button->top + button->bottom) * 0.5f;
        float step = 4.6f * sc;
        float r = MAXI(1.3f, 1.5f * sc);
        uint32_t fg = ui_pal[ov_style_active(id) ? P_ICON_ON : P_ICON];
        d_disc(s, cx - step, cy, r, fg, 255);
        d_disc(s, cx, cy, r, fg, 255);
        d_disc(s, cx + step, cy, r, fg, 255);
        return true;
    }
    if (id == B_SIZE) {
        float sc = ov_scale();
        int tool = O[OV_TE_ON] ? (ov_number_te_active() ? T_NUMBER : T_TEXT) : prop_tool();
        int cat = size_cat(tool);
        int sz = ov_style_prop_size();
        if (cat < 0 || sz <= 0)
            return true;
        bool active = ov_style_active(id);
        const SizeSpec *sp = &kSizeSpec[cat];
        float t = sp->max > sp->min ? (float)(sz - sp->min) / (float)(sp->max - sp->min) : 0.5f;
        t = t < 0.f ? 0.f : t > 1.f ? 1.f : t;
        float cy = (button->top + button->bottom) * 0.5f;
        float r = (1.6f + t * 3.0f) * sc;
        ui_size_dot_draw(s, (float)button->left + 9.5f * sc, cy, r,
                         ui_pal[P_ICON_ON], ui_pal[P_ON], 2.2f * sc, !active);
        RECT tr = {button->left + (int)lroundf(15.f * sc), button->top,
                   button->right - (int)lroundf(11.f * sc), button->bottom};
        WCHAR txt[16];
        wsprintfW(txt, tool == T_LENS ? L"\x00D7%d" : L"%d", sz);
        draw_text_in(band, &tr, txt, ui_pal[active ? P_ICON_ON : P_NOTE]);
        GdiFlush();
        draw_chevron(s, (float)button->right - 7.f * sc, cy, sc, ui_pal[active ? P_ICON_ON : P_ICON]);
        return true;
    }
    if (id == B_ARROW_HEAD) {
        float sc = ov_scale();
        bool active = ov_style_active(id);
        uint32_t ink = ui_pal[active ? P_ICON_ON : P_ICON];
        RECT pr = {button->left + (int)lroundf(3.f * sc), button->top + (int)lroundf(4.f * sc),
                   button->right - (int)lroundf(11.f * sc), button->bottom - (int)lroundf(4.f * sc)};
        ov_arrow_icon_draw(s, pr, ov_style_arrow_head(), ink, sc);
        draw_chevron(s, (float)button->right - 6.5f * sc, (button->top + button->bottom) * 0.5f, sc, ink);
        return true;
    }
    if (id == B_STROKE_GRADIENT) {
        int pad = (button->right - button->left) / 4;
        int left = button->left + pad, right = button->right - pad;
        int cy = (button->top + button->bottom) / 2, h = MAXI(1, pad / 3);
        for (int x = left; x < right; ++x)
            d_fill(s, (RECT){x, cy - h, x + 1, cy + h}, ov_gradient_color(x - left, right - left));
        return true;
    }
    if (id == B_ARROW_SOLID || id == B_ARROW_DASHED) {
        uint32_t ink = ui_pal[ov_style_active(id) ? P_ICON_ON : P_ICON];
        float pad = (button->right - button->left) * .25f;
        float left = button->left + pad, right = button->right - pad;
        float y = (button->top + button->bottom) * .5f, w = 2.f * ov_scale();
        if (id == B_ARROW_SOLID) d_line(s, left, y, right, y, w, ink, 255);
        else {
            float dash = (right - left) * .32f;
            d_line(s, left, y, left + dash, y, w, ink, 255);
            d_line(s, right - dash, y, right, y, w, ink, 255);
        }
        return true;
    }
    if (id >= B_PIXELATE && id <= B_MOSAIC_BRUSH) {
        uint32_t ink = ui_pal[ov_style_active(id) ? P_ICON_ON : P_ICON];
        float width = (float)(button->right - button->left);
        float cx = button->left + width * .5f, cy = (button->top + button->bottom) * .5f;
        if (id != B_BLUR) {
            d_icon(s, id == B_PIXELATE ? IC_MOSAIC : IC_PEN, cx - width * .3f, cy - width * .3f, width * .6f, ink);
        } else {
            for (int i = 5; i > 0; --i)
                d_disc(s, cx, cy, width * .065f * i, ink, (6 - i) * 25);
        }
        return true;
    }
    if (id == B_SPOT_MODE || id == B_HIGHLIGHT_MODE) {
        float cell = (float)(button->right - button->left), side = cell * .6f;
        float pad = (cell - side) * .5f;
        d_icon(s, id == B_SPOT_MODE ? IC_SPOT : IC_MARKER, button->left + pad,
               button->top + pad, side, ui_pal[ov_style_active(id) ? P_ICON_ON : P_ICON]);
        return true;
    }
    if (id != B_SAMPLE && id != B_CUSTOM && (id < B_FILL || id > B_FILL + SHAPE_GRADIENT)) return false;
    RECT r = *button;
    int pad = id == B_CUSTOM ? MAXI(3, (r.right - r.left) / 5) : MAXI(3, (r.right - r.left) / 4);
    r = rect_inflate(r, -pad);
    float sc = ov_scale();
    uint32_t color = ui_pal[ov_style_active(id) ? P_ICON_ON : P_ICON];
    if (id == B_CUSTOM) {
        int bw = button->right - button->left, bh = button->bottom - button->top;
        int want = (int)lroundf(15.f * sc);
        int lim = MINI(bw, bh) - 2;
        int side = MINI(lim, MAXI(5, want));
        int sx = button->left + (bw - side) / 2, sy = button->top + (bh - side) / 2;
        RECT sr = {sx, sy, sx + side, sy + side};
        bool active = ov_style_active(B_CUSTOM);
        uint32_t face = active ? current_color() : (custom_color & 0xFFFFFFu);
        ui_swatch_draw(s, sr, 4.f * sc, face, ui_pal[P_SWATCH],
                       ui_pal[P_BG], ui_pal[P_RING], active, sc);
        float x = (sr.left + sr.right) * .5f, y = (sr.top + sr.bottom) * .5f;
        uint32_t ink = ((face >> 16 & 255) * 3 + (face >> 8 & 255) * 6 + (face & 255)) > 1275 ? 0 : 0xFFFFFF;
        float arm = (sr.right - sr.left) * .25f;
        d_line(s, x - arm, y, x + arm, y, 1.5f * sc, ink, 255);
        d_line(s, x, y - arm, x, y + arm, 1.5f * sc, ink, 255);
        return true;
    }
    if (id == B_SAMPLE) {
        float bs = (float)(button->right - button->left), isz = bs * 0.6f, off = (bs - isz) * 0.5f;
        d_icon(s, IC_EYEDROPPER, (float)button->left + off, (float)button->top + off, isz, color);
        return true;
    }
    if (prop_tool() == T_NUMBER) {
        int style_idx = id - B_FILL;
        float cy = (button->top + button->bottom) * 0.5f;
        uint32_t cut = ui_pal[ov_style_active(id) ? P_ON : P_BG];
        if (style_idx == NUM_STYLE_PLAIN) {
            float cx = (button->left + button->right) * 0.5f;
            float rad = 6.2f * sc;
            d_disc(s, cx, cy, rad, color, 255);
            d_line(s, cx + 0.3f * sc, cy - 2.9f * sc, cx + 0.3f * sc, cy + 2.8f * sc, 1.5f * sc, cut, 255);
            d_line(s, cx - 1.6f * sc, cy - 1.5f * sc, cx + 0.3f * sc, cy - 2.9f * sc, 1.3f * sc, cut, 255);
            d_line(s, cx - 1.5f * sc, cy + 2.8f * sc, cx + 2.0f * sc, cy + 2.8f * sc, 1.3f * sc, cut, 255);
        } else {
            float cx = (float)button->left + 7.2f * sc;
            float cr = 3.2f * sc;
            int bl = (int)lroundf((float)button->left + 13.5f * sc);
            int br = (int)lroundf((float)button->right - 3.5f * sc);
            int bt = (int)lroundf(cy - 5.2f * sc);
            int bb = (int)lroundf(cy + 5.2f * sc);
            RECT box = {bl, bt, br, bb};
            d_disc(s, cx, cy, cr, color, 255);
            d_line(s, cx + cr - 0.3f * sc, cy, (float)bl + 0.5f * sc, cy, 1.4f * sc, color, 255);
            if (style_idx == NUM_STYLE_CARD) {
                ui_round_fill(s, box, 2.2f * sc, color, 255);
                float lx0 = (float)bl + 2.4f * sc;
                float lx1 = (float)br - 2.4f * sc;
                float lx2 = (float)bl + (float)(br - bl) * 0.62f;
                if (lx1 > lx0) {
                    d_line(s, lx0, cy - 1.7f * sc, lx1, cy - 1.7f * sc, 1.2f * sc, cut, 255);
                    d_line(s, lx0, cy + 1.7f * sc, lx2, cy + 1.7f * sc, 1.2f * sc, cut, 255);
                }
            } else {
                ui_round_border(s, box, 2.2f * sc, 1.6f * sc, color, 255);
            }
        }
        return true;
    }
    if (id == B_FILL + SHAPE_GRADIENT) {
        POINT pt[2] = {{r.left, r.top}, {r.right - 1, r.bottom - 1}};
        OvAnno a = {.tool = prop_tool(), .size = MAXI(2, pad / 3), .pt = pt, .npt = 2};
        ov_style_gradient(&a, s);
    } else if (prop_tool() == T_ELLIPSE) {
        if (id == B_FILL + SHAPE_SOLID) {
            POINT pt[2] = {{r.left, r.top}, {r.right - 1, r.bottom - 1}};
            OvAnno a = {.tool = T_ELLIPSE, .color = color, .pt = pt, .npt = 2, .fill = SHAPE_SOLID};
            ov_style_ellipse(&a, s);
        } else {
            d_ellipse(s, (r.left + r.right)*.5f, (r.top + r.bottom)*.5f,
                      (r.right - r.left)*.5f - 1, (r.bottom - r.top)*.5f - 1, 2, color, 255);
        }
    } else if (id == B_FILL + SHAPE_SOLID) {
        ui_round_fill(s, r, 2.5f * sc, color, 255);
    } else {
        ui_round_border(s, r, 2.5f * sc, 2.f * sc, color, 255);
    }
    return true;
}

/* Reference swatches run left to right in the shape's own coordinate space. */
uint32_t ov_gradient_color(int offset, int width)
{
    static const struct { int pos, r, g, b; } stops[] = {
        {0, 0, 198, 255}, {20, 69, 160, 255}, {42, 234, 87, 233},
        {66, 255, 88, 95}, {100, 255, 164, 0}
    };
    int pos = offset * 100, span = MAXI(1, width - 1);
    int i = 1;
    while (pos > stops[i].pos * span) ++i;
    int den = (stops[i].pos - stops[i-1].pos) * span;
    int t = pos - stops[i-1].pos * span;
    int u = den - t;
    int r = (stops[i-1].r * u + stops[i].r * t + den / 2) / den;
    int g = (stops[i-1].g * u + stops[i].g * t + den / 2) / den;
    int b = (stops[i-1].b * u + stops[i].b * t + den / 2) / den;
    return (r << 16) | (g << 8) | b;
}

static float ellipse_height(float dx, float rx, float ry)
{
    if (dx <= -rx || dx >= rx || ry <= 0.f) return 0.f;
    float v = dx / rx;
    return ry * _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(1.f - v*v)));
}

static float pixel_overlap(float y, float extent)
{
    return MAXI(0.f, MINI(y + 1.f, extent) - MAXI(y, -extent));
}

void ov_style_gradient(const OvAnno *a, const Surf *s)
{
    RECT r = rect_corners(a->pt[0], a->pt[a->npt - 1]);
    RECT clip = rect_isect(r, s->clip);
    if (rect_empty(&clip)) return;
    int width = r.right - r.left;
    float rx = width * .5f, ry = (r.bottom - r.top) * .5f;
    float cx = r.left + rx, cy = r.top + ry;
    for (int x = clip.left; x < clip.right; ++x) {
        uint32_t color = ov_gradient_color(x - r.left, width);
        if (a->tool == T_RECT) {
            RECT col = {x, clip.top, x + 1, clip.bottom};
            if (x < r.left + a->size || x >= r.right - a->size ||
                2 * a->size >= r.bottom - r.top) {
                d_fill(s, col, color);
            } else {
                col.bottom = MINI(clip.bottom, r.top + a->size);
                d_fill(s, col, color);
                col.top = MAXI(clip.top, r.bottom - a->size);
                col.bottom = clip.bottom;
                d_fill(s, col, color);
            }
            continue;
        }

        /* Four subpixel columns, each with an outer and inner ellipse.
         * Skip the entire hole and blend only the two visible arcs. */
        float outer[4], inner[4], extent = 0.f, hole = ry;
        for (int i = 0; i < 4; ++i) {
            float dx = x - cx + (i + .5f) * .25f;
            outer[i] = ellipse_height(dx, rx, ry);
            inner[i] = ellipse_height(dx, rx - a->size, ry - a->size);
            extent = MAXI(extent, outer[i]);
            hole = MINI(hole, inner[i]);
        }
        int end = MINI(clip.bottom, floor_int(cy + extent) + 1);
        int hole_start = floor_int(cy - hole) + 1, hole_end = floor_int(cy + hole);
        for (int y = MAXI(clip.top, floor_int(cy - extent)); y < end; ++y) {
            if (y >= hole_start && y < hole_end) { y = hole_end - 1; continue; }
            float coverage = 0.f;
            for (int i = 0; i < 4; ++i)
                coverage += pixel_overlap(y - cy, outer[i]) - pixel_overlap(y - cy, inner[i]);
            int alpha = (int)(coverage * 63.75f + .5f);
            if (alpha == 255) *surf_at(s, x, y) = 0xFF000000u | color;
            else if (alpha > 0) d_fill_alpha(s, (RECT){x, y, x + 1, y + 1}, color, alpha);
        }
    }
}

/* Four vertical samples give a smooth boundary, with solid spans in between.
 * sqrtss is available on every x64 CPU and needs no C runtime. */
void ov_style_ellipse(const OvAnno *a, const Surf *s)
{
    if (a->npt < 2) return;
    RECT r = rect_corners(a->pt[0], a->pt[a->npt - 1]);
    RECT clip = rect_isect(r, s->clip);
    if (rect_empty(&clip)) return;
    float rx = (r.right - r.left)*.5f, ry = (r.bottom - r.top)*.5f;
    float cx = (r.left + r.right)*.5f, cy = (r.top + r.bottom)*.5f;
    for (int y = clip.top; y < clip.bottom; ++y) {
        float spans[4], narrow = rx, wide = 0;
        for (int i = 0; i < 4; ++i) {
            float v = (y + (i + .5f)*.25f - cy) / ry;
            float w = MAXI(0.f, 1.f - v*v);
            spans[i] = rx * _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(w)));
            narrow = MINI(narrow, spans[i]);
            wide = MAXI(wide, spans[i]);
        }
        int left = MAXI(clip.left, floor_int(cx - wide));
        int right = MINI(clip.right, (int)(cx + wide) + 1);
        int inner_l = CLAMPI((int)(cx - narrow) + 1, left, right);
        int inner_r = CLAMPI((int)(cx + narrow), inner_l, right);
        RECT span = {inner_l, y, inner_r, y + 1};
        d_fill(s, span, a->color);
        for (int x = left; x < right; ++x) {
            if (x == inner_l && inner_r > inner_l) { x = inner_r - 1; continue; }
            float coverage = 0;
            for (int i = 0; i < 4; ++i)
                coverage += MAXI(0.f, MINI((float)x + 1, cx + spans[i]) - MAXI((float)x, cx - spans[i]));
            int alpha = CLAMPI((int)(coverage * 63.75f + .5f), 0, 255);
            if (alpha) {
                RECT pixel = {x, y, x + 1, y + 1};
                d_fill_alpha(s, pixel, a->color, alpha);
            }
        }
    }
}

static int max_radius(RECT r)
{
    return MINI(r.right - r.left, r.bottom - r.top) / 2;
}

static bool radius_handle(POINT *center, int *dot)
{
    const OvAnno *a = picked();
    if (!a || (a->tool != T_RECT && a->tool != T_HIGHLIGHT) || a->npt < 2)
        return false;
    RECT r = rect_corners(a->pt[0], a->pt[a->npt - 1]);
    int limit = max_radius(r);
    if (limit < 4) return false;
    int size = (int)lroundf(4.f * ov_scale());
    *dot = CLAMPI(size, 1, limit / 3);
    int pad = MINI(*dot * 3, limit - 1);
    center->x = r.right - 1 - pad - MINI(a->radius, limit);
    center->y = r.top + pad;
    return true;
}

void ov_radius_draw(const Surf *s)
{
    POINT p;
    int dot;
    if (!radius_handle(&p, &dot)) return;
    float sc = ov_scale();
    int half_i = dot + MAXI(1, (int)lroundf(1.f * sc));
    RECT box = {p.x - half_i, p.y - half_i, p.x + half_i + 1, p.y + half_i + 1};
    ui_handle_draw(s, box, (float)half_i + 0.5f, 1.5f * sc, 0xFFFFFF, ACCENT, O[OV_DC] != 0);
}

bool ov_radius_hit(POINT p)
{
    POINT center;
    int dot;
    if (!radius_handle(&center, &dot)) return false;
    int d = dot + MAXI(1, (int)lroundf(1.5f * ov_scale()));
    int dx = p.x - center.x, dy = p.y - center.y;
    return dx >= -d && dx <= d && dy >= -d && dy <= d;
}

void ov_radius_drag(OvAnno *a, int dx)
{
    RECT r = rect_corners(a->pt[0], a->pt[a->npt - 1]);
    int limit = max_radius(r);
    const OvAnno *orig = (const OvAnno *)(O + OV_ORIG);
    a->radius = CLAMPI(MINI(orig->radius, limit) - dx, 0, limit);
}

/* Half-width of one horizontal slice through the rounded box. */
static float round_extent(float half_w, float edge_y, float radius)
{
    if (edge_y < 0.f || half_w <= 0.f) return 0.f;
    if (edge_y >= radius) return half_w;
    float arc = edge_y * (2.f * radius - edge_y);
    return half_w - radius + _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(arc)));
}

static uint32_t multiply_pixel(uint32_t pixel, uint32_t color)
{
    uint32_t r = ((pixel >> 16 & 255) * (color >> 16 & 255) + 127) / 255;
    uint32_t g = ((pixel >> 8 & 255) * (color >> 8 & 255) + 127) / 255;
    uint32_t b = ((pixel & 255) * (color & 255) + 127) / 255;
    return (r << 16) | (g << 8) | b;
}

void ov_style_region(const OvAnno *a, const Surf *s)
{
    RECT r = rect_corners(a->pt[0], a->pt[a->npt - 1]);
    RECT clip = rect_isect(r, s->clip);
    if (rect_empty(&clip)) return;
    int width = r.right - r.left;
    float half_w = width * .5f, cx = r.left + half_w;
    int radius = MINI(a->radius, max_radius(r));
    bool highlight = a->tool == T_HIGHLIGHT;
    bool outline = !highlight && a->fill != SHAPE_SOLID;
    /* Mix the ink with white before multiplying, preserving dark lettering. */
    uint32_t ink = ((a->color & 0xFEFEFEu) >> 1) + 0x808080u;
    for (int y = clip.top; y < clip.bottom; ++y) {
        float outer[4], inner[4], wide = 0, solid = half_w, hole = half_w, hole_edge = 0;
        for (int i = 0; i < 4; ++i) {
            float sy = y + (i + .5f) * .25f;
            float edge = MINI(sy - r.top, r.bottom - sy);
            outer[i] = round_extent(half_w, edge, radius);
            inner[i] = outline ? round_extent(half_w - a->size, edge - a->size,
                                               MAXI(0, radius - a->size)) : 0.f;
            wide = MAXI(wide, outer[i]);
            solid = MINI(solid, outer[i]);
            hole = MINI(hole, inner[i]);
            hole_edge = MAXI(hole_edge, inner[i]);
        }
        int end = MINI(clip.right, floor_int(cx + wide) + 1);
        int skip = floor_int(cx + hole);
        int ink_end = MINI(end, floor_int(cx + solid));
        for (int x = MAXI(clip.left, floor_int(cx - wide)); x < end; ++x) {
            if (x >= cx - hole && x < skip) { x = skip - 1; continue; }
            uint32_t *dst = surf_at(s, x, y);
            if (highlight && x >= cx - solid && x < ink_end) {
                /* The fully covered span only needs the channel multiply. */
                for (; x < ink_end; ++x, ++dst)
                    *dst = 0xFF000000u | multiply_pixel(*dst, ink);
                --x;
                continue;
            }
            uint32_t c = highlight ? multiply_pixel(*dst, ink) :
                         a->fill == SHAPE_GRADIENT ? ov_gradient_color(x - r.left, width) : a->color;
            float left = x - cx;
            if (left >= -solid && left + 1.f <= solid &&
                (!outline || hole_edge == 0.f || left >= hole_edge || left + 1.f <= -hole_edge)) {
                *dst = 0xFF000000u | c;
            } else {
                float coverage = 0.f;
                for (int i = 0; i < 4; ++i)
                    coverage += pixel_overlap(left, outer[i]) - pixel_overlap(left, inner[i]);
                int alpha = (int)(coverage * 63.75f + .5f);
                if (alpha) d_fill_alpha(s, (RECT){x, y, x+1, y+1}, c, alpha);
            }
        }
    }
}

static bool in_round_box(RECT r, int radius, POINT p, int expand)
{
    r = rect_inflate(r, expand);
    if (!rect_has(&r, p.x, p.y)) return false;
    if (!radius) return true;
    float rad = CLAMPI(radius + expand, 0, max_radius(r));
    float x = p.x + .5f, y = p.y + .5f;
    float dx = MAXI(0.f, MAXI(r.left + rad - x, x - (r.right - rad)));
    float dy = MAXI(0.f, MAXI(r.top + rad - y, y - (r.bottom - rad)));
    return dx*dx + dy*dy <= rad*rad;
}

bool ov_style_hit(const OvAnno *a, POINT p, int margin)
{
    if (a->npt < 2) return false;
    RECT r = rect_corners(a->pt[0], a->pt[a->npt - 1]);
    if (a->tool == T_RECT || a->tool == T_HIGHLIGHT) {
        int rad = MINI(a->radius, max_radius(r));
        if (!in_round_box(r, rad, p, margin)) return false;
        return a->tool == T_HIGHLIGHT || a->fill == SHAPE_SOLID ||
               !in_round_box(r, rad, p, -a->size - margin);
    }
    RECT outer = rect_inflate(r, margin);
    if (!rect_has(&outer, p.x, p.y)) return false;
    float rx = (r.right - r.left)*.5f + margin, ry = (r.bottom - r.top)*.5f + margin;
    float dx = (p.x + .5f - (r.left + r.right)*.5f) / rx;
    float dy = (p.y + .5f - (r.top + r.bottom)*.5f) / ry;
    return dx*dx + dy*dy <= 1.f;
}

/* ---- Wheel size focus preview (premultiplied-safe pure C rasterizer for PASS_TOP & GDI) ---- */

static inline void pm_blend(uint32_t *dst, uint32_t rgb, int a)
{
    if (a <= 0) return;
    if (a >= 255) {
        *dst = 0xFF000000u | (rgb & 0xFFFFFFu);
        return;
    }
    uint32_t sr = (rgb >> 16) & 255u, sg = (rgb >> 8) & 255u, sb = rgb & 255u;
    uint32_t d = *dst, da = d >> 24, dr = (d >> 16) & 255u, dg = (d >> 8) & 255u, db = d & 255u;
    uint32_t ia = (uint32_t)(255 - a);
    uint32_t oa = (uint32_t)a + (da * ia + 127u) / 255u;
    uint32_t or_ = (sr * (uint32_t)a + dr * ia + 127u) / 255u;
    uint32_t og = (sg * (uint32_t)a + dg * ia + 127u) / 255u;
    uint32_t ob = (sb * (uint32_t)a + db * ia + 127u) / 255u;
    *dst = (oa << 24) | (or_ << 16) | (og << 8) | ob;
}

static void pm_disc(const Surf *s, float cx, float cy, float r, uint32_t rgb, int alpha)
{
    int x0 = MAXI(s->clip.left, floor_int(cx - r - 1.f));
    int y0 = MAXI(s->clip.top, floor_int(cy - r - 1.f));
    int x1 = MINI(s->clip.right, ceil_int(cx + r + 1.f));
    int y1 = MINI(s->clip.bottom, ceil_int(cy + r + 1.f));
    for (int y = y0; y < y1; ++y) {
        float dy = y + .5f - cy;
        uint32_t *row = surf_at(s, x0, y);
        for (int x = x0; x < x1; ++x, ++row) {
            float dx = x + .5f - cx;
            float cov = CLAMPI(r + .5f - fast_sqrt(dx * dx + dy * dy), 0.f, 1.f);
            if (cov > 0.f) pm_blend(row, rgb, (int)(cov * alpha + .5f));
        }
    }
}

static void pm_ring(const Surf *s, float cx, float cy, float r_in, float r_out, uint32_t rgb, int alpha,
                    bool grad, float gx0, float gw)
{
    int x0 = MAXI(s->clip.left, floor_int(cx - r_out - 1.f));
    int y0 = MAXI(s->clip.top, floor_int(cy - r_out - 1.f));
    int x1 = MINI(s->clip.right, ceil_int(cx + r_out + 1.f));
    int y1 = MINI(s->clip.bottom, ceil_int(cy + r_out + 1.f));
    int wgrad = MAXI(1, (int)lroundf(gw));
    for (int y = y0; y < y1; ++y) {
        float dy = y + .5f - cy;
        uint32_t *row = surf_at(s, x0, y);
        for (int x = x0; x < x1; ++x, ++row) {
            float dx = x + .5f - cx;
            float d = fast_sqrt(dx * dx + dy * dy);
            float cov = CLAMPI(r_out + .5f - d, 0.f, 1.f) - (r_in > 0.f ? CLAMPI(r_in + .5f - d, 0.f, 1.f) : 0.f);
            if (cov > 0.f) {
                uint32_t c = grad ? ov_gradient_color(CLAMPI((int)lroundf((float)x - gx0), 0, wgrad - 1), wgrad) : rgb;
                pm_blend(row, c, (int)(cov * alpha + .5f));
            }
        }
    }
}

static void pm_line(const Surf *s, float ax, float ay, float bx, float by, float half_w, uint32_t rgb, int alpha,
                    bool grad, float gx0, float gw)
{
    float vx = bx - ax, vy = by - ay, len2 = vx * vx + vy * vy;
    int x0 = MAXI(s->clip.left, floor_int(MINI(ax, bx) - half_w - 1.f));
    int y0 = MAXI(s->clip.top, floor_int(MINI(ay, by) - half_w - 1.f));
    int x1 = MINI(s->clip.right, ceil_int(MAXI(ax, bx) + half_w + 1.f));
    int y1 = MINI(s->clip.bottom, ceil_int(MAXI(ay, by) + half_w + 1.f));
    int wgrad = MAXI(1, (int)lroundf(gw));
    for (int y = y0; y < y1; ++y) {
        float py = y + .5f;
        uint32_t *row = surf_at(s, x0, y);
        for (int x = x0; x < x1; ++x, ++row) {
            float px = x + .5f;
            float t = len2 > 0.f ? CLAMPI(((px - ax) * vx + (py - ay) * vy) / len2, 0.f, 1.f) : 0.f;
            float dx = ax + t * vx - px, dy = ay + t * vy - py;
            float cov = CLAMPI(half_w + .5f - fast_sqrt(dx * dx + dy * dy), 0.f, 1.f);
            if (cov > 0.f) {
                uint32_t c = grad ? ov_gradient_color(CLAMPI((int)lroundf((float)x - gx0), 0, wgrad - 1), wgrad) : rgb;
                pm_blend(row, c, (int)(cov * alpha + .5f));
            }
        }
    }
}

static void pm_tri(const Surf *s, float ax, float ay, float bx, float by, float cx, float cy,
                   uint32_t rgb, int alpha, bool grad, float gx0, float gw)
{
    if ((bx - ax) * (cy - ay) - (by - ay) * (cx - ax) < 0.f) {
        float tx = bx, ty = by;
        bx = cx; by = cy; cx = tx; cy = ty;
    }
    int x0 = MAXI(s->clip.left, floor_int(MINI(ax, MINI(bx, cx))));
    int y0 = MAXI(s->clip.top, floor_int(MINI(ay, MINI(by, cy))));
    int x1 = MINI(s->clip.right, ceil_int(MAXI(ax, MAXI(bx, cx))) + 1);
    int y1 = MINI(s->clip.bottom, ceil_int(MAXI(ay, MAXI(by, cy))) + 1);
    int wgrad = MAXI(1, (int)lroundf(gw));
    for (int y = y0; y < y1; ++y) {
        uint32_t *row = surf_at(s, x0, y);
        for (int x = x0; x < x1; ++x, ++row) {
            int hits = 0;
            for (int sy = 0; sy < 4; ++sy) {
                float py = (float)y + (sy + .5f) * .25f;
                for (int sx = 0; sx < 4; ++sx) {
                    float px = (float)x + (sx + .5f) * .25f;
                    if ((bx - ax) * (py - ay) - (by - ay) * (px - ax) >= 0.f &&
                        (cx - bx) * (py - by) - (cy - by) * (px - bx) >= 0.f &&
                        (ax - cx) * (py - cy) - (ay - cy) * (px - cx) >= 0.f)
                        hits++;
                }
            }
            if (hits) {
                uint32_t c = grad ? ov_gradient_color(CLAMPI((int)lroundf((float)x - gx0), 0, wgrad - 1), wgrad) : rgb;
                pm_blend(row, c, (hits * alpha + 8) / 16);
            }
        }
    }
}

static void pm_round_box(const Surf *s, RECT r, float rad, float ring, uint32_t rgb, int alpha)
{
    float l = (float)r.left, t = (float)r.top, ri = (float)r.right, b = (float)r.bottom;
    float cx = (l + ri) * .5f, cy = (t + b) * .5f, hw = (ri - l) * .5f, hh = (b - t) * .5f;
    rad = CLAMPI(rad, 0.f, MINI(hw, hh));
    int x0 = MAXI(s->clip.left, r.left - 1), y0 = MAXI(s->clip.top, r.top - 1);
    int x1 = MINI(s->clip.right, r.right + 1), y1 = MINI(s->clip.bottom, r.bottom + 1);
    for (int y = y0; y < y1; ++y) {
        float qy = fabsf(y + .5f - cy) - (hh - rad);
        uint32_t *row = surf_at(s, x0, y);
        for (int x = x0; x < x1; ++x, ++row) {
            float qx = fabsf(x + .5f - cx) - (hw - rad), d;
            if (qx <= 0.f && qy <= 0.f) d = MAXI(qx, qy) - rad;
            else {
                float u = MAXI(qx, 0.f), v = MAXI(qy, 0.f);
                d = fast_sqrt(u * u + v * v) - rad;
            }
            float cov = CLAMPI(.5f - d, 0.f, 1.f);
            if (ring > 0.f) cov -= CLAMPI(.5f - d - ring, 0.f, 1.f);
            if (cov > 0.f) pm_blend(row, rgb, (int)(cov * alpha + .5f));
        }
    }
}

static void pm_rect(const Surf *s, RECT r, uint32_t rgb, int alpha)
{
    RECT cl = rect_isect(r, s->clip);
    for (int y = cl.top; y < cl.bottom; ++y) {
        uint32_t *row = surf_at(s, cl.left, y);
        for (int x = cl.left; x < cl.right; ++x, ++row)
            pm_blend(row, rgb, alpha);
    }
}

static void pm_digit(const Surf *s, int x0, int y0, int ps, int d, uint32_t rgb, int alpha)
{
    static const uint16_t kGlyph[10] = {075557, 026227, 071747, 071717, 055711, 074717, 074757, 071122, 075757, 075717};
    uint16_t bits = kGlyph[CLAMPI(d, 0, 9)];
    for (int r = 0; r < 5; ++r)
        for (int c = 0; c < 3; ++c)
            if (bits & (1u << (14 - (r * 3 + c))))
                pm_rect(s, (RECT){x0 + c * ps, y0 + r * ps, x0 + (c + 1) * ps, y0 + (r + 1) * ps}, rgb, alpha);
}

typedef struct {
    int tool, px, sz, style, ps;
    int px0, py0;
    float sc, cx, cy;
    uint32_t color;
    bool blur, dashed, grad, solid;
    RECT shape, badge, total;
} PreviewGeom;

static void preview_geom(PreviewGeom *g)
{
    g->tool = get_int(OV_TOOL);
    g->px = ov_style_tool_px(g->tool);
    g->sz = ov_style_prop_size();
    g->style = fill_style();
    g->sc = ov_scale();
    g->ps = MAXI(1, (int)lroundf(g->sc));
    g->px0 = preview_pt.x;
    g->py0 = preview_pt.y;
    g->cx = g->px0 + .5f;
    g->cy = g->py0 + .5f;
    g->color = current_color();
    g->blur = g->tool == T_MOSAIC && g->style == MOSAIC_BLUR;
    g->dashed = g->tool == T_ARROW && (g->style & STROKE_DASHED) != 0;
    g->grad = ((g->tool == T_ARROW || g->tool == T_LINE) && (g->style & STROKE_GRADIENT) != 0) ||
              ((g->tool == T_RECT || g->tool == T_ELLIPSE) && g->style == SHAPE_GRADIENT);
    g->solid = (g->tool == T_RECT || g->tool == T_ELLIPSE) && g->style == SHAPE_SOLID;

    if (g->tool == T_PEN || g->tool == T_MARKER || g->tool == T_NUMBER) {
        float r = g->tool == T_NUMBER ? (float)g->px : MAXI(.5f, g->px * .5f);
        int e = ceil_int(r + 2.5f);
        g->shape = (RECT){g->px0 - e, g->py0 - e, g->px0 + e + 1, g->py0 + e + 1};
    } else if (g->tool == T_LINE) {
        float r = MAXI(.5f, g->px * .5f), hl = MAXI(14.f * g->sc, g->px * 1.25f);
        int hw = ceil_int(hl + r + 2.5f), hh = ceil_int(r + 2.5f);
        g->shape = (RECT){g->px0 - hw, g->py0 - hh, g->px0 + hw + 1, g->py0 + hh + 1};
    } else if (g->tool == T_ARROW) {
        int hk = (g->style & STROKE_HEAD_MASK) >> STROKE_HEAD_SHIFT;
        float r = MAXI(.5f, g->px * .5f), head = (3.f * g->px + 8.f) * (hk == ARROW_HEAD_BARBED ? 1.12f : 1.f);
        float shaft = MAXI(20.f * g->sc, head * .7f), hr = head * .55f;
        int hw = ceil_int((shaft + head) * .5f + head * .3f + r + 2.5f);
        int hh = ceil_int(MAXI(hr, r) + 2.5f);
        g->shape = (RECT){g->px0 - hw, g->py0 - hh, g->px0 + hw + 1, g->py0 + hh + 1};
    } else if (g->tool == T_RECT || g->tool == T_ELLIPSE) {
        float half = MAXI(14.f * g->sc, g->px + 6.f * g->sc);
        int e = ceil_int(half + 2.5f);
        g->shape = (RECT){g->px0 - e, g->py0 - e, g->px0 + e + 1, g->py0 + e + 1};
    } else if (g->tool == T_MOSAIC) {
        if (g->blur) {
            float r = MAXI(10.f * g->sc, g->px * .85f);
            int e = ceil_int(r + 2.5f);
            g->shape = (RECT){g->px0 - e, g->py0 - e, g->px0 + e + 1, g->py0 + e + 1};
        } else {
            g->shape = (RECT){g->px0 - g->px - 1, g->py0 - g->px - 1, g->px0 + g->px + 2, g->py0 + g->px + 2};
        }
    } else {
        float hh = MAXI(5.f, g->px * .5f), lw = MAXI(1.f, g->sc);
        int ex = ceil_int(4.f * g->sc + lw + 2.5f), ey = ceil_int(hh + lw + 2.5f);
        g->shape = (RECT){g->px0 - ex, g->py0 - ey, g->px0 + ex + 1, g->py0 + ey + 1};
    }

    int digits = g->sz >= 100 ? 3 : g->sz >= 10 ? 2 : 1;
    int tw = digits * 3 * g->ps + (digits - 1) * g->ps, th = 5 * g->ps;
    int bw = tw + 8 * g->ps, bh = th + 4 * g->ps;
    int gap = MAXI(3, (int)lroundf(4.f * g->sc));
    int bt = g->shape.bottom + gap;
    int vh = get_int(OV_SHOT + SHOT_VH);
    if (bt + bh + 2 > vh && g->shape.top - gap - bh >= 0)
        bt = g->shape.top - gap - bh;
    int bl = g->px0 - bw / 2;
    g->badge = (RECT){bl, bt, bl + bw, bt + bh};
    UnionRect(&g->total, &g->shape, &g->badge);
    InflateRect(&g->total, 2, 2);
}

void ov_preview_bounds(RECT *out)
{
    RECT r = {0};
    if (preview_on) {
        PreviewGeom g;
        preview_geom(&g);
        r = g.total;
    }
    if (qm_active && qm_valid && !rect_empty(&qm_rc)) {
        int pad = ceil_int(3.f * ov_scale()) + 2;
        RECT qr = rect_inflate(qm_rc, pad);
        r = rect_empty(&r) ? qr : rect_union(r, qr);
    }
    *out = r;
}

void ov_preview_draw(const Surf *s)
{
    if (qm_active && qm_valid && !rect_empty(&qm_rc)) {
        float sc = ov_scale();
        int pad = ceil_int(3.f * sc) + 2;
        RECT qr = rect_inflate(qm_rc, pad);
        RECT ov = rect_isect(qr, s->clip);
        if (!rect_empty(&ov)) {
            uint32_t accent = ui_pal[P_RING];
            pm_rect(s, qm_rc, accent, 28);
            pm_round_box(s, rect_inflate(qm_rc, 1), 2.f * sc, MAXI(1.5f, 1.8f * sc), accent, 235);
            d_dash_frame(s, qm_rc, 0xFFFFFFu, 0x0F172Au, MAXI(4, (int)lroundf(4.f * sc)));
        }
    }
    if (!preview_on) return;
    PreviewGeom g;
    preview_geom(&g);
    RECT ov = rect_isect(g.total, s->clip);
    if (rect_empty(&ov)) return;

    int luma = (int)(((g.color >> 16) & 255u) * 3u + ((g.color >> 8) & 255u) * 6u + (g.color & 255u));
    uint32_t contrast = luma > 1275 ? 0x000000 : 0xFFFFFF;

    switch (g.tool) {
    case T_PEN: {
        float r = MAXI(.5f, g.px * .5f);
        pm_disc(s, g.cx, g.cy, r, g.color, 255);
        pm_ring(s, g.cx, g.cy, r, r + 1.f, 0x000000, 150, false, 0.f, 0.f);
        pm_ring(s, g.cx, g.cy, r + 1.f, r + 2.f, 0xFFFFFF, 210, false, 0.f, 0.f);
        break;
    }
    case T_MARKER: {
        float r = MAXI(1.f, g.px * .5f);
        pm_disc(s, g.cx, g.cy, r, g.color, 145);
        pm_ring(s, g.cx, g.cy, MAXI(0.f, r - 1.f), r, g.color, 225, false, 0.f, 0.f);
        pm_ring(s, g.cx, g.cy, r, r + 1.2f, 0xFFFFFF, 175, false, 0.f, 0.f);
        break;
    }
    case T_LINE: {
        float r = MAXI(.5f, g.px * .5f), hl = MAXI(14.f * g.sc, g.px * 1.25f);
        float x0 = g.cx - hl, x1 = g.cx + hl;
        if (g.px <= 3)
            pm_line(s, x0, g.cy, x1, g.cy, r + 1.2f, g.grad ? 0x000000 : contrast, 130, false, 0.f, 0.f);
        pm_line(s, x0, g.cy, x1, g.cy, r, g.color, 255, g.grad, x0, x1 - x0);
        break;
    }
    case T_ARROW: {
        int hk = (g.style & STROKE_HEAD_MASK) >> STROKE_HEAD_SHIFT;
        float r = MAXI(.5f, g.px * .5f), head = (3.f * g.px + 8.f) * (hk == ARROW_HEAD_BARBED ? 1.12f : 1.f);
        float shaft = MAXI(20.f * g.sc, head * .7f), tot = shaft + head;
        float x0 = g.cx - tot * .5f, tip = g.cx + tot * .5f, base = tip - head, hr = head * .5f;
        if (hk == ARROW_HEAD_TAPERED) {
            float notch = tip - head * .78f, nhr = CLAMPI(hr * .32f, 1.5f, hr * .45f);
            pm_tri(s, x0, g.cy, notch, g.cy - nhr, notch, g.cy + nhr, g.color, 255, g.grad, x0, tot);
            pm_tri(s, tip, g.cy, base, g.cy - hr, notch, g.cy - nhr, g.color, 255, g.grad, x0, tot);
            pm_tri(s, tip, g.cy, notch, g.cy - nhr, notch, g.cy + nhr, g.color, 255, g.grad, x0, tot);
            pm_tri(s, tip, g.cy, notch, g.cy + nhr, base, g.cy + hr, g.color, 255, g.grad, x0, tot);
            break;
        }
        if (hk == ARROW_HEAD_TAPERED_HOLLOW) {
            float ow = CLAMPI(g.px * 0.34f + 0.3f, 0.9f, hr * 0.25f);
            float notch = tip - head * .78f, nhr = CLAMPI(hr * .32f, 1.5f, hr * .45f);
            pm_line(s, x0, g.cy, notch, g.cy - nhr, ow, g.color, 255, g.grad, x0, tot);
            pm_line(s, notch, g.cy - nhr, base, g.cy - hr, ow, g.color, 255, g.grad, x0, tot);
            pm_line(s, base, g.cy - hr, tip, g.cy, ow, g.color, 255, g.grad, x0, tot);
            pm_line(s, x0, g.cy, notch, g.cy + nhr, ow, g.color, 255, g.grad, x0, tot);
            pm_line(s, notch, g.cy + nhr, base, g.cy + hr, ow, g.color, 255, g.grad, x0, tot);
            pm_line(s, base, g.cy + hr, tip, g.cy, ow, g.color, 255, g.grad, x0, tot);
            break;
        }
        float shaft_s = x0, shaft_e = base + 2.f;
        if (hk == ARROW_HEAD_OPEN) shaft_e = tip;
        else if (hk == ARROW_HEAD_BARBED) shaft_e = tip - head * .70f;
        else if (hk == ARROW_HEAD_HOLLOW) shaft_e = MAXI(x0, base - r);
        else if (hk == ARROW_HEAD_DOUBLE) {
            float dh = MINI(head * .78f, tot * .32f);
            shaft_s = x0 + dh - 2.f;
            shaft_e = tip - dh + 2.f;
            float dhr = dh * .5f;
            pm_tri(s, x0, g.cy, x0 + dh, g.cy + dhr, x0 + dh, g.cy - dhr, g.color, 255, g.grad, x0, tot);
            pm_tri(s, tip, g.cy, tip - dh, g.cy + dhr, tip - dh, g.cy - dhr, g.color, 255, g.grad, x0, tot);
        } else if (hk == ARROW_HEAD_DOT) {
            float dr = MAXI(g.px * 1.15f, r + 2.5f);
            pm_disc(s, x0 + dr * .4f, g.cy, dr, g.grad ? ov_gradient_color(0, 10001) : g.color, 255);
            shaft_s = x0 + dr * .4f;
        }
        if (shaft_e > shaft_s) {
            if (g.dashed) {
                float seg = MAXI(2.f, (shaft_e - shaft_s) * .42f);
                pm_line(s, shaft_s, g.cy, shaft_s + seg, g.cy, r, g.color, 255, g.grad, x0, tot);
                if (shaft_e - (shaft_s + seg * 1.45f) > 1.f)
                    pm_line(s, shaft_s + seg * 1.45f, g.cy, shaft_e, g.cy, r, g.color, 255, g.grad, x0, tot);
            } else {
                pm_line(s, shaft_s, g.cy, shaft_e, g.cy, r, g.color, 255, g.grad, x0, tot);
            }
        }
        if (hk == ARROW_HEAD_BARBED) {
            float notch = tip - head * .70f;
            pm_tri(s, tip, g.cy, base, g.cy - hr, notch, g.cy, g.color, 255, g.grad, x0, tot);
            pm_tri(s, tip, g.cy, notch, g.cy, base, g.cy + hr, g.color, 255, g.grad, x0, tot);
        } else if (hk == ARROW_HEAD_HOLLOW) {
            float ow = CLAMPI(g.px * 0.42f, 0.8f, head * 0.12f);
            pm_line(s, base, g.cy - hr, base, g.cy + hr, ow, g.color, 255, g.grad, x0, tot);
            pm_line(s, base, g.cy - hr, tip, g.cy, ow, g.color, 255, g.grad, x0, tot);
            pm_line(s, base, g.cy + hr, tip, g.cy, ow, g.color, 255, g.grad, x0, tot);
        } else if (hk == ARROW_HEAD_OPEN) {
            pm_line(s, base, g.cy - hr, tip, g.cy, r, g.color, 255, g.grad, x0, tot);
            pm_line(s, base, g.cy + hr, tip, g.cy, r, g.color, 255, g.grad, x0, tot);
        } else if (hk != ARROW_HEAD_DOUBLE) {
            pm_tri(s, tip, g.cy, base, g.cy + hr, base, g.cy - hr, g.color, 255, g.grad, x0, tot);
        }
        break;
    }
    case T_RECT: {
        int half = MAXI(14, (int)lroundf(MAXI(14.f * g.sc, g.px + 6.f * g.sc)));
        RECT box = {g.px0 - half, g.py0 - half, g.px0 + half + 1, g.py0 + half + 1};
        int bw = box.right - box.left;
        if (g.grad) {
            for (int x = MAXI(box.left, s->clip.left); x < MINI(box.right, s->clip.right); ++x) {
                uint32_t col = ov_gradient_color(x - box.left, bw);
                if (x < box.left + g.px || x >= box.right - g.px || 2 * g.px >= box.bottom - box.top) {
                    pm_rect(s, (RECT){x, box.top, x + 1, box.bottom}, col, 255);
                } else {
                    pm_rect(s, (RECT){x, box.top, x + 1, box.top + g.px}, col, 255);
                    pm_rect(s, (RECT){x, box.bottom - g.px, x + 1, box.bottom}, col, 255);
                }
            }
        } else if (g.solid) {
            pm_rect(s, box, g.color, 255);
        } else {
            int t = MINI(g.px, half);
            pm_rect(s, (RECT){box.left, box.top, box.right, box.top + t}, g.color, 255);
            pm_rect(s, (RECT){box.left, box.bottom - t, box.right, box.bottom}, g.color, 255);
            pm_rect(s, (RECT){box.left, box.top + t, box.left + t, box.bottom - t}, g.color, 255);
            pm_rect(s, (RECT){box.right - t, box.top + t, box.right, box.bottom - t}, g.color, 255);
        }
        break;
    }
    case T_ELLIPSE: {
        float outer = MAXI(14.f * g.sc, g.px + 6.f * g.sc);
        float inner = g.solid ? 0.f : MAXI(0.f, outer - g.px);
        pm_ring(s, g.cx, g.cy, inner, outer, g.color, 255, g.grad, g.cx - outer, outer * 2.f);
        break;
    }
    case T_MOSAIC:
        if (g.style == MOSAIC_BRUSH) {
            float r = g.px * .5f;
            pm_ring(s, g.cx, g.cy, MAXI(0.f, r - 1.f), r, 0x1C1C1E, 220, false, 0.f, 0.f);
            pm_ring(s, g.cx, g.cy, r, r + 1.f, 0xFFFFFF, 220, false, 0.f, 0.f);
        } else if (g.blur) {
            float r = MAXI(10.f * g.sc, g.px * .85f);
            for (int i = 4; i >= 1; --i)
                pm_disc(s, g.cx, g.cy, r * i * .25f, 0xD8D8DE, 45);
            pm_ring(s, g.cx, g.cy, r, r + 1.f, 0xFFFFFF, 190, false, 0.f, 0.f);
        } else {
            int d = g.px;
            pm_rect(s, (RECT){g.px0 - d, g.py0 - d, g.px0, g.py0}, 0xE5E5EA, 215);
            pm_rect(s, (RECT){g.px0, g.py0 - d, g.px0 + d, g.py0}, 0x6E6E73, 215);
            pm_rect(s, (RECT){g.px0 - d, g.py0, g.px0, g.py0 + d}, 0x6E6E73, 215);
            pm_rect(s, (RECT){g.px0, g.py0, g.px0 + d, g.py0 + d}, 0xE5E5EA, 215);
            pm_rect(s, (RECT){g.px0 - d - 1, g.py0 - d - 1, g.px0 + d + 1, g.py0 - d}, 0x1C1C1E, 180);
            pm_rect(s, (RECT){g.px0 - d - 1, g.py0 + d, g.px0 + d + 1, g.py0 + d + 1}, 0x1C1C1E, 180);
            pm_rect(s, (RECT){g.px0 - d - 1, g.py0 - d, g.px0 - d, g.py0 + d}, 0x1C1C1E, 180);
            pm_rect(s, (RECT){g.px0 + d, g.py0 - d, g.px0 + d + 1, g.py0 + d}, 0x1C1C1E, 180);
        }
        break;
    case T_NUMBER: {
        float r = (float)g.px;
        pm_disc(s, g.cx, g.cy, r, g.color, 255);
        pm_ring(s, g.cx, g.cy, r, r + 1.2f, 0xFFFFFF, 210, false, 0.f, 0.f);
        int ds = MAXI(1, (int)lroundf(r * .14f));
        pm_digit(s, g.px0 - (3 * ds) / 2, g.py0 - (5 * ds) / 2, ds, 1, contrast, 255);
        break;
    }
    case T_TEXT: {
        float hh = MAXI(5.f, g.px * .5f), serif = 4.f * g.sc, lw = MAXI(1.f, g.sc);
        pm_line(s, g.cx, g.cy - hh, g.cx, g.cy + hh, lw + 1.f, contrast, 170, false, 0.f, 0.f);
        pm_line(s, g.cx - serif, g.cy - hh, g.cx + serif, g.cy - hh, lw + .8f, contrast, 170, false, 0.f, 0.f);
        pm_line(s, g.cx - serif, g.cy + hh, g.cx + serif, g.cy + hh, lw + .8f, contrast, 170, false, 0.f, 0.f);
        pm_line(s, g.cx, g.cy - hh, g.cx, g.cy + hh, lw, g.color, 255, false, 0.f, 0.f);
        pm_line(s, g.cx - serif, g.cy - hh, g.cx + serif, g.cy - hh, lw * .85f, g.color, 255, false, 0.f, 0.f);
        pm_line(s, g.cx - serif, g.cy + hh, g.cx + serif, g.cy + hh, lw * .85f, g.color, 255, false, 0.f, 0.f);
        break;
    }
    }

    float rad = (g.badge.bottom - g.badge.top) * .45f;
    pm_round_box(s, g.badge, rad, 0.f, 0x0F172A, 235);
    pm_round_box(s, g.badge, rad, 1.f, 0x334155, 255);
    int digits = g.sz >= 100 ? 3 : g.sz >= 10 ? 2 : 1;
    int tx = g.badge.left + 4 * g.ps, ty = g.badge.top + 2 * g.ps;
    if (digits == 3) {
        pm_digit(s, tx, ty, g.ps, g.sz / 100, 0xFFFFFF, 255);
        tx += 4 * g.ps;
    }
    if (digits >= 2) {
        pm_digit(s, tx, ty, g.ps, (g.sz / 10) % 10, 0xFFFFFF, 255);
        tx += 4 * g.ps;
    }
    pm_digit(s, tx, ty, g.ps, g.sz % 10, 0xFFFFFF, 255);
}
