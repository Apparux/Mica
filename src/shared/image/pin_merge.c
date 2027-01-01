#include "pin_merge.h"

static bool item_before(const PinMergeItem *a, const PinMergeItem *b, bool horizontal)
{
    if (horizontal && a->x != b->x)
        return a->x < b->x;
    if (!horizontal && a->y != b->y)
        return a->y < b->y;
    return horizontal ? a->y < b->y : a->x < b->x;
}

static void sort_items(PinMergeItem *items, int32_t count, bool horizontal)
{
    for (int32_t i = 1; i < count; i++) {
        PinMergeItem item = items[i];
        int32_t at = i;
        while (at > 0 && item_before(&item, &items[at - 1], horizontal)) {
            items[at] = items[at - 1];
            at--;
        }
        items[at] = item;
    }
}

static bool valid_size(const PinMergeItem *items, int32_t count)
{
    if (count < 2 || count > 4096)
        return false;
    for (int32_t i = 0; i < count; i++)
        if (items[i].w < 1 || items[i].h < 1 || items[i].w > 65535 || items[i].h > 65535)
            return false;
    return true;
}

static bool valid_canvas(int64_t width, int64_t height)
{
    return width <= 65535 && height <= 65535 && width * height <= 64ll * 1024 * 1024;
}

static bool arrange_horizontal(PinMergeItem *items, int32_t count,
                               int32_t *width, int32_t *height)
{
    int32_t max_h = 0;
    int64_t sum_w = 0;
    for (int32_t i = 0; i < count; i++) {
        if (items[i].h > max_h)
            max_h = items[i].h;
        sum_w += items[i].w;
    }
    if (!valid_canvas(sum_w, max_h))
        return false;

    int64_t offset = 0;
    for (int32_t i = 0; i < count; i++) {
        items[i].offset_x = (int32_t)offset;
        items[i].offset_y = (max_h - items[i].h) / 2;
        offset += items[i].w;
    }
    *width = (int32_t)sum_w;
    *height = max_h;
    return true;
}

static bool arrange_vertical(PinMergeItem *items, int32_t count,
                             int32_t *width, int32_t *height)
{
    int32_t max_w = 0;
    int64_t sum_h = 0;
    for (int32_t i = 0; i < count; i++) {
        if (items[i].w > max_w)
            max_w = items[i].w;
        sum_h += items[i].h;
    }
    if (!valid_canvas(max_w, sum_h))
        return false;

    int64_t offset = 0;
    for (int32_t i = 0; i < count; i++) {
        items[i].offset_x = (max_w - items[i].w) / 2;
        items[i].offset_y = (int32_t)offset;
        offset += items[i].h;
    }
    *width = max_w;
    *height = (int32_t)sum_h;
    return true;
}

static bool arrange_grid(PinMergeItem *items, int32_t count,
                         int32_t *width, int32_t *height)
{
    int32_t max_w = 0;
    int32_t max_h = 0;
    for (int32_t i = 0; i < count; i++) {
        if (items[i].w > max_w)
            max_w = items[i].w;
        if (items[i].h > max_h)
            max_h = items[i].h;
    }
    int32_t columns = 1;
    while ((int64_t)columns * columns < count)
        columns++;
    int32_t rows = (count + columns - 1) / columns;
    int64_t canvas_w = (int64_t)max_w * columns;
    int64_t canvas_h = (int64_t)max_h * rows;
    if (!valid_canvas(canvas_w, canvas_h))
        return false;

    for (int32_t i = 0; i < count; i++) {
        int32_t column = i % columns;
        int32_t row = i / columns;
        int32_t cell_x = column * max_w;
        int32_t cell_y = row * max_h;
        items[i].offset_x = cell_x + (max_w - items[i].w) / 2;
        items[i].offset_y = cell_y + (max_h - items[i].h) / 2;
    }
    *width = (int32_t)canvas_w;
    *height = (int32_t)canvas_h;
    return true;
}

bool pin_merge_arrange(PinMergeItem *items, int32_t count, int32_t layout,
                       int32_t *width, int32_t *height)
{
    if (!items || !width || !height || !valid_size(items, count))
        return false;
    if (layout == PIN_MERGE_HORIZONTAL) {
        sort_items(items, count, true);
        return arrange_horizontal(items, count, width, height);
    }
    if (layout == PIN_MERGE_VERTICAL) {
        sort_items(items, count, false);
        return arrange_vertical(items, count, width, height);
    }
    if (layout == PIN_MERGE_GRID) {
        sort_items(items, count, false);
        return arrange_grid(items, count, width, height);
    }
    return false;
}

static bool valid_render(const uint32_t *pixels, int32_t width, int32_t height,
                         const PinMergeItem *items, int32_t count)
{
    if (!pixels || !items || width < 1 || height < 1 ||
        !valid_canvas(width, height) || !valid_size(items, count))
        return false;
    for (int32_t i = 0; i < count; i++) {
        const PinMergeItem *item = &items[i];
        if (!item->pixels || item->offset_x < 0 || item->offset_y < 0 ||
            item->offset_x > width - item->w || item->offset_y > height - item->h)
            return false;
    }
    return true;
}

static void fill_white(uint32_t *pixels, int32_t width, int32_t height)
{
    size_t count = (size_t)width * (size_t)height;
    memset(pixels, 0xFF, count * sizeof *pixels);
}

static void copy_item(uint32_t *pixels, int32_t width, const PinMergeItem *item)
{
    for (int32_t y = 0; y < item->h; y++) {
        size_t target = (size_t)(item->offset_y + y) * (size_t)width + (size_t)item->offset_x;
        size_t source = (size_t)y * (size_t)item->w;
        memcpy(pixels + target, item->pixels + source, (size_t)item->w * sizeof *pixels);
    }
}

bool pin_merge_render(uint32_t *pixels, int32_t width, int32_t height,
                      const PinMergeItem *items, int32_t count)
{
    if (!valid_render(pixels, width, height, items, count))
        return false;
    fill_white(pixels, width, height);
    for (int32_t i = 0; i < count; i++)
        copy_item(pixels, width, &items[i]);
    return true;
}
