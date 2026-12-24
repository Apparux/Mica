/* Pin Shelf helper process (--shelf): show/hide animation, hover, context menu, and window procs. */
#include "shelf/shelf_internal.h"
#include "core/config.h"
#include "image/image.h"
#include "core/lang.h"
#include "ocr/ocr.h"
#include "pin/pin.h"
#include "ui/notice.h"
#include <dwmapi.h>
#include <math.h>
#include <windowsx.h>

#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x11
#endif

#ifndef SHELF_IDLE_MS
#define SHELF_IDLE_MS 20000 /* closed for so long: give the memory back, or leave when it is empty */
#endif

enum { CM_UNPIN = 1, CM_COPY, CM_SAVE, CM_OCR, CM_OPEN_DIR, CM_REMOVE, CM_CLEAR_ALL };

Shelf g_shelf;

static bool cursor_in_shelf_area(void);

static void shelf_set_hotkey_hint(const Config *cfg)
{
    g_shelf.hotkey_hint[0] = 0;
    if (cfg && cfg->vk[HK_SHELF_TOGGLE]) {
        hotkey_format(cfg->mod[HK_SHELF_TOGGLE], cfg->vk[HK_SHELF_TOGGLE], g_shelf.hotkey_hint);
        if (!lstrcmpiW(g_shelf.hotkey_hint, L"none"))
            g_shelf.hotkey_hint[0] = 0;
    }
}

bool shelf_is_open(void)
{
    return g_shelf.hwnd && IsWindowVisible(g_shelf.hwnd) && g_shelf.target_expand > 0.f;
}

/* ---- shelf window show / hide / animation / interaction ------------------ */

static float ease_out_cubic(float t)
{
    float u = 1.f - CLAMPI(t, 0.f, 1.f);
    return 1.f - u * u * u;
}

