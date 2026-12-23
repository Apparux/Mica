/* Corner notices, centered helper toasts, and interactive post-recording / update cards. */
#include "ui/notice.h"
#include "shared/draw/draw.h"
#include "image/image.h"
#include "ui/ui_chrome.h"
#include "core/lang.h"
#include "overlay/ov_layout.inc"
#include <dwmapi.h>
#include <math.h>
#include <windowsx.h>

#define NOTICE_CLASS L"Mica.notice"
#define RCARD_CLASS L"Mica.reccard"
#define UCARD_CLASS L"Mica.updcard"
#define TIMER_STAY 3
#define TIMER_FADE 4

static struct {
    HWND hwnd;
    POINT at;       /* its centre */
    WCHAR line[96];  /* what happened */
    WCHAR more[400]; /* the start of the text, why it failed, or a path */
    bool corner;        /* in the lower right corner of its monitor */
    bool path_ellipsis; /* more is a file path (DT_PATH_ELLIPSIS) rather than plain text */
    int alpha;
} N;

/* ---- the notice: one or two lines where the picture was ---- */

static HFONT ui_font_w(float s, float size, int weight)
{
    return CreateFontW(-(int)lroundf(size * s), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, ui_font_face());
}

static HFONT ui_font(float s, float size)
{
    return ui_font_w(s, size, FW_NORMAL);
}

static void notice_paint(HWND h)
{
    PAINTSTRUCT ps;
    HDC win = BeginPaint(h, &ps);
    RECT rc;
    GetClientRect(h, &rc);
    /* drawn off screen, shown at once: the second line's font can take a moment the first time */
    HDC mem = CreateCompatibleDC(win);
    HBITMAP bmp = mem ? CreateCompatibleBitmap(win, rc.right, rc.bottom) : NULL;
    HGDIOBJ oldbmp = bmp ? SelectObject(mem, bmp) : NULL;
    HDC dc = bmp ? mem : win;
    float s = dpi_scale_at(N.at);
    HBRUSH br = CreateSolidBrush(RGB(15, 23, 42));
    FillRect(dc, &rc, br);
    DeleteObject(br);
    SetBkMode(dc, TRANSPARENT);
    int pad_x = (int)lroundf(16.f * s), pad_y = (int)lroundf(10.f * s);
    HFONT f = ui_font_w(s, 13.f, FW_SEMIBOLD), f2 = ui_font_w(s, 11.5f, FW_NORMAL);
    HGDIOBJ old = SelectObject(dc, f);
    SIZE sz;
    GetTextExtentPoint32W(dc, N.line, lstrlenW(N.line), &sz);
    RECT r = {pad_x, pad_y, rc.right - pad_x, rc.bottom - pad_y};
    SetTextColor(dc, RGB(248, 250, 252));
    DrawTextW(dc, N.line, -1, &r, DT_CENTER | DT_SINGLELINE | DT_NOPREFIX);
    if (N.more[0]) {
        r.top += sz.cy + (int)lroundf(4.f * s);
        SelectObject(dc, f2);
        SetTextColor(dc, RGB(148, 163, 184));
        DrawTextW(dc, N.more, -1, &r, DT_CENTER | DT_SINGLELINE | DT_NOPREFIX | (N.path_ellipsis ? DT_PATH_ELLIPSIS : DT_END_ELLIPSIS));
    }
    SelectObject(dc, old);
    DeleteObject(f);
    DeleteObject(f2);
    if (bmp) {
        BitBlt(win, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, oldbmp);
        DeleteObject(bmp);
    }
    if (mem)
        DeleteDC(mem);
    EndPaint(h, &ps);
}

