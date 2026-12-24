/* Preferences page population, control command dispatch, and dialog procedure. */
#include "settings/settings_internal.h"
#include "image/image.h"
#include "net/update.h"
#include "ocr/ocr.h"
#include <windowsx.h>

bool settings_set_switch(Config *cfg, int id, bool on)
{
    switch (id) {
    case IDC_TRAY: cfg->tray = on; break;
    case IDC_OPEN_CAPTURE: cfg->open_capture = on; break;
    case IDC_OPEN_CAPTURE_HOTKEYS: cfg->open_capture_hotkeys = on; break;
    case IDC_DEBUG_LOG: cfg->debug_log = on; break;
    case IDC_PIN_TOP: cfg->pin_top = on; break;
    case IDC_PIN_FRAME: cfg->pin_frame = on; break;
    case IDC_PIN_LIVE_TEXT: cfg->pin_live_text = on; break;
    case IDC_PIN_TEXT: cfg->pin_text = on; break;
    case IDC_SHELF_ENABLED: cfg->shelf_enabled = on; break;
    case IDC_SHELF_AUTO: cfg->shelf_auto_capture = on; break;
    case IDC_U_AUTO: cfg->auto_update = on; break;
    case IDC_U_AUTO_INSTALL: cfg->auto_install = on; break;
    case IDC_EXIT_ASK: cfg->exit_ask = on; break;
    case IDC_CAPTURE_LIVE_TEXT: cfg->capture_live_text = on; break;
    case IDC_CLI_CAPTURE: cfg->cli_capture = on; break;
    case IDC_HK_FULLSCREEN: cfg->block_fullscreen = on; break;
    case IDC_ALSO_SAVE: cfg->also_save = on; break;
    case IDC_HISTORY: cfg->history = on; break;
    case IDC_APP_NAME: cfg->app_name = on; break;
    case PREF_COUNTDOWN: cfg->rec_countdown = on ? 3 : 0; break;
    case PREF_CURSOR: cfg->rec_cursor = on; break;
    case PREF_CLICK_FX: cfg->rec_click_fx = on; break;
    case PREF_ANNO_SAME_COLOR: cfg->anno_prefs.same_color = on; break;
    case PREF_ANNO_CAP_REMEMBER: cfg->anno_prefs.capture_remember_tool = on; break;
    case PREF_ANNO_CLIP_SEL: cfg->anno_prefs.clip_selection = on; break;
    case PREF_BEAUTIFY_ENABLE: cfg->beautify.enabled = on; break;
    case PREF_BEAUTIFY_SHADOW: cfg->beautify.shadow = on; break;
    case PREF_BEAUTIFY_ROUND: cfg->beautify.round = on; break;
    default: return false;
    }
    return true;
}

