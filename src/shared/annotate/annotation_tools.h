/* Stable annotation IDs and styles shared by configuration, rendering and shortcuts.
 * Only #defines: the Windows overlay reads this from assembly as well. */
#pragma once

#define T_NONE                       0
#define T_RECT                       1
#define T_ELLIPSE                    2
#define T_LINE                       3
#define T_ARROW                      4
#define T_PEN                        5
#define T_MARKER                     6
#define T_MOSAIC                     7
#define T_TEXT                       8
#define T_NUMBER                     9
#define T_SPOT                       10
#define T_LENS                       11
#define T_LAST                       T_LENS /* the tools are T_RECT .. T_LAST */
#define T_COUNT                      12
/* Annotation-only ID for the area highlighter in the spotlight property bar. */
#define T_HIGHLIGHT                  T_COUNT

/* How a rectangle, ellipse or highlight is filled (OvAnno.fill); 0: outline only */
#define SHAPE_SOLID                  1
#define SHAPE_GRADIENT               2

/* OvAnno.fill of T_MOSAIC; 0: pixelate a rectangle */
#define MOSAIC_BLUR                  1
#define MOSAIC_BRUSH                 2

/* OvAnno.fill of T_MARKER; 0: smart freehand (+ auto OCR text snap) */
#define MARKER_SMART                 0
#define MARKER_LINE                  1
#define MARKER_AREA                  2
#define MARKER_TEXT                  3 /* OCR text-snapped quads (4 POINTs per quad) */

/* OvAnno.stroke of lines and arrows: bits, and the arrow head above them */
#define STROKE_DASHED                1
#define STROKE_GRADIENT              2
#define STROKE_HEAD_SHIFT            2
#define STROKE_HEAD_MASK             (7 << STROKE_HEAD_SHIFT)
#define ARROW_HEAD_TRIANGLE          0 /* classic filled triangle (default) */
#define ARROW_HEAD_TAPERED           1 /* length-adaptive solid tapered wedge + barbed head */
#define ARROW_HEAD_TAPERED_HOLLOW    2 /* length-adaptive hollow outline of entire tapered arrow */
#define ARROW_HEAD_BARBED            3 /* notched / stealth filled dart */
#define ARROW_HEAD_HOLLOW            4 /* hollow outlined triangle */
#define ARROW_HEAD_OPEN              5 /* open V-shaped chevron */
#define ARROW_HEAD_DOUBLE            6 /* double-headed solid triangle */
#define ARROW_HEAD_DOT               7 /* dot at origin + solid triangle at tip */
#define ARROW_HEAD_COUNT             8

/* Callout of a sequence number */
#define NUM_STYLE_PLAIN              0
#define NUM_STYLE_OUTLINE            1
#define NUM_STYLE_CARD               2

/* What a drag holds: the ends of a stroke, the control points of a bent arrow */
#define END_A                        16
#define END_B                        32
#define CTRL_A                       64
#define CTRL_B                       128
