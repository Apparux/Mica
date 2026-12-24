/* Mica.exe: the background process (hotkeys, foreground watch, config/preferences, daemon_proc,
 * daemon_main, wWinMain), plus dispatching the internal helper modes (--save-dialog, --settings,
 * --shortcuts, --update-check, --ocr, --quick-save, --record, --record-test, --uninstall). */
#include "app/daemon_internal.h"
#include "overlay/annotate.h"
#include "capture/delay.h"
#include "image/image.h"
#include "core/install.h"
#include "core/lang.h"
#include "ui/font_list.h"
#include "ocr/ocr.h"
#include "overlay/overlay.h"
#include "overlay/ov_history.h"
#include "overlay/ov_style.h"
#include "scroll/scroll.h"
#include "pin/pin.h"
#include "record/rec.h"
#include "ruler/ruler_win.h"
#include "settings/settings.h"
#include "ui/notice.h"
#include "ui/ui_chrome.h"
#include "shelf/shelf.h"
#include "translate/translate.h"
#include "translate/translate_offline.h"
#include "capture/shot.h"
#include "net/update.h"
#include "resource.h"
#include "overlay/ov_layout.inc"
#include <shlobj.h>

Daemon D;
uint8_t ov_auto_copy;
extern uint8_t O[]; /* the capture's state, laid out as ov_layout.inc says */

bool capture_privacy_whole_line(void) { return D.cfg.privacy_whole_line != 0; }

const ToolbarLayout *ov_host_toolbar(const WCHAR **pin_hotkey_out)
{
    if (pin_hotkey_out)
        *pin_hotkey_out = (!D.once && !D.hk_disabled && D.hk[HK_PIN].vk) ? D.hk[HK_PIN].text : NULL;
    return &D.cfg.toolbar;
}

int ov_host_theme(void) { return D.cfg.theme; }
bool ov_host_exit_ask(void) { return D.cfg.exit_ask && !D.cfg.open_capture; }

int ov_host_detect(void) { return D.cfg.detect; }

/* Not in a process that quits after its one capture: nothing would be written by then. Nor is what a command line
 * asked for a capture of the user's. */
bool ov_host_history(bool keep, const WCHAR **save_dir)
{
    *save_dir = D.cfg.save_dir;
    return D.cfg.history && !D.once && !(keep && K.phase != CAP_NONE && (K.out[0] || K.clip || K.pin));
}

void ov_host_disable_exit_ask(void)
{
    D.cfg.exit_ask = false;
    config_set_exit_ask(false);
}

void ov_host_beautify(BeautifyPrefs *out)
{
    *out = D.cfg.beautify;
    if (K.has_beautify) {
        out->enabled = true;
        out->preset = K.beautify.preset;
        if (K.has_beautify_pad)
            out->padding = K.beautify.padding;
        if (K.has_beautify_frame)
            out->frame = K.beautify.frame;
    }
}

/* ---- hotkeys & foreground/fullscreen watch --------------------------------------- */

void hotkey_apply(int id, UINT mod, UINT vk)
{
    Hotkey *k = &D.hk[id];
    UnregisterHotKey(D.hwnd, id);
    k->mod = mod;
    k->vk = vk;
    hotkey_format(mod, vk, k->text);
    /* OCR actions only while there is a module to read text: otherwise they would take keys for nothing.
     * None while they step aside for the program in front: its own keys reach it. */
    bool wanted = vk && (!(id == HK_OCR || id == HK_OCRCOPY || id == HK_TRANSLATE_CAPTURE) || ocr_there) &&
                  (!(id == HK_SHELF_TOGGLE || id == HK_SHELF_ADD) || D.cfg.shelf_enabled);
    bool keep_aside = id == HK_PIN_THROUGH && pin_any_through();
    k->ok = !wanted || (D.aside && !keep_aside) || D.hk_disabled || RegisterHotKey(D.hwnd, id, mod | MOD_NOREPEAT, vk);
}

bool pin_through_hotkey_active(void)
{
    return !D.once && !D.hk_disabled && D.hk[HK_PIN_THROUGH].vk && D.hk[HK_PIN_THROUGH].ok;
}

bool hotkeys_ok(void)
{
    for (int i = 1; i < HK_COUNT; i++)
        if (!D.hk[i].ok)
            return false;
    return true;
}

static bool app_listed(DWORD pid)
{
    WCHAR path[MAX_PATH];
    DWORD n = MAX_PATH;
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    bool known = p && QueryFullProcessImageNameW(p, 0, path, &n);
    if (p)
        CloseHandle(p);
    if (!known)
        return false;
    const WCHAR *name = wcsrchr(path, L'\\');
    name = name ? name + 1 : path;
    for (const WCHAR *s = D.cfg.block_apps, *e; *s; s = *e ? e + 1 : e) {
        while (*s == L' ')
            s++;
        for (e = s; *e && *e != L'|'; e++) {
        }
        int len = (int)(e - s);
        while (len && s[len - 1] == L' ')
            len--;
        if (CompareStringOrdinal(s, len, name, -1, TRUE) == CSTR_EQUAL)
            return true;
    }
    return false;
}

/* Does the inside of w cover its whole screen, as a game's does? Not a maximized window, with a title
 * bar or one it draws itself (Obsidian, Windows Terminal): its inside is the work area, which is the
 * whole screen where there is no taskbar or it hides itself. A game or a video in full screen is not a
 * maximized window. Not a tool window (the overlay of a program like this one), nor what is part of
 * Windows: the desktop, Alt+Tab, the panels that are core windows. */
