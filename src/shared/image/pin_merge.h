/* Layout and pixel composition for combining desktop pins. */
#pragma once
#include "../base.h"

#define PIN_MERGE_HORIZONTAL 0
#define PIN_MERGE_VERTICAL 1
#define PIN_MERGE_GRID 2

typedef struct {
    int32_t x, y, w, h;
    const uint32_t *pixels;
    int32_t offset_x, offset_y;
} PinMergeItem;

/* Sorts items into layout order and fills their canvas offsets. */
bool pin_merge_arrange(PinMergeItem *items, int32_t count, int32_t layout,
                       int32_t *width, int32_t *height);

/* Fills the canvas white and copies each item into its arranged destination. */
bool pin_merge_render(uint32_t *pixels, int32_t width, int32_t height,
                      const PinMergeItem *items, int32_t count);
