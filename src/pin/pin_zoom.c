/* Wheel input changes the destination, not the window size. Only the UI
 * thread touches the pin; one clock wakeup requests the next visible frame. */
#include "pin/pin_internal.h"

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

#define EASE_MAX_MS 180.0
#define REST_MS 100

static double monitor_frame_ms(HWND hwnd)
{
    HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFOEXW mi = {{sizeof mi}};
    DEVMODEW dm = {.dmSize = sizeof dm};
    if (GetMonitorInfoW(mon, (MONITORINFO *)&mi) &&
        EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) &&
        dm.dmDisplayFrequency >= 30 && dm.dmDisplayFrequency <= 360) {
        double ms = 1000.0 / (double)dm.dmDisplayFrequency;
        return ms < 4.0 ? 4.0 : (ms > 16.7 ? 16.7 : ms);
    }
    return 1000.0 / 60.0;
}

static void apply_zoom(Pin *p, float z)
{
    RECT r = zoom_rect(&p->wheel.hold, p->img.w, p->img.h, z);
    pin_resize_zoom(p, z, r.left, r.top, r.right - r.left, r.bottom - r.top);
}

void pin_zoom_reset(Pin *p)
{
    RECT r;
    GetWindowRect(p->hwnd, &r);
    p->wheel.hold = (ZoomAnchor){{r.left, r.top}, 0.f, 0.f};
    apply_zoom(p, zoom_limit(p->img.w, p->img.h, 1.f));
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
    if (!SetTimer(p->hwnd, PIN_TIMER_REST, REST_MS, NULL))
        SendMessageW(p->hwnd, WM_TIMER, PIN_TIMER_REST, 0);
}

void pin_wheel_tick(Pin *p)
{
    PinWheel *wheel = &p->wheel;
    double now = now_ms();
    if (now >= wheel->end_ms || wheel->target == p->zoom) {
        finish_motion(p);
        return;
    }

    float z = p->zoom;
    if (!zoom_step(p->img.w, p->img.h, &z, wheel->target, now - wheel->last_ms)) {
        finish_motion(p);
        return;
    }
    wheel->last_ms = now;
    apply_zoom(p, z);

    /* Charge rendering to this frame and pace to the active monitor's refresh interval. */
    double delay = wheel->frame_ms - (now_ms() - now);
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
    zoom_hold(&wheel->hold, r, anchor);
    wheel->target = zoom_wheel(p->img.w, p->img.h, active ? wheel->target : p->zoom, delta);
    double now = now_ms();
    wheel->end_ms = now + EASE_MAX_MS;
    if (active) return;
    KillTimer(p->hwnd, PIN_TIMER_REST);
    if (!begin_motion(p)) {
        finish_motion(p);
        return;
    }
    wheel->frame_ms = monitor_frame_ms(p->hwnd);
    wheel->last_ms = now - wheel->frame_ms;
    pin_wheel_tick(p);
}
