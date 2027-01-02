/* Exercise the real preferences controls against an isolated INI. The daemon lookup
 * only returns the test receiver, so checks and --preview never touch a user's instance. */
#include "pref_test.h"
#include "core/install.h"
#include <dwmapi.h>

HWND g_test_daemon;
bool g_mock_translation;
bool g_mock_color_ok;
uint32_t g_mock_color_val;
const WCHAR *g_alert_file;

static int checks, failures;

/* PREF_TEST hooks replacing external daemon/home/dialog/network boundaries. */
HWND pref_ipc_find(void) { return g_test_daemon; }
HWND pref_ipc_find_dialog(const WCHAR *mark) { (void)mark; return NULL; }

bool pref_agent_home_dir(WCHAR *out, int cap)
{
    WCHAR exe[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, exe, COUNTOF(exe));
    WCHAR *sl = (n && n < COUNTOF(exe)) ? wcsrchr(exe, L'\\') : NULL;
    if (!sl || (int)(sl - exe) + 16 >= cap)
        return false;
    int dlen = (int)(sl - exe);
    memcpy(out, exe, (size_t)dlen * sizeof(WCHAR));
    lstrcpynW(out + dlen, L"\\agent-home", cap - dlen);
    CreateDirectoryW(out, NULL);
    return true;
}

void pref_tr_run(const TrService *s, const WCHAR *text, const WCHAR *source, const WCHAR *target,
                 HANDLE cancel, TrResult *result)
{
    if (!g_mock_translation) {
        tr_run(s, text, source, target, cancel, result);
        return;
    }
    result->code = TR_OK;
    str_add(&result->text, L"Hello!");
}

bool pref_choose_color(HWND owner, uint32_t init, uint32_t *out)
{
    (void)owner;
    (void)init;
    if (g_mock_color_ok && out)
        *out = g_mock_color_val & 0xFFFFFFu;
    return g_mock_color_ok;
}

/* Link-time stubs for unlinked daemon subsystems. */
HRESULT com_create(const CLSID *cls, const IID *iid, void **out) { *out = NULL; return E_NOTIMPL; }
bool clip_put_text(HWND owner, const WCHAR *text) { return false; }
bool clip_put_image(HWND owner, const uint32_t *px, int stride, int w, int h) { return false; }
bool image_save(const WCHAR *path, const uint32_t *px, int stride, int w, int h) { return false; }
bool save_dialog(WCHAR *path, int cap, int x, int y) { return false; }
bool pin_init(HINSTANCE inst, HWND daemon) { return true; }
bool pin_add(Img *image, int x, int y, bool cursor) { img_destroy(image); return false; }
bool pin_send(const Img *image) { return false; }
int pin_count(void) { return 0; }

void pt_check(bool ok, const char *message)
{
    checks++;
    if (!ok) {
        DWORD n;
        failures++;
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), message, (DWORD)lstrlenA(message), &n, NULL);
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), "\r\n", 2, &n, NULL);
    }
}