static void notice_layout(UINT dpi, bool show)
{
    if (!N.hwnd)
        return;
    MONITORINFO mi = {sizeof mi};
    HMONITOR mon = MonitorFromPoint(N.at, MONITOR_DEFAULTTONEAREST);
    if (!GetMonitorInfoW(mon, &mi))
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &mi.rcWork, 0);
    float s = dpi ? (dpi / 96.f) : dpi_scale_of(mon);
    if (s < 1.f)
        s = 1.f;
    HDC dc = GetDC(N.hwnd);
    HFONT f = ui_font_w(s, 13.f, FW_SEMIBOLD), f2 = ui_font_w(s, 11.5f, FW_NORMAL);
    HGDIOBJ old = SelectObject(dc, f);
    SIZE a, b = {0, 0};
    GetTextExtentPoint32W(dc, N.line, lstrlenW(N.line), &a);
    if (N.more[0]) {
        SelectObject(dc, f2);
        GetTextExtentPoint32W(dc, N.more, lstrlenW(N.more), &b);
    }
    SelectObject(dc, old);
    DeleteObject(f);
    DeleteObject(f2);
    ReleaseDC(N.hwnd, dc);
    int pad_x = (int)lroundf(16.f * s), pad_y = (int)lroundf(10.f * s), widest = (int)lroundf(380.f * s);
    int w = MINI(MAXI(a.cx, b.cx), widest) + pad_x * 2 + (int)lroundf(8.f * s);
    int h = a.cy + (N.more[0] ? b.cy + (int)lroundf(4.f * s) : 0) + pad_y * 2;
    int x = CLAMPI(N.at.x - w / 2, mi.rcWork.left, MAXI(mi.rcWork.left, mi.rcWork.right - w));
    int y = CLAMPI(N.at.y - h / 2, mi.rcWork.top, MAXI(mi.rcWork.top, mi.rcWork.bottom - h));
    if (N.corner) {
        x = mi.rcWork.right - w - (int)lroundf(16.f * s);
        y = mi.rcWork.bottom - h - (int)lroundf(16.f * s);
    }
    UINT flags = SWP_NOACTIVATE | (show ? SWP_SHOWWINDOW : 0);
    SetWindowPos(N.hwnd, HWND_TOPMOST, x, y, w, h, flags);
    InvalidateRect(N.hwnd, NULL, FALSE);
}

static LRESULT CALLBACK notice_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_PAINT: notice_paint(h); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_DPICHANGED:
    case WM_DISPLAYCHANGE:
        if (IsWindowVisible(h))
            notice_layout(m == WM_DPICHANGED ? HIWORD(wp) : 0, false);
        return 0;
    case WM_NCHITTEST: return HTTRANSPARENT; /* never in the way of a click */
    case WM_DESTROY: N.hwnd = NULL; return 0; /* closed by a newer one in the corner */
    case WM_TIMER:
        if (wp == TIMER_STAY) {
            KillTimer(h, TIMER_STAY);
            SetTimer(h, TIMER_FADE, 16, NULL);
        } else if ((N.alpha -= 20) > 0) {
            SetLayeredWindowAttributes(h, 0, (BYTE)N.alpha, LWA_ALPHA);
        } else {
            KillTimer(h, TIMER_FADE);
            ShowWindow(h, SW_HIDE);
        }
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

void notice_set_center(POINT at)
{
    N.at = at;
    N.corner = false;
    N.path_ellipsis = false;
}

void notice_hide(void)
{
    if (N.hwnd)
        ShowWindow(N.hwnd, SW_HIDE);
}

bool notice_visible(void)
{
    return N.hwnd && IsWindowVisible(N.hwnd);
}

/* Show (or change) the notice, sized for its text and kept on its monitor; it fades
 * away after stay_ms. */
void notice_show(const WCHAR *line, const WCHAR *more, int stay_ms)
{
    lstrcpynW(N.line, line, COUNTOF(N.line));
    lstrcpynW(N.more, more ? more : L"", COUNTOF(N.more));
    for (WCHAR *c = N.more; *c; c++) /* one line: the text's line breaks become spaces */
        if (*c == L'\r' || *c == L'\n' || *c == L'\t')
            *c = L' ';
    if (!N.hwnd) {
        WNDCLASSW wc = {0};
        wc.style = CS_DROPSHADOW;
        wc.lpfnWndProc = notice_proc;
        wc.hInstance = GetModuleHandleW(NULL);
        wc.lpszClassName = NOTICE_CLASS;
        RegisterClassW(&wc);
        N.hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
                                 NOTICE_CLASS, L"Mica", WS_POPUP, 0, 0, 0, 0, NULL, NULL, wc.hInstance, NULL);
        if (!N.hwnd)
            return;
        int round = 2; /* DWMWCP_ROUND, Windows 11; ignored before */
        DwmSetWindowAttribute(N.hwnd, 33, &round, sizeof round);
        BOOL use_dark = TRUE;
        DwmSetWindowAttribute(N.hwnd, 20, &use_dark, sizeof use_dark);
        COLORREF bcol = RGB(51, 65, 85); /* #334155 border */
        DwmSetWindowAttribute(N.hwnd, 34, &bcol, sizeof bcol);
        SetWindowDisplayAffinity(N.hwnd, 0x11); /* WDA_EXCLUDEFROMCAPTURE: never in the next screenshot */
    }
    N.alpha = 242;
    KillTimer(N.hwnd, TIMER_FADE);
    SetLayeredWindowAttributes(N.hwnd, 0, (BYTE)N.alpha, LWA_ALPHA);
    notice_layout(0, true);
    UpdateWindow(N.hwnd);
    SetTimer(N.hwnd, TIMER_STAY, (UINT)stay_ms, NULL);
}

