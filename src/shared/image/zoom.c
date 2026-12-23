/* See zoom.h. */
#include "zoom.h"
#include <math.h>

#define NOTCH 120
#define EASE_TAU_MS 38.0

/* exp(-u) for u in [0, 1.4] without the C library: halve once and square 5th-order Taylor. */
static double fast_exp_neg(double u)
{
    if (u <= 0.0) return 1.0;
    double x = u * 0.5;
    double e = 1.0 - x * (1.0 - x * (0.5 - x * ((1.0 / 6.0) - x * ((1.0 / 24.0) - x * (1.0 / 120.0)))));
    return e > 0.0 ? e * e : 0.0;
}

float zoom_limit(int w, int h, float z)
{
    float maxz = fminf(16.f, 16000.f / (float)MAXI(w, h));
    return fmaxf(.05f, fminf(z, maxz));
}

float zoom_wheel(int w, int h, float z, int delta)
{
    /* Preserve exact detents, including the stop at 100%. A precision wheel
     * can send several fractions of a detent, or several detents at once. */
    int units = delta > 0 ? delta : -delta;
    while (units >= NOTCH) {
        float next = z * (delta > 0 ? 1.1f : 1.f / 1.1f);
        if ((z < 1.f && next > 1.f) || (z > 1.f && next < 1.f) || fabsf(next - 1.f) < .02f)
            next = 1.f;
        z = zoom_limit(w, h, next);
        units -= NOTCH;
    }
    if (units) {
        /* exp(log(1.1) * fraction), with |x| < 0.096 and no powf. */
        float x = .09531018f * units / NOTCH;
        float f = 1.f + x * (1.f + x * (.5f + x * (1.f/6.f + x/24.f)));
        z = zoom_limit(w, h, delta > 0 ? z * f : z / f);
        if (fabsf(z - 1.f) < .0001f) z = 1.f;
    }
    return z;
}

void zoom_hold(ZoomAnchor *a, RECT window, POINT at)
{
    int w = MAXI(1, window.right - window.left), h = MAXI(1, window.bottom - window.top);
    /* Keep the subpixel anchor even across separate gestures, unless the
     * pointer or window moved. Re-measuring a rounded half-pixel shifts the
     * image on the return trip between odd and even dimensions. */
    if (at.x != a->at.x || at.y != a->at.y || at.x - window.left != lroundf(a->fx * w) ||
        at.y - window.top != lroundf(a->fy * h)) {
        a->at = at;
        a->fx = (float)(at.x - window.left) / w;
        a->fy = (float)(at.y - window.top) / h;
    }
}

RECT zoom_rect(const ZoomAnchor *a, int w, int h, float z)
{
    w = MAXI(8, (int)lroundf(w * z));
    h = MAXI(8, (int)lroundf(h * z));
    int x = a->at.x - (int)lroundf(a->fx * w), y = a->at.y - (int)lroundf(a->fy * h);
    return (RECT){x, y, x + w, y + h};
}

bool zoom_step(int w, int h, float *z, float target, double dt_ms)
{
    double dt = dt_ms < 0.5 ? 0.5 : dt_ms > 50.0 ? 50.0 : dt_ms;
    double k = 1.0 - fast_exp_neg(dt / EASE_TAU_MS);
    *z = (float)((double)*z + ((double)target - (double)*z) * k);
    float rem = fabsf(target - *z);
    return rem * (float)MAXI(w, h) >= 0.45f || rem >= 0.002f;
}
