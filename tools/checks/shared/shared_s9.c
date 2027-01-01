#ifdef __clang__
#pragma STDC FP_CONTRACT OFF
#endif
#include "shared_cases.h"
#include "shared/annotate/shape_recognize.h"
#include "shared/image/pin_merge.h"
#include "shared/scroll/scroll_stitch.h"

static void shape_recognize(Hash *hash)
{
    AnnoShape shape = {0};
    const POINT line[] = {{2, 4}, {35, 5}, {72, 6}, {110, 6}};
    const POINT rectangle[] = {{10, 10}, {110, 10}, {110, 70}, {10, 70}, {10, 10}};
    const POINT ellipse[] = {{120, 60}, {113, 75}, {95, 86}, {70, 90}, {45, 86}, {27, 75},
                             {20, 60}, {27, 45}, {45, 34}, {70, 30}, {95, 34}, {113, 45}, {120, 60}};
    const POINT circle[] = {{110, 60}, {107, 80}, {90, 95}, {70, 100}, {50, 95}, {33, 80},
                            {30, 60}, {33, 40}, {50, 25}, {70, 20}, {90, 25}, {107, 40}, {110, 60}};
    const POINT triangle[] = {{20, 80}, {68, 20}, {116, 80}, {20, 80}};
    const POINT large_triangle[] = {{0, 0}, {1000000000, 2000000000}, {2000000000, 0}, {0, 0}};
    const POINT arrow[] = {{10, 60}, {100, 60}, {74, 80}, {100, 60}, {74, 40}};
    POINT reversed[COUNTOF(arrow)];
    for (int i = 0; i < COUNTOF(arrow); i++)
        reversed[i] = arrow[COUNTOF(arrow) - i - 1];

    bool line_ok = anno_recognize_stroke(line, COUNTOF(line), 1.f, &shape) && shape.tool == T_LINE;
    hash_int(hash, line_ok);
    bool rect_ok = anno_recognize_stroke(rectangle, COUNTOF(rectangle), 1.f, &shape) && shape.tool == T_RECT;
    hash_int(hash, rect_ok);
    bool ellipse_ok = anno_recognize_stroke(ellipse, COUNTOF(ellipse), 1.f, &shape) && shape.tool == T_ELLIPSE;
    hash_int(hash, ellipse_ok);
    bool circle_ok = anno_recognize_stroke(circle, COUNTOF(circle), 1.f, &shape) && shape.tool == T_ELLIPSE &&
        shape.pt[1].x - shape.pt[0].x == shape.pt[1].y - shape.pt[0].y;
    hash_int(hash, circle_ok);
    bool triangle_ok = anno_recognize_stroke(triangle, COUNTOF(triangle), 1.f, &shape) && shape.tool == T_PEN;
    hash_int(hash, triangle_ok);
    bool large_triangle_ok = anno_recognize_stroke(large_triangle, COUNTOF(large_triangle), 1.f, &shape) &&
        shape.tool == T_PEN;
    hash_int(hash, large_triangle_ok);
    bool arrow_ok = anno_recognize_stroke(arrow, COUNTOF(arrow), 1.f, &shape) && shape.tool == T_ARROW;
    hash_int(hash, arrow_ok);
    bool reverse_ok = anno_recognize_stroke(reversed, COUNTOF(reversed), 1.f, &shape) && shape.tool == T_ARROW;
    hash_int(hash, reverse_ok);
    const POINT short_line[] = {{0, 0}, {12, 0}};
    hash_int(hash, !anno_recognize_stroke(short_line, COUNTOF(short_line), 1.f, &shape));
    const POINT base_line[] = {{0, 0}, {100, 0}};
    const POINT arrow_head[] = {{100, 0}, {72, 20}, {100, 0}, {72, -20}};
    const POINT closed_arrow_head[] = {{100, 0}, {72, 20}, {72, 0}, {72, -20}, {100, 0}};
    hash_int(hash, anno_matches_arrow_head(base_line, COUNTOF(base_line), arrow_head,
                                           COUNTOF(arrow_head), 1.f));
    hash_int(hash, anno_matches_arrow_head(base_line, COUNTOF(base_line), closed_arrow_head,
                                           COUNTOF(closed_arrow_head), 1.f));
}

