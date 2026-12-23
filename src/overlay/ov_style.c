/* Fill styles and drawing colors. Capture, rendering and undo still use the
 * overlay's annotations; screen sampling reads the frozen shot, never the UI. */
#include "overlay/ov_internal.h"
#include "overlay/ov_cursor.h"
#include "overlay/ov_more.h"
#include "capture/shot.h"
#include "core/lang.h"
#include "ui/font_list.h"
#include <commdlg.h>
#include <math.h>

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
static WCHAR swatch_hex_tip[16];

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

static void sync_pen_cursor(void);

static bool is_marker_palette_tool(int tool)
{
    return tool == T_MARKER || tool == T_HIGHLIGHT;
}

static int active_draw_tool(void)
{
    int tool = ov_get_int(OV_TOOL);
    if (tool == T_SPOT && O[OV_HIGHLIGHT])
        return T_HIGHLIGHT;
    return tool;
}

static int active_color_tool(void)
{
    if (O[OV_TE_ON])
        return ov_number_te_active() ? T_NUMBER : T_TEXT;
    const OvAnno *a = ov_picked();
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

int ov_style_mosaic_mode(void)
{
    return mosaic_style;
}

uint32_t ov_style_custom_color(void)
{
    return custom_color & 0xFFFFFFu;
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
        col = (uint32_t)ov_get_int(OV_TE_COLOR) & 0xFFFFFFu;
    else {
        const OvAnno *a = ov_picked();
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
    ov_put_int(OV_COLOR_IDX, idx >= 0 && idx < 8 ? idx : 8);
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
        if (ov_get_int(OV_PICK) >= 0)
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
    if (!O[OV_ACTIVE] || ov_get_int(OV_PHASE) != PH_EDIT || ov_get_int(OV_TOOL) != T_PEN)
        return;
    POINT cur = ov_get_pt(OV_CUR);
    HCURSOR c = cursor_for(cur);
    if (c)
        SetCursor(c);
}

static void snapshot_style(AnnoStyle *out)
{
    const AnnoPrefs *pr = ov_style_prefs();
    int pal_n = CLAMPI(pr->palette_count, ANNO_PALETTE_MIN, ANNO_PALETTE_MAX);
    for (int i = 0; i < SZ_COUNT; ++i)
        out->size[i] = CLAMPI(tool_size[i], kSizeSpec[i].min, kSizeSpec[i].max);
    int match = -1;
    for (int i = 0; i < pal_n; ++i) {
        if ((pr->palette[i] & 0xFFFFFFu) == (shared_color & 0xFFFFFFu)) {
            match = i;
            break;
        }
    }
    out->color_idx = match;
    out->custom_color = (match < 0 ? shared_color : custom_color) & 0xFFFFFFu;
    out->fill = CLAMPI(ov_get_int(OV_FILL), 0, SHAPE_GRADIENT);
    out->stroke = ov_get_int(OV_STROKE);
    out->mosaic = CLAMPI(mosaic_style, 0, MOSAIC_BRUSH);
    out->marker = CLAMPI(ov_marker_mode(), MARKER_SMART, MARKER_AREA);
    out->highlight = O[OV_HIGHLIGHT] != 0;
    out->number_style = ov_number_style();
    out->text_style = text_style & TEXT_STYLE_MASK;
    out->number_text_color = ov_number_text_color_default();
    lstrcpynW(out->text_font, annot_font_name(text_font), COUNTOF(out->text_font));
    memcpy(out->tool_color, tool_color, sizeof out->tool_color);
    out->tool_color_set = tool_color_set;
    out->marker_color = marker_color & 0xFFFFFFu;
    out->last_tool = (last_tool >= T_RECT && last_tool <= T_LAST) ? last_tool : T_NONE;
}

void ov_style_load(const AnnoStyle *a)
{
    if (!a) return;
    const AnnoPrefs *pr = ov_style_prefs();
    for (int i = 0; i < SZ_COUNT; ++i)
        tool_size[i] = CLAMPI(a->size[i], kSizeSpec[i].min, kSizeSpec[i].max);
    mosaic_style = CLAMPI(a->mosaic, 0, MOSAIC_BRUSH);
    ov_marker_mode_load(a->marker);
    O[OV_HIGHLIGHT] = a->highlight ? 1 : 0;
    ov_put_int(OV_FILL, CLAMPI(a->fill, 0, SHAPE_GRADIENT));
    int head = (a->stroke & STROKE_HEAD_MASK) >> STROKE_HEAD_SHIFT;
    if (head < 0 || head >= ARROW_HEAD_COUNT) head = ARROW_HEAD_TRIANGLE;
    ov_put_int(OV_STROKE, (a->stroke & (STROKE_DASHED | STROKE_GRADIENT)) | (head << STROKE_HEAD_SHIFT));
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
    ov_put_int(OV_COLOR_IDX, ov_cidx);
    ov_number_style_load(a->number_style);
    text_style = a->text_style & TEXT_STYLE_MASK;
    ov_number_text_color_load(a->number_text_color);
    text_font = (uint16_t)(annot_font_intern(a->text_font) & AN_FONT_MASK);
    ++color_revision;
    memset(&saved_style, 0, sizeof saved_style);
    snapshot_style(&saved_style);
    style_loaded = true;
}

void ov_style_flush(void)
{
    AnnoStyle cur;
    if (style_loaded)
        cur = saved_style;
    else
        memset(&cur, 0, sizeof cur);
    snapshot_style(&cur);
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
    ov_marker_reset();
    ov_reedit_reset();
    if (!style_loaded) {
        const AnnoPrefs *pr = ov_style_prefs();
        mosaic_style = 0;
        ov_marker_mode_load(MARKER_SMART);
        O[OV_HIGHLIGHT] = 0;
        ov_put_int(OV_FILL, 0);
        ov_put_int(OV_STROKE, 0);
        ov_put_int(OV_COLOR_IDX, 0);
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

int ov_style_prop_size(void)
{
    if (O[OV_TE_ON]) {
        if (ov_number_te_active()) {
            const SizeSpec *sp = &kSizeSpec[SZ_NUMBER];
            return CLAMPI((int)lroundf((float)ov_number_te_radius() / ov_scale()), sp->min, sp->max);
        }
        const SizeSpec *sp = &kSizeSpec[SZ_TEXT];
        return CLAMPI((int)lroundf((float)ov_get_int(OV_TE_PX) / ov_scale()), sp->min, sp->max);
    }
    const OvAnno *a = ov_picked();
    if (a) {
        int cat = size_cat(a->tool);
        if (cat < 0) return 0;
        const SizeSpec *sp = &kSizeSpec[cat];
        if (a->tool == T_LENS) return CLAMPI(a->size, sp->min, sp->max);
        return CLAMPI((int)lroundf((float)a->size / ov_scale()), sp->min, sp->max);
    }
    int cat = size_cat(ov_get_int(OV_TOOL));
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
        if (px != ov_get_int(OV_TE_PX)) {
            ov_put_int(OV_TE_PX, px);
            DestroyCaret();
            text_caret_create();
            ov_put_int(OV_ACT_VER, ov_get_int(OV_ACT_VER) + 1);
        }
        return;
    }
    int tool = prop_tool();
    int cat = size_cat(tool);
    if (cat < 0) return;
    const SizeSpec *sp = &kSizeSpec[cat];
    int v = CLAMPI(val, sp->min, sp->max);
    tool_size[cat] = v;
    OvAnno *a = ov_picked();
    if (a && ov_get_int(OV_DRAG) == DR_NONE) {
        if (a->tool == T_MARKER && (a->fill == MARKER_AREA || a->fill == MARKER_TEXT)) {
            sync_pen_cursor();
            return;
        }
        int px = (tool == T_LENS) ? v : MAXI(1, (int)lroundf((float)v * s));
        if (px != a->size) {
            if (push_undo) {
                OvAnno old = {0};
                if (!anno_copy(&old, a) || !op_push(OP_EDIT, ov_get_int(OV_PICK), &old)) return;
            }
            a->size = px;
            ov_put_int(OV_ACT_VER, ov_get_int(OV_ACT_VER) + 1);
        }
    } else if (ov_get_int(OV_DRAG) == DR_DRAW && O[OV_HAS_ACT]) {
        OvAnno *act = (OvAnno *)(O + OV_ACT);
        act->size = ov_style_tool_px(act->tool);
        ov_put_int(OV_ACT_VER, ov_get_int(OV_ACT_VER) + 1);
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
    if (!O[OV_TE_ON] && ov_get_int(OV_DRAG) == DR_NONE) {
        POINT p = {screen.x - ov_get_int(OV_SHOT + SHOT_VX), screen.y - ov_get_int(OV_SHOT + SHOT_VY)};
        if (!tb_hit(p)) {
            int rmode = ov_reedit_mode();
            int cur_pick = ov_get_int(OV_PICK);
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
            const OvAnno *a = ov_picked();
            if (a && a->tool == T_MOSAIC && a->fill == MOSAIC_BLUR) return;
        }
    }
    ov_style_wheel(dir);
    POINT p = {screen.x - ov_get_int(OV_SHOT + SHOT_VX), screen.y - ov_get_int(OV_SHOT + SHOT_VY)};
    ov_preview_show_at(p);
}

bool ov_style_disabled(int id)
{
    return false;
}

static bool is_shape(const OvAnno *a) { return a && (a->tool == T_RECT || a->tool == T_ELLIPSE); }

int ov_style_fill_mode(void)
{
    const OvAnno *a = ov_picked();
    int tool = prop_tool();
    if (tool == T_ARROW) return a ? a->stroke : ov_get_int(OV_STROKE);
    if (tool == T_LINE) return (a ? a->stroke : ov_get_int(OV_STROKE)) & STROKE_GRADIENT;
    if (tool == T_MOSAIC) return a ? a->fill : mosaic_style;
    if (tool == T_MARKER) return ov_marker_active_mode();
    if (tool == T_NUMBER) return ov_number_active_style();
    return is_shape(a) ? a->fill : ov_get_int(OV_FILL);
}

void ov_style_begin(OvAnno *a)
{
    if (a->tool == T_ARROW) a->stroke = ov_get_int(OV_STROKE);
    if (a->tool == T_LINE) a->stroke = ov_get_int(OV_STROKE) & STROKE_GRADIENT;
    if (is_shape(a)) a->fill = ov_get_int(OV_FILL);
    if (a->tool == T_MOSAIC) a->fill = mosaic_style;
    if (a->tool == T_MARKER) {
        int mode = ov_marker_mode();
        a->fill = mode;
        if (mode == MARKER_AREA)
            a->radius = MAXI(1, (int)lroundf(4.f * ov_scale()));
    }
    if (a->tool == T_NUMBER) {
        a->num = (ov_number_next() & AN_NUM_MASK) | (((int)text_font & AN_FONT_MASK) << AN_FONT_SHIFT);
        a->radius = ov_number_card_default() ? NUM_BOX_CARD : 0;
    }
    if (a->tool == T_SPOT && O[OV_HIGHLIGHT]) {
        a->tool = T_HIGHLIGHT;
        a->radius = (int)lroundf(4.f * ov_scale());
    }
}

uint32_t ov_style_current_color(void)
{
    if (O[OV_TE_ON]) return (uint32_t)ov_get_int(OV_TE_COLOR) & 0xFFFFFFu;
    const OvAnno *a = ov_picked();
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
        ov_put_int(OV_TE_COLOR, (int)color);
        ov_put_int(OV_ACT_VER, ov_get_int(OV_ACT_VER) + 1);
    } else {
        OvAnno *a = ov_picked();
        if (a && a->tool != T_MOSAIC && (a->color & 0xFFFFFFu) != color) {
            OvAnno old = {0};
            if (anno_copy(&old, a) && op_push(OP_EDIT, ov_get_int(OV_PICK), &old)) {
                a->color = color;
                ov_put_int(OV_ACT_VER, ov_get_int(OV_ACT_VER) + 1);
            }
        }
    }
    int idx = ov_style_prop_color_idx();
    ov_put_int(OV_COLOR_IDX, idx >= 0 && idx < 8 ? idx : 8);
    sync_pen_cursor();
}

static void apply_color(uint32_t color)
{
    apply_color_rgb(color, true);
}

int ov_style_arrow_head(void)
{
    int st = ov_style_fill_mode();
    int h = (st & STROKE_HEAD_MASK) >> STROKE_HEAD_SHIFT;
    return (h >= 0 && h < ARROW_HEAD_COUNT) ? h : ARROW_HEAD_TRIANGLE;
}

void ov_style_set_arrow_head(int head)
{
    if (head < 0 || head >= ARROW_HEAD_COUNT)
        head = ARROW_HEAD_TRIANGLE;
    if (prop_tool() != T_ARROW)
        return;
    int fill = (ov_style_fill_mode() & ~STROKE_HEAD_MASK) | (head << STROKE_HEAD_SHIFT);
    OvAnno *a = ov_picked();
    if (a && a->stroke != fill) {
        OvAnno old = {0};
        if (!anno_copy(&old, a) || !op_push(OP_EDIT, ov_get_int(OV_PICK), &old))
            return;
        a->stroke = fill;
        ov_put_int(OV_ACT_VER, ov_get_int(OV_ACT_VER) + 1);
    }
    ov_put_int(OV_STROKE, (ov_get_int(OV_STROKE) & ~STROKE_HEAD_MASK) | (fill & STROKE_HEAD_MASK));
}

bool ov_style_choose_color(HWND hw, uint32_t init, uint32_t *out)
{
    HMODULE dll = LoadLibraryW(L"comdlg32.dll");
    if (!dll) return false;
    BOOL (WINAPI *choose)(LPCHOOSECOLORW) = (void *)GetProcAddress(dll, "ChooseColorW");
    CHOOSECOLORW cc = {0};
    cc.lStructSize = sizeof cc;
    cc.hwndOwner = hw ? hw : ov_get_hwnd(OV_HWND);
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
    if (id == B_BEAUTIFY) {
        ov_beautify_toggle();
        return true;
    }
    if (id == B_SPOT_MODE || id == B_HIGHLIGHT_MODE) {
        /* Choose the tool for the next drag, leaving existing regions in place. */
        pick_clear();
        ov_put_int(OV_TOOL, T_SPOT);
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
        if (ov_style_choose_color(ov_get_hwnd(OV_HWND), ov_style_current_color(), &chosen))
            apply_color(chosen);
        return true;
    }
    if (id == B_SAMPLE) {
        O[OV_STYLE_PICK] = !O[OV_STYLE_PICK];
        O[OV_STYLE_SKIP] = 0;
        ov_put_int(OV_HOVER, 0);
        ov_put_int(OV_TIP, 0);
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
            fill = ov_style_fill_mode() ^ mask;
        } else if (arrow) {
            if (tool != T_ARROW) return true;
            fill = (ov_style_fill_mode() & ~STROKE_DASHED) | (id == B_ARROW_DASHED ? STROKE_DASHED : 0);
        } else if (mosaic) {
            if (tool != T_MOSAIC) return true;
            fill = id - B_PIXELATE;
        } else {
            if (tool == T_NUMBER) {
                ov_number_set_style(id - B_FILL);
                ov_style_popup_sync();
                return true;
            }
            if (tool == T_MARKER) {
                ov_marker_set_mode(id - B_FILL);
                return true;
            }
            if (tool != T_RECT && tool != T_ELLIPSE) return true;
            fill = id - B_FILL;
        }
        OvAnno *a = ov_picked();
        if (a && mosaic && (a->fill == MOSAIC_BRUSH) != (fill == MOSAIC_BRUSH)) {
            pick_clear();
            ov_put_int(OV_TOOL, T_MOSAIC);
            a = NULL;
        }
        if (a && a->fill != fill) {
            OvAnno old = {0};
            if (!anno_copy(&old, a) || !op_push(OP_EDIT, ov_get_int(OV_PICK), &old)) return true;
            a->fill = fill;
            ov_put_int(OV_ACT_VER, ov_get_int(OV_ACT_VER) + 1);
            if (mosaic && !ov_get_int(OV_BLUR_STACK) && ov_blur_stack_needed()) canvas_rebuild();
        }
        if (gradient || arrow) ov_put_int(OV_STROKE, (ov_get_int(OV_STROKE) & ~mask) | (fill & mask));
        else if (mosaic) mosaic_style = fill;
        else ov_put_int(OV_FILL, fill);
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
    const OvAnno *a = ov_picked();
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
        ov_put_int(OV_ACT_VER, ov_get_int(OV_ACT_VER) + 1);
        return;
    }
    OvAnno *a = ov_picked();
    if (a && a->tool == T_TEXT) {
        int next_bits = (a->style ^ bit) & TEXT_STYLE_MASK;
        int next = (a->style & ~TEXT_STYLE_MASK) | next_bits;
        OvAnno old = {0};
        if (!anno_copy(&old, a) || !op_push(OP_EDIT, ov_get_int(OV_PICK), &old))
            return;
        a->style = next;
        text_style = next_bits;
        ov_put_int(OV_ACT_VER, ov_get_int(OV_ACT_VER) + 1);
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
    if (ov_get_int(OV_PHASE) != PH_EDIT || ov_get_int(OV_DRAG) != DR_NONE)
        return false;
    if (mods != MOD_CONTROL)
        return false;
    const OvAnno *a = ov_picked();
    bool editable = O[OV_TE_ON] != 0 ||
                    (a && (a->tool == T_TEXT || a->tool == T_NUMBER)) ||
                    (!a && (ov_get_int(OV_TOOL) == T_TEXT || ov_get_int(OV_TOOL) == T_NUMBER));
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
        return (uint16_t)(ov_get_u16(OV_TE_FONT) & AN_FONT_MASK);
    }
    const OvAnno *a = ov_picked();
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
        } else if ((ov_get_u16(OV_TE_FONT) & AN_FONT_MASK) != fid) {
            ov_put_u16(OV_TE_FONT, fid);
            DestroyCaret();
            text_caret_create();
            ov_put_int(OV_ACT_VER, ov_get_int(OV_ACT_VER) + 1);
        }
    } else {
        OvAnno *a = ov_picked();
        if (a && a->tool == T_TEXT) {
            int next = (a->style & TEXT_STYLE_MASK) | ((int)fid << AN_FONT_SHIFT);
            if (a->style != next) {
                OvAnno old = {0};
                if (anno_copy(&old, a) && op_push(OP_EDIT, ov_get_int(OV_PICK), &old)) {
                    a->style = next;
                    ov_put_int(OV_ACT_VER, ov_get_int(OV_ACT_VER) + 1);
                }
            }
        } else if (a && a->tool == T_NUMBER) {
            ov_number_set_font(fid);
        }
    }
    refresh();
    ov_style_popup_sync();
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
    uint32_t ch = (color_revision * 2654435761u) ^ (palette_revision * 2246822519u) ^ ov_style_current_color();
    ch ^= (uint32_t)(pal_n * 2 + (is_marker_palette_tool(ctool) ? 1 : 0)) * 0x517CC1B7u;
    ch ^= (uint32_t)(ov_number_active_style() + 1) * 0x45D9F3Bu;
    ch ^= (uint32_t)(ov_text_active_style() + 1) * 0x119DE1F3u;
    ch ^= (uint32_t)(ov_text_active_font() + 1u) * 0x9E3779B1u;
    ch ^= (uint32_t)(ov_number_active_text_color() + 2) * 0x27D4EB2Du;
    if (ov_more_visible()) ch ^= 0x9E3779B9u;
    if (ov_more_has_tool(ov_get_int(OV_TOOL))) ch ^= 0x85EBCA6Bu;
    if (ov_beautify_active()) ch ^= 0xC2B2AE35u;
    uint32_t color_tag = (ch ^ (ch >> 16)) & 0x3FFu;
    uint32_t sz = (uint32_t)ov_style_prop_size() & 0x7Fu;
    uint32_t pop = (uint32_t)ov_style_popup_kind() & 3u;
    return ((uint64_t)(ov_style_fill_mode() & 0x1Fu) << 39) |
           ((uint64_t)(O[OV_STYLE_PICK] != 0) << 44) |
           ((uint64_t)pop << 45) |
           ((uint64_t)color_tag << 47) |
           ((uint64_t)sz << 57);
}

