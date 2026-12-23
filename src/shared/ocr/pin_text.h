/* Live text belongs to the original image, independent of its window size. */
#pragma once
#include "ocr_lines.h"

#define PIN_OCR_WIRE_LIMIT (4u * 1024 * 1024)
#define PIN_OCR_MAX_LINES 4000
#define PIN_OCR_MAX_CHARS 131072
#define PIN_OCR_SYSTEM 1u

typedef struct {
    RECT rc;
    POINT quad[4];
    int32_t text, len, row, direction;
} PinOcrLine;

typedef struct {
    int32_t pin_id, nlines, nchars;
    uint32_t flags;
    PinOcrLine lines[]; /* then nchars WCHARs and nchars uint16_t centers */
} PinOcrWire;

typedef struct PinText PinText;
typedef struct { int line, ch; } PinPos; /* UTF-16 gap in reading order */

PinOcrWire *pin_text_pack(int id, const OcrOut *out, size_t *size);
PinText *pin_text_from_wire(const void *data, size_t size);
void pin_text_free(PinText *t);
bool pin_text_hit(const PinText *t, float x, float y);
bool pin_text_locate(const PinText *t, float x, float y, bool snap, PinPos *pos);
bool pin_text_locate_pad(const PinText *t, float x, float y, float pad_x, float pad_y, bool snap, PinPos *pos);
bool pin_text_word_range(const PinText *t, float x, float y, PinPos *start, PinPos *end);
int pin_text_range_quads(const PinText *t, PinPos anchor, PinPos focus, POINT (*out)[4], int max_quads,
                         float pad_x, float pad_y);
void pin_text_select(PinText *t, PinPos anchor, PinPos focus);
void pin_text_extend(PinText *t, PinPos focus);
void pin_text_clear_sel(PinText *t);
void pin_text_select_all(PinText *t);
bool pin_text_has_sel(const PinText *t);
bool pin_text_copy_sel(const PinText *t, Str *out);
RECT pin_text_sel_bounds(const PinText *t);
int pin_text_sel_quads(const PinText *t, const POINT (**quads)[4]);
