/* Drawing styles shared with the assembly overlay. */
#pragma once
#include "core/config.h"
#include "render/draw.h"
#include "overlay/ov_layout.inc"
#include <stddef.h>

typedef struct {
    int tool;
    uint32_t color;
    int size, radius;
    POINT *pt;
    int npt, cap;
    WCHAR *text;
    int ntext;
    union { int num, fill, stroke, style; };
} OvAnno;

_Static_assert(sizeof(OvAnno) == AN_BYTES, "annotation layout");
_Static_assert(offsetof(OvAnno, radius) == AN_RADIUS, "annotation radius");
_Static_assert(offsetof(OvAnno, pt) == AN_PT, "annotation points");
_Static_assert(offsetof(OvAnno, fill) == AN_FILL, "annotation fill");

_Static_assert(offsetof(OvAnno, stroke) == AN_STROKE, "stroke style");

int ov_arrow_handles(POINT *handles, int *codes, const OvAnno *a);
void ov_arrow_bend(OvAnno *a, const OvAnno *orig, int code, POINT delta);
void ov_stroke_draw(const OvAnno *a, const Surf *s);
bool ov_arrow_hit(const OvAnno *a, POINT p, int margin);
void ov_arrow_icon_draw(const Surf *s, RECT r, int head, uint32_t ink, float sc);

void ov_arrow_straighten(void);
void ov_style_reset(void);
void ov_style_apply_prefs(const AnnoPrefs *p);
const AnnoPrefs *ov_style_prefs(void);
void ov_style_load(const AnnoStyle *a);
void ov_style_flush(void);
uint32_t ov_style_active_color(void);
int ov_style_palette_count(void);
uint32_t ov_style_swatch_color(int idx);
int ov_style_prop_color_idx(void);
void ov_style_on_tool_change(int tool);
void ov_style_set_last_tool(int tool);
int ov_style_restore_last_tool(void);
int ov_reedit_mode(void);
void ov_reedit_reset(void);
bool ov_reedit_toggle(void);
HCURSOR ov_style_pen_cursor(void);
bool ov_clip_selection(void);
POINT ov_clamp_sel_pt(POINT p);
POINT ov_clamp_sel_constrain(POINT a, POINT b, int tool);
POINT ov_clamp_sel_delta(const OvAnno *orig, POINT delta);
POINT ov_clamp_sel_text_pos(POINT pos, int line_h);
void ov_clamp_sel_box(RECT *r);
bool ov_tool_is_freehand(void);
bool ov_quick_mark_enabled(void);
bool ov_quick_mark_tool_ok(void);
bool ov_quick_mark_active(void);
bool ov_quick_mark_down(POINT p);
bool ov_quick_mark_move(POINT p);
bool ov_quick_mark_up(POINT p, RECT *out_commit);
bool ov_quick_mark_cancel(void);
bool ov_quick_mark_on_snap(void);
bool ov_privacy_add(const RECT *boxes, int count, RECT selection);
int ov_style_tool_px(int tool);
int ov_style_prop_size(void);
void ov_style_wheel_at(int dir, POINT screen);
int ov_style_size_info(int *out_min, int *out_max, int *out_step, int *out_presets, bool *out_is_lens);
void ov_style_set_size(int val, bool push_undo);
void ov_style_size_step(int dir);
int ov_style_arrow_head(void);
void ov_style_set_arrow_head(int head);
void ov_style_popup_toggle(int kind);
void ov_style_popup_hide(void);
bool ov_style_popup_visible(void);
int ov_style_popup_kind(void);
void ov_style_popup_sync(void);
bool ov_style_popup_wheel(int dir, POINT screen);
void ov_popup_hide_all(void);
void ov_popup_hide_except(int id);
bool ov_popup_dismiss_top(void);
bool ov_style_disabled(int id);
bool ov_blur_stack_needed(void);
void ov_style_begin(OvAnno *a);
bool ov_style_command(int id);
void ov_style_sample(POINT p);
uint64_t ov_style_key(void);
bool ov_style_active(int id);
bool ov_style_button(const Surf *s, int id, const RECT *r, const RECT *band);
const WCHAR *ov_style_tip(int id);
uint32_t ov_gradient_color(int offset, int width);
void ov_style_gradient(const OvAnno *a, const Surf *s);
void ov_style_ellipse(const OvAnno *a, const Surf *s);
void ov_style_region(const OvAnno *a, const Surf *s);
void ov_radius_draw(const Surf *s);
bool ov_radius_hit(POINT p);
void ov_radius_drag(OvAnno *a, int dx);
bool ov_style_hit(const OvAnno *a, POINT p, int margin);
void ov_preview_hide(void);
void ov_preview_track(POINT p);
void ov_preview_bounds(RECT *out);
void ov_preview_draw(const Surf *s);

/* Sequence number tool and callout annotations (ov_number.c). */
void ov_number_reset(void);
void ov_number_clear_override(void);
void ov_number_style_load(int style);
int ov_number_style(void);
int ov_number_active_style(void);
bool ov_number_set_style(int style);
bool ov_number_card_default(void);
int ov_number_next(void);
int ov_number_display_val(void);
void ov_number_step(int dir);
bool ov_number_key(UINT vk, unsigned mods);
void ov_number_bounds(RECT *out, const OvAnno *a);
void ov_number_render(const OvAnno *a, const Surf *s, HDC dc);
bool ov_number_hit(const OvAnno *a, POINT p, int margin);
int ov_number_at(POINT p);
int ov_number_grab_code_for(int idx, POINT p);
void ov_number_grab(OvAnno *a, const OvAnno *orig, int code, POINT delta);
void ov_number_draw_pick(const Surf *s, const OvAnno *a);
void ov_number_drag_update(POINT p);
void ov_number_end_draw(bool interactive);
void ov_number_dblclick(int idx, POINT p);
bool ov_number_te_active(void);
int ov_number_te_radius(void);
void ov_number_te_set_radius(int px);
bool ov_number_te_box(RECT *out);
bool ov_number_te_bounds(RECT *out);
bool ov_number_te_hit(POINT p);
void ov_number_te_draw_chrome(const Surf *s, HDC dc);
void ov_number_te_end(bool keep);
bool ov_number_te_was_blank_fresh(void);
uint16_t ov_number_active_font(void);
void ov_number_set_font(uint16_t fid);
bool ov_number_on_delete(const OvAnno *removed);
void ov_number_apply_del_renum(void *op_raw, bool back);

int ov_text_style(void);
int ov_text_active_style(void);
void ov_text_toggle_style(int bit);
bool ov_text_key(UINT vk, unsigned mods);
uint16_t ov_text_font(void);
uint16_t ov_text_active_font(void);
void ov_text_set_font(uint16_t fid);
bool ov_style_choose_color(HWND hw, uint32_t init, uint32_t *out);
void ov_number_text_color_load(int rgb_or_neg1);
int ov_number_text_color_default(void);
int ov_number_active_text_color(void);
void ov_number_set_text_color(int rgb_or_neg1);
bool ov_number_choose_text_color(HWND hw);
int ov_number_active_text_style(void);
void ov_number_toggle_text_style(int bit);
uint32_t ov_number_te_text_color(void);
uint32_t ov_te_text_color(void);
