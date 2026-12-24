/* Private overlay state, layout helpers, and C<->ASM contracts for src/overlay/. */
#pragma once
#include "overlay/ov_style.h"
#include "ui/ui_chrome.h"
#include "capture/shot.h"

extern unsigned char O[OV_BYTES];
extern uint32_t kColors[9];
extern unsigned tb_enabled;
extern int tb_more_tools[T_LAST], tb_more_tools_count;
extern int tb_more_actions[], tb_more_actions_count;

typedef struct {
    int id;
    RECT rc;
} OvItem;
_Static_assert(sizeof(OvItem) == ITEM_BYTES, "item layout");

typedef struct {
    int kind;
    int idx;
    OvAnno a;
} OvOp;
_Static_assert(sizeof(OvOp) == OPR_BYTES, "op layout");
_Static_assert(offsetof(OvOp, a) == OPR_A, "op anno offset");

static inline int ov_get_int(int at) { int v; memcpy(&v, O + at, sizeof v); return v; }
static inline void ov_put_int(int at, int v) { memcpy(O + at, &v, sizeof v); }
static inline uint16_t ov_get_u16(int at) { uint16_t v; memcpy(&v, O + at, sizeof v); return v; }
static inline void ov_put_u16(int at, uint16_t v) { memcpy(O + at, &v, sizeof v); }
static inline float ov_get_float(int at) { float v; memcpy(&v, O + at, sizeof v); return v; }
static inline POINT ov_get_pt(int at) { POINT p; memcpy(&p, O + at, sizeof p); return p; }
static inline void ov_put_pt(int at, POINT p) { memcpy(O + at, &p, sizeof p); }
static inline RECT ov_get_rc(int at) { RECT r; memcpy(&r, O + at, sizeof r); return r; }
static inline HWND ov_get_hwnd(int at) { HWND h; memcpy(&h, O + at, sizeof h); return h; }
static inline HFONT ov_get_font(int at) { HFONT f; memcpy(&f, O + at, sizeof f); return f; }
static inline HIMC ov_get_himc(int at) { HIMC h; memcpy(&h, O + at, sizeof h); return h; }

static inline float ov_scale(void)
{
    float s = ov_get_float(OV_S);
    return s > 0.f ? s : 1.f;
}

static inline OvAnno *ov_picked(void)
{
    int index = ov_get_int(OV_PICK);
    OvAnno *ann;
    memcpy(&ann, O + OV_ANN, sizeof ann);
    return index >= 0 && index < ov_get_int(OV_NANN) ? ann + index : NULL;
}

/* Internal cross-TU overlay style, quick-mark, and preview helpers. */
int ov_style_mosaic_mode(void);
int ov_style_fill_mode(void);
uint32_t ov_style_current_color(void);
uint32_t ov_style_custom_color(void);
bool ov_quick_mark_box(RECT *out);
void ov_preview_show_at(POINT p);

/* Capture selection live text (ov_live_text.c). */
extern uint8_t ov_live_text_sel;
void ov_live_text_reset(void);
void ov_live_text_cancel_pending(void);
void ov_live_text_on_state_change(void);
void ov_live_text_on_sel_changed(void);
void ov_live_text_on_tool_change(void);
void ov_live_text_on_timer(void);
void ov_live_text_clear_sel(void);
bool ov_live_text_cancel_sel(void);
bool ov_live_text_hit(POINT p);
bool ov_live_text_suppress_picker(void);
bool ov_live_text_down(POINT p);
void ov_live_text_move(POINT p);
bool ov_live_text_select_all(void);
bool ov_live_text_get_sel(Str *out);
bool ov_live_text_copy(void);
void ov_live_text_bounds(RECT *out);
void ov_live_text_draw(const Surf *s);
void ov_live_text_handoff_pin(void);
bool ov_live_text_has_data(void);
void ov_live_text_on_hover(int id);
bool ov_live_text_marker_ready(void);
bool ov_live_text_marker_hit(POINT p);
bool ov_live_text_marker_locate(POINT p, bool snap, int *out_line, int *out_ch);
int ov_live_text_marker_quads(int a_line, int a_ch, int f_line, int f_ch, POINT (*out)[4], int max_quads);