/* Corner notice: path_ellipsis for file paths, else plain text with end ellipsis. */
static void notice_corner_ex(const WCHAR *line, const WCHAR *more, POINT on_monitor, int stay_ms, bool path_ellipsis)
{
    for (HWND w = NULL; (w = FindWindowExW(NULL, w, NOTICE_CLASS, NULL));)
        if (w != N.hwnd)
            PostMessageW(w, WM_CLOSE, 0, 0); /* one at a time: the one before, of another helper, goes */
    N.at = on_monitor;
    N.corner = true;
    N.path_ellipsis = path_ellipsis;
    notice_show(line, more, stay_ms);
}

/* For the helper of a quick capture, and for "also save" when none started (main.c): saved or not, and where. */
void notice_corner(const WCHAR *line, const WCHAR *path, POINT on_monitor, int stay_ms)
{
    notice_corner_ex(line, path, on_monitor, stay_ms, true);
}

void notice_corner_text(const WCHAR *line, const WCHAR *more, POINT on_monitor, int stay_ms)
{
    notice_corner_ex(line, more, on_monitor, stay_ms, false);
}

/* ---- interactive post-recording corner card ------------------------------------- */

enum { RCB_NONE = 0, RCB_COPY_FILE, RCB_OPEN_DIR, RCB_PLAY, RCB_COPY_PATH, RCB_CLOSE };

static struct {
    HWND hwnd;
    Img img;
    float s;
    POINT at;
    WCHAR path[2 * MAX_PATH];
    WCHAR name[MAX_PATH];
    WCHAR meta[64];
    int title; /* S_REC_SAVED, S_REC_SAVED_COPIED or S_PIN_COPIED */
    int alpha;
    int hover, down;
    bool mouse_in;
    RECT btn[5]; /* RCB_COPY_FILE..RCB_CLOSE */
} RC;

static int rc_px(float v) { return (int)lroundf(v * RC.s); }

static int rc_hit(POINT p)
{
    for (int i = 0; i < 5; i++)
        if (PtInRect(&RC.btn[i], p))
            return i + 1;
    return RCB_NONE;
}

