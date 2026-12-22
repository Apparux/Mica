/* Page flow-layout clipping checks and translation services manager checks. */
#include "pref_test.h"

void pt_check_layout(int page, int width)
{
    int height = pref_compose_page(page, width, false);
    bool inside = true, text_fits = true;
    for (HWND h = GetWindow(g_pref.page[page], GW_CHILD); h; h = GetWindow(h, GW_HWNDNEXT)) {
        if (!(GetWindowLongPtrW(h, GWL_STYLE) & WS_VISIBLE)) continue;
        RECT r;
        GetWindowRect(h, &r);
        MapWindowPoints(NULL, g_pref.page[page], (POINT *)&r, 2);
        inside = inside && r.left >= 0 && r.right <= width && r.top >= 0 && r.bottom <= height;
        WCHAR cls[32], text[1024];
        GetClassNameW(h, cls, COUNTOF(cls));
        GetWindowTextW(h, text, COUNTOF(text));
        if (!lstrcmpW(cls, L"Static") && *text && GetDlgCtrlID(h) != IDC_INI_PATH &&
            GetDlgCtrlID(h) != IDC_SAVE_LABEL && GetDlgCtrlID(h) != PREF_AGENT_PATH &&
            GetDlgCtrlID(h) != PREF_TR_URL_RO && GetDlgCtrlID(h) != PREF_TR_ENDPOINT) {
            HDC dc = GetDC(h);
            HGDIOBJ font = SelectObject(dc, (HGDIOBJ)SendMessageW(h, WM_GETFONT, 0, 0));
            RECT fit = {0, 0, r.right - r.left, 0};
            DrawTextW(dc, text, -1, &fit, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
            if (fit.bottom > r.bottom - r.top) {
                char detail[128];
                DWORD n;
                int len = wsprintfA(detail, "Text overflow: lang=%d page=%d control=%d width=%d need=%ld have=%ld\r\n",
                                    lang_choice(), page, GetDlgCtrlID(h), width, fit.bottom, r.bottom - r.top);
                WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), detail, len, &n, NULL);
                text_fits = false;
            }
            SelectObject(dc, font);
            ReleaseDC(h, dc);
        }
    }
    pt_check(inside, "A preferences control extends outside its page");
    pt_check(text_fits, "A localized static label is clipped vertically");
}

