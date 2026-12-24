/* Notification-area tray icon lifecycle, dynamic context menu builder, and dispatch. */
#include "app/daemon_internal.h"
#include "capture/delay.h"
#include "image/image.h"
#include "core/lang.h"
#include "ocr/ocr.h"
#include "overlay/overlay.h"
#include "pin/pin.h"
#include "record/rec.h"
#include "ruler/ruler_win.h"
#include "scroll/scroll.h"
#include "settings/settings.h"
#include "shelf/shelf.h"
#include "translate/translate.h"
#include "ui/notice.h"
#include <windowsx.h>

/* ---- tray icon --------------------------------------------------------------------- */

/* The two main hotkeys, each with the words of the status when it is not registered */
static void tray_tip(WCHAR *tip, int cap)
{
    WCHAR t[256];
    lstrcpyW(t, L"Mica");
    if (D.hk_disabled) {
        wsprintfW(t + lstrlenW(t), L"\n%s", T(M_DISABLE_HK));
    } else {
        for (int i = 0; i < 2; i++) {
            const Hotkey *k = &D.hk[i ? HK_PIN : HK_CAPTURE];
            if (k->vk)
                wsprintfW(t + lstrlenW(t), i ? T(TRAY_PIN) : T(TRAY_CAPTURE), k->text);
            if (!k->ok)
                lstrcatW(t, T(ST_HK_FAILED));
        }
    }
    if (D.update_avail[0])
        wsprintfW(t + lstrlenW(t), T(TRAY_UPDATE), D.update_avail);
    lstrcpynW(tip, t, cap);
}

bool tray_wanted(const Config *c)
{
    return (!D.once && c->tray) || (pin_any_through() && !pin_through_hotkey_active());
}

void tray_add(void)
{
    if (D.tray_on)
        return;
    if (!D.notify) { /* shell32 only gets loaded when the icon is wanted */
        HMODULE h = LoadLibraryW(L"shell32.dll");
        D.notify = h ? (PFN_ShellNotify)(void *)GetProcAddress(h, "Shell_NotifyIconW") : NULL;
        if (!D.notify)
            return;
    }
    if (!D.icon) {
        int sz = GetSystemMetricsForDpi(SM_CXSMICON, GetDpiForSystem());
        D.icon = LoadImageW(D.inst, MAKEINTRESOURCEW(1), IMAGE_ICON, sz, sz, 0);
    }
    NOTIFYICONDATAW *n = &D.nid;
    memset(n, 0, sizeof *n);
    n->cbSize = sizeof *n;
    n->hWnd = D.hwnd;
    n->uID = 1;
    n->uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    n->uCallbackMessage = WM_APP_TRAY;
    n->hIcon = D.icon;
    tray_tip(n->szTip, COUNTOF(n->szTip));
    if (D.notify(NIM_ADD, n)) {
        n->uVersion = NOTIFYICON_VERSION_4;
        D.notify(NIM_SETVERSION, n);
        D.tray_on = true;
    }
}

void tray_remove(void)
{
    if (D.tray_on) {
        D.notify(NIM_DELETE, &D.nid);
        D.tray_on = false;
    }
}

void tray_refresh_tip(void)
{
    if (!D.tray_on)
        return;
    tray_tip(D.nid.szTip, COUNTOF(D.nid.szTip));
    D.nid.uFlags = NIF_TIP | NIF_SHOWTIP;
    D.notify(NIM_MODIFY, &D.nid);
}

/* ---- the tray menu ------------------------------------------------------------------------- */

static int tray_menu_rec_state = -1;

static int tray_rec_state(HWND recorder)
{
    DWORD_PTR state = REC_IDLE;
    if (recorder)
        SendMessageTimeoutW(recorder, REC_WM_STATE, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 100, &state);
    return (int)state;
}

static void menu_item(HMENU m, UINT id, const WCHAR *text, int hk, bool enabled)
{
    WCHAR t[96];
    if (hk && D.hk[hk].vk)
        wsprintfW(t, L"%s\t%s", text, D.hk[hk].text);
    else
        lstrcpynW(t, text, COUNTOF(t));
    AppendMenuW(m, MF_STRING | (enabled ? 0 : MF_GRAYED), id, t);
}