void pt_pump(void)
{
    MSG message;
    while (PeekMessageW(&message, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
}

void pt_choose(int page, int id, int value)
{
    pref_select_page(page);
    HWND control = GetDlgItem(g_pref.page[page], id);
    SendMessageW(control, CB_SETCURSEL, value, 0);
    pref_page_command(g_pref.page[page], id, CBN_SELCHANGE, control);
}

void pt_click(int page, int id)
{
    pref_select_page(page);
    SendDlgItemMessageW(g_pref.page[page], id, BM_CLICK, 0, 0);
}

bool pt_ctrl_visible(HWND page, int id)
{
    HWND c = GetDlgItem(page, id);
    return c && (GetWindowLongPtrW(c, GWL_STYLE) & WS_VISIBLE) != 0;
}

void pt_render_window(HWND window, const WCHAR *name)
{
    RECT bounds;
    GetWindowRect(window, &bounds);
    int width = bounds.right - bounds.left, height = bounds.bottom - bounds.top;
    BITMAPINFO info = {0};
    info.bmiHeader = (BITMAPINFOHEADER){sizeof(BITMAPINFOHEADER), width, height, 1, 32, BI_RGB};
    HDC dc = CreateCompatibleDC(NULL);
    void *pixels = NULL;
    HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, NULL, 0);
    HGDIOBJ old = SelectObject(dc, bitmap);
    ShowWindow(window, SW_SHOWNOACTIVATE);
    UpdateWindow(window);
    if (g_pref_alert.standalone)
        SendMessageW(window, WM_PRINTCLIENT, (WPARAM)dc, PRF_CLIENT);
    else
        PrintWindow(window, dc, 2 /* PW_RENDERFULLCONTENT */);
    GdiFlush();
    WCHAR path[MAX_PATH];
    GetModuleFileNameW(NULL, path, COUNTOF(path));
    WCHAR *file = wcsrchr(path, L'\\');
    lstrcpyW(file + 1, name);
    DWORD bytes = width * height * 4, written;
    BITMAPFILEHEADER header = {0x4D42, sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER) + bytes,
                               0, 0, sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER)};
    HANDLE output = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    WriteFile(output, &header, sizeof header, &written, NULL);
    WriteFile(output, &info.bmiHeader, sizeof info.bmiHeader, &written, NULL);
    WriteFile(output, pixels, bytes, &written, NULL);
    CloseHandle(output);
    SelectObject(dc, old);
    DeleteObject(bitmap);
    DeleteDC(dc);
}

void CALLBACK pt_render_alert(HWND window, UINT message, UINT_PTR id, DWORD time)
{
    KillTimer(NULL, id);
    HWND shown = FindWindowW(PREF_ALERT_CLASS, NULL);
    if (shown && GetWindowThreadProcessId(shown, NULL) != GetCurrentThreadId())
        shown = NULL;
    if (shown && g_alert_file)
        pt_render_window(shown, g_alert_file);
    if (g_pref_alert.conflicts) {
        pt_check(shown != NULL, "Hotkey alert window missing");
        int rows = g_pref_alert.conflicts[HK_CAPTURE][0] ? 2 : 1;
        RECT list = g_pref_alert.list;
        pt_check(list.bottom - list.top == rows * g_pref_alert.row_height && list.top > g_pref_alert.body.bottom &&
                 list.bottom < g_pref_alert.button[0].top, "Conflict rows missing or overlapping text or buttons");
        pt_check(g_pref_alert.button[1].left > 0 && g_pref_alert.button[1].right < g_pref_alert.button[0].left,
                 "Hotkey alert buttons overlap");
        if (shown) {
            SendMessageW(shown, WM_KEYDOWN, rows == 1 ? VK_RETURN : VK_ESCAPE, 0);
            return;
        }
    }
    g_pref_alert.result = IDOK;
    PostThreadMessageW(GetCurrentThreadId(), WM_NULL, 0, 0);
}

static void check_hotkey_alert(int theme, const WCHAR *file)
{
    WCHAR keys[HK_COUNT][40] = {[HK_SHELF_TOGGLE] = L"Alt+F3"};
    if (theme == THEME_DARK)
        lstrcpyW(keys[HK_CAPTURE], L"Ctrl+Shift+A");
    g_alert_file = file;
    SetTimer(NULL, 0, 50, pt_render_alert);
    pt_check(settings_hotkey_alert(theme, keys) == (theme == THEME_LIGHT), "Hotkey alert keyboard action failed");
    pt_check(!g_pref_alert.conflicts && !g_pref_alert.fonts.body && !g_pref_style.body,
             "Hotkey alert retained temporary state");
    g_alert_file = NULL;
}

static int g_uninst_mode;
static const WCHAR *g_uninst_done_file;

static void mock_uninstall_cb(void *ctx)
{
    *(bool *)ctx = true;
}

