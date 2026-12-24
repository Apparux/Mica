/* Pin commands, context menu, discrete image transforms, and click-through control. */
#include "pin/pin.h"
#include "pin/pin_internal.h"
#include "image/image.h"
#include "core/lang.h"
#include "ocr/ocr.h"
#include "core/config.h"
#include "settings/settings.h"
#include "resource.h"
#include "shelf/shelf.h"
#include "ui/notice.h"
#include <math.h>

enum {
    CM_COPY = 1,
    CM_SAVE,
    CM_OCR,
    CM_TO_SHELF,
    CM_ROT_CW,
    CM_ROT_CCW,
    CM_FLIP_H,
    CM_FLIP_V,
    CM_RESET,
    CM_THROUGH,
    CM_TOP_ALL,
    CM_TOP,
    CM_FRAME,
    CM_CLOSE,
    CM_CLOSE_ALL,
    CM_SETTINGS,
    CM_COPY_TEXT,
    CM_LIVE_TEXT,
    CM_EDIT,
    CM_QR_BASE = 100 /* reserved for Stage 3 pin_qr dynamic menu items */
};

void pin_copy(Pin *p)
{
    clip_put_image(g_pin.daemon, p->img.px, p->img.w, p->img.w, p->img.h);
    pin_flash_label(p, T(PIN_COPIED));
}

void pin_copy_selection(Pin *p)
{
    Str text = {0};
    bool ok = pin_text_copy_sel(p->text, &text) && clip_put_text(g_pin.daemon, text.p);
    str_free(&text);
    pin_flash_label(p, ok ? T(PIN_TEXT_COPIED) : T(COPY_FAILED));
}

void pin_save(Pin *p)
{
    /* The dialog runs a nested message loop in which this pin may be closed: while a save
     * is under way, WM_NCDESTROY leaves the picture and the Pin to it. */
    WCHAR path[MAX_PATH * 2];
    RECT r;
    GetWindowRect(p->hwnd, &r);
    p->saving++;
    bool named = save_dialog(path, COUNTOF(path), (r.left + r.right) / 2, (r.top + r.bottom) / 2);
    bool ok = named && image_save(path, p->img.px, p->img.w, p->img.w, p->img.h);
    p->saving--;
    if (!p->hwnd) {
        if (!p->saving)
            pin_free(p);
    } else if (named) {
        pin_flash_label(p, ok ? T(PIN_SAVED) : T(PIN_SAVE_FAILED));
    }
}

/* The user closes p: its picture is kept on the shelf while the settings say so. */
void pin_dismiss(Pin *p)
{
    if (g_pin.shelf_closed)
        shelf_add_pixels(p->img.px, p->img.w, p->img.w, p->img.h, false, true, g_pin.shelf_max, g_pin.shelf_theme);
    DestroyWindow(p->hwnd);
}

void pin_dismiss_all(void)
{
    while (g_pin.list)
        pin_dismiss(g_pin.list);
    pin_close_all();
}

void pin_reset_view(Pin *p)
{
    if (!p || !p->hwnd || p->click_through || (p->zoom == 1.f && p->alpha == 100))
        return;
    pin_stop_wheel(p);
    if (p->alpha != 100)
        pin_set_alpha(p, 100);
    if (p->zoom != 1.f) {
        pin_zoom_reset(p);
        pin_finish_resize(p, g_pin.frame);
    }
}

void pin_schedule_rescan(Pin *p)
{
    if (p->ocr_token)
        ocr_pin_cancel(p->ocr_token);
    pin_clear_selection(p);
    if (p->text) {
        pin_text_free(p->text);
        p->text = NULL;
    }
    p->ocr_token = 0;
    KillTimer(p->hwnd, PIN_TIMER_RESCAN);
    if (g_pin.live_text) {
        p->rescan_pending = true;
        if (!SetTimer(p->hwnd, PIN_TIMER_RESCAN, 300, NULL)) {
            p->rescan_pending = false;
            pin_scan(p);
        }
    } else {
        p->rescan_pending = false;
    }
}

