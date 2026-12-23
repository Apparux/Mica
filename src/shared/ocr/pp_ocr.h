/* PP-OCR without the networks: what goes in, and what their answers mean.
 *
 * Two networks do the work. The detector takes the whole picture and returns, for every pixel,
 * how likely it is to be text; connected regions of likely pixels are the lines. The recognizer
 * takes one line scaled to 48 pixels high and returns, for every 8 pixels of width, a probability
 * for each character it knows; the best character of each step, with repeats and blanks dropped,
 * is the text (CTC).
 *
 * For one picture (or one band of a tall one, see ocr_bands):
 *   pp_det_input  -> run the detector on {1, 3, H, W} -> pp_det_boxes
 *   per line, on any thread that has a PpScratch of its own:
 *     pp_rec_input -> run the recognizer on {1, 3, PP_REC_H, *width} -> pp_rec_text
 *   per line, on one thread: pp_rec_keep; then ocr_arrange.
 * A false or NULL answer always means that memory ran out. */
#pragma once
#include "ocr_lines.h"

enum {
    PP_DET_PAD = 16, /* margin around the picture, so text at its edge is still found */
    PP_REC_H = 48,
    PP_MAX_BOXES = 4000,
};
#define PP_TEXT_SCORE 0.5f /* a line is kept when its characters average above this */

/* One line as the detector found it. */
typedef struct {
    int l, t, r, b; /* in the picture */
    float score;
    int direction, length, thickness;
    POINT quad[4];
} PpBox;

/* The detector's input; mem_free t. */
typedef struct {
    float *t;    /* 3 planes (blue, green, red) of W x H */
    int W, H;    /* multiples of 32 */
    int sw, sh;  /* the picture inside, after scaling, at (PP_DET_PAD, PP_DET_PAD) */
    float scale; /* <= 1 */
} PpDetIn;

/* The characters the recognizer knows, UTF-8, one per line: borrowed text and where each starts. */
typedef struct {
    const char *text;
    int *at; /* at[n] is the end */
    int n;
} PpDict;

/* What one reading thread keeps between lines, so nothing is allocated per line. Starts zeroed. */
typedef struct {
    float *t;     /* the recognizer's input */
    size_t tcap;  /* in floats */
    int *map;     /* resize_map's two arrays */
    int mapcap;
    Str chars;    /* the text of the lines this thread read */
    Str centers;
    int W, rw;    /* the input's width, and how much of it is the line */
} PpScratch;

/* screen: the scaling of the screen the picture is from (1 = 100%). */
float pp_det_scale(int w, int h, float screen);
bool pp_det_input(const uint32_t *px, int stride, int w, int h, float scale, PpDetIn *d);
/* p: the detector's map, H rows of W. out: room for PP_MAX_BOXES. Returns how many there are. */
int pp_det_boxes(const float *p, const PpDetIn *d, int w, int h, PpBox *out);

bool pp_dict_open(PpDict *d, const char *text);
void pp_dict_free(PpDict *d);

/* The line as three planes of PP_REC_H rows of *width floats; they are the scratch's. */
const float *pp_rec_input(PpScratch *sc, const uint32_t *px, int stride, const PpBox *b, int *width);
/* p: the recognizer's answer to the input made last, T steps of C probabilities. The text goes
 * to sc->chars, with character positions in sc->centers when wanted. */
bool pp_rec_text(PpScratch *sc, const PpDict *dict, const PpBox *b, const float *p, int T, int C, bool locate_chars,
                 OcrLine *ln);
/* The line into out, if it is sure enough; out->line has room for one per box. */
bool pp_rec_keep(const PpScratch *sc, const OcrLine *ln, bool locate_chars, OcrOut *out);
void pp_scratch_free(PpScratch *sc);
