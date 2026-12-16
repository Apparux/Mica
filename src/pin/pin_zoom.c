/* Wheel input changes the destination, not the window size. Only the UI
 * thread touches the pin; one clock wakeup requests the next visible frame. */
#include "pin/pin_internal.h"
#include <math.h>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

#define FRAME_MS (1000.0 / 120.0)
#define EASE_MS 116.0

static float limit_zoom(const Pin *p, float z)
{
    float maxz = fminf(16.f, 16000.f / (float)MAXI(p->img.w, p->img.h));
    return fmaxf(.05f, fminf(z, maxz));
}

static float wheel_target(const Pin *p, float z, int delta)
{
    /* Preserve exact detents, including the stop at 100%. A precision wheel
     * can send several fractions of a detent, or several detents at once. */
    int units = delta > 0 ? delta : -delta;
    while (units >= WHEEL_DELTA) {
        float next = z * (delta > 0 ? 1.1f : 1.f / 1.1f);
        if ((z < 1.f && next > 1.f) || (z > 1.f && next < 1.f) || fabsf(next - 1.f) < .02f)
            next = 1.f;
        z = limit_zoom(p, next);
        units -= WHEEL_DELTA;
    }
    if (units) {
        /* exp(log(1.1) * fraction), with |x| < 0.096 and no CRT powf. */
        float x = .09531018f * units / WHEEL_DELTA;
        float f = 1.f + x * (1.f + x * (.5f + x * (1.f/6.f + x/24.f)));
        z = limit_zoom(p, delta > 0 ? z * f : z / f);
        if (fabsf(z - 1.f) < .0001f) z = 1.f;
    }
    return z;
}

static void apply_zoom(Pin *p, float z)
{
    const PinWheel *wheel = &p->wheel;
    int w = MAXI(8, (int)lroundf(p->img.w * z));
    int h = MAXI(8, (int)lroundf(p->img.h * z));
    /* Reuse the original fractional anchor, not the rounded rectangle from
     * the previous frame. Otherwise subpixel errors accumulate as drift. */
    int x = wheel->anchor.x - (int)lroundf(wheel->fx * w);
    int y = wheel->anchor.y - (int)lroundf(wheel->fy * h);
    pin_resize_zoom(p, z, x, y, w, h);
}

void pin_zoom_reset(Pin *p)
{
    RECT r;
    GetWindowRect(p->hwnd, &r);
    p->wheel.anchor = (POINT){r.left, r.top};
    p->wheel.fx = p->wheel.fy = 0.f;
    apply_zoom(p, limit_zoom(p, 1.f));
}

static void CALLBACK request_frame(PTP_CALLBACK_INSTANCE instance, void *context, PTP_WAIT wait, TP_WAIT_RESULT result)
{
    PostMessageW((HWND)context, WM_PIN_ZOOM_FRAME, (WPARAM)wait, 0);
}

void pin_wheel_cancel(Pin *p)
{
    PinWheel *wheel = &p->wheel;
    KillTimer(p->hwnd, PIN_TIMER_REST);
    if (!wheel->wait) return;
    SetThreadpoolWait(wheel->wait, NULL, NULL);
    WaitForThreadpoolWaitCallbacks(wheel->wait, TRUE);
    CloseThreadpoolWait(wheel->wait);
    CloseHandle(wheel->clock);
    wheel->wait = NULL;
    wheel->clock = NULL;
}

static bool begin_motion(Pin *p)
{
    BOOL animate = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animate, 0);
    if (!animate) return false;

    PinWheel *wheel = &p->wheel;
    DWORD access = TIMER_MODIFY_STATE | SYNCHRONIZE;
    wheel->clock = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, access);
    if (!wheel->clock) wheel->clock = CreateWaitableTimerExW(NULL, NULL, 0, access);
    if (!wheel->clock) return false;
    wheel->wait = CreateThreadpoolWait(request_frame, p->hwnd, NULL);
    if (!wheel->wait) {
        CloseHandle(wheel->clock);
        wheel->clock = NULL;
        return false;
    }
    return true;
}

static void finish_motion(Pin *p)
{
    pin_wheel_cancel(p);
    apply_zoom(p, p->wheel.target);
    /* Leave the layer in place briefly across adjacent wheel gestures. */
    if (!SetTimer(p->hwnd, PIN_TIMER_REST, 80, NULL))
        SendMessageW(p->hwnd, WM_TIMER, PIN_TIMER_REST, 0);
}

void pin_wheel_tick(Pin *p)
{
    PinWheel *wheel = &p->wheel;
    double now = now_ms();
    double left = wheel->end_ms - now;
    if (left <= 0. || wheel->target == p->zoom) {
        finish_motion(p);
        return;
    }

    /* Quadratic ease-out from the last displayed frame. Retargeting changes
     * only the destination and deadline; it never queues another animation. */
    double ratio = left / (wheel->end_ms - wheel->last_ms);
    float z = wheel->target + (p->zoom - wheel->target) * (float)(ratio * ratio);
    wheel->last_ms = now;
    apply_zoom(p, z);

    /* Charge rendering to this frame. Skip missed slots rather than posting
     * work faster than large bitmaps can be shown. No process-wide tick change. */
    double delay = FRAME_MS - (now_ms() - now);
    LARGE_INTEGER due = {.QuadPart = -(LONGLONG)((delay > 1. ? delay : 1.) * 10000.)};
    if (!SetWaitableTimer(wheel->clock, &due, 0, NULL, NULL, FALSE)) {
        finish_motion(p);
        return;
    }
    SetThreadpoolWait(wheel->wait, wheel->clock, NULL);
}

void pin_wheel_input(Pin *p, int delta, POINT anchor)
{
    PinWheel *wheel = &p->wheel;
    bool active = wheel->wait != NULL;
    RECT r;
    GetWindowRect(p->hwnd, &r);
    int w = MAXI(1, r.right - r.left), h = MAXI(1, r.bottom - r.top);
    /* Keep the subpixel anchor even across separate gestures, unless the
     * pointer or window moved. Re-measuring a rounded half-pixel shifts the
     * image on the return trip between odd and even dimensions. */
    if (anchor.x != wheel->anchor.x || anchor.y != wheel->anchor.y ||
        anchor.x - r.left != lroundf(wheel->fx * w) || anchor.y - r.top != lroundf(wheel->fy * h)) {
        wheel->anchor = anchor;
        wheel->fx = (float)(anchor.x - r.left) / w;
        wheel->fy = (float)(anchor.y - r.top) / h;
    }
    wheel->target = wheel_target(p, active ? wheel->target : p->zoom, delta);
    double now = now_ms();
    wheel->end_ms = now + EASE_MS;
    if (active) return;
    KillTimer(p->hwnd, PIN_TIMER_REST);
    if (!begin_motion(p)) {
        finish_motion(p);
        return;
    }
    wheel->last_ms = now - FRAME_MS;
    pin_wheel_tick(p);
}