void pin_apply_xform(Pin *p, PinXform op)
{
    if (!p || !p->hwnd || p->click_through || p->drag || p->selecting || p->saving > 0)
        return;
    pin_stop_wheel(p);
    bool rot = (op == PIN_XFORM_CW90 || op == PIN_XFORM_CCW90);
    if (rot) {
        Img next = {0};
        if (!pin_img_rotate_90(&p->img, &next, op == PIN_XFORM_CW90)) {
            MessageBeep(MB_ICONWARNING);
            return;
        }
        img_destroy(&p->scaled_cache);
        pin_mip_free(p->mip);
        img_destroy(&p->img);
        p->img = next;
    } else {
        if (op == PIN_XFORM_FLIP_H)
            pin_img_flip_h(&p->img);
        else
            pin_img_flip_v(&p->img);
        img_destroy(&p->scaled_cache);
        pin_mip_free(p->mip);
    }

    pin_schedule_rescan(p);
    pin_qr_on_transform(p, !rot);

    const WCHAR *msg = op == PIN_XFORM_CW90   ? T(PIN_ROT_CW)
                     : op == PIN_XFORM_CCW90  ? T(PIN_ROT_CCW)
                     : op == PIN_XFORM_FLIP_H ? T(PIN_FLIP_H)
                                              : T(PIN_FLIP_V);
    if (rot) {
        RECT wr;
        GetWindowRect(p->hwnd, &wr);
        int nw = MAXI(8, (int)lroundf((float)p->img.w * p->zoom));
        int nh = MAXI(8, (int)lroundf((float)p->img.h * p->zoom));
        POINT mid = {wr.left + (wr.right - wr.left) / 2, wr.top + (wr.bottom - wr.top) / 2};
        MONITORINFO mi = {sizeof mi};
        RECT work = {0};
        bool single_mon = true;
        if (GetMonitorInfoW(MonitorFromPoint(mid, MONITOR_DEFAULTTONEAREST), &mi)) {
            work = mi.rcWork;
            single_mon = wr.left >= mi.rcMonitor.left && wr.right <= mi.rcMonitor.right &&
                         wr.top >= mi.rcMonitor.top && wr.bottom <= mi.rcMonitor.bottom;
        }
        RECT nr = pin_rotate_rect(wr, nw, nh, work, single_mon);
        p->wheel.hold.at = (POINT){INT32_MIN, INT32_MIN};
        pin_layout_label(p, msg, nw, nh);
        pin_apply_resize_now(p, nr.left, nr.top, nw, nh, g_pin.frame);
        pin_sync_chrome(p, false);
    } else {
        RECT cr;
        GetClientRect(p->hwnd, &cr);
        pin_layout_label(p, msg, MAXI(1, cr.right), MAXI(1, cr.bottom));
        InvalidateRect(p->hwnd, NULL, FALSE);
    }
}

bool pin_any_through(void)
{
    return g_pin.through_count > 0;
}

