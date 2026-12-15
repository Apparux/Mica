/* Annotation settings, dual palette editor, and themed dropdown checks. */
#include "pref_test.h"

const WCHAR *g_pal_render_file;
int g_pal_script_mode; /* 0 render+cancel, 1 edit+cancel, 2 full-edit+ok, 3 reset+ok */
int g_pal_driven;

void CALLBACK pt_drive_palette(HWND window, UINT message, UINT_PTR id, DWORD time)
{
    KillTimer(NULL, id);
    HWND shown = FindWindowW(PREF_PALETTE_CLASS, NULL);
    if (shown && g_pal_render_file) {
        pt_render_window(shown, g_pal_render_file);
        g_pref_pal.result = IDCANCEL;
        PostThreadMessageW(GetCurrentThreadId(), WM_NULL, 0, 0);
        return;
    }
    pt_check(shown != NULL, "Palette dialog window was not open when test timer fired");
    if (!shown) {
        g_pref_pal.result = IDCANCEL;
        PostThreadMessageW(GetCurrentThreadId(), WM_NULL, 0, 0);
        return;
    }
    g_pal_driven++;
    if (g_pal_script_mode == 1) {
        g_mock_color_ok = true;
        g_mock_color_val = 0x112233u;
        pref_pal_add_interactive(shown, 0);
        g_mock_color_val = 0x445566u;
        pref_pal_edit_swatch(shown, 0, 0);
        pref_pal_move_color(&g_pref_pal.draft, 0, 0, 2);
        pref_pal_remove_color(&g_pref_pal.draft, 1, 0);
        g_pref_pal.result = IDCANCEL;
    } else if (g_pal_script_mode == 2) {
        g_mock_color_ok = true;
        for (int k = 0; k < 4; k++) {
            g_mock_color_val = 0x102030u + (uint32_t)(k * 0x010101u);
            pref_pal_add_interactive(shown, 0);
        }
        pt_check(g_pref_pal.draft.palette_count == ANNO_PALETTE_MAX, "Palette add did not reach 12-swatch cap");
        pt_check(!pref_pal_add_color(&g_pref_pal.draft, 0, 0xABCDEFu), "Palette allowed exceeding 12 swatches");
        g_mock_color_val = 0x123456u;
        pref_pal_edit_swatch(shown, 0, 0);
        pt_check(g_pref_pal.draft.palette[0] == 0x123456u, "Palette swatch edit did not update draft");
        pt_check(pref_pal_move_color(&g_pref_pal.draft, 0, 0, 2) && g_pref_pal.draft.palette[2] == 0x123456u,
                 "Palette reorder did not move swatch cleanly");
        while (g_pref_pal.draft.marker_palette_count > ANNO_PALETTE_MIN)
            pt_check(pref_pal_remove_color(&g_pref_pal.draft, 1, g_pref_pal.draft.marker_palette_count - 1),
                     "Palette remove failed above floor");
        pt_check(g_pref_pal.draft.marker_palette_count == ANNO_PALETTE_MIN &&
                 !pref_pal_remove_color(&g_pref_pal.draft, 1, 0),
                 "Palette allowed deleting below 1-swatch minimum");
        g_pref_pal.result = IDOK;
    } else if (g_pal_script_mode == 3) {
        pref_pal_reset_draft(&g_pref_pal.draft);
        g_pref_pal.result = IDOK;
    } else {
        g_pref_pal.result = IDCANCEL;
    }
    PostThreadMessageW(GetCurrentThreadId(), WM_NULL, 0, 0);
}