static void rc_paint(HWND h)
{
    PAINTSTRUCT ps;
    HDC win = BeginPaint(h, &ps);
    RECT rc;
    GetClientRect(h, &rc);
    if (RC.img.w != rc.right || RC.img.h != rc.bottom) {
        img_destroy(&RC.img);
        img_create(&RC.img, rc.right, rc.bottom);
    }
    if (RC.img.px) {
        Surf s = surf_img(&RC.img, 0, 0);
        d_fill(&s, rc, ui_pal[P_BG]);
        d_frame(&s, rc, 1, ui_pal[P_EDGE]);
        float isz = (float)rc_px(16);
        int pad = rc_px(12);

        /* Header: check icon + "Recording saved" (or copied flash) + close X */
        d_icon(&s, IC_OK, (float)pad, (float)rc_px(11), isz, ui_pal[P_OK]);
        HFONT f1 = ui_font(RC.s, 13.f), f2 = ui_font(RC.s, 11.f);
        HGDIOBJ old = SelectObject(RC.img.dc, f1);
        SetBkMode(RC.img.dc, TRANSPARENT);
        uint32_t fg = ui_pal[P_ICON], note = ui_pal[P_NOTE];
        SetTextColor(RC.img.dc, RGB(fg >> 16, fg >> 8 & 255, fg & 255));
        RECT tr = {pad + rc_px(22), rc_px(9), RC.btn[RCB_CLOSE - 1].left - rc_px(4), rc_px(29)};
        DrawTextW(RC.img.dc, g_tr[RC.title], -1, &tr,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);

        /* Close button */
        RECT cb = RC.btn[RCB_CLOSE - 1];
        if (RC.hover == RCB_CLOSE)
            d_fill(&s, cb, ui_pal[RC.down == RCB_CLOSE ? P_DOWN : P_HOVER]);
        float csz = (float)rc_px(13);
        d_icon(&s, IC_CLOSE, (float)(cb.left + cb.right) * 0.5f - csz * 0.5f,
               (float)(cb.top + cb.bottom) * 0.5f - csz * 0.5f, csz, fg);

        /* Filename + metadata */
        SelectObject(RC.img.dc, f2);
        SetTextColor(RC.img.dc, RGB(note >> 16, note >> 8 & 255, note & 255));
        RECT nr = {pad, rc_px(32), rc.right - pad, rc_px(48)};
        DrawTextW(RC.img.dc, RC.name, -1, &nr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        RECT mr = {pad, rc_px(48), rc.right - pad, rc_px(64)};
        DrawTextW(RC.img.dc, RC.meta, -1, &mr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

        /* 4 action buttons */
        const int icons[4] = {IC_COPY, IC_FOLDER, IC_PLAY, IC_COPY};
        const WCHAR *labels[4] = {T(REC_COPY_FILE), T(REC_OPEN_DIR), T(REC_PLAY), T(REC_COPY_PATH)};
        for (int i = 0; i < 4; i++) {
            int id = i + 1;
            RECT b = RC.btn[i];
            d_fill(&s, b, ui_pal[RC.hover == id ? (RC.down == id ? P_DOWN : P_HOVER) : P_BG]);
            d_frame(&s, b, 1, ui_pal[RC.hover == id ? P_ACCENT : P_SEP]);
            float bisz = (float)rc_px(13);
            d_icon(&s, icons[i], (float)(b.left + rc_px(6)),
                   (float)(b.top + b.bottom) * 0.5f - bisz * 0.5f, bisz,
                   ui_pal[RC.hover == id ? P_ICON_ON : P_ICON]);
            RECT lr = {b.left + rc_px(22), b.top, b.right - rc_px(4), b.bottom};
            SetTextColor(RC.img.dc, RGB(fg >> 16, fg >> 8 & 255, fg & 255));
            DrawTextW(RC.img.dc, labels[i], -1, &lr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        }
        SelectObject(RC.img.dc, old);
        DeleteObject(f1);
        DeleteObject(f2);
        BitBlt(win, 0, 0, rc.right, rc.bottom, RC.img.dc, 0, 0, SRCCOPY);
    }
    EndPaint(h, &ps);
}

static void rc_layout(UINT dpi, bool show)
{
    if (!RC.hwnd)
        return;
    MONITORINFO mi = {sizeof mi};
    HMONITOR mon = MonitorFromPoint(RC.at, MONITOR_DEFAULTTONEAREST);
    if (!GetMonitorInfoW(mon, &mi))
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &mi.rcWork, 0);
    RC.s = dpi ? (dpi / 96.f) : dpi_scale_of(mon);
    if (RC.s < 1.f)
        RC.s = 1.f;
    int pad = rc_px(12), gap = rc_px(6);
    int w = rc_px(372), h = rc_px(108);
    int bw = (w - pad * 2 - gap * 3) / 4, bh = rc_px(28), by = h - pad - bh;
    for (int i = 0; i < 4; i++)
        SetRect(&RC.btn[i], pad + i * (bw + gap), by, pad + i * (bw + gap) + bw, by + bh);
    int cs = rc_px(22);
    SetRect(&RC.btn[RCB_CLOSE - 1], w - rc_px(8) - cs, rc_px(8), w - rc_px(8), rc_px(8) + cs);
    int x = mi.rcWork.right - w - rc_px(16);
    int y = mi.rcWork.bottom - h - rc_px(16);
    SetWindowPos(RC.hwnd, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE | (show ? SWP_SHOWWINDOW : 0));
    InvalidateRect(RC.hwnd, NULL, FALSE);
}

static LRESULT CALLBACK rc_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_DPICHANGED:
    case WM_DISPLAYCHANGE:
        if (IsWindowVisible(h))
            rc_layout(m == WM_DPICHANGED ? HIWORD(wp) : 0, false);
        return 0;
    case WM_PAINT: rc_paint(h); return 0;
    case WM_DESTROY:
        img_destroy(&RC.img);
        RC.hwnd = NULL;
        return 0;
    case WM_MOUSEMOVE: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (!RC.mouse_in) {
            RC.mouse_in = true;
            KillTimer(h, TIMER_STAY);
            KillTimer(h, TIMER_FADE);
            if (RC.alpha != 245) {
                RC.alpha = 245;
                SetLayeredWindowAttributes(h, 0, (BYTE)RC.alpha, LWA_ALPHA);
            }
        }
        int at = rc_hit(p);
        if (at != RC.hover) {
            RC.hover = at;
            InvalidateRect(h, NULL, FALSE);
        }
        SetCursor(LoadCursorW(NULL, at != RCB_NONE ? IDC_HAND : IDC_ARROW));
        TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
        return 0;
    }
    case WM_MOUSELEAVE:
        RC.mouse_in = false;
        RC.hover = RC.down = RCB_NONE;
        InvalidateRect(h, NULL, FALSE);
        SetTimer(h, TIMER_STAY, 2000, NULL);
        return 0;
    case WM_LBUTTONDOWN: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        RC.down = rc_hit(p);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    case WM_LBUTTONUP: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        int at = rc_hit(p), was = RC.down;
        RC.down = RCB_NONE;
        InvalidateRect(h, NULL, FALSE);
        if (at != RCB_NONE && at == was) {
            if (at == RCB_COPY_FILE) {
                if (clip_put_file(h, RC.path))
                    RC.title = S_PIN_COPIED;
                InvalidateRect(h, NULL, FALSE);
            } else if (at == RCB_COPY_PATH) {
                if (clip_put_text(h, RC.path))
                    RC.title = S_PIN_COPIED;
                InvalidateRect(h, NULL, FALSE);
            } else if (at == RCB_OPEN_DIR) {
                shell_reveal_file(RC.path);
                ShowWindow(h, SW_HIDE);
            } else if (at == RCB_PLAY) {
                shell_open(RC.path, NULL);
                ShowWindow(h, SW_HIDE);
            } else if (at == RCB_CLOSE) {
                ShowWindow(h, SW_HIDE);
            }
        }
        return 0;
    }
    case WM_TIMER:
        if (wp == TIMER_STAY) {
            KillTimer(h, TIMER_STAY);
            SetTimer(h, TIMER_FADE, 16, NULL);
        } else if ((RC.alpha -= 20) > 0) {
            SetLayeredWindowAttributes(h, 0, (BYTE)RC.alpha, LWA_ALPHA);
        } else {
            KillTimer(h, TIMER_FADE);
            ShowWindow(h, SW_HIDE);
        }
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

