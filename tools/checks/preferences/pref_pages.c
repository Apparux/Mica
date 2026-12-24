/* General, Capture, Pin, Record, Picker, Agent, Hotkeys, About, and INI rollback checks. */
#include "pref_test.h"

static void check_swatch_control(HWND sw)
{
    RECT original, box;
    GetClientRect(sw, &original);
    int flags = SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE;
    SetWindowPos(sw, NULL, 0, 0, pref_dip(sw, 420), pref_dip(sw, 64), flags);
    GetClientRect(sw, &box);
    pt_check((SendMessageW(sw, WM_GETDLGCODE, VK_RIGHT, 0) & DLGC_WANTARROWS) != 0,
             "Swatches should receive arrow keys in a dialog");
    Img pixels = {0};
    if (img_create(&pixels, box.right, box.bottom)) {
        int x = box.right * 7 / 20, y = pref_dip(sw, 20);
        SendMessageW(sw, WM_PRINTCLIENT, (WPARAM)pixels.dc, PRF_CLIENT);
        GdiFlush();
        uint32_t center = pixels.px[y * pixels.w + x] & 0xFFFFFF;
        /* Compare the top outline with all four diagonal strokes. The old
         * square fill erased the stroke precisely where it turned a corner. */
        int top = pref_dip(sw, 5) - pref_dip(sw, 4);
        uint32_t edge = pixels.px[top * pixels.w + x] & 0xFFFFFF;
        int corners = 0;
        for (int dx = -1; dx <= 1; dx += 2) {
            for (int dy = -1; dy <= 1; dy += 2) {
                for (int d = pref_dip(sw, 12); d < pref_dip(sw, 18); d++) {
                    const uint32_t *p = pixels.px + (y + d * dy) * pixels.w + x + d * dx;
                    if ((p[-1] & 0xFFFFFF) == edge || (p[0] & 0xFFFFFF) == edge || (p[1] & 0xFFFFFF) == edge) {
                        corners++;
                        break;
                    }
                }
            }
        }
        pt_check(corners == 4 && edge != pref_dib_color(g_pref_style.card), "Selection outline lost a corner");
        SendMessageW(sw, WM_KEYDOWN, VK_RIGHT, 0);
        SendMessageW(sw, WM_PRINTCLIENT, (WPARAM)pixels.dc, PRF_CLIENT);
        GdiFlush();
        pt_check((pixels.px[y * pixels.w + x] & 0xFFFFFF) == center, "Selection obscured the center of the gradient");
        img_destroy(&pixels);
    } else {
        pt_check(false, "Swatch control test surface allocation failed");
    }

    SetWindowPos(sw, NULL, 0, 0, pref_dip(sw, 300), pref_dip(sw, 128), flags);
    GetClientRect(sw, &box);
    SendMessageW(sw, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(box.right * 7 / 10, box.bottom - pref_dip(sw, 10)));
    pt_check(g_pref.cfg.beautify.preset == BEAUTIFY_BG_AURORA &&
             (SendMessageW(sw, WM_GETDLGCODE, VK_UP, 0) & DLGC_WANTARROWS),
             "Narrow swatch layout did not hit the second row caption");
    SendMessageW(sw, WM_KEYDOWN, VK_UP, 0);
    pt_check(g_pref.cfg.beautify.preset == BEAUTIFY_BG_OCEAN, "Swatch row navigation changed columns");
    SetWindowPos(sw, NULL, 0, 0, original.right, original.bottom, flags);
}

/* ---- past captures ---- */

static int g_answer; /* what the question is answered with; 0 once it was asked */

static void CALLBACK answer_alert(HWND window, UINT message, UINT_PTR id, DWORD time)
{
    KillTimer(NULL, id);
    g_pref_alert.result = g_answer;
    g_answer = 0;
    PostThreadMessageW(GetCurrentThreadId(), WM_NULL, 0, 0);
}

/* Clicks and answers the question that comes of it. False when none came. */
static bool click_answer(int id, int answer)
{
    SetActiveWindow(g_pref.dlg); /* not active since the last question closed, and being activated drops the click */
    g_answer = answer;
    SetTimer(NULL, 0, 50, answer_alert);
    pt_click(PG_CAPTURE, id);
    return !g_answer;
}

static void put_file(const WCHAR *dir, const WCHAR *name)
{
    WCHAR path[MAX_PATH];
    wsprintfW(path, L"%s\\%s", dir, name);
    CloseHandle(CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL));
}

/* Two records and a picture of the user's in <folder>\History. */
static void put_records(const WCHAR *folder)
{
    WCHAR dir[MAX_PATH];
    CreateDirectoryW(folder, NULL);
    wsprintfW(dir, L"%s\\%s", folder, HISTORY_DIR);
    CreateDirectoryW(dir, NULL);
    put_file(dir, L"01D00000000000A1.micarec");
    put_file(dir, L"01D00000000000A2.micarec");
    put_file(dir, L"mine.png");
}