void pt_check_annotation(void)
{
    pref_select_page(PG_ANNOTATION);
    HWND p = g_pref.page[PG_ANNOTATION];
    HWND cb_reedit = GetDlgItem(p, PREF_ANNO_REEDIT);
    HWND cb_quick = GetDlgItem(p, PREF_ANNO_QUICK_MARK);
    HWND cb_cur = GetDlgItem(p, PREF_ANNO_PEN_CURSOR);
    pt_check(GetDlgItem(p, PREF_ANNO_SAME_COLOR) != NULL && GetDlgItem(p, PREF_ANNO_PALETTE_BTN) != NULL &&
             cb_reedit != NULL && cb_quick != NULL && cb_cur != NULL &&
             GetDlgItem(p, PREF_ANNO_PIN_REMEMBER) != NULL && GetDlgItem(p, PREF_ANNO_CAP_REMEMBER) != NULL &&
             GetDlgItem(p, PREF_ANNO_CLIP_SEL) != NULL,
             "Annotation page missing one or more required controls");
    static const int kAnnoTips[7] = {
        S_P_ANNO_SAME_COLOR_TIP, S_P_ANNO_REEDIT_TIP, S_P_ANNO_QUICK_MARK_TIP,
        S_P_ANNO_PEN_CURSOR_TIP, S_P_ANNO_PIN_REMEMBER_TIP, S_P_ANNO_CAP_REMEMBER_TIP,
        S_P_ANNO_CLIP_SEL_TIP,
    };
    for (int i = 0; i < COUNTOF(kAnnoTips); i++) {
        HWND hb = GetDlgItem(p, PREF_HELP + kAnnoTips[i]);
        WCHAR htxt[512] = {0};
        if (hb)
            GetWindowTextW(hb, htxt, COUNTOF(htxt));
        pt_check(hb != NULL && htxt[0] != 0, "Annotation page missing ? help button or tooltip text");
    }
    {
        bool was_vis = IsWindowVisible(g_pref.dlg) != 0;
        if (!was_vis)
            ShowWindow(g_pref.dlg, SW_SHOWNOACTIVATE);
        bool same_before = IsDlgButtonChecked(p, PREF_ANNO_SAME_COLOR) == BST_CHECKED;
        HWND hb_same = GetDlgItem(p, PREF_HELP + S_P_ANNO_SAME_COLOR_TIP);
        pt_click(PG_ANNOTATION, PREF_HELP + S_P_ANNO_SAME_COLOR_TIP);
        pt_check(g_pref_tip_anchor == hb_same && (IsDlgButtonChecked(p, PREF_ANNO_SAME_COLOR) == BST_CHECKED) == same_before,
                 "Clicking same-color ? button did not show tip or toggled adjacent checkbox");
        bool clip_before = IsDlgButtonChecked(p, PREF_ANNO_CLIP_SEL) == BST_CHECKED;
        HWND hb_clip = GetDlgItem(p, PREF_HELP + S_P_ANNO_CLIP_SEL_TIP);
        pt_click(PG_ANNOTATION, PREF_HELP + S_P_ANNO_CLIP_SEL_TIP);
        pt_check(g_pref_tip_anchor == hb_clip && (IsDlgButtonChecked(p, PREF_ANNO_CLIP_SEL) == BST_CHECKED) == clip_before,
                 "Clicking clip-selection ? button did not show tip or toggled adjacent switch");
        pref_hide_tip();
        if (!was_vis)
            ShowWindow(g_pref.dlg, SW_HIDE);
    }
    pt_check(IsDlgButtonChecked(p, PREF_ANNO_SAME_COLOR) == BST_CHECKED &&
             SendMessageW(cb_reedit, CB_GETCOUNT, 0, 0) == ANNO_REEDIT_COUNT &&
             SendMessageW(cb_reedit, CB_GETCURSEL, 0, 0) == ANNO_REEDIT_ON &&
             SendMessageW(cb_quick, CB_GETCOUNT, 0, 0) == ANNO_QUICK_COUNT &&
             SendMessageW(cb_quick, CB_GETCURSEL, 0, 0) == ANNO_QUICK_ON &&
             SendMessageW(cb_cur, CB_GETCOUNT, 0, 0) == ANNO_CUR_COUNT &&
             SendMessageW(cb_cur, CB_GETCURSEL, 0, 0) == ANNO_CUR_CROSS_DOT &&
             IsDlgButtonChecked(p, PREF_ANNO_PIN_REMEMBER) == BST_UNCHECKED &&
             IsDlgButtonChecked(p, PREF_ANNO_CAP_REMEMBER) == BST_UNCHECKED &&
             IsDlgButtonChecked(p, PREF_ANNO_CLIP_SEL) == BST_CHECKED &&
             g_pref.cfg.anno_prefs.palette_count == ANNO_PALETTE_DEF &&
             g_pref.cfg.anno_prefs.marker_palette_count == ANNO_PALETTE_MARKER_DEF,
             "Annotation page defaults mismatch");

    /* Toggle all 4 switches + 3 combos and verify INI persistence. */
    pt_click(PG_ANNOTATION, PREF_ANNO_SAME_COLOR);
    pt_choose(PG_ANNOTATION, PREF_ANNO_REEDIT, ANNO_REEDIT_TEXT_ONLY);
    pt_choose(PG_ANNOTATION, PREF_ANNO_QUICK_MARK, ANNO_QUICK_OFF);
    pt_choose(PG_ANNOTATION, PREF_ANNO_PEN_CURSOR, ANNO_CUR_DOT);
    pt_click(PG_ANNOTATION, PREF_ANNO_PIN_REMEMBER);
    pt_click(PG_ANNOTATION, PREF_ANNO_CAP_REMEMBER);
    pt_click(PG_ANNOTATION, PREF_ANNO_CLIP_SEL);
    Config disk;
    config_load(&disk);
    pt_check(!disk.anno_prefs.same_color && disk.anno_prefs.reedit == ANNO_REEDIT_TEXT_ONLY &&
             disk.anno_prefs.quick_mark == ANNO_QUICK_OFF && disk.anno_prefs.pen_cursor == ANNO_CUR_DOT &&
             disk.anno_prefs.pin_remember_tool && disk.anno_prefs.capture_remember_tool &&
             !disk.anno_prefs.clip_selection,
             "Annotation switches or dropdowns did not persist to INI");

    /* Palette dialog: Cancel discards edits. */
    g_pal_render_file = NULL;
    g_pal_driven = 0;
    g_pal_script_mode = 1;
    SetTimer(NULL, 0, 20, pt_drive_palette);
    pt_click(PG_ANNOTATION, PREF_ANNO_PALETTE_BTN);
    pt_check(g_pal_driven == 1, "Palette dialog Cancel script did not execute");
    config_load(&disk);
    pt_check(g_pref.cfg.anno_prefs.palette_count == ANNO_PALETTE_DEF &&
             g_pref.cfg.anno_prefs.palette[0] == 0xEF4444u &&
             disk.anno_prefs.marker_palette_count == ANNO_PALETTE_MARKER_DEF,
             "Cancelling palette editor modified saved palettes");

    /* Palette dialog: add to 12, edit, reorder, floor to 1, OK saves to INI. */
    g_pal_driven = 0;
    g_pal_script_mode = 2;
    SetTimer(NULL, 0, 20, pt_drive_palette);
    pt_click(PG_ANNOTATION, PREF_ANNO_PALETTE_BTN);
    pt_check(g_pal_driven == 1, "Palette dialog OK script did not execute");
    config_load(&disk);
    pt_check(disk.anno_prefs.palette_count == ANNO_PALETTE_MAX &&
             disk.anno_prefs.palette[2] == 0x123456u &&
             disk.anno_prefs.marker_palette_count == ANNO_PALETTE_MIN,
             "Confirming palette editor did not persist updated palettes");

    /* Runtime AnnoStyle + WIP anno_font must survive Preferences save_settings() untouched,
     * and config_set_anno_style() must preserve anno_prefs. */
    AnnoStyle rt = disk.anno;
    rt.color_idx = -1;
    rt.custom_color = 0x778899u;
    rt.marker_color = 0x00FFAAu;
    rt.tool_color[T_PEN] = 0xAABBCCu;
    rt.tool_color_set |= 1u << T_PEN;
    rt.last_tool = T_ARROW;
    lstrcpynW(rt.text_font, L"Segoe UI", COUNTOF(rt.text_font));
    config_set_anno_style(&rt);
    config_load(&disk);
    pt_check(disk.anno_prefs.palette_count == ANNO_PALETTE_MAX && disk.anno_prefs.palette[2] == 0x123456u &&
             disk.anno.color_idx == -1 && disk.anno.custom_color == 0x778899u &&
             disk.anno.marker_color == 0x00FFAAu && (disk.anno.tool_color_set & (1u << T_PEN)) &&
             disk.anno.tool_color[T_PEN] == 0xAABBCCu && disk.anno.last_tool == T_ARROW &&
             !lstrcmpW(disk.anno.text_font, L"Segoe UI"),
             "config_set_anno_style clobbered anno_prefs or failed to persist runtime AnnoStyle fields");
    pt_click(PG_ANNOTATION, PREF_ANNO_CLIP_SEL);
    config_load(&disk);
    pt_check(disk.anno_prefs.clip_selection && disk.anno.color_idx == -1 &&
             disk.anno.marker_color == 0x00FFAAu && disk.anno.tool_color[T_PEN] == 0xAABBCCu &&
             disk.anno.last_tool == T_ARROW && !lstrcmpW(disk.anno.text_font, L"Segoe UI"),
             "Preferences save_settings clobbered runtime AnnoStyle or WIP anno_font");

    /* Palette dialog Reset restores default 8 & 6 palettes on OK. */
    g_pal_driven = 0;
    g_pal_script_mode = 3;
    SetTimer(NULL, 0, 20, pt_drive_palette);
    pt_click(PG_ANNOTATION, PREF_ANNO_PALETTE_BTN);
    pt_check(g_pal_driven == 1, "Palette dialog Reset script did not execute");
    config_load(&disk);
    pt_check(disk.anno_prefs.palette_count == ANNO_PALETTE_DEF &&
             disk.anno_prefs.marker_palette_count == ANNO_PALETTE_MARKER_DEF &&
             disk.anno_prefs.palette[0] == 0xEF4444u &&
             disk.anno_prefs.marker_palette[0] == 0xFFFF00u,
             "Palette editor Reset did not restore default palettes");

    /* Legacy INI compat: missing anno_palette + anno_color_idx=8 maps to -1; malformed hex falls back safely. */
    WCHAR path[MAX_PATH];
    config_path(path, COUNTOF(path));
    WritePrivateProfileStringW(L"Mica", L"anno_palette", NULL, path);
    WritePrivateProfileStringW(L"Mica", L"anno_marker_palette", NULL, path);
    WritePrivateProfileStringW(L"Mica", L"anno_same_color", NULL, path);
    WritePrivateProfileStringW(L"Mica", L"anno_reedit", NULL, path);
    WritePrivateProfileStringW(L"Mica", L"anno_quick_mark", NULL, path);
    WritePrivateProfileStringW(L"Mica", L"anno_pen_cursor", NULL, path);
    WritePrivateProfileStringW(L"Mica", L"anno_pin_remember_tool", NULL, path);
    WritePrivateProfileStringW(L"Mica", L"anno_capture_remember_tool", NULL, path);
    WritePrivateProfileStringW(L"Mica", L"anno_clip_selection", NULL, path);
    WritePrivateProfileStringW(L"Mica", L"anno_color_idx", L"8", path);
    config_load(&disk);
    pt_check(disk.anno_prefs.same_color && disk.anno_prefs.reedit == ANNO_REEDIT_ON &&
             disk.anno_prefs.quick_mark == ANNO_QUICK_ON && disk.anno_prefs.pen_cursor == ANNO_CUR_CROSS_DOT &&
             !disk.anno_prefs.pin_remember_tool && !disk.anno_prefs.capture_remember_tool &&
             disk.anno_prefs.clip_selection && disk.anno_prefs.palette_count == ANNO_PALETTE_DEF &&
             disk.anno.color_idx == -1,
             "Legacy INI without anno_palette did not preserve defaults or upgrade anno_color_idx=8 to -1");

    WritePrivateProfileStringW(L"Mica", L"anno_palette", L"bad,GGGGGG,12345", path);
    WritePrivateProfileStringW(L"Mica", L"anno_marker_palette", L"nope,112233,bad,#445566", path);
    WritePrivateProfileStringW(L"Mica", L"anno_color_idx", L"5", path);
    config_load(&disk);
    pt_check(disk.anno_prefs.palette_count == ANNO_PALETTE_DEF && disk.anno_prefs.palette[0] == 0xEF4444u &&
             disk.anno_prefs.marker_palette_count == 2 && disk.anno_prefs.marker_palette[0] == 0x112233u &&
             disk.anno_prefs.marker_palette[1] == 0x445566u && disk.anno.color_idx == 5,
             "Malformed palette tokens did not fall back or skip invalid entries cleanly");
    WritePrivateProfileStringW(L"Mica", L"anno_palette", L"112233,445566", path);
    WritePrivateProfileStringW(L"Mica", L"anno_color_idx", L"5", path);
    config_load(&disk);
    pt_check(disk.anno_prefs.palette_count == 2 && disk.anno.color_idx == -1,
             "Out-of-range anno_color_idx against shorter custom palette did not clamp to -1");

    /* Restore clean INI state and verify PG_ANNOTATION Defaults isolation. */
    pt_choose(PG_GENERAL, IDC_THEME, THEME_DARK);
    pt_choose(PG_ANNOTATION, PREF_ANNO_REEDIT, ANNO_REEDIT_NEVER);
    pt_click(PG_ANNOTATION, PREF_ANNO_PIN_REMEMBER);
    pt_click(PG_ANNOTATION, IDC_DEFAULTS);
    config_load(&disk);
    pt_check(disk.anno_prefs.same_color && disk.anno_prefs.reedit == ANNO_REEDIT_ON &&
             disk.anno_prefs.quick_mark == ANNO_QUICK_ON && disk.anno_prefs.pen_cursor == ANNO_CUR_CROSS_DOT &&
             !disk.anno_prefs.pin_remember_tool && !disk.anno_prefs.capture_remember_tool &&
             disk.anno_prefs.clip_selection && disk.anno_prefs.palette_count == ANNO_PALETTE_DEF &&
             disk.anno_prefs.marker_palette_count == ANNO_PALETTE_MARKER_DEF &&
             disk.theme == THEME_DARK &&
             SendMessageW(cb_reedit, CB_GETCURSEL, 0, 0) == ANNO_REEDIT_ON &&
             IsDlgButtonChecked(p, PREF_ANNO_PIN_REMEMBER) == BST_UNCHECKED,
             "Annotation defaults reset missed fields or modified another page");
    pt_choose(PG_GENERAL, IDC_THEME, THEME_AUTO);
}