static void pin_merge(Hash *hash)
{
    uint32_t a[] = {0xFF010203u, 0xFF111213u};
    uint32_t b[] = {0xFF212223u, 0xFF313233u, 0xFF414243u, 0xFF515253u, 0xFF616263u, 0xFF717273u};
    uint32_t c[] = {0xFF818283u, 0xFF919293u, 0xFFA1A2A3u, 0xFFB1B2B3u};
    PinMergeItem items[] = {
        {20, 30, 1, 2, a, 0, 0},
        {10, 40, 2, 3, b, 0, 0},
        {10, 10, 2, 2, c, 0, 0},
    };
    int32_t width = 0, height = 0;
    bool arranged = pin_merge_arrange(items, COUNTOF(items), PIN_MERGE_HORIZONTAL, &width, &height);
    hash_int(hash, arranged);
    hash_int(hash, width);
    hash_int(hash, height);
    for (int i = 0; i < COUNTOF(items); i++) {
        hash_int(hash, items[i].x);
        hash_int(hash, items[i].y);
        hash_int(hash, items[i].offset_x);
        hash_int(hash, items[i].offset_y);
    }
    uint32_t output[16];
    hash_int(hash, pin_merge_render(output, width, height, items, COUNTOF(items)));
    hash_px(hash, output, (size_t)width * height);

    arranged = pin_merge_arrange(items, COUNTOF(items), PIN_MERGE_VERTICAL, &width, &height);
    hash_int(hash, arranged);
    hash_int(hash, width);
    hash_int(hash, height);
    arranged = pin_merge_arrange(items, COUNTOF(items), PIN_MERGE_GRID, &width, &height);
    hash_int(hash, arranged);
    hash_int(hash, width);
    hash_int(hash, height);
    hash_int(hash, !pin_merge_arrange(items, 1, PIN_MERGE_GRID, &width, &height));
    PinMergeItem too_wide[] = {{0, 0, 32768, 1, NULL, 0, 0}, {32768, 0, 32768, 1, NULL, 0, 0}};
    hash_int(hash, !pin_merge_arrange(too_wide, COUNTOF(too_wide), PIN_MERGE_HORIZONTAL, &width, &height));
    PinMergeItem too_large_item[] = {{0, 0, 65536, 1, NULL, 0, 0}, {0, 1, 1, 1, NULL, 0, 0}};
    hash_int(hash, !pin_merge_arrange(too_large_item, COUNTOF(too_large_item), PIN_MERGE_VERTICAL, &width, &height));
    PinMergeItem too_large[] = {{0, 0, 4097, 8192, NULL, 0, 0},
                                {4097, 0, 4097, 8192, NULL, 0, 0}};
    hash_int(hash, !pin_merge_arrange(too_large, COUNTOF(too_large), PIN_MERGE_HORIZONTAL, &width, &height));
    uint32_t untouched = 0x12345678u;
    hash_int(hash, !pin_merge_render(&untouched, 8194, 8192, too_large, COUNTOF(too_large)));
    hash_int(hash, untouched == 0x12345678u);
}

static void scroll_flat_patch_case(Hash *hash)
{
    const uint32_t blank[] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
    const uint32_t varied[] = {0xFF000000u, 0xFFFFFFFFu, 0xFF000000u, 0xFFFFFFFFu};
    const uint32_t flat[] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
    hash_int(hash, scroll_flat_patch(blank, 2, varied, 2, 2, 2));
    hash_int(hash, !scroll_flat_patch(varied, 2, blank, 2, 2, 2));
    hash_int(hash, !scroll_flat_patch(blank, 1, varied, 2, 2, 2));
    hash_int(hash, !scroll_flat_patch(NULL, 2, varied, 2, 2, 2));
    hash_px(hash, flat, COUNTOF(flat));
}

const SharedCase kS9Cases[] = {
    {"shape_recognize", shape_recognize},
    {"pin_merge", pin_merge},
    {"scroll_flat_patch", scroll_flat_patch_case},
    {NULL, NULL},
};