static bool fills_screen(HWND w, DWORD pid)
{
    RECT r;
    MONITORINFO mi = {sizeof mi};
    WCHAR cls[32];
    DWORD shell = 0;
    GetWindowThreadProcessId(GetShellWindow(), &shell);
    if (pid == shell || (GetWindowLongW(w, GWL_STYLE) & WS_MAXIMIZE) ||
        (GetWindowLongW(w, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) || !GetClassNameW(w, cls, COUNTOF(cls)) ||
        !lstrcmpW(cls, L"Windows.UI.Core.CoreWindow") || !GetClientRect(w, &r) ||
        !GetMonitorInfoW(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), &mi))
        return false;
    MapWindowPoints(w, NULL, (POINT *)&r, 2);
    return r.left <= mi.rcMonitor.left && r.top <= mi.rcMonitor.top && r.right >= mi.rcMonitor.right &&
           r.bottom >= mi.rcMonitor.bottom;
}

/* Release the hotkeys, or take them back, by the window in front: w when Windows names none this
 * moment, else the one last seen (between two windows, or while the lock screen has the keyboard).
 * The list goes first: a listed program needs no look each second. */
static void front_look(HWND w)
{
    HWND f = GetForegroundWindow();
    DWORD pid = 0;
    int aside = 0;
    if (f || w)
        D.front = f ? f : w;
    if (GetWindowThreadProcessId(D.front, &pid) && pid != GetCurrentProcessId())
        aside = D.cfg.block_apps[0] && app_listed(pid)                 ? 1
                : D.cfg.block_fullscreen && fills_screen(D.front, pid) ? 2
                                                                       : 0;
    bool flip = !aside != !D.aside;
    D.aside = aside;
    for (int id = 1; flip && id < HK_COUNT; id++)
        hotkey_apply(id, D.hk[id].mod, D.hk[id].vk);
    if (flip) {
        if (tray_wanted(&D.cfg))
            tray_add();
        else
            tray_remove();
        tray_refresh_tip();
    }
}

/* With the switch for full-screen programs, one more look a second later, then each second for as
 * long as it fills its screen and is not listed (WM_TIMER): a game takes its screen a moment after it
 * comes to front, and nothing tells when a window leaves full screen. */
static void front_check(HWND w)
{
    front_look(w);
    if (D.cfg.block_fullscreen && !ov_active()) /* in front is the capture itself: nothing to wait for */
        SetTimer(D.hwnd, TIMER_FRONT, 1000, NULL);
}

static void CALLBACK front_event(HWINEVENTHOOK hook, DWORD event, HWND w, LONG object, LONG child, DWORD thread, DWORD time)
{
    front_check(w);
    hotkeys_retry();
}

/* The window in front is watched while the settings name something to step aside for, and while a
 * hotkey failed to register (the first event only: hotkeys_retry). The second event: a window back
 * from the taskbar is in front before it has its size. The look first: it may take keys back. */
void watch_apply(void)
{
    static const DWORD events[2] = {EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_MINIMIZEEND};
    bool want = D.cfg.block_fullscreen || D.cfg.block_apps[0];
    if (D.watch[0] && !D.cfg.block_fullscreen) /* without the switch, no look a second later nor each second */
        KillTimer(D.hwnd, TIMER_FRONT);
    if (want || D.aside)
        front_check(NULL);
    for (int i = 0; i < 2; i++) {
        bool on = want || (!i && !hotkeys_ok());
        if (on && !D.watch[i]) {
            D.watch[i] = SetWinEventHook(events[i], events[i], NULL, front_event, 0, 0, WINEVENT_OUTOFCONTEXT);
        } else if (!on && D.watch[i]) {
            UnhookWinEvent(D.watch[i]);
            D.watch[i] = NULL;
        }
    }
}

/* A hotkey that did not register (another program held it, as Snipaste and PixPin do F1) is tried
 * again at each change of the window in front, a hook watch_apply keeps only while one is missing,
 * and when the mouse comes over the tray icon, before its tooltip shows. Not while the preferences
 * window is open: it lets the keys through while a field records one, and takes them all back as it
 * closes (settings_done). */
void hotkeys_retry(void)
{
    int got = 0;
    for (int id = 1; id < HK_COUNT && !D.settings; id++)
        if (!D.hk[id].ok) {
            hotkey_apply(id, D.hk[id].mod, D.hk[id].vk);
            got += D.hk[id].ok;
        }
    if (got) {
        tray_refresh_tip();
        watch_apply();
    }
}

/* ---- theme & configuration --------------------------------------------------------- */

/* A function of kernelbase.dll, which every process has. advapi32.dll, where these are documented, only
 * forwards to it, and would load two more modules. */
static FARPROC kernelbase(const char *name)
{
    HMODULE k = GetModuleHandleW(L"kernelbase.dll");
    return k ? GetProcAddress(k, name) : NULL;
}

static void theme_apply(void)
{
    if (ov_active()) {
        SetTimer(D.hwnd, TIMER_THEME, 500, NULL);
        return;
    }
    KillTimer(D.hwnd, TIMER_THEME);
    ui_pal = theme_is_dark(D.cfg.theme) ? kPalDark : kPalLight;
}

static void log_sync(bool on)
{
    WCHAR p[MAX_PATH];
    config_log_path(p, COUNTOF(p));
    log_configure(p, on);
}

