/* Private popup state and font-picker subview interface for src/overlay/ov_*_popup.c. */
#pragma once
#include "overlay/ov_internal.h"
#include <math.h>

#define POP_CLASS L"Mica.stylepop"
enum { POP_NONE = 0, POP_SIZE = 1, POP_ARROW = 2 };
enum {
    SZ_HIT_NONE = -1,
    SZ_HIT_MINUS = 0,
    SZ_HIT_TRACK = 1,
    SZ_HIT_PLUS = 2,
    SZ_HIT_PRESET0 = 3,
    SZ_HIT_NUM_PLAIN = 7,
    SZ_HIT_NUM_OUTLINE = 8,
    SZ_HIT_NUM_CARD = 9,
    SZ_HIT_NUM_DEC = 10,
    SZ_HIT_NUM_INC = 11,
    SZ_HIT_FMT_B = 12,
    SZ_HIT_FMT_I = 13,
    SZ_HIT_FMT_U = 14,
    SZ_HIT_TC_AUTO = 15,
    SZ_HIT_TC_0 = 16,
    SZ_HIT_TC_CUSTOM = 22,
    SZ_HIT_FONT = 23,
    SZ_HIT_COUNT = 24,
    FP_HIT_BACK = 1000,
    FP_HIT_PILL0 = 1001,
    FP_HIT_PILL1 = 1002,
    FP_HIT_PILL2 = 1003,
    FP_HIT_SB = 1004,
    FP_HIT_ROW_BASE = 2000,
};

typedef struct {
    HWND hwnd, owner;
    Img canvas;
    int kind;
    int w, h;
    int hover, down;
    bool dragging, drag_undo;
    bool num_mode, text_mode;
    bool font_view;
    int font_filter;
    bool font_has_script;
    int *font_idx;
    int font_idx_cap;
    int font_count;
    int font_rec_count;
    int font_scroll;
    int font_max_scroll;
    int font_content_h;
    int font_row_h;
    int font_sep_h;
    bool font_sb_drag;
    int font_sb_drag_y0;
    int font_sb_scroll0;
    float s, fmt_s;
    uint32_t fmt_gen;
    HFONT fmt_fonts[3];
    RECT sz_rc[SZ_HIT_COUNT];
    RECT track_line;
    RECT num_val_rc, num_label_rc;
    int div1_y, div2_y;
    RECT fp_back_rc, fp_title_rc;
    RECT fp_pill_rc[3];
    int fp_pill_filter[3];
    int fp_pill_cnt;
    int fp_hdr_div_y;
    RECT fp_list_rc;
    RECT fp_sb_track_rc;
    RECT arrow_rc[ARROW_HEAD_COUNT];
} OvPopupState;

extern OvPopupState g_ov_pop;

static inline int ov_pop_ps(int v) { return MAXI(1, (int)lroundf((float)v * g_ov_pop.s)); }
static inline COLORREF ov_pop_cref(uint32_t c) { return RGB((c >> 16) & 255, (c >> 8) & 255, c & 255); }

/* ov_style_popup.c */
void ov_pop_render(const POINT *pos);
void ov_pop_reopen_size(bool font_view);

/* ov_font_popup.c */
void ov_fp_format_label(uint16_t fid, WCHAR *out, int cap);
void ov_fp_reload_list(void);
void ov_fp_scroll_to_active(void);
void ov_fp_build_layout(void);
int ov_fp_hit_test(POINT pt);
void ov_fp_paint(const Surf *s, float btn_rad);
void ov_fp_scroll_by(int step, POINT screen_pt);
bool ov_fp_sb_drag_move(POINT pt);
bool ov_fp_sb_lbutton_down(HWND h, POINT pt);
void ov_fp_click(POINT pt, int at);