void notice_record_saved(const WCHAR *path, int duration_ms, POINT on_monitor, bool copied)
{
    if (!path || !path[0])
        return;
    lstrcpynW(RC.path, path, COUNTOF(RC.path));
    const WCHAR *base = wcsrchr(path, L'\\');
    lstrcpynW(RC.name, base ? base + 1 : path, COUNTOF(RC.name));
    RC.title = copied ? S_REC_SAVED_COPIED : S_REC_SAVED;
    RC.at = on_monitor;
    RC.s = dpi_scale_at(on_monitor);
    if (RC.s < 1.f)
        RC.s = 1.f;

    uint64_t bytes = 0;
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (GetFileAttributesExW(path, GetFileExInfoStandard, &fad))
        bytes = ((uint64_t)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
    WCHAR sz[24];
    if (bytes < 1024 * 1024)
        wsprintfW(sz, L"%u KB", (unsigned)((bytes + 512) / 1024));
    else {
        unsigned mb10 = (unsigned)((bytes * 10 + 524288) / 1048576);
        wsprintfW(sz, L"%u.%u MB", mb10 / 10, mb10 % 10);
    }
    int sec = duration_ms > 0 ? (duration_ms + 500) / 1000 : 0;
    if (sec >= 3600)
        wsprintfW(RC.meta, L"%d:%02d:%02d \x00B7 %s", sec / 3600, sec / 60 % 60, sec % 60, sz);
    else
        wsprintfW(RC.meta, L"%02d:%02d \x00B7 %s", sec / 60, sec % 60, sz);

    if (!RC.hwnd) {
        WNDCLASSW wc = {0};
        wc.lpfnWndProc = rc_proc;
        wc.hInstance = GetModuleHandleW(NULL);
        wc.lpszClassName = RCARD_CLASS;
        RegisterClassW(&wc);
        RC.hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                                  RCARD_CLASS, L"Mica", WS_POPUP, 0, 0, 0, 0, NULL, NULL, wc.hInstance, NULL);
        if (!RC.hwnd)
            return;
        int round = 2;
        DwmSetWindowAttribute(RC.hwnd, 33, &round, sizeof round);
        SetWindowDisplayAffinity(RC.hwnd, 0x11);
    }

    RC.alpha = 245;
    RC.hover = RC.down = RCB_NONE;
    RC.mouse_in = false;
    KillTimer(RC.hwnd, TIMER_FADE);
    SetLayeredWindowAttributes(RC.hwnd, 0, (BYTE)RC.alpha, LWA_ALPHA);
    rc_layout(0, true);
    UpdateWindow(RC.hwnd);
    SetTimer(RC.hwnd, TIMER_STAY, 5500, NULL);
}

