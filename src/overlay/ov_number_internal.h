/* Private state and layout helpers shared by src/overlay/ov_number.c and ov_number_edit.c. */
#pragma once
#include "overlay/ov_internal.h"
#include "overlay/ov_text.h"

typedef struct {
    int style;
    int next_override;
    int text_color;
    bool te_fresh;
    bool te_was_blank_fresh;
    int te_radius;
    int te_val;
    bool te_card;
    bool te_tcolor_on;
    uint32_t te_tcolor;
} OvNumberState;

extern OvNumberState g_ov_num;

static inline int num_val_of(int packed)
{
    return packed & AN_NUM_MASK;
}

static inline uint16_t num_font_of(int packed)
{
    return (uint16_t)(((unsigned)packed >> AN_FONT_SHIFT) & AN_FONT_MASK);
}

static inline int num_pack(int val, uint16_t fid)
{
    uint32_t v = ((uint32_t)val & AN_NUM_MASK) | (((uint32_t)fid & AN_FONT_MASK) << AN_FONT_SHIFT);
    int r;
    memcpy(&r, &v, sizeof r);
    return r;
}

static inline uint16_t num_te_font_get(void)
{
    return (uint16_t)(ov_get_u16(OV_TE_FONT) & AN_FONT_MASK);
}

static inline void num_te_font_put(uint16_t fid)
{
    ov_put_u16(OV_TE_FONT, (uint16_t)(fid & AN_FONT_MASK));
}

static inline int num_meta_pack(bool card, int tstyle, bool has_tc, uint32_t tc)
{
    uint32_t v = (card ? (uint32_t)NUM_BOX_CARD : 0u) |
                 (((uint32_t)tstyle & TEXT_STYLE_MASK) << NUM_TEXT_STYLE_SHIFT) |
                 (has_tc ? ((uint32_t)NUM_TEXT_COLOR_ON | ((tc & 0xFFFFFFu) << NUM_TEXT_COLOR_SHIFT)) : 0u);
    int r;
    memcpy(&r, &v, sizeof r);
    return r;
}

static inline bool num_meta_card(const OvAnno *a)
{
    return a && (((uint32_t)a->radius & NUM_BOX_CARD) != 0);
}

static inline int num_meta_style(const OvAnno *a)
{
    return a ? (int)(((uint32_t)a->radius & NUM_TEXT_STYLE_MASK) >> NUM_TEXT_STYLE_SHIFT) : 0;
}

static inline bool num_meta_has_tcolor(const OvAnno *a)
{
    return a && (((uint32_t)a->radius & NUM_TEXT_COLOR_ON) != 0);
}

static inline uint32_t num_meta_tcolor(const OvAnno *a)
{
    if (!a)
        return 0;
    uint32_t u = (uint32_t)a->radius;
    return (u & NUM_TEXT_COLOR_ON) ? ((u >> NUM_TEXT_COLOR_SHIFT) & 0xFFFFFFu) : a->color;
}

static inline OvAnno *num_ann_list(int *out_n)
{
    OvAnno *ann;
    memcpy(&ann, O + OV_ANN, sizeof ann);
    if (out_n)
        *out_n = ov_get_int(OV_NANN);
    return ann;
}

static inline void num_bump_act_ver(void)
{
    ov_put_int(OV_ACT_VER, ov_get_int(OV_ACT_VER) + 1);
}

int ov_num_font_px(int r);
float ov_num_line_w(int r);
RECT ov_num_callout_box(const WCHAR *t, int n, POINT text_pos, int r, int tstyle, uint16_t fid, bool empty_min);
POINT ov_num_default_callout_pos(POINT c, int r);
POINT ov_num_drag_callout_pos(POINT c, POINT cur, int r);
bool ov_num_connector_endpoints(POINT c, int r, RECT box, float *sx, float *sy, float *qx, float *qy);
RECT ov_num_anno_box(const OvAnno *a);
void ov_num_draw_circle(const Surf *s, HDC dc, POINT c, int r, int num, uint32_t color);
void ov_num_draw_box_chrome(const Surf *s, RECT box, int r, uint32_t border_col, uint32_t text_col, bool card);
bool ov_num_te_begin(int idx, bool fresh, const POINT *click_pt);
