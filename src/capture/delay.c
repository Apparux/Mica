/* Delayed screenshot countdown:
 *   show_ui = true  -> non-activating top-center circular badge styled after rec.c,
 *                      with smooth clockwise progress arc, left-click capture, right-click/Esc cancel
 *   show_ui = false -> silent timer for headless CLI capture (--full / --window / --rect). */
#include "capture/delay.h"
#include "shared/draw/draw.h"
#include "core/lang.h"
#include <dwmapi.h>
#include <math.h>
#include <windowsx.h>
#include <xmmintrin.h>

#define DELAY_CD_CLASS     L"Mica.delay.cd"
#define DELAY_TIP_CLASS    L"Mica.delay.tip"
#define DELAY_SILENT_CLASS L"Mica.delay.silent"

#define DELAY_TMR_ID       1
#define DELAY_HK_ESC       1

static const float kPi = 3.14159265f;
static const float kTwoPi = 6.28318530f;

static struct {
    bool active;
    bool show_ui;
    bool hovered;
    bool esc_hk;
    bool classes_reg;
    HWND hwnd;
    HWND tip;
    Img img;
    HFONT font_1d;
    HFONT font_2d;
    HFONT font_tip;
    RECT work_rc;
    RECT badge_rc;
    float s;
    int total_sec;
    double start_ms;
    double total_ms;
    DelayCallback cb;
    void *ctx;
} DLY;

static int dly_px(float v) { return (int)lroundf(v * DLY.s); }
static float dly_absf(float x) { return x < 0.f ? -x : x; }
static float dly_clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

static float dly_sqrtf(float x)
{
    return _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(x > 0.f ? x : 0.f)));
}

/* Minimax polynomial on [0, 1] (no libm under -nostdlib). */
static float dly_atan_unit(float z)
{
    float z2 = z * z;
    return z * (0.9998660f + z2 * (-0.3302995f + z2 * (0.1801410f + z2 * (-0.0851330f + z2 * 0.0208351f))));
}

/* Clockwise angle in [0, 2*PI) starting from 12 o'clock (dx = 0, dy = -1). */
static float dly_atan2_cw(float dx, float dy)
{
    float ux = dx;
    float uy = -dy;
    float ax = dly_absf(ux);
    float ay = dly_absf(uy);
    float a;
    if (ax <= ay)
        a = ay > 0.f ? dly_atan_unit(ax / ay) : 0.f;
    else
        a = (kPi * 0.5f) - dly_atan_unit(ay / ax);
    if (ux >= 0.f)
        return uy >= 0.f ? a : kPi - a;
    return uy < 0.f ? kPi + a : kTwoPi - a;
}