/* The edge ruler's two items, ticked while shown. Not in tray_menu itself: daemon_proc takes that in whole, and
 * these would keep values in one more register there, saved on the way to the capture key too. */
static __attribute__((noinline)) void menu_edge_items(HMENU m)
{
    AppendMenuW(m, MF_STRING | (edge_ruler_visible() ? MF_CHECKED : 0), TM_EDGE_RULER, T(SC_EDGE_RULER));
    AppendMenuW(m, MF_STRING | (edge_ruler_cross_visible() ? MF_CHECKED : 0), TM_EDGE_CROSS, T(SC_EDGE_CROSS));
}

static HMENU tray_build_menu(HWND *recorder_out, int *state_out)
{
    HMENU m = CreatePopupMenu();
    if (!m)
        return NULL;
    menu_item(m, TM_CAPTURE, T(M_CAPTURE), HK_CAPTURE, true);
    if (delay_is_ui()) {
        WCHAR dt[96];
        wsprintfW(dt, T(M_DELAY_CANCEL), delay_remaining_sec());
        menu_item(m, TM_DELAY_CANCEL, dt, HK_DELAY, true);
    } else {
        HMENU delay_m = CreatePopupMenu();
        if (delay_m) {
            static const int presets[3] = {3, 5, 10};
            static const UINT ids[3] = {TM_DELAY_3, TM_DELAY_5, TM_DELAY_10};
            int def = CLAMPI(D.cfg.capture_delay, 1, 60);
            bool in_presets = (def == 3 || def == 5 || def == 10);
            WCHAR dt[64];
            if (!in_presets) {
                wsprintfW(dt, T(C_DELAY_SEC), def);
                menu_item(delay_m, TM_DELAY_DEF, dt, HK_DELAY, true);
                AppendMenuW(delay_m, MF_SEPARATOR, 0, NULL);
            }
            for (int i = 0; i < 3; i++) {
                wsprintfW(dt, T(C_DELAY_SEC), presets[i]);
                menu_item(delay_m, ids[i], dt, presets[i] == def ? HK_DELAY : 0, true);
            }
            if (!AppendMenuW(m, MF_POPUP, (UINT_PTR)delay_m, T(M_DELAY_CAPTURE)))
                DestroyMenu(delay_m);
        }
    }
    menu_item(m, TM_PRIVACY, T(PRIVACY_CAPTURE), 0, true);
    menu_item(m, TM_PIN, T(M_PIN), HK_PIN, true);
    menu_item(m, TM_PICK, T(SC_PICKER), HK_PICK, true);
    menu_item(m, TM_RECORD, T(SC_REC), HK_RECORD, !g_rec_busy);
    HWND recorder = g_rec_busy ? FindWindowW(REC_CLASS, NULL) : NULL;
    int state = tray_rec_state(recorder);
    *recorder_out = recorder;
    *state_out = state;
    if (state != REC_IDLE) {
        bool paused = state == REC_ON_PAUSE;
        menu_item(m, paused ? TM_REC_RESUME : TM_REC_PAUSE, paused ? T(REC_TRAY_RESUME) : T(REC_TRAY_PAUSE), 0, true);
        menu_item(m, TM_REC_END, T(REC_TRAY_END), 0, true);
    }
    HMENU rulers = CreatePopupMenu();
    if (rulers) {
        menu_item(rulers, TM_RULER, T(SC_RULER), 0, true);
        menu_edge_items(rulers);
        if (!AppendMenuW(m, MF_POPUP, (UINT_PTR)rulers, T(SC_RULER)))
            DestroyMenu(rulers);
    }
    if (pin_count()) {
        HMENU pins = CreatePopupMenu();
        if (pins) {
            menu_item(pins, TM_TOGGLE, pin_any_visible() ? T(M_HIDE_PINS) : T(M_SHOW_PINS), HK_TOGGLE, true);
            menu_item(pins, TM_CLOSE_PINS, T(M_CLOSE_PINS), 0, true);
            if (!AppendMenuW(m, MF_POPUP, (UINT_PTR)pins, T(TRAY_PINS)))
                DestroyMenu(pins);
        }
    }
    if (pin_any_through())
        menu_item(m, TM_UNTHROUGH_PINS, T(M_UNTHROUGH_PINS), HK_PIN_THROUGH, true);
    if (D.cfg.shelf_enabled) {
        HMENU shelf = CreatePopupMenu();
        if (shelf) {
            menu_item(shelf, TM_SHELF_TOGGLE, T(M_SHELF_TOGGLE), HK_SHELF_TOGGLE, true);
            menu_item(shelf, TM_SHELF_ADD, T(M_SHELF_ADD), HK_SHELF_ADD, true);
            if (!AppendMenuW(m, MF_POPUP, (UINT_PTR)shelf, T(P_SHELF_HEAD)))
                DestroyMenu(shelf);
        }
    }
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    menu_item(m, TM_TRANSLATE, T(TR_TRANSLATE), HK_TRANSLATE, true);
    menu_item(m, TM_TRANSLATE_CLIP, T(TR_CLIPBOARD), HK_TRANSLATE_CLIP, true);
    menu_item(m, TM_TRANSLATE_CAPTURE, T(TR_CAPTURE), HK_TRANSLATE_CAPTURE, true);
    if (D.update_avail[0]) {
        WCHAR upd[64];
        wsprintfW(upd, T(M_UPDATE_AVAIL), D.update_avail);
        menu_item(m, TM_UPDATE, upd, 0, true);
    }
    menu_item(m, TM_SETTINGS, T(M_SETTINGS), 0, true);
    menu_item(m, TM_HELP, T(M_HELP), 0, true);
    AppendMenuW(m, MF_STRING | (D.hk_disabled ? MF_CHECKED : 0), TM_DISABLE_HK, T(M_DISABLE_HK));
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    menu_item(m, TM_EXIT, T(M_EXIT), 0, true);
    SetMenuDefaultItem(m, TM_CAPTURE, FALSE); /* bold: what a left click does */
    return m;
}