/* Marker / highlighter modes & smart text-snap drag controller (ov_marker.c). */
int ov_marker_mode(void);
void ov_marker_mode_load(int mode);
int ov_marker_active_mode(void);
void ov_marker_set_mode(int mode);
bool ov_marker_smart_active(void);
void ov_marker_reset(void);
void ov_marker_begin_draw(POINT p);
void ov_marker_drag_update(POINT p);
void ov_marker_end_draw(void);
void ov_marker_cancel_draw(void);
bool ov_marker_hover_text(POINT p);
bool ov_marker_draw_button(const Surf *s, int id, const RECT *button);
bool ov_marker_on_shift(void);

/* Capture selection silent QR recognition (ov_qr.c) and combined assist hooks (ov_live_text.c). */
void ov_qr_reset(void);
void ov_qr_cancel_pending(void);
void ov_qr_hide(void);
void ov_qr_schedule_layout(void);
void ov_qr_on_state_change(void);
void ov_qr_on_sel_changed(void);
void ov_qr_on_tool_change(void);
void ov_qr_on_popup_change(void);
void ov_qr_on_timer(void);
void ov_qr_handoff_pin(void);
bool ov_qr_visible(void);
int ov_qr_item_count(void);

void ov_assist_reset(void);
void ov_assist_cancel_pending(void);
void ov_assist_on_state_change(void);
void ov_assist_on_sel_changed(void);
void ov_assist_on_tool_change(void);
void ov_assist_clear_sel(void);
void ov_assist_handoff_pin(void);

/* A given picture edited in the overlay (ov_picture.c); the functions are for ov_show.S. */
extern uint8_t ov_picture;
bool ov_picture_put(void);
void ov_picture_edit(void);
bool ov_picture_finish(int act, Img *out);
void ov_picture_leave(void);

/* Past captures (ov_history.c). ov_replaying: one of them is in front. */
extern uint8_t ov_replaying;
bool ov_tile_own(Tile *t);
void ov_history_note(void);
bool ov_history_key(UINT vk, UINT mods);
void ov_history_leave(void);

/* Assembly overlay routines (ov_base.S, ov_edit.S, ov_paint.S, ov_show.S). */
extern bool edit_state(const RECT *r);
extern void release_capture(void);
extern bool anno_copy(OvAnno *dst, const OvAnno *src);
extern void anno_free(OvAnno *a);
extern bool anno_push(OvAnno *a, POINT p);
extern void act_drop(void);
extern POINT constrain(POINT a, POINT b, int tool);
extern int anno_at(POINT p);
extern bool op_push(int kind, int index, OvAnno *old);
extern bool list_insert(int i, OvAnno *a);
extern void list_remove(int i, OvAnno *out);
extern void pick_set(int index);
extern void pick_clear(void);
extern void pick_style(int size_idx, int color_idx);
extern void commit_anno(OvAnno *a, bool pick);
extern bool canvas_rebuild(void);
extern void canvas_cover_sel(int mode);
extern int prop_tool(void);
extern int prop_color_idx(void);
extern int tb_hit(POINT p);
extern int tb_items(const void *vis, OvItem *it);
extern const WCHAR *tip_text(int id, int tool);
extern void on_button(int id);
extern void ensure_ui_font(void);
extern int S(int v);
extern RECT text_box(const WCHAR *t, int n, POINT pos, int px_packed, POINT *caret, int *line_h);
extern void text_draw(HDC dc, const WCHAR *t, int n, POINT pos, int px, uint32_t color);
extern void text_caret_create(void);
extern void text_caret_at(POINT p, bool extend);
extern HCURSOR cursor_for(POINT p);
extern void refresh(void);
extern void draw_text_in(const RECT *B, const RECT *r, const WCHAR *t, uint32_t color);

/* Capture-session screenshot beautification (ov_beautify.c). */
void ov_beautify_begin(void);
void ov_beautify_toggle(void);
bool ov_beautify_active(void);
void ov_beautify_finish(Img *img);
