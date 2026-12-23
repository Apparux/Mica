/* A picture at another size. A slice of a scaled picture is the same pixels as that part of the
 * whole, so a window can repaint only what changed. All results are opaque. */
#pragma once
#include "../base.h"

/* Would the picture be scaled at w x h, and is that too big to filter while it is being dragged? */
bool pin_scale_preview(const Img *src, int w, int h);
/* Is pin_resample the right one for w x h? Otherwise pin_resample_fast, or the system's own. */
bool pin_scale_filtered(const Img *src, int w, int h);

/* At rest: bicubic, the best looking. dst is the part of the w x h picture at (left, top). */
bool pin_resample(const Img *src, int w, int h, Img *dst, int left, int top);

/* While moving: bilinear from halved copies of the picture, which are made when first needed and
 * kept in mip (zeroed at first) until the picture changes. */
typedef struct {
    uint32_t *px;
    int w, h;
} PinMip;
bool pin_resample_fast(const Img *src, PinMip mip[3], int w, int h, uint32_t *dst_px, int dst_stride, int left,
                       int top, int slice_w, int slice_h);
void pin_mip_free(PinMip mip[3]);
