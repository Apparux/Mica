/* Preferences page composition for all twelve sidebar tabs. */
#include "settings/settings_layout_internal.h"
#include "ocr/ocr.h"

int pref_compose_page(int which, int width, bool create)
{
    HWND p = g_pref.page[which];
    int pad = pref_dip(p, width < pref_dip(p, 400) ? 16 : 28);
    Flow flow = {0}, *f = &flow;
    f->page = p;
    f->which = which;
    f->left = f->x = pad;
    f->width = f->w = MAXI(1, MINI(width - 2 * pad, pref_dip(p, 720)));
    f->y = pref_dip(p, 20);
    f->create = create;
    f->measure_dc = GetDC(p);
    memset(&g_pref_deck[which], 0, sizeof g_pref_deck[which]);
    int top_btn = which == PG_HOTKEYS ? PREF_TO_BUILTIN : (which == PG_TOOLBAR || which == PG_AGENT) ? IDC_DEFAULTS : 0;
    const WCHAR *top_label = which == PG_HOTKEYS ? T(P_BUILTIN)
                           : (which == PG_TOOLBAR || which == PG_AGENT) ? T(DEFAULTS)
                                                                        : NULL;
    int jump = top_btn && f->width >= pref_dip(p, 360) ? MINI(pref_flow_action_width(f, top_label), f->width / 2) : 0;
    int title_width = jump ? f->width - jump - pref_dip(p, 12) : f->width;
    const WCHAR *page_title = (which == PG_TRANSLATE && g_pref.tr_modal) ? T(TR_SERVICES_LABEL) : g_tr[kPrefTabLabels[which]];
    int lines = pref_flow_measured(f, page_title, title_width, g_pref_style.title);
    pref_flow_widget(f, PREF_TITLE, ROW_TITLE, page_title, f->left, f->y, title_width, lines + 2);
    int top_bh = jump ? pref_flow_button_height(f, top_label, jump) : 0;
    if (jump)
        pref_flow_widget(f, top_btn, ROW_ACTION, top_label, f->left + f->width - jump, f->y + (lines - top_bh) / 2, jump,
                         top_bh);
    f->y += MAXI(lines, top_bh) + pref_dip(p, 14);
    if (top_btn && !jump) {
        int a = pref_flow_action_width(f, top_label), bh = pref_flow_button_height(f, top_label, a);
        pref_flow_widget(f, top_btn, ROW_ACTION, top_label, f->left, f->y, a, bh);
        f->y += bh + pref_dip(p, 14);
    }
    switch (which) {
    case PG_GENERAL:
        pref_flow_head(f, T(P_INTERFACE));
        pref_flow_card_open(f);
        pref_flow_line_pair_text(f, IDC_LANG_LABEL, T(G_LANG), IDC_LANG, ROW_COMBO);
        pref_flow_line_pair_text(f, IDC_THEME_LABEL, T(G_THEME), IDC_THEME, ROW_COMBO);
        pref_flow_line_pair_text(f, P_FONT_LABEL, T(G_FONT), PREF_UI_FONT, ROW_COMBO);
        pref_flow_card_close(f);
        pref_flow_head(f, T(G_STARTUP_GROUP));
        pref_flow_card_open(f);
        pref_flow_line_switch(f, IDC_TRAY, T(G_TRAY), S_G_TRAY_HIDDEN);
        pref_flow_line_switch(f, IDC_AUTOSTART, T(G_AUTOSTART), 0);
        pref_flow_line_switch(f, IDC_OPEN_CAPTURE, T(G_OPEN_CAPTURE), S_G_OPEN_CAPTURE_NOTE);
        pref_flow_line_switch(f, IDC_OPEN_CAPTURE_HOTKEYS, T(G_OPEN_CAPTURE_HOTKEYS), S_G_OPEN_CAPTURE_HOTKEYS_NOTE);
        pref_flow_card_close(f);
        pref_flow_head(f, T(G_INI_GROUP));
        pref_flow_card_open(f);
        pref_flow_line_location(f, &(PrefLocation){
            .field_id = IDC_INI_PATH, .icon = IC_FILE, .editable = false, .text = g_pref.ini_path,
            .primary_id = IDC_OPEN_INI, .primary_label = T(G_OPEN_INI), .open_id = IDC_OPEN_DIR,
        });
        pref_flow_line_switch(f, IDC_DEBUG_LOG, T(G_DEBUG_LOG), S_G_DEBUG_LOG_NOTE);
        pref_flow_line_link(f, IDC_OPEN_LOG, T(G_OPEN_LOG));
        pref_flow_card_close(f);
        break;
    case PG_CAPTURE:
        pref_flow_head(f, T(C_SAVE_DIR));
        pref_flow_card_open(f);
        pref_flow_line_location(f, &(PrefLocation){
            .field_id = IDC_SAVE_DIR, .icon = IC_FOLDER_CLOSED, .editable = true,
            .primary_id = IDC_SAVE_PICK, .primary_label = T(C_CHANGE), .open_id = PREF_SAVE_OPEN,
        });
        pref_flow_line_switch(f, IDC_ALSO_SAVE, T(C_ALSO_SAVE), 0);
        pref_flow_card_close(f);
        pref_flow_head(f, T(C_FILES_GROUP));
        pref_flow_card_open(f);
        pref_flow_line_pair_text(f, IDC_NAME_LABEL, T(C_NAME), IDC_NAME, ROW_COMBO);
        pref_flow_line_pair(f, IDC_APP_NAME, ROW_CHECK, T(C_APP_NAME), IDC_APP_TITLE, ROW_COMBO, NULL);
        pref_flow_card_close(f);
        pref_flow_head(f, T(C_HISTORY_HEAD));
        pref_flow_card_open(f);
        pref_flow_line_switch(f, IDC_HISTORY, T(C_HISTORY), S_C_HISTORY_TIP);
        pref_flow_line_location(f, &(PrefLocation){
            .field_id = PREF_HISTORY_DIR, .icon = IC_FOLDER_CLOSED, .editable = false, .text = g_pref.history_path,
        });
        pref_flow_line_row_action(f, PREF_HISTORY_NOTE, T(C_HISTORY_NOTE), LOOK_MUTED, IDC_HISTORY_CLEAR,
                                  T(C_HISTORY_CLEAR), LOOK_PLAIN);
        pref_flow_card_close(f);
        pref_flow_head(f, T(TAB_CAPTURE));
        pref_flow_card_open(f);
        pref_flow_line_switch(f, IDC_EXIT_ASK, T(C_EXIT_ASK), 0);
        pref_flow_line_switch(f, IDC_CAPTURE_LIVE_TEXT, T(C_CAPTURE_LIVE_TEXT), S_C_CAPTURE_LIVE_TEXT_TIP);
        pref_flow_line_pair_text(f, IDC_DETECT_LABEL, T(C_DETECT), IDC_DETECT, ROW_COMBO);
        pref_flow_line_pair_text(f, P_CAPTURE_DELAY_LABEL, T(C_DELAY), PREF_CAPTURE_DELAY, ROW_COMBO);
        pref_flow_card_close(f);
        pref_flow_head(f, T(PRIVACY_CAPTURE));
        pref_flow_card_open(f);
        pref_flow_line_pair_text(f, P_PRIVACY_LABEL, T(PRIVACY_BODY), PREF_PRIVACY_MODE, ROW_COMBO);
        pref_flow_card_close(f);
        pref_flow_head(f, T(C_BEAUTIFY_HEAD));
        pref_flow_card_open(f);
        int by = pref_flow_row(f), bh = pref_dip(p, 176);
        pref_flow_widget(f, PREF_BEAUTIFY_PREVIEW, ROW_BEAUTIFY_PREVIEW, NULL, f->x, by + pref_dip(p, 12), f->w, bh);
        f->y += bh + pref_dip(p, 22);
        pref_flow_line_switch(f, PREF_BEAUTIFY_ENABLE, T(C_BEAUTIFY_ENABLE), 0);
        pref_flow_line_pair_text(f, P_BEAUTIFY_FRAME_LABEL, T(C_BEAUTIFY_FRAME), PREF_BEAUTIFY_FRAME, ROW_COMBO);
        int sy = pref_flow_row(f);
        int lbl_w = MAXI(1, f->w * 52 / 100);
        int lbl_h = pref_flow_measured(f, T(C_BEAUTIFY_PRESET), lbl_w, g_pref_style.body);
        pref_flow_widget(f, P_BEAUTIFY_PRESET_LABEL, ROW_TEXT, T(C_BEAUTIFY_PRESET),
                         f->x, sy + pref_dip(p, 10), lbl_w, lbl_h + 2);
        HWND pval = pref_flow_widget(f, P_BEAUTIFY_PRESET_VAL, ROW_TEXT,
                                     g_tr[S_C_BEAUTIFY_BG_TRANSPARENT +
                                          CLAMPI(g_pref.cfg.beautify.preset, 0, BEAUTIFY_BG_COUNT - 1)],
                                     f->x + lbl_w, sy + pref_dip(p, 10), f->w - lbl_w, lbl_h + 2);
        if (pval) {
            SetWindowLongPtrW(pval, GWL_STYLE,
                              (GetWindowLongPtrW(pval, GWL_STYLE) & ~SS_TYPEMASK) | SS_RIGHT);
            pref_look(pval, LOOK_MUTED);
        }
        int sw_y = sy + pref_dip(p, 14) + lbl_h + pref_dip(p, 4);
        int sw_h = pref_swatch_rows(p, f->w) * pref_dip(p, 64);
        pref_flow_widget(f, PREF_BEAUTIFY_SWATCH, ROW_BEAUTIFY_SWATCH, NULL, f->x, sw_y, f->w, sw_h);
        f->y = sw_y + sw_h + pref_dip(p, 6);
        pref_flow_line_pair_text(f, P_BEAUTIFY_PAD_LABEL, T(C_BEAUTIFY_PAD), PREF_BEAUTIFY_PAD, ROW_COMBO);
        pref_flow_line_switch(f, PREF_BEAUTIFY_SHADOW, T(C_BEAUTIFY_SHADOW), 0);
        pref_flow_line_switch(f, PREF_BEAUTIFY_ROUND, T(C_BEAUTIFY_ROUND), 0);
        pref_flow_card_close(f);
        pref_flow_head(f, T(C_MODE));
        pref_flow_card_open(f);
        pref_flow_line_radio(f, IDC_DXGI, T(C_DXGI));
        pref_flow_line_radio(f, IDC_GDI, T(C_GDI));
        pref_flow_card_close(f);
        break;
    case PG_ANNOTATION:
        pref_flow_card_open(f);
        pref_flow_line_check_action(f, PREF_ANNO_SAME_COLOR, T(P_ANNO_SAME_COLOR), PREF_ANNO_PALETTE_BTN,
                                    T(P_ANNO_EDIT_PALETTE), S_P_ANNO_SAME_COLOR_TIP);
        pref_flow_line_pair_text_help(f, P_ANNO_REEDIT_LABEL, T(P_ANNO_REEDIT), PREF_ANNO_REEDIT, ROW_COMBO,
                                      S_P_ANNO_REEDIT_TIP);
        pref_flow_line_pair_text_help(f, P_ANNO_QUICK_LABEL, T(P_ANNO_QUICK_MARK), PREF_ANNO_QUICK_MARK, ROW_COMBO,
                                      S_P_ANNO_QUICK_MARK_TIP);
        pref_flow_line_pair_text_help(f, P_ANNO_CURSOR_LABEL, T(P_ANNO_PEN_CURSOR), PREF_ANNO_PEN_CURSOR, ROW_COMBO,
                                      S_P_ANNO_PEN_CURSOR_TIP);
        pref_flow_card_close(f);
        pref_flow_card_open(f);
        pref_flow_line_switch(f, PREF_ANNO_CAP_REMEMBER, T(P_ANNO_CAP_REMEMBER), S_P_ANNO_CAP_REMEMBER_TIP);
        pref_flow_line_switch(f, PREF_ANNO_CLIP_SEL, T(P_ANNO_CLIP_SEL), S_P_ANNO_CLIP_SEL_TIP);
        pref_flow_card_close(f);
        break;
    case PG_TOOLBAR: {
        pref_flow_head_help(f, T(P_TOOL_PREVIEW), S_P_TOOLBAR_HINT);
        pref_flow_card_open(f);
        int py = pref_flow_row(f), ph = pref_dip(p, 98);
        pref_flow_widget(f, PREF_TOOL_PREVIEW, ROW_TOOL_PREVIEW, NULL, f->x, py + pref_dip(p, 10), f->w, ph);
        f->y += ph + pref_dip(p, 18);
        pref_flow_line_switch(f, PREF_TOOL_FOLD, T(P_TOOL_FOLD), 0);
        pref_flow_card_close(f);

        pref_flow_card_open(f);
        int ty = pref_flow_row(f), th = pref_dip(p, 40);
        pref_flow_widget(f, PREF_TOOL_TABS, ROW_TOOL_TABS, NULL, f->x, ty, f->w, th);
        f->y += th;
        int list_y = f->y, list_rows = f->rows, list_lines = g_pref_deck[which].lines, rh = pref_toollist_row_height(p);
        if (g_pref.toolbar_tab == 0) {
            pref_flow_line_tool_list(f, PREF_TOOL_LIST, T_LAST);
            HWND other = pref_flow_widget(f, PREF_ACTION_LIST, ROW_TOOL_LIST, NULL, f->x, list_y + 1, f->w,
                                          TB_ACT_COUNT * rh);
            HWND active = GetDlgItem(p, PREF_TOOL_LIST);
            if (active) ShowWindow(active, SW_SHOW);
            if (other) ShowWindow(other, SW_HIDE);
        } else {
            HWND other = pref_flow_widget(f, PREF_TOOL_LIST, ROW_TOOL_LIST, NULL, f->x, list_y + 1, f->w, T_LAST * rh);
            f->y = list_y;
            f->rows = list_rows;
            g_pref_deck[which].lines = list_lines;
            pref_flow_line_tool_list(f, PREF_ACTION_LIST, TB_ACT_COUNT);
            HWND active = GetDlgItem(p, PREF_ACTION_LIST);
            if (active) ShowWindow(active, SW_SHOW);
            if (other) ShowWindow(other, SW_HIDE);
        }
        pref_flow_card_close(f);
        break;
    }
    case PG_PIN:
        pref_flow_card_open(f);
        pref_flow_line_switch(f, IDC_PIN_TOP, T(G_PIN_TOP), 0);
        pref_flow_line_switch(f, IDC_PIN_FRAME, T(G_PIN_FRAME), 0);
        pref_flow_line_switch(f, IDC_PIN_TEXT, T(G_PIN_TEXT), 0);
        pref_flow_line_switch(f, IDC_PIN_LIVE_TEXT, T(G_PIN_LIVE_TEXT), 0);
        pref_flow_card_close(f);
        pref_flow_head(f, T(P_SHELF_HEAD));
        pref_flow_card_open(f);
        pref_flow_line_switch(f, IDC_SHELF_ENABLED, T(G_SHELF_ENABLED), 0);
        pref_flow_line_switch(f, IDC_SHELF_AUTO, T(G_SHELF_AUTO), 0);
        pref_flow_line_pair_text(f, P_SHELF_MAX_LABEL, T(G_SHELF_MAX), PREF_SHELF_MAX, ROW_COMBO);
        pref_flow_card_close(f);
        break;
    case PG_RECORD: {
        pref_flow_head(f, T(C_REC_DIR));
        pref_flow_card_open(f);
        pref_flow_line_radio(f, PREF_FOLLOW, T(P_FOLLOW));
        pref_flow_line_radio(f, PREF_CUSTOM, T(P_CUSTOM));
        pref_flow_line_location(f, &(PrefLocation){
            .field_id = g_pref.custom ? IDC_REC_DIR : IDC_SAVE_LABEL,
            .alt_id = g_pref.custom ? IDC_SAVE_LABEL : IDC_REC_DIR,
            .icon = IC_FOLDER_CLOSED, .editable = g_pref.custom, .text = g_pref.shared_path,
            .primary_id = IDC_REC_PICK, .primary_label = T(C_CHANGE), .open_id = PREF_REC_OPEN,
        });
        pref_flow_card_close(f);
        pref_flow_head(f, L"MP4 (H.264)");
        pref_flow_card_open(f);
        pref_flow_line_pair_text(f, P_FPS_LABEL, T(P_FPS), PREF_FPS, ROW_COMBO);
        pref_flow_line_pair_text(f, P_QUALITY_LABEL, T(P_AUDIO), PREF_AUDIO, ROW_COMBO);
        pref_flow_card_close(f);
        pref_flow_head(f, L"GIF");
        pref_flow_card_open(f);
        pref_flow_line_pair_text(f, P_GIF_FPS_LABEL, T(P_FPS), PREF_GIF_FPS, ROW_COMBO);
        pref_flow_card_close(f);
        pref_flow_head(f, T(TAB_GENERAL));
        pref_flow_card_open(f);
        pref_flow_line_switch(f, PREF_COUNTDOWN, T(REC_COUNTDOWN), 0);
        pref_flow_line_switch(f, PREF_CURSOR, T(REC_CURSOR), 0);
        pref_flow_line_switch(f, PREF_CLICK_FX, T(REC_CLICK_FX), 0);
        pref_flow_card_close(f);
        pref_flow_card_open(f);
        pref_flow_line_link(f, PREF_RECORD_KEYS, T(P_RECORD_KEYS));
        pref_flow_card_close(f);
        break;
    }
    case PG_PICKER:
        pref_flow_head_help(f, T(P_FORMAT), S_P_PICK_HINT);
        pref_flow_card_open(f);
        pref_flow_line_radio(f, PREF_PICK_FMT, L"HEX   #3A4651");
        pref_flow_line_radio(f, PREF_PICK_FMT + 60, L"RGB   58, 70, 81");
        pref_flow_card_close(f);
        pref_flow_card_open(f);
        pref_flow_line_link(f, PREF_PICK_KEYS, T(P_PICK_KEYS));
        pref_flow_card_close(f);
        break;
    case PG_HOTKEYS:
        pref_flow_head_help(f, T(P_GLOBAL), S_H_HINT);
        pref_flow_card_open(f);
        for (int i = 1; i < HK_COUNT; i++)
            pref_flow_line_pair_text(f, P_GLOBAL_LABEL + i, g_tr[kPrefGlobalLabels[i]], IDC_HK_FIELD1 + i - 1, ROW_KEY);
        pref_flow_line_switch(f, IDC_HK_FULLSCREEN, T(H_FULLSCREEN), 0);
        pref_flow_card_close(f);
        pref_flow_head_help(f, T(H_APPS), S_P_APPS_HINT);
        pref_flow_card_open(f);
        pref_flow_line_input_apply(f, PREF_APPS_EDIT, PREF_APPS_APPLY);
        pref_flow_card_close(f);
        break;
    case PG_TRANSLATE: {
        static const int tr_all_ids[] = {
            PREF_TR_LBL_NAME, TR_NAME, PREF_TR_LBL_TYPE, PREF_TR_TYPE_VAL, PREF_TR_LBL_URL, TR_URL, PREF_TR_URL_RO,
            PREF_TR_ENDPOINT, PREF_TR_LBL_MODEL, TR_MODEL, PREF_TR_LBL_AUTH, TR_AUTH, PREF_TR_LBL_HEADER, TR_HEADER,
            PREF_TR_LBL_KEY, TR_KEY, PREF_TR_KEY_STATE, TR_CLEAR_KEY, PREF_TR_LBL_TIMEOUT, TR_TIMEOUT,
            PREF_TR_ADV_TOGGLE, PREF_TR_OPT_HINT, TR_OPTIONS, PREF_TR_NOTICE,
            TR_SAVE, TR_DEFAULT, TR_DUPLICATE, TR_DELETE,
            PREF_TR_LBL_SRC, PREF_TR_SRC, PREF_TR_LBL_DST, PREF_TR_DST, PREF_TR_KEYS,
        };
        for (int i = 0; i < COUNTOF(tr_all_ids); i++) {
            HWND c = GetDlgItem(p, tr_all_ids[i]);
            if (c)
                ShowWindow(c, SW_HIDE);
        }

        pref_flow_head(f, T(TR_SERVICES_LABEL));
        pref_flow_card_open(f);
        {
            int ly = pref_flow_row(f), lh = MAXI(1, g_pref.tr_list_count) * pref_dip(p, 50);
            HWND l = pref_flow_widget(f, PREF_TR_LIST, ROW_TR_LIST, NULL, f->x, ly, f->w, lh);
            if (l)
                ShowWindow(l, SW_SHOW);
            f->y += lh;
            const int add_ids[] = {PREF_TR_ADD_CHAT, PREF_TR_ADD_HTTP};
            const WCHAR *add_lbls[] = {T(TR_ADD_CHAT), T(TR_ADD_PROVIDER)};
            pref_flow_line_buttons_row(f, add_ids, add_lbls, NULL, 2, 0, NULL);
        }
        pref_flow_card_close(f);

        pref_flow_head(f, T(TR_CONFIG_HEAD));
        pref_flow_card_open(f);
        if (g_pref.tr_cur.type == TR_GOOGLE || g_pref.tr_cur.id == TR_INDEX_ID) {
            pref_flow_line_kv_text(f, PREF_TR_LBL_TYPE, T(TR_TYPE), PREF_TR_TYPE_VAL, g_pref.tr_cur.name, LOOK_MUTED);
            pref_flow_line_kv_text(f, PREF_TR_LBL_URL, T(TR_URL), PREF_TR_URL_RO, g_pref.tr_cur.url, LOOK_MUTED);
            {
                int y = pref_flow_row(f), nh = pref_flow_measured(f, T(TR_SERVICE_NOTICE), f->w, g_pref_style.body);
                int h = MAXI(pref_dip(p, 36), nh + pref_dip(p, 16));
                HWND nt = pref_flow_text_at(f, PREF_TR_NOTICE, ROW_TEXT, T(TR_SERVICE_NOTICE), f->x, f->w, y, h, nh);
                pref_look(nt, LOOK_MUTED);
                if (nt) {
                    SetWindowTextW(nt, T(TR_SERVICE_NOTICE));
                    ShowWindow(nt, SW_SHOW);
                }
                f->y += h;
            }
            const int ids[] = {TR_DEFAULT, TR_TEST};
            const WCHAR *lbls[] = {T(TR_DEFAULT), g_pref.tr_testing ? T(TR_CANCEL) : T(TR_TEST_LABEL)};
            const int looks[] = {LOOK_PRIMARY, LOOK_PLAIN};
            pref_flow_line_buttons_row(f, ids, lbls, looks, 2, 0, NULL);
        } else if (g_pref.tr_cur.type == TR_OFFLINE) {
            pref_flow_line_kv_text(f, PREF_TR_LBL_TYPE, T(TR_TYPE), PREF_TR_TYPE_VAL, T(TR_OFFLINE_NAME), LOOK_MUTED);
            {
                int y = pref_flow_row(f), nh = pref_flow_measured(f, T(TR_OFFLINE_NOTICE), f->w, g_pref_style.body);
                int h = MAXI(pref_dip(p, 36), nh + pref_dip(p, 16));
                HWND nt = pref_flow_text_at(f, PREF_TR_NOTICE, ROW_TEXT, T(TR_OFFLINE_NOTICE), f->x, f->w, y, h, nh);
                pref_look(nt, LOOK_MUTED);
                if (nt) {
                    SetWindowTextW(nt, T(TR_OFFLINE_NOTICE));
                    ShowWindow(nt, SW_SHOW);
                }
                f->y += h;
            }
            const int ids[] = {TR_DEFAULT, TR_TEST};
            const WCHAR *lbls[] = {T(TR_DEFAULT), g_pref.tr_testing ? T(TR_CANCEL) : T(TR_TEST_LABEL)};
            const int looks[] = {LOOK_PRIMARY, LOOK_PLAIN};
            pref_flow_line_buttons_row(f, ids, lbls, looks, 2, 0, NULL);
        } else {
            pref_flow_line_edit_well(f, PREF_TR_LBL_NAME, T(TR_NAME), TR_NAME, ROW_EDIT);
            pref_flow_line_kv_text(f, PREF_TR_LBL_TYPE, T(TR_TYPE), PREF_TR_TYPE_VAL,
                                   tr_provider_name(g_pref.tr_cur.type), LOOK_MUTED);
            bool official = g_pref.tr_cur.type >= TR_AZURE;
            if (official)
                pref_flow_line_kv_text(f, PREF_TR_LBL_URL, T(TR_URL), PREF_TR_URL_RO, g_pref.tr_cur.url, LOOK_MUTED);
            else
                pref_flow_line_edit_well(f, PREF_TR_LBL_URL, T(TR_URL), TR_URL, ROW_EDIT);
            if (g_pref.tr_cur.type == TR_CHAT && g_pref.tr_endpoint_preview[0]) {
                int y = pref_flow_row(f);
                int eh = pref_flow_measured(f, L"Ag", f->w, g_pref_style.body);
                int h = MAXI(pref_dip(p, 32), eh + pref_dip(p, 14));
                HWND ep = pref_flow_text_at(f, PREF_TR_ENDPOINT, ROW_TEXT, g_pref.tr_endpoint_preview, f->x, f->w, y, h, eh);
                pref_look(ep, LOOK_MUTED);
                if (ep) {
                    SetWindowTextW(ep, g_pref.tr_endpoint_preview);
                    ShowWindow(ep, SW_SHOW);
                }
                f->y += h;
            }
            if (g_pref.tr_cur.type == TR_CHAT)
                pref_flow_line_edit_well(f, PREF_TR_LBL_MODEL, T(TR_MODEL), TR_MODEL, ROW_EDIT);
            if (official) {
                const WCHAR *account = g_pref.tr_cur.type == TR_AZURE  ? T(TR_REGION)
                                     : g_pref.tr_cur.type == TR_YOUDAO ? T(TR_YOUDAO_APP_ID)
                                                                       : T(TR_BAIDU_APPID);
                pref_flow_line_edit_well(f, PREF_TR_LBL_MODEL, account, TR_MODEL, ROW_EDIT);
            } else {
                pref_flow_line_pair_text(f, PREF_TR_LBL_AUTH, T(TR_AUTH), TR_AUTH, ROW_COMBO);
                HWND lbl = GetDlgItem(p, PREF_TR_LBL_AUTH), cb = GetDlgItem(p, TR_AUTH);
                if (lbl) ShowWindow(lbl, SW_SHOW);
                if (cb) ShowWindow(cb, SW_SHOW);
            }
            if (g_pref.tr_cur.auth == TR_AUTH_HEADER)
                pref_flow_line_edit_well(f, PREF_TR_LBL_HEADER, T(TR_HEADER), TR_HEADER, ROW_EDIT);
            if (official || g_pref.tr_cur.auth != TR_AUTH_NONE) {
                pref_flow_line_edit_well(f, PREF_TR_LBL_KEY, T(TR_KEY), TR_KEY, ROW_EDIT_PASS);
                if (g_pref.tr_cur.secret[0])
                    pref_flow_line_row_action(f, PREF_TR_KEY_STATE,
                                              g_pref.tr_clear_key ? T(TR_KEY_WILL_CLEAR) : T(TR_KEY_SAVED_SHORT),
                                              LOOK_MUTED, TR_CLEAR_KEY,
                                              g_pref.tr_clear_key ? T(TR_KEEP_KEY_BTN) : T(TR_CLEAR_KEY),
                                              g_pref.tr_clear_key ? LOOK_PLAIN : LOOK_DANGER);
            }
            pref_flow_line_edit_well(f, PREF_TR_LBL_TIMEOUT, T(TR_TIMEOUT), TR_TIMEOUT, ROW_EDIT);
            if (!official) {
                int y = pref_flow_row(f),
                    ah = MAXI(pref_dip(p, 42),
                              pref_flow_measured(f, T(TR_ADV_OPTIONS), MAXI(1, f->w - pref_dip(p, 22)), g_pref_style.body) +
                                  pref_dip(p, 16));
                HWND adv = pref_flow_widget(f, PREF_TR_ADV_TOGGLE, ROW_ACTION, T(TR_ADV_OPTIONS), f->x, y, f->w, ah);
                pref_look(adv, LOOK_DISCLOSE);
                if (adv) {
                    SetPropW(adv, kPrefExpanded, (HANDLE)(INT_PTR)(g_pref.tr_adv_open ? 1 : 0));
                    ShowWindow(adv, SW_SHOW);
                }
                f->y += ah;
            }
            if (!official && g_pref.tr_adv_open) {
                if (g_pref.tr_cur.type == TR_HTTP)
                    pref_flow_line_edit_well(f, PREF_TR_LBL_MODEL, T(TR_MODEL), TR_MODEL, ROW_EDIT);
                {
                    int y = pref_flow_row(f), oh = pref_flow_measured(f, T(TR_OPTIONS_HINT), f->w, g_pref_style.body);
                    int h = MAXI(pref_dip(p, 32), oh + pref_dip(p, 14));
                    HWND ht = pref_flow_text_at(f, PREF_TR_OPT_HINT, ROW_TEXT, T(TR_OPTIONS_HINT), f->x, f->w, y, h, oh);
                    pref_look(ht, LOOK_MUTED);
                    if (ht) {
                        SetWindowTextW(ht, T(TR_OPTIONS_HINT));
                        ShowWindow(ht, SW_SHOW);
                    }
                    f->y += h;
                }
                pref_flow_line_multi_well(f, TR_OPTIONS, 136);
            }
            int ids[5] = {TR_SAVE, TR_DEFAULT, TR_TEST, TR_DUPLICATE, TR_DELETE};
            const WCHAR *lbls[5] = {T(TR_SAVE), T(TR_DEFAULT), g_pref.tr_testing ? T(TR_CANCEL) : T(TR_TEST_LABEL),
                                    T(TR_DUPLICATE), T(TR_DELETE)};
            int looks[5] = {LOOK_PRIMARY, LOOK_PLAIN, LOOK_PLAIN, LOOK_PLAIN, LOOK_DANGER};
            int n = (!g_pref.tr_is_draft && g_pref.tr_cur.id > 0 && g_pref.tr_cur.id <= TR_SERVICES) ? 5 : 4;
            pref_flow_line_buttons_row(f, ids, lbls, looks, n, 0, NULL);
        }
        pref_flow_card_close(f);
        pref_flow_footnote(f, PREF_TR_STATUS, 48);

        if (!g_pref.tr_modal) {
            pref_flow_head(f, T(TR_LANG_HEAD));
            pref_flow_card_open(f);
            pref_flow_line_pair_text(f, PREF_TR_LBL_SRC, T(TR_SRC_LANG), PREF_TR_SRC, ROW_COMBO);
            pref_flow_line_pair_text(f, PREF_TR_LBL_DST, T(TR_DST_LANG), PREF_TR_DST, ROW_COMBO);
            pref_flow_line_link(f, PREF_TR_KEYS, T(TR_KEYS_LINK));
            {
                const int lang_ids[] = {PREF_TR_LBL_SRC, PREF_TR_SRC, PREF_TR_LBL_DST, PREF_TR_DST, PREF_TR_KEYS};
                for (int i = 0; i < COUNTOF(lang_ids); i++) {
                    HWND c = GetDlgItem(p, lang_ids[i]);
                    if (c)
                        ShowWindow(c, SW_SHOW);
                }
            }
            pref_flow_card_close(f);
        }
        break;
    }
    case PG_AGENT: {
        static const int ag_icons[6] = {
            IC_AG_AGENTS, IC_AG_CLAUDE, IC_AG_CURSOR, IC_AG_AGY, IC_AG_CODEX, IC_AG_GROK,
        };
        const WCHAR *ag_labels[6] = {
            T(AG_SKILL_UNIVERSAL),
            L"Claude Code (.claude)",
            L"Cursor (.cursor)",
            L"Antigravity (agy \x00B7 .gemini/config)",
            L"Codex (.codex)",
            L"Grok (.grok)",
        };
        pref_flow_head(f, T(AG_PERM_HEAD));
        pref_flow_card_open(f);
        pref_flow_line_switch(f, IDC_CLI_CAPTURE, T(C_CLI_CAPTURE), S_C_CLI_CAPTURE_NOTE);
        pref_flow_card_close(f);
        pref_flow_head(f, T(AG_CLI_HEAD));
        pref_flow_card_open(f);
        pref_flow_line_row_action(f, PREF_AGENT_PATH_STATE, g_pref.agent_path_state, LOOK_PLAIN, PREF_AGENT_PATH_BTN,
                                  g_pref.agent_in_path ? T(AG_PATH_REMOVE) : T(AG_PATH_ADD),
                                  g_pref.agent_in_path ? LOOK_PLAIN : LOOK_PRIMARY);
        pref_flow_line_row_action(f, PREF_AGENT_PATH, g_pref.agent_cli_path, LOOK_MUTED, PREF_AGENT_COPY_TEST,
                                  T(AG_COPY_TEST), LOOK_PLAIN);
        pref_flow_card_close(f);
        pref_flow_head_help(f, T(AG_SKILL_HEAD), S_AG_SKILL_HINT);
        pref_flow_card_open(f);
        for (int i = 0; i < 6; i++)
            pref_flow_line_chip_icon(f, PREF_AG_SKILL_BASE + i, ag_icons[i], ag_labels[i]);
        {
            const int ids[] = {PREF_AGENT_COPY_NPX, PREF_AGENT_INSTALL_ALL};
            const WCHAR *lbls[] = {T(AG_COPY_NPX), T(AG_INSTALL_ALL)};
            pref_flow_line_buttons_row(f, ids, lbls, NULL, 2, PREF_AGENT_SKILL_SUMMARY, g_pref.agent_skill_summary);
        }
        pref_flow_card_close(f);
        pref_flow_footnote(f, PREF_AGENT_STATUS, 0);
        break;
    }
    case PG_OCR:
        pref_flow_card_open(f);
        pref_flow_line_text_help(f, IDC_O_STATE, g_pref.ocr_state, 44, S_O_HINT);
        if (!g_pref.portable)
            pref_flow_line_buttons(f, IDC_O_INSTALL,
                                   (g_pref.ocr_busy && !g_pref.small_download) ? T(O_CANCEL_BTN) : T(O_INSTALL_BTN),
                                   IDC_O_REMOVE, T(O_REMOVE_BTN));
        pref_flow_line_buttons(f, IDC_O_MODEL,
                               g_pref.small_download && g_pref.ocr_busy ? T(O_CANCEL_BTN)
                               : !ocr_small_installed()                 ? T(O_SMALL_INSTALL)
                               : g_pref.cfg.ocr_small                   ? T(O_TINY_USE)
                                                                        : T(O_SMALL_USE),
                               IDC_O_SMALL_REMOVE, T(O_SMALL_REMOVE));
        if (g_pref.ocr_busy)
            pref_flow_line_progress(f, IDC_O_BAR);
        else
            pref_flow_widget(f, IDC_O_BAR, ROW_PROGRESS, NULL, f->x, f->y, f->w, pref_dip(p, 6));
        pref_flow_card_close(f);
        pref_flow_footnote(f, IDC_O_STATUS, 40);
        break;
    case PG_ABOUT: {
        pref_flow_card_open(f);
        f->center = true;
        int icon = pref_dip(p, 64);
        f->y += pref_dip(p, 18);
        g_pref_deck[which].icon =
            (RECT){f->left + (f->width - icon) / 2, f->y, f->left + (f->width + icon) / 2, f->y + icon};
        f->y += icon + pref_dip(p, 12);
        pref_flow_about_line(f, IDC_VERSION, ROW_HEAD, NULL, LOOK_PLAIN);
        pref_flow_about_line(f, IDC_TAGLINE, ROW_TEXT, T(TAGLINE), LOOK_PLAIN);
        pref_flow_about_line(f, IDC_LICENSE, ROW_TEXT, T(A_LICENSE), LOOK_MUTED);
        int a = pref_flow_action_width(f, T(P_GITHUB)), bh = pref_flow_button_height(f, T(P_GITHUB), a);
        f->y += pref_dip(p, 8);
        pref_flow_widget(f, IDC_PROJECT, ROW_ACTION, T(P_GITHUB), f->left + (f->width - a) / 2, f->y, a, bh);
        f->y += bh + pref_dip(p, 18);
        f->center = false;
        pref_flow_card_close(f);

        pref_flow_head(f, T(TAB_UPDATE));
        WCHAR version[128];
        wsprintfW(version, T(U_VERSION), MICA_VERSION);
        pref_flow_card_open(f);
        pref_flow_line_text_help(f, IDC_U_VERSION, version, 40, g_pref.portable ? S_P_UPDATE_PORTABLE : S_U_HINT);
        pref_flow_line_buttons(f, IDC_U_CHECK, T(U_CHECK_BTN), IDC_U_INSTALL, T(U_INSTALL_BTN));
        pref_flow_line_switch(f, IDC_U_AUTO, T(U_AUTO), 0);
        pref_flow_line_switch(f, IDC_U_AUTO_INSTALL, T(U_AUTO_INSTALL), S_U_AUTO_INSTALL_HINT);
        pref_flow_card_close(f);
        pref_flow_footnote(f, IDC_U_STATUS, 0);
        break;
    }
    }
    if (which != PG_ABOUT && which != PG_OCR && which != PG_TRANSLATE && which != PG_TOOLBAR && which != PG_AGENT) {
        f->y += pref_dip(p, 6);
        int a = pref_flow_action_width(f, T(DEFAULTS)), bh = pref_flow_button_height(f, T(DEFAULTS), a);
        pref_flow_widget(f, IDC_DEFAULTS, ROW_ACTION, T(DEFAULTS), f->left, f->y, a, bh);
        f->y += bh;
    }
    if (f->measure_dc)
        ReleaseDC(p, f->measure_dc);
    return f->y + pad;
}