static uint32_t dly_blend_rgb(uint32_t dst, uint32_t src, int alpha)
{
    int inv = 255 - alpha;
    uint32_t dr = (dst >> 16) & 0xFFu, dg = (dst >> 8) & 0xFFu, db = dst & 0xFFu;
    uint32_t sr = (src >> 16) & 0xFFu, sg = (src >> 8) & 0xFFu, sb = src & 0xFFu;
    uint32_t r = (dr * (uint32_t)inv + sr * (uint32_t)alpha + 127u) / 255u;
    uint32_t g = (dg * (uint32_t)inv + sg * (uint32_t)alpha + 127u) / 255u;
    uint32_t b = (db * (uint32_t)inv + sb * (uint32_t)alpha + 127u) / 255u;
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

static uint32_t dly_premul(uint32_t rgb, int a)
{
    if (a <= 0)
        return 0;
    if (a >= 255)
        return 0xFF000000u | (rgb & 0xFFFFFFu);
    uint32_t r = (((rgb >> 16) & 0xFFu) * (uint32_t)a + 127u) / 255u;
    uint32_t g = (((rgb >> 8) & 0xFFu) * (uint32_t)a + 127u) / 255u;
    uint32_t b = ((rgb & 0xFFu) * (uint32_t)a + 127u) / 255u;
    return ((uint32_t)a << 24) | (r << 16) | (g << 8) | b;
}

static void dly_ulw(HWND hwnd, const Img *im, const POINT *pt_dst, BYTE alpha)
{
    if (!hwnd || !IsWindow(hwnd) || !im || !im->dc || im->w <= 0 || im->h <= 0)
        return;
    SIZE sz = {im->w, im->h};
    POINT pt_src = {0, 0};
    BLENDFUNCTION bf = {AC_SRC_OVER, 0, alpha, AC_SRC_ALPHA};
    UpdateLayeredWindow(hwnd, NULL, (POINT *)pt_dst, &sz, im->dc, &pt_src, 0, &bf, ULW_ALPHA);
}

static double dly_rem_ms(void)
{
    if (!DLY.active)
        return 0.0;
    double rem = DLY.total_ms - (now_ms() - DLY.start_ms);
    return rem > 0.0 ? rem : 0.0;
}

static int dly_rem_sec_from_ms(double rem_ms)
{
    if (rem_ms <= 0.0)
        return 1;
    int s = (int)((rem_ms + 999.999) / 1000.0);
    return CLAMPI(s, 1, DLY.total_sec);
}

static void dly_tip_hide(void)
{
    if (DLY.tip && IsWindowVisible(DLY.tip))
        ShowWindow(DLY.tip, SW_HIDE);
}

static void dly_tip_show(void)
{
    if (!DLY.tip || !DLY.hwnd)
        return;
    const WCHAR *txt = T(DELAY_TIP);
    if (!txt || !*txt)
        return;
    HDC dc = GetDC(DLY.tip);
    if (!dc)
        return;
    HGDIOBJ old = SelectObject(dc, DLY.font_tip);
    RECT tr = {0, 0, 0, 0};
    DrawTextW(dc, txt, -1, &tr, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, old);
    ReleaseDC(DLY.tip, dc);

    int tw = tr.right + dly_px(20);
    int th = MAXI(dly_px(24), tr.bottom + dly_px(8));
    int margin = dly_px(4);
    int x = DLY.badge_rc.left + (DLY.badge_rc.right - DLY.badge_rc.left - tw) / 2;
    int y = DLY.badge_rc.bottom + dly_px(8);
    x = CLAMPI(x, DLY.work_rc.left + margin, MAXI(DLY.work_rc.left + margin, DLY.work_rc.right - tw - margin));
    if (y + th > DLY.work_rc.bottom - margin)
        y = DLY.badge_rc.top - th - dly_px(8);
    y = CLAMPI(y, DLY.work_rc.top + margin, MAXI(DLY.work_rc.top + margin, DLY.work_rc.bottom - th - margin));

    SetWindowPos(DLY.tip, HWND_TOPMOST, x, y, tw, th, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(DLY.tip, NULL, FALSE);
}

static void dly_paint(const POINT *pt_dst)
{
    if (!DLY.hwnd || !IsWindow(DLY.hwnd))
        return;
    RECT rc;
    GetClientRect(DLY.hwnd, &rc);
    int sz = rc.right;
    if (sz <= 0 || rc.bottom <= 0)
        return;
    if (DLY.img.w != sz || DLY.img.h != rc.bottom) {
        img_destroy(&DLY.img);
        img_create(&DLY.img, sz, rc.bottom);
    }
    if (!DLY.img.px)
        return;

    double rem_ms = dly_rem_ms();
    int sec = dly_rem_sec_from_ms(rem_ms);
    float frac = DLY.total_ms > 0.0 ? dly_clampf((float)(rem_ms / DLY.total_ms), 0.f, 1.f) : 0.f;

    Surf s = surf_img(&DLY.img, 0, 0);
    d_fill(&s, rc, 0x0F172Au);

    WCHAR t[8];
    wsprintfW(t, L"%d", sec);
    HFONT f = sec >= 10 ? DLY.font_2d : DLY.font_1d;
    HGDIOBJ old = SelectObject(DLY.img.dc, f);
    SetBkMode(DLY.img.dc, TRANSPARENT);
    SetTextColor(DLY.img.dc, RGB(248, 250, 252));
    RECT tr = {0, 0, sz, rc.bottom};
    DrawTextW(DLY.img.dc, t, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(DLY.img.dc, old);
    GdiFlush();

    float cx = (float)sz * 0.5f;
    float cy = (float)rc.bottom * 0.5f;
    float rad = (cx < cy ? cx : cy) - 2.f;
    float ring_w = (float)MAXI(2, dly_px(3));
    float inner_rad = rad - ring_w;
    float r_mid = rad - ring_w * 0.5f;
    float circ = kTwoPi * r_mid;
    float gap_arc = (1.f - frac) * circ;
    float gap_mid = gap_arc * 0.5f;
    float half_c = circ * 0.5f;
    uint32_t track_col = 0x1E293Bu;
    uint32_t arc_col = DLY.hovered ? 0x3B82F6u : 0x2563EBu;

    for (int y = 0; y < rc.bottom; y++) {
        uint32_t *row = DLY.img.px + (size_t)y * (size_t)DLY.img.w;
        float dy = ((float)y + 0.5f) - cy;
        for (int x = 0; x < sz; x++) {
            float dx = ((float)x + 0.5f) - cx;
            float dist = dly_sqrtf(dx * dx + dy * dy);
            float cov_out = dly_clampf(rad + 0.5f - dist, 0.f, 1.f);
            if (cov_out <= 0.002f) {
                row[x] = 0;
                continue;
            }
            float cov_in = dly_clampf(inner_rad + 0.5f - dist, 0.f, 1.f);
            float cov_ring = cov_out - cov_in;
            uint32_t dst = row[x] | 0xFF000000u;

            if (cov_ring > 0.002f) {
                float arc_cov;
                if (frac >= 0.9999f) {
                    arc_cov = 1.f;
                } else if (frac <= 0.0001f) {
                    arc_cov = 0.f;
                } else {
                    float pos = dly_atan2_cw(dx, dy) * r_mid;
                    float dd = dly_absf(pos - gap_mid);
                    if (dd > half_c)
                        dd = circ - dd;
                    arc_cov = dly_clampf(0.5f + (dd - gap_mid), 0.f, 1.f);
                }
                int a_arc = CLAMPI((int)lroundf(arc_cov * 255.f), 0, 255);
                uint32_t ring_rgb = a_arc >= 255 ? arc_col : a_arc <= 0 ? track_col : dly_blend_rgb(track_col, arc_col, a_arc);
                float ring_alpha = cov_ring / cov_out;
                int ra = CLAMPI((int)lroundf(ring_alpha * 255.f), 0, 255);
                dst = dly_blend_rgb(dst, ring_rgb, ra);
            }

            int a = CLAMPI((int)lroundf(cov_out * 255.f), 0, 255);
            row[x] = dly_premul(dst, a);
        }
    }
    dly_ulw(DLY.hwnd, &DLY.img, pt_dst, 244);
}

static void dly_cleanup_ui(void)
{
    if (DLY.esc_hk && DLY.hwnd) {
        UnregisterHotKey(DLY.hwnd, DELAY_HK_ESC);
        DLY.esc_hk = false;
    }
    if (DLY.hwnd) {
        KillTimer(DLY.hwnd, DELAY_TMR_ID);
        ShowWindow(DLY.hwnd, SW_HIDE);
        DestroyWindow(DLY.hwnd);
        DLY.hwnd = NULL;
    }
    if (DLY.tip) {
        ShowWindow(DLY.tip, SW_HIDE);
        DestroyWindow(DLY.tip);
        DLY.tip = NULL;
    }
    img_destroy(&DLY.img);
    if (DLY.font_1d) {
        DeleteObject(DLY.font_1d);
        DLY.font_1d = NULL;
    }
    if (DLY.font_2d) {
        DeleteObject(DLY.font_2d);
        DLY.font_2d = NULL;
    }
    if (DLY.font_tip) {
        DeleteObject(DLY.font_tip);
        DLY.font_tip = NULL;
    }
    DLY.hovered = false;
}

static void dly_finish(bool cancelled)
{
    if (!DLY.active)
        return;
    DelayCallback cb = DLY.cb;
    void *ctx = DLY.ctx;
    bool was_ui = DLY.show_ui;
    DLY.active = false;
    DLY.show_ui = false;
    DLY.cb = NULL;
    DLY.ctx = NULL;

    dly_cleanup_ui();

    if (was_ui && !cancelled) {
        EndMenu();
        DwmFlush();
    }
    if (cb)
        cb(cancelled, ctx);
}

static LRESULT CALLBACK dly_tip_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_ERASEBKGND)
        return 1;
    if (m == WM_MOUSEACTIVATE)
        return MA_NOACTIVATE;
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        HBRUSH br = CreateSolidBrush(RGB(15, 23, 42));
        FillRect(dc, &rc, br);
        DeleteObject(br);
        HBRUSH ebr = CreateSolidBrush(RGB(51, 65, 85));
        FrameRect(dc, &rc, ebr);
        DeleteObject(ebr);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(248, 250, 252));
        HGDIOBJ old = SelectObject(dc, DLY.font_tip);
        DrawTextW(dc, T(DELAY_TIP), -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, old);
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

static LRESULT CALLBACK dly_cd_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            SetCursor(LoadCursorW(NULL, IDC_HAND));
            return TRUE;
        }
        break;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(h, &ps);
        dly_paint(NULL);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_MOUSEMOVE:
        if (!DLY.hovered) {
            DLY.hovered = true;
            dly_paint(NULL);
            dly_tip_show();
        }
        {
            TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
            TrackMouseEvent(&t);
        }
        return 0;
    case WM_MOUSELEAVE:
        if (DLY.hovered) {
            DLY.hovered = false;
            dly_tip_hide();
            dly_paint(NULL);
        }
        return 0;
    case WM_LBUTTONUP:
        delay_trigger_now();
        return 0;
    case WM_RBUTTONUP:
        delay_cancel();
        return 0;
    case WM_HOTKEY:
        if (wp == DELAY_HK_ESC) {
            delay_cancel();
            return 0;
        }
        break;
    case WM_TIMER:
        if (wp == DELAY_TMR_ID) {
            if (dly_rem_ms() <= 0.0) {
                GUITHREADINFO gti = {sizeof gti};
                if (GetGUIThreadInfo(GetCurrentThreadId(), &gti) && (gti.flags & GUI_INMENUMODE)) {
                    EndMenu();
                    SetTimer(h, DELAY_TMR_ID, 200, NULL);
                    return 0;
                }
                dly_finish(false);
            } else {
                dly_paint(NULL);
            }
            return 0;
        }
        break;
    }
    return DefWindowProcW(h, m, wp, lp);
}

