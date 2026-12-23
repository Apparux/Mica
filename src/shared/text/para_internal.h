/* Between para.c and para_style.c. */
#pragma once
#include "para.h"

double para_log(double x);
double para_exp(double x);
double para_cos(double x);
double para_sin(double x);

typedef struct {
    short gray[3 * 32 * 64];
    unsigned short horizontal[32][64], distance[32][64];
    int histogram[256], radii[257];
} StrokeWork;

/* out: 10 numbers about the look of the line in r; zeroed before. */
void para_appearance(const Img *im, RECT r, StrokeWork *w, float *out);