void shelf_position_window(bool repaint)
{
    float e = ease_out_cubic(g_shelf.expand);
    int x = g_shelf.work_rc.left + ((g_shelf.work_rc.right - g_shelf.work_rc.left) - g_shelf.bar_w) / 2;
    int y = g_shelf.work_rc.top + (int)lroundf((e - 1.f) * (float)g_shelf.bar_h);
    g_shelf.win_x = x;
    g_shelf.win_y = y;
    if (repaint || g_shelf.buf.w != g_shelf.bar_w || g_shelf.buf.h != g_shelf.bar_h)
        shelf_present(&g_shelf);
    SetWindowPos(g_shelf.hwnd, HWND_TOPMOST, x, y, g_shelf.bar_w, g_shelf.bar_h,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void shelf_open_on(HMONITOR mon, bool peek, bool pinned)
{
    if (!g_shelf.hwnd)
        return;
    MONITORINFO mi = {sizeof mi};
    if (!mon) {
        POINT pt = {0, 0};
        GetCursorPos(&pt);
        mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    }
    if (!GetMonitorInfoW(mon, &mi))
        return;

    KillTimer(g_shelf.hwnd, SHELF_TIMER_IDLE);
    KillTimer(g_shelf.hwnd, SHELF_TIMER_PREVIEW);

    g_shelf.active_mon = mon;
    g_shelf.work_rc = mi.rcWork;
    g_shelf.pinned_open = pinned;
    g_shelf.edge_hover_idx = -1;
    g_shelf.leave_tick = 0;
    g_shelf.peek_until = (peek && !pinned) ? (GetTickCount() + 2500u) : 0;
    g_shelf.entered_once = false;
    g_shelf.outside_btn_down = shelf_any_btn_down();
    shelf_ensure_all_thumbs();
    shelf_layout(&g_shelf);
    g_shelf.target_expand = 1.f;
    g_shelf.animating = true;
    g_shelf.expand = fmaxf(g_shelf.expand, g_shelf.drop_cue ? 0.35f : 0.12f);
    shelf_position_window(true);
    if (cursor_in_shelf_area()) {
        g_shelf.entered_once = true;
        g_shelf.peek_until = 0;
    }
    SetTimer(g_shelf.hwnd, SHELF_TIMER_ANIM, 16, NULL);
    shelf_sync_watch_timer();
}

void shelf_close(void)
{
    if (!g_shelf.hwnd)
        return;
    KillTimer(g_shelf.hwnd, SHELF_TIMER_PREVIEW);
    g_shelf.pinned_open = false;
    g_shelf.leave_tick = 0;
    g_shelf.peek_until = 0;
    g_shelf.entered_once = false;
    g_shelf.edge_hover_idx = -1;
    g_shelf.edge_rearm = true;
    g_shelf.hover_idx = -1;
    g_shelf.hover_clip = false;
    g_shelf.hover_del = false;
    g_shelf.hover_nav = 0;
    g_shelf.hover_hdr = 0;
    shelf_preview_hide(&g_shelf);
    g_shelf.target_expand = 0.f;
    if (g_shelf.expand <= 0.f) {
        ShowWindow(g_shelf.hwnd, SW_HIDE);
        shelf_sync_watch_timer();
        SetTimer(g_shelf.hwnd, SHELF_TIMER_IDLE, SHELF_IDLE_MS, NULL);
        return;
    }
    g_shelf.animating = true;
    SetTimer(g_shelf.hwnd, SHELF_TIMER_ANIM, 16, NULL);
    shelf_sync_watch_timer();
}

static void shelf_flash_toast(const WCHAR *msg)
{
    lstrcpynW(g_shelf.toast, msg ? msg : L"", COUNTOF(g_shelf.toast));
    SetTimer(g_shelf.hwnd, SHELF_TIMER_TOAST, 900, NULL);
    InvalidateRect(g_shelf.hwnd, NULL, FALSE);
}

static bool cursor_in_shelf_area(void)
{
    POINT pt;
    GetCursorPos(&pt);
    RECT shelf_rc = {0};
    bool has_shelf = g_shelf.hwnd && IsWindowVisible(g_shelf.hwnd) && g_shelf.bar_w > 0 && g_shelf.bar_h > 0;
    if (has_shelf) {
        SetRect(&shelf_rc, g_shelf.win_x, g_shelf.work_rc.top,
                g_shelf.win_x + g_shelf.bar_w, g_shelf.work_rc.top + g_shelf.bar_h);
        if (PtInRect(&shelf_rc, pt))
            return true;
    }
    RECT prev_rc = {0};
    if (g_shelf.preview_hwnd && IsWindowVisible(g_shelf.preview_hwnd) &&
        GetWindowRect(g_shelf.preview_hwnd, &prev_rc)) {
        if (PtInRect(&prev_rc, pt))
            return true;
        if (has_shelf && prev_rc.top >= shelf_rc.bottom) {
            RECT bridge = {MAXI(shelf_rc.left, prev_rc.left), shelf_rc.bottom,
                           MINI(shelf_rc.right, prev_rc.right), prev_rc.top};
            if (!rect_empty(&bridge) && PtInRect(&bridge, pt))
                return true;
        }
    }
    return false;
}

static void shelf_clear_hover(bool hide_preview)
{
    bool changed = g_shelf.hover_idx != -1 || g_shelf.hover_clip || g_shelf.hover_del ||
                   g_shelf.hover_nav != 0 || g_shelf.hover_hdr != 0;
    g_shelf.hover_idx = -1;
    g_shelf.hover_clip = false;
    g_shelf.hover_del = false;
    g_shelf.hover_nav = 0;
    g_shelf.hover_hdr = 0;
    if (g_shelf.hwnd) {
        KillTimer(g_shelf.hwnd, SHELF_TIMER_PREVIEW);
        if (changed)
            InvalidateRect(g_shelf.hwnd, NULL, FALSE);
    }
    if (hide_preview)
        shelf_preview_hide(&g_shelf);
}

static void shelf_watch_open(void)
{
    if (g_shelf.drop_cue) {
        if (!(GetAsyncKeyState(VK_LBUTTON) & 0x8000)) {
            g_shelf.drop_cue = false;
            shelf_close();
        }
        return;
    }

    if (g_shelf.in_menu || g_shelf.dragging || GetCapture() == g_shelf.hwnd) {
        g_shelf.leave_tick = 0;
        g_shelf.outside_btn_down = true;
        return;
    }

    bool inside = cursor_in_shelf_area();
    bool btn_down = shelf_any_btn_down();
    if (!inside && btn_down && !g_shelf.outside_btn_down) {
        shelf_close();
        return;
    }
    g_shelf.outside_btn_down = btn_down;

    if (inside) {
        g_shelf.entered_once = true;
        g_shelf.leave_tick = 0;
        g_shelf.peek_until = 0;
        return;
    }

    shelf_clear_hover(true);

    if (g_shelf.pinned_open && !g_shelf.entered_once)
        return;

    DWORD now = GetTickCount();
    if (g_shelf.peek_until) {
        if ((int32_t)(now - g_shelf.peek_until) >= 0)
            shelf_close();
        return;
    }

    if (!g_shelf.leave_tick)
        g_shelf.leave_tick = now;
    else if ((DWORD)(now - g_shelf.leave_tick) >= 280u)
        shelf_close();
}

static void shelf_view_bounds(int *vl, int *vr)
{
    *vl = g_shelf.max_scroll > 0 ? g_shelf.prev_rc.right + shelf_px(&g_shelf, 8.f) : shelf_px(&g_shelf, 8.f);
    *vr = g_shelf.max_scroll > 0 ? g_shelf.next_rc.left - shelf_px(&g_shelf, 8.f)
                                 : g_shelf.bar_w - shelf_px(&g_shelf, 8.f);
}

static void shelf_update_hover(POINT pt)
{
    int old_idx = g_shelf.hover_idx;
    bool old_clip = g_shelf.hover_clip;
    bool old_del = g_shelf.hover_del;
    int old_nav = g_shelf.hover_nav;
    int old_hdr = g_shelf.hover_hdr;

    g_shelf.hover_idx = -1;
    g_shelf.hover_clip = false;
    g_shelf.hover_del = false;
    g_shelf.hover_nav = 0;
    g_shelf.hover_hdr = 0;

    if (!g_shelf.drop_cue) {
        int hdr_h = shelf_px(&g_shelf, 40.f);
        int view_l, view_r;
        shelf_view_bounds(&view_l, &view_r);
        if (PtInRect(&g_shelf.btn_dir_rc, pt)) {
            g_shelf.hover_hdr = 1;
        } else if (PtInRect(&g_shelf.btn_clear_rc, pt)) {
            g_shelf.hover_hdr = 2;
        } else if (PtInRect(&g_shelf.btn_close_rc, pt)) {
            g_shelf.hover_hdr = 3;
        } else if (g_shelf.max_scroll > 0 && PtInRect(&g_shelf.prev_rc, pt)) {
            g_shelf.hover_nav = -1;
        } else if (g_shelf.max_scroll > 0 && PtInRect(&g_shelf.next_rc, pt)) {
            g_shelf.hover_nav = 1;
        } else if (pt.y >= hdr_h && pt.x >= view_l && pt.x < view_r) {
            for (int i = 0; i < g_shelf.count; i++) {
                if (PtInRect(&g_shelf.items[i].card_rc, pt)) {
                    g_shelf.hover_idx = i;
                    if (PtInRect(&g_shelf.items[i].clip_rc, pt))
                        g_shelf.hover_clip = true;
                    else if (PtInRect(&g_shelf.items[i].del_rc, pt))
                        g_shelf.hover_del = true;
                    break;
                }
            }
        }
    }

    if (old_idx != g_shelf.hover_idx || old_clip != g_shelf.hover_clip || old_del != g_shelf.hover_del ||
        old_nav != g_shelf.hover_nav || old_hdr != g_shelf.hover_hdr) {
        InvalidateRect(g_shelf.hwnd, NULL, FALSE);
        KillTimer(g_shelf.hwnd, SHELF_TIMER_PREVIEW);
        if (g_shelf.hover_idx >= 0 && !g_shelf.hover_clip && !g_shelf.hover_del &&
            !g_shelf.hover_hdr && !g_shelf.hover_nav && !g_shelf.dragging && !g_shelf.in_menu) {
            if (g_shelf.preview_hwnd && IsWindowVisible(g_shelf.preview_hwnd))
                shelf_preview_show(&g_shelf, g_shelf.hover_idx);
            else
                SetTimer(g_shelf.hwnd, SHELF_TIMER_PREVIEW, 280, NULL);
        } else {
            shelf_preview_hide(&g_shelf);
        }
    }
}

static void shelf_unpin_item(int idx)
{
    if (idx < 0 || idx >= g_shelf.count)
        return;
    ShelfItem *it = &g_shelf.items[idx];
    Img im = {0};
    if (!image_load(it->path, &im))
        return;

    RECT wr = {0};
    GetWindowRect(g_shelf.hwnd, &wr);
    int card_cx = wr.left + (it->card_rc.left + it->card_rc.right) / 2;
    int px = CLAMPI(card_cx - im.w / 2, (int)g_shelf.work_rc.left,
                    MAXI((int)g_shelf.work_rc.left, (int)g_shelf.work_rc.right - im.w));
    int py = CLAMPI(g_shelf.work_rc.top + g_shelf.bar_h + shelf_px(&g_shelf, 12.f),
                    (int)g_shelf.work_rc.top,
                    MAXI((int)g_shelf.work_rc.top, (int)g_shelf.work_rc.bottom - im.h));
    POINT at = {px, py};
    bool ok = pin_send(&im, &at);
    img_destroy(&im);
    if (ok) {
        shelf_remove_at(idx, true);
        if (g_shelf.count == 0)
            shelf_close();
    }
}

static void shelf_copy_item(int idx)
{
    if (idx < 0 || idx >= g_shelf.count)
        return;
    Img im = {0};
    if (!image_load(g_shelf.items[idx].path, &im))
        return;
    if (clip_put_image(g_shelf.hwnd, im.px, im.w, im.w, im.h))
        shelf_flash_toast(T(SH_COPIED));
    img_destroy(&im);
}

static void shelf_save_item(int idx)
{
    if (idx < 0 || idx >= g_shelf.count)
        return;
    Img im = {0};
    if (!image_load(g_shelf.items[idx].path, &im))
        return;
    WCHAR path[MAX_PATH * 2];
    RECT wr = {0};
    GetWindowRect(g_shelf.hwnd, &wr);
    RECT cr = g_shelf.items[idx].card_rc;
    int cx = wr.left + (cr.left + cr.right) / 2;
    int cy = wr.top + (cr.top + cr.bottom) / 2;
    g_shelf.in_menu = true;
    bool named = save_dialog(path, COUNTOF(path), cx, cy);
    bool ok = named && image_save(path, im.px, im.w, im.w, im.h);
    g_shelf.in_menu = false;
    img_destroy(&im);
    if (named)
        shelf_flash_toast(ok ? T(SH_SAVED) : T(SH_SAVE_FAILED));
}

static void shelf_ocr_item(int idx)
{
    if (idx < 0 || idx >= g_shelf.count)
        return;
    Img im = {0};
    if (!image_load(g_shelf.items[idx].path, &im))
        return;
    RECT wr = {0};
    GetWindowRect(g_shelf.hwnd, &wr);
    RECT cr = g_shelf.items[idx].card_rc;
    RECT beside = {wr.left + cr.left, wr.top + cr.top, wr.left + cr.right, wr.top + cr.bottom};
    ocr_picture(im.px, im.w, im.h, beside, NULL);
    img_destroy(&im);
}

static void shelf_clear_all(void)
{
    while (g_shelf.count > 0)
        shelf_remove_at(g_shelf.count - 1, true);
    shelf_close();
}

static void shelf_open_dir(void)
{
    if (config_keep_dir(g_shelf.save_dir, SHELF_DIR, true, g_shelf.cache_dir))
        shell_open(g_shelf.cache_dir, NULL);
}

static void shelf_context_menu(POINT screen_pt)
{
    POINT client_pt = screen_pt;
    ScreenToClient(g_shelf.hwnd, &client_pt);
    int idx = -1;
    int view_l, view_r;
    shelf_view_bounds(&view_l, &view_r);
    if (client_pt.x >= view_l && client_pt.x < view_r) {
        for (int i = 0; i < g_shelf.count; i++) {
            if (PtInRect(&g_shelf.items[i].card_rc, client_pt)) {
                idx = i;
                break;
            }
        }
    }

    ocr_refresh(NULL);
    HMENU m = CreatePopupMenu();
    if (!m)
        return;
    if (idx >= 0) {
        AppendMenuW(m, MF_STRING, CM_UNPIN, T(SH_UNPIN));
        AppendMenuW(m, MF_STRING, CM_COPY, T(SH_COPY));
        AppendMenuW(m, MF_STRING, CM_SAVE, T(SH_SAVE));
        if (ocr_there)
            AppendMenuW(m, MF_STRING, CM_OCR, T(SH_OCR));
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        AppendMenuW(m, MF_STRING, CM_OPEN_DIR, T(SH_OPEN_DIR));
        AppendMenuW(m, MF_STRING, CM_REMOVE, T(SH_REMOVE));
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        AppendMenuW(m, MF_STRING, CM_CLEAR_ALL, T(SH_CLEAR_ALL));
    } else {
        AppendMenuW(m, MF_STRING, CM_OPEN_DIR, T(SH_OPEN_DIR));
        if (g_shelf.count > 0)
            AppendMenuW(m, MF_STRING, CM_CLEAR_ALL, T(SH_CLEAR_ALL));
    }

    g_shelf.in_menu = true;
    KillTimer(g_shelf.hwnd, SHELF_TIMER_PREVIEW);
    shelf_preview_hide(&g_shelf);
    SetForegroundWindow(g_shelf.hwnd);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, screen_pt.x, screen_pt.y,
                             0, g_shelf.hwnd, NULL);
    DestroyMenu(m);
    PostMessageW(g_shelf.hwnd, WM_NULL, 0, 0);
    g_shelf.in_menu = false;

    switch (cmd) {
    case CM_UNPIN:
        shelf_unpin_item(idx);
        break;
    case CM_COPY:
        shelf_copy_item(idx);
        break;
    case CM_SAVE:
        shelf_save_item(idx);
        break;
    case CM_OCR:
        shelf_ocr_item(idx);
        g_shelf.pinned_open = false;
        break;
    case CM_OPEN_DIR:
        if (idx >= 0)
            shell_reveal_file(g_shelf.items[idx].path);
        else
            shelf_open_dir();
        shelf_close();
        break;
    case CM_REMOVE:
        shelf_remove_at(idx, true);
        if (g_shelf.count == 0)
            shelf_close();
        break;
    case CM_CLEAR_ALL:
        shelf_clear_all();
        break;
    }

    g_shelf.leave_tick = 0;
}

static LRESULT shelf_handle_copydata(const COPYDATASTRUCT *cd)
{
    if (!cd || g_shelf.leaving)
        return 0;
    if (cd->dwData == IPC_SHELF_ADD_PIXELS) {
        if (!cd->lpData || cd->cbData < sizeof(ShelfPixWire) || cd->cbData > SHELF_WIRE_LIMIT)
            return 0;
        const ShelfPixWire *w = cd->lpData;
        if (w->w <= 0 || w->h <= 0 || sizeof *w + (uint64_t)w->w * (uint64_t)w->h * 4 != cd->cbData)
            return 0;
        WCHAR path[MAX_PATH];
        if (!shelf_make_png_path(path, COUNTOF(path)) || !image_save(path, w->pixels, w->w, w->w, w->h)) {
            POINT at = {0, 0};
            GetCursorPos(&at);
            notice_corner(T(OV_SAVE_FAILED), g_shelf.cache_dir[0] ? g_shelf.cache_dir : g_shelf.save_dir, at, 4000);
            return 0;
        }
        if (!shelf_insert_item(path, w->pixels, w->w, w->h))
            return 0;
        g_shelf.drop_cue = false;
        if (w->auto_peek) {
            POINT pt = {0, 0};
            GetCursorPos(&pt);
            bool keep_pinned = IsWindowVisible(g_shelf.hwnd) && g_shelf.target_expand > 0.f && g_shelf.pinned_open;
            shelf_open_on(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), !keep_pinned, keep_pinned);
        } else if (IsWindowVisible(g_shelf.hwnd)) {
            shelf_layout(&g_shelf);
            shelf_position_window(true);
        }
        return 1;
    }
    if (cd->dwData == IPC_SHELF_CONFIG && cd->lpData && cd->cbData == sizeof(ShelfConfigWire)) {
        const ShelfConfigWire *cfg = cd->lpData;
        int nmax = CLAMPI(cfg->max_items, 5, 100);
        bool theme_changed = g_shelf.theme != cfg->theme;
        const WCHAR *const *prev_tr = g_tr;
        uint32_t prev_fgen = g_ui_font_gen;
        lang_init(NULL);
        bool ui_changed = (prev_tr != g_tr) || (prev_fgen != g_ui_font_gen);
        g_shelf.max_items = nmax;
        g_shelf.theme = cfg->theme;
        Config latest;
        config_load(&latest);
        shelf_set_hotkey_hint(&latest);
        if (lstrcmpiW(g_shelf.save_dir, latest.save_dir)) /* what is on the shelf stays there, until it closes */
            shelf_cache_open(latest.save_dir);
        shelf_prune_limit();
        if (theme_changed || ui_changed || IsWindowVisible(g_shelf.hwnd)) {
            shelf_layout(&g_shelf);
            if (IsWindowVisible(g_shelf.hwnd))
                shelf_position_window(true);
        }
        return 1;
    }
    if (cd->dwData == IPC_SHELF_TOGGLE) {
        if (IsWindowVisible(g_shelf.hwnd) && g_shelf.target_expand > 0.f) {
            shelf_close();
        } else {
            POINT pt = {0, 0};
            GetCursorPos(&pt);
            shelf_open_on(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), false, true);
        }
        return 1;
    }
    if (cd->dwData == IPC_SHELF_PIN_DRAG && cd->lpData && cd->cbData == sizeof(ShelfDragWire)) {
        const ShelfDragWire *dw = cd->lpData;
        if (dw->active) {
            g_shelf.drop_cue = true;
            POINT pt = {dw->x, dw->y};
            shelf_open_on(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), false, false);
        } else if (g_shelf.drop_cue) {
            g_shelf.drop_cue = false;
            shelf_close();
        }
        return 1;
    }
    return 0;
}