/* Apply settings. force_keys re-registers every hotkey (after the preferences window). */
static void apply_config(const Config *in, bool force_keys)
{
    log_sync(in->debug_log);
    LOGF("cfg", "apply once=%d gdi=%d open_cap=%d open_hk=%d tray=%d fold=%d ocr=%d", D.once, in->gdi,
         in->open_capture, in->open_capture_hotkeys, in->tray, in->toolbar.fold, ocr_there);
    Config one;
    const Config *c = in;
    if (D.once) { /* no hotkeys and no tray icon, so nothing to watch for them nor an update check */
        one = *in;
        memset(one.vk, 0, sizeof one.vk);
        one.tray = one.block_fullscreen = false;
        one.block_apps[0] = 0;
        c = &one;
    }
    O[OV_DETECT] = (uint8_t)c->detect;
    O[OV_HEX] = c->color_hex ? 1 : 0;
    static bool anno_loaded;
    if (!anno_loaded) {
        ov_style_load(&c->anno);
        anno_loaded = true;
    }
    ov_style_apply_prefs(&c->anno_prefs);
    edge_ruler_set_color(c->cross_color);
    bool shelf_changed = D.cfg.shelf_enabled != c->shelf_enabled;
    D.cfg.shelf_enabled = c->shelf_enabled;
    for (int id = 1; id < HK_COUNT; id++)
        if (force_keys || c->mod[id] != D.hk[id].mod || c->vk[id] != D.hk[id].vk || !D.hk[id].ok ||
            (shelf_changed && (id == HK_SHELF_TOGGLE || id == HK_SHELF_ADD)))
            hotkey_apply(id, c->mod[id], c->vk[id]);
    pin_top_all(c->pin_top);
    pin_set_frame(c->pin_frame);
    pin_set_live_text(c->pin_live_text);
    ov_live_text_set_enabled(c->capture_live_text);
    ov_qr_set_enabled(c->qr_detect);
    pin_qr_set_enabled(c->qr_detect);
    pin_set_shelf(c->shelf_enabled, c->shelf_auto_capture && !D.once, c->shelf_max_items, c->theme);
    shelf_sync_config(c->shelf_enabled, c->save_dir, c->shelf_max_items, c->theme, D.once);
    if (c->gdi && gpu_enabled())
        gpu_stop();
    else if (!c->gdi && !gpu_enabled())
        gpu_start(D.hwnd);
    if (tray_wanted(c))
        tray_add();
    else
        tray_remove();
    update_schedule(c);
    D.cfg = *c;
    tray_refresh_tip();
    theme_apply();
    watch_apply();
}

/* The picker toggles HEX / RGB with Shift: the choice goes into the file as the other settings changed
 * outside the preferences do (config_set_*), so nothing newer in the file is written over. */
void color_hex_set(int on)
{
    on = !!on;
    if (D.cfg.color_hex == on)
        return;
    D.cfg.color_hex = on;
    config_set_color_hex(on);
}

void apply_start(const StartOpts *so)
{
    Config c = D.cfg;
    for (int id = 1; id < HK_COUNT; id++)
        if (so->set[id]) {
            c.mod[id] = so->mod[id];
            c.vk[id] = so->vk[id];
        }
    if (so->backend)
        c.gdi = so->backend == 2;
    apply_config(&c, false);
}

/* ---- preferences window (separate short-lived process) -------------------------------- */

static DWORD WINAPI settings_wait(void *proc)
{
    WaitForSingleObject((HANDLE)proc, INFINITE);
    PostMessageW(D.hwnd, WM_APP_SETTINGS_DONE, 0, 0);
    return 0;
}

/* Start Mica.exe with a helper switch (its own short-lived process). quiet: a
 * background job, so no busy cursor while it starts. */
bool run_helper(const WCHAR *args, bool quiet)
{
    WCHAR exe[MAX_PATH];
    if (!app_exe(exe, MAX_PATH))
        return false;
    Str cmd = {0};
    str_add_quoted(&cmd, exe);
    str_add(&cmd, args);
    STARTUPINFOW si = {sizeof si};
    if (quiet)
        si.dwFlags = STARTF_FORCEOFFFEEDBACK;
    PROCESS_INFORMATION pi;
    AllowSetForegroundWindow(ASFW_ANY);
    bool ok = cmd.p && CreateProcessW(exe, cmd.p, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi);
    str_free(&cmd);
    if (ok) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    return ok;
}

/* page: NULL, or the tab to open the window on: "update", "ocr" (an open window switches) */
bool settings_open(const WCHAR *page)
{
    WCHAR args[40] = L" --settings ";
    lstrcpynW(args + 12, page ? page : L"", COUNTOF(args) - 12);
    if (D.settings) {
        if (page)
            return run_helper(args, false); /* finds the open window and tells it */
        HWND w = ipc_find_dialog(SETTINGS_MARK);
        if (w) {
            ShowWindow(w, SW_RESTORE);
            SetForegroundWindow(w);
        }
        return true;
    }
    WCHAR exe[MAX_PATH];
    if (!helper_exe(L"--settings", exe, MAX_PATH))
        return false;
    Str cmd = {0};
    str_add_quoted(&cmd, exe);
    str_add(&cmd, args);
    STARTUPINFOW si = {sizeof si};
    PROCESS_INFORMATION pi;
    AllowSetForegroundWindow(ASFW_ANY);
    bool ok = cmd.p && CreateProcessW(exe, cmd.p, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi);
    str_free(&cmd);
    HANDLE th = NULL;
    if (ok) {
        CloseHandle(pi.hThread);
        D.settings = pi.hProcess;
        th = CreateThread(NULL, 0, settings_wait, pi.hProcess, 0, NULL);
    }
    if (!th) { /* without a watcher a crash mid-recording could leave hotkeys off */
        if (ok) {
            TerminateProcess(pi.hProcess, 1);
            CloseHandle(pi.hProcess);
            D.settings = NULL;
        }
        return false;
    }
    CloseHandle(th);
    return true;
}