static bool drop_mine(const WCHAR *folder)
{
    WCHAR path[MAX_PATH];
    wsprintfW(path, L"%s\\%s\\mine.png", folder, HISTORY_DIR);
    bool there = DeleteFileW(path);
    wsprintfW(path, L"%s\\%s", folder, HISTORY_DIR);
    RemoveDirectoryW(path);
    RemoveDirectoryW(folder);
    return there;
}

static void set_save_dir(const WCHAR *dir)
{
    HWND page = g_pref.page[PG_CAPTURE];
    SetDlgItemTextW(page, IDC_SAVE_DIR, dir);
    SendMessageW(GetDlgItem(page, IDC_SAVE_DIR), WM_KEYDOWN, VK_RETURN, 0);
}

static void check_history_setting(const WCHAR *ini)
{
    WCHAR one[MAX_PATH], two[MAX_PATH], shown[MAX_PATH], want[MAX_PATH];
    lstrcpynW(one, ini, COUNTOF(one));
    if (wcsrchr(one, L'\\'))
        *wcsrchr(one, L'\\') = 0;
    lstrcpyW(two, one);
    lstrcatW(one, L"\\keep one");
    lstrcatW(two, L"\\keep two");
    pref_select_page(PG_CAPTURE);
    HWND page = g_pref.page[PG_CAPTURE];
    put_records(one);
    CreateDirectoryW(two, NULL);
    set_save_dir(one);
    wsprintfW(want, L"%s\\%s", one, HISTORY_DIR);
    GetDlgItemTextW(page, PREF_HISTORY_DIR, shown, COUNTOF(shown));
    pt_check(!lstrcmpW(shown, want) && pt_ctrl_visible(page, PREF_HISTORY_DIR) &&
             pt_ctrl_visible(page, PREF_HISTORY_NOTE) && pt_ctrl_visible(page, IDC_HISTORY_CLEAR),
             "The folder of the past captures is not shown");

    Config disk;
    pt_check(IsDlgButtonChecked(page, IDC_HISTORY) == BST_UNCHECKED, "Past captures should default to off");
    g_answer = IDOK;
    pt_click(PG_CAPTURE, IDC_HISTORY);
    config_load(&disk);
    pt_check(disk.history && g_answer == IDOK, "Past captures switch was not saved, or asked when turned on");
    bool asked = click_answer(IDC_HISTORY, IDCANCEL);
    config_load(&disk);
    pt_check(!disk.history && asked && ov_history_count(one) == 2, "Turning off did not ask, or Cancel lost records");
    pt_check(click_answer(IDC_HISTORY_CLEAR, IDCANCEL) && ov_history_count(one) == 2, "Clear without a question, or Cancel lost records");
    pt_check(click_answer(IDC_HISTORY_CLEAR, IDOK) && !ov_history_count(one), "Clear left records");
    SetActiveWindow(g_pref.dlg);
    pt_click(PG_CAPTURE, IDC_HISTORY_CLEAR); /* none: a tip, no question that would wait for ever */
    pref_hide_tip();

    put_records(one);
    WCHAR same[MAX_PATH];
    lstrcpyW(same, one);
    CharUpperW(same);
    set_save_dir(same);
    pt_check(!lstrcmpW(g_pref.cfg.save_dir, same) && ov_history_count(one) == 2,
             "The same folder written otherwise lost records");
    set_save_dir(two);
    pt_check(!lstrcmpW(g_pref.cfg.save_dir, two) && !ov_history_count(one), "The old folder kept records");
    pt_check(drop_mine(one), "The user's own picture was deleted");

    pt_click(PG_CAPTURE, IDC_HISTORY);
    set_save_dir(L"");
    pt_click(PG_CAPTURE, IDC_DEFAULTS);
    config_load(&disk);
    pt_check(!disk.history && IsDlgButtonChecked(page, IDC_HISTORY) == BST_UNCHECKED,
             "Capture defaults did not turn past captures off");
    RemoveDirectoryW(two);
}

