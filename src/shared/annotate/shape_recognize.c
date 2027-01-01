/* The included base.h disables FP contraction for deterministic cross-platform geometry. */
#include "shape_recognize.h"

enum { SR_SAMPLES = 65 };

typedef struct { float x, y; } SRPoint;

static float sr_abs(float x) { return x < 0.f ? -x : x; }
static float sr_min(float a, float b) { return a < b ? a : b; }
static float sr_max(float a, float b) { return a > b ? a : b; }
static float sr_clamp(float x, float lo, float hi) { return sr_min(sr_max(x, lo), hi); }

static float sr_sqrtf(float x)
{
    if (x <= 0.f)
        return 0.f;
    float factor = 1.f;
    while (x > 4.f) {
        x *= 0.25f;
        factor *= 2.f;
    }
    while (x < 1.f) {
        x *= 4.f;
        factor *= 0.5f;
    }
    float guess = x;
    for (int i = 0; i < 16; i++) {
        float next = 0.5f * (guess + x / guess);
        if (next == guess)
            break;
        guess = next;
    }
    return guess * factor;
}

static SRPoint sr_point(POINT p) { return (SRPoint){(float)p.x, (float)p.y}; }
static SRPoint sr_sub(SRPoint a, SRPoint b) { return (SRPoint){a.x - b.x, a.y - b.y}; }
static float sr_dot(SRPoint a, SRPoint b) { return a.x * b.x + a.y * b.y; }
static float sr_cross(SRPoint a, SRPoint b) { return a.x * b.y - a.y * b.x; }
static float sr_distance(SRPoint a, SRPoint b)
{
    SRPoint d = sr_sub(a, b);
    return sr_sqrtf(sr_dot(d, d));
}

