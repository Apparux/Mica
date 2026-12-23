/* Which recognized lines belong to one paragraph: everything around the line2para network.
 *
 * The network scores pairs of nearby lines from where they stand and how they look; positive
 * and negative scores then split the lines into groups. How to use it:
 *   para_open; when w.e is not 0: para_inputs, and run the network; para_ids; para_close.
 * The network's inputs and output, with their shapes:
 *   node_features {n, 3}   pair_index {2, e} (int64)   geometry {e, 2, 12}
 *   style {e, 6}           layout {e, 7}               logits {e} (the output) */
#pragma once
#include "../ocr/ocr_lines.h"

#define PARA_MAX_LINES 256

typedef struct {
    int n, e; /* lines, and pairs worth scoring */
    float *node, *geometry, *style, *layout, *logits;
    int64_t *index;
    struct ParaLine *line;
    struct ParaEdge *edge;
    uint8_t *pair;
} ParaWork;

/* Finds the pairs. False: no lines, too many, or no memory. */
bool para_open(ParaWork *w, const OcrOut *ocr);
/* Fills the inputs from the picture the lines were read from. stopped (may be NULL) is asked now
 * and then whether to give up; false then, and without memory. */
bool para_inputs(ParaWork *w, const Img *image, bool (*stopped)(void *), void *arg);
/* The paragraph of each line, numbered from 0 in the order of their first lines. */
void para_ids(ParaWork *w, int *ids);
void para_close(ParaWork *w);