bool ov_style_active(int id)
{
    if (id == B_MORE) return ov_more_visible() || ov_more_has_tool(ov_get_int(OV_TOOL)) ||
                             (ov_beautify_active() && ov_more_has_action(B_BEAUTIFY));
    if (id == B_BEAUTIFY) return ov_beautify_active();
    if (id == B_SIZE) return ov_style_popup_kind() == 1;
    if (id == B_ARROW_HEAD) return ov_style_popup_kind() == 2;
    if (id == B_STROKE_GRADIENT) return (ov_style_fill_mode() & STROKE_GRADIENT) != 0;
    if (id == B_ARROW_SOLID || id == B_ARROW_DASHED) return !!(ov_style_fill_mode() & STROKE_DASHED) == (id == B_ARROW_DASHED);
    if (id >= B_PIXELATE && id <= B_MOSAIC_BRUSH) return ov_style_fill_mode() == id - B_PIXELATE;
    if (id == B_SPOT_MODE || id == B_HIGHLIGHT_MODE) {
        const OvAnno *a = ov_picked();
        bool highlight = a ? a->tool == T_HIGHLIGHT : O[OV_HIGHLIGHT] != 0;
        return highlight == (id == B_HIGHLIGHT_MODE);
    }
    if (id == B_CUSTOM) return ov_style_prop_color_idx() == ANNO_PALETTE_MAX;
    if (id >= B_FILL && id <= B_FILL + SHAPE_GRADIENT) {
        int pt = prop_tool();
        if (pt == T_NUMBER) return ov_number_active_style() == id - B_FILL;
        if (pt == T_MARKER) return ov_marker_active_mode() == id - B_FILL;
        return ov_style_fill_mode() == id - B_FILL;
    }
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
    case B_FILL:
        return prop_tool() == T_NUMBER ? T(NUM_STYLE_PLAIN) :
               prop_tool() == T_MARKER ? T(MARKER_MODE_SMART) : T(SHAPE_OUTLINE);
    case B_FILL + SHAPE_SOLID:
        return prop_tool() == T_NUMBER ? T(NUM_STYLE_OUTLINE) :
               prop_tool() == T_MARKER ? T(MARKER_MODE_LINE) : T(SHAPE_FILL);
    case B_FILL + SHAPE_GRADIENT:
        return prop_tool() == T_NUMBER ? T(NUM_STYLE_CARD) :
               prop_tool() == T_MARKER ? T(AREA_HIGHLIGHTER) : T(SHAPE_GRADIENT_OUTLINE);
    case B_MORE: return T(TIP_MORE);
    default: return L"";
    }
}
