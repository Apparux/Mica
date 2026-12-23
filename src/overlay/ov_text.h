/* 2x supersampled grayscale text measurement and rendering for screenshot annotations. */
#pragma once
#include "core/common.h"
#include "shared/draw/draw.h"

#ifndef TEXT_BOLD
#define TEXT_BOLD        1
#define TEXT_ITALIC      2
#define TEXT_UNDERLINE   4
#define TEXT_STYLE_MASK  7
#define TEXT_PX_MASK     0xFFFF
#define TEXT_STYLE_SHIFT 16
#endif
#ifndef TEXT_FONT_MASK
#define TEXT_FONT_MASK   0x1FFF
#define TEXT_FONT_SHIFT  19
#endif

static inline int ov_text_pack(int px, int style, uint16_t font_id)
{
    uint32_t v = ((uint32_t)px & (uint32_t)TEXT_PX_MASK) |
                 (((uint32_t)style & (uint32_t)TEXT_STYLE_MASK) << TEXT_STYLE_SHIFT) |
                 (((uint32_t)font_id & (uint32_t)TEXT_FONT_MASK) << TEXT_FONT_SHIFT);
    int r;
    memcpy(&r, &v, sizeof r);
    return r;
}

static inline int ov_text_pack_sf(int style, uint16_t font_id)
{
    return (style & TEXT_STYLE_MASK) | (((int)font_id & TEXT_FONT_MASK) << 3);
}

/* 32-slot LRU font caches (1x and 2x) keyed on (px, style_and_font, ui_gen_if_default). */
HFONT ov_text_get_font(int px, int style_and_font);
HFONT ov_text_get_font_2x(int px, int style_and_font);
void ov_text_free(void);

/* 2x-consistent layout metrics (matching ov_text_draw with zero caret/selection drift). */
RECT ov_text_box(HDC mdc, const WCHAR *t, int n, POINT pos, int px_packed, POINT *caret, int *line_h);
int ov_text_index_at(HDC mdc, const WCHAR *t, int len, POINT pos, int px_packed, POINT p);

/* 2x supersampled grayscale renderers (write opaque alpha 0xFF onto 32bpp DIBs). */
void ov_text_draw(HDC dc, const WCHAR *t, int n, POINT pos, int px_packed, uint32_t color);
void ov_text_draw_face(HDC dc, const WCHAR *t, int n, POINT pos, int px, int style, const WCHAR *face, uint32_t color);
void ov_text_draw_centered(HDC dc, const WCHAR *t, int n, RECT rc, int px, int style, const WCHAR *face,
                           uint32_t color);
void ov_text_sel_paint(const Surf *s, HDC dc, HDC mdc, const WCHAR *t, int len, POINT pos, int px_packed, int caret,
                       int anchor);