static SRPoint sr_lerp(SRPoint a, SRPoint b, float t)
{
    return (SRPoint){a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
}

static float sr_segment_distance(SRPoint p, SRPoint a, SRPoint b)
{
    SRPoint d = sr_sub(b, a), q = sr_sub(p, a);
    float d2 = sr_dot(d, d);
    float t = d2 > 0.f ? sr_clamp(sr_dot(q, d) / d2, 0.f, 1.f) : 0.f;
    return sr_distance(p, sr_lerp(a, b, t));
}

static int sr_farthest_vertex(const POINT *points, int32_t count, SRPoint a, SRPoint b,
                              int32_t excluded_a, int32_t excluded_b)
{
    int32_t best = -1;
    float greatest = -1.f;
    for (int32_t i = 0; i < count; i++) {
        if (i == excluded_a || i == excluded_b)
            continue;
        if (excluded_a >= 0 && points[i].x == points[excluded_a].x && points[i].y == points[excluded_a].y)
            continue;
        if (excluded_b >= 0 && points[i].x == points[excluded_b].x && points[i].y == points[excluded_b].y)
            continue;
        float distance = sr_segment_distance(sr_point(points[i]), a, b);
        if (distance > greatest) {
            greatest = distance;
            best = i;
        }
    }
    return best;
}

static float sr_length(const POINT *points, int32_t count)
{
    float length = 0.f;
    for (int32_t i = 1; i < count; i++)
        length += sr_distance(sr_point(points[i - 1]), sr_point(points[i]));
    return length;
}

static void sr_resample(const POINT *points, int32_t count, float length, SRPoint out[SR_SAMPLES])
{
    int32_t segment = 1;
    float before = 0.f;
    for (int32_t i = 0; i < SR_SAMPLES; i++) {
        float at = length * (float)i / (float)(SR_SAMPLES - 1);
        while (segment < count - 1) {
            float step = sr_distance(sr_point(points[segment - 1]), sr_point(points[segment]));
            if (before + step >= at)
                break;
            before += step;
            segment++;
        }
        SRPoint a = sr_point(points[segment - 1]), b = sr_point(points[segment]);
        float step = sr_distance(a, b);
        out[i] = sr_lerp(a, b, step > 0.f ? sr_clamp((at - before) / step, 0.f, 1.f) : 0.f);
    }
}

static int sr_round(float x)
{
    return (int)(x + (x < 0.f ? -0.5f : 0.5f));
}

static POINT sr_to_point(SRPoint p) { return (POINT){sr_round(p.x), sr_round(p.y)}; }

static void sr_box(const POINT *points, int32_t count, int *left, int *top, int *right, int *bottom)
{
    int x0 = points[0].x, x1 = x0, y0 = points[0].y, y1 = y0;
    for (int32_t i = 1; i < count; i++) {
        x0 = MINI(x0, points[i].x);
        x1 = MAXI(x1, points[i].x);
        y0 = MINI(y0, points[i].y);
        y1 = MAXI(y1, points[i].y);
    }
    *left = x0;
    *top = y0;
    *right = x1;
    *bottom = y1;
}

static bool sr_line(const POINT *points, int32_t count, float length, float scale, AnnoShape *shape)
{
    SRPoint a = sr_point(points[0]), b = sr_point(points[count - 1]);
    SRPoint axis = sr_sub(b, a);
    float span = sr_sqrtf(sr_dot(axis, axis));
    if (span < 24.f * scale || length > span * 1.14f)
        return false;
    float max_distance = 0.f;
    for (int32_t i = 1; i < count - 1; i++)
        max_distance = sr_max(max_distance, sr_abs(sr_cross(sr_sub(sr_point(points[i]), a), axis)) / span);
    if (max_distance > sr_max(2.f * scale, span * 0.035f))
        return false;
    shape->tool = T_LINE;
    shape->npt = 2;
    shape->pt[0] = points[0];
    shape->pt[1] = points[count - 1];
    return true;
}

static bool sr_triangle(const POINT *points, int32_t count, const SRPoint samples[SR_SAMPLES],
                        float length, float scale, float gap, int left, int top,
                        int right, int bottom, AnnoShape *shape)
{
    if (count < 4)
        return false;
    float w = (float)(right - left), h = (float)(bottom - top);
    float major = sr_max(w, h), minor = sr_min(w, h);
    if (gap > major * 0.33f || major < 24.f * scale || minor < 12.f * scale)
        return false;

    float base = 0.f;
    SRPoint a = samples[0], b = samples[SR_SAMPLES - 1];
    for (int i = 0; i < SR_SAMPLES; i++) {
        for (int j = i + 1; j < SR_SAMPLES; j++) {
            float d = sr_distance(samples[i], samples[j]);
            if (d > base) {
                base = d;
                a = samples[i];
                b = samples[j];
            }
        }
    }
    if (base < 24.f * scale || gap > base * 0.23f)
        return false;
    SRPoint axis = sr_sub(b, a);
    int32_t tip_index = sr_farthest_vertex(points, count, a, b, -1, -1);
    SRPoint tip = sr_point(points[tip_index]);
    int32_t a_index = sr_farthest_vertex(points, count, b, sr_point(points[tip_index]),
                                         tip_index, -1);
    if (a_index < 0)
        return false;
    int32_t b_index = sr_farthest_vertex(points, count, a, sr_point(points[tip_index]),
                                         a_index, tip_index);
    if (b_index < 0)
        return false;
    for (int iteration = 0; iteration < 3; iteration++) {
        SRPoint old_a = sr_point(points[a_index]);
        SRPoint old_b = sr_point(points[b_index]);
        SRPoint old_tip = sr_point(points[tip_index]);
        int32_t next_a = sr_farthest_vertex(points, count, old_b, old_tip, b_index, tip_index);
        int32_t next_b = sr_farthest_vertex(points, count, old_a, old_tip, a_index, tip_index);
        int32_t next_tip = sr_farthest_vertex(points, count, old_a, old_b, a_index, b_index);
        if (next_a < 0 || next_b < 0 || next_tip < 0)
            return false;
        a_index = next_a;
        b_index = next_b;
        tip_index = next_tip;
    }
    tip = sr_point(points[tip_index]);
    a = sr_point(points[a_index]);
    b = sr_point(points[b_index]);
    base = sr_distance(a, b);
    axis = sr_sub(b, a);
    float height = sr_abs(sr_cross(sr_sub(tip, a), axis)) / base;
    if (height < sr_max(12.f * scale, base * 0.16f))
        return false;

    float perimeter = sr_distance(a, tip) + sr_distance(tip, b) + base;
    if (length + gap > perimeter * 1.28f)
        return false;
    float sum_distance = 0.f, max_distance = 0.f, signed_area = 0.f;
    for (int i = 0; i < SR_SAMPLES; i++) {
        SRPoint p = samples[i], next = samples[(i + 1) % SR_SAMPLES];
        float d = sr_min(sr_segment_distance(p, a, tip),
                         sr_min(sr_segment_distance(p, tip, b), sr_segment_distance(p, b, a)));
        sum_distance += d;
        max_distance = sr_max(max_distance, d);
        signed_area += sr_cross(p, next);
    }
    float triangle_area = base * height * 0.5f;
    float path_area = sr_abs(signed_area) * 0.5f;
    if (max_distance > height * 0.19f || sum_distance / SR_SAMPLES > height * 0.068f ||
        sr_abs(path_area - triangle_area) > triangle_area * 0.27f)
        return false;

    shape->tool = T_PEN;
    shape->npt = 4;
    shape->pt[0] = sr_to_point(a);
    shape->pt[1] = sr_to_point(tip);
    shape->pt[2] = sr_to_point(b);
    shape->pt[3] = shape->pt[0];
    return true;
}

static bool sr_closed_shape(const POINT *points, const SRPoint samples[SR_SAMPLES],
                            float length, float scale, float gap, int left, int top,
                            int right, int bottom, AnnoShape *shape)
{
    float w = (float)(right - left), h = (float)(bottom - top);
    float major = sr_max(w, h), minor = sr_min(w, h);
    if (gap > minor * 0.30f || minor < 14.f * scale || major < 24.f * scale ||
        length > 2.45f * (w + h))
        return false;
    float ellipse_error = 0.f, rect_error = 0.f, area = 0.f;
    unsigned corners = 0;
    for (int i = 0; i < SR_SAMPLES; i++) {
        float x = 2.f * ((samples[i].x - (float)left) / w) - 1.f;
        float y = 2.f * ((samples[i].y - (float)top) / h) - 1.f;
        float ax = sr_abs(x), ay = sr_abs(y), radius = sr_sqrtf(x * x + y * y);
        if (radius < 0.72f)
            return false;
        ellipse_error += sr_abs(radius - 1.f);
        rect_error += 1.f - sr_max(ax, ay);
        if (sr_min(ax, ay) > 0.78f)
            corners |= 1u << ((x < 0.f ? 0 : 1) + (y < 0.f ? 0 : 2));
        SRPoint next = samples[(i + 1) % SR_SAMPLES];
        float nx = 2.f * ((next.x - (float)left) / w) - 1.f;
        float ny = 2.f * ((next.y - (float)top) / h) - 1.f;
        area += x * ny - nx * y;
    }
    area = sr_abs(area) * 0.5f;
    ellipse_error /= SR_SAMPLES;
    rect_error /= SR_SAMPLES;
    if (corners == 15 && area > 3.38f && area < 4.35f && rect_error < 0.09f && rect_error < ellipse_error) {
        shape->tool = T_RECT;
    } else if (area > 2.65f && area < 3.55f && ellipse_error < 0.095f && ellipse_error < rect_error) {
        shape->tool = T_ELLIPSE;
        if (minor >= 0.87f * major) {
            float diameter = minor;
            float cx = ((float)left + (float)right) * 0.5f;
            float cy = ((float)top + (float)bottom) * 0.5f;
            left = sr_round(cx - diameter * 0.5f);
            top = sr_round(cy - diameter * 0.5f);
            right = left + sr_round(diameter);
            bottom = top + sr_round(diameter);
        }
    } else {
        return false;
    }
    shape->npt = 2;
    shape->pt[0] = (POINT){left, top};
    shape->pt[1] = (POINT){right, bottom};
    (void)points;
    return true;
}

static POINT sr_at(const POINT *points, int32_t count, int32_t index, bool reverse)
{
    return points[reverse ? count - index - 1 : index];
}

static bool sr_arrow_order(const POINT *points, int32_t count, float length, float scale,
                           bool reverse, AnnoShape *shape)
{
    int left, top, right, bottom;
    sr_box(points, count, &left, &top, &right, &bottom);
    float minor = sr_min((float)(right - left), (float)(bottom - top));
    float gap = sr_distance(sr_point(points[0]), sr_point(points[count - 1]));
    if (gap <= minor * 0.30f)
        return false;

    SRPoint tail = sr_point(sr_at(points, count, 0, reverse));
    int32_t head_index = 1;
    float size = sr_distance(tail, sr_point(sr_at(points, count, 1, reverse)));
    for (int32_t i = 2; i < count; i++) {
        float d = sr_distance(tail, sr_point(sr_at(points, count, i, reverse)));
        if (d > size) {
            size = d;
            head_index = i;
        }
    }
    if (size < 24.f * scale || length < 1.13f * size || length > 3.1f * size || head_index < 1 ||
        count - head_index < 3)
        return false;
    SRPoint head = sr_point(sr_at(points, count, head_index, reverse)), axis = sr_sub(head, tail);
    float head_near = sr_max(7.f * scale, 0.12f * size);
    float head_near_distance = size;
    for (int32_t i = head_index + 1; i < count; i++)
        head_near_distance = sr_min(head_near_distance,
                                    sr_distance(sr_point(sr_at(points, count, i, reverse)), head));
    if (head_near_distance > head_near)
        return false;
    float inv = 1.f / size, shaft_length = 0.f, shaft_max = 0.f;
    SRPoint prev = tail;
    for (int32_t i = 1; i <= head_index; i++) {
        SRPoint p = sr_point(sr_at(points, count, i, reverse));
        shaft_length += sr_distance(prev, p);
        prev = p;
        float side = sr_abs(sr_cross(sr_sub(p, tail), axis)) / size;
        if (side > shaft_max)
            shaft_max = side;
    }
    if (shaft_max > 0.09f * size || shaft_length > 1.28f * size)
        return false;

    float max_left = 0.f, max_right = 0.f;
    int side_changes = 0, last_side = 0;
    float wing_x[2] = {0.f, 0.f}, wing_y[2] = {0.f, 0.f};
    for (int32_t i = head_index + 1; i < count; i++) {
        SRPoint rel = sr_sub(sr_point(sr_at(points, count, i, reverse)), head);
        float dx = sr_dot(rel, axis) * inv * inv;
        float dy = sr_cross(axis, rel) * inv * inv;
        int side = dy > 0.04f ? 1 : dy < -0.04f ? -1 : 0;
        if (side && last_side && side != last_side)
            side_changes++;
        if (side)
            last_side = side;
        float reach = sr_sqrtf(dx * dx + dy * dy);
        if (side > 0 && reach > max_left) {
            max_left = reach;
            wing_x[0] = -dx;
            wing_y[0] = dy;
        }
        if (side < 0 && reach > max_right) {
            max_right = reach;
            wing_x[1] = -dx;
            wing_y[1] = -dy;
        }
        if (dx > 0.1f)
            return false;
    }
    if (side_changes != 1 || max_left < 0.06f || max_right < 0.06f)
        return false;
    float long_wing = sr_max(max_left, max_right), short_wing = sr_min(max_left, max_right);
    if (short_wing < long_wing * 0.32f)
        return false;
    for (int i = 0; i < 2; i++)
        if (wing_x[i] < 0.24f * sr_sqrtf(wing_x[i] * wing_x[i] + wing_y[i] * wing_y[i]) ||
            wing_y[i] < 0.17f * sr_sqrtf(wing_x[i] * wing_x[i] + wing_y[i] * wing_y[i]))
            return false;
    shape->tool = T_ARROW;
    shape->npt = 2;
    shape->pt[0] = sr_at(points, count, 0, reverse);
    shape->pt[1] = sr_at(points, count, head_index, reverse);
    return true;
}

bool anno_recognize_stroke(const POINT *points, int32_t count, float scale, AnnoShape *shape)
{
    if (count < 2 || scale <= 0.f)
        return false;
    float length = sr_length(points, count);
    if (length < 24.f * scale)
        return false;
    if (sr_line(points, count, length, scale, shape))
        return true;

    SRPoint samples[SR_SAMPLES];
    sr_resample(points, count, length, samples);
    if (sr_arrow_order(points, count, length, scale, false, shape) ||
        sr_arrow_order(points, count, length, scale, true, shape))
        return true;
    int left, top, right, bottom;
    sr_box(points, count, &left, &top, &right, &bottom);
    float gap = sr_distance(sr_point(points[0]), sr_point(points[count - 1]));
    if (sr_triangle(points, count, samples, length, scale, gap, left, top, right, bottom, shape))
        return true;
    return sr_closed_shape(points, samples, length, scale, gap, left, top, right, bottom, shape);
}

static bool sr_wings(const POINT *stroke, int32_t count, SRPoint tip, SRPoint axis,
                     float size, float scale, SRPoint *left, SRPoint *right)
{
    float left_reach = 0.f, right_reach = 0.f;
    for (int32_t i = 0; i < count; i++) {
        SRPoint rel = sr_sub(sr_point(stroke[i]), tip);
        float back = -sr_dot(rel, axis) / size;
        float side = sr_cross(axis, rel) / size;
        float reach = sr_sqrtf(back * back + side * side);
        if (back < 0.24f * reach || sr_abs(side) < 0.17f * reach)
            continue;
        if (side > 0.f && reach > left_reach) {
            left_reach = reach;
            *left = sr_point(stroke[i]);
        }
        if (side < 0.f && reach > right_reach) {
            right_reach = reach;
            *right = sr_point(stroke[i]);
        }
    }
    float longer = sr_max(left_reach, right_reach), shorter = sr_min(left_reach, right_reach);
    return shorter >= 0.06f && shorter >= 0.32f * longer && longer > 0.f &&
           sr_distance(*left, tip) >= 0.06f * size && sr_distance(*right, tip) >= 0.06f * size &&
           scale > 0.f;
}

bool anno_matches_arrow_head(const POINT *line, int32_t line_count,
                             const POINT *stroke, int32_t stroke_count, float scale)
{
    if (line_count != 2 || stroke_count < 3 || scale <= 0.f)
        return false;
    SRPoint tail = sr_point(line[0]), tip = sr_point(line[1]);
    SRPoint axis = sr_sub(tip, tail);
    float size = sr_distance(tail, tip);
    if (size < 24.f * scale)
        return false;
    float radius = sr_max(20.f * scale, 0.65f * size);
    for (int32_t i = 0; i < stroke_count; i++)
        if (sr_distance(sr_point(stroke[i]), tip) > radius)
            return false;
    SRPoint apex = sr_point(stroke[0]);
    float forward = sr_dot(sr_sub(apex, tip), axis) / size;
    for (int32_t i = 1; i < stroke_count; i++) {
        SRPoint p = sr_point(stroke[i]);
        float d = sr_dot(sr_sub(p, tip), axis) / size;
        if (d > forward) {
            forward = d;
            apex = p;
        }
    }
    float apex_limit = sr_clamp(0.12f * size, 7.f * scale, 24.f * scale);
    if (sr_distance(apex, tip) > apex_limit)
        return false;
    float close_limit = sr_max(3.f * scale, 0.06f * size);
    SRPoint left = {0.f, 0.f}, right = {0.f, 0.f};
    if (!sr_wings(stroke, stroke_count, tip, axis, size, scale, &left, &right))
        return false;
    SRPoint first = sr_point(stroke[0]);
    bool closed = sr_distance(first, sr_point(stroke[stroke_count - 1])) <= close_limit &&
                  (sr_distance(first, tip) <= apex_limit ||
                   sr_distance(first, left) <= close_limit || sr_distance(first, right) <= close_limit);
    float tolerance = sr_max(3.f * scale, 0.12f * size);
    float stroke_length = sr_length(stroke, stroke_count);
    SRPoint samples[SR_SAMPLES];
    sr_resample(stroke, stroke_count, stroke_length, samples);
    for (int32_t i = 0; i < stroke_count; i++) {
        SRPoint p = sr_point(stroke[i]);
        float dl = sr_segment_distance(p, tip, left), dr = sr_segment_distance(p, tip, right);
        float db = sr_segment_distance(p, left, right);
        if (sr_min(dl, dr) > tolerance && sr_distance(p, tip) > apex_limit &&
            (!closed || db > tolerance))
            return false;
    }
    for (int32_t i = 0; i < SR_SAMPLES; i++) {
        SRPoint p = samples[i];
        float dl = sr_segment_distance(p, tip, left);
        float dr = sr_segment_distance(p, tip, right);
        float db = sr_segment_distance(p, left, right);
        if (sr_min(dl, dr) > tolerance && (!closed || db > tolerance))
            return false;
    }
    return true;
}