/* Mica.ini again: the preferences window saves every change, the language too. */
void reload(void)
{
    lang_init(NULL);
    Config c;
    config_load(&c);
    if (D.opened_capture && !D.cli_once)
        D.once = c.open_capture && !c.open_capture_hotkeys;
    ocr_refresh(D.hwnd); /* the module may have been installed or removed there: its buttons and hotkeys follow */
    apply_config(&c, true);
}

void release_hotkeys(void)
{
    for (int id = 1; id < HK_COUNT; id++)
        UnregisterHotKey(D.hwnd, id);
}

int hotkey_state(int id)
{
    if (!D.hk[id].vk || ((id == HK_OCR || id == HK_OCRCOPY || id == HK_TRANSLATE_CAPTURE) && !ocr_there) ||
        ((id == HK_SHELF_TOGGLE || id == HK_SHELF_ADD) && !D.cfg.shelf_enabled))
        return 2;
    return D.hk[id].ok ? 1 : 0;
}

static void settings_done(void)
{
    if (D.settings) {
        CloseHandle(D.settings);
        D.settings = NULL;
    }
    reload(); /* also restores the hotkeys if the window died while recording one */
    once_check();
}

/* ---- daemon window & entry point --------------------------------------------------- */

static bool hotkey_capture_action(WPARAM id)
{
    switch (id) {
    case HK_CAPTURE:
    case HK_DELAY:
    case HK_COPY:
    case HK_QUICK:
    case HK_PICK:
    case HK_RECORD:
    case HK_OCR:
    case HK_OCRCOPY:
    case HK_TRANSLATE_CAPTURE:
        return true;
    default:
        return false;
    }
}