bool pin_set_through(Pin *p, bool on)
{
    if (!p || !p->hwnd)
        return false;
    if (p->click_through == on)
        return true;
    if (on) {
        if (p->drag || p->selecting || p->saving > 0)
            return false;
        pin_stop_wheel(p);
        pin_clear_selection(p);
        p->hovered = false;
        p->esc_down = false;

        g_pin.through_count++;
        WCHAR hk_text[40] = L"";
        LRESULT mask = g_pin.daemon
            ? SendMessageW(g_pin.daemon, WM_APP_PIN_THROUGH, 1, (LPARAM)hk_text)
            : PIN_UNLOCK_TRAY;
        if (!mask) {
            g_pin.through_count--;
            MessageBeep(MB_ICONWARNING);
            return false;
        }
        p->click_through = true;
        pin_apply_alpha(p);
        pin_layer(p);
        pin_sync_chrome(p, true);

        if (g_pin.daemon) {
            WCHAR hint[160] = L"";
            if ((mask & PIN_UNLOCK_HOTKEY) && (mask & PIN_UNLOCK_TRAY) && hk_text[0])
                wsprintfW(hint, T(PIN_THROUGH_HINT_BOTH), hk_text);
            else if ((mask & PIN_UNLOCK_HOTKEY) && hk_text[0])
                wsprintfW(hint, T(PIN_THROUGH_HINT_KEY), hk_text);
            else
                lstrcpynW(hint, T(PIN_THROUGH_HINT_TRAY), COUNTOF(hint));
            RECT wr;
            GetWindowRect(p->hwnd, &wr);
            POINT mid = {wr.left + (wr.right - wr.left) / 2, wr.top + (wr.bottom - wr.top) / 2};
            notice_corner_text(T(PIN_THROUGH_ON), hint, mid, 2800);
        }
        return true;
    }

    p->click_through = false;
    if (g_pin.through_count > 0)
        g_pin.through_count--;
    pin_apply_alpha(p);
    pin_layer(p);
    pin_sync_chrome(p, true);
    if (IsWindowVisible(p->hwnd))
        pin_flash_label(p, T(PIN_THROUGH_OFF));
    if (g_pin.through_count == 0 && g_pin.daemon)
        SendMessageW(g_pin.daemon, WM_APP_PIN_THROUGH, 0, 0);
    return true;
}

void pin_unthrough_all(void)
{
    for (Pin *p = g_pin.list; p; p = p->next) {
        if (p->click_through && p->hwnd)
            pin_set_through(p, false);
    }
}

void pin_through_hotkey(void)
{
    if (pin_any_through()) {
        pin_unthrough_all();
        return;
    }
    POINT pt = {0, 0};
    GetCursorPos(&pt);
    HWND over = WindowFromPoint(pt);
    HWND fg = GetForegroundWindow();
    Pin *target = NULL, *fallback = NULL;
    for (Pin *p = g_pin.list; p; p = p->next) {
        if (!p->hwnd || !IsWindowVisible(p->hwnd))
            continue;
        if (p->hwnd == over) {
            target = p;
            break;
        }
        if (p->hwnd == fg)
            fallback = p;
    }
    if (!target)
        target = fallback;
    if (target)
        pin_set_through(target, true);
}

