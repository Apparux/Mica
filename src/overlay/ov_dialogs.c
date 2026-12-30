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

/* Tactile single-surface modal confirmation matching Mica's Slate + Emerald theme. */
#define LEAVE_CLASS L"Mica.leave"
enum { LV_OK = 0, LV_CANCEL = 1, LV_CHECK = 2 };

static struct {
    bool dark, high, border, keep, keys;
    int result;           /* 0 while open, else IDOK or IDCANCEL */
    int focus, hot, down; /* LV_* or -1 */
    float scale;
    uint32_t card, card_sheen, line, ink, muted, muted_hot;
    uint32_t sec_top, sec_bot, sec_hover_t, sec_hover_b, sec_down_t, sec_down_b;
    uint32_t sec_bdr_t, sec_bdr_b, sec_bdr_hot_t, sec_bdr_hot_b, sec_ink, sec_ink_hot;
    uint32_t pri_top, pri_bot, pri_hover_t, pri_hover_b, pri_down_t, pri_down_b;
    uint32_t pri_bdr_t, pri_bdr_b, pri_bdr_hot_t, pri_bdr_hot_b, on_pri;
    uint32_t cb_on_bg, cb_on_hot, cb_on_down, cb_on_bdr, cb_on_bdr_hot, cb_tick, cb_tick_hot;
    uint32_t cb_off_bg, cb_off_hot, cb_off_bdr, cb_off_bdr_hot;
    uint32_t focus_ring;
    HFONT title, btn, small;
    RECT ask, check_row, check_box, check_text, button[2];
} lv;

static int lv_dip(int v) { return (int)((float)v * lv.scale + 0.5f); }

static void lv_free_fonts(void)
{
    HFONT *all[] = {&lv.title, &lv.btn, &lv.small};
    for (int i = 0; i < (int)COUNTOF(all); i++) {
        if (*all[i]) {
            DeleteObject(*all[i]);
            *all[i] = NULL;
        }
    }
}