static void CALLBACK pt_drive_uninstall_alert(HWND window, UINT message, UINT_PTR id, DWORD time)
{
    (void)window;
    (void)message;
    (void)time;
    KillTimer(NULL, id);
    HWND shown = FindWindowW(UNINSTALL_CLASS, NULL);
    if (shown && GetWindowThreadProcessId(shown, NULL) != GetCurrentThreadId())
        shown = NULL;
    pt_check(shown != NULL, "Uninstall window missing");
    if (!shown) {
        PostQuitMessage(0);
        return;
    }
    int state = -1, focus = -1;
    bool keys = false;
    RECT card = {0}, btn[2] = {0};
    uninstall_ui_test_probe(&state, &focus, &keys, &card, btn);
    if (state == UNINST_ST_BUSY) {
        SetTimer(NULL, 0, 20, pt_drive_uninstall_alert);
        return;
    }
    if (state == UNINST_ST_DONE) {
        pt_check(card.bottom > card.top && btn[0].bottom > btn[0].top && btn[1].right == 0 &&
                 btn[0].top > card.bottom,
                 "Uninstall done layout invalid");
        if (g_uninst_done_file) {
            UpdateWindow(shown);
            DwmFlush();
            pt_render_window(shown, g_uninst_done_file);
        }
        SendMessageW(shown, WM_KEYDOWN, VK_RETURN, 0);
        return;
    }
    pt_check(state == UNINST_ST_CONFIRM && focus == 1 && card.bottom > card.top &&
             btn[1].left > 0 && btn[1].right < btn[0].left && btn[0].top > card.bottom,
             "Uninstall confirm layout or safe default invalid");
    if (g_alert_file) {
        UpdateWindow(shown);
        DwmFlush();
        pt_render_window(shown, g_alert_file);
    }
    if (g_uninst_mode == 2) {
        SendMessageW(shown, WM_KEYDOWN, VK_TAB, 0);
        uninstall_ui_test_probe(&state, &focus, &keys, &card, btn);
        pt_check(keys && focus == 0, "Uninstall confirm Tab focus failed");
        SendMessageW(shown, WM_KEYDOWN, VK_RETURN, 0);
        SetTimer(NULL, 0, 20, pt_drive_uninstall_alert);
    } else {
        SendMessageW(shown, WM_KEYDOWN, g_uninst_mode == 1 ? VK_ESCAPE : VK_RETURN, 0);
    }
}

static void check_uninstall_alerts(int theme, const WCHAR *confirm_file, const WCHAR *done_file)
{
    static const WCHAR kDir[] = L"C:\\Users\\demo\\AppData\\Local\\Programs\\Mica";
    bool ran = false;

    g_uninst_mode = 0;
    g_alert_file = confirm_file;
    g_uninst_done_file = NULL;
    SetTimer(NULL, 0, 50, pt_drive_uninstall_alert);
    pt_check(!uninstall_ui_run(theme, kDir, mock_uninstall_cb, &ran) && !ran,
             "Uninstall Enter should default to Cancel");

    g_uninst_mode = 1;
    g_alert_file = NULL;
    ran = false;
    SetTimer(NULL, 0, 30, pt_drive_uninstall_alert);
    pt_check(!uninstall_ui_run(theme, kDir, mock_uninstall_cb, &ran) && !ran,
             "Uninstall Esc should cancel");

    g_uninst_mode = 2;
    g_alert_file = NULL;
    g_uninst_done_file = done_file;
    ran = false;
    SetTimer(NULL, 0, 30, pt_drive_uninstall_alert);
    pt_check(uninstall_ui_run(theme, kDir, mock_uninstall_cb, &ran) && ran,
             "Uninstall Tab+Enter should run uninstall and finish on Done");

    g_alert_file = NULL;
    g_uninst_done_file = NULL;
}