static LRESULT CALLBACK daemon_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == D.wm_taskbar && m) { /* Explorer restarted: the icon is gone */
        D.tray_on = false;
        if (tray_wanted(&D.cfg))
            tray_add();
        return 0;
    }
    switch (m) {
    case WM_APP_TRAY:
        tray_handle_event(wp, lp);
        return 0;
    case WM_TIMER:
        if (wp == TIMER_TRAY_RECORD) {
            tray_timer_record();
            return 0;
        }
        if (wp == TIMER_MENU_PRIVACY) {
            KillTimer(h, TIMER_MENU_PRIVACY);
            if (!long_active())
                ocr_capture_mode(4);
        } else if (wp == TIMER_MENU_CAPTURE) {
            KillTimer(h, TIMER_MENU_CAPTURE);
            notice_update_hide();
            if (!ov_active() && !long_active())
                ov_begin();
        } else if (wp == TIMER_UPDATE) { /* the check runs in its own process */
            if (D.update_timer && D.cfg.auto_update && !D.once) {
                bool started = run_helper(L" --update-check", true);
                LOGF("update", "check started=%d", started);
                SetTimer(h, TIMER_UPDATE, started ? UPDATE_EVERY_MS : UPDATE_RETRY_MS, NULL);
            }
        } else if (wp == TIMER_UPDATE_IDLE) {
            update_idle_tick();
        } else if (wp == TIMER_THEME) {
            theme_apply();
        } else if (wp == TIMER_FRONT) {
            front_look(NULL);
            if (D.aside != 2)
                KillTimer(h, TIMER_FRONT);
        }
        return 0;
    case WM_SETTINGCHANGE: /* Windows went dark or light */
        if (lp && !lstrcmpW((const WCHAR *)lp, L"ImmersiveColorSet")) {
            theme_apply();
            shelf_sync_config(D.cfg.shelf_enabled, D.cfg.save_dir, D.cfg.shelf_max_items, D.cfg.theme, D.once);
        }
        return 0;
    case WM_FONTCHANGE:
        font_list_invalidate();
        ui_font_choose(D.cfg.ui_font);
        return 0;
    case WM_APP_OCR_AVAILABLE:
        if (ocr_probe_done(wp != 0)) {
            pin_ocr_available();
            ov_live_text_ocr_available();
            for (int id = 1; id < HK_COUNT; id++)
                if (id == HK_OCR || id == HK_OCRCOPY || id == HK_TRANSLATE_CAPTURE)
                    hotkey_apply(id, D.cfg.mod[id], D.cfg.vk[id]);
        }
        return 0;
    case WM_APP_PREFERENCES: {
        if (wp == SETTINGS_RELEASE_KEYS) {
            release_hotkeys();
            return 0;
        }
        if (wp == SETTINGS_RELOAD) {
            reload();
        } else if (wp == SETTINGS_TOOLBAR) {
            if (!settings_read_toolbar(&D.cfg.toolbar, (uint64_t)lp))
                return 0;
        } else if (wp == SETTINGS_TOOLBAR_ACTIONS) {
            if (!settings_read_toolbar_actions(&D.cfg.toolbar, (uint64_t)lp))
                return 0;
        } else if (wp == SETTINGS_TOOLBAR_MORE) {
            if (!settings_read_toolbar_more(&D.cfg.toolbar, (uint64_t)lp))
                return 0;
        } else if (wp == SETTINGS_TOOLBAR_KEY) {
            if (!toolbar_unpack_key(&D.cfg.toolbar, (uint64_t)lp))
                return 0;
        } else if (wp != SETTINGS_QUERY_KEYS) {
            int id = (int)wp;
            bool on = lp != 0;
            if (D.once && (id == IDC_TRAY || id == IDC_HK_FULLSCREEN))
                on = false;
            if (!settings_set_switch(&D.cfg, id, on))
                return 0;
            if (id == IDC_DEBUG_LOG) {
                log_sync(on);
                LOGF("cfg", "debug_log switched on=%d", on);
            }
            if (id == IDC_PIN_TOP)
                pin_top_all(on);
            if (id == IDC_PIN_FRAME)
                pin_set_frame(on);
            if (id == IDC_PIN_LIVE_TEXT)
                pin_set_live_text(on);
            if (id == IDC_CAPTURE_LIVE_TEXT)
                ov_live_text_set_enabled(on);
            if (id == IDC_SHELF_ENABLED || id == IDC_SHELF_AUTO)
                pin_set_shelf(D.cfg.shelf_enabled, D.cfg.shelf_auto_capture && !D.once, D.cfg.shelf_max_items,
                              D.cfg.theme);
            if (id == IDC_SHELF_ENABLED) {
                hotkey_apply(HK_SHELF_TOGGLE, D.hk[HK_SHELF_TOGGLE].mod, D.hk[HK_SHELF_TOGGLE].vk);
                hotkey_apply(HK_SHELF_ADD, D.hk[HK_SHELF_ADD].mod, D.hk[HK_SHELF_ADD].vk);
                shelf_sync_config(D.cfg.shelf_enabled, D.cfg.save_dir, D.cfg.shelf_max_items, D.cfg.theme, D.once);
                watch_apply();
            }
            if (id == IDC_TRAY) {
                if (tray_wanted(&D.cfg)) tray_add();
                else tray_remove();
            }
            if (id == IDC_OPEN_CAPTURE || id == IDC_OPEN_CAPTURE_HOTKEYS) {
                if (D.opened_capture && !D.cli_once && D.once != (D.cfg.open_capture && !D.cfg.open_capture_hotkeys)) {
                    reload();
                } else {
                    if (tray_wanted(&D.cfg)) tray_add();
                    else tray_remove();
                    update_schedule(&D.cfg);
                }
            }
            if (id == IDC_TRAY || id == IDC_U_AUTO || id == IDC_U_AUTO_INSTALL) {
                update_schedule(&D.cfg);
                if (id == IDC_U_AUTO)
                    tray_refresh_tip();
            }
            if (id == IDC_HK_FULLSCREEN)
                watch_apply();
            if (id == PREF_ANNO_SAME_COLOR ||
                id == PREF_ANNO_CAP_REMEMBER || id == PREF_ANNO_CLIP_SEL)
                ov_style_apply_prefs(&D.cfg.anno_prefs);
        }
        _Static_assert(2 * (HK_COUNT - 1) < sizeof(LRESULT) * 8, "hotkey states fit in the reply");
        LRESULT states = 0;
        for (int id = HK_COUNT - 1; id >= 1; id--)
            states = (states << 2) | hotkey_state(id);
        return states;
    }
    case WM_APP_SETTINGS_DONE:
        settings_done();
        return 0;
    case WM_APP_UPDATE_ACTION:
        update_action(wp);
        return 0;
    case WM_APP_ALSO_FAILED:
        also_failed();
        return 0;
    case WM_APP_CAPTURE_END: /* what the capture began in the message that closed it is done (0), or something else (1) */
        LOGF("main", "capture_end wp=%d K.phase=%d once=%d busy=%d", (int)wp, K.phase, D.once, once_busy());
        if (K.phase == CAP_CLOSED && !wp)
            capture_end(K.how, NULL, 0, 0);
        if (D.once && !once_busy()) /* a once process: nothing is left */
            SendMessageW(h, WM_CLOSE, 0, 0);
        return 0;
    case WM_HOTKEY:
        LOGF("hk", "id=%d ov_active=%d asking=%d", (int)wp, ov_active(), ov_dialog_asking());
        if (long_active() && hotkey_capture_action(wp)) {
            LOGF("hk", "ignored during long screenshot id=%d", (int)wp);
            return 0;
        }
        if (wp == HK_CAPTURE) {
            if (delay_is_ui()) {
                delay_trigger_now();
            } else {
                notice_update_hide();
                if (!ov_active())
                    ov_begin();
            }
        } else if (ov_dialog_asking()) { /* a capture is waiting for its answer: nothing else happens to it */
        } else if (wp == HK_DELAY) {
            if (delay_is_ui())
                delay_cancel();
            else
                start_gui_delay(D.cfg.capture_delay);
        } else if (wp == HK_COPY) {
            if (delay_is_ui())
                delay_cancel();
            notice_update_hide();
            if (!ov_active()) {
                ov_auto_copy = 1;
                if (!ov_begin())
                    ov_auto_copy = 0;
            }
        } else if (wp == HK_QUICK) {
            if (delay_is_ui())
                delay_cancel();
            quick_capture();
        } else if (wp == HK_PIN) {
            if (ov_active())
                ov_pin_hotkey();
            else
                pin_clipboard();
        } else if (wp == HK_TOGGLE) {
            pin_toggle_all();
        } else if (wp == HK_PIN_THROUGH) {
            if (!ov_active())
                pin_through_hotkey();
        } else if (wp == HK_PICK) {
            if (delay_is_ui())
                delay_cancel();
            notice_update_hide();
            if (!ov_active())
                ov_begin_pick();
        } else if (wp == HK_RECORD) {
            if (g_rec_busy) {
                HWND rw = FindWindowW(REC_CLASS, NULL);
                if (rw)
                    PostMessageW(rw, REC_WM_STOP, 0, 0);
            } else if (!ov_active()) {
                if (delay_is_ui())
                    delay_cancel();
                notice_update_hide();
                ov_begin_record();
            }
        } else if (wp == HK_OCR || wp == HK_OCRCOPY) {
            if (delay_is_ui())
                delay_cancel();
            ocr_capture(wp == HK_OCRCOPY);
        } else if (wp == HK_TRANSLATE || wp == HK_TRANSLATE_CLIP) {
            translate_launch(wp == HK_TRANSLATE_CLIP);
        } else if (wp == HK_TRANSLATE_CAPTURE) {
            if (delay_is_ui())
                delay_cancel();
            ocr_capture_mode(3);
        } else if (wp == HK_SHELF_TOGGLE) {
            shelf_toggle(D.cfg.shelf_enabled, D.cfg.shelf_max_items, D.cfg.theme);
        } else if (wp == HK_SHELF_ADD) {
            if (D.cfg.shelf_enabled) {
                Img im;
                if (clip_get_image(D.hwnd, &im, false) == EXIT_OK) {
                    shelf_add_pixels(im.px, im.w, im.w, im.h, true, true, D.cfg.shelf_max_items, D.cfg.theme);
                    img_destroy(&im);
                } else {
                    MessageBeep(MB_ICONWARNING);
                }
            }
        }
        return 0;
    case WM_APP_OCR_THEN:
        ocr_then((int)wp);
        return 0;
    case WM_COPYDATA:
        return ipc_handle(h, (HWND)wp, (const COPYDATASTRUCT *)lp);
    case WM_APP_GPU_READY:
        gpu_ready((void *)lp);
        return 0;
    case WM_DISPLAYCHANGE:
        gpu_display_changed();
        edge_ruler_refresh();
        if (D.cfg.block_fullscreen) /* a game that takes its screen often changes the display mode */
            front_check(NULL);
        return 0;
    case WM_CLOSE:
        LOGF("main", "WM_CLOSE once=%d K.phase=%d", D.once, K.phase);
        delay_cancel();
        ov_cancel();
        scroll_edit_close();
        long_cancel();
        pin_close_all();
        shelf_shutdown();
        ov_history_wait(3000); /* the record of the last capture, if it is still being written */
        edge_ruler_hide();
        ipc_close(ipc_find_dialog(SHORTCUTS_MARK)); /* its windows go with it */
        ipc_close(ipc_find_dialog(SETTINGS_MARK));
        HWND translation = NULL;
        while ((translation = FindWindowExW(NULL, translation, TRANSLATE_CLASS, NULL)) != NULL)
            PostMessageW(translation, WM_CLOSE, 0, 0);
        tray_remove();
        for (int id = 1; id < HK_COUNT; id++)
            UnregisterHotKey(h, id);
        gpu_stop();
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    /* not a case of the switch: more cases there change the order of its tests, and put some before the capture key */
    if (m == WM_APP_REC_DONE) {
        rec_message(wp, lp);
        return 0;
    }
    if (m == WM_APP_PIN_THROUGH) {
        if (wp) {
            if (!D.once && !D.hk_disabled && D.hk[HK_PIN_THROUGH].vk && (D.aside || !D.hk[HK_PIN_THROUGH].ok))
                hotkey_apply(HK_PIN_THROUGH, D.hk[HK_PIN_THROUGH].mod, D.hk[HK_PIN_THROUGH].vk);
            bool hk = pin_through_hotkey_active();
            if (!hk && !D.tray_on)
                tray_add();
            if (hk && lp)
                lstrcpynW((WCHAR *)lp, D.hk[HK_PIN_THROUGH].text, 40);
            return (hk ? PIN_UNLOCK_HOTKEY : 0) | (D.tray_on ? PIN_UNLOCK_TRAY : 0);
        }
        if (D.aside && !D.once && D.hk[HK_PIN_THROUGH].vk)
            hotkey_apply(HK_PIN_THROUGH, D.hk[HK_PIN_THROUGH].mod, D.hk[HK_PIN_THROUGH].vk);
        if (!tray_wanted(&D.cfg))
            tray_remove();
        return 0;
    }
    if (m == WM_APP_QR_READY) {
        if (wp == QR_DRAIN_OV)
            ov_qr_drain();
        else if (wp == QR_DRAIN_PIN)
            pin_qr_drain();
        else if (wp == QR_DRAIN_OV_LAYOUT)
            ov_qr_layout_flush();
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

/* Opened by hand, as the Startup folder's shortcut opens it too, without arguments: was it that shortcut? Windows
 * names the shortcut a program was started through as the title of its start. */
static bool from_startup(void)
{
    static const int folders[2] = {CSIDL_STARTUP, CSIDL_COMMON_STARTUP};
    STARTUPINFOW si = {sizeof si};
    WCHAR dir[MAX_PATH];
    GetStartupInfoW(&si);
    for (int i = 0; i < 2 && (si.dwFlags & STARTF_TITLEISLINKNAME) && si.lpTitle; i++) {
        int n = shell_folder(folders[i], dir) ? lstrlenW(dir) : 0;
        if (n && lstrlenW(si.lpTitle) > n && si.lpTitle[n] == L'\\' &&
            CompareStringOrdinal(si.lpTitle, n, dir, n, TRUE) == CSTR_EQUAL)
            return true;
    }
    return false;
}

/* Started with the rights of an administrator, more than the user's programs have? */
static bool elevated(void)
{
    typedef BOOL(WINAPI *PFN_GetTokenInformation)(HANDLE, TOKEN_INFORMATION_CLASS, void *, DWORD, DWORD *);
    PFN_GetTokenInformation get = (PFN_GetTokenInformation)(void *)kernelbase("GetTokenInformation");
    TOKEN_ELEVATION e = {0};
    DWORD n;
    return get && get(GetCurrentProcessToken(), TokenElevation, &e, sizeof e, &n) && e.TokenIsElevated;
}

/* open: 1 a capture right away, 2 the preferences (opened by hand, see wWinMain) */
static int daemon_main(HINSTANCE inst, int argc, WCHAR **argv, bool from_cli, int open)
{
    D.inst = inst;
    WCHAR cwd[MAX_PATH * 2];
    if (!GetCurrentDirectoryW(COUNTOF(cwd), cwd))
        cwd[0] = 0;

    /* Wake up fast: above-normal priority, and never put into EcoQoS/efficiency mode.
     * Both cost nothing while idle because the thread sleeps in GetMessage. */
    SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);
#ifdef PROCESS_POWER_THROTTLING_CURRENT_VERSION
    PROCESS_POWER_THROTTLING_STATE pt = {PROCESS_POWER_THROTTLING_CURRENT_VERSION,
                                         PROCESS_POWER_THROTTLING_EXECUTION_SPEED, 0};
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &pt, sizeof pt);
#endif
    /* A folder on a card reader without its card fails quietly instead of with Windows' "no disk" box,
     * here and in the helpers, which take this over. */
    SetErrorMode(SEM_FAILCRITICALERRORS);
    /* Do not keep the caller's directory locked. */
    WCHAR exe_dir[MAX_PATH];
    if (GetModuleFileNameW(NULL, exe_dir, MAX_PATH)) {
        WCHAR *sl = wcsrchr(exe_dir, L'\\');
        if (sl) {
            *sl = 0;
            SetCurrentDirectoryW(exe_dir);
            /* left by an update that had to move running files aside */
            const WCHAR *pats[2] = {L"Mica.*.old", NULL};
            WCHAR own_old[MAX_PATH + 16];
            if (lstrlenW(sl + 1) + 6 < COUNTOF(own_old)) {
                wsprintfW(own_old, L"%s*.old", sl + 1);
                pats[1] = own_old;
            }
            for (int i = 0; i < 2; i++) {
                if (!pats[i])
                    continue;
                WIN32_FIND_DATAW fd;
                HANDLE fh = FindFirstFileW(pats[i], &fd);
                if (fh != INVALID_HANDLE_VALUE) {
                    do
                        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
                            DeleteFileW(fd.cFileName);
                    while (FindNextFileW(fh, &fd));
                    FindClose(fh);
                }
            }
        }
    }

    WNDCLASSW wc = {0};
    wc.lpfnWndProc = daemon_proc;
    wc.hInstance = inst;
    wc.lpszClassName = DAEMON_CLASS;
    if (!RegisterClassW(&wc))
        return EXIT_FAIL;
    D.hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, DAEMON_CLASS, L"Mica", WS_POPUP, 0, 0, 0, 0, NULL, NULL, inst, NULL);
    if (!D.hwnd)
        return EXIT_FAIL;
    /* Commands from programs with fewer rights only when this one runs as administrator, so that the user's
     * own programs, Mica.com among them, still reach it. Else Windows keeps those programs out. */
    if (elevated()) {
        ChangeWindowMessageFilterEx(D.hwnd, WM_COPYDATA, MSGFLT_ALLOW, NULL);
        ChangeWindowMessageFilterEx(D.hwnd, WM_APP_PREFERENCES, MSGFLT_ALLOW, NULL);
    }
    D.wm_taskbar = RegisterWindowMessageW(L"TaskbarCreated");
    ChangeWindowMessageFilterEx(D.hwnd, D.wm_taskbar, MSGFLT_ALLOW, NULL);
    ocr_refresh(D.hwnd);
    if (!ov_init(inst, D.hwnd) || !pin_init(inst, D.hwnd))
        return EXIT_FAIL;

    /* Settings: defaults, then Mica.ini, then command-line start options
     * (lenient here: invalid ones are reported by the CLI's own start call). */
    bool start = argc == 0 || arg_eq(argv[0], L"start") || argv[0][0] == L'-';
    StartOpts so = {0};
    if (start) {
        WCHAR *tmp[66];
        int tc = 0;
        tmp[tc++] = L"start";
        for (int i = argc > 0 && arg_eq(argv[0], L"start") ? 1 : 0; i < argc && tc < 66; i++)
            tmp[tc++] = argv[i];
        if (!start_opts_parse(tc, tmp, &so, NULL))
            memset(&so, 0, sizeof so);
    }
    Config c;
    config_load(&c);
    for (int id = 1; id < HK_COUNT; id++)
        if (so.set[id]) {
            c.mod[id] = so.mod[id];
            c.vk[id] = so.vk[id];
        }
    if (so.backend)
        c.gdi = so.backend == 2;
    apply_config(&c, true);
    LOGF("main", "start once=%d open=%d from_cli=%d hk_cap_ok=%d", D.once, open, from_cli, D.hk[HK_CAPTURE].ok);

    if (!from_cli && !hotkeys_ok()) {
        WCHAR keys[HK_COUNT][40] = {0};
        for (int id = 1; id < HK_COUNT; id++)
            if (!D.hk[id].ok)
                lstrcpyW(keys[id], D.hk[id].text);
        /* once for each key combination; the preferences go on marking it while it is taken */
        if (config_hotkeys_to_warn(keys) && settings_hotkey_alert(D.cfg.theme, keys) && settings_open(L"hotkeys"))
            open = 0;
    }
    if (open == 1)
        open_capture();
    else if (open == 2)
        settings_open(NULL);
    if (!start) { /* e.g. `Mica.exe capture` or `Mica.exe pin a.png` */
        Str out = {0};
        int code = cmd_run(argc, argv, cwd, &out);
        if (code && out.n && !from_cli)
            MessageBoxW(NULL, out.p, L"Mica", MB_OK | MB_ICONWARNING);
        str_free(&out);
    }
    if (!from_cli) /* Mica.com's command is on its way */
        once_check();

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return EXIT_OK;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmdline, int show)
{
    (void)prev;
    (void)cmdline;
    (void)show;
    int argc;
    WCHAR **argv = cmdline_split(GetCommandLineW(), &argc);
    if (!argv)
        return EXIT_FAIL;
    lang_init(NULL); /* every mode below talks to the user */
    if (argc > 1 && arg_eq(argv[1], L"--save-dialog"))
        return save_dialog_helper(argc, argv);
    if (argc > 1 && arg_eq(argv[1], L"--settings"))
        return settings_main(inst, argc > 2 ? argv[2] : NULL);
    if (argc == 3 && arg_eq(argv[1], L"--translate-offline"))
        return tr_offline_helper(argv[2]);
    if (argc > 1 && arg_eq(argv[1], L"--translate"))
        return translate_main(inst, argc == 3 && arg_eq(argv[2], L"--clipboard"));
    if (argc > 1 && arg_eq(argv[1], L"--shortcuts"))
        return shortcuts_main(inst);
    if (argc > 1 && arg_eq(argv[1], L"--update-check"))
        return update_check_main();
    if (argc > 2 && arg_eq(argv[1], L"--update-auto"))
        return update_auto_main(argv[2], ocr_packed());
    if (argc == 2 && arg_eq(argv[1], L"--ocr-probe")) return ocr_system_probe() ? EXIT_OK : EXIT_FAIL;
    if (argc > 1 && (arg_eq(argv[1], L"--ocr") || arg_eq(argv[1], L"--ocr-file") || arg_eq(argv[1], L"--ocr-check") || arg_eq(argv[1], L"--privacy-file")))
        return ocr_helper(argc, argv);
    if (argc > 2 && arg_eq(argv[1], L"--quick-save"))
        return quick_save(argv[2]);
    if (argc > 1 && arg_eq(argv[1], L"--record"))
        return rec_main(argc, argv);
    if (argc > 1 && arg_eq(argv[1], L"--record-cli"))
        return rec_cli_main(argc, argv);
    if (argc > 1 && arg_eq(argv[1], L"--record-test"))
        return rec_test_main(argc, argv);
    if (argc > 1 && arg_eq(argv[1], L"--annotate"))
        return annotate_cli_main(argc, argv);
    if (argc > 1 && arg_eq(argv[1], L"--scroll-cli"))
        return scroll_cli_main(argc, argv);
    if (argc > 1 && arg_eq(argv[1], L"--shelf"))
        return shelf_main(inst, argc, argv);
    if (argc > 1 && arg_eq(argv[1], L"--uninstall"))
        return uninstall_main(argc > 2 && (arg_eq(argv[2], L"/S") || arg_eq(argv[2], L"-S")));

    bool from_cli = false, once = false;
    WCHAR *av[64];
    int ac = 0;
    for (int i = 1; i < argc; i++) {
        if (arg_eq(argv[i], L"--daemon"))
            from_cli = true;
        else if (arg_eq(argv[i], L"--once")) /* a process that quits when what it was started for is done */
            once = true;
        else if (ac < COUNTOF(av))
            av[ac++] = argv[i];
    }
    /* Opened by hand, without arguments, while the settings say so (not by the Startup folder's shortcut, which
     * keeps it in the tray), or with --once alone: a capture right away, by the Mica that runs or by this one,
     * which then quits when it is done. Shift held: the preferences instead. */
    int open = 0;
    bool open_hotkeys = false;
    if (!ac && !from_cli) {
        Config c;
        config_load(&c);
        if (once || (c.open_capture && !from_startup())) {
            open = GetAsyncKeyState(VK_SHIFT) < 0 ? 2 : 1;
            open_hotkeys = !once && c.open_capture && c.open_capture_hotkeys;
        }
    }

    HANDLE mutex = CreateMutexW(NULL, FALSE, DAEMON_MUTEX);
    DWORD err = GetLastError();
    if (err == ERROR_ALREADY_EXISTS || (!mutex && err == ERROR_ACCESS_DENIED)) {
        /* Already running, maybe with more rights (its mutex is then not ours to open): act as a client.
         * No arguments: what a second start does (cmd_run, "_again"), or the capture of one opened by hand ("_open"). */
        if (from_cli)
            return EXIT_OK;
        HWND d = NULL;
        for (int i = 0; i < 300 && !(d = ipc_find()); i++)
            Sleep(10);
        if (!d)
            return EXIT_FAIL;
        WCHAR *again[1] = {open == 1 ? L"_open" : L"_again"};
        Str reply = {0};
        int code = ac ? ipc_call(d, ac, av, &reply) : ipc_call(d, 1, again, &reply);
        if (code != 0 && reply.n)
            MessageBoxW(NULL, reply.p, L"Mica", MB_OK | MB_ICONWARNING);
        str_free(&reply);
        return code < 0 ? EXIT_FAIL : code;
    }
    D.cli_once = once;
    D.opened_capture = !once && open != 0;
    D.once = once || (open != 0 && !open_hotkeys);
    int rc = daemon_main(inst, ac, av, from_cli, open);
    if (mutex)
        CloseHandle(mutex);
    return rc;
}