static void lv_round_grad_box(const Surf *s, RECT r, float radius, float border_w,
                              uint32_t fill_top, uint32_t fill_bot,
                              uint32_t bdr_top, uint32_t bdr_bot)
{
    if (!s || !s->px || r.right <= r.left || r.bottom <= r.top)
        return;
    GdiFlush();
    float w = (float)(r.right - r.left), h = (float)(r.bottom - r.top);
    float cx = (float)r.left + w * 0.5f, cy = (float)r.top + h * 0.5f;
    float hw = w * 0.5f, hh = h * 0.5f;
    float rad = CLAMPI(radius, 0.f, MINI(hw, hh));
    int x0 = MAXI(s->clip.left, r.left - 1), y0 = MAXI(s->clip.top, r.top - 1);
    int x1 = MINI(s->clip.right, r.right + 1), y1 = MINI(s->clip.bottom, r.bottom + 1);
    if (x0 >= x1 || y0 >= y1)
        return;
    for (int y = y0; y < y1; y++) {
        float t = CLAMPI(((float)y + 0.5f - (float)r.top) / h, 0.f, 1.f);
        uint32_t fill = ui_mix_rgb(fill_top, fill_bot, t);
        uint32_t bdr = ui_mix_rgb(bdr_top, bdr_bot, t);
        float qy = fabsf((float)y + 0.5f - cy) - (hh - rad);
        uint32_t *row = surf_at(s, x0, y);
        for (int x = x0; x < x1; x++, row++) {
            float qx = fabsf((float)x + 0.5f - cx) - (hw - rad);
            float d = (qx > 0.f && qy > 0.f) ? sqrtf(qx * qx + qy * qy) - rad : MAXI(qx, qy) - rad;
            float cov_out = CLAMPI(0.5f - d, 0.f, 1.f);
            if (cov_out <= 0.002f)
                continue;
            float cov_in = border_w > 0.f ? CLAMPI(0.5f - d - border_w, 0.f, 1.f) : cov_out;
            uint32_t bg = *row & 0xFFFFFFu;
            uint32_t target = border_w > 0.f ? ui_mix_rgb(bdr, fill, cov_in / cov_out) : fill;
            *row = 0xFF000000u | ui_mix_rgb(bg, target, cov_out);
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
        lv.card = lv.card_sheen = lv.cb_off_bg = lv.cb_off_hot = ui_sys_rgb(COLOR_WINDOW);
        lv.ink = lv.muted = lv.muted_hot = lv.line = lv.sec_ink = lv.sec_ink_hot = lv.focus_ring =
            ui_sys_rgb(COLOR_WINDOWTEXT);
        lv.sec_bdr_t = lv.sec_bdr_b = lv.sec_bdr_hot_t = lv.sec_bdr_hot_b = lv.pri_bdr_t = lv.pri_bdr_b =
            lv.pri_bdr_hot_t = lv.pri_bdr_hot_b = lv.cb_on_bdr = lv.cb_on_bdr_hot = lv.cb_off_bdr =
                lv.cb_off_bdr_hot = lv.ink;
        lv.sec_top = lv.sec_bot = lv.sec_hover_t = lv.sec_hover_b = lv.sec_down_t = lv.sec_down_b =
            ui_sys_rgb(COLOR_BTNFACE);
        lv.pri_top = lv.pri_bot = lv.pri_hover_t = lv.pri_hover_b = lv.pri_down_t = lv.pri_down_b =
            lv.cb_on_bg = lv.cb_on_hot = lv.cb_on_down = ui_sys_rgb(COLOR_HIGHLIGHT);
        lv.on_pri = lv.cb_tick = lv.cb_tick_hot = ui_sys_rgb(COLOR_HIGHLIGHTTEXT);
    } else if (lv.dark) {
        lv.card = 0x1B2536u;
        lv.card_sheen = 0x29374Fu;
        lv.line = 0x334155u;
        lv.ink = 0xF8FAFCu;
        lv.muted = 0x94A3B8u;
        lv.muted_hot = 0xE2E8F0u;
        lv.sec_top = 0x2A374Cu;
        lv.sec_bot = 0x232F42u;
        lv.sec_hover_t = 0x33425Bu;
        lv.sec_hover_b = 0x2B384Eu;
        lv.sec_down_t = 0x1E293Bu;
        lv.sec_down_b = 0x232F42u;
        lv.sec_bdr_t = 0x3E4F6Bu;
        lv.sec_bdr_b = 0x303F57u;
        lv.sec_bdr_hot_t = 0x4E6282u;
        lv.sec_bdr_hot_b = 0x3B4C68u;
        lv.sec_ink = 0xE2E8F0u;
        lv.sec_ink_hot = 0xF8FAFCu;
        lv.pri_top = 0x1DB97Du;
        lv.pri_bot = 0x159D69u;
        lv.pri_hover_t = 0x23C788u;
        lv.pri_hover_b = 0x18AC73u;
        lv.pri_down_t = 0x128A5Bu;
        lv.pri_down_b = 0x159865u;
        lv.pri_bdr_t = 0x34D399u;
        lv.pri_bdr_b = 0x138E5Fu;
        lv.pri_bdr_hot_t = 0x4ADEA8u;
        lv.pri_bdr_hot_b = 0x169C68u;
        lv.on_pri = 0xFFFFFFu;
        lv.cb_on_bg = 0x13392Cu;
        lv.cb_on_hot = 0x174636u;
        lv.cb_on_down = 0x0F2E23u;
        lv.cb_on_bdr = 0x236D55u;
        lv.cb_on_bdr_hot = 0x2E8A6Cu;
        lv.cb_tick = 0x4ADEA8u;
        lv.cb_tick_hot = 0x6EE7B7u;
        lv.cb_off_bg = 0x151E2Du;
        lv.cb_off_hot = 0x1E293Bu;
        lv.cb_off_bdr = 0x3B4B64u;
        lv.cb_off_bdr_hot = 0x546885u;
        lv.focus_ring = 0x34D399u;
    } else {
        lv.card = 0xFFFFFFu;
        lv.card_sheen = 0xFFFFFFu;
        lv.line = 0xE2E8F0u;
        lv.ink = 0x111827u;
        lv.muted = 0x6B7280u;
        lv.muted_hot = 0x374151u;
        lv.sec_top = 0xF5F6F8u;
        lv.sec_bot = 0xECEEF2u;
        lv.sec_hover_t = 0xECEFF3u;
        lv.sec_hover_b = 0xE3E7EDu;
        lv.sec_down_t = 0xE0E4EAu;
        lv.sec_down_b = 0xE6E9EFu;
        lv.sec_bdr_t = 0xE5E7EBu;
        lv.sec_bdr_b = 0xD8DCE3u;
        lv.sec_bdr_hot_t = 0xD6DAE2u;
        lv.sec_bdr_hot_b = 0xC8CED8u;
        lv.sec_ink = 0x1F2937u;
        lv.sec_ink_hot = 0x111827u;
        lv.pri_top = 0x1AB879u;
        lv.pri_bot = 0x139E67u;
        lv.pri_hover_t = 0x15AA6Fu;
        lv.pri_hover_b = 0x10905Du;
        lv.pri_down_t = 0x0E8556u;
        lv.pri_down_b = 0x11915Eu;
        lv.pri_bdr_t = 0x26C486u;
        lv.pri_bdr_b = 0x12915Fu;
        lv.pri_bdr_hot_t = 0x20B67Bu;
        lv.pri_bdr_hot_b = 0x0E8354u;
        lv.on_pri = 0xFFFFFFu;
        lv.cb_on_bg = 0xE7F7F0u;
        lv.cb_on_hot = 0xD7F2E6u;
        lv.cb_on_down = 0xC5EBD9u;
        lv.cb_on_bdr = 0x8FD9B8u;
        lv.cb_on_bdr_hot = 0x69CA9Fu;
        lv.cb_tick = 0x129460u;
        lv.cb_tick_hot = 0x0E7D51u;
        lv.cb_off_bg = 0xFFFFFFu;
        lv.cb_off_hot = 0xF9FAFBu;
        lv.cb_off_bdr = 0xD1D5DBu;
        lv.cb_off_bdr_hot = 0x9CA3AFu;
        lv.focus_ring = 0x15AC70u;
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
    Img im = {0};
    if (!img_create(&im, r.right, r.bottom))
        return;
    Surf s = surf_img(&im, 0, 0);

    d_fill(&s, r, lv.card);
    if (lv.dark && !lv.border)
        d_fill(&s, (RECT){0, 0, r.right, 1}, lv.card_sheen);

    /* Quiet tinted checkbox */
    bool c_lit = lv.hot == LV_CHECK, c_down = c_lit && lv.down == LV_CHECK;
    float cb_rad = 3.5f * lv.scale;
    float ring_w = 1.4f * lv.scale;
    if (ring_w < 1.4f)
        ring_w = 1.4f;
    RECT cb = lv.check_box;
    if (lv.keep) {
        uint32_t fill = c_down ? lv.cb_on_down : c_lit ? lv.cb_on_hot : lv.cb_on_bg;
        uint32_t bdr = c_lit ? lv.cb_on_bdr_hot : lv.cb_on_bdr;
        ui_round_box(&s, cb, cb_rad, 1.f, fill, bdr);
        float cl = (float)cb.left, ct_y = (float)cb.top, cs = (float)(cb.right - cb.left);
        float cw = 1.45f * lv.scale;
        if (cw < 1.35f)
            cw = 1.35f;
        uint32_t tick_c = c_lit ? lv.cb_tick_hot : lv.cb_tick;
        d_line(&s, cl + cs * .24f, ct_y + cs * .52f, cl + cs * .43f, ct_y + cs * .70f, cw, tick_c, 255);
        d_line(&s, cl + cs * .43f, ct_y + cs * .70f, cl + cs * .77f, ct_y + cs * .32f, cw, tick_c, 255);
    } else {
        ui_round_box(&s, cb, cb_rad, 1.f, c_lit ? lv.cb_off_hot : lv.cb_off_bg,
                     c_lit ? lv.cb_off_bdr_hot : lv.cb_off_bdr);
    }
    if (lv.keys && lv.focus == LV_CHECK) {
        RECT fr = cb;
        int pad_f = lv_dip(2);
        InflateRect(&fr, pad_f, pad_f);
        ui_round_stroke(&s, fr, cb_rad + (float)pad_f, ring_w, lv.focus_ring);
    }

    /* Compact right-aligned buttons: Cancel (left) and Leave (right) */
    float rad = (float)lv_dip(6);
    for (int i = 0; i < 2; i++) {
        RECT b = lv.button[i];
        bool primary = i == LV_OK, lit = lv.hot == i, pressed = lit && lv.down == i;
        uint32_t ft = primary ? (pressed ? lv.pri_down_t : lit ? lv.pri_hover_t : lv.pri_top)
                              : (pressed ? lv.sec_down_t : lit ? lv.sec_hover_t : lv.sec_top);
        uint32_t fb = primary ? (pressed ? lv.pri_down_b : lit ? lv.pri_hover_b : lv.pri_bot)
                              : (pressed ? lv.sec_down_b : lit ? lv.sec_hover_b : lv.sec_bot);
        uint32_t bt = primary ? (pressed ? lv.pri_bdr_b : lit ? lv.pri_bdr_hot_t : lv.pri_bdr_t)
                              : (pressed ? lv.sec_bdr_b : lit ? lv.sec_bdr_hot_t : lv.sec_bdr_t);
        uint32_t bb = primary ? (pressed ? lv.pri_bdr_b : lit ? lv.pri_bdr_hot_b : lv.pri_bdr_b)
                              : (pressed ? lv.sec_bdr_b : lit ? lv.sec_bdr_hot_b : lv.sec_bdr_b);
        lv_round_grad_box(&s, b, rad, 1.f, ft, fb, bt, bb);
        if (lv.keys && lv.focus == i) {
            RECT fr = b;
            int pad_f = lv_dip(2);
            InflateRect(&fr, pad_f, pad_f);
            ui_round_stroke(&s, fr, rad + (float)pad_f, ring_w, lv.focus_ring);
        }
    }

    if (lv.border)
        d_frame(&s, r, 1, lv.line);

    HGDIOBJ old_font = SelectObject(im.dc, lv.title);
    SetBkMode(im.dc, TRANSPARENT);
    SetTextColor(im.dc, ui_cref(lv.ink));
    RECT ask = lv.ask;
    DrawTextW(im.dc, T(LEAVE_ASK), -1, &ask, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);

    SelectObject(im.dc, lv.small);
    SetTextColor(im.dc, ui_cref(c_lit ? lv.muted_hot : lv.muted));
    RECT ct = lv.check_text;
    DrawTextW(im.dc, T(LEAVE_KEEP), -1, &ct, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);

    SelectObject(im.dc, lv.btn);
    for (int i = 0; i < 2; i++) {
        RECT b = lv.button[i];
        bool primary = i == LV_OK, lit = lv.hot == i;
        SetTextColor(im.dc, ui_cref(primary ? lv.on_pri : (lit ? lv.sec_ink_hot : lv.sec_ink)));
        DrawTextW(im.dc, primary ? T(LEAVE_YES) : T(O_CANCEL_BTN), -1, &b,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }

    GdiFlush();
    BitBlt(target, 0, 0, r.right, r.bottom, im.dc, 0, 0, SRCCOPY);
    SelectObject(im.dc, old_font);
    img_destroy(&im);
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
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT && (HWND)w == h) {
            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(h, &pt);
            int hit = lv_hit(MAKELPARAM(pt.x, pt.y));
            SetCursor(LoadCursorW(NULL, hit >= 0 ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;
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
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfOutPrecision = OUT_DEFAULT_PRECIS;
    lf.lfClipPrecision = CLIP_DEFAULT_PRECIS;
    lf.lfQuality = CLEARTYPE_QUALITY;
    lf.lfPitchAndFamily = DEFAULT_PITCH;
    lstrcpynW(lf.lfFaceName, ui_font_face(), LF_FACESIZE);
    lf.lfHeight = -lv_dip(15);
    lf.lfWeight = FW_MEDIUM;
    lv.title = CreateFontIndirectW(&lf);
    lf.lfHeight = -lv_dip(12);
    lf.lfWeight = FW_MEDIUM;
    lv.btn = CreateFontIndirectW(&lf);
    lf.lfHeight = -lv_dip(12);
    lf.lfWeight = FW_NORMAL;
    lv.small = CreateFontIndirectW(&lf);

    int pad_x = lv_dip(18), pad_top = lv_dip(18), pad_bot = lv_dip(16);
    int gap_chk = lv_dip(8), gap_btn = lv_dip(16);
    int cb_sz = lv_dip(14), cb_gap = lv_dip(7), bh = lv_dip(28), bgap = lv_dip(8);
    int btn_each = lv_dip(58);
    int ask_h = lv_dip(20), ask_one_w = lv_dip(170), chk_w = lv_dip(96), chk_h = cb_sz;
    int max_w = MAXI(lv_dip(220), (work.right - work.left) - lv_dip(32));
    int width = MINI(lv_dip(240), max_w);
    HDC dc = GetDC(owner);
    if (dc) {
        HGDIOBJ old = SelectObject(dc, lv.btn);
        RECT t_ok = {0}, t_cancel = {0};
        DrawTextW(dc, T(LEAVE_YES), -1, &t_ok, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
        DrawTextW(dc, T(O_CANCEL_BTN), -1, &t_cancel, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
        btn_each = MAXI(lv_dip(58), MAXI(t_ok.right, t_cancel.right) + lv_dip(24));

        RECT ct = {0};
        SelectObject(dc, lv.small);
        DrawTextW(dc, T(LEAVE_KEEP), -1, &ct, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
        chk_w = ct.right;
        chk_h = MAXI(cb_sz, ct.bottom);

        RECT ask1 = {0};
        SelectObject(dc, lv.title);
        DrawTextW(dc, T(LEAVE_ASK), -1, &ask1, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
        ask_one_w = ask1.right;

        int chk_total = cb_sz + cb_gap + chk_w;
        int btns_w = btn_each * 2 + bgap;
        int need_w = MAXI(lv_dip(240),
                          pad_x * 2 + MAXI(btns_w, MAXI(chk_total, MINI(lv_dip(320), ask_one_w))));
        width = MINI(need_w, max_w);

        RECT ask_rc = {0, 0, MAXI(1, width - pad_x * 2), 0};
        SelectObject(dc, lv.title);
        DrawTextW(dc, T(LEAVE_ASK), -1, &ask_rc, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        ask_h = MAXI(ask_rc.bottom, lv_dip(20));
        SelectObject(dc, old);
        ReleaseDC(owner, dc);
    } else {
        int chk_total = cb_sz + cb_gap + chk_w;
        int btns_w = btn_each * 2 + bgap;
        int need_w = MAXI(lv_dip(240),
                          pad_x * 2 + MAXI(btns_w, MAXI(chk_total, MINI(lv_dip(320), ask_one_w))));
        width = MINI(need_w, max_w);
    }

    int chk_total = cb_sz + cb_gap + chk_w;
    lv.ask = (RECT){pad_x, pad_top, width - pad_x, pad_top + ask_h};
    int chk_row_h = MAXI(lv_dip(18), chk_h + lv_dip(2));
    int chk_y = lv.ask.bottom + gap_chk;
    int cb_y = chk_y + (chk_row_h - cb_sz + 1) / 2;
    lv.check_box = (RECT){pad_x, cb_y, pad_x + cb_sz, cb_y + cb_sz};
    lv.check_text = (RECT){pad_x + cb_sz + cb_gap, chk_y, width - pad_x, chk_y + chk_row_h};
    lv.check_row = (RECT){pad_x - lv_dip(2), chk_y, MINI(width - pad_x, pad_x + chk_total + lv_dip(4)), chk_y + chk_row_h};

    int btn_y = chk_y + chk_row_h + gap_btn;
    int inner_w = width - pad_x * 2;
    if (btn_each * 2 + bgap > inner_w)
        btn_each = MAXI(lv_dip(48), (inner_w - bgap) / 2);
    lv.button[LV_OK] = (RECT){width - pad_x - btn_each, btn_y, width - pad_x, btn_y + bh};
    lv.button[LV_CANCEL] = (RECT){lv.button[LV_OK].left - bgap - btn_each, btn_y, lv.button[LV_OK].left - bgap, btn_y + bh};
    int height = btn_y + bh + pad_bot;

    int margin = lv_dip(8);
    int x = CLAMPI(pt.x - width / 2, work.left + margin, MAXI(work.left + margin, work.right - width - margin));
    int y = CLAMPI(pt.y - height / 2, work.top + margin, MAXI(work.top + margin, work.bottom - height - margin));

    HWND w = CreateWindowExW(WS_EX_TOOLWINDOW, LEAVE_CLASS, L"Mica", WS_POPUP, x, y, width, height, owner, NULL, inst, NULL);
    if (!w) {
        lv_free_fonts();
        return (int)lang_dialog_box(inst, IDD_LEAVE, owner, leave_fallback_proc);
    }
    DWORD round = 2; /* DWMWCP_ROUND */
    lv.border = FAILED(DwmSetWindowAttribute(w, 33, &round, sizeof round)) || lv.high;
    BOOL use_dark = lv.dark;
    DwmSetWindowAttribute(w, 20, &use_dark, sizeof use_dark);
    COLORREF bcol = lv.high ? 0xFFFFFFFF : ui_cref(lv.line);
    DwmSetWindowAttribute(w, 34, &bcol, sizeof bcol);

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
    lv_free_fonts();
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