/* The start-up notice names a taken hotkey once, also over a later save of the preferences. */
static void check_hotkeys_warned(void)
{
    Config disk;
    config_defaults(&g_pref.cfg);
    config_save(&g_pref.cfg);
    WCHAR first[HK_COUNT][40] = {[HK_CAPTURE] = L"F1", [HK_PIN] = L"F3"};
    pt_check(config_hotkeys_to_warn(first) && first[HK_CAPTURE][0] && first[HK_PIN][0], "New conflicts were not reported");
    WCHAR again[HK_COUNT][40] = {[HK_CAPTURE] = L"F1", [HK_PIN] = L"F3"};
    pt_check(!config_hotkeys_to_warn(again), "Known conflicts were reported again");
    g_pref.saved = g_pref.cfg;
    pt_check(pref_save_settings(), "Saving after the conflict notice failed");
    WCHAR more[HK_COUNT][40] = {[HK_CAPTURE] = L"F1", [HK_SHELF_TOGGLE] = L"Alt+F3"};
    pt_check(config_hotkeys_to_warn(more) && !more[HK_CAPTURE][0] && more[HK_SHELF_TOGGLE][0],
             "Only the new conflict should be reported");
    WCHAR back[HK_COUNT][40] = {[HK_PIN] = L"F3"};
    pt_check(!config_hotkeys_to_warn(back), "A conflict that went away and came back was reported again");
    config_load(&disk);
    hotkey_parse(L"Ctrl+F1", &disk.mod[HK_CAPTURE], &disk.vk[HK_CAPTURE]);
    config_save(&disk);
    WCHAR changed[HK_COUNT][40] = {[HK_CAPTURE] = L"Ctrl+F1"};
    pt_check(config_hotkeys_to_warn(changed) && changed[HK_CAPTURE][0], "A changed hotkey's conflict was not reported");
    config_load(&disk);
    pt_check(!lstrcmpW(disk.hk_warned, L"Ctrl+F1,F3,Alt+F3"), "The list kept a hotkey no longer in use");
}

