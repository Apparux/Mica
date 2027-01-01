#include "pin_merge.h"

static bool item_before(const PinMergeItem *a, const PinMergeItem *b, bool horizontal)
{
    if (horizontal) {
        if (a->x != b->x)
            return a->x < b->x;
        return a->y < b->y;
    }
    if (a->y != b->y)
        return a->y < b->y;
    return a->x < b->x;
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

bool pin_merge_arrange(PinMergeItem *items, int32_t count, int32_t layout,
                       int32_t *width, int32_t *height)
{
    if (!items || !width || !height || !valid_size(items, count) ||
        (layout != PIN_MERGE_HORIZONTAL && layout != PIN_MERGE_VERTICAL && layout != PIN_MERGE_GRID))
        return false;
    bool horizontal = layout == PIN_MERGE_HORIZONTAL;
    sort_items(items, count, horizontal);

    int32_t max_w = 0, max_h = 0;
    int64_t sum_w = 0, sum_h = 0;
    for (int32_t i = 0; i < count; i++) {
        max_w = MAXI(max_w, items[i].w);
        max_h = MAXI(max_h, items[i].h);
        sum_w += items[i].w;
        sum_h += items[i].h;
    }
    int32_t cols = 1, rows = 1;
    if (layout == PIN_MERGE_GRID) {
        while ((int64_t)cols * cols < count)
            cols++;
        rows = (count + cols - 1) / cols;
    }
    int64_t canvas_w = layout == PIN_MERGE_HORIZONTAL ? sum_w :
                       layout == PIN_MERGE_VERTICAL ? max_w : (int64_t)max_w * cols;
    int64_t canvas_h = layout == PIN_MERGE_HORIZONTAL ? max_h :
                       layout == PIN_MERGE_VERTICAL ? sum_h : (int64_t)max_h * rows;
    if (canvas_w > 65535 || canvas_h > 65535 || canvas_w * canvas_h > 64ll * 1024 * 1024)
        return false;

    int64_t offset = 0;
    for (int32_t i = 0; i < count; i++) {
        if (layout == PIN_MERGE_HORIZONTAL) {
            items[i].offset_x = (int32_t)offset;
            items[i].offset_y = (max_h - items[i].h) / 2;
            offset += items[i].w;
            continue;
        }
        if (layout == PIN_MERGE_VERTICAL) {
            items[i].offset_x = (max_w - items[i].w) / 2;
            items[i].offset_y = (int32_t)offset;
            offset += items[i].h;
            continue;
        }
        int32_t col = i % cols, row = i / cols;
        items[i].offset_x = col * max_w + (max_w - items[i].w) / 2;
        items[i].offset_y = row * max_h + (max_h - items[i].h) / 2;
    }
    *width = (int32_t)canvas_w;
    *height = (int32_t)canvas_h;
    return true;
}

bool pin_merge_render(uint32_t *pixels, int32_t width, int32_t height,
                      const PinMergeItem *items, int32_t count)
{
    if (!pixels || !items || width < 1 || height < 1 || width > 65535 || height > 65535 ||
        (int64_t)width * height > 64ll * 1024 * 1024 || count < 2 || count > 4096)
        return false;
    for (int32_t i = 0; i < count; i++) {
        const PinMergeItem *item = &items[i];
        if (!item->pixels || item->w < 1 || item->h < 1 || item->offset_x < 0 || item->offset_y < 0 ||
            item->offset_x > width - item->w || item->offset_y > height - item->h)
            return false;
    }
    memset(pixels, 0xFF, (size_t)width * (size_t)height * sizeof *pixels);
    for (int32_t i = 0; i < count; i++) {
        const PinMergeItem *item = &items[i];
        for (int32_t y = 0; y < item->h; y++)
            memcpy(pixels + (size_t)(item->offset_y + y) * (size_t)width + item->offset_x,
                   item->pixels + (size_t)y * (size_t)item->w, (size_t)item->w * sizeof *pixels);
    }
    return true;
}
