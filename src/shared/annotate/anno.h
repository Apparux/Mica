/* One annotation on a picture, and the drawing and hit-testing that need nothing but its points. */
#pragma once
#include "annotation_tools.h"
#include "../draw/draw.h"

/* The Windows overlay reads this from assembly: AN_* in overlay/ov_layout.inc, checked in ov_style.h. */
typedef struct {
    int tool;       /* T_* */
    uint32_t color; /* 0xRRGGBB */
    int size;       /* line width, block size, a number's circle radius */
    int radius;     /* rounded corners of rectangles and highlights */
    POINT *pt;      /* mem_alloc'd; the corners, the ends, or every point of a freehand stroke */
    int npt, cap;
    WCHAR *text;
    int ntext;
    union { int num, fill, stroke, style; };
} OvAnno;

/* ov_shapes_draw.c: rectangles, ellipses and highlights between the first and the last point */
uint32_t ov_gradient_color(int offset, int width); /* the color at offset of a gradient width wide */
int ov_max_radius(RECT r);
void ov_style_gradient(const OvAnno *a, const Surf *s); /* square corners */
void ov_style_ellipse(const OvAnno *a, const Surf *s);  /* solid */
void ov_style_region(const OvAnno *a, const Surf *s);   /* round corners, every fill, highlights */
bool ov_style_hit(const OvAnno *a, POINT p, int margin);

/* ov_marker_draw.c: smart/text-snapped, straight-line and area highlighter primitives */
void ov_marker_bounds(RECT *out, const OvAnno *a);
void ov_marker_render(const OvAnno *a, const Surf *s);
bool ov_marker_hit(const OvAnno *a, POINT p, int margin);
int ov_marker_smooth_points(const POINT *raw, int n, float scale, POINT *out);
bool ov_marker_try_straighten(const POINT *pts, int n, int stroke_px, float scale, POINT *out_a, POINT *out_b);

/* ov_arrow.c: lines and arrows, straight (two points) or bent (P0, C1, C2, P3) */
int ov_arrow_handles(POINT *handles, int *codes, const OvAnno *a);
/* Moves the control point code (CTRL_A or CTRL_B) by delta from where orig has it. */
void ov_arrow_move_control(OvAnno *a, const OvAnno *orig, int code, POINT delta);
void ov_stroke_draw(const OvAnno *a, const Surf *s);
bool ov_arrow_hit(const OvAnno *a, POINT p, int margin);
void ov_arrow_icon_draw(const Surf *s, RECT r, int head, uint32_t ink, float sc);

/* ov_callout.c: sizes of a sequence number and its text box, all from the circle's radius r */
int ov_num_font_px(int r);
float ov_num_line_w(int r);
float ov_num_corner_r(int r);
void ov_num_box_pad(int r, int *out_px, int *out_py);
uint32_t ov_num_ink(uint32_t color);     /* black or white, to be read on color */
uint32_t ov_num_card_bg(uint32_t color); /* the card behind text of this color */
/* The line from the circle at c to the nearest point of the box's border. False: they touch. */
bool ov_num_connector_endpoints(POINT c, int r, RECT box, float *sx, float *sy, float *qx, float *qy);
float ov_num_line_distance(POINT p, float ax, float ay, float bx, float by);
