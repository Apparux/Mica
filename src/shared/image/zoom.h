/* Zooming a picture's window with the wheel: how far, around which point, and how it gets there. */
#pragma once
#include "../base.h"

/* The scale kept between 5% and what a window can hold, for a w x h picture. */
float zoom_limit(int w, int h, float z);
/* The scale after a turn of the wheel: 120 is one notch and 10%, away from the user is positive.
 * It stops at 100% on the way. Touchpads send parts of a notch. */
float zoom_wheel(int w, int h, float z, int delta);

/* The point of the picture that stays where it is. Kept as a fraction of the window: measured
 * again from each frame's rounded rectangle, it would drift. */
typedef struct {
    POINT at;
    float fx, fy;
} ZoomAnchor;
void zoom_hold(ZoomAnchor *a, RECT window, POINT at);
RECT zoom_rect(const ZoomAnchor *a, int w, int h, float z);

/* One frame of the way to target, dt_ms after the last; the same speed at any frame rate.
 * False when it is as good as there: go to target itself and stop. */
bool zoom_step(int w, int h, float *z, float target, double dt_ms);
