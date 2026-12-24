/* Capture overlay modal dialogs: themed leave-confirmation card (leave_ok/ov_leave)
 * and exact selection position/size dialog (size_ask). */
#include "overlay/overlay.h"
#include "overlay/ov_internal.h"
#include "core/lang.h"
#include "capture/shot.h"
#include "shared/draw/draw.h"
#include "ui/ui_chrome.h"
#include "ui/ui_dropdown.h"
#include "resource.h"
#include "overlay/ov_layout.inc"
#include <dwmapi.h>
#include <math.h>
#include <windowsx.h>

static bool g_ov_asking; /* the leave or size modal dialog is on the screen */

bool ov_dialog_asking(void) { return g_ov_asking; }

/* ---- leaving a capture ---------------------------------------------------------------------- */

static INT_PTR CALLBACK leave_fallback_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (m) {
    case WM_INITDIALOG:
        if (GetWindow(h, GW_OWNER) != *(HWND *)(O + OV_HWND)) /* a long screenshot goes on beneath it: not in its picture */
            SetWindowDisplayAffinity(h, 0x11);                /* WDA_EXCLUDEFROMCAPTURE */
        SetDlgItemTextW(h, IDC_L_TEXT, T(LEAVE_ASK));
        SetDlgItemTextW(h, IDC_L_ASK, T(LEAVE_KEEP));
        SetDlgItemTextW(h, IDOK, T(LEAVE_YES));
        SetDlgItemTextW(h, IDCANCEL, T(O_CANCEL_BTN));
        CheckDlgButton(h, IDC_L_ASK, BST_CHECKED);
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL) {
            if (IsDlgButtonChecked(h, IDC_L_ASK) != BST_CHECKED) /* not again: for this run, and into the file */
                ov_host_disable_exit_ask();
            EndDialog(h, LOWORD(wp));
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/* Themed modal confirmation matching preferences' alert card (light, dark, high contrast). */
#define LEAVE_CLASS L"Mica.leave"
enum { LV_OK = 0, LV_CANCEL = 1, LV_CHECK = 2 };

static struct {
    bool dark, high, border, keep, keys;
    int result;          /* 0 while open, else IDOK or IDCANCEL */
    int focus, hot, down; /* LV_* or -1 */
    float scale;
    COLORREF card, ink, field, line, accent, on_accent;
    HFONT body, bold;
    RECT icon, ask, check_row, check_box, check_text, button[2];
} lv;

static int lv_dip(int v) { return (int)((float)v * lv.scale + 0.5f); }

static COLORREF lv_tone(COLORREF a, COLORREF b, int alpha)
{
    return RGB((GetRValue(a) * (255 - alpha) + GetRValue(b) * alpha) / 255,
               (GetGValue(a) * (255 - alpha) + GetGValue(b) * alpha) / 255,
               (GetBValue(a) * (255 - alpha) + GetBValue(b) * alpha) / 255);
}

static DWORD lv_dib(COLORREF c) { return (DWORD)GetRValue(c) << 16 | (DWORD)GetGValue(c) << 8 | GetBValue(c); }

static void lv_put(DWORD *d, COLORREF c, float coverage)
{
    if (coverage >= .999f)
        *d = lv_dib(c);
    else if (coverage > .002f) {
        COLORREF bg = RGB((*d >> 16) & 255, (*d >> 8) & 255, *d & 255);
        *d = lv_dib(lv_tone(bg, c, (int)(coverage * 255.f + .5f)));
    }
}

static void lv_shape(DWORD *bits, int w, int h, float l, float t, float r, float b, float radius, float ring, COLORREF c)
{
    if (!bits || r <= l || b <= t)
        return;
    GdiFlush();
    float cx = (l + r) * .5f, cy = (t + b) * .5f, hw = (r - l) * .5f, hh = (b - t) * .5f;
    radius = CLAMPI(radius, 0.f, MINI(hw, hh));
    int x0 = MAXI(0, (int)l - 1), y0 = MAXI(0, (int)t - 1);
    int x1 = MINI(w, (int)r + 1), y1 = MINI(h, (int)b + 1);
    for (int y = y0; y < y1; y++) {
        float qy = fabsf(y + .5f - cy) - (hh - radius);
        DWORD *row = bits + (size_t)y * (size_t)w;
        for (int x = x0; x < x1; x++) {
            float qx = fabsf(x + .5f - cx) - (hw - radius), d;
            if (qx <= 0.f && qy <= 0.f)
                d = MAXI(qx, qy) - radius;
            else {
                float ax = MAXI(qx, 0.f), ay = MAXI(qy, 0.f);
                d = sqrtf(ax * ax + ay * ay) - radius;
            }
            float cover = CLAMPI(.5f - d, 0.f, 1.f);
            if (ring > 0.f)
                cover -= CLAMPI(.5f - d - ring, 0.f, 1.f);
            lv_put(row + x, c, cover);
        }
    }
}

static void lv_line(DWORD *bits, int w, int h, float ax, float ay, float bx, float by, float width, COLORREF c)
{
    if (!bits)
        return;
    GdiFlush();
    float half = width * .5f, dx = bx - ax, dy = by - ay, len2 = dx * dx + dy * dy;
    int x0 = MAXI(0, (int)(MINI(ax, bx) - half) - 1), y0 = MAXI(0, (int)(MINI(ay, by) - half) - 1);
    int x1 = MINI(w, (int)(MAXI(ax, bx) + half) + 2), y1 = MINI(h, (int)(MAXI(ay, by) + half) + 2);
    for (int y = y0; y < y1; y++) {
        DWORD *row = bits + (size_t)y * (size_t)w;
        for (int x = x0; x < x1; x++) {
            float qx = x + .5f - ax, qy = y + .5f - ay;
            float k = len2 > 0.f ? CLAMPI((qx * dx + qy * dy) / len2, 0.f, 1.f) : 0.f;
            qx -= k * dx;
            qy -= k * dy;
            lv_put(row + x, c, CLAMPI(half + .5f - sqrtf(qx * qx + qy * qy), 0.f, 1.f));
        }
    }
}

static void lv_palette(void)
{
    HIGHCONTRASTW hc = {sizeof hc};
    SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof hc, &hc, 0);
    lv.high = (hc.dwFlags & HCF_HIGHCONTRASTON) != 0;
    lv.dark = !lv.high && theme_is_dark(ov_host_theme());
    if (lv.high) {
        lv.card = GetSysColor(COLOR_WINDOW);
        lv.ink = lv.line = GetSysColor(COLOR_WINDOWTEXT);
        lv.field = GetSysColor(COLOR_BTNFACE);
        lv.accent = GetSysColor(COLOR_HIGHLIGHT);
        lv.on_accent = GetSysColor(COLOR_HIGHLIGHTTEXT);
    } else if (lv.dark) {
        lv.card = RGB(44, 44, 46);
        lv.ink = RGB(245, 245, 247);
        lv.field = RGB(58, 58, 60);
        lv.line = RGB(72, 72, 74);
        lv.accent = RGB(10, 132, 255);
        lv.on_accent = RGB(255, 255, 255);
    } else {
        lv.card = RGB(255, 255, 255);
        lv.ink = RGB(29, 29, 31);
        lv.field = RGB(240, 240, 244);
        lv.line = RGB(222, 222, 228);
        lv.accent = RGB(0, 122, 255);
        lv.on_accent = RGB(255, 255, 255);
    }
}