/* ---- interactive corner update card --------------------------------------------- */

enum { UCB_NONE = 0, UCB_INSTALL, UCB_LATER, UCB_SKIP, UCB_CLOSE };

static struct {
    HWND hwnd;
    HWND daemon;
    Img img;
    float s;
    WCHAR tag[32];
    WCHAR sub[96];
    int alpha;
    int hover, down;
    bool mouse_in;
    RECT btn[4]; /* UCB_INSTALL..UCB_CLOSE */
} UC;

static int uc_px(float v) { return (int)lroundf(v * UC.s); }

static int uc_hit(POINT p)
{
    for (int i = 0; i < 4; i++)
        if (PtInRect(&UC.btn[i], p))
            return i + 1;
    return UCB_NONE;
}

static void uc_paint(HWND h)
{
    PAINTSTRUCT ps;
    HDC win = BeginPaint(h, &ps);
    RECT rc;
    GetClientRect(h, &rc);
    if (UC.img.w != rc.right || UC.img.h != rc.bottom) {
        img_destroy(&UC.img);
        img_create(&UC.img, rc.right, rc.bottom);
    }
    if (UC.img.px) {
        Surf s = surf_img(&UC.img, 0, 0);
        d_fill(&s, rc, ui_pal[P_BG]);
        d_frame(&s, rc, 1, ui_pal[P_EDGE]);
        float isz = (float)uc_px(16);
        int pad = uc_px(14);

        d_icon(&s, IC_REFRESH, (float)pad, (float)uc_px(13), isz, ui_pal[P_ACCENT]);
        HFONT f_title = ui_font_w(UC.s, 13.f, FW_SEMIBOLD);
        HFONT f_body = ui_font_w(UC.s, 11.5f, FW_NORMAL);
        HGDIOBJ old = SelectObject(UC.img.dc, f_title);
        SetBkMode(UC.img.dc, TRANSPARENT);
        uint32_t fg = ui_pal[P_ICON], note = ui_pal[P_NOTE], acc = ui_pal[P_ACCENT];
        SetTextColor(UC.img.dc, ui_cref(fg));
        RECT tr = {pad + uc_px(22), uc_px(10), UC.btn[UCB_CLOSE - 1].left - uc_px(4), uc_px(32)};
        DrawTextW(UC.img.dc, T(UPD_BALLOON_TITLE), -1, &tr,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);

        RECT cb = UC.btn[UCB_CLOSE - 1];
        if (UC.hover == UCB_CLOSE)
            ui_round_box(&s, cb, (float)uc_px(4), 0.f, ui_pal[UC.down == UCB_CLOSE ? P_DOWN : P_HOVER], 0);
        float csz = (float)uc_px(13);
        d_icon(&s, IC_CLOSE, (float)(cb.left + cb.right) * 0.5f - csz * 0.5f,
               (float)(cb.top + cb.bottom) * 0.5f - csz * 0.5f, csz, fg);

        SelectObject(UC.img.dc, f_body);
        SetTextColor(UC.img.dc, ui_cref(note));
        RECT sr = {pad, uc_px(36), rc.right - pad, uc_px(56)};
        DrawTextW(UC.img.dc, UC.sub, -1, &sr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);

        const WCHAR *labels[3] = {T(U_INSTALL_BTN), T(UPD_LATER_BTN), T(UPD_SKIP_BTN)};
        for (int i = 0; i < 3; i++) {
            int id = i + 1;
            RECT b = UC.btn[i];
            if (id == UCB_INSTALL) {
                uint32_t fill = UC.hover == id ? ui_mix_rgb(acc, 0, UC.down == id ? 0.24f : 0.12f) : acc;
                ui_round_box(&s, b, (float)uc_px(6), 0.f, fill, fill);
                SelectObject(UC.img.dc, f_title);
                SetTextColor(UC.img.dc, RGB(255, 255, 255));
            } else {
                uint32_t fill = ui_pal[UC.hover == id ? (UC.down == id ? P_DOWN : P_HOVER) : P_BG];
                uint32_t border = ui_pal[UC.hover == id ? P_ACCENT : P_SEP];
                ui_round_box(&s, b, (float)uc_px(6), 1.f, fill, border);
                SelectObject(UC.img.dc, f_body);
                SetTextColor(UC.img.dc, ui_cref(fg));
            }
            DrawTextW(UC.img.dc, labels[i], -1, &b, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
        SelectObject(UC.img.dc, old);
        DeleteObject(f_title);
        DeleteObject(f_body);
        BitBlt(win, 0, 0, rc.right, rc.bottom, UC.img.dc, 0, 0, SRCCOPY);
    }
    EndPaint(h, &ps);
}

static void uc_layout(UINT dpi, bool show)
{
    if (!UC.hwnd)
        return;
    POINT origin = {0, 0};
    HMONITOR mon = MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi = {sizeof mi};
    if (!GetMonitorInfoW(mon, &mi))
        mi.rcWork = (RECT){0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    UC.s = dpi ? (dpi / 96.f) : dpi_scale_of(mon);
    if (UC.s < 1.f)
        UC.s = 1.f;
    int pad = uc_px(14), gap = uc_px(8), cs = uc_px(22);
    int bw[3] = {uc_px(80), uc_px(80), uc_px(80)};
    int title_w = uc_px(160), sub_w = uc_px(220);
    HDC dc = GetDC(UC.hwnd);
    if (dc) {
        HFONT f_title = ui_font_w(UC.s, 13.f, FW_SEMIBOLD);
        HFONT f_body = ui_font_w(UC.s, 11.5f, FW_NORMAL);
        HGDIOBJ old = SelectObject(dc, f_title);
        RECT rt = {0};
        DrawTextW(dc, T(UPD_BALLOON_TITLE), -1, &rt, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
        title_w = rt.right;

        SelectObject(dc, f_body);
        RECT rs = {0};
        DrawTextW(dc, UC.sub, -1, &rs, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
        sub_w = rs.right;

        const WCHAR *labels[3] = {T(U_INSTALL_BTN), T(UPD_LATER_BTN), T(UPD_SKIP_BTN)};
        for (int i = 0; i < 3; i++) {
            SelectObject(dc, i == 0 ? f_title : f_body);
            RECT rb = {0};
            DrawTextW(dc, labels[i], -1, &rb, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
            bw[i] = MAXI(uc_px(64), (int)rb.right + uc_px(24));
        }
        SelectObject(dc, old);
        DeleteObject(f_title);
        DeleteObject(f_body);
        ReleaseDC(UC.hwnd, dc);
    }
    int row_w = pad * 2 + bw[0] + bw[1] + bw[2] + gap * 2;
    int text_w = pad * 2 + MAXI(title_w + uc_px(22) + cs + uc_px(12), sub_w);
    int max_w = MAXI(uc_px(300), (int)(mi.rcWork.right - mi.rcWork.left) - uc_px(32));
    int w = MINI(MAXI(uc_px(336), MAXI(row_w, text_w)), max_w);
    int h = uc_px(108);
    int bh = uc_px(28), by = h - pad - bh;
    int bx = pad;
    for (int i = 0; i < 3; i++) {
        SetRect(&UC.btn[i], bx, by, bx + bw[i], by + bh);
        bx += bw[i] + gap;
    }
    SetRect(&UC.btn[UCB_CLOSE - 1], w - uc_px(8) - cs, uc_px(8), w - uc_px(8), uc_px(8) + cs);
    int x = mi.rcWork.right - w - uc_px(16);
    int y = mi.rcWork.bottom - h - uc_px(16);
    SetWindowPos(UC.hwnd, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE | (show ? SWP_SHOWWINDOW : 0));
    InvalidateRect(UC.hwnd, NULL, FALSE);
}

static LRESULT CALLBACK uc_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_DPICHANGED:
    case WM_DISPLAYCHANGE:
        if (IsWindowVisible(h))
            uc_layout(m == WM_DPICHANGED ? HIWORD(wp) : 0, false);
        return 0;
    case WM_PAINT: uc_paint(h); return 0;
    case WM_DESTROY:
        img_destroy(&UC.img);
        UC.hwnd = NULL;
        return 0;
    case WM_MOUSEMOVE: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (!UC.mouse_in) {
            UC.mouse_in = true;
            KillTimer(h, TIMER_STAY);
            KillTimer(h, TIMER_FADE);
            if (UC.alpha != 245) {
                UC.alpha = 245;
                SetLayeredWindowAttributes(h, 0, (BYTE)UC.alpha, LWA_ALPHA);
            }
        }
        int at = uc_hit(p);
        if (at != UC.hover) {
            UC.hover = at;
            InvalidateRect(h, NULL, FALSE);
        }
        SetCursor(LoadCursorW(NULL, at != UCB_NONE ? IDC_HAND : IDC_ARROW));
        TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
        return 0;
    }
    case WM_MOUSELEAVE:
        UC.mouse_in = false;
        UC.hover = UC.down = UCB_NONE;
        InvalidateRect(h, NULL, FALSE);
        SetTimer(h, TIMER_STAY, 3000, NULL);
        return 0;
    case WM_LBUTTONDOWN: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        UC.down = uc_hit(p);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    case WM_LBUTTONUP: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        int at = uc_hit(p), was = UC.down;
        UC.down = UCB_NONE;
        InvalidateRect(h, NULL, FALSE);
        if (at != UCB_NONE && at == was) {
            if (at == UCB_INSTALL && UC.daemon && IsWindow(UC.daemon))
                PostMessageW(UC.daemon, WM_APP_UPDATE_ACTION, UPD_ACT_INSTALL, 0);
            else if (at == UCB_SKIP && UC.daemon && IsWindow(UC.daemon))
                PostMessageW(UC.daemon, WM_APP_UPDATE_ACTION, UPD_ACT_SKIP, 0);
            KillTimer(h, TIMER_STAY);
            KillTimer(h, TIMER_FADE);
            ShowWindow(h, SW_HIDE);
        }
        return 0;
    }
    case WM_TIMER:
        if (wp == TIMER_STAY) {
            KillTimer(h, TIMER_STAY);
            SetTimer(h, TIMER_FADE, 16, NULL);
        } else if ((UC.alpha -= 20) > 0) {
            SetLayeredWindowAttributes(h, 0, (BYTE)UC.alpha, LWA_ALPHA);
        } else {
            KillTimer(h, TIMER_FADE);
            ShowWindow(h, SW_HIDE);
        }
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

void notice_update(const WCHAR *tag, HWND daemon)
{
    if (!tag || !*tag)
        return;
    lstrcpynW(UC.tag, tag, COUNTOF(UC.tag));
    UC.daemon = daemon;
    wsprintfW(UC.sub, T(UPD_CARD_TEXT), MICA_VERSION, UC.tag);

    if (!UC.hwnd) {
        WNDCLASSW wc = {0};
        wc.lpfnWndProc = uc_proc;
        wc.hInstance = GetModuleHandleW(NULL);
        wc.lpszClassName = UCARD_CLASS;
        RegisterClassW(&wc);
        UC.hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                                  UCARD_CLASS, L"Mica", WS_POPUP, 0, 0, 0, 0, NULL, NULL, wc.hInstance, NULL);
        if (!UC.hwnd)
            return;
        int round = 2;
        DwmSetWindowAttribute(UC.hwnd, 33, &round, sizeof round);
        SetWindowDisplayAffinity(UC.hwnd, 0x11);
    }

    UC.alpha = 245;
    UC.hover = UC.down = UCB_NONE;
    UC.mouse_in = false;
    KillTimer(UC.hwnd, TIMER_FADE);
    SetLayeredWindowAttributes(UC.hwnd, 0, (BYTE)UC.alpha, LWA_ALPHA);
    uc_layout(0, true);
    UpdateWindow(UC.hwnd);
    SetTimer(UC.hwnd, TIMER_STAY, 12000, NULL);
}

void notice_update_hide(void)
{
    if (!UC.hwnd || !IsWindow(UC.hwnd))
        return;
    KillTimer(UC.hwnd, TIMER_STAY);
    KillTimer(UC.hwnd, TIMER_FADE);
    ShowWindow(UC.hwnd, SW_HIDE);
}

/* until it has faded */
void notice_wait(void)
{
    MSG m;
    while (((N.hwnd && IsWindowVisible(N.hwnd)) || (RC.hwnd && IsWindowVisible(RC.hwnd))) &&
           GetMessageW(&m, NULL, 0, 0) > 0)
        DispatchMessageW(&m);
}
