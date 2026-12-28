/* Fast SDF anti-aliased rounded chrome helpers for the capture overlay and UI windows. */
#pragma once
#include "shared/draw/draw.h"
#include "ui/ui_palette.h"

/* Shared capture/bar palettes defined in overlay/ov_base.S (indexed by P_*). */
extern const uint32_t kPalLight[], kPalDark[];
extern const uint32_t *ui_pal;

static inline COLORREF ui_cref(uint32_t c)
{
    return RGB((c >> 16) & 0xFFu, (c >> 8) & 0xFFu, c & 0xFFu);
}

static inline uint32_t ui_sys_rgb(int idx)
{
    COLORREF sc = GetSysColor(idx);
    return ((uint32_t)GetRValue(sc) << 16) | ((uint32_t)GetGValue(sc) << 8) | GetBValue(sc);
}

/* What a button on a bar looks like, the same on every bar: nothing behind it until the mouse is
 * over it, tinted while it is on, solid green for "done" and solid red for recording. */
enum { UI_BTN_PLAIN, UI_BTN_ON, UI_BTN_OFF, UI_BTN_OK, UI_BTN_REC, UI_BTN_DISCARD };
typedef struct {
    bool filled;
    uint32_t fill, ink;
} UiBtnLook;

static inline UiBtnLook ui_btn_look(int kind, bool hover, bool down)
{
    bool dark = ui_pal == kPalDark;
    if (kind == UI_BTN_OK) /* as the capture's B_OK (ov_paint_widgets.S) */
        return (UiBtnLook){true, !hover ? ui_pal[P_OK] : down ? (dark ? 0x15803Du : 0x166534u)
                                                              : (dark ? 0x16A34Au : 0x15803Du), 0xFFFFFFu};
    if (kind == UI_BTN_REC)
        return (UiBtnLook){true, !hover ? 0xEF4444u : down ? 0xB91C1Cu : 0xDC2626u, 0xFFFFFFu};
    if (kind == UI_BTN_ON)
        return (UiBtnLook){true, ui_pal[P_ON], ui_pal[P_ICON_ON]};
    if (kind == UI_BTN_OFF)
        return (UiBtnLook){false, ui_pal[P_BG], ui_pal[P_ICON_OFF]};
    uint32_t ink = kind == UI_BTN_DISCARD && hover ? (dark ? 0xFCA5A5u : 0xDC2626u) : ui_pal[P_ICON];
    return (UiBtnLook){hover, ui_pal[down ? P_DOWN : P_HOVER], ink};
}

uint32_t ui_mix_rgb(uint32_t bg, uint32_t fg, float t);
void ui_apply_edit_theme(HWND edit, bool dark, bool high_contrast);

/* Premultiplied-alpha / overlay Surf primitives. */
void ui_round_fill(const Surf *s, RECT r, float radius, uint32_t col, int alpha);
void ui_round_border(const Surf *s, RECT r, float radius, float width, uint32_t col, int alpha);
void ui_round_panel(const Surf *s, RECT r, float radius, uint32_t fill, uint32_t border, bool dc_premul);
void ui_round_mask_alpha(const Surf *s, RECT r, float radius, int max_alpha);
void ui_handle_draw(const Surf *s, RECT r, float radius, float border_w, uint32_t fill, uint32_t border,
                    bool dc_premul);
void ui_swatch_draw(const Surf *s, RECT r, float radius, uint32_t col, uint32_t border,
                    uint32_t ring_in, uint32_t ring_out, bool active, float scale);
void ui_size_dot_draw(const Surf *s, float cx, float cy, float r, uint32_t col,
                      uint32_t halo_col, float halo_w, bool active);

/* Opaque-surface Surf SDF rounded box (fill + optional inner border) and stroke ring. */
void ui_round_box(const Surf *s, RECT r, float radius, float border_w, uint32_t fill, uint32_t border);
void ui_round_stroke(const Surf *s, RECT r, float radius, float width, uint32_t col);

/* Float-bounds Img SDF primitives and UpdateLayeredWindow commit helper. */
void ui_img_rrect_ex(Img *buf, const RECT *clip, float l, float t, float r, float b,
                     float r_tl, float r_tr, float r_bl, float r_br,
                     float ring, uint32_t col, int alpha);
void ui_img_round_dash_ring(Img *buf, const RECT *clip, float l, float t, float r, float b,
                            float radius, float width, int dash, int gap, uint32_t col, int alpha);
void ui_img_round_mask_outside(Img *buf, const RECT *clip, float l, float t, float r, float b,
                               float radius, uint32_t bg_col);
void ui_img_panel_finish_ex(Img *buf, float l, float t, float r, float b,
                            float r_tl, float r_tr, float r_bl, float r_br,
                            float border_w, uint32_t border_col, int inner_alpha);
void ui_ulw_commit(HWND hwnd, const Img *im, const POINT *pt_dst, BYTE alpha);

static inline void ui_img_round_fill(Img *buf, const RECT *clip, float l, float t, float r, float b,
                                     float radius, uint32_t col, int alpha)
{
    ui_img_rrect_ex(buf, clip, l, t, r, b, radius, radius, radius, radius, 0.f, col, alpha);
}

static inline void ui_img_round_ring(Img *buf, const RECT *clip, float l, float t, float r, float b,
                                     float radius, float width, uint32_t col, int alpha)
{
    if (width > 0.f)
        ui_img_rrect_ex(buf, clip, l, t, r, b, radius, radius, radius, radius, width, col, alpha);
}

static inline void ui_img_panel_finish(Img *buf, float l, float t, float r, float b,
                                       float radius, float border_w, uint32_t border_col)
{
    ui_img_panel_finish_ex(buf, l, t, r, b, radius, radius, radius, radius, border_w, border_col, 255);
}