static int g_down_nav = 0;
static int g_down_hdr = 0;
static int g_down_clip = -1;
static int g_down_del = -1;

static LRESULT CALLBACK shelf_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(h, &ps);
        EndPaint(h, &ps);
        if (IsWindowVisible(h))
            shelf_present(&g_shelf);
        return 0;
    }
    case WM_PRINTCLIENT:
        shelf_paint(&g_shelf, (HDC)wp);
        return 0;
    case WM_SETTINGCHANGE:
        if (lp && !lstrcmpW((const WCHAR *)lp, L"ImmersiveColorSet")) {
            shelf_layout(&g_shelf);
            InvalidateRect(h, NULL, FALSE);
            if (g_shelf.preview_hwnd && IsWindowVisible(g_shelf.preview_hwnd))
                InvalidateRect(g_shelf.preview_hwnd, NULL, FALSE);
        }
        return 0;
    case WM_FONTCHANGE:
        lang_init(NULL);
        if (IsWindowVisible(h)) {
            shelf_layout(&g_shelf);
            shelf_position_window(true);
        }
        return 0;
    case WM_DPICHANGED:
        if (HIWORD(wp) == (UINT)lroundf(g_shelf.scale * 96.f))
            return 0; /* it opened on a monitor of another scale: laid out for that already */
        /* fallthrough */
    case WM_DISPLAYCHANGE:
        if (g_shelf.preview_hwnd && IsWindowVisible(g_shelf.preview_hwnd))
            ShowWindow(g_shelf.preview_hwnd, SW_HIDE);
        shelf_rebuild_edges();
        if (IsWindowVisible(h) && g_shelf.target_expand > 0.f) {
            MONITORINFO mi = {sizeof mi};
            HMONITOR mon = (g_shelf.active_mon && GetMonitorInfoW(g_shelf.active_mon, &mi))
                               ? g_shelf.active_mon
                               : MonitorFromWindow(h, MONITOR_DEFAULTTOPRIMARY);
            shelf_open_on(mon, g_shelf.peek_until != 0, g_shelf.pinned_open);
        }
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            SetCursor(LoadCursorW(NULL, (g_shelf.hover_idx >= 0 || g_shelf.hover_nav || g_shelf.hover_hdr) ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_MOUSEMOVE: {
        if (g_shelf.target_expand <= 0.f)
            return 0;
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (GetCapture() == h && g_shelf.drag_idx >= 0 && g_shelf.drag_idx < g_shelf.count) {
            int dx = pt.x - g_shelf.drag_start.x;
            int dy = pt.y - g_shelf.drag_start.y;
            if (dx < 0)
                dx = -dx;
            if (dy > shelf_px(&g_shelf, 12.f) && dy >= dx) {
                int idx = g_shelf.drag_idx;
                g_shelf.drag_idx = -1;
                ReleaseCapture();
                shelf_clear_hover(true);
                g_shelf.dragging = true;
                shelf_ole_drag_file(g_shelf.items[idx].path);
                g_shelf.items[idx].drag_tick = GetTickCount();
                g_shelf.dragging = false;
                g_shelf.leave_tick = 0;
                return 0;
            }
            return 0;
        }
        TRACKMOUSEEVENT tme = {sizeof tme, TME_LEAVE, h, 0};
        TrackMouseEvent(&tme);
        g_shelf.entered_once = true;
        g_shelf.leave_tick = 0;
        g_shelf.peek_until = 0;
        shelf_update_hover(pt);
        return 0;
    }
    case WM_MOUSELEAVE:
        shelf_clear_hover(!cursor_in_shelf_area());
        return 0;
    case WM_LBUTTONDOWN: {
        if (g_shelf.drop_cue)
            return 0;
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        shelf_update_hover(pt);
        g_shelf.drag_idx = -1;
        g_down_nav = 0;
        g_down_hdr = 0;
        g_down_clip = -1;
        g_down_del = -1;
        if (g_shelf.hover_hdr) {
            g_down_hdr = g_shelf.hover_hdr;
        } else if (g_shelf.hover_nav) {
            g_down_nav = g_shelf.hover_nav;
        } else if (g_shelf.hover_idx >= 0) {
            if (g_shelf.hover_clip)
                g_down_clip = g_shelf.hover_idx;
            else if (g_shelf.hover_del)
                g_down_del = g_shelf.hover_idx;
            else
                g_shelf.drag_idx = g_shelf.hover_idx;
        }
        g_shelf.drag_start = pt;
        SetCapture(h);
        return 0;
    }
    case WM_LBUTTONUP: {
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        int drag_idx = g_shelf.drag_idx;
        int down_nav = g_down_nav;
        int down_hdr = g_down_hdr;
        int down_clip = g_down_clip;
        int down_del = g_down_del;
        g_shelf.drag_idx = -1;
        g_down_nav = 0;
        g_down_hdr = 0;
        g_down_clip = -1;
        g_down_del = -1;
        if (GetCapture() == h)
            ReleaseCapture();
        if (g_shelf.drop_cue)
            return 0;
        if (down_hdr == 1 && PtInRect(&g_shelf.btn_dir_rc, pt)) {
            shelf_open_dir();
            shelf_close();
        } else if (down_hdr == 2 && PtInRect(&g_shelf.btn_clear_rc, pt)) {
            shelf_clear_all();
        } else if (down_hdr == 3 && PtInRect(&g_shelf.btn_close_rc, pt)) {
            shelf_close();
        } else if (down_nav && ((down_nav < 0 && PtInRect(&g_shelf.prev_rc, pt)) ||
                                (down_nav > 0 && PtInRect(&g_shelf.next_rc, pt)))) {
            int step = shelf_px(&g_shelf, 220.f);
            g_shelf.scroll_x = CLAMPI(g_shelf.scroll_x + down_nav * step, 0, g_shelf.max_scroll);
            shelf_layout(&g_shelf);
            shelf_update_hover(pt);
            InvalidateRect(h, NULL, FALSE);
        } else if (down_clip >= 0 && down_clip < g_shelf.count &&
                   PtInRect(&g_shelf.items[down_clip].clip_rc, pt)) {
            shelf_unpin_item(down_clip);
        } else if (down_del >= 0 && down_del < g_shelf.count &&
                   PtInRect(&g_shelf.items[down_del].del_rc, pt)) {
            shelf_remove_at(down_del, true);
            if (g_shelf.count == 0)
                shelf_close();
            else
                shelf_update_hover(pt);
        } else if (drag_idx >= 0 && drag_idx < g_shelf.count &&
                   PtInRect(&g_shelf.items[drag_idx].card_rc, pt)) {
            shelf_copy_item(drag_idx);
        }
        return 0;
    }
    case WM_CAPTURECHANGED:
        g_shelf.drag_idx = -1;
        g_down_nav = 0;
        g_down_hdr = 0;
        g_down_clip = -1;
        g_down_del = -1;
        return 0;
    case WM_MOUSEWHEEL: {
        if (g_shelf.max_scroll <= 0)
            return 0;
        int d = GET_WHEEL_DELTA_WPARAM(wp);
        int step = shelf_px(&g_shelf, 90.f);
        g_shelf.scroll_x = CLAMPI(g_shelf.scroll_x - (d > 0 ? step : -step), 0, g_shelf.max_scroll);
        shelf_layout(&g_shelf);
        shelf_preview_hide(&g_shelf);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    case WM_CONTEXTMENU: {
        if (g_shelf.drop_cue)
            return 0;
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (pt.x == -1 && pt.y == -1) {
            RECT wr;
            GetWindowRect(h, &wr);
            pt.x = (wr.left + wr.right) / 2;
            pt.y = wr.bottom;
        }
        shelf_context_menu(pt);
        return 0;
    }
    case WM_TIMER:
        if (wp == SHELF_TIMER_ANIM) {
            float dt = 16.f / 160.f;
            if (g_shelf.target_expand > g_shelf.expand) {
                g_shelf.expand = fminf(1.f, g_shelf.expand + dt);
                shelf_position_window(false);
                if (g_shelf.expand >= 1.f) {
                    g_shelf.animating = false;
                    KillTimer(h, SHELF_TIMER_ANIM);
                }
            } else {
                g_shelf.expand = fmaxf(0.f, g_shelf.expand - dt);
                if (g_shelf.expand <= 0.f) {
                    g_shelf.animating = false;
                    KillTimer(h, SHELF_TIMER_ANIM);
                    ShowWindow(h, SW_HIDE);
                    shelf_sync_watch_timer();
                    SetTimer(h, SHELF_TIMER_IDLE, SHELF_IDLE_MS, NULL);
                } else {
                    shelf_position_window(false);
                }
            }
            return 0;
        }
        if (wp == SHELF_TIMER_WATCH) {
            if (shelf_is_open())
                shelf_watch_open();
            else
                shelf_watch_closed();
            return 0;
        }
        if (wp == SHELF_TIMER_PREVIEW) {
            KillTimer(h, SHELF_TIMER_PREVIEW);
            if (g_shelf.hover_idx >= 0 && !g_shelf.hover_clip && !g_shelf.hover_del &&
                !g_shelf.hover_hdr && !g_shelf.hover_nav)
                shelf_preview_show(&g_shelf, g_shelf.hover_idx);
            return 0;
        }
        if (wp == SHELF_TIMER_TOAST) {
            KillTimer(h, SHELF_TIMER_TOAST);
            g_shelf.toast[0] = 0;
            InvalidateRect(h, NULL, FALSE);
            return 0;
        }
        if (wp == SHELF_TIMER_IDLE) {
            KillTimer(h, SHELF_TIMER_IDLE);
            if (!IsWindowVisible(h) && g_shelf.expand <= 0.f) {
                if (!g_shelf.count) { /* nothing to slide out: the daemon starts it again when there is */
                    if (!g_shelf.in_menu && !g_shelf.dragging && shelf_cache_sweep())
                        DestroyWindow(h);
                    else
                        SetTimer(h, SHELF_TIMER_IDLE, SHELF_IDLE_MS, NULL);
                    return 0;
                }
                for (int i = 0; i < g_shelf.count; i++)
                    shelf_free_item(&g_shelf.items[i]);
                img_destroy(&g_shelf.buf);
                img_destroy(&g_shelf.preview_img);
                img_destroy(&g_shelf.preview_buf);
                SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
            }
            return 0;
        }
        return 0;
    case WM_COPYDATA:
        return shelf_handle_copydata((const COPYDATASTRUCT *)lp);
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        g_shelf.leaving = true;
        KillTimer(h, SHELF_TIMER_WATCH);
        g_shelf.watch_ms = 0;
        if (g_shelf.fg_hook) {
            UnhookWinEvent(g_shelf.fg_hook);
            g_shelf.fg_hook = NULL;
        }
        shelf_destroy_edges();
        if (g_shelf.preview_hwnd) {
            DestroyWindow(g_shelf.preview_hwnd);
            g_shelf.preview_hwnd = NULL;
        }
        shelf_preview_hide(&g_shelf);
        for (int i = 0; i < g_shelf.count; i++)
            shelf_free_item(&g_shelf.items[i]);
        mem_free(g_shelf.items);
        g_shelf.items = NULL;
        g_shelf.count = g_shelf.cap = 0;
        img_destroy(&g_shelf.buf);
        if (g_shelf.ready_ev) {
            CloseHandle(g_shelf.ready_ev);
            g_shelf.ready_ev = NULL;
        }
        if (g_shelf.mutex) {
            CloseHandle(g_shelf.mutex);
            g_shelf.mutex = NULL;
        }
        shelf_ole_uninit();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

static LRESULT CALLBACK preview_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(h, &ps);
        EndPaint(h, &ps);
        if (IsWindowVisible(h))
            shelf_preview_present(&g_shelf);
        return 0;
    }
    case WM_PRINTCLIENT:
        shelf_preview_paint(&g_shelf, (HDC)wp);
        return 0;
    case WM_MOUSEMOVE:
        g_shelf.entered_once = true;
        g_shelf.leave_tick = 0;
        g_shelf.peek_until = 0;
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

int shelf_main(HINSTANCE inst, int argc, WCHAR **argv)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    g_shelf.mutex = CreateMutexW(NULL, TRUE, SHELF_MUTEX);
    bool dup = g_shelf.mutex && GetLastError() == ERROR_ALREADY_EXISTS;

    bool start_toggle = argc > 2 && arg_eq(argv[2], L"--toggle");
    bool start_drop = argc > 2 && arg_eq(argv[2], L"--drop");
    if (dup) {
        HWND w = FindWindowW(SHELF_CLASS, NULL);
        if (w && start_toggle) {
            COPYDATASTRUCT cd = {IPC_SHELF_TOGGLE, 0, NULL};
            SendMessageTimeoutW(w, WM_COPYDATA, 0, (LPARAM)&cd, SMTO_ABORTIFHUNG, 500, NULL);
        }
        if (g_shelf.mutex)
            CloseHandle(g_shelf.mutex);
        return 0;
    }

    shelf_ole_init();
    Config cfg;
    config_load(&cfg);
    if (!cfg.shelf_enabled) {
        if (g_shelf.mutex)
            CloseHandle(g_shelf.mutex);
        shelf_ole_uninit();
        return 0;
    }

    g_shelf.inst = inst;
    g_shelf.max_items = CLAMPI(cfg.shelf_max_items, 5, 100);
    g_shelf.theme = cfg.theme;
    shelf_set_hotkey_hint(&cfg);
    g_shelf.hover_idx = -1;
    g_shelf.drag_idx = -1;
    g_shelf.preview_idx = -1;
    g_shelf.edge_hover_idx = -1;
    g_shelf.dwm_dark = -1;
    g_shelf.preview_dwm_dark = -1;
    ocr_refresh(NULL);
    shelf_cache_open(cfg.save_dir);
    shelf_scan_cache();

    WNDCLASSW wc = {0};
    wc.lpfnWndProc = shelf_proc;
    wc.hInstance = inst;
    wc.lpszClassName = SHELF_CLASS;
    if (!RegisterClassW(&wc))
        return 1;

    wc.lpfnWndProc = preview_proc;
    wc.lpszClassName = SHELF_PREVIEW_CLASS;
    RegisterClassW(&wc);

    g_shelf.hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED,
                                   SHELF_CLASS, L"Mica", WS_POPUP, 0, 0, 1, 1, NULL, NULL, inst, NULL);
    if (!g_shelf.hwnd)
        return 1;
    int corner_off = 1; /* DWMWCP_DONOTROUND: SDF layer supplies custom 0 0 18px 18px corners */
    DwmSetWindowAttribute(g_shelf.hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corner_off, sizeof corner_off);

    g_shelf.preview_hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED,
                                           SHELF_PREVIEW_CLASS, L"", WS_POPUP, 0, 0, 1, 1,
                                           NULL, NULL, inst, NULL);
    if (g_shelf.preview_hwnd)
        DwmSetWindowAttribute(g_shelf.preview_hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corner_off, sizeof corner_off);
    shelf_sync_dwm(&g_shelf);

    g_shelf.fg_hook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, NULL,
                                      shelf_fg_hook, 0, 0, WINEVENT_OUTOFCONTEXT);
    shelf_rebuild_edges();

    g_shelf.ready_ev = CreateEventW(NULL, TRUE, TRUE, SHELF_READY_EVENT);
    if (g_shelf.ready_ev)
        SetEvent(g_shelf.ready_ev);

    if (start_toggle) {
        POINT pt = {0, 0};
        GetCursorPos(&pt);
        shelf_open_on(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), false, true);
    } else if (start_drop && (GetAsyncKeyState(VK_LBUTTON) & 0x8000)) {
        POINT pt = {0, 0};
        GetCursorPos(&pt);
        g_shelf.drop_cue = true;
        shelf_open_on(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), false, false);
    } else {
        SetTimer(g_shelf.hwnd, SHELF_TIMER_IDLE, SHELF_IDLE_MS, NULL);
    }

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