static HWND dd_test_cb;
static int dd_script_mode; /* 1 down+down+enter, 2 down+esc, 3 wheel+esc */
static int dd_driven;

static void CALLBACK drive_dropdown(HWND window, UINT message, UINT_PTR id, DWORD time)
{
    KillTimer(NULL, id);
    bool open = dd_test_cb && SendMessageW(dd_test_cb, CB_GETDROPPEDSTATE, 0, 0) != 0;
    pt_check(open, "Dropdown popup was not open when test timer fired");
    if (!open) {
        ui_dropdown_close();
        return;
    }
    dd_driven++;
    if (dd_script_mode == 1) {
        PostMessageW(dd_test_cb, WM_KEYDOWN, VK_DOWN, 0);
        PostMessageW(dd_test_cb, WM_KEYDOWN, VK_DOWN, 0);
        PostMessageW(dd_test_cb, WM_KEYDOWN, VK_RETURN, 0);
    } else if (dd_script_mode == 2) {
        PostMessageW(dd_test_cb, WM_KEYDOWN, VK_DOWN, 0);
        PostMessageW(dd_test_cb, WM_KEYDOWN, VK_ESCAPE, 0);
    } else if (dd_script_mode == 3) {
        PostMessageW(dd_test_cb, WM_MOUSEWHEEL, MAKEWPARAM(0, -WHEEL_DELTA), 0);
        PostMessageW(dd_test_cb, WM_KEYDOWN, VK_ESCAPE, 0);
    }
}