static LRESULT CALLBACK dly_silent_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_TIMER && wp == DELAY_TMR_ID) {
        double rem = dly_rem_ms();
        if (rem > 10.0) {
            UINT next = (UINT)rem;
            SetTimer(h, DELAY_TMR_ID, next < 10 ? 10 : next, NULL);
        } else {
            dly_finish(false);
        }
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

static void dly_register_classes(HINSTANCE inst)
{
    if (DLY.classes_reg)
        return;
    WNDCLASSW wc = {0};
    wc.hInstance = inst;
    wc.lpfnWndProc = dly_cd_proc;
    wc.lpszClassName = DELAY_CD_CLASS;
    RegisterClassW(&wc);
    wc.lpfnWndProc = dly_tip_proc;
    wc.lpszClassName = DELAY_TIP_CLASS;
    RegisterClassW(&wc);
    wc.lpfnWndProc = dly_silent_proc;
    wc.lpszClassName = DELAY_SILENT_CLASS;
    RegisterClassW(&wc);
    DLY.classes_reg = true;
}

bool delay_start(HWND daemon, int seconds, bool show_ui, DelayCallback cb, void *ctx)
{
    (void)daemon;
    if (DLY.active || seconds < 1 || seconds > 60)
        return false;
    HINSTANCE inst = GetModuleHandleW(NULL);
    dly_register_classes(inst);

    DLY.total_sec = seconds;
    DLY.total_ms = (double)seconds * 1000.0;
    DLY.start_ms = now_ms();
    DLY.cb = cb;
    DLY.ctx = ctx;
    DLY.show_ui = show_ui;
    DLY.hovered = false;
    DLY.esc_hk = false;

    if (!show_ui) {
        DLY.hwnd = CreateWindowExW(0, DELAY_SILENT_CLASS, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, inst, NULL);
        if (!DLY.hwnd || !SetTimer(DLY.hwnd, DELAY_TMR_ID, (UINT)(seconds * 1000), NULL)) {
            dly_cleanup_ui();
            DLY.cb = NULL;
            DLY.ctx = NULL;
            DLY.show_ui = false;
            return false;
        }
        DLY.active = true;
        return true;
    }

    POINT pt = {0, 0};
    GetCursorPos(&pt);
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = {sizeof mi};
    if (mon && GetMonitorInfoW(mon, &mi)) {
        DLY.work_rc = mi.rcWork;
        DLY.s = dpi_scale_of(mon);
    } else {
        SetRect(&DLY.work_rc, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
        DLY.s = 1.f;
    }
    if (DLY.s < 1.f)
        DLY.s = 1.f;

    int sz = dly_px(72);
    int x = DLY.work_rc.left + (DLY.work_rc.right - DLY.work_rc.left - sz) / 2;
    int y = DLY.work_rc.top + dly_px(32);
    SetRect(&DLY.badge_rc, x, y, x + sz, y + sz);

    DLY.font_1d = CreateFontW(-dly_px(34), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                              CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
    DLY.font_2d = CreateFontW(-dly_px(26), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                              CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
    DLY.font_tip = CreateFontW(-dly_px(12), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                               CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, ui_font_face());

    DLY.hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_NOACTIVATE,
                               DELAY_CD_CLASS, L"", WS_POPUP, x, y, sz, sz, NULL, NULL, inst, NULL);
    DLY.tip = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                              DELAY_TIP_CLASS, L"", WS_POPUP, 0, 0, 1, 1, NULL, NULL, inst, NULL);
    if (!DLY.hwnd) {
        dly_cleanup_ui();
        DLY.cb = NULL;
        DLY.ctx = NULL;
        DLY.show_ui = false;
        return false;
    }

    SetWindowDisplayAffinity(DLY.hwnd, 0x11);
    int round = 1;
    DwmSetWindowAttribute(DLY.hwnd, 33, &round, sizeof round);
    if (DLY.tip)
        SetWindowDisplayAffinity(DLY.tip, 0x11);

    DLY.active = true;
    POINT dst = {x, y};
    dly_paint(&dst);
    ShowWindow(DLY.hwnd, SW_SHOWNOACTIVATE);
    DLY.esc_hk = RegisterHotKey(DLY.hwnd, DELAY_HK_ESC, MOD_NOREPEAT, VK_ESCAPE) != 0;
    if (!SetTimer(DLY.hwnd, DELAY_TMR_ID, 50, NULL)) {
        DLY.active = false;
        dly_cleanup_ui();
        DLY.cb = NULL;
        DLY.ctx = NULL;
        DLY.show_ui = false;
        return false;
    }
    return true;
}

void delay_cancel(void)
{
    dly_finish(true);
}

void delay_trigger_now(void)
{
    dly_finish(false);
}

bool delay_active(void)
{
    return DLY.active;
}

bool delay_is_ui(void)
{
    return DLY.active && DLY.show_ui;
}

int delay_remaining_sec(void)
{
    if (!DLY.active)
        return 0;
    return dly_rem_sec_from_ms(dly_rem_ms());
}
