/* Lines of recognized text and where they stand, whichever engine read them. */
#pragma once
#include "../base.h"

enum { OCR_HORIZONTAL, OCR_SLANTED, OCR_VERTICAL };
typedef struct {
    RECT rc;       /* where the line is in the picture */
    float score;   /* how sure the model is, 0..1 */
    int text, len; /* its characters: chars.p[text .. text + len) */
    int row;       /* lines side by side share a row; rows count from the top */
    int direction;
    POINT quad[4]; /* local reading axis; TL, TR, BR, BL of the rectified strip */
} OcrLine;

typedef struct {
    OcrLine *line; /* in reading order */
    int n;
    Str chars;
    Str centers;   /* optional character positions, one normalized 0..65535 coordinate per UTF-16 unit */
    bool system; /* line boxes produced by Windows OCR */
    double ms_find, ms_read; /* finding the lines, reading them */
} OcrOut;

/* Shared geometry for PP-OCR and Windows OCR. */
static inline void ocr_horizontal_quad(OcrLine *l)
{
    RECT r = l->rc;
    l->direction = OCR_HORIZONTAL;
    l->quad[0] = (POINT){r.left, r.top};
    l->quad[1] = (POINT){r.right, r.top};
    l->quad[2] = (POINT){r.right, r.bottom};
    l->quad[3] = (POINT){r.left, r.bottom};
}

static inline bool ocr_cjk_letter(WCHAR c)
{
    return (c >= 0x3400 && c <= 0x9fff) || (c >= 0x3040 && c <= 0x30ff) ||
           (c >= 0xac00 && c <= 0xd7a3) || (c >= 0xf900 && c <= 0xfaff);
}

/* Reading order: top to bottom; lines that overlap by half their height are one row and go left
 * to right. Without the memory for it, false and the lines freed. */
bool ocr_arrange(OcrOut *out);

/* A picture much taller than a screen (a long screenshot) would have to be shrunk until its text
 * is too small to find. It is read in bands instead, each about a screen's worth of pixels and
 * overlapping the next: a line near a seam is whole in one of the two bands, and is taken from
 * the band whose inner part holds its middle. */
typedef struct {
    int y0, y1;   /* the rows to read */
    int from, to; /* the rows it answers for */
} OcrBand;
/* The at-th band, counted from 0; returns the next one's number, -1 after the last. */
int ocr_bands(int w, int h, int at, OcrBand *b);
/* A band's lines into the whole. cap starts at 0. False: out of memory. */
bool ocr_add_band(OcrOut *out, int *cap, const OcrBand *b, const OcrOut *part, bool locate_chars);
/* Copies a line's text (and character positions, or NULL) to the end of out. False: out of memory. */
bool ocr_take_text(OcrOut *out, OcrLine *ln, const WCHAR *chars, const WCHAR *centers);
/* The text: rows separated by CR LF; lines of one row by `between` (a space, or a
 * tab for pasting into a spreadsheet). */
void ocr_text(const OcrOut *o, WCHAR between, Str *s);
/* ocr_table.c: the lines as a table, when they stand in columns: the cells of a row
 * separated by tabs, rows by CR LF. px is the picture they were read from (its rules
 * tell the rows of a grid apart), or NULL. False, and nothing in s, when it is no table. */
bool ocr_table(const OcrOut *o, const uint32_t *px, int stride, int w, int h, Str *s);
void ocr_free(OcrOut *o);