static int lv_hit(LPARAM l)
{
    POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    for (int i = 0; i < 2; i++)
        if (PtInRect(&lv.button[i], p))
            return i;
    if (PtInRect(&lv.check_row, p))
        return LV_CHECK;
    return -1;
}

static void lv_paint(HWND h, HDC target)
{
    RECT r;
    GetClientRect(h, &r);
    if (r.right <= 0 || r.bottom <= 0)
        return;
    BITMAPINFO bi = {.bmiHeader = {sizeof(BITMAPINFOHEADER), r.right, -r.bottom, 1, 32, BI_RGB}};
    DWORD *bits = NULL;
    HDC dc = CreateCompatibleDC(target);
    HBITMAP bmp = dc ? CreateDIBSection(target, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0) : NULL;
    if (!bmp) {
        if (dc)
            DeleteDC(dc);
        return;
    }
    HGDIOBJ old_bmp = SelectObject(dc, bmp), old_font = SelectObject(dc, lv.bold);
    SetDCBrushColor(dc, lv.card);
    FillRect(dc, &r, GetStockObject(DC_BRUSH));
    if (lv.border) {
        HBRUSH br = CreateSolidBrush(lv.line);
        if (br) {
            FrameRect(dc, &r, br);
            DeleteObject(br);
        }
    }
    int side = lv.icon.right - lv.icon.left;
    HICON icon = (HICON)LoadImageW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, side, side, 0);
    if (icon) {
        DrawIconEx(dc, lv.icon.left, lv.icon.top, icon, side, side, 0, NULL, DI_NORMAL);
        DestroyIcon(icon);
    }
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, lv.ink);
    RECT ask = lv.ask;
    DrawTextW(dc, T(LEAVE_ASK), -1, &ask, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);

    /* Checkbox row */
    bool c_lit = lv.hot == LV_CHECK, c_down = c_lit && lv.down == LV_CHECK;
    float cb_rad = (float)lv_dip(4);
    RECT cb = lv.check_box;
    if (lv.keep) {
        COLORREF fill = lv.accent;
        if (c_down)
            fill = lv_tone(fill, lv.ink, 50);
        else if (c_lit)
            fill = lv_tone(fill, RGB(255, 255, 255), 24);
        lv_shape(bits, r.right, r.bottom, (float)cb.left, (float)cb.top, (float)cb.right, (float)cb.bottom, cb_rad, 0.f, fill);
        RECT in = cb;
        InflateRect(&in, -lv_dip(3), -lv_dip(3));
        float cl = (float)in.left, ct = (float)in.top, cs = (float)(in.right - in.left);
        float cw = MAXI(1.4f, (float)lv_dip(17) / 10.f);
        lv_line(bits, r.right, r.bottom, cl + cs * .14f, ct + cs * .54f, cl + cs * .40f, ct + cs * .78f, cw, lv.on_accent);
        lv_line(bits, r.right, r.bottom, cl + cs * .40f, ct + cs * .78f, cl + cs * .88f, ct + cs * .24f, cw, lv.on_accent);
    } else {
        COLORREF edge = lv.high ? lv.ink : lv_tone(lv.card, lv.ink, c_lit ? 130 : lv.dark ? 95 : 68);
        lv_shape(bits, r.right, r.bottom, (float)cb.left, (float)cb.top, (float)cb.right, (float)cb.bottom, cb_rad, 0.f, edge);
        lv_shape(bits, r.right, r.bottom, (float)cb.left + 1.f, (float)cb.top + 1.f, (float)cb.right - 1.f,
                 (float)cb.bottom - 1.f, MAXI(0.f, cb_rad - 1.f), 0.f, lv.card);
    }
    if (lv.keys && lv.focus == LV_CHECK) {
        float g = (float)lv_dip(3);
        lv_shape(bits, r.right, r.bottom, cb.left - g, cb.top - g, cb.right + g, cb.bottom + g, cb_rad + g,
                 MAXI(1.5f, (float)lv_dip(15) / 10.f), lv.high ? lv.ink : lv_tone(lv.card, lv.accent, 150));
    }
    SelectObject(dc, lv.body);
    SetTextColor(dc, lv.ink);
    RECT ct = lv.check_text;
    DrawTextW(dc, T(LEAVE_KEEP), -1, &ct, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    /* Action buttons: 0 primary (Leave), 1 secondary (Cancel) */
    for (int i = 0; i < 2; i++) {
        RECT b = lv.button[i];
        bool primary = i == LV_OK, lit = lv.hot == i, pressed = lit && lv.down == i;
        COLORREF face = primary ? lv.accent : lv.field;
        if (pressed)
            face = lv_tone(face, lv.ink, primary ? 60 : 30);
        else if (lit)
            face = primary ? lv_tone(face, RGB(255, 255, 255), 30) : lv_tone(face, lv.ink, 14);
        float rad = (float)lv_dip(7);
        lv_shape(bits, r.right, r.bottom, (float)b.left, (float)b.top, (float)b.right, (float)b.bottom, rad, 0.f, face);
        if (lv.high && !primary)
            lv_shape(bits, r.right, r.bottom, (float)b.left, (float)b.top, (float)b.right, (float)b.bottom, rad, 1.f, lv.ink);
        if (lv.keys && lv.focus == i) {
            float g = (float)lv_dip(3);
            lv_shape(bits, r.right, r.bottom, b.left - g, b.top - g, b.right + g, b.bottom + g, rad + g,
                     MAXI(1.5f, (float)lv_dip(15) / 10.f), lv.high ? lv.ink : lv_tone(lv.card, lv.accent, 150));
        }
        SelectObject(dc, primary ? lv.bold : lv.body);
        SetTextColor(dc, primary ? lv.on_accent : lv.ink);
        DrawTextW(dc, primary ? T(LEAVE_YES) : T(O_CANCEL_BTN), -1, &b, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    GdiFlush();
    BitBlt(target, 0, 0, r.right, r.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, old_font);
    SelectObject(dc, old_bmp);
    DeleteObject(bmp);
    DeleteDC(dc);
}

static LRESULT CALLBACK leave_wnd_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
    case WM_PRINTCLIENT: {
        PAINTSTRUCT ps;
        HDC dc = m == WM_PAINT ? BeginPaint(h, &ps) : (HDC)w;
        lv_paint(h, dc);
        if (m == WM_PAINT)
            EndPaint(h, &ps);
        return 0;
    }
    case WM_MOUSEMOVE: {
        int hot = lv_hit(l);
        if (hot != lv.hot) {
            lv.hot = hot;
            TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
            TrackMouseEvent(&t);
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        lv.hot = -1;
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_LBUTTONDOWN:
        lv.down = lv_hit(l);
        lv.keys = false;
        if (lv.down >= 0) {
            lv.focus = lv.down;
            SetCapture(h);
        }
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_LBUTTONUP: {
        int was = lv.down;
        lv.down = -1;
        if (GetCapture() == h)
            ReleaseCapture();
        if (was >= 0 && lv_hit(l) == was) {
            if (was == LV_CHECK)
                lv.keep = !lv.keep;
            else
                lv.result = was == LV_OK ? IDOK : IDCANCEL;
        }
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    case WM_CAPTURECHANGED:
        lv.down = -1;
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_KEYDOWN:
        if (w == VK_ESCAPE) {
            lv.result = IDCANCEL;
        } else if (w == VK_RETURN) {
            lv.result = lv.focus == LV_CANCEL ? IDCANCEL : IDOK;
        } else if (w == VK_SPACE) {
            if (lv.focus == LV_CHECK) {
                lv.keep = !lv.keep;
                InvalidateRect(h, NULL, FALSE);
            } else {
                lv.result = lv.focus == LV_CANCEL ? IDCANCEL : IDOK;
            }
        } else if (w == VK_TAB) {
            static const int next_fwd[3] = {LV_CHECK, LV_OK, LV_CANCEL};
            static const int next_bak[3] = {LV_CANCEL, LV_CHECK, LV_OK};
            lv.focus = GetKeyState(VK_SHIFT) < 0 ? next_bak[lv.focus] : next_fwd[lv.focus];
            lv.keys = true;
            InvalidateRect(h, NULL, FALSE);
        } else if (w == VK_LEFT || w == VK_RIGHT) {
            lv.focus = lv.focus == LV_CHECK ? (w == VK_LEFT ? LV_CANCEL : LV_OK) : (lv.focus ^ 1);
            lv.keys = true;
            InvalidateRect(h, NULL, FALSE);
        } else if (w == VK_UP || w == VK_DOWN) {
            lv.focus = lv.focus == LV_CHECK ? LV_OK : LV_CHECK;
            lv.keys = true;
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_CLOSE:
        lv.result = IDCANCEL;
        return 0;
    case WM_DESTROY:
        if (!lv.result)
            lv.result = IDCANCEL;
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static int leave_popup(HWND owner)
{
    HINSTANCE inst = GetModuleHandleW(NULL);
    WNDCLASSW wc = {CS_DROPSHADOW, leave_wnd_proc, 0, 0, inst, NULL, LoadCursorW(NULL, IDC_ARROW), NULL, NULL, LEAVE_CLASS};
    RegisterClassW(&wc);

    POINT pt = {0};
    if (!GetCursorPos(&pt) && owner) {
        RECT r;
        if (GetWindowRect(owner, &r))
            pt = (POINT){(r.left + r.right) / 2, (r.top + r.bottom) / 2};
    }
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = {sizeof mi};
    RECT work = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    if (mon && GetMonitorInfoW(mon, &mi))
        work = mi.rcWork;

    memset(&lv, 0, sizeof lv);
    lv.scale = dpi_scale_of(mon);
    lv.keep = true;
    lv.focus = LV_OK;
    lv.hot = lv.down = -1;
    lv_palette();

    LOGFONTW lf = {0};
    lstrcpynW(lf.lfFaceName, ui_font_face(), LF_FACESIZE);
    lf.lfQuality = CLEARTYPE_QUALITY;
    lf.lfHeight = -lv_dip(14);
    lf.lfWeight = FW_NORMAL;
    lv.body = CreateFontIndirectW(&lf);
    lf.lfWeight = FW_SEMIBOLD;
    lv.bold = CreateFontIndirectW(&lf);

    int pad = lv_dip(22), side = lv_dip(36), gap = lv_dip(14), cb_sz = lv_dip(16), cb_gap = lv_dip(8);
    int bh = lv_dip(32), bgap = lv_dip(10);
    int width = lv_dip(340);
    int btn_w[2] = {lv_dip(84), lv_dip(84)};
    int ask_h = lv_dip(20), chk_w = lv_dip(120), chk_h = lv_dip(18);
    HDC dc = GetDC(owner);
    if (dc) {
        HGDIOBJ old = SelectObject(dc, lv.bold);
        for (int i = 0; i < 2; i++) {
            SelectObject(dc, i == LV_OK ? lv.bold : lv.body);
            RECT t = {0};
            DrawTextW(dc, i == LV_OK ? T(LEAVE_YES) : T(O_CANCEL_BTN), -1, &t, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
            btn_w[i] = MAXI(lv_dip(84), t.right + lv_dip(32));
        }
        RECT ct = {0};
        SelectObject(dc, lv.body);
        DrawTextW(dc, T(LEAVE_KEEP), -1, &ct, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
        chk_w = ct.right;
        chk_h = MAXI(cb_sz, ct.bottom);

        int min_w = MAXI(width, pad * 2 + side + gap + cb_sz + cb_gap + chk_w + lv_dip(8));
        min_w = MAXI(min_w, pad * 2 + btn_w[0] + btn_w[1] + bgap);
        int max_w = MAXI(lv_dip(240), (work.right - work.left) - lv_dip(32));
        width = MINI(min_w, max_w);

        RECT ask_rc = {0, 0, MAXI(1, width - pad * 2 - side - gap), 0};
        SelectObject(dc, lv.bold);
        DrawTextW(dc, T(LEAVE_ASK), -1, &ask_rc, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        ask_h = MAXI(ask_rc.bottom, lv_dip(20));
        SelectObject(dc, old);
        ReleaseDC(owner, dc);
    }

    int text_x = pad + side + gap;
    int chk_row_h = chk_h + lv_dip(6);
    int content_h = ask_h + lv_dip(10) + chk_row_h;
    int block_h = MAXI(side, content_h);
    int height = pad + block_h + lv_dip(20) + bh + pad;

    lv.icon = (RECT){pad, pad, pad + side, pad + side};
    lv.ask = (RECT){text_x, pad, width - pad, pad + ask_h};
    int chk_top = pad + ask_h + lv_dip(10);
    int cb_top = chk_top + (chk_row_h - cb_sz) / 2;
    lv.check_box = (RECT){text_x, cb_top, text_x + cb_sz, cb_top + cb_sz};
    lv.check_text = (RECT){text_x + cb_sz + cb_gap, chk_top, width - pad, chk_top + chk_row_h};
    lv.check_row = (RECT){text_x - lv_dip(2), chk_top, MINI(width - pad, text_x + cb_sz + cb_gap + chk_w + lv_dip(6)),
                          chk_top + chk_row_h};

    int btop = height - pad - bh, bright = width - pad;
    for (int i = 0; i < 2; i++) {
        lv.button[i] = (RECT){bright - btn_w[i], btop, bright, btop + bh};
        bright -= btn_w[i] + bgap;
    }

    int margin = lv_dip(8);
    int x = CLAMPI(pt.x - width / 2, work.left + margin, MAXI(work.left + margin, work.right - width - margin));
    int y = CLAMPI(pt.y - height / 2, work.top + margin, MAXI(work.top + margin, work.bottom - height - margin));

    HWND w = CreateWindowExW(WS_EX_TOOLWINDOW, LEAVE_CLASS, L"Mica", WS_POPUP, x, y, width, height, owner, NULL, inst, NULL);
    if (!w) {
        if (lv.body) DeleteObject(lv.body);
        if (lv.bold) DeleteObject(lv.bold);
        return (int)lang_dialog_box(inst, IDD_LEAVE, owner, leave_fallback_proc);
    }
    DWORD round = 2; /* DWMWCP_ROUND */
    lv.border = FAILED(DwmSetWindowAttribute(w, 33, &round, sizeof round)) || lv.high;
    BOOL use_dark = lv.dark;
    DwmSetWindowAttribute(w, 20, &use_dark, sizeof use_dark);

    bool owner_enabled = owner && IsWindowEnabled(owner);
    if (owner_enabled)
        EnableWindow(owner, FALSE);
    ShowWindow(w, SW_SHOW);
    SetForegroundWindow(w);
    MSG msg;
    while (!lv.result) {
        BOOL got = GetMessageW(&msg, NULL, 0, 0);
        if (got <= 0) {
            if (!got)
                PostQuitMessage((int)msg.wParam);
            lv.result = IDCANCEL;
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    int res = lv.result;
    bool keep = lv.keep;
    if (owner_enabled && IsWindow(owner))
        EnableWindow(owner, TRUE); /* first, so owner keeps focus cleanly */
    if (IsWindow(w))
        DestroyWindow(w);
    if (lv.body)
        DeleteObject(lv.body);
    if (lv.bold)
        DeleteObject(lv.bold);
    lv.body = lv.bold = NULL;
    if (!keep) /* not again: for this run, and into the file */
        ov_host_disable_exit_ask();
    if (res != IDOK && owner && IsWindow(owner) && IsWindowVisible(owner))
        SetForegroundWindow(owner);
    return res;
}

/* May a capture that holds something be left? Asked above owner while the settings want it
 * (exit_ask, unless open_capture is enabled); the question has a box that switches it off. */
bool leave_ok(HWND owner)
{
    if (!ov_host_exit_ask())
        return true;
    if (g_ov_asking)
        return false; /* it is being asked: that answer decides */
    g_ov_asking = true;
    ov_qr_hide();
    bool go = leave_popup(owner) == IDOK;
    g_ov_asking = false;
    if (!go && ov_active())
        ov_qr_on_state_change();
    return go;
}

/* The user leaves the capture: Esc, the close button. With a selection made there is work to lose. */
void ov_leave(void)
{
    bool work = *(int32_t *)(O + OV_PHASE) == PH_EDIT;
    if (ov_picture) /* nothing is lost with a given picture unless something was drawn on it */
        work = *(int32_t *)(O + OV_NANN) > 0 || O[OV_TE_ON];
    if (work && !leave_ok(*(HWND *)(O + OV_HWND)))
        return;
    ov_cancel();
}

/* ---- the selection's position and size ----------------------------------------------------- */

static const short kPresets[][2] = {{1920, 1080}, {1600, 900}, {1280, 720}, {1080, 1080},
                                    {1024, 768},  {800, 600},  {640, 480}};
static int g_size[4]; /* x, y, w, h on the screen: the dialog's start, and what it was confirmed with */

/* A number typed into the dialog, with spaces around it and a minus sign. Past a million it is a million, which the
 * clamp makes what fits. False when there is none. */
static bool size_num(const WCHAR *s, int *v)
{
    while (*s == L' ')
        s++;
    bool neg = *s == L'-';
    if (neg)
        s++;
    if (*s < L'0' || *s > L'9')
        return false;
    int x = 0;
    while (*s >= L'0' && *s <= L'9') {
        x = x * 10 + (*s++ - L'0');
        if (x > 1000000)
            x = 1000000;
    }
    while (*s == L' ')
        s++;
    if (*s)
        return false;
    *v = neg ? -x : x;
    return true;
}

/* x, y, w, h on the screen, as `capture --rect` takes them, as a selection of the overlay, which covers vw x vh from
 * vx, vy: at least 1 x 1 as the handles leave it, at most all of it, and moved back where it reaches past an edge. */
static RECT size_clamp(const int *v, int vx, int vy, int vw, int vh)
{
    int w = v[2] < 1 ? 1 : v[2] > vw ? vw : v[2];
    int h = v[3] < 1 ? 1 : v[3] > vh ? vh : v[3];
    int x = v[0] - vx, y = v[1] - vy;
    x = x < 0 ? 0 : x > vw - w ? vw - w : x;
    y = y < 0 ? 0 : y > vh - h ? vh - h : y;
    return (RECT){x, y, x + w, y + h};
}

#define SZ_COMBO_COVER 1
static HWND sz_combo_dlg, sz_combo_hwnd, sz_combo_cover;
static WNDPROC sz_combo_base, sz_cover_base;
static bool sz_combo_hover;

static uint32_t sz_sys_rgb(int idx)
{
    COLORREF c = GetSysColor(idx);
    return ((uint32_t)GetRValue(c) << 16) | ((uint32_t)GetGValue(c) << 8) | (uint32_t)GetBValue(c);
}

static uint32_t sz_rgb(COLORREF c)
{
    return ((uint32_t)GetRValue(c) << 16) | ((uint32_t)GetGValue(c) << 8) | (uint32_t)GetBValue(c);
}

static void sz_dropdown_theme(HWND dlg, HWND cb, UiDropdownTheme *out)
{
    memset(out, 0, sizeof *out);
    HIGHCONTRASTW hc = {sizeof hc};
    bool high = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof hc, &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON) != 0;
    bool dark = !high && theme_is_dark(ov_host_theme());
    out->high = high;
    out->dark = dark;
    out->topmost = true;
    out->sep_after = -1;
    out->font = (HFONT)SendMessageW(cb, WM_GETFONT, 0, 0);
    if (!out->font && dlg)
        out->font = (HFONT)SendMessageW(dlg, WM_GETFONT, 0, 0);
    if (high) {
        out->bg = GetSysColor(COLOR_WINDOW);
        out->border = GetSysColor(COLOR_WINDOWTEXT);
        out->ink = GetSysColor(COLOR_WINDOWTEXT);
        out->muted = GetSysColor(COLOR_GRAYTEXT);
        out->hover_bg = GetSysColor(COLOR_HIGHLIGHT);
        out->hover_fg = GetSysColor(COLOR_HIGHLIGHTTEXT);
        out->sel_bg = GetSysColor(COLOR_HIGHLIGHT);
        out->sel_fg = GetSysColor(COLOR_HIGHLIGHTTEXT);
        out->check_fg = GetSysColor(COLOR_HIGHLIGHTTEXT);
        out->sep = GetSysColor(COLOR_WINDOWTEXT);
        out->thumb = GetSysColor(COLOR_WINDOWTEXT);
    } else if (dark) {
        out->bg = RGB(30, 41, 59);
        out->border = RGB(51, 65, 85);
        out->ink = RGB(248, 250, 252);
        out->muted = RGB(148, 163, 184);
        out->hover_bg = RGB(42, 55, 76);
        out->hover_fg = RGB(248, 250, 252);
        out->sel_bg = RGB(15, 46, 36);
        out->sel_fg = RGB(110, 231, 183);
        out->check_fg = RGB(32, 196, 133);
        out->sep = RGB(51, 65, 85);
        out->thumb = RGB(107, 114, 128);
    } else {
        out->bg = RGB(255, 255, 255);
        out->border = RGB(229, 231, 235);
        out->ink = RGB(17, 24, 39);
        out->muted = RGB(107, 114, 128);
        out->hover_bg = RGB(244, 245, 246);
        out->hover_fg = RGB(17, 24, 39);
        out->sel_bg = RGB(234, 248, 242);
        out->sel_fg = RGB(16, 138, 89);
        out->check_fg = RGB(21, 172, 112);
        out->sep = RGB(229, 231, 235);
        out->thumb = RGB(180, 186, 196);
    }
}

static void sz_fit_cover(HWND cb, HWND cover)
{
    RECT r;
    if (cb && cover && GetClientRect(cb, &r))
        SetWindowPos(cover, HWND_TOP, 0, 0, r.right, r.bottom, SWP_NOACTIVATE);
}

static LRESULT CALLBACK sz_cover_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    WNDPROC base = sz_cover_base;
    if (m == WM_NCHITTEST)
        return HTTRANSPARENT;
    if (m == WM_ERASEBKGND)
        return 1;
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC win = BeginPaint(h, &ps);
        HWND cb = GetParent(h);
        RECT r;
        if (cb && GetClientRect(cb, &r) && r.right > 0 && r.bottom > 0) {
            int w = r.right, ht = r.bottom;
            Img im = {0};
            if (img_create(&im, w, ht)) {
                UINT dpi = GetDpiForWindow(cb);
                float sc = (dpi ? (float)dpi : 96.f) / 96.f;
                UiDropdownTheme th;
                sz_dropdown_theme(sz_combo_dlg, cb, &th);
                bool enabled = IsWindowEnabled(cb) != 0;
                bool open = ui_dropdown_is_open(cb);
                bool hot = enabled && (sz_combo_hover || open);
                Surf s = surf_img(&im, 0, 0);
                d_fill(&s, (RECT){0, 0, w, ht}, sz_sys_rgb(COLOR_3DFACE));
                uint32_t face = th.high ? sz_rgb(th.bg)
                              : th.dark ? (hot && !open ? 0x334155u : 0x2A374Cu)
                                        : (hot && !open ? 0xF8FAFCu : 0xFFFFFFu);
                uint32_t border = open    ? sz_rgb(th.high ? th.ink : th.check_fg)
                                : th.high ? sz_rgb(th.ink)
                                : hot     ? (th.dark ? 0x64748Bu : 0x9CA3AFu)
                                          : (th.dark ? 0x334155u : 0xD1D5DBu);
                float rad = 6.f * sc;
                ui_round_fill(&s, (RECT){0, 0, w, ht}, rad, face, 255);
                ui_round_border(&s, (RECT){0, 0, w, ht}, rad, (open || GetFocus() == cb) ? 1.5f : 1.f,
                                (GetFocus() == cb && !open && !th.high) ? sz_rgb(th.check_fg) : border, 255);
                WCHAR txt[128];
                GetWindowTextW(cb, txt, COUNTOF(txt));
                HGDIOBJ old = SelectObject(im.dc, th.font ? th.font : (HFONT)GetStockObject(DEFAULT_GUI_FONT));
                SetBkMode(im.dc, TRANSPARENT);
                SetTextColor(im.dc, enabled ? th.ink : th.muted);
                RECT tr = {(int)(9.f * sc), 0, MAXI((int)(10.f * sc), w - (int)(22.f * sc)), ht};
                DrawTextW(im.dc, txt, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
                SelectObject(im.dc, old);
                float cx = (float)w - 12.f * sc, cy = (float)ht * 0.5f, d = 3.5f * sc;
                float lw = fmaxf(1.2f, 1.3f * sc);
                uint32_t cc = open ? sz_rgb(th.high ? th.ink : th.check_fg) : sz_rgb(enabled ? th.muted : th.border);
                if (open) {
                    d_line(&s, cx - d, cy + d * 0.45f, cx, cy - d * 0.45f, lw, cc, 255);
                    d_line(&s, cx, cy - d * 0.45f, cx + d, cy + d * 0.45f, lw, cc, 255);
                } else {
                    d_line(&s, cx - d, cy - d * 0.45f, cx, cy + d * 0.45f, lw, cc, 255);
                    d_line(&s, cx, cy + d * 0.45f, cx + d, cy - d * 0.45f, lw, cc, 255);
                }
                GdiFlush();
                BitBlt(win, 0, 0, w, ht, im.dc, 0, 0, SRCCOPY);
                img_destroy(&im);
            }
        }
        EndPaint(h, &ps);
        return 0;
    }
    if (m == WM_NCDESTROY) {
        if (sz_combo_cover == h)
            sz_combo_cover = NULL;
        sz_cover_base = NULL;
    }
    return base ? CallWindowProcW(base, h, m, wp, lp) : DefWindowProcW(h, m, wp, lp);
}

static LRESULT CALLBACK sz_combo_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    WNDPROC base = sz_combo_base;
    HWND cover = GetDlgItem(h, SZ_COMBO_COVER);
    if (m == WM_ERASEBKGND)
        return 1;
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        BeginPaint(h, &ps);
        EndPaint(h, &ps);
        if (cover)
            InvalidateRect(cover, NULL, FALSE);
        return 0;
    }
    if (m == WM_SETCURSOR && IsWindowEnabled(h)) {
        SetCursor(LoadCursorW(NULL, IDC_HAND));
        return TRUE;
    }
    if (m == WM_MOUSEMOVE && !sz_combo_hover) {
        sz_combo_hover = true;
        TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
        if (cover)
            InvalidateRect(cover, NULL, FALSE);
    } else if (m == WM_MOUSELEAVE && sz_combo_hover) {
        sz_combo_hover = false;
        if (cover)
            InvalidateRect(cover, NULL, FALSE);
    } else if (m == WM_NCDESTROY) {
        if (ui_dropdown_is_open(h))
            ui_dropdown_close();
        sz_combo_hover = false;
        if (sz_combo_hwnd == h)
            sz_combo_hwnd = NULL;
        sz_combo_base = NULL;
    }
    if (m == WM_LBUTTONDOWN || m == WM_LBUTTONDBLCLK) {
        SetFocus(h);
        if (IsWindowEnabled(h)) {
            UiDropdownTheme theme;
            sz_dropdown_theme(sz_combo_dlg, h, &theme);
            ui_dropdown_open(h, &theme);
        }
        return 0;
    }
    if (m == CB_SHOWDROPDOWN) {
        if (wp) {
            if (IsWindowEnabled(h)) {
                UiDropdownTheme theme;
                sz_dropdown_theme(sz_combo_dlg, h, &theme);
                ui_dropdown_open(h, &theme);
            }
        } else if (ui_dropdown_is_open(h)) {
            ui_dropdown_close();
        }
        return TRUE;
    }
    if (m == CB_GETDROPPEDSTATE)
        return ui_dropdown_is_open(h) ? TRUE : FALSE;
    if (m == WM_KEYDOWN && (wp == VK_F4 || wp == VK_SPACE) && !(lp & (1L << 30)) && IsWindowEnabled(h)) {
        UiDropdownTheme theme;
        sz_dropdown_theme(sz_combo_dlg, h, &theme);
        ui_dropdown_open(h, &theme);
        return 0;
    }
    if (m == WM_SYSKEYDOWN && (wp == VK_DOWN || wp == VK_UP) &&
        ((lp & (1L << 29)) != 0 || GetKeyState(VK_MENU) < 0) && IsWindowEnabled(h)) {
        UiDropdownTheme theme;
        sz_dropdown_theme(sz_combo_dlg, h, &theme);
        ui_dropdown_open(h, &theme);
        return 0;
    }
    LRESULT res = base ? CallWindowProcW(base, h, m, wp, lp) : DefWindowProcW(h, m, wp, lp);
    if (m == WM_SIZE && cover)
        sz_fit_cover(h, cover);
    if (cover && (m == CB_SETCURSEL || m == WM_SETFOCUS || m == WM_KILLFOCUS || m == WM_ENABLE ||
                  m == CB_SHOWDROPDOWN || m == WM_KEYUP || m == WM_LBUTTONUP || m == WM_SETFONT))
        InvalidateRect(cover, NULL, FALSE);
    return res;
}

static INT_PTR CALLBACK size_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    static const int ids[4] = {IDC_SZ_X, IDC_SZ_Y, IDC_SZ_W, IDC_SZ_H};
    WCHAR t[24];
    (void)lp;
    switch (m) {
    case WM_INITDIALOG: {
        SetWindowTextW(h, T(SC_SIZE));
        SetDlgItemTextW(h, IDC_SZ_POS, T(SZ_POS));
        SetDlgItemTextW(h, IDC_SZ_SIZE, T(SZ_SIZE));
        SetDlgItemTextW(h, IDC_SZ_BY, L"\x00D7");
        SetDlgItemTextW(h, IDC_SZ_PRESET_LABEL, T(SZ_PRESET));
        SetDlgItemTextW(h, IDOK, T(OK_BTN));
        SetDlgItemTextW(h, IDCANCEL, T(O_CANCEL_BTN));
        for (int i = 0; i < 4; i++)
            SetDlgItemInt(h, ids[i], (UINT)g_size[i], TRUE);
        HWND cb = GetDlgItem(h, IDC_SZ_PRESET);
        for (int i = 0; i < COUNTOF(kPresets); i++) {
            wsprintfW(t, L"%d \x00D7 %d", kPresets[i][0], kPresets[i][1]);
            SendMessageW(cb, CB_ADDSTRING, 0, (LPARAM)t);
        }
        if (cb) {
            sz_combo_dlg = h;
            sz_combo_hwnd = cb;
            sz_combo_hover = false;
            SetWindowLongPtrW(cb, GWL_STYLE, GetWindowLongPtrW(cb, GWL_STYLE) | WS_CLIPCHILDREN);
            sz_combo_base = (WNDPROC)SetWindowLongPtrW(cb, GWLP_WNDPROC, (LONG_PTR)sz_combo_proc);
            HWND cover = CreateWindowW(L"STATIC", NULL, WS_CHILD | WS_VISIBLE | WS_DISABLED, 0, 0, 0, 0,
                                       cb, (HMENU)(INT_PTR)SZ_COMBO_COVER, GetModuleHandleW(NULL), NULL);
            if (cover) {
                sz_combo_cover = cover;
                sz_cover_base = (WNDPROC)SetWindowLongPtrW(cover, GWLP_WNDPROC, (LONG_PTR)sz_cover_proc);
                sz_fit_cover(cb, cover);
            }
        }
        return TRUE;
    }
    case WM_DESTROY:
        ui_dropdown_close();
        sz_combo_dlg = NULL;
        sz_combo_hover = false;
        return FALSE;
    case WM_COMMAND:
        if (LOWORD(wp) == IDC_SZ_PRESET && HIWORD(wp) == CBN_SELCHANGE) { /* its width and height; the place stays */
            int i = (int)SendDlgItemMessageW(h, IDC_SZ_PRESET, CB_GETCURSEL, 0, 0);
            if (i >= 0 && i < COUNTOF(kPresets)) {
                SetDlgItemInt(h, IDC_SZ_W, (UINT)kPresets[i][0], FALSE);
                SetDlgItemInt(h, IDC_SZ_H, (UINT)kPresets[i][1], FALSE);
            }
            return TRUE;
        }
        if (LOWORD(wp) == IDOK) /* a box without a number keeps what it had */
            for (int i = 0; i < 4; i++) {
                GetDlgItemTextW(h, ids[i], t, COUNTOF(t));
                size_num(t, &g_size[i]);
            }
        if (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL) {
            ui_dropdown_close();
            EndDialog(h, LOWORD(wp));
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/* The capture's dialog for the selection's position and size (Ctrl+R, a click on the size label), above the overlay.
 * It starts from the selection; while choosing, from the window in the highlight, else the monitor under the cursor.
 * True when it is confirmed: r is then the selection, in the overlay's coordinates, for the overlay to take. */
bool size_ask(RECT *r)
{
    const Shot *sh = (const Shot *)(O + OV_SHOT);
    const RECT *hl = (const RECT *)(O + OV_HL);
    if (g_ov_asking)
        return false;
    if (*(int32_t *)(O + OV_PHASE) == PH_EDIT) {
        *r = *(const RECT *)(O + OV_SEL);
    } else if (hl->right > hl->left && hl->bottom > hl->top) {
        *r = *hl;
    } else {
        POINT at = *(const POINT *)(O + OV_CUR);
        MONITORINFO mi = {sizeof mi};
        at.x += sh->vx, at.y += sh->vy;
        GetMonitorInfoW(MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST), &mi);
        *r = mi.rcMonitor;
        OffsetRect(r, -sh->vx, -sh->vy);
    }
    g_size[0] = sh->vx + r->left, g_size[1] = sh->vy + r->top;
    g_size[2] = r->right - r->left, g_size[3] = r->bottom - r->top;
    g_ov_asking = true; /* the hotkeys wait for it, as for the question before leaving */
    ov_qr_hide();
    bool ok = lang_dialog_box(GetModuleHandleW(NULL), IDD_SIZE, *(HWND *)(O + OV_HWND), size_proc) == IDOK;
    g_ov_asking = false;
    if (!ok || !ov_active()) {
        if (ov_active())
            ov_qr_on_state_change();
        return false;
    }
    *r = size_clamp(g_size, sh->vx, sh->vy, sh->vw, sh->vh);
    return true;
}