void pt_check_dropdown(void)
{
    pref_select_page(PG_ANNOTATION);
    HWND cb = GetDlgItem(g_pref.page[PG_ANNOTATION], PREF_ANNO_REEDIT);
    pt_check(cb != NULL && !SendMessageW(cb, CB_GETDROPPEDSTATE, 0, 0) && !ui_dropdown_is_open(cb),
             "Dropdown reported open before opening");
    UiDropdownTheme th;
    pref_dropdown_theme(cb, &th);
    pt_check(th.sep_after == -1, "Non-font dropdown unexpectedly configured a separator");

    HWND pop = ui_dropdown_create_preview(cb, &th, 2);
    pt_check(pop != NULL && SendMessageW(cb, CB_GETDROPPEDSTATE, 0, 0) != 0 && ui_dropdown_is_open(cb),
             "Dropdown preview did not open or report CB_GETDROPPEDSTATE");
    if (pop) {
        RECT crc, prc;
        GetWindowRect(cb, &crc);
        GetWindowRect(pop, &prc);
        MONITORINFO mi = {sizeof mi};
        GetMonitorInfoW(MonitorFromRect(&crc, MONITOR_DEFAULTTONEAREST), &mi);
        int pw = prc.right - prc.left, ph = prc.bottom - prc.top;
        int expect_h = ANNO_REEDIT_COUNT * pref_dip(cb, 30) + 2 * pref_dip(cb, 5);
        pt_check(pw >= (crc.right - crc.left) && pw <= pref_dip(cb, 360) && ph == expect_h,
                 "Dropdown preview width or height did not match DPI layout metrics");
        pt_check(prc.left >= mi.rcWork.left && prc.right <= mi.rcWork.right &&
                 prc.top >= mi.rcWork.top && prc.bottom <= mi.rcWork.bottom,
                 "Dropdown preview was not clamped inside monitor work area");
        ui_dropdown_destroy_preview(pop);
    }
    pt_check(!SendMessageW(cb, CB_GETDROPPEDSTATE, 0, 0) && !ui_dropdown_is_open(cb),
             "Destroying dropdown preview did not clear open state");

    dd_test_cb = cb;
    dd_driven = 0;
    dd_script_mode = 1;
    SetTimer(NULL, 0, 20, drive_dropdown);
    SendMessageW(cb, CB_SHOWDROPDOWN, TRUE, 0);
    Config disk;
    config_load(&disk);
    pt_check(dd_driven == 1 && !SendMessageW(cb, CB_GETDROPPEDSTATE, 0, 0) &&
             SendMessageW(cb, CB_GETCURSEL, 0, 0) == ANNO_REEDIT_NEVER &&
             disk.anno_prefs.reedit == ANNO_REEDIT_NEVER,
             "Modal dropdown Enter commit did not update selection or persist CBN_SELCHANGE");

    dd_driven = 0;
    dd_script_mode = 2;
    SetTimer(NULL, 0, 20, drive_dropdown);
    SendMessageW(cb, CB_SHOWDROPDOWN, TRUE, 0);
    config_load(&disk);
    pt_check(dd_driven == 1 && !SendMessageW(cb, CB_GETDROPPEDSTATE, 0, 0) &&
             SendMessageW(cb, CB_GETCURSEL, 0, 0) == ANNO_REEDIT_NEVER &&
             disk.anno_prefs.reedit == ANNO_REEDIT_NEVER,
             "Modal dropdown Escape cancel modified selection");
    pt_choose(PG_ANNOTATION, PREF_ANNO_REEDIT, ANNO_REEDIT_ON);

    pref_select_page(PG_GENERAL);
    HWND fcb = GetDlgItem(g_pref.page[PG_GENERAL], PREF_UI_FONT);
    int fcnt = fcb ? (int)SendMessageW(fcb, CB_GETCOUNT, 0, 0) : 0;
    pt_check(fcb != NULL && fcnt > 1, "UI font dropdown missing for separator/scroll test");
    if (fcb && fcnt > 1) {
        UiDropdownTheme fth;
        pref_dropdown_theme(fcb, &fth);
        bool expect_sep = g_pref.ui_font_rec_end > 0 && g_pref.ui_font_rec_end < fcnt - 1;
        pt_check(fth.sep_after == (g_pref.ui_font_rec_end > 0 ? g_pref.ui_font_rec_end : -1),
                 "UI font dropdown did not propagate recommended separator index");
        HWND fpop = ui_dropdown_create_preview(fcb, &fth, 1);
        pt_check(fpop != NULL && SendMessageW(fcb, CB_GETDROPPEDSTATE, 0, 0) != 0,
                 "UI font dropdown preview failed to open");
        if (fpop) {
            RECT fcrc, fprc;
            GetWindowRect(fcb, &fcrc);
            GetWindowRect(fpop, &fprc);
            MONITORINFO mi = {sizeof mi};
            GetMonitorInfoW(MonitorFromRect(&fcrc, MONITOR_DEFAULTTONEAREST), &mi);
            int fph = fprc.bottom - fprc.top;
            int vis_rows = fcnt < 10 ? fcnt : 10;
            int want_h = vis_rows * pref_dip(fcb, 30) + (expect_sep ? pref_dip(fcb, 9) : 0) + 2 * pref_dip(fcb, 5);
            int work_h = mi.rcWork.bottom - mi.rcWork.top;
            int avail_b = mi.rcWork.bottom - (fcrc.bottom + pref_dip(fcb, 4));
            int avail_a = (fcrc.top - pref_dip(fcb, 4)) - mi.rcWork.top;
            int avail = MAXI(avail_b, avail_a);
            int expect_h = MINI(MINI(want_h, MAXI(pref_dip(fcb, 30) + 2 * pref_dip(fcb, 5), avail)), work_h);
            pt_check(fph == expect_h &&
                     fprc.left >= mi.rcWork.left && fprc.right <= mi.rcWork.right &&
                     fprc.top >= mi.rcWork.top && fprc.bottom <= mi.rcWork.bottom,
                     "UI font dropdown height cap, separator height, or work-area clamp mismatch");
            SendMessageW(fpop, WM_MOUSEWHEEL, MAKEWPARAM(0, -WHEEL_DELTA), 0);
            SendMessageW(fpop, WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA), 0);
            ui_dropdown_destroy_preview(fpop);
        }
        dd_test_cb = fcb;
        dd_driven = 0;
        dd_script_mode = 3;
        SetTimer(NULL, 0, 20, drive_dropdown);
        SendMessageW(fcb, CB_SHOWDROPDOWN, TRUE, 0);
        pt_check(dd_driven == 1 && !SendMessageW(fcb, CB_GETDROPPEDSTATE, 0, 0),
                 "Scrollable UI font modal dropdown wheel+Escape did not complete cleanly");
    }
    dd_test_cb = NULL;
}