void pin_menu(Pin *p, POINT at)
{
    HMENU m = CreatePopupMenu();
    if (!m)
        return;
    bool selected = pin_text_has_sel(p->text);
    if (selected)
        AppendMenuW(m, MF_STRING, CM_COPY_TEXT, T(PM_COPY_TEXT));
    AppendMenuW(m, MF_STRING, CM_COPY, selected ? T(PM_COPY_IMAGE) : T(PM_COPY));
    AppendMenuW(m, MF_STRING, CM_SAVE, T(PM_SAVE));
    AppendMenuW(m, MF_STRING, CM_EDIT, T(PM_EDIT));
    pin_qr_menu_append(p, m, CM_QR_BASE);
    if (ocr_there)
        AppendMenuW(m, MF_STRING, CM_OCR, T(PM_OCR));
    if (g_pin.shelf_enabled)
        AppendMenuW(m, MF_STRING, CM_TO_SHELF, T(PM_TO_SHELF));
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    HMENU xform = CreatePopupMenu();
    if (xform) {
        AppendMenuW(xform, MF_STRING, CM_ROT_CW, T(PM_ROT_CW));
        AppendMenuW(xform, MF_STRING, CM_ROT_CCW, T(PM_ROT_CCW));
        AppendMenuW(xform, MF_SEPARATOR, 0, NULL);
        AppendMenuW(xform, MF_STRING, CM_FLIP_H, T(PM_FLIP_H));
        AppendMenuW(xform, MF_STRING, CM_FLIP_V, T(PM_FLIP_V));
        if (!AppendMenuW(m, MF_POPUP, (UINT_PTR)xform, T(PM_TRANSFORM)))
            DestroyMenu(xform);
    }
    AppendMenuW(m, MF_STRING | (p->zoom == 1.f && p->alpha == 100 ? MF_GRAYED : 0), CM_RESET, T(PM_RESET));
    AppendMenuW(m, MF_STRING, CM_THROUGH, T(PM_THROUGH));
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING | (g_pin.top_all ? MF_CHECKED : 0), CM_TOP_ALL, T(PM_TOP_ALL));
    AppendMenuW(m, MF_STRING | (p->top ? MF_CHECKED : 0), CM_TOP, T(PM_TOP));
    AppendMenuW(m, MF_STRING | (g_pin.live_text ? MF_CHECKED : 0), CM_LIVE_TEXT, T(G_PIN_LIVE_TEXT));
    AppendMenuW(m, MF_STRING | (g_pin.frame ? MF_CHECKED : 0), CM_FRAME, T(G_PIN_FRAME));
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, CM_CLOSE, T(PM_CLOSE));
    AppendMenuW(m, MF_STRING, CM_CLOSE_ALL, T(M_CLOSE_PINS));
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, CM_SETTINGS, T(M_SETTINGS)); /* a way in that does not need the tray icon */
    HWND h = p->hwnd;
    SetForegroundWindow(h);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, at.x, at.y, 0, h, NULL);
    DestroyMenu(m);
    PostMessageW(h, WM_NULL, 0, 0);
    if (!IsWindow(h))
        return;
    if (cmd >= CM_QR_BASE && pin_qr_menu_exec(p, cmd, CM_QR_BASE))
        return;
    switch (cmd) {
    case CM_COPY_TEXT: pin_copy_selection(p); break;
    case CM_COPY: pin_copy(p); break;
    case CM_SAVE: pin_save(p); break;
    case CM_EDIT: pin_edit(p); break;
    case CM_OCR: { /* the text of the picture as it is currently oriented, to the clipboard */
        RECT wr;
        GetWindowRect(h, &wr);
        ocr_picture(p->img.px, p->img.w, p->img.h, wr, NULL);
        break;
    }
    case CM_TO_SHELF:
        if (shelf_add_pixels(p->img.px, p->img.w, p->img.w, p->img.h, true,
                             g_pin.shelf_enabled, g_pin.shelf_max, g_pin.shelf_theme))
            DestroyWindow(h);
        break;
    case CM_ROT_CW: pin_apply_xform(p, PIN_XFORM_CW90); break;
    case CM_ROT_CCW: pin_apply_xform(p, PIN_XFORM_CCW90); break;
    case CM_FLIP_H: pin_apply_xform(p, PIN_XFORM_FLIP_H); break;
    case CM_FLIP_V: pin_apply_xform(p, PIN_XFORM_FLIP_V); break;
    case CM_RESET: pin_reset_view(p); break;
    case CM_THROUGH: pin_set_through(p, true); break;
    case CM_TOP_ALL: /* the setting of the preferences, from here */
        pin_top_all(!g_pin.top_all);
        config_set_pin_top(g_pin.top_all);
        break;
    case CM_TOP:
        p->top = !p->top;
        pin_layer(p);
        break;
    case CM_LIVE_TEXT:
        /* Keep the daemon's Config in sync for later command-line start overrides. */
        SendMessageW(g_pin.daemon, WM_APP_PREFERENCES, IDC_PIN_LIVE_TEXT, !g_pin.live_text);
        config_set_pin_live_text(g_pin.live_text);
        break;
    case CM_FRAME: /* the setting of the preferences, from here */
        pin_set_frame(!g_pin.frame);
        config_set_pin_frame(g_pin.frame);
        break;
    case CM_CLOSE: pin_dismiss(p); break;
    case CM_CLOSE_ALL: pin_dismiss_all(); break;
    case CM_SETTINGS: settings_open(NULL); break;
    }
}
