/* Isolated slow-daemon IPC and non-blocking switch latency checks. */
#include "pref_test.h"

static HANDLE daemon_ready, allow_reload;
static bool daemon_open_capture, daemon_open_capture_hotkeys_off, daemon_exit_ask_off, daemon_debug_log;
static bool daemon_anno_same_off, daemon_anno_pin_rem_on, daemon_anno_cap_rem_on, daemon_anno_clip_off;
static ToolbarLayout daemon_toolbar;

static LRESULT CALLBACK test_daemon_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_APP_PREFERENCES && wp == SETTINGS_TOOLBAR)
        return settings_read_toolbar(&daemon_toolbar, (uint64_t)lp);
    if (m == WM_APP_PREFERENCES && wp == SETTINGS_TOOLBAR_ACTIONS)
        return settings_read_toolbar_actions(&daemon_toolbar, (uint64_t)lp);
    if (m == WM_APP_PREFERENCES && wp == SETTINGS_TOOLBAR_MORE)
        return settings_read_toolbar_more(&daemon_toolbar, (uint64_t)lp);
    if (m == WM_APP_PREFERENCES && wp == SETTINGS_TOOLBAR_KEY)
        return toolbar_unpack_key(&daemon_toolbar, (uint64_t)lp);
    if (m == WM_APP_PREFERENCES && wp == IDC_OPEN_CAPTURE) {
        Config cfg;
        daemon_open_capture = lp && config_load(&cfg) && cfg.open_capture;
        return 1; /* first key registered */
    }
    if (m == WM_APP_PREFERENCES && wp == IDC_OPEN_CAPTURE_HOTKEYS) {
        Config cfg;
        daemon_open_capture_hotkeys_off = !lp && config_load(&cfg) && !cfg.open_capture_hotkeys;
        return 1;
    }
    if (m == WM_APP_PREFERENCES && wp == IDC_DEBUG_LOG) {
        Config cfg;
        daemon_debug_log = lp && config_load(&cfg) && cfg.debug_log;
        return 1;
    }
    if (m == WM_APP_PREFERENCES && wp == IDC_EXIT_ASK) {
        Config cfg;
        daemon_exit_ask_off = !lp && config_load(&cfg) && !cfg.exit_ask;
        return 1;
    }
    if (m == WM_APP_PREFERENCES && wp == PREF_ANNO_SAME_COLOR) {
        Config cfg;
        daemon_anno_same_off = !lp && config_load(&cfg) && !cfg.anno_prefs.same_color;
        return 1;
    }
    if (m == WM_APP_PREFERENCES && wp == PREF_ANNO_PIN_REMEMBER) {
        Config cfg;
        daemon_anno_pin_rem_on = lp && config_load(&cfg) && cfg.anno_prefs.pin_remember_tool;
        return 1;
    }
    if (m == WM_APP_PREFERENCES && wp == PREF_ANNO_CAP_REMEMBER) {
        Config cfg;
        daemon_anno_cap_rem_on = lp && config_load(&cfg) && cfg.anno_prefs.capture_remember_tool;
        return 1;
    }
    if (m == WM_APP_PREFERENCES && wp == PREF_ANNO_CLIP_SEL) {
        Config cfg;
        daemon_anno_clip_off = !lp && config_load(&cfg) && !cfg.anno_prefs.clip_selection;
        return 1;
    }
    return DefWindowProcW(h, m, wp, lp);
}

static DWORD WINAPI slow_daemon(void *unused)
{
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = test_daemon_proc;
    wc.hInstance = g_pref.inst;
    wc.lpszClassName = L"Mica.test.preferences";
    RegisterClassW(&wc);
    g_test_daemon = CreateWindowW(wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, g_pref.inst, NULL);
    SetEvent(daemon_ready);
    if (!g_test_daemon)
        return 1;
    WaitForSingleObject(allow_reload, 5000);
    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0)
        DispatchMessageW(&m);
    DestroyWindow(g_test_daemon);
    return 0;
}