void pt_check_translate(HWND window)
{
    pref_select_page(PG_TRANSLATE);
    HWND p = g_pref.page[PG_TRANSLATE];
    pt_check(GetDlgItem(p, PREF_TR_LIST) != NULL && GetDlgItem(p, PREF_TR_ADD_CHAT) != NULL &&
             GetDlgItem(p, PREF_TR_ADD_HTTP) != NULL && GetDlgItem(p, PREF_TR_SRC) != NULL &&
             GetDlgItem(p, PREF_TR_DST) != NULL && GetDlgItem(p, PREF_TR_KEYS) != NULL,
             "Translate page missing list, add buttons, language selectors, or shortcut link");
    pt_check(g_pref.tr_default_id == TR_DEFAULT_ID && g_pref.tr_list_count >= 2 &&
             g_pref.tr_items[0].id == TR_INDEX_ID && g_pref.tr_items[1].id == 0,
             "Default translation service should be Bilibili Index followed by Google");
    int index_row = -1;
    for (int i = 0; i < g_pref.tr_list_count; ++i)
        if (g_pref.tr_items[i].id == TR_INDEX_ID) index_row = i;
    pt_check(index_row >= 0, "Translate service list missing Index");
    if (index_row >= 0) {
        pref_tr_select_row(p, index_row);
        pt_check(pt_ctrl_visible(p, TR_DEFAULT) && !pt_ctrl_visible(p, TR_SAVE), "Index should be a built-in service");
        HWND test = GetDlgItem(p, TR_TEST), languages = GetDlgItem(p, PREF_TR_SRC);
        SetFocus(test);
        int pos = g_pref.scroll[SB_VERT];
        RECT button, below, current;
        GetWindowRect(test, &button);
        GetWindowRect(languages, &below);
        g_mock_translation = true;
        pt_click(PG_TRANSLATE, TR_TEST);
        pt_check(g_pref.tr_testing && !lstrcmpW(g_pref.tr_status, T(TR_WORKING)), "Test service did not enter working state");
        GetWindowRect(test, &current);
        pt_check(EqualRect(&button, &current) && GetFocus() == test, "Test button moved or lost focus on start");
        DWORD began = GetTickCount();
        while (g_pref.tr_testing && GetTickCount() - began < 2000) {
            pt_pump();
            Sleep(1);
        }
        g_mock_translation = false;
        GetWindowRect(languages, &current);
        pt_check(!g_pref.tr_testing && wcsstr(g_pref.tr_status, L"Hello!") && EqualRect(&below, &current) &&
                 g_pref.scroll[SB_VERT] == pos && GetFocus() == test,
                 "Test result moved the controls, focus, or scroll position");
    }
    int youdao_row = -1;
    for (int i = 0; i < g_pref.tr_list_count; ++i)
        if (g_pref.tr_items[i].id == TR_YOUDAO_ID) youdao_row = i;
    pt_check(youdao_row >= 0, "Translate service list missing built-in Youdao");
    if (youdao_row < 0) return;
    pref_tr_select_row(p, youdao_row);
    pt_check(!pt_ctrl_visible(p, TR_DELETE), "Built-in service should not offer deletion");
    pt_check(pt_ctrl_visible(p, TR_MODEL) && pt_ctrl_visible(p, TR_KEY) && !pt_ctrl_visible(p, TR_AUTH),
             "Official service should expose account and secret fields");
    SetDlgItemTextW(p, TR_KEY, L"fixture-secret");
    SetDlgItemTextW(p, TR_MODEL, L"");
    pt_click(PG_TRANSLATE, TR_TEST);
    pt_check(!g_pref.tr_testing && wcsstr(g_pref.tr_status, T(TR_YOUDAO_APP_ID)),
             "Youdao should identify the missing application ID when only a key is supplied");
    SetDlgItemTextW(p, TR_MODEL, L"app123");
    TrService official = {0};
    pt_check(pref_tr_read_form(p, &official) && !lstrcmpW(official.account, L"app123"),
             "Official service account was not preserved");
    pt_click(PG_TRANSLATE, TR_SAVE);
    pt_check(g_pref.tr_cur.id == TR_YOUDAO_ID && tr_load(TR_YOUDAO_ID, &official) &&
             !lstrcmpW(official.account, L"app123") && !tr_delete(TR_YOUDAO_ID),
             "Saving built-in service lost its fixed ID or account");

    pt_click(PG_TRANSLATE, PREF_TR_ADD_CHAT);
    pt_check(g_pref.tr_is_draft && g_pref.tr_cur.type == TR_CHAT && pt_ctrl_visible(p, TR_NAME) &&
             pt_ctrl_visible(p, TR_URL) && pt_ctrl_visible(p, TR_MODEL) && pt_ctrl_visible(p, TR_KEY) &&
             !pt_ctrl_visible(p, TR_HEADER) && !pt_ctrl_visible(p, TR_OPTIONS),
             "Add AI service did not reveal expected fields or collapse advanced options");
    const int widths[] = {360, 620, 900};
    for (int k = 0; k < COUNTOF(widths); k++)
        pt_check_layout(PG_TRANSLATE, pref_dip(window, widths[k]));

    pt_choose(PG_TRANSLATE, TR_AUTH, TR_AUTH_HEADER);
    pt_check(pt_ctrl_visible(p, TR_HEADER), "Header API Key auth did not show header edit");
    pt_click(PG_TRANSLATE, PREF_TR_ADV_TOGGLE);
    pt_check(g_pref.tr_adv_open && pt_ctrl_visible(p, TR_OPTIONS), "Advanced options toggle did not reveal JSON editor");
    for (int k = 0; k < COUNTOF(widths); k++)
        pt_check_layout(PG_TRANSLATE, pref_dip(window, widths[k]));

    SetDlgItemTextW(p, TR_NAME, L"Test OpenAI");
    SetDlgItemTextW(p, TR_URL, L"https://api.example.com/v1");
    SetDlgItemTextW(p, TR_MODEL, L"gpt-4o-mini");
    SetDlgItemTextW(p, TR_HEADER, L"X-Api-Key");
    SetDlgItemTextW(p, TR_TIMEOUT, L"30");
    WCHAR ep[256] = {0};
    GetDlgItemTextW(p, PREF_TR_ENDPOINT, ep, COUNTOF(ep));
    pt_check(wcsstr(ep, L"/chat/completions") != NULL, "Endpoint preview did not append /chat/completions");

    pt_click(PG_TRANSLATE, TR_SAVE);
    pt_check(!g_pref.tr_is_draft && g_pref.tr_cur.id >= 1, "Saving valid AI service failed");
    int saved_id = g_pref.tr_cur.id;
    TrService disk = {0};
    pt_check(tr_load(saved_id, &disk) && !lstrcmpW(disk.name, L"Test OpenAI"),
             "Saved AI service could not be loaded from translate.ini");
    SetDlgItemTextW(p, TR_URL, L"http://192.168.1.2:8080/v1");
    pt_click(PG_TRANSLATE, TR_SAVE);
    pt_check(tr_load(saved_id, &disk) && !lstrcmpW(disk.url, L"http://192.168.1.2:8080/v1"),
             "Saving a LAN HTTP endpoint must preserve its address");

    pt_click(PG_TRANSLATE, TR_DEFAULT);
    int def_id = -1;
    WCHAR src[32], dst[32];
    tr_preferences(&def_id, src, dst, false);
    pt_check(def_id == saved_id && g_pref.tr_default_id == saved_id,
             "Setting custom AI service as default did not persist");

    g_alert_file = NULL;
    HFONT page_font = g_pref_style.body;
    SetTimer(NULL, 0, 30, pt_render_alert);
    pt_click(PG_TRANSLATE, TR_DELETE);
    pt_check(page_font && g_pref_style.body == page_font && !g_pref_alert.fonts.body,
             "A confirmation must not replace the fonts the page controls use");
    pt_check(!tr_load(saved_id, &disk) && g_pref.tr_cur.id == TR_DEFAULT_ID, "Deleting custom service did not remove it cleanly");
    pref_tr_make_default(p, TR_DEFAULT_ID);

    pt_click(PG_TRANSLATE, PREF_TR_KEYS);
    pt_check(g_pref.active_page == PG_HOTKEYS, "Translate shortcuts link did not jump to Hotkeys");
}
