/* Geometry-only recognition of freehand annotation strokes. */
#pragma once
#include "../base.h"
#include "annotation_tools.h"

typedef struct {
    int32_t tool;
    int32_t npt;
    POINT pt[4];
} AnnoShape;

/* False leaves shape untouched. scale is the display scale, where 1 means 100%. */
bool anno_recognize_stroke(const POINT *points, int32_t count, float scale, AnnoShape *shape);

/* Tests whether a new stroke draws two arrow wings at the end of a two-point line. */
bool anno_matches_arrow_head(const POINT *line, int32_t line_count,
                             const POINT *stroke, int32_t stroke_count, float scale);