void pt_check_switch_latency(void)
{
    daemon_toolbar = g_pref.cfg.toolbar;
    daemon_ready = CreateEventW(NULL, TRUE, FALSE, NULL);
    allow_reload = CreateEventW(NULL, TRUE, FALSE, NULL);
    HANDLE thread = CreateThread(NULL, 0, slow_daemon, NULL, 0, NULL);
    if (thread && WaitForSingleObject(daemon_ready, 5000) == WAIT_OBJECT_0 && g_test_daemon) {
        pref_select_page(PG_GENERAL);
        pt_check(!g_pref.cfg.open_capture && g_pref.cfg.open_capture_hotkeys &&
                 IsDlgButtonChecked(g_pref.page[PG_GENERAL], IDC_OPEN_CAPTURE_HOTKEYS) == BST_CHECKED &&
                 !IsWindowEnabled(GetDlgItem(g_pref.page[PG_GENERAL], IDC_OPEN_CAPTURE_HOTKEYS)),
                 "Background hotkeys sub-switch should default to on and disabled while open_capture is off");
        g_pref.state[HK_CAPTURE] = 2;
        bool visible = IsWindowVisible(g_pref.dlg);
        if (!visible)
            ShowWindow(g_pref.dlg, SW_SHOWNOACTIVATE);
        bool motion = g_pref_style.motion;
        g_pref_style.motion = false;
        double start = now_ms();
        pt_click(PG_GENERAL, IDC_OPEN_CAPTURE);
        double elapsed = now_ms() - start;
        HWND toggle = GetDlgItem(g_pref.page[PG_GENERAL], IDC_OPEN_CAPTURE);
        pt_check(g_pref_style.flip != toggle && pref_switch_position(toggle, true) == 1.0,
                 "A switch needs its final position immediately when animations are disabled");
        g_pref_style.motion = motion;
        if (!visible)
            ShowWindow(g_pref.dlg, SW_HIDE);
        pt_check(IsWindowEnabled(GetDlgItem(g_pref.page[PG_GENERAL], IDC_OPEN_CAPTURE_HOTKEYS)),
                 "Enabling open_capture did not enable background hotkeys sub-switch");
        pt_click(PG_GENERAL, IDC_OPEN_CAPTURE_HOTKEYS);
        pt_click(PG_GENERAL, IDC_DEBUG_LOG);
        pt_click(PG_CAPTURE, IDC_EXIT_ASK);
        double anno_start = now_ms();
        pt_click(PG_ANNOTATION, PREF_ANNO_SAME_COLOR);
        pt_click(PG_ANNOTATION, PREF_ANNO_PIN_REMEMBER);
        pt_click(PG_ANNOTATION, PREF_ANNO_CAP_REMEMBER);
        pt_click(PG_ANNOTATION, PREF_ANNO_CLIP_SEL);
        pt_check(now_ms() - anno_start < 1000, "Annotation switches waited for the busy daemon");
        pref_select_page(PG_TOOLBAR);
        HWND list = GetDlgItem(g_pref.page[PG_TOOLBAR], PREF_TOOL_LIST);
        HWND act_list = GetDlgItem(g_pref.page[PG_TOOLBAR], PREF_ACTION_LIST);
        double toolbar_start = now_ms();
        pt_tool_row_fold_toggle(list, 6);
        pt_tool_row_fold_toggle(act_list, TB_ACT_TRANSLATE);
        pt_tool_row_fold_toggle(act_list, TB_ACT_REC);
        pt_click(PG_TOOLBAR, PREF_TOOL_FOLD);
        pt_tool_row_drag(list, 1, 0);
        pt_tool_row_toggle(list, 0);
        pt_tool_row_drag(act_list, 1, 0);
        pt_tool_row_toggle(act_list, 0);
        pref_toollist_commit_key(act_list, NULL, TB_ACT_TRANSLATE, true, (TbKey){MOD_ALT, 'T'}, false);
        pt_check(now_ms() - toolbar_start < 1000, "Toolbar edits waited for the busy daemon");
        SetEvent(allow_reload);
        pt_check(elapsed < 1000, "Switch waited for the busy daemon");
        double deadline = now_ms() + 5000;
        while (g_pref.state[HK_CAPTURE] != 1 && now_ms() < deadline) {
            MsgWaitForMultipleObjects(0, NULL, FALSE, 50, QS_ALLINPUT);
            pt_pump();
        }
        pt_check(g_pref.state[HK_CAPTURE] == 1, "Hotkey state did not reach preferences after reload");
        char timing[80];
        int length = wsprintfA(timing, "Busy-daemon switch click: %d ms\r\n", (int)elapsed);
        DWORD written;
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), timing, length, &written, NULL);
    } else {
        pt_check(false, "Could not create the isolated daemon");
    }
    if (thread) {
        SetEvent(allow_reload);
        PostThreadMessageW(GetThreadId(thread), WM_QUIT, 0, 0);
        WaitForSingleObject(thread, INFINITE);
        CloseHandle(thread);
    }
    pt_check(daemon_toolbar.order[0] == T_ELLIPSE && daemon_toolbar.enabled == g_pref.cfg.toolbar.enabled &&
             !(daemon_toolbar.enabled & (1u << T_ELLIPSE)) &&
             daemon_toolbar.folded == g_pref.cfg.toolbar.folded && (daemon_toolbar.folded & (1u << T_MOSAIC)) &&
             daemon_toolbar.action_order[0] == TB_ACT_SAVE &&
             daemon_toolbar.action_enabled == g_pref.cfg.toolbar.action_enabled &&
             !(daemon_toolbar.action_enabled & (1u << TB_ACT_SAVE)) &&
             daemon_toolbar.action_folded == g_pref.cfg.toolbar.action_folded &&
             !(daemon_toolbar.action_folded & (1u << TB_ACT_TRANSLATE)) &&
             (daemon_toolbar.action_folded & (1u << TB_ACT_REC)) && !daemon_toolbar.fold &&
             (daemon_toolbar.action_key_custom & (1u << TB_ACT_TRANSLATE)) &&
             daemon_toolbar.action_key[TB_ACT_TRANSLATE].mod == MOD_ALT &&
             daemon_toolbar.action_key[TB_ACT_TRANSLATE].vk == 'T',
             "Daemon missed the saved toolbar or action edits");
    pt_check(daemon_open_capture, "Daemon did not read the saved switch");
    pt_check(daemon_open_capture_hotkeys_off, "Daemon did not receive open_capture_hotkeys switch off");
    pt_check(daemon_debug_log, "Daemon did not receive debug_log switch on");
    pt_check(daemon_exit_ask_off, "Daemon did not receive exit_ask switch off");
    pt_check(daemon_anno_same_off && daemon_anno_pin_rem_on && daemon_anno_cap_rem_on && daemon_anno_clip_off,
             "Daemon did not receive annotation switch notifications");
    g_test_daemon = NULL;
    pt_click(PG_GENERAL, IDC_OPEN_CAPTURE_HOTKEYS);
    pt_click(PG_GENERAL, IDC_DEBUG_LOG);
    pt_click(PG_CAPTURE, IDC_EXIT_ASK);
    pt_click(PG_ANNOTATION, IDC_DEFAULTS);
    pref_select_page(PG_TOOLBAR);
    HWND list = GetDlgItem(g_pref.page[PG_TOOLBAR], PREF_TOOL_LIST);
    HWND act_list = GetDlgItem(g_pref.page[PG_TOOLBAR], PREF_ACTION_LIST);
    pt_tool_row_toggle(list, 0);
    pt_tool_row_drag(list, 0, 1);
    pt_tool_row_toggle(act_list, 0);
    pt_tool_row_drag(act_list, 0, 1);
    pt_click(PG_TOOLBAR, PREF_TOOL_FOLD);
    pt_tool_row_fold_toggle(list, 6);
    pt_tool_row_fold_toggle(act_list, TB_ACT_TRANSLATE);
    pt_tool_row_fold_toggle(act_list, TB_ACT_REC);
    pref_toollist_commit_key(act_list, NULL, TB_ACT_TRANSLATE, false, (TbKey){0, 0}, false);
    CloseHandle(daemon_ready);
    CloseHandle(allow_reload);
}