static void tray_menu(POINT at)
{
    if (tray_menu_rec_state != -1)
        return;
    HWND recorder = NULL;
    int state = REC_IDLE;
    HMENU m = tray_build_menu(&recorder, &state);
    if (!m)
        return;
    SetForegroundWindow(D.hwnd);              /* so the menu closes when clicking elsewhere */
    UINT align = GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : TPM_LEFTALIGN;
    tray_menu_rec_state = state;
    SetTimer(D.hwnd, TIMER_TRAY_RECORD, 150, NULL);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON | align | TPM_BOTTOMALIGN, at.x, at.y,
                             0, D.hwnd, NULL);
    KillTimer(D.hwnd, TIMER_TRAY_RECORD);
    tray_menu_rec_state = -1;
    PostMessageW(D.hwnd, WM_NULL, 0, 0);
    DestroyMenu(m);
    switch (cmd) {
    case TM_DELAY_DEF:
        start_gui_delay(D.cfg.capture_delay);
        break;
    case TM_DELAY_3:
        start_gui_delay(3);
        break;
    case TM_DELAY_5:
        start_gui_delay(5);
        break;
    case TM_DELAY_10:
        start_gui_delay(10);
        break;
    case TM_DELAY_CANCEL:
        delay_cancel();
        break;
    case TM_PRIVACY:
        if (delay_is_ui())
            delay_cancel();
        SetTimer(D.hwnd, TIMER_MENU_PRIVACY, 200, NULL);
        break;
    case TM_CAPTURE: /* let the menu's fade-out finish so it is not in the screenshot */
        if (delay_is_ui())
            delay_cancel();
        SetTimer(D.hwnd, TIMER_MENU_CAPTURE, 200, NULL);
        break;
    case TM_PIN:
        pin_clipboard();
        break;
    case TM_PICK:
        if (delay_is_ui())
            delay_cancel();
        notice_update_hide();
        if (!ov_active() && !long_active())
            ov_begin_pick();
        break;
    case TM_RECORD:
        if (delay_is_ui())
            delay_cancel();
        notice_update_hide();
        if (!ov_active() && !g_rec_busy && !long_active())
            ov_begin_record();
        break;
    case TM_REC_PAUSE:
    case TM_REC_RESUME:
    case TM_REC_END:
        if (recorder && recorder == FindWindowW(REC_CLASS, NULL) && tray_rec_state(recorder) != REC_IDLE)
            PostMessageW(recorder, REC_WM_CONTROL,
                         cmd == TM_REC_END ? REC_CTL_END : cmd == TM_REC_PAUSE ? REC_CTL_PAUSE : REC_CTL_RESUME, 0);
        break;
    case TM_RULER:
        if (delay_is_ui())
            delay_cancel();
        notice_update_hide();
        if (!ov_active() && !long_active())
            ov_begin_ruler();
        break;
    case TM_EDGE_RULER:
        edge_ruler_toggle();
        break;
    case TM_EDGE_CROSS:
        edge_ruler_cross_toggle();
        break;
    case TM_TOGGLE:
        pin_toggle_all();
        break;
    case TM_CLOSE_PINS:
        pin_dismiss_all();
        break;
    case TM_UNTHROUGH_PINS:
        pin_unthrough_all();
        break;
    case TM_SHELF_TOGGLE:
        shelf_toggle(D.cfg.shelf_enabled, D.cfg.shelf_max_items, D.cfg.theme);
        break;
    case TM_SHELF_ADD:
        if (D.cfg.shelf_enabled) {
            Img im;
            if (clip_get_image(D.hwnd, &im, false) == EXIT_OK) {
                shelf_add_pixels(im.px, im.w, im.w, im.h, true, true, D.cfg.shelf_max_items, D.cfg.theme);
                img_destroy(&im);
            } else {
                MessageBeep(MB_ICONWARNING);
            }
        }
        break;
    case TM_DISABLE_HK:
        D.hk_disabled = !D.hk_disabled;
        for (int id = 1; id < HK_COUNT; id++)
            hotkey_apply(id, D.hk[id].mod, D.hk[id].vk);
        tray_refresh_tip();
        watch_apply();
        if (tray_wanted(&D.cfg))
            tray_add();
        else
            tray_remove();
        break;
    case TM_TRANSLATE:
        translate_launch(false);
        break;
    case TM_TRANSLATE_CLIP:
        translate_launch(true);
        break;
    case TM_TRANSLATE_CAPTURE:
        if (delay_is_ui())
            delay_cancel();
        if (!long_active())
            ocr_capture_mode(3);
        break;
    case TM_UPDATE:
        notice_update_hide();
        settings_open(L"update-install");
        break;
    case TM_SETTINGS:
        settings_open(NULL);
        break;
    case TM_HELP:
        run_helper(L" --shortcuts", false);
        break;
    case TM_EXIT:
        PostMessageW(D.hwnd, WM_CLOSE, 0, 0);
        break;
    }
}

void tray_handle_event(WPARAM wp, LPARAM lp)
{
    switch (LOWORD(lp)) {
    case WM_MOUSEMOVE: /* the mouse over the icon */
        hotkeys_retry();
        break;
    case NIN_SELECT:
    case NIN_KEYSELECT:
        if (delay_is_ui()) {
            delay_trigger_now();
        } else {
            notice_update_hide();
            if (!ov_active() && !long_active())
                ov_begin();
        }
        break;
    case WM_CONTEXTMENU: {
        POINT at = {GET_X_LPARAM(wp), GET_Y_LPARAM(wp)};
        tray_menu(at);
        break;
    }
    case NIN_BALLOONUSERCLICK: /* the "new version" balloon was clicked */
        settings_open(L"update");
        break;
    }
}

void tray_timer_record(void)
{
    HWND recorder = g_rec_busy ? FindWindowW(REC_CLASS, NULL) : NULL;
    if (tray_menu_rec_state != -1 && tray_rec_state(recorder) != tray_menu_rec_state)
        EndMenu();
}
