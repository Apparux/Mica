/* Pure lossless discrete image transforms and rotation window geometry for pins.
 * Kept free of window/DWM/OCR dependencies so unit checks can link it directly. */
#include "pin/pin_internal.h"

enum { PIN_XFORM_TILE = 32 };

bool pin_img_rotate_90(const Img *src, Img *dst, bool cw)
{
    if (!src || !dst || !src->px || src->w <= 0 || src->h <= 0)
        return false;
    int w = src->w, h = src->h;
    if (src->dc)
        GdiFlush();
    if (!img_create(dst, h, w))
        return false;
    const uint32_t *sp = src->px;
    uint32_t *dp = dst->px;
    for (int by = 0; by < h; by += PIN_XFORM_TILE) {
        int ey = MINI(by + PIN_XFORM_TILE, h);
        for (int bx = 0; bx < w; bx += PIN_XFORM_TILE) {
            int ex = MINI(bx + PIN_XFORM_TILE, w);
            if (cw) {
                for (int y = by; y < ey; y++) {
                    const uint32_t *srow = sp + (size_t)y * (size_t)w;
                    int dx = h - 1 - y;
                    for (int x = bx; x < ex; x++)
                        dp[(size_t)x * (size_t)h + (size_t)dx] = srow[x];
                }
            } else {
                for (int y = by; y < ey; y++) {
                    const uint32_t *srow = sp + (size_t)y * (size_t)w;
                    for (int x = bx; x < ex; x++)
                        dp[(size_t)(w - 1 - x) * (size_t)h + (size_t)y] = srow[x];
                }
            }
        }
    }
    return true;
}

void pin_img_flip_h(Img *img)
{
    if (!img || !img->px || img->w <= 1 || img->h <= 0)
        return;
    if (img->dc)
        GdiFlush();
    int w = img->w, h = img->h, half = w / 2;
    for (int y = 0; y < h; y++) {
        uint32_t *row = img->px + (size_t)y * (size_t)w;
        for (int x = 0; x < half; x++) {
            uint32_t tmp = row[x];
            row[x] = row[w - 1 - x];
            row[w - 1 - x] = tmp;
        }
    }
}

void pin_img_flip_v(Img *img)
{
    if (!img || !img->px || img->w <= 0 || img->h <= 1)
        return;
    if (img->dc)
        GdiFlush();
    int w = img->w, h = img->h, half = h / 2;
    for (int y = 0; y < half; y++) {
        uint32_t *top = img->px + (size_t)y * (size_t)w;
        uint32_t *bot = img->px + (size_t)(h - 1 - y) * (size_t)w;
        for (int x = 0; x < w; x++) {
            uint32_t tmp = top[x];
            top[x] = bot[x];
            bot[x] = tmp;
        }
    }
}

/* Keep the pin centered while rotating 90 degrees. Single-monitor pins clamp cleanly
 * into work (even when oversized, where work.right - nw < work.left); multi-monitor
 * spanning pins only keep their center reachable inside work. */
RECT pin_rotate_rect(RECT cur, int nw, int nh, RECT work, bool single_mon)
{
    int cx = cur.left + (cur.right - cur.left) / 2;
    int cy = cur.top + (cur.bottom - cur.top) / 2;
    int nx = cx - nw / 2;
    int ny = cy - nh / 2;
    if (!rect_empty(&work)) {
        int ww = work.right - work.left;
        int wh = work.bottom - work.top;
        if (single_mon) {
            if (nw <= ww)
                nx = CLAMPI(nx, work.left, work.right - nw);
            else
                nx = CLAMPI(nx, work.right - nw, work.left);
            if (nh <= wh)
                ny = CLAMPI(ny, work.top, work.bottom - nh);
            else
                ny = CLAMPI(ny, work.bottom - nh, work.top);
        } else {
            int clx = CLAMPI(cx, work.left, work.right - 1);
            int cly = CLAMPI(cy, work.top, work.bottom - 1);
            nx = clx - nw / 2;
            ny = cly - nh / 2;
        }
    }
    return (RECT){nx, ny, nx + nw, ny + nh};
}
