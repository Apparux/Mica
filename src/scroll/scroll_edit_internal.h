/* Private state and internal declarations for the long screenshot editor. */
#pragma once
#include "scroll/scroll.h"
#include "shared/draw/draw.h"
#include "ui/ui_chrome.h"
#include <math.h>

#define SE_CLASS L"Mica.scrolledit"
#define SE_VIEW_CLASS L"Mica.scrolledit.view"
#define SE_PEN_GROW 32

extern const uint32_t kColors[];
extern const int kStroke[], kMarker[], kBlock[], kFont[], kNumber[];

enum {
    SE_T_RECT, SE_T_ELLIPSE, SE_T_LINE, SE_T_ARROW,
    SE_T_PEN, SE_T_MARKER, SE_T_MOSAIC, SE_T_TEXT, SE_T_NUMBER,
    SE_T_MOSAIC_BRUSH, SE_TOOL_COUNT
};
enum {
    SE_B_BASE = 100,
    SE_B_UNDO = 100, SE_B_REDO,
    SE_B_PIN, SE_B_SAVE, SE_B_CLOSE, SE_B_COPY, SE_B_OK,
    SE_B_SIZE0 = 200, SE_B_SIZE1, SE_B_SIZE2,
    SE_B_COLOR0 = 300,
    SE_B_ZOOM = 400
};

typedef struct {
    int tool;
    uint32_t color;
    int size_idx;
    POINT a, b;
    POINT *pts;
    int npts, cap;
    WCHAR *text;
    int ntext;
    int num;
} SeAnno;

typedef struct {
    int id;
    RECT rc;
} SeItem;

typedef struct {
    uint32_t rail, paper, card, line, hover, down, pill_bg;
    uint32_t ink, muted, disabled;
    uint32_t accent, accent_hover, accent_down, ok, ok_hover, ok_down, sel_bg, sel_fg, on_accent;
} SeTheme;

typedef struct {
    HWND hwnd, view, daemon;
    bool given;             /* a picture to give back, not a long screenshot */
    void (*done)(Img *img); /* who to; NULL once it was given back */
    HICON icon_big, icon_small;
    uint32_t *orig;
    int w, h;
    float s;
    float zoom;
    int scroll_x, scroll_y;
    int tool, color_idx, size_idx;
    SeAnno *ann;
    int nann, n_all, cap;
    SeAnno live;
    bool drawing;
    bool panning;
    bool space_down;
    POINT pan_start;
    int pan_sx, pan_sy;
    int hover, down;
    int tb_h, pb_h, header_h;
    SeItem items[32];
    int nitems;
    RECT card_left, card_right, card_style, zoom_rc;
    Img slice;
    Img vp_buf;
    Img hdr_buf;
    HWND te_wnd;
    WNDPROC te_orig_proc;
    HFONT te_font;
    POINT te_img_pt;
    bool te_cancel, te_committing;
    bool closing;
    HFONT ui_font, mono_font;
    int ui_font_px, mono_font_px;
    uint32_t ui_font_gen;
    uint16_t anno_font_id;
} ScrollEditState;

extern ScrollEditState SE;

static inline int se_px(float v) { return MAXI(1, (int)lroundf(v * SE.s)); }
static inline int se_floor(float x) { int i = (int)x; return (float)i > x ? i - 1 : i; }
static inline int se_ceil(float x) { int i = (int)x; return (float)i < x ? i + 1 : i; }
static inline float se_absf(float x) { return x < 0.f ? -x : x; }
static inline bool se_is_dark_pal(void) { return ui_pal == kPalDark; }
static inline COLORREF se_cref(uint32_t c) { return RGB((c >> 16) & 255, (c >> 8) & 255, c & 255); }

/* scroll_edit_render.c */
SeTheme se_theme(void);
void se_render_slice(const Img *target, int ix0, int iy0, int sw, int sh);
void se_layout_header(void);
int se_hit_header(POINT pt);
void se_paint_header(HWND h);
void se_paint_view(HWND h);

/* scroll_edit.c */
void se_view_metrics(int *vp_w, int *vp_h, int *disp_w, int *disp_h, int *off_x, int *off_y);