static void run_render_mode(HINSTANCE inst)
{
    g_pref.portable = false;
    for (int theme = THEME_LIGHT; theme <= THEME_DARK; theme++) {
        check_hotkey_alert(theme, theme == THEME_LIGHT ? L"conflict-light.bmp" : L"conflict-dark.bmp");
        check_uninstall_alerts(theme, theme == THEME_LIGHT ? L"uninstall-confirm-light.bmp" : L"uninstall-confirm-dark.bmp",
                               theme == THEME_LIGHT ? L"uninstall-done-light.bmp" : L"uninstall-done-dark.bmp");
        config_defaults(&g_pref.cfg);
        g_pref.cfg.theme = theme;
        g_pref.saved = g_pref.cfg;
        HWND window = lang_dialog_create(inst, IDD_SETTINGS, NULL, pref_main_proc);
        KillTimer(window, PREF_PREPARE_TIMER);
        static const WCHAR *const names[PG_COUNT] = {
            [PG_GENERAL] = L"general", [PG_CAPTURE] = L"capture", [PG_ANNOTATION] = L"annotation",
            [PG_TOOLBAR] = L"toolbar", [PG_PIN] = L"pin", [PG_RECORD] = L"record", [PG_PICKER] = L"picker",
            [PG_OCR] = L"ocr", [PG_TRANSLATE] = L"translate", [PG_AGENT] = L"agent",
            [PG_HOTKEYS] = L"hotkeys", [PG_ABOUT] = L"about"};
        for (int page = 0; page < PG_COUNT; page++) {
            WCHAR file[64];
            pref_select_page(page);
            wsprintfW(file, L"%s-%s.bmp", names[page], theme == THEME_LIGHT ? L"light" : L"dark");
            pt_render_window(window, file);
        }
        pref_select_page(PG_CAPTURE);
        HWND cp = g_pref.page[PG_CAPTURE];
        HWND bpv = GetDlgItem(cp, PREF_BEAUTIFY_PREVIEW);
        if (bpv) {
            g_pref.cfg.beautify.enabled = true;
            g_pref.cfg.beautify.frame = BEAUTIFY_FRAME_MBP_BLACK;
            SendDlgItemMessageW(cp, PREF_BEAUTIFY_FRAME, CB_SETCURSEL, BEAUTIFY_FRAME_MBP_BLACK, 0);
            CheckDlgButton(cp, PREF_BEAUTIFY_ENABLE, BST_CHECKED);
            SCROLLINFO si;
            if (pref_scroll_info(SB_VERT, &si)) {
                RECT pr;
                GetWindowRect(bpv, &pr);
                MapWindowPoints(NULL, cp, (POINT *)&pr, 2);
                pref_scroll_to(SB_VERT, &si, MAXI(0, pr.top - pref_dip(cp, 48)));
            }
            InvalidateRect(bpv, NULL, FALSE);
            HWND bsw = GetDlgItem(cp, PREF_BEAUTIFY_SWATCH);
            if (bsw)
                InvalidateRect(bsw, NULL, FALSE);
            pt_pump();
            WCHAR bf[64];
            wsprintfW(bf, L"capture-beautify-%s.bmp", theme == THEME_LIGHT ? L"light" : L"dark");
            pt_render_window(window, bf);
            g_pref.cfg.beautify.enabled = false;
            g_pref.cfg.beautify.frame = BEAUTIFY_FRAME_NONE;
            SendDlgItemMessageW(cp, PREF_BEAUTIFY_FRAME, CB_SETCURSEL, BEAUTIFY_FRAME_NONE, 0);
            CheckDlgButton(cp, PREF_BEAUTIFY_ENABLE, BST_UNCHECKED);
        }
        const WCHAR *mode = theme == THEME_LIGHT ? L"light" : L"dark";
        WCHAR file[64];
        pref_select_page(PG_GENERAL);
        pref_show_tip(GetDlgItem(g_pref.page[PG_GENERAL], PREF_HELP + S_G_OPEN_CAPTURE_NOTE),
                      g_tr[S_G_OPEN_CAPTURE_NOTE], false);
        wsprintfW(file, L"tip-%s.bmp", mode);
        if (g_pref_tip_anchor)
            pt_render_window(g_pref_tip, file);
        pref_hide_tip();
        static WCHAR alert_name[64];
        wsprintfW(alert_name, L"alert-%s.bmp", mode);
        g_alert_file = alert_name;
        SetTimer(NULL, 0, 50, pt_render_alert);
        pref_alert(T(U_CONFIRM), true);
        static WCHAR pal_name[64];
        wsprintfW(pal_name, L"palette-%s.bmp", mode);
        g_pal_render_file = pal_name;
        SetTimer(NULL, 0, 50, pt_drive_palette);
        pref_palette_editor(&g_pref.cfg.anno_prefs);
        g_pal_render_file = NULL;
        pref_select_page(PG_ANNOTATION);
        HWND reedit_cb = GetDlgItem(g_pref.page[PG_ANNOTATION], PREF_ANNO_REEDIT);
        if (reedit_cb) {
            UiDropdownTheme dth;
            pref_dropdown_theme(reedit_cb, &dth);
            HWND dpop = ui_dropdown_create_preview(reedit_cb, &dth, 2);
            if (dpop) {
                pt_pump();
                DwmFlush();
                wsprintfW(file, L"dropdown-%s.bmp", mode);
                pt_render_window(dpop, file);
                ui_dropdown_destroy_preview(dpop);
            }
        }
        if (theme == THEME_LIGHT) {
            pref_select_page(PG_GENERAL);
            HWND font_cb = GetDlgItem(g_pref.page[PG_GENERAL], PREF_UI_FONT);
            if (font_cb) {
                UiDropdownTheme fth;
                pref_dropdown_theme(font_cb, &fth);
                HWND fpop = ui_dropdown_create_preview(font_cb, &fth, 1);
                if (fpop) {
                    pt_pump();
                    DwmFlush();
                    pt_render_window(fpop, L"dropdown-font-light.bmp");
                    ui_dropdown_destroy_preview(fpop);
                }
            }
        }
        DestroyWindow(window);
        pt_pump();
    }
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, WCHAR *cmd, int show)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    lang_choose(LG_ZH_CN);
    if (wcsstr(GetCommandLineW(), L"--preview"))
        return settings_main(inst, NULL);
    pref_helper_init(inst);
    if (wcsstr(GetCommandLineW(), L"--render")) {
        run_render_mode(inst);
        return failures ? 1 : 0;
    }
    check_hotkey_alert(THEME_LIGHT, NULL);
    lang_choose(LG_DE);
    check_hotkey_alert(THEME_DARK, NULL);
    lang_choose(LG_ZH_CN);
    check_uninstall_alerts(THEME_LIGHT, NULL, NULL);
    check_uninstall_alerts(THEME_DARK, NULL, NULL);
    lang_choose(LG_DE);
    check_uninstall_alerts(THEME_DARK, NULL, NULL);
    lang_choose(LG_JA);
    check_uninstall_alerts(THEME_LIGHT, NULL, NULL);
    lang_choose(LG_ZH_CN);
    WCHAR ini[MAX_PATH], stale[MAX_PATH];
    config_path(ini, COUNTOF(ini));
    lstrcpyW(stale, ini);
    wsprintfW(wcsrchr(stale, L'\\') + 1, L"%08lX.tmp", GetCurrentProcessId() ^ 1u);
    HANDLE leftover = CreateFileW(stale, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    pt_check(leftover != INVALID_HANDLE_VALUE, "Could not reserve a stale temporary filename");
    pt_check(config_save(&g_pref.cfg), "A stale temporary filename blocked saving");
    if (leftover != INVALID_HANDLE_VALUE) {
        CloseHandle(leftover);
        pt_check(DeleteFileW(stale), "Save displaced the stale temporary file");
    }
    check_hotkeys_warned();
    for (int variant = 0; variant < 2; variant++) {
        g_pref.portable = variant == 0;
        for (int language = 0; language < LG_COUNT; language++) {
            lang_choose(language);
            for (int theme = THEME_LIGHT; theme <= THEME_DARK; theme++) {
                config_defaults(&g_pref.cfg);
                g_pref.cfg.theme = theme;
                g_pref.saved = g_pref.cfg;
                config_save(&g_pref.cfg);
                g_pref.start_page = PG_GENERAL;
                HWND window = lang_dialog_create(inst, IDD_SETTINGS, NULL, pref_main_proc);
                pt_check(window != NULL, "Preferences dialog creation failed");
                if (!window) return 1;
                KillTimer(window, PREF_PREPARE_TIMER);
                for (int page = 0; page < PG_COUNT; page++) {
                    pref_select_page(page);
                    pt_check(g_pref.active_page == page && g_pref.page[page], "Page navigation failed");
                    for (int k = 0; k < PG_COUNT; k++)
                        if (g_pref.page[k])
                            pt_check(((GetWindowLongPtrW(g_pref.page[k], GWL_STYLE) & WS_VISIBLE) != 0) == (k == page),
                                     "Inactive page remains visible");
                    const int widths[] = {360, 620, 900};
                    for (int k = 0; k < COUNTOF(widths); k++)
                        pt_check_layout(page, pref_dip(window, widths[k]));
                }
                DestroyWindow(window);
                pt_pump();
            }
        }
    }
    lang_choose(LG_ZH_CN);
    config_defaults(&g_pref.cfg);
    g_pref.saved = g_pref.cfg;
    config_save(&g_pref.cfg);
    HWND window = lang_dialog_create(inst, IDD_SETTINGS, NULL, pref_main_proc);
    KillTimer(window, PREF_PREPARE_TIMER);
    DWORD dlg_style = (DWORD)GetWindowLongPtrW(window, GWL_STYLE);
    pt_check((dlg_style & (WS_THICKFRAME | WS_MAXIMIZEBOX)) == (WS_THICKFRAME | WS_MAXIMIZEBOX),
             "Preferences dialog missing resizable frame or maximize box");
    RECT wr0, vp0, wr1, vp1;
    GetWindowRect(window, &wr0);
    GetWindowRect(g_pref.viewport, &vp0);
    SetWindowPos(window, NULL, 0, 0, (wr0.right - wr0.left) + pref_dip(window, 140),
                 (wr0.bottom - wr0.top) + pref_dip(window, 110), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    pt_pump();
    GetWindowRect(g_pref.viewport, &vp1);
    pt_check((vp1.right - vp1.left) > (vp0.right - vp0.left) && (vp1.bottom - vp1.top) > (vp0.bottom - vp0.top),
             "Resizing preferences window did not expand the page viewport");
    SetWindowPos(window, NULL, 0, 0, wr0.right - wr0.left, wr0.bottom - wr0.top,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    pt_pump();
    GetWindowRect(g_pref.viewport, &wr1);
    pt_check(wr1.right - wr1.left == vp0.right - vp0.left, "Restoring preferences window size missed viewport reflow");
    pt_check_toolbar();
    pt_check_annotation();
    pt_check_dropdown();
    pt_check_translate(window);
    pt_check_pages(window, ini);
    DestroyWindow(window);
    pt_pump();
    char result[96];
    DWORD n;
    int length = wsprintfA(result, "%d checks, %d failures\r\n", checks, failures);
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), result, length, &n, NULL);
    return failures ? 1 : 0;
}