void pt_check_pages(HWND window, const WCHAR *ini)
{
    Config disk;
    pref_select_page(PG_ABOUT);
    pt_check(GetDlgItem(g_pref.page[PG_ABOUT], IDC_VERSION) != NULL && GetDlgItem(g_pref.page[PG_ABOUT], IDC_PROJECT) != NULL &&
             GetDlgItem(g_pref.page[PG_ABOUT], IDC_U_VERSION) != NULL && GetDlgItem(g_pref.page[PG_ABOUT], IDC_U_CHECK) != NULL &&
             GetDlgItem(g_pref.page[PG_ABOUT], IDC_U_AUTO) != NULL && GetDlgItem(g_pref.page[PG_ABOUT], IDC_U_AUTO_INSTALL) != NULL,
             "Merged About page missing version, project, or update controls");

    pref_select_page(PG_CAPTURE);
    HWND privacy_mode = GetDlgItem(g_pref.page[PG_CAPTURE], PREF_PRIVACY_MODE);
    pt_check(SendMessageW(privacy_mode, CB_GETCOUNT, 0, 0) == 2 &&
             SendMessageW(privacy_mode, CB_GETCURSEL, 0, 0) == 0, "Privacy mode should default to keywords");
    pt_choose(PG_CAPTURE, PREF_PRIVACY_MODE, 1);
    Config privacy_cfg;
    config_load(&privacy_cfg);
    pt_check(privacy_cfg.privacy_whole_line == 1, "Whole-line privacy setting was not saved");
    pt_click(PG_CAPTURE, IDC_DEFAULTS);
    config_load(&privacy_cfg);
    pt_check(!privacy_cfg.privacy_whole_line && SendMessageW(privacy_mode, CB_GETCURSEL, 0, 0) == 0,
             "Capture defaults should restore keyword privacy mode");
    HWND delay_combo = GetDlgItem(g_pref.page[PG_CAPTURE], PREF_CAPTURE_DELAY);
    pt_check(delay_combo != NULL && SendMessageW(delay_combo, CB_GETCOUNT, 0, 0) == COUNTOF(kPrefCaptureDelayPresets) &&
             SendMessageW(delay_combo, CB_GETCURSEL, 0, 0) == 2,
             "Capture delay should default to 3s");
    pt_choose(PG_CAPTURE, PREF_CAPTURE_DELAY, 4);
    Config delay_cfg;
    config_load(&delay_cfg);
    pt_check(delay_cfg.capture_delay == 10, "Capture delay setting was not saved");
    pt_click(PG_CAPTURE, IDC_DEFAULTS);
    config_load(&delay_cfg);
    pt_check(delay_cfg.capture_delay == 3 && SendMessageW(delay_combo, CB_GETCURSEL, 0, 0) == 2,
             "Capture defaults should restore 3s delay");

    pt_check(IsDlgButtonChecked(g_pref.page[PG_CAPTURE], IDC_CAPTURE_LIVE_TEXT) == BST_CHECKED,
             "Capture live text switch should default to on");
    pt_click(PG_CAPTURE, IDC_CAPTURE_LIVE_TEXT);
    Config live_cfg;
    config_load(&live_cfg);
    pt_check(!live_cfg.capture_live_text, "Capture live text switch did not persist disabled state");
    pt_click(PG_CAPTURE, IDC_DEFAULTS);
    config_load(&live_cfg);
    pt_check(live_cfg.capture_live_text &&
             IsDlgButtonChecked(g_pref.page[PG_CAPTURE], IDC_CAPTURE_LIVE_TEXT) == BST_CHECKED,
             "Capture defaults did not restore capture live text switch");

    HWND bt_pv = GetDlgItem(g_pref.page[PG_CAPTURE], PREF_BEAUTIFY_PREVIEW);
    HWND bt_frame = GetDlgItem(g_pref.page[PG_CAPTURE], PREF_BEAUTIFY_FRAME);
    HWND bt_swatch = GetDlgItem(g_pref.page[PG_CAPTURE], PREF_BEAUTIFY_SWATCH);
    HWND bt_pad = GetDlgItem(g_pref.page[PG_CAPTURE], PREF_BEAUTIFY_PAD);
    pt_check(bt_pv != NULL && bt_frame != NULL && bt_swatch != NULL && bt_pad != NULL &&
             SendMessageW(bt_frame, CB_GETCOUNT, 0, 0) == BEAUTIFY_FRAME_COUNT &&
             SendMessageW(bt_frame, CB_GETCURSEL, 0, 0) == BEAUTIFY_FRAME_NONE &&
             g_pref.cfg.beautify.preset == BEAUTIFY_BG_OCEAN &&
             SendMessageW(bt_pad, CB_GETCOUNT, 0, 0) == BEAUTIFY_PAD_COUNT &&
             SendMessageW(bt_pad, CB_GETCURSEL, 0, 0) == BEAUTIFY_PAD_COMPACT &&
             IsDlgButtonChecked(g_pref.page[PG_CAPTURE], PREF_BEAUTIFY_ENABLE) == BST_UNCHECKED &&
             IsDlgButtonChecked(g_pref.page[PG_CAPTURE], PREF_BEAUTIFY_SHADOW) == BST_CHECKED &&
             IsDlgButtonChecked(g_pref.page[PG_CAPTURE], PREF_BEAUTIFY_ROUND) == BST_CHECKED,
             "Beautify controls defaults mismatch");
    check_swatch_control(bt_swatch);
    pt_click(PG_CAPTURE, PREF_BEAUTIFY_ENABLE);
    pt_choose(PG_CAPTURE, PREF_BEAUTIFY_FRAME, BEAUTIFY_FRAME_MBP_BLACK);
    SendMessageW(bt_swatch, WM_KEYDOWN, VK_LEFT, 0);
    SendMessageW(bt_swatch, WM_KEYDOWN, VK_LEFT, 0);
    SendMessageW(bt_swatch, WM_KEYDOWN, VK_LEFT, 0);
    SendMessageW(bt_swatch, WM_KEYDOWN, VK_LEFT, 0);
    SendMessageW(bt_swatch, WM_KEYDOWN, VK_LEFT, 0);
    pt_choose(PG_CAPTURE, PREF_BEAUTIFY_PAD, BEAUTIFY_PAD_WIDE);
    pt_click(PG_CAPTURE, PREF_BEAUTIFY_SHADOW);
    pt_click(PG_CAPTURE, PREF_BEAUTIFY_ROUND);
    Config bt_cfg;
    config_load(&bt_cfg);
    pt_check(bt_cfg.beautify.enabled && bt_cfg.beautify.frame == BEAUTIFY_FRAME_MBP_BLACK &&
             bt_cfg.beautify.preset == BEAUTIFY_BG_AURORA &&
             bt_cfg.beautify.padding == BEAUTIFY_PAD_WIDE && !bt_cfg.beautify.shadow && !bt_cfg.beautify.round,
             "Beautify controls did not persist to INI");
    pt_click(PG_CAPTURE, IDC_DEFAULTS);
    config_load(&bt_cfg);
    pt_check(!bt_cfg.beautify.enabled && bt_cfg.beautify.frame == BEAUTIFY_FRAME_NONE &&
             bt_cfg.beautify.preset == BEAUTIFY_BG_OCEAN &&
             bt_cfg.beautify.padding == BEAUTIFY_PAD_COMPACT && bt_cfg.beautify.shadow && bt_cfg.beautify.round &&
             SendMessageW(bt_frame, CB_GETCURSEL, 0, 0) == BEAUTIFY_FRAME_NONE &&
             SendMessageW(bt_pad, CB_GETCURSEL, 0, 0) == BEAUTIFY_PAD_COMPACT &&
             IsDlgButtonChecked(g_pref.page[PG_CAPTURE], PREF_BEAUTIFY_ENABLE) == BST_UNCHECKED &&
             IsDlgButtonChecked(g_pref.page[PG_CAPTURE], PREF_BEAUTIFY_SHADOW) == BST_CHECKED &&
             IsDlgButtonChecked(g_pref.page[PG_CAPTURE], PREF_BEAUTIFY_ROUND) == BST_CHECKED,
             "Capture defaults did not restore beautify settings");

    pt_check_switch_latency();

    pref_select_page(PG_PIN);
    pt_check(IsDlgButtonChecked(g_pref.page[PG_PIN], IDC_PIN_FRAME) == BST_CHECKED,
             "Pin shadow and border switch should default to on");
    pt_check(IsDlgButtonChecked(g_pref.page[PG_PIN], IDC_PIN_LIVE_TEXT) == BST_CHECKED, "Live text must default to on");
    pt_click(PG_PIN, IDC_PIN_LIVE_TEXT);
    pt_click(PG_PIN, IDC_PIN_FRAME);
    Config pin_cfg;
    config_load(&pin_cfg);
    pt_check(!pin_cfg.pin_frame, "Pin shadow and border switch did not persist disabled state");
    pt_check(!pin_cfg.pin_live_text, "Live text switch did not persist disabled state");
    pt_click(PG_PIN, IDC_DEFAULTS);
    config_load(&pin_cfg);
    pt_check(pin_cfg.pin_frame && IsDlgButtonChecked(g_pref.page[PG_PIN], IDC_PIN_FRAME) == BST_CHECKED,
             "Pin defaults reset did not restore pin shadow and border switch");
    pt_check(pin_cfg.pin_live_text && IsDlgButtonChecked(g_pref.page[PG_PIN], IDC_PIN_LIVE_TEXT) == BST_CHECKED,
             "Pin defaults did not restore live text");
    config_set_pin_live_text(false);
    config_set_pin_frame(false);
    pt_click(PG_PIN, IDC_PIN_TEXT);
    config_load(&pin_cfg);
    pt_check(!pin_cfg.pin_frame, "Preferences overwrote external pin shadow and border change");
    pt_check(!pin_cfg.pin_live_text, "Preferences overwrote external live text change");
    SendMessageW(window, WM_ACTIVATE, WA_ACTIVE, 0);
    pt_check(IsDlgButtonChecked(g_pref.page[PG_PIN], IDC_PIN_FRAME) == BST_UNCHECKED,
             "Pin shadow and border switch did not refresh after pin menu change");
    pt_check(IsDlgButtonChecked(g_pref.page[PG_PIN], IDC_PIN_LIVE_TEXT) == BST_UNCHECKED,
             "Live text switch did not refresh after pin menu change");
    pt_click(PG_PIN, IDC_DEFAULTS);
    config_load(&pin_cfg);
    pt_check(pin_cfg.pin_frame && pin_cfg.pin_text && IsDlgButtonChecked(g_pref.page[PG_PIN], IDC_PIN_FRAME) == BST_CHECKED,
             "Pin defaults reset did not restore external pin shadow and border change");

    pref_select_page(PG_RECORD);
    HWND rec_cfg_page = g_pref.page[PG_RECORD];
    pt_check(SendDlgItemMessageW(rec_cfg_page, PREF_FPS, CB_GETCOUNT, 0, 0) == COUNTOF(kPrefRecFrameRates) &&
             SendDlgItemMessageW(rec_cfg_page, PREF_GIF_FPS, CB_GETCOUNT, 0, 0) == COUNTOF(kPrefGifFrameRates) &&
             IsWindowEnabled(GetDlgItem(rec_cfg_page, PREF_AUDIO)),
             "Recording page MP4/GIF FPS counts or enabled audio mismatch");
    pt_choose(PG_RECORD, PREF_FPS, 2);
    pt_choose(PG_RECORD, PREF_GIF_FPS, 0);
    pt_choose(PG_RECORD, PREF_AUDIO, REC_AUD_BOTH);
    pt_click(PG_RECORD, PREF_CURSOR);
    config_load(&disk);
    pt_check(disk.rec_fps == 60 && disk.rec_gif_fps == 10 && disk.rec_audio == REC_AUD_BOTH &&
             disk.rec_cursor == g_pref.cfg.rec_cursor,
             "Recording controls did not persist independent MP4/GIF FPS and audio to disk");

    pref_select_page(PG_GENERAL);
    pt_check(pt_ctrl_visible(g_pref.page[PG_GENERAL], IDC_INI_PATH) && pt_ctrl_visible(g_pref.page[PG_GENERAL], IDC_OPEN_INI) &&
             pt_ctrl_visible(g_pref.page[PG_GENERAL], IDC_OPEN_DIR) &&
             GetWindowLongPtrW(GetDlgItem(g_pref.page[PG_GENERAL], IDC_OPEN_DIR), GWLP_USERDATA) == LOOK_ICON,
             "General config location picker missing path well, open button, or folder icon button");
    {
        HWND font_cb = GetDlgItem(g_pref.page[PG_GENERAL], PREF_UI_FONT);
        int font_cnt = font_cb ? (int)SendMessageW(font_cb, CB_GETCOUNT, 0, 0) : 0;
        WCHAR auto_txt[128] = {0}, auto_expect[128] = {0};
        if (font_cb && font_cnt > 0)
            SendMessageW(font_cb, CB_GETLBTEXT, 0, (LPARAM)auto_txt);
        wsprintfW(auto_expect, T(G_FONT_AUTO), T(FONT));
        pt_check(font_cb != NULL && font_cnt > 1 && SendMessageW(font_cb, CB_GETCURSEL, 0, 0) == 0 &&
                 !lstrcmpW(auto_txt, auto_expect),
                 "UI font combobox missing or default label mismatch");

        int pick_idx = -1;
        for (int i = 1; i < g_pref.ui_font_count; i++) {
            bool non_ascii = false;
            for (const WCHAR *q = g_pref.ui_font_items[i]; *q; q++)
                if ((unsigned)*q > 0x7Fu) { non_ascii = true; break; }
            if (non_ascii && lstrcmpiW(g_pref.ui_font_items[i], T(FONT)) != 0) {
                pick_idx = i;
                break;
            }
        }
        if (pick_idx < 0) {
            for (int i = 1; i < g_pref.ui_font_count; i++) {
                if (lstrcmpiW(g_pref.ui_font_items[i], T(FONT)) != 0) {
                    pick_idx = i;
                    break;
                }
            }
        }
        if (pick_idx > 0) {
            uint32_t gen_before = g_ui_font_gen;
            WCHAR picked[LF_FACESIZE];
            lstrcpynW(picked, g_pref.ui_font_items[pick_idx], COUNTOF(picked));
            pt_choose(PG_GENERAL, PREF_UI_FONT, pick_idx);
            config_load(&disk);
            pt_check(!lstrcmpW(g_pref.cfg.ui_font, picked) && !lstrcmpW(disk.ui_font, picked) &&
                     !lstrcmpiW(ui_font_face(), picked) && g_ui_font_gen != gen_before,
                     "Selecting UI font did not persist UTF-8 face or live-update ui_font_face");
            lang_init(ini);
            pt_check(!lstrcmpiW(ui_font_face(), picked), "lang_init did not reload UTF-8 ui_font from INI");
            pt_check_layout(PG_GENERAL, pref_dip(window, 360));
            pt_check_layout(PG_GENERAL, pref_dip(window, 620));
        }
        Config def_anno;
        config_defaults(&def_anno);
        pt_check(def_anno.anno.number_style == NUM_STYLE_OUTLINE && def_anno.anno.text_font[0] == 0 &&
                 def_anno.ui_font[0] == 0,
                 "Default AnnoStyle.number_style should be NUM_STYLE_OUTLINE with empty default fonts");
    }

    pref_select_page(PG_CAPTURE);
    HWND save_edit = GetDlgItem(g_pref.page[PG_CAPTURE], IDC_SAVE_DIR);
    pt_check(pt_ctrl_visible(g_pref.page[PG_CAPTURE], IDC_SAVE_DIR) && pt_ctrl_visible(g_pref.page[PG_CAPTURE], IDC_SAVE_PICK) &&
             pt_ctrl_visible(g_pref.page[PG_CAPTURE], PREF_SAVE_OPEN) &&
             GetDlgItem(g_pref.page[PG_CAPTURE], PREF_SCREEN_APPLY) == NULL &&
             GetWindowLongPtrW(GetDlgItem(g_pref.page[PG_CAPTURE], PREF_SAVE_OPEN), GWLP_USERDATA) == LOOK_ICON,
             "Capture location picker missing unified controls or kept stale Apply button");
    WCHAR test_dir[MAX_PATH], quoted_dir[MAX_PATH + 8];
    lstrcpynW(test_dir, ini, COUNTOF(test_dir));
    if (wcsrchr(test_dir, L'\\'))
        *wcsrchr(test_dir, L'\\') = 0;
    wsprintfW(quoted_dir, L"  \"%s\"  ", test_dir);
    SetDlgItemTextW(g_pref.page[PG_CAPTURE], IDC_SAVE_DIR, quoted_dir);
    SendMessageW(save_edit, WM_KEYDOWN, VK_RETURN, 0);
    config_load(&disk);
    pt_check(!lstrcmpW(disk.save_dir, test_dir) && !lstrcmpW(g_pref.cfg.save_dir, test_dir),
             "Capture location picker did not normalize quoted path on Enter");
    SetDlgItemTextW(g_pref.page[PG_CAPTURE], IDC_SAVE_DIR, L"Z:\\Mica-missing-save-folder");
    SendMessageW(save_edit, WM_KEYDOWN, VK_RETURN, 0);
    pt_check(!lstrcmpW(g_pref.cfg.save_dir, test_dir) && g_pref_style.well_error == save_edit,
             "Invalid screenshot folder was accepted or did not flag error border");
    SendMessageW(save_edit, WM_KEYDOWN, VK_ESCAPE, 0);
    WCHAR restored_dir[MAX_PATH] = {0};
    GetWindowTextW(save_edit, restored_dir, COUNTOF(restored_dir));
    pt_check(!lstrcmpW(restored_dir, test_dir) && g_pref_style.well_error == NULL,
             "Esc did not revert invalid screenshot folder or clear error border");
    SetDlgItemTextW(g_pref.page[PG_CAPTURE], IDC_SAVE_DIR, L"");
    SendMessageW(save_edit, WM_KEYDOWN, VK_RETURN, 0);
    config_load(&disk);
    pt_check(!*disk.save_dir && !*g_pref.cfg.save_dir, "Clearing screenshot location did not reset to default");
    check_history_setting(ini);

    pref_select_page(PG_RECORD);
    HWND rec_page = g_pref.page[PG_RECORD];
    HWND rec_edit = GetDlgItem(rec_page, IDC_REC_DIR);
    pt_check(pt_ctrl_visible(rec_page, IDC_SAVE_LABEL) && !pt_ctrl_visible(rec_page, IDC_REC_DIR) &&
             pt_ctrl_visible(rec_page, IDC_REC_PICK) && IsWindowEnabled(GetDlgItem(rec_page, IDC_REC_PICK)) &&
             pt_ctrl_visible(rec_page, PREF_REC_OPEN) &&
             GetDlgItem(rec_page, PREF_REC_APPLY) == NULL,
             "Record location picker Follow state mismatch");
    int follow_h = g_pref.page_height[PG_RECORD];
    pt_click(PG_RECORD, PREF_CUSTOM);
    WCHAR rec_init[MAX_PATH] = {0};
    GetWindowTextW(rec_edit, rec_init, COUNTOF(rec_init));
    pt_check(g_pref.custom && pt_ctrl_visible(rec_page, IDC_REC_DIR) && !pt_ctrl_visible(rec_page, IDC_SAVE_LABEL) &&
             !lstrcmpW(rec_init, g_pref.shared_path) && g_pref.page_height[PG_RECORD] == follow_h,
             "Custom recording directory did not swap cleanly in-place without height jump");
    SetDlgItemTextW(rec_page, IDC_REC_DIR, L"Z:\\Mica-missing-test-folder");
    SendMessageW(rec_edit, WM_KEYDOWN, VK_RETURN, 0);
    pt_check(!*g_pref.cfg.rec_dir && g_pref_style.well_error == rec_edit, "Invalid recording folder was accepted");
    SetDlgItemTextW(rec_page, IDC_REC_DIR, quoted_dir);
    SendMessageW(rec_edit, WM_KEYDOWN, VK_RETURN, 0);
    config_load(&disk);
    pt_check(g_pref.custom && !lstrcmpW(disk.rec_dir, test_dir),
             "Valid quoted recording folder did not persist on Enter");
    pt_click(PG_RECORD, PREF_FOLLOW);
    pt_check(!g_pref.custom && !*g_pref.cfg.rec_dir && pt_ctrl_visible(rec_page, IDC_SAVE_LABEL) &&
             !pt_ctrl_visible(rec_page, IDC_REC_DIR) && g_pref.page_height[PG_RECORD] == follow_h,
             "Following screenshot folder did not clear recording override cleanly");

    pt_click(PG_PICKER, PREF_PICK_FMT + 60);
    config_load(&disk);
    pt_check(!disk.color_hex, "Picker RGB choice was not saved");
    config_set_rec(15, 10, 3, false, true, REC_AUD_MIC);
    pt_choose(PG_GENERAL, IDC_THEME, THEME_DARK);
    config_load(&disk);
    pt_check(disk.rec_fps == 15 && disk.rec_gif_fps == 10 && disk.rec_audio == REC_AUD_MIC,
             "Preferences overwrote recording helper changes");
    SendMessageW(window, WM_ACTIVATE, WA_ACTIVE, 0);
    pt_check(SendDlgItemMessageW(g_pref.page[PG_RECORD], PREF_FPS, CB_GETCURSEL, 0, 0) == 0 &&
             SendDlgItemMessageW(g_pref.page[PG_RECORD], PREF_GIF_FPS, CB_GETCURSEL, 0, 0) == 0,
             "Recording controls did not refresh after another helper changed the settings");
    pt_click(PG_RECORD, IDC_DEFAULTS);
    Config defaults;
    config_defaults(&defaults);
    config_load(&disk);
    pt_check(disk.rec_fps == defaults.rec_fps && disk.rec_gif_fps == defaults.rec_gif_fps &&
             disk.rec_audio == defaults.rec_audio && disk.theme == THEME_DARK,
             "Recording reset changed other pages or missed recording defaults");
    {
        WCHAR path[MAX_PATH];
        config_path(path, COUNTOF(path));
        WritePrivateProfileStringW(L"Mica", L"rec_format", L"gif", path);
        WritePrivateProfileStringW(L"Mica", L"rec_fps", L"10", path);
        WritePrivateProfileStringW(L"Mica", L"rec_gif_fps", NULL, path);
        config_load(&disk);
        pt_check(disk.rec_fps == 30 && disk.rec_gif_fps == 10,
                 "Legacy rec_fps=10 did not migrate to GIF 10 FPS with MP4 30 FPS default");
        config_save(&g_pref.cfg);
    }

    pref_select_page(PG_AGENT);
    pt_check(IsDlgButtonChecked(g_pref.page[PG_AGENT], IDC_CLI_CAPTURE) == BST_CHECKED,
             "CLI capture switch on AI Agent page should default to on");
    pt_click(PG_AGENT, IDC_CLI_CAPTURE);
    config_load(&disk);
    pt_check(!disk.cli_capture, "AI Agent CLI capture switch did not persist to INI");
    pt_click(PG_AGENT, IDC_DEFAULTS);
    config_load(&disk);
    pt_check(disk.cli_capture && IsDlgButtonChecked(g_pref.page[PG_AGENT], IDC_CLI_CAPTURE) == BST_CHECKED,
             "AI Agent defaults reset did not restore CLI capture switch");
    for (int i = 0; i < 6; i++) {
        pt_click(PG_AGENT, PREF_AG_SKILL_BASE + i);
        pt_check(IsDlgButtonChecked(g_pref.page[PG_AGENT], PREF_AG_SKILL_BASE + i) == BST_CHECKED &&
                 pref_agent_skill_installed(i), "Toggling AI Agent skill switch did not install SKILL.md");
    }
    pt_click(PG_AGENT, PREF_AG_SKILL_BASE + 2);
    pt_check(IsDlgButtonChecked(g_pref.page[PG_AGENT], PREF_AG_SKILL_BASE + 2) == BST_UNCHECKED &&
             !pref_agent_skill_installed(2), "Unchecking AI Agent skill switch did not remove SKILL.md");
    pt_click(PG_AGENT, PREF_AGENT_INSTALL_ALL);
    for (int i = 0; i < 6; i++) {
        pt_check(IsDlgButtonChecked(g_pref.page[PG_AGENT], PREF_AG_SKILL_BASE + i) == BST_CHECKED &&
                 pref_agent_skill_installed(i), "Install all did not install every Agent Skill");
        pt_click(PG_AGENT, PREF_AG_SKILL_BASE + i);
        pt_check(!pref_agent_skill_installed(i), "Agent skill cleanup toggle failed");
    }

    pref_select_page(PG_HOTKEYS);
    pt_check(GetDlgItem(g_pref.page[PG_HOTKEYS], IDC_HK_FIELD1 + HK_DELAY - 1) != NULL &&
             g_pref.cfg.mod[HK_DELAY] == MOD_ALT && g_pref.cfg.vk[HK_DELAY] == VK_F1,
             "Delayed capture hotkey control or default Alt+F1 missing");
    SCROLLINFO info;
    pt_check(pref_scroll_info(SB_VERT, &info), "Hotkeys page has no vertical scrolling");
    pref_scroll_request(SB_VERT, SB_BOTTOM);
    pt_check(g_pref.scroll[SB_VERT] > 0, "Scroll to bottom did not move the page");
    pref_select_page(PG_GENERAL);
    pt_check(g_pref.scroll[SB_VERT] == 0, "Navigation did not reset scroll position");

    HANDLE locked = CreateFileW(ini, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    pt_check(locked != INVALID_HANDLE_VALUE, "Could not lock the test INI for save-failure checks");
    ToolbarLayout locked_before = g_pref.cfg.toolbar;
    pt_tool_row_fold_toggle(GetDlgItem(g_pref.page[PG_TOOLBAR], PREF_TOOL_LIST), 6);
    pt_tool_row_fold_toggle(GetDlgItem(g_pref.page[PG_TOOLBAR], PREF_ACTION_LIST), pt_action_row(TB_ACT_REC));
    pt_click(PG_TOOLBAR, PREF_TOOL_FOLD);
    pt_tool_row_toggle(GetDlgItem(g_pref.page[PG_TOOLBAR], PREF_TOOL_LIST), 1);
    pt_tool_row_toggle(GetDlgItem(g_pref.page[PG_TOOLBAR], PREF_ACTION_LIST), pt_action_row(TB_ACT_SAVE));
    pt_pump();
    pt_check((g_pref.cfg.toolbar.enabled & (1u << T_ELLIPSE)) != 0 &&
             (g_pref.cfg.toolbar.action_enabled & (1u << TB_ACT_SAVE)) != 0 &&
             g_pref.cfg.toolbar.folded == locked_before.folded &&
             g_pref.cfg.toolbar.action_folded == locked_before.action_folded && g_pref.cfg.toolbar.fold,
             "Failed save changed the annotation toolbar");
    pt_check(IsDlgButtonChecked(g_pref.page[PG_TOOLBAR], PREF_TOOL_FOLD) == BST_CHECKED,
             "Failed save did not restore the fold toolbar switch");
    pt_choose(PG_GENERAL, IDC_THEME, THEME_LIGHT);
    pt_pump();
    pt_check(g_pref.cfg.theme == THEME_DARK && g_pref.saved.theme == THEME_DARK,
             "Failed save did not restore the last saved setting");
    pt_choose(PG_ANNOTATION, PREF_ANNO_REEDIT, ANNO_REEDIT_NEVER);
    pt_click(PG_ANNOTATION, PREF_ANNO_SAME_COLOR);
    pt_pump();
    pt_check(g_pref.cfg.anno_prefs.reedit == ANNO_REEDIT_ON && g_pref.saved.anno_prefs.reedit == ANNO_REEDIT_ON &&
             g_pref.cfg.anno_prefs.same_color && g_pref.saved.anno_prefs.same_color,
             "Failed save did not roll back annotation dropdown or checkbox");
    {
        WCHAR kept_font[LF_FACESIZE];
        lstrcpynW(kept_font, g_pref.saved.ui_font, COUNTOF(kept_font));
        pt_choose(PG_GENERAL, PREF_UI_FONT, kept_font[0] ? 0 : 1);
        pt_pump();
        pt_check(!lstrcmpW(g_pref.cfg.ui_font, kept_font) && !lstrcmpW(g_pref.saved.ui_font, kept_font),
                 "Failed save did not roll back UI font selection");
    }
    pref_set_language(LG_EN);
    pt_pump();
    pt_check(lang_choice() == LG_ZH_CN && !g_pref.reopen, "Failed language save changed the active language");
    if (locked != INVALID_HANDLE_VALUE) CloseHandle(locked);

    DWORD attributes = GetFileAttributesW(ini);
    pt_check(SetFileAttributesW(ini, attributes | FILE_ATTRIBUTE_READONLY), "Could not make the test INI read-only");
    bool previous = g_pref.cfg.open_capture;
    pt_click(PG_GENERAL, IDC_OPEN_CAPTURE);
    pt_pump();
    pt_check((IsDlgButtonChecked(g_pref.page[PG_GENERAL], IDC_OPEN_CAPTURE) == BST_CHECKED) == previous &&
             g_pref.cfg.open_capture == previous && g_pref.saved.open_capture == previous &&
             config_load(&disk) && disk.open_capture == previous,
             "Clicking a read-only switch did not roll back the control and preserve the INI");
    pt_check(SetFileAttributesW(ini, attributes), "Could not restore test INI attributes");
    pt_click(PG_GENERAL, IDC_OPEN_CAPTURE_HOTKEYS);
    config_load(&disk);
    pt_check(disk.open_capture && !disk.open_capture_hotkeys,
             "Background hotkeys sub-switch did not persist disabled state");
    lang_choose(LG_AUTO);
    pt_click(PG_GENERAL, IDC_DEFAULTS);
    config_load(&disk);
    pt_check(!disk.open_capture && disk.open_capture_hotkeys &&
             !disk.ui_font[0] && !g_pref.cfg.ui_font[0] && !lstrcmpW(ui_font_face(), T(FONT)) &&
             SendDlgItemMessageW(g_pref.page[PG_GENERAL], PREF_UI_FONT, CB_GETCURSEL, 0, 0) == 0 &&
             IsDlgButtonChecked(g_pref.page[PG_GENERAL], IDC_OPEN_CAPTURE) == BST_UNCHECKED &&
             IsDlgButtonChecked(g_pref.page[PG_GENERAL], IDC_OPEN_CAPTURE_HOTKEYS) == BST_CHECKED &&
             !IsWindowEnabled(GetDlgItem(g_pref.page[PG_GENERAL], IDC_OPEN_CAPTURE_HOTKEYS)),
             "General defaults reset did not restore open_capture, background hotkeys, and UI font");
}