void pref_populate_page(int i)
{
    HWND p = g_pref.page[i];
    WCHAR t[128];
    switch (i) {
    case PG_GENERAL:
        pref_add_tip(p, IDC_INI_PATH, g_pref.ini_path);
        wsprintfW(t, T(G_LANG_AUTO), lang_name(lang_system()));
        SendDlgItemMessageW(p, IDC_LANG, CB_ADDSTRING, 0, (LPARAM)t);
        for (int k = 0; k < LG_COUNT; k++)
            SendDlgItemMessageW(p, IDC_LANG, CB_ADDSTRING, 0, (LPARAM)lang_name(k));
        for (int k = 0; k <= THEME_DARK; k++)
            SendDlgItemMessageW(p, IDC_THEME, CB_ADDSTRING, 0, (LPARAM)g_tr[S_G_THEME_AUTO + k]);
        SendDlgItemMessageW(p, IDC_LANG, CB_SETCURSEL, lang_choice() + 1, 0);
        SendDlgItemMessageW(p, IDC_THEME, CB_SETCURSEL, g_pref.cfg.theme, 0);
        pref_populate_ui_font(p);
        CheckDlgButton(p, IDC_AUTOSTART, pref_autostart_on());
        CheckDlgButton(p, IDC_TRAY, g_pref.cfg.tray);
        CheckDlgButton(p, IDC_OPEN_CAPTURE, g_pref.cfg.open_capture);
        CheckDlgButton(p, IDC_OPEN_CAPTURE_HOTKEYS, g_pref.cfg.open_capture_hotkeys);
        EnableWindow(GetDlgItem(p, IDC_OPEN_CAPTURE_HOTKEYS), g_pref.cfg.open_capture);
        CheckDlgButton(p, IDC_DEBUG_LOG, g_pref.cfg.debug_log);
        break;
    case PG_CAPTURE:
        for (int k = 0; k <= DETECT_ELEMENTS; k++)
            SendDlgItemMessageW(p, IDC_DETECT, CB_ADDSTRING, 0, (LPARAM)g_tr[S_C_DETECT_CONTROLS + k]);
        SendDlgItemMessageW(p, IDC_DETECT, CB_SETCURSEL, g_pref.cfg.detect, 0);
        for (int k = 0; k < COUNTOF(kPrefCaptureDelayPresets); k++) {
            wsprintfW(t, T(C_DELAY_SEC), kPrefCaptureDelayPresets[k]);
            SendDlgItemMessageW(p, PREF_CAPTURE_DELAY, CB_ADDSTRING, 0, (LPARAM)t);
        }
        pref_show_capture_delay();
        SendDlgItemMessageW(p, PREF_PRIVACY_MODE, CB_ADDSTRING, 0, (LPARAM)T(PRIVACY_KEYWORDS));
        SendDlgItemMessageW(p, PREF_PRIVACY_MODE, CB_ADDSTRING, 0, (LPARAM)T(PRIVACY_LINE));
        SendDlgItemMessageW(p, PREF_PRIVACY_MODE, CB_SETCURSEL, g_pref.cfg.privacy_whole_line, 0);
        _Static_assert(S_C_BEAUTIFY_BG_MIST - S_C_BEAUTIFY_BG_TRANSPARENT == BEAUTIFY_BG_COUNT - 1,
                       "beautify preset strings stay in enum order");
        _Static_assert(S_C_BEAUTIFY_FRAME_MBP_SILVER - S_C_BEAUTIFY_FRAME_NONE == BEAUTIFY_FRAME_COUNT - 1,
                       "beautify frame strings stay in enum order");
        _Static_assert(S_C_BEAUTIFY_PAD_WIDE - S_C_BEAUTIFY_PAD_COMPACT == BEAUTIFY_PAD_COUNT - 1,
                       "beautify padding strings stay in enum order");
        for (int k = 0; k < BEAUTIFY_FRAME_COUNT; k++)
            SendDlgItemMessageW(p, PREF_BEAUTIFY_FRAME, CB_ADDSTRING, 0, (LPARAM)g_tr[S_C_BEAUTIFY_FRAME_NONE + k]);
        SendDlgItemMessageW(p, PREF_BEAUTIFY_FRAME, CB_SETCURSEL,
                            CLAMPI(g_pref.cfg.beautify.frame, 0, BEAUTIFY_FRAME_COUNT - 1), 0);
        SetDlgItemTextW(p, P_BEAUTIFY_PRESET_VAL,
                        g_tr[S_C_BEAUTIFY_BG_TRANSPARENT +
                             CLAMPI(g_pref.cfg.beautify.preset, 0, BEAUTIFY_BG_COUNT - 1)]);
        for (int k = 0; k < BEAUTIFY_PAD_COUNT; k++)
            SendDlgItemMessageW(p, PREF_BEAUTIFY_PAD, CB_ADDSTRING, 0, (LPARAM)g_tr[S_C_BEAUTIFY_PAD_COMPACT + k]);
        SendDlgItemMessageW(p, PREF_BEAUTIFY_PAD, CB_SETCURSEL,
                            CLAMPI(g_pref.cfg.beautify.padding, 0, BEAUTIFY_PAD_COUNT - 1), 0);
        CheckDlgButton(p, PREF_BEAUTIFY_ENABLE, g_pref.cfg.beautify.enabled);
        CheckDlgButton(p, PREF_BEAUTIFY_SHADOW, g_pref.cfg.beautify.shadow);
        CheckDlgButton(p, PREF_BEAUTIFY_ROUND, g_pref.cfg.beautify.round);
        for (int k = 0; k < 2; k++)
            SendDlgItemMessageW(p, IDC_APP_TITLE, CB_ADDSTRING, 0, (LPARAM)g_tr[S_C_APP_PROGRAM + k]);
        SendDlgItemMessageW(p, IDC_APP_TITLE, CB_SETCURSEL, g_pref.cfg.app_title, 0);
        EnableWindow(GetDlgItem(p, IDC_APP_TITLE), g_pref.cfg.app_name);
        CheckDlgButton(p, IDC_APP_NAME, g_pref.cfg.app_name);
        CheckDlgButton(p, IDC_ALSO_SAVE, g_pref.cfg.also_save);
        CheckDlgButton(p, IDC_HISTORY, g_pref.cfg.history);
        pref_add_tip(p, PREF_HISTORY_DIR, g_pref.history_path);
        CheckDlgButton(p, IDC_EXIT_ASK, g_pref.cfg.exit_ask);
        CheckDlgButton(p, IDC_CAPTURE_LIVE_TEXT, g_pref.cfg.capture_live_text);
        CheckRadioButton(p, IDC_DXGI, IDC_GDI, g_pref.cfg.gdi ? IDC_GDI : IDC_DXGI);
        pref_show_names();
        SendDlgItemMessageW(p, IDC_NAME, CB_SETCURSEL, g_pref.cfg.name, 0);
        pref_show_save_dir();
        pref_add_tip(p, IDC_DXGI, T(C_DXGI_TIP));
        pref_add_tip(p, IDC_GDI, T(C_GDI_TIP));
        break;
    case PG_ANNOTATION:
        CheckDlgButton(p, PREF_ANNO_SAME_COLOR, g_pref.cfg.anno_prefs.same_color ? BST_CHECKED : BST_UNCHECKED);
        for (int k = 0; k < ANNO_REEDIT_COUNT; k++)
            SendDlgItemMessageW(p, PREF_ANNO_REEDIT, CB_ADDSTRING, 0, (LPARAM)g_tr[S_P_ANNO_REEDIT_ON + k]);
        SendDlgItemMessageW(p, PREF_ANNO_REEDIT, CB_SETCURSEL, (WPARAM)g_pref.cfg.anno_prefs.reedit, 0);
        for (int k = 0; k < ANNO_QUICK_COUNT; k++)
            SendDlgItemMessageW(p, PREF_ANNO_QUICK_MARK, CB_ADDSTRING, 0, (LPARAM)g_tr[S_P_ANNO_QUICK_ON + k]);
        SendDlgItemMessageW(p, PREF_ANNO_QUICK_MARK, CB_SETCURSEL, (WPARAM)g_pref.cfg.anno_prefs.quick_mark, 0);
        for (int k = 0; k < ANNO_CUR_COUNT; k++)
            SendDlgItemMessageW(p, PREF_ANNO_PEN_CURSOR, CB_ADDSTRING, 0, (LPARAM)g_tr[S_P_ANNO_CUR_CROSS_DOT + k]);
        SendDlgItemMessageW(p, PREF_ANNO_PEN_CURSOR, CB_SETCURSEL, (WPARAM)g_pref.cfg.anno_prefs.pen_cursor, 0);
        CheckDlgButton(p, PREF_ANNO_CAP_REMEMBER, g_pref.cfg.anno_prefs.capture_remember_tool ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(p, PREF_ANNO_CLIP_SEL, g_pref.cfg.anno_prefs.clip_selection ? BST_CHECKED : BST_UNCHECKED);
        break;
    case PG_TOOLBAR:
        CheckDlgButton(p, PREF_TOOL_FOLD, g_pref.cfg.toolbar.fold);
        pref_refresh_toolbar_ui();
        break;
    case PG_PIN:
        CheckDlgButton(p, IDC_PIN_TOP, g_pref.cfg.pin_top);
        CheckDlgButton(p, IDC_PIN_FRAME, g_pref.cfg.pin_frame);
        CheckDlgButton(p, IDC_PIN_LIVE_TEXT, g_pref.cfg.pin_live_text);
        CheckDlgButton(p, IDC_PIN_TEXT, g_pref.cfg.pin_text);
        SendDlgItemMessageW(p, PREF_SHELF_MAX, CB_RESETCONTENT, 0, 0);
        for (int k = 0; k < COUNTOF(kPrefShelfMaxPresets); k++) {
            wsprintfW(t, L"%d", kPrefShelfMaxPresets[k]);
            SendDlgItemMessageW(p, PREF_SHELF_MAX, CB_ADDSTRING, 0, (LPARAM)t);
        }
        pref_show_shelf_options();
        break;
    case PG_RECORD:
        pref_add_tip(p, IDC_SAVE_LABEL, g_pref.shared_path);
        for (int k = 0; k < COUNTOF(kPrefRecFrameRates); k++) {
            wsprintfW(t, L"%d FPS", kPrefRecFrameRates[k]);
            SendDlgItemMessageW(p, PREF_FPS, CB_ADDSTRING, 0, (LPARAM)t);
        }
        for (int k = 0; k < COUNTOF(kPrefGifFrameRates); k++) {
            wsprintfW(t, L"%d FPS", kPrefGifFrameRates[k]);
            SendDlgItemMessageW(p, PREF_GIF_FPS, CB_ADDSTRING, 0, (LPARAM)t);
        }
        for (int k = 0; k < 4; k++)
            SendDlgItemMessageW(p, PREF_AUDIO, CB_ADDSTRING, 0, (LPARAM)g_tr[S_REC_AUD_OFF + k]);
        pref_show_record_options();
        pref_show_save_dir();
        pref_show_rec_dir();
        break;
    case PG_PICKER:
        CheckDlgButton(p, PREF_PICK_FMT, g_pref.cfg.color_hex);
        CheckDlgButton(p, PREF_PICK_FMT + 60, !g_pref.cfg.color_hex);
        break;
    case PG_HOTKEYS:
        pref_show_hotkeys();
        CheckDlgButton(p, IDC_HK_FULLSCREEN, g_pref.cfg.block_fullscreen);
        SetDlgItemTextW(p, PREF_APPS_EDIT, g_pref.cfg.block_apps);
        break;
    case PG_TRANSLATE:
        pref_tr_fill_form(p);
        break;
    case PG_OCR:
        SendDlgItemMessageW(p, IDC_O_BAR, PBM_SETRANGE, 0, MAKELPARAM(0, 100));
        pref_ocr_show();
        break;
    case PG_AGENT:
        CheckDlgButton(p, IDC_CLI_CAPTURE, g_pref.cfg.cli_capture);
        pref_agent_refresh_ui(p, false);
        pref_add_tip(p, PREF_AGENT_PATH, g_pref.agent_cli_path);
        break;
    case PG_ABOUT:
        SetDlgItemTextW(p, IDC_VERSION,
                        g_pref.portable ? L"Mica " MICA_VERSION L" portable" : L"Mica " MICA_VERSION);
        CheckDlgButton(p, IDC_U_AUTO, g_pref.cfg.auto_update ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(p, IDC_U_AUTO_INSTALL, g_pref.cfg.auto_install ? BST_CHECKED : BST_UNCHECKED);
        EnableWindow(GetDlgItem(p, IDC_U_AUTO), TRUE);
        EnableWindow(GetDlgItem(p, IDC_U_AUTO_INSTALL), g_pref.cfg.auto_update);
        EnableWindow(GetDlgItem(p, IDC_U_CHECK), TRUE);
        ShowWindow(GetDlgItem(p, IDC_U_INSTALL), SW_HIDE);
        break;
    }
}

void pref_page_command(HWND page, int id, int code, HWND ctl)
{
    WCHAR path[MAX_PATH];
    if (id >= PREF_HELP && code == BN_CLICKED) {
        int text = id - PREF_HELP;
        if (text < S_COUNT)
            pref_show_tip(ctl, g_tr[text], false);
        return;
    }
    if (code == CBN_SELCHANGE &&
        (id == PREF_FPS || id == PREF_GIF_FPS || id == PREF_AUDIO || id == PREF_SHELF_MAX || id == PREF_CAPTURE_DELAY)) {
        int value = (int)SendMessageW(ctl, CB_GETCURSEL, 0, 0);
        if (value < 0) return;
        if (id == PREF_FPS) {
            g_pref.cfg.rec_fps = kPrefRecFrameRates[CLAMPI(value, 0, COUNTOF(kPrefRecFrameRates) - 1)];
        } else if (id == PREF_GIF_FPS) {
            g_pref.cfg.rec_gif_fps = kPrefGifFrameRates[CLAMPI(value, 0, COUNTOF(kPrefGifFrameRates) - 1)];
        } else if (id == PREF_SHELF_MAX) {
            g_pref.cfg.shelf_max_items = kPrefShelfMaxPresets[CLAMPI(value, 0, COUNTOF(kPrefShelfMaxPresets) - 1)];
        } else if (id == PREF_CAPTURE_DELAY) {
            g_pref.cfg.capture_delay = kPrefCaptureDelayPresets[CLAMPI(value, 0, COUNTOF(kPrefCaptureDelayPresets) - 1)];
        } else {
            g_pref.cfg.rec_audio = value;
        }
        pref_apply();
        return;
    }
    if (id == IDC_LANG) {
        int lang = (int)SendMessageW(ctl, CB_GETCURSEL, 0, 0) - 1; /* the first entry is LG_AUTO */
        if (code != CBN_SELCHANGE || lang == lang_choice())
            return;
        if (g_pref.busy || g_pref.ocr_busy || g_pref.tr_testing) /* a worker thread is about to report to this window */
            SendMessageW(ctl, CB_SETCURSEL, (WPARAM)(lang_choice() + 1), 0);
        else
            pref_set_language(lang);
        return;
    }
    if (id == PREF_UI_FONT) {
        if (code != CBN_SELCHANGE)
            return;
        int idx = (int)SendMessageW(ctl, CB_GETCURSEL, 0, 0);
        if (idx < 0 || idx >= g_pref.ui_font_count || !g_pref.ui_font_items)
            return;
        if (CompareStringOrdinal(g_pref.cfg.ui_font, -1, g_pref.ui_font_items[idx], -1, TRUE) == CSTR_EQUAL)
            return;
        lstrcpynW(g_pref.cfg.ui_font, g_pref.ui_font_items[idx], COUNTOF(g_pref.cfg.ui_font));
        if (!pref_apply()) {
            pref_select_ui_font_combo(page);
            return;
        }
        pref_apply_ui_font_live();
        return;
    }
    if (page == g_pref.page[PG_TRANSLATE] && pref_tr_handle_command(page, id, code, ctl))
        return;
    int *choice = id == IDC_THEME ? &g_pref.cfg.theme : id == IDC_DETECT ? &g_pref.cfg.detect : id == IDC_NAME ? &g_pref.cfg.name
                 : id == IDC_APP_TITLE ? &g_pref.cfg.app_title : id == PREF_PRIVACY_MODE ? &g_pref.cfg.privacy_whole_line
                 : id == PREF_BEAUTIFY_FRAME ? &g_pref.cfg.beautify.frame
                 : id == PREF_BEAUTIFY_PAD ? &g_pref.cfg.beautify.padding
                 : id == PREF_ANNO_REEDIT ? &g_pref.cfg.anno_prefs.reedit
                 : id == PREF_ANNO_QUICK_MARK ? &g_pref.cfg.anno_prefs.quick_mark
                 : id == PREF_ANNO_PEN_CURSOR ? &g_pref.cfg.anno_prefs.pen_cursor : NULL;
    if (choice) { /* a list of a setting's values, in their order */
        int i = (int)SendMessageW(ctl, CB_GETCURSEL, 0, 0);
        if (code == CBN_SELCHANGE && i >= 0) {
            *choice = i;
            pref_apply();
            if (id == PREF_BEAUTIFY_FRAME || id == PREF_BEAUTIFY_PAD) {
                HWND pv = GetDlgItem(page, PREF_BEAUTIFY_PREVIEW);
                if (pv)
                    InvalidateRect(pv, NULL, FALSE);
            }
            if (id == IDC_THEME) {
                pref_palette();
                pref_tr_apply_theme_edits();
                RedrawWindow(g_pref.dlg, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE);
            }
        }
        return;
    }
    if (id >= IDC_HK_FIELD1 && id < IDC_HK_FIELD1 + HK_COUNT - 1) {
        int hk = id - IDC_HK_FIELD1 + 1;
        if (code == HKN_BEGIN) {
            pref_notify_daemon(SETTINGS_RELEASE_KEYS, false); /* let our own hotkeys reach the field */
        } else if (code == HKN_DONE) {
            HkField *f = (HkField *)GetWindowLongPtrW(ctl, GWLP_USERDATA);
            g_pref.cfg.mod[hk] = f->mod;
            g_pref.cfg.vk[hk] = f->vk;
            pref_apply();
        }
        return;
    }
    if (id >= IDC_HK_CLEAR1 && id <= IDC_HK_CLEAR9) {
        int hk = id - IDC_HK_CLEAR1 + 1;
        g_pref.cfg.mod[hk] = g_pref.cfg.vk[hk] = 0;
        pref_show_hotkeys();
        pref_apply();
        return;
    }
    if (code != BN_CLICKED)
        return;
    if (ctl && ((DWORD)GetWindowLongPtrW(ctl, GWL_STYLE) & BS_TYPEMASK) == BS_AUTOCHECKBOX) {
        bool on = IsDlgButtonChecked(page, id) == BST_CHECKED;
        if (pref_is_switch(ctl))
            pref_switch_feedback(ctl, on);
        if (settings_set_switch(&g_pref.cfg, id, on)) {
            if (id == IDC_OPEN_CAPTURE)
                EnableWindow(GetDlgItem(page, IDC_OPEN_CAPTURE_HOTKEYS), on);
            if (id == IDC_APP_NAME)
                EnableWindow(GetDlgItem(page, IDC_APP_TITLE), on);
            if (id == IDC_SHELF_ENABLED) {
                EnableWindow(GetDlgItem(page, IDC_SHELF_AUTO), on);
                EnableWindow(GetDlgItem(page, PREF_SHELF_MAX), on);
            }
            if (id == IDC_U_AUTO)
                EnableWindow(GetDlgItem(page, IDC_U_AUTO_INSTALL), on);
            if (id == PREF_BEAUTIFY_ENABLE || id == PREF_BEAUTIFY_SHADOW || id == PREF_BEAUTIFY_ROUND) {
                HWND pv = GetDlgItem(page, PREF_BEAUTIFY_PREVIEW);
                if (pv)
                    InvalidateRect(pv, NULL, FALSE);
            }
            if (pref_save_settings()) {
                pref_notify_daemon(id, on);
                if (id == IDC_HISTORY && !on)
                    pref_history_ask_clear();
            }
            return;
        }
    }
    if (id >= PREF_AG_SKILL_BASE && id < PREF_AG_SKILL_BASE + COUNTOF(kPrefAgentSkills)) {
        int idx = id - PREF_AG_SKILL_BASE;
        bool want = IsDlgButtonChecked(page, id) == BST_CHECKED;
        WCHAR dest[MAX_PATH * 2] = {0}, status[512];
        if (pref_agent_skill_set(idx, want, dest, COUNTOF(dest))) {
            if (want) {
                WCHAR head[MAX_PATH * 2];
                lstrcpynW(head, dest, COUNTOF(head));
                wsprintfW(status, T(AG_SKILL_INSTALLED), kPrefAgentSkills[idx].name, head);
            } else {
                wsprintfW(status, T(AG_SKILL_REMOVED), kPrefAgentSkills[idx].name);
            }
        } else {
            wsprintfW(status, T(AG_SKILL_FAILED), kPrefAgentSkills[idx].name);
            CheckDlgButton(page, id, pref_agent_skill_installed(idx) ? BST_CHECKED : BST_UNCHECKED);
        }
        SetDlgItemTextW(page, PREF_AGENT_STATUS, status);
        pref_agent_sync_summary();
        SetDlgItemTextW(page, PREF_AGENT_SKILL_SUMMARY, g_pref.agent_skill_summary);
        g_pref.page_width[PG_AGENT] = 0;
        pref_layout_pages();
        return;
    }
    switch (id) {
    case PREF_TOOL_FOLD:
        g_pref.cfg.toolbar.fold = IsDlgButtonChecked(page, PREF_TOOL_FOLD) == BST_CHECKED;
        pref_apply_toolbar();
        break;
    case PREF_ANNO_PALETTE_BTN:
        if (pref_palette_editor(&g_pref.cfg.anno_prefs))
            pref_apply();
        break;
    case PREF_AGENT_PATH_BTN: {
        bool want_add = !g_pref.agent_in_path;
        bool ok = pref_agent_path_edit(true, want_add, NULL);
        SetDlgItemTextW(page, PREF_AGENT_STATUS,
                        ok ? (want_add ? T(AG_PATH_ADDED) : T(AG_PATH_REMOVED)) : T(AG_PATH_FAILED));
        pref_agent_refresh_ui(page, true);
        break;
    }
    case PREF_AGENT_COPY_TEST:
        clip_put_text(g_pref.dlg, L"Mica.com status --json");
        pref_show_tip(ctl, T(AG_COPIED), true);
        break;
    case PREF_AGENT_COPY_NPX:
        clip_put_text(g_pref.dlg, L"npx skills add dark-hxx/Mica -g");
        pref_show_tip(ctl, T(AG_COPIED), true);
        break;
    case PREF_AGENT_INSTALL_ALL: {
        int ok_count = 0, fail_idx = -1;
        for (int i = 0; i < COUNTOF(kPrefAgentSkills); i++) {
            if (pref_agent_skill_set(i, true, NULL, 0))
                ok_count++;
            else if (fail_idx < 0)
                fail_idx = i;
        }
        WCHAR status[160];
        if (ok_count == COUNTOF(kPrefAgentSkills))
            wsprintfW(status, T(AG_ALL_DONE), ok_count);
        else
            wsprintfW(status, T(AG_SKILL_FAILED), kPrefAgentSkills[fail_idx >= 0 ? fail_idx : 0].name);
        SetDlgItemTextW(page, PREF_AGENT_STATUS, status);
        pref_agent_refresh_ui(page, true);
        break;
    }
    case PREF_RECORD_KEYS:
    case PREF_PICK_KEYS:
        pref_select_page(PG_HOTKEYS);
        SetFocus(GetDlgItem(g_pref.page[PG_HOTKEYS], IDC_HK_FIELD1 + (id == PREF_RECORD_KEYS ? HK_RECORD : HK_PICK) - 1));
        break;
    case PREF_TO_BUILTIN:
        pref_show_help(g_pref.dlg);
        break;
    case PREF_PICK_FMT:
    case PREF_PICK_FMT + 60:
        g_pref.cfg.color_hex = id == PREF_PICK_FMT;
        pref_apply();
        break;
    case PREF_FOLLOW:
    case PREF_CUSTOM:
        g_pref.custom = id == PREF_CUSTOM;
        if (!g_pref.custom) {
            g_pref.cfg.rec_dir[0] = 0;
            pref_apply();
        }
        pref_show_rec_dir();
        break;
    case PREF_SCREEN_APPLY:
    case PREF_REC_APPLY:
        pref_commit_location_dir(page, GetDlgItem(page, id == PREF_REC_APPLY ? IDC_REC_DIR : IDC_SAVE_DIR), false, true);
        break;
    case PREF_APPS_APPLY:
        GetDlgItemTextW(page, PREF_APPS_EDIT, g_pref.cfg.block_apps, COUNTOF(g_pref.cfg.block_apps));
        pref_apply();
        pref_show_tip(ctl, T(P_SAVED), true);
        break;
    case IDC_AUTOSTART: {
        bool on = IsDlgButtonChecked(page, IDC_AUTOSTART) == BST_CHECKED;
        if (!pref_autostart_set(on)) {
            pref_alert(on ? T(AUTOSTART_ADD_FAILED) : T(AUTOSTART_DEL_FAILED), false);
            CheckDlgButton(page, IDC_AUTOSTART, pref_autostart_on() ? BST_CHECKED : BST_UNCHECKED);
        }
        break;
    }
    case IDC_DXGI:
    case IDC_GDI:
        g_pref.cfg.gdi = id == IDC_GDI;
        pref_apply();
        break;
    case IDC_OPEN_INI:
        pref_ensure_ini(path);
        if (g_pref.shell_exec)
            g_pref.shell_exec(g_pref.dlg, L"open", path, NULL, NULL, SW_SHOWNORMAL);
        break;
    case IDC_OPEN_LOG:
        pref_ensure_ini(path);
        config_log_path(path, COUNTOF(path));
        if (path[0]) {
            HANDLE f = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS,
                                   FILE_ATTRIBUTE_NORMAL, NULL);
            if (f != INVALID_HANDLE_VALUE)
                CloseHandle(f);
            if (g_pref.shell_exec)
                g_pref.shell_exec(g_pref.dlg, L"open", path, NULL, NULL, SW_SHOWNORMAL);
        }
        break;
    case IDC_OPEN_DIR:
        pref_ensure_ini(path);
        pref_open_in_explorer(ctl, path, true);
        break;
    case PREF_SAVE_OPEN: {
        WCHAR dir[MAX_PATH], rec[MAX_PATH];
        pref_resolve_save_dirs(!g_pref.cfg.save_dir[0], false, dir, rec);
        pref_open_in_explorer(ctl, dir, false);
        break;
    }
    case PREF_REC_OPEN: {
        WCHAR dir[MAX_PATH], rec[MAX_PATH];
        if (g_pref.custom && g_pref.cfg.rec_dir[0])
            lstrcpynW(rec, g_pref.cfg.rec_dir, MAX_PATH);
        else
            pref_resolve_save_dirs(false, !g_pref.cfg.save_dir[0], dir, rec);
        pref_open_in_explorer(ctl, rec, false);
        break;
    }
    case IDC_PROJECT:
        if (g_pref.shell_exec)
            g_pref.shell_exec(g_pref.dlg, L"open", L"https://" UPDATE_HOST UPDATE_REPO, NULL, NULL, SW_SHOWNORMAL);
        break;
    case IDC_U_CHECK:
        pref_upd_check();
        break;
    case IDC_U_INSTALL:
        pref_upd_install();
        break;
    case IDC_O_MODEL:
        if (g_pref.ocr_busy || !g_pref.cfg.ocr_small || !ocr_small_installed())
            pref_ocr_install(true);
        else {
            g_pref.cfg.ocr_small = false;
            pref_apply();
            pref_ocr_show();
        }
        break;
    case IDC_O_SMALL_REMOVE:
        if (ocr_small_remove()) {
            g_pref.cfg.ocr_small = false;
            pref_apply();
        } else {
            SetDlgItemTextW(page, IDC_O_STATUS, T(O_WRITE_FAILED));
        }
        pref_ocr_show();
        break;
    case IDC_O_INSTALL:
        pref_ocr_install(false);
        break;
    case IDC_O_REMOVE:
        SetDlgItemTextW(page, IDC_O_STATUS, ocr_remove() ? L"" : T(O_WRITE_FAILED));
        pref_ocr_show();
        pref_notify_daemon(SETTINGS_RELOAD, false); /* its toolbar no longer has the text buttons */
        break;
    case IDC_SAVE_PICK: {
        WCHAR init[MAX_PATH], unused[MAX_PATH];
        pref_resolve_save_dirs(false, false, init, unused);
        if (pref_pick_path(g_pref.dlg, g_pref.cfg.save_dir, COUNTOF(g_pref.cfg.save_dir), false, init, T(C_SAVE_DIR))) {
            g_pref_style.well_error = NULL;
            pref_show_save_dir();
            pref_apply();
            pref_invalidate_well(GetDlgItem(page, IDC_SAVE_DIR));
        }
        break;
    }
    case IDC_HISTORY_CLEAR:
        pref_history_ask_clear();
        if (!ov_history_count(g_pref.cfg.save_dir))
            pref_show_tip(ctl, T(C_HISTORY_NONE), true);
        break;
    case IDC_REC_PICK: {
        const WCHAR *init = (g_pref.custom && g_pref.cfg.rec_dir[0]) ? g_pref.cfg.rec_dir : g_pref.shared_path;
        if (pref_pick_path(g_pref.dlg, g_pref.cfg.rec_dir, COUNTOF(g_pref.cfg.rec_dir), false, init, T(C_REC_DIR))) {
            g_pref_style.well_error = NULL;
            g_pref.custom = true;
            pref_show_rec_dir();
            pref_apply();
        }
        break;
    }
    case IDC_HELPBTN:
    case IDC_BUILTIN:
        pref_show_help(g_pref.dlg);
        break;
    case IDC_HK_APPS:
        lang_dialog_box(g_pref.inst, IDD_APPS, g_pref.dlg, pref_apps_proc);
        break;
    case IDC_DEFAULTS: {
        Config d;
        config_defaults(&d);
        if (page == g_pref.page[PG_GENERAL]) {
            g_pref.cfg.tray = d.tray;
            CheckDlgButton(page, IDC_TRAY, d.tray ? BST_CHECKED : BST_UNCHECKED);
            g_pref.cfg.open_capture = d.open_capture;
            CheckDlgButton(page, IDC_OPEN_CAPTURE, d.open_capture ? BST_CHECKED : BST_UNCHECKED);
            g_pref.cfg.open_capture_hotkeys = d.open_capture_hotkeys;
            CheckDlgButton(page, IDC_OPEN_CAPTURE_HOTKEYS, d.open_capture_hotkeys ? BST_CHECKED : BST_UNCHECKED);
            EnableWindow(GetDlgItem(page, IDC_OPEN_CAPTURE_HOTKEYS), d.open_capture);
            g_pref.cfg.debug_log = d.debug_log;
            CheckDlgButton(page, IDC_DEBUG_LOG, d.debug_log ? BST_CHECKED : BST_UNCHECKED);
            g_pref.cfg.theme = d.theme;
            SendDlgItemMessageW(page, IDC_THEME, CB_SETCURSEL, (WPARAM)d.theme, 0);
            g_pref.cfg.ui_font[0] = 0;
            pref_select_ui_font_combo(page);
            if (!g_pref.portable && (pref_autostart_on() || pref_autostart_set(true))) /* on by default */
                CheckDlgButton(page, IDC_AUTOSTART, BST_CHECKED);
            if (lang_choice() != LG_AUTO && !g_pref.busy && !g_pref.ocr_busy) { /* as for the list of languages */
                pref_set_language(LG_AUTO);
                return;
            }
        } else if (page == g_pref.page[PG_CAPTURE]) {
            g_pref.cfg.gdi = d.gdi;
            CheckRadioButton(page, IDC_DXGI, IDC_GDI, d.gdi ? IDC_GDI : IDC_DXGI);
            g_pref.cfg.detect = d.detect;
            g_pref.cfg.capture_delay = d.capture_delay;
            g_pref.cfg.privacy_whole_line = d.privacy_whole_line;
            SendDlgItemMessageW(page, PREF_PRIVACY_MODE, CB_SETCURSEL, d.privacy_whole_line, 0);
            SendDlgItemMessageW(page, IDC_DETECT, CB_SETCURSEL, (WPARAM)d.detect, 0);
            pref_show_capture_delay();
            g_pref.cfg.exit_ask = d.exit_ask;
            CheckDlgButton(page, IDC_EXIT_ASK, d.exit_ask ? BST_CHECKED : BST_UNCHECKED);
            g_pref.cfg.capture_live_text = d.capture_live_text;
            CheckDlgButton(page, IDC_CAPTURE_LIVE_TEXT, d.capture_live_text ? BST_CHECKED : BST_UNCHECKED);
            g_pref.cfg.history = d.history;
            CheckDlgButton(page, IDC_HISTORY, d.history ? BST_CHECKED : BST_UNCHECKED);
            g_pref.cfg.save_dir[0] = 0;
            pref_show_save_dir();
            g_pref.cfg.name = d.name;
            SendDlgItemMessageW(page, IDC_NAME, CB_SETCURSEL, (WPARAM)d.name, 0);
            g_pref.cfg.app_name = d.app_name;
            CheckDlgButton(page, IDC_APP_NAME, d.app_name ? BST_CHECKED : BST_UNCHECKED);
            g_pref.cfg.app_title = d.app_title;
            SendDlgItemMessageW(page, IDC_APP_TITLE, CB_SETCURSEL, (WPARAM)d.app_title, 0);
            EnableWindow(GetDlgItem(page, IDC_APP_TITLE), d.app_name);
            g_pref.cfg.also_save = d.also_save;
            CheckDlgButton(page, IDC_ALSO_SAVE, d.also_save ? BST_CHECKED : BST_UNCHECKED);
            g_pref.cfg.beautify = d.beautify;
            CheckDlgButton(page, PREF_BEAUTIFY_ENABLE, d.beautify.enabled ? BST_CHECKED : BST_UNCHECKED);
            SendDlgItemMessageW(page, PREF_BEAUTIFY_FRAME, CB_SETCURSEL, (WPARAM)d.beautify.frame, 0);
            SetDlgItemTextW(page, P_BEAUTIFY_PRESET_VAL,
                            g_tr[S_C_BEAUTIFY_BG_TRANSPARENT + d.beautify.preset]);
            SendDlgItemMessageW(page, PREF_BEAUTIFY_PAD, CB_SETCURSEL, (WPARAM)d.beautify.padding, 0);
            CheckDlgButton(page, PREF_BEAUTIFY_SHADOW, d.beautify.shadow ? BST_CHECKED : BST_UNCHECKED);
            CheckDlgButton(page, PREF_BEAUTIFY_ROUND, d.beautify.round ? BST_CHECKED : BST_UNCHECKED);
            HWND sw = GetDlgItem(page, PREF_BEAUTIFY_SWATCH);
            if (sw)
                InvalidateRect(sw, NULL, FALSE);
            HWND pv = GetDlgItem(page, PREF_BEAUTIFY_PREVIEW);
            if (pv)
                InvalidateRect(pv, NULL, FALSE);
        } else if (page == g_pref.page[PG_ANNOTATION]) {
            g_pref.cfg.anno_prefs = d.anno_prefs;
            CheckDlgButton(page, PREF_ANNO_SAME_COLOR, d.anno_prefs.same_color ? BST_CHECKED : BST_UNCHECKED);
            SendDlgItemMessageW(page, PREF_ANNO_REEDIT, CB_SETCURSEL, (WPARAM)d.anno_prefs.reedit, 0);
            SendDlgItemMessageW(page, PREF_ANNO_QUICK_MARK, CB_SETCURSEL, (WPARAM)d.anno_prefs.quick_mark, 0);
            SendDlgItemMessageW(page, PREF_ANNO_PEN_CURSOR, CB_SETCURSEL, (WPARAM)d.anno_prefs.pen_cursor, 0);
            CheckDlgButton(page, PREF_ANNO_CAP_REMEMBER, d.anno_prefs.capture_remember_tool ? BST_CHECKED : BST_UNCHECKED);
            CheckDlgButton(page, PREF_ANNO_CLIP_SEL, d.anno_prefs.clip_selection ? BST_CHECKED : BST_UNCHECKED);
        } else if (page == g_pref.page[PG_TOOLBAR]) {
            pref_toollist_cancel_all();
            g_pref.cfg.toolbar = d.toolbar;
            CheckDlgButton(page, PREF_TOOL_FOLD, d.toolbar.fold ? BST_CHECKED : BST_UNCHECKED);
            pref_refresh_toolbar_ui();
        } else if (page == g_pref.page[PG_PIN]) {
            g_pref.cfg.pin_top = d.pin_top;
            g_pref.cfg.pin_frame = d.pin_frame;
            g_pref.cfg.pin_live_text = d.pin_live_text;
            g_pref.cfg.pin_text = d.pin_text;
            g_pref.cfg.shelf_enabled = d.shelf_enabled;
            g_pref.cfg.shelf_auto_capture = d.shelf_auto_capture;
            g_pref.cfg.shelf_max_items = d.shelf_max_items;
            CheckDlgButton(page, IDC_PIN_TOP, d.pin_top);
            CheckDlgButton(page, IDC_PIN_FRAME, d.pin_frame);
            CheckDlgButton(page, IDC_PIN_LIVE_TEXT, d.pin_live_text);
            CheckDlgButton(page, IDC_PIN_TEXT, d.pin_text);
            pref_show_shelf_options();
        } else if (page == g_pref.page[PG_PICKER]) {
            g_pref.cfg.color_hex = d.color_hex;
            CheckRadioButton(page, PREF_PICK_FMT, PREF_PICK_FMT + 60,
                             d.color_hex ? PREF_PICK_FMT : PREF_PICK_FMT + 60);
        } else if (page == g_pref.page[PG_RECORD]) {
            g_pref.cfg.rec_dir[0] = 0;
            g_pref.cfg.rec_fps = d.rec_fps;
            g_pref.cfg.rec_gif_fps = d.rec_gif_fps;
            g_pref.cfg.rec_countdown = d.rec_countdown;
            g_pref.cfg.rec_cursor = d.rec_cursor;
            g_pref.cfg.rec_click_fx = d.rec_click_fx;
            g_pref.cfg.rec_audio = d.rec_audio;
            g_pref.custom = false;
            SendDlgItemMessageW(page, PREF_FPS, CB_RESETCONTENT, 0, 0);
            SendDlgItemMessageW(page, PREF_GIF_FPS, CB_RESETCONTENT, 0, 0);
            SendDlgItemMessageW(page, PREF_AUDIO, CB_RESETCONTENT, 0, 0);
            pref_populate_page(PG_RECORD);
        } else if (page == g_pref.page[PG_HOTKEYS]) {
            memcpy(g_pref.cfg.mod, d.mod, sizeof d.mod);
            memcpy(g_pref.cfg.vk, d.vk, sizeof d.vk);
            pref_show_hotkeys();
            g_pref.cfg.block_fullscreen = d.block_fullscreen;
            CheckDlgButton(page, IDC_HK_FULLSCREEN, d.block_fullscreen ? BST_CHECKED : BST_UNCHECKED);
            g_pref.cfg.block_apps[0] = 0;
            SetDlgItemTextW(page, PREF_APPS_EDIT, L"");
        } else if (page == g_pref.page[PG_AGENT]) {
            g_pref.cfg.cli_capture = d.cli_capture;
            CheckDlgButton(page, IDC_CLI_CAPTURE, d.cli_capture ? BST_CHECKED : BST_UNCHECKED);
        }
        bool saved = pref_apply();
        pref_palette();
        if (page == g_pref.page[PG_GENERAL]) {
            pref_select_ui_font_combo(page);
            if (saved) {
                ui_font_choose(g_pref.cfg.ui_font);
                pref_hide_tip();
                pref_fonts(g_pref.dlg);
                memset(g_pref.page_width, 0, sizeof g_pref.page_width);
                pref_layout_pages();
            }
        }
        pref_tr_apply_theme_edits();
        RedrawWindow(g_pref.dlg, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE);
        break;
    }
    }
}

INT_PTR CALLBACK pref_page_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_INITDIALOG:
        return FALSE;
    case WM_MEASUREITEM: {
        MEASUREITEMSTRUCT *item = (MEASUREITEMSTRUCT *)lp;
        if (item->CtlType == ODT_COMBOBOX) {
            item->itemHeight = pref_dip(h, 26);
            return TRUE;
        }
        break;
    }
    case WM_DRAWITEM: {
        const DRAWITEMSTRUCT *item = (const DRAWITEMSTRUCT *)lp;
        if (item->CtlType == ODT_BUTTON) {
            pref_paint_control(item->hwndItem, item->hDC, pref_draw_button);
            return TRUE;
        }
        if (item->CtlType == ODT_COMBOBOX) {
            if ((item->itemState & ODS_COMBOBOXEDIT) && GetDlgItem(item->hwndItem, PREF_COMBO_COVER))
                InvalidateRect(GetDlgItem(item->hwndItem, PREF_COMBO_COVER), NULL, FALSE);
            else
                pref_combo_row(item->hwndItem, item->hDC, item->rcItem, (int)item->itemID, item->itemState);
            return TRUE;
        }
        break;
    }
    case WM_ERASEBKGND:
        pref_paint_deck(h, (HDC)wp);
        SetWindowLongPtrW(h, DWLP_MSGRESULT, 1);
        return TRUE;
    case WM_CTLCOLORDLG:
        return (INT_PTR)g_pref_style.paper_brush;
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)wp, g_pref_style.ink);
        SetBkColor((HDC)wp, g_pref_style.high ? GetSysColor(COLOR_WINDOW) : g_pref_style.well);
        return (INT_PTR)g_pref_style.well_brush;
    case WM_CTLCOLORLISTBOX:
        SetTextColor((HDC)wp, g_pref_style.ink);
        SetBkColor((HDC)wp, g_pref_style.card);
        return (INT_PTR)g_pref_style.card_brush;
    case WM_CTLCOLORSTATIC: {
        int lk = (int)GetWindowLongPtrW((HWND)lp, GWLP_USERDATA);
        if (lk == LOOK_WELL_TEXT || lk == LOOK_WELL_MUTED) {
            SetTextColor((HDC)wp, lk == LOOK_WELL_MUTED ? g_pref_style.muted : g_pref_style.ink);
            SetBkColor((HDC)wp, g_pref_style.high ? GetSysColor(COLOR_WINDOW) : g_pref_style.well);
            return (INT_PTR)g_pref_style.well_brush;
        }
        bool card = pref_ground((HWND)lp) == g_pref_style.card;
        SetTextColor((HDC)wp, lk == LOOK_MUTED ? g_pref_style.muted : g_pref_style.ink);
        SetBkColor((HDC)wp, card ? g_pref_style.card : g_pref_style.paper);
        return (INT_PTR)(card ? g_pref_style.card_brush : g_pref_style.paper_brush);
    }
    case WM_LBUTTONDOWN:
        if (pref_well_click_focus(h, (POINT){GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}))
            return TRUE;
        break;
    case WM_COMMAND:
        pref_page_command(h, LOWORD(wp), HIWORD(wp), (HWND)lp);
        return TRUE;
    }
    return FALSE;
}
