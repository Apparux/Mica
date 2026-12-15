/* Exercise the real preferences controls against an isolated INI. The daemon lookup
 * only returns the test receiver, so checks and --preview never touch a user's instance. */
#define ipc_find preferences_test_daemon
#define ipc_find_dialog preferences_test_dialog
#include "../src/common.h"
#define AGENT_HOME_DIR
static bool agent_home_dir(WCHAR *out, int cap)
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
#include "../src/translate.h"
static bool mock_translation;
static void preferences_test_run(const TrService *s, const WCHAR *text, const WCHAR *source, const WCHAR *target,
                                 HANDLE cancel, TrResult *result)
{
    if (!mock_translation) {
        tr_run(s, text, source, target, cancel, result);
        return;
    }
    result->code = TR_OK;
    str_add(&result->text, L"Hello!");
}
#define PREF_CHOOSE_COLOR
static bool mock_color_ok;
static uint32_t mock_color_val;
static bool pref_choose_color(HWND owner, uint32_t init, uint32_t *out)
{
    (void)owner;
    (void)init;
    if (mock_color_ok && out)
        *out = mock_color_val & 0xFFFFFFu;
    return mock_color_ok;
}
#define tr_run preferences_test_run
#include "../src/settings.c"
#undef tr_run

static HWND test_daemon;
HWND preferences_test_daemon(void) { return test_daemon; }
HWND preferences_test_dialog(const WCHAR *mark) { return NULL; }
HRESULT com_create(const CLSID *cls, const IID *iid, void **out) { *out = NULL; return E_NOTIMPL; }
/* Translation settings can create a test window, but this check never writes the clipboard. */
bool clip_put_text(HWND owner, const WCHAR *text) { return false; }

bool clip_put_image(HWND owner, const uint32_t *px, int stride, int w, int h) { return false; }
bool image_save(const WCHAR *path, const uint32_t *px, int stride, int w, int h) { return false; }
bool save_dialog(WCHAR *path, int cap, int x, int y) { return false; }
bool pin_init(HINSTANCE inst, HWND daemon) { return true; }
bool pin_add(Img *image, int x, int y, bool cursor) { img_destroy(image); return false; }
bool pin_send(const Img *image) { return false; }
int pin_count(void) { return 0; }

static int checks, failures;
static void check(bool ok, const char *message)
{
    checks++;
    if (!ok) {
        DWORD n;
        failures++;
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), message, (DWORD)lstrlenA(message), &n, NULL);
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), "\r\n", 2, &n, NULL);
    }
}

static void pump(void)
{
    MSG message;
    while (PeekMessageW(&message, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
}

static void choose(int page, int id, int value)
{
    select_page(page);
    HWND control = GetDlgItem(S.page[page], id);
    SendMessageW(control, CB_SETCURSEL, value, 0);
    page_command(S.page[page], id, CBN_SELCHANGE, control);
}

static void click(int page, int id)
{
    select_page(page);
    SendDlgItemMessageW(S.page[page], id, BM_CLICK, 0, 0);
}

static void tool_tab_click(HWND page, int tab)
{
    HWND tabs = GetDlgItem(page, PREF_TOOL_TABS);
    RECT rc;
    GetClientRect(tabs, &rc);
    int x = tab == 0 ? rc.right / 4 : (rc.right * 3) / 4;
    LPARAM pos = MAKELPARAM(x, rc.bottom / 2);
    SendMessageW(tabs, WM_LBUTTONDOWN, MK_LBUTTON, pos);
    SendMessageW(tabs, WM_LBUTTONUP, 0, pos);
}

static void tool_row_set_seg(HWND list, int row, int part)
{
    int rh = toollist_row_height(list);
    RECT rc;
    GetClientRect(list, &rc);
    RECT r = {0, row * rh, rc.right, (row + 1) * rh};
    RECT sr = toollist_state_rect(list, r), mr = toollist_more_rect(list, r);
    check(toollist_hit_part(list, row, (sr.left + sr.right) / 2) == HIT_STATE &&
              toollist_hit_part(list, row, (mr.left + mr.right) / 2) == HIT_MORE,
          "Toolbar row status button or menu button hit area mismatch");
    toollist_set_part(list, row, part);
}

static void tool_row_move_btn(HWND list, int row, bool down)
{
    toollist_set_part(list, row, down ? HIT_DOWN : HIT_UP);
}

static void tool_row_toggle(HWND list, int row)
{
    int item = list_order(list)[row];
    bool en = (*list_enabled(list) & (1u << item)) != 0;
    tool_row_set_seg(list, row, en ? HIT_SEG_OFF : HIT_SEG_BAR);
}

static void tool_row_fold_toggle(HWND list, int row)
{
    int item = list_order(list)[row];
    bool fd = (*list_folded(list) & (1u << item)) != 0;
    tool_row_set_seg(list, row, fd ? HIT_SEG_BAR : HIT_SEG_MORE);
}

static void tool_row_drag(HWND list, int from, int to)
{
    int rh = toollist_row_height(list);
    int y0 = from * rh + rh / 2, y1 = to * rh + rh / 2;
    int kick = y0 + (to >= from ? dip(list, 6) : -dip(list, 6));
    SendMessageW(list, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(dip(list, 30), y0));
    SendMessageW(list, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(dip(list, 30), kick));
    SendMessageW(list, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(dip(list, 30), y1));
    SendMessageW(list, WM_LBUTTONUP, 0, MAKELPARAM(dip(list, 30), y1));
}

static void tool_key(HWND list, UINT vk, bool alt)
{
    SendMessageW(list, alt ? WM_SYSKEYDOWN : WM_KEYDOWN, vk, alt ? (1L << 29) : 0);
}

static void check_toolbar(void)
{
    select_page(PG_TOOLBAR);
    HWND page = S.page[PG_TOOLBAR], list = GetDlgItem(page, PREF_TOOL_LIST);
    HWND act_list = GetDlgItem(page, PREF_ACTION_LIST);
    HWND preview = GetDlgItem(page, PREF_TOOL_PREVIEW);
    HWND tabs = GetDlgItem(page, PREF_TOOL_TABS);
    check(list != NULL && act_list != NULL && preview != NULL && tabs != NULL &&
              GetDlgItem(page, PREF_TOOL_FOLD) != NULL,
          "Toolbar preview, tabs, fold, tool list, or action list control missing");
    check((GetWindowLongPtrW(list, GWL_STYLE) & WS_VISIBLE) != 0 &&
              (GetWindowLongPtrW(act_list, GWL_STYLE) & WS_VISIBLE) == 0,
          "Initial toolbar tab visibility mismatch");
    check(IsDlgButtonChecked(page, PREF_TOOL_FOLD) == BST_CHECKED && S.cfg.toolbar.fold,
          "Fold toolbar switch did not default to checked");
    click(PG_TOOLBAR, PREF_TOOL_FOLD);
    Config disk;
    config_load(&disk);
    check(!disk.toolbar.fold, "Fold toolbar switch did not persist disabled state");
    click(PG_TOOLBAR, PREF_TOOL_FOLD);
    config_load(&disk);
    check(disk.toolbar.fold, "Fold toolbar switch did not persist re-enabled state");

    unsigned def_tools_more = 0;
    for (int t = T_NUMBER; t <= T_LAST; t++)
        def_tools_more |= 1u << t;
    unsigned def_act_more = (1u << TB_ACT_TRANSLATE) | (1u << TB_ACT_OCRCOPY) | (1u << TB_ACT_GIF);
    check(disk.toolbar.folded == def_tools_more && disk.toolbar.action_folded == def_act_more &&
          !(disk.toolbar.action_folded & ((1u << TB_ACT_PIN) | (1u << TB_ACT_SAVE) |
                                          (1u << TB_ACT_OCR) | (1u << TB_ACT_LONG) | (1u << TB_ACT_REC) |
                                          (1u << TB_ACT_PRIVACY))),
          "Default More-menu fold masks missed keeping OCR/Long/Record/Privacy unfolded");

    tool_row_set_seg(list, 6, HIT_SEG_MORE); /* fold mosaic */
    tool_tab_click(page, 1);
    check(S.toolbar_tab == 1 && (GetWindowLongPtrW(act_list, GWL_STYLE) & WS_VISIBLE) != 0 &&
              (GetWindowLongPtrW(list, GWL_STYLE) & WS_VISIBLE) == 0,
          "Switching to action tab did not toggle list visibility");
    tool_row_set_seg(act_list, TB_ACT_REC, HIT_SEG_MORE); /* fold record */
    tool_row_set_seg(act_list, TB_ACT_TRANSLATE, HIT_SEG_BAR); /* unfold translate */
    config_load(&disk);
    check(disk.toolbar.folded == (def_tools_more | (1u << T_MOSAIC)) &&
          disk.toolbar.action_folded == ((def_act_more & ~(1u << TB_ACT_TRANSLATE)) | (1u << TB_ACT_REC)),
          "Segmented Bar/More toggles did not persist");

    /* Hover up/down micro-buttons reorder items cleanly. */
    tool_row_move_btn(act_list, 1, false); /* move save to 0 */
    config_load(&disk);
    check(disk.toolbar.action_order[0] == TB_ACT_SAVE && disk.toolbar.action_order[1] == TB_ACT_PIN,
          "Hover up button did not move action up");
    tool_row_move_btn(act_list, 0, true); /* move save back to 1 */
    config_load(&disk);
    check(disk.toolbar.action_order[0] == TB_ACT_PIN && disk.toolbar.action_order[1] == TB_ACT_SAVE,
          "Hover down button did not move action down");

    /* Preview bar renders slots and clicking a main-bar tool jumps back to tab 0. */
    HDC pdc = GetDC(preview);
    if (pdc) {
        paint_control(preview, pdc, draw_tool_preview);
        ReleaseDC(preview, pdc);
    }
    ToolPreviewState *pst = (ToolPreviewState *)GetWindowLongPtrW(preview, GWLP_USERDATA);
    check(pst && pst->nslots > 0, "Live toolbar preview produced no clickable slots");
    if (pst && pst->nslots > 0) {
        POINT pt = {(pst->slots[0].rc.left + pst->slots[0].rc.right) / 2,
                    (pst->slots[0].rc.top + pst->slots[0].rc.bottom) / 2};
        SendMessageW(preview, WM_LBUTTONUP, 0, MAKELPARAM(pt.x, pt.y));
        check(S.toolbar_tab == 0, "Clicking a tool in live preview did not switch to tools tab");
    }

    for (int i = 0; i < T_LAST; i++)
        if (S.cfg.toolbar.folded & (1u << S.cfg.toolbar.order[i]))
            tool_row_set_seg(list, i, HIT_SEG_BAR);
    for (int i = 0; i < TB_ACT_COUNT; i++)
        if (S.cfg.toolbar.action_folded & (1u << S.cfg.toolbar.action_order[i]))
            tool_row_set_seg(act_list, i, HIT_SEG_BAR);
    config_load(&disk);
    check(!disk.toolbar.folded && !disk.toolbar.action_folded,
          "Setting all items to Bar did not persist empty fold masks");

    tool_row_set_seg(list, 1, HIT_SEG_OFF); /* disable ellipse */
    tool_row_drag(list, 1, 0); /* drag ellipse to first slot */
    config_load(&disk);
    check(disk.toolbar.order[0] == T_ELLIPSE && disk.toolbar.order[1] == T_RECT &&
          !(disk.toolbar.enabled & (1u << T_ELLIPSE)), "Disabled tool lost its order or enabled state on disk");

    /* Canceling a drag with Esc must keep the existing order. */
    int rh = toollist_row_height(list);
    SendMessageW(list, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(dip(list, 30), rh / 2));
    SendMessageW(list, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(dip(list, 30), rh / 2 + dip(list, 8)));
    SendMessageW(list, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(dip(list, 30), 2 * rh + rh / 2));
    SendMessageW(list, WM_KEYDOWN, VK_ESCAPE, 0);
    SendMessageW(list, WM_LBUTTONUP, 0, MAKELPARAM(dip(list, 30), 2 * rh + rh / 2));
    check(S.cfg.toolbar.order[0] == T_ELLIPSE, "Canceling tool drag with Esc changed the order");

    for (int i = 0; i < T_LAST; i++)
        tool_key(list, VK_DOWN, false);
    tool_key(list, VK_DOWN, true); /* Alt+Down at last row must be a no-op */
    check(S.cfg.toolbar.order[T_LAST - 1] == T_LENS, "Last tool can move past the list");

    for (int i = 1; i < T_LAST; i++)
        tool_row_set_seg(list, i, HIT_SEG_OFF);
    config_load(&disk);
    check(!disk.toolbar.enabled, "All annotation tools can be disabled");

    for (int i = 0; i < T_LAST; i++)
        tool_key(list, VK_UP, false);
    tool_key(list, VK_SPACE, false); /* re-enable ellipse at row 0 */
    tool_key(list, VK_RIGHT, false); /* switch row 0 to More via keyboard */
    check((S.cfg.toolbar.enabled & (1u << T_ELLIPSE)) && (S.cfg.toolbar.folded & (1u << T_ELLIPSE)),
          "Right arrow did not move focused tool to More");
    tool_key(list, VK_LEFT, false); /* back to Bar */
    tool_key(list, VK_DOWN, true); /* Alt+Down back to row 1 */
    config_load(&disk);
    check(disk.toolbar.enabled == (1u << T_ELLIPSE) && !(disk.toolbar.folded & (1u << T_ELLIPSE)) &&
          disk.toolbar.order[1] == T_ELLIPSE && disk.toolbar.order[0] == T_RECT,
          "Re-enabling or moving a tool changed another tool");

    /* Right-side action list: toggle, drag, Esc cancel, disable all, keyboard reorder/toggle. */
    tool_tab_click(page, 1);
    tool_row_set_seg(act_list, 1, HIT_SEG_OFF); /* disable save */
    tool_row_drag(act_list, 1, 0); /* drag save to first slot */
    config_load(&disk);
    check(disk.toolbar.action_order[0] == TB_ACT_SAVE && disk.toolbar.action_order[1] == TB_ACT_PIN &&
          !(disk.toolbar.action_enabled & (1u << TB_ACT_SAVE)),
          "Disabled action lost its order or enabled state on disk");

    int arh = toollist_row_height(act_list);
    SendMessageW(act_list, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(dip(act_list, 30), arh / 2));
    SendMessageW(act_list, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(dip(act_list, 30), arh / 2 + dip(act_list, 8)));
    SendMessageW(act_list, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(dip(act_list, 30), 2 * arh + arh / 2));
    SendMessageW(act_list, WM_KEYDOWN, VK_ESCAPE, 0);
    SendMessageW(act_list, WM_LBUTTONUP, 0, MAKELPARAM(dip(act_list, 30), 2 * arh + arh / 2));
    check(S.cfg.toolbar.action_order[0] == TB_ACT_SAVE, "Canceling action drag with Esc changed the order");

    for (int i = 0; i < TB_ACT_COUNT; i++)
        tool_key(act_list, VK_DOWN, false);
    tool_key(act_list, VK_DOWN, true);
    check(S.cfg.toolbar.action_order[TB_ACT_COUNT - 1] == TB_ACT_PRIVACY, "Last action can move past the list");

    for (int i = 1; i < TB_ACT_COUNT; i++)
        tool_row_set_seg(act_list, i, HIT_SEG_OFF);
    config_load(&disk);
    check(!disk.toolbar.action_enabled, "All right-side actions can be disabled");

    for (int i = 0; i < TB_ACT_COUNT; i++)
        tool_key(act_list, VK_UP, false);
    tool_key(act_list, VK_SPACE, false); /* re-enable save at row 0 */
    tool_key(act_list, VK_DOWN, true); /* Alt+Down back to row 1 */
    config_load(&disk);
    check(disk.toolbar.action_enabled == (1u << TB_ACT_SAVE) && disk.toolbar.action_order[1] == TB_ACT_SAVE &&
          disk.toolbar.action_order[0] == TB_ACT_PIN, "Re-enabling or moving an action changed another action");

    tool_tab_click(page, 0);
    click(PG_TOOLBAR, IDC_DEFAULTS);
    ToolbarLayout restored = S.cfg.toolbar;
    config_load(&disk);
    unsigned all = (1u << T_COUNT) - 2;
    unsigned all_act = (1u << TB_ACT_COUNT) - 1u;
    bool ordered = true, act_ordered = true;
    for (int i = 0; i < T_LAST; i++)
        ordered = ordered && disk.toolbar.order[i] == i + T_RECT;
    for (int i = 0; i < TB_ACT_COUNT; i++)
        act_ordered = act_ordered && disk.toolbar.action_order[i] == i;
    check(ordered && disk.toolbar.enabled == all && disk.toolbar.fold &&
          disk.toolbar.folded == def_tools_more &&
          act_ordered && disk.toolbar.action_enabled == all_act &&
          disk.toolbar.action_folded == def_act_more &&
          restored.enabled == all && restored.action_enabled == all_act && restored.fold &&
          restored.folded == def_tools_more && restored.action_folded == def_act_more,
          "Capture reset missed toolbar or action defaults");

    WCHAR path[MAX_PATH];
    config_path(path, COUNTOF(path));
    WritePrivateProfileStringW(L"Mica", L"toolbar_tools", NULL, path);
    WritePrivateProfileStringW(L"Mica", L"toolbar_actions", NULL, path);
    WritePrivateProfileStringW(L"Mica", L"toolbar_tools_more", NULL, path);
    WritePrivateProfileStringW(L"Mica", L"toolbar_actions_more", NULL, path);
    WritePrivateProfileStringW(L"Mica", L"toolbar_fold", NULL, path);
    config_load(&disk);
    check(disk.toolbar.enabled == restored.enabled && disk.toolbar.action_enabled == restored.action_enabled &&
          disk.toolbar.folded == def_tools_more && disk.toolbar.action_folded == def_act_more &&
          disk.toolbar.fold && !memcmp(disk.toolbar.order, restored.order, sizeof restored.order) &&
          !memcmp(disk.toolbar.action_order, restored.action_order, sizeof restored.action_order),
          "Legacy INI changed the default toolbar or actions");
    WritePrivateProfileStringW(L"Mica", L"toolbar_tools", L"-pen,unknown,ellipse,pen", path);
    WritePrivateProfileStringW(L"Mica", L"toolbar_actions", L"-save,unknown,ocr,save", path);
    WritePrivateProfileStringW(L"Mica", L"toolbar_tools_more", L"rect,unknown,rect", path);
    WritePrivateProfileStringW(L"Mica", L"toolbar_actions_more", L"unknown,rec,rec", path);
    WritePrivateProfileStringW(L"Mica", L"toolbar_fold", L"0", path);
    config_load(&disk);
    check(disk.toolbar.order[0] == T_PEN && disk.toolbar.order[1] == T_ELLIPSE &&
          disk.toolbar.order[2] == T_RECT && disk.toolbar.order[T_LAST - 1] == T_LENS &&
          disk.toolbar.enabled == (all & ~(1u << T_PEN)) &&
          disk.toolbar.folded == (1u << T_RECT) &&
          disk.toolbar.action_order[0] == TB_ACT_SAVE && disk.toolbar.action_order[1] == TB_ACT_OCR &&
          disk.toolbar.action_order[2] == TB_ACT_PIN && disk.toolbar.action_order[TB_ACT_COUNT - 1] == TB_ACT_PRIVACY &&
          disk.toolbar.action_enabled == (all_act & ~(1u << TB_ACT_SAVE)) &&
          disk.toolbar.action_folded == (1u << TB_ACT_REC) && !disk.toolbar.fold,
          "Partial or repeated toolbar/action entries corrupted the order or fold setting");

    /* Customizable toolbar shortcuts + dynamic Ctrl+1..9 order-following. */
    click(PG_TOOLBAR, IDC_DEFAULTS);
    ToolbarKeys tk;
    toolbar_resolve_keys(&S.cfg.toolbar, &tk);
    check(tk.tool[T_RECT].mod == MOD_CONTROL && tk.tool[T_RECT].vk == '1' &&
          tk.tool[T_ELLIPSE].mod == MOD_CONTROL && tk.tool[T_ELLIPSE].vk == '2' &&
          tk.tool[T_NUMBER].mod == MOD_CONTROL && tk.tool[T_NUMBER].vk == '9' &&
          tk.tool[T_SPOT].vk == 0 && tk.tool[T_LENS].vk == 0 &&
          (tk.tool_auto & (1u << T_RECT)) && !(tk.tool_auto & (1u << T_SPOT)) &&
          tk.action[TB_ACT_PIN].mod == MOD_CONTROL && tk.action[TB_ACT_PIN].vk == 'T' &&
          tk.action[TB_ACT_TRANSLATE].vk == 0,
          "Default toolbar shortcuts did not resolve as expected");

    /* Reordering updates dynamic Ctrl+1..9 for auto tools. */
    tool_row_drag(list, 1, 0); /* Ellipse now row 0, Rect row 1 */
    toolbar_resolve_keys(&S.cfg.toolbar, &tk);
    check(tk.tool[T_ELLIPSE].vk == '1' && tk.tool[T_RECT].vk == '2',
          "Dynamic Ctrl+1..9 did not follow toolbar reorder");

    /* Customizing a tool pins its shortcut across reorders; auto tools flow around claimed Ctrl+2. */
    ToolListState *lst = (ToolListState *)GetWindowLongPtrW(list, GWLP_USERDATA);
    check(lst != NULL, "Tool list state missing");
    check(toollist_try_bind(list, lst, 9, MOD_ALT, 'S'), "Customizing Spotlight to Alt+S failed");
    check(toollist_try_bind(list, lst, 10, MOD_CONTROL, '2'), "Customizing Magnifier to Ctrl+2 failed");
    toolbar_resolve_keys(&S.cfg.toolbar, &tk);
    check(tk.tool[T_SPOT].mod == MOD_ALT && tk.tool[T_SPOT].vk == 'S' && !(tk.tool_auto & (1u << T_SPOT)) &&
          tk.tool[T_LENS].mod == MOD_CONTROL && tk.tool[T_LENS].vk == '2' && !(tk.tool_auto & (1u << T_LENS)) &&
          tk.tool[T_ELLIPSE].vk == '1' && tk.tool[T_RECT].vk == '3' && tk.tool[T_LINE].vk == '4',
          "Custom tool shortcuts did not pin or re-flow auto Ctrl+1..9 around claimed Ctrl+2");
    tool_row_drag(list, 9, 0); /* move Spotlight to row 0: custom Alt+S must stay pinned */
    toolbar_resolve_keys(&S.cfg.toolbar, &tk);
    check(tk.tool[T_SPOT].mod == MOD_ALT && tk.tool[T_SPOT].vk == 'S' && tk.tool[T_ELLIPSE].vk == '1',
          "Reordering moved a customized tool back to auto Ctrl+1");

    /* Explicit clear stops auto-assignment; single-item reset restores auto Ctrl+1..9. */
    check(toollist_commit_key(list, lst, 1, true, (TbKey){0, 0}, false), "Clearing Ellipse shortcut failed");
    toolbar_resolve_keys(&S.cfg.toolbar, &tk);
    check(tk.tool[T_ELLIPSE].vk == 0 && (S.cfg.toolbar.tool_key_custom & (1u << T_ELLIPSE)) &&
          tk.tool[T_RECT].vk == '1',
          "Cleared tool still received an auto Ctrl+1..9 slot");
    check(toollist_commit_key(list, lst, 1, false, (TbKey){0, 0}, false), "Resetting Ellipse to auto failed");
    toolbar_resolve_keys(&S.cfg.toolbar, &tk);
    check(tk.tool[T_ELLIPSE].vk == '1' && (tk.tool_auto & (1u << T_ELLIPSE)) &&
          !(S.cfg.toolbar.tool_key_custom & (1u << T_ELLIPSE)),
          "Single-item reset did not return tool to auto Ctrl+1..9");

    /* Reserved & conflict rejection; right-side action customization & clear. */
    check(!toollist_try_bind(list, lst, 1, MOD_CONTROL, 'C'), "Reserved Ctrl+C was accepted");
    check(!toollist_try_bind(list, lst, 1, MOD_CONTROL, 'Z'), "Reserved Ctrl+Z was accepted");
    check(!toollist_try_bind(list, lst, 1, MOD_ALT, 'S'), "Duplicate custom Alt+S was accepted");
    ToolListState *alst = (ToolListState *)GetWindowLongPtrW(act_list, GWLP_USERDATA);
    check(alst != NULL, "Action list state missing");
    check(!toollist_try_bind(act_list, alst, TB_ACT_TRANSLATE, MOD_CONTROL, 'S'),
          "Duplicate action Ctrl+S was accepted");
    check(toollist_try_bind(act_list, alst, TB_ACT_TRANSLATE, MOD_CONTROL | MOD_SHIFT, 'T'),
          "Customizing Translate shortcut failed");
    check(toollist_commit_key(act_list, alst, TB_ACT_SAVE, true, (TbKey){0, 0}, false),
          "Clearing Save shortcut failed");

    /* INI roundtrip, legacy compatibility, and malformed entry resilience. */
    config_load(&disk);
    check((disk.toolbar.tool_key_custom & (1u << T_SPOT)) && disk.toolbar.tool_key[T_SPOT].mod == MOD_ALT &&
          disk.toolbar.tool_key[T_SPOT].vk == 'S' &&
          (disk.toolbar.tool_key_custom & (1u << T_LENS)) && disk.toolbar.tool_key[T_LENS].mod == MOD_CONTROL &&
          disk.toolbar.tool_key[T_LENS].vk == '2' &&
          (disk.toolbar.action_key_custom & (1u << TB_ACT_TRANSLATE)) &&
          disk.toolbar.action_key[TB_ACT_TRANSLATE].mod == (MOD_CONTROL | MOD_SHIFT) &&
          disk.toolbar.action_key[TB_ACT_TRANSLATE].vk == 'T' &&
          (disk.toolbar.action_key_custom & (1u << TB_ACT_SAVE)) && disk.toolbar.action_key[TB_ACT_SAVE].vk == 0,
          "Custom toolbar shortcuts did not survive INI save/load");

    WritePrivateProfileStringW(L"Mica", L"toolbar_tool_keys", L"bogus=Ctrl+Q,pen=badkey,mosaic=none,rect=F2", path);
    WritePrivateProfileStringW(L"Mica", L"toolbar_action_keys", L"bad=F5,pin=Alt+P,gif=none", path);
    config_load(&disk);
    check((disk.toolbar.tool_key_custom & (1u << T_MOSAIC)) && disk.toolbar.tool_key[T_MOSAIC].vk == 0 &&
          (disk.toolbar.tool_key_custom & (1u << T_RECT)) && disk.toolbar.tool_key[T_RECT].vk == VK_F2 &&
          !(disk.toolbar.tool_key_custom & (1u << T_PEN)) &&
          (disk.toolbar.action_key_custom & (1u << TB_ACT_PIN)) && disk.toolbar.action_key[TB_ACT_PIN].mod == MOD_ALT &&
          disk.toolbar.action_key[TB_ACT_PIN].vk == 'P' &&
          (disk.toolbar.action_key_custom & (1u << TB_ACT_GIF)) && disk.toolbar.action_key[TB_ACT_GIF].vk == 0,
          "Malformed toolbar shortcut entries corrupted valid ones");

    click(PG_TOOLBAR, IDC_DEFAULTS);
    config_load(&disk);
    check(!disk.toolbar.tool_key_custom && !disk.toolbar.action_key_custom &&
          disk.toolbar.action_key[TB_ACT_SAVE].mod == MOD_CONTROL && disk.toolbar.action_key[TB_ACT_SAVE].vk == 'S' &&
          disk.toolbar.action_key[TB_ACT_TRANSLATE].vk == 0,
          "Toolbar defaults reset did not restore default shortcuts");
    config_save(&S.cfg);
}

/* Hold the receiver outside its message loop until the actual switch has returned.
 * The timeout lets a regressed synchronous call finish and report the failure. */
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
    wc.hInstance = S.inst;
    wc.lpszClassName = L"Mica.test.preferences";
    RegisterClassW(&wc);
    test_daemon = CreateWindowW(wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, S.inst, NULL);
    SetEvent(daemon_ready);
    if (!test_daemon)
        return 1;
    WaitForSingleObject(allow_reload, 5000);
    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0)
        DispatchMessageW(&m);
    DestroyWindow(test_daemon);
    return 0;
}

static void check_switch_latency(void)
{
    daemon_toolbar = S.cfg.toolbar;
    daemon_ready = CreateEventW(NULL, TRUE, FALSE, NULL);
    allow_reload = CreateEventW(NULL, TRUE, FALSE, NULL);
    HANDLE thread = CreateThread(NULL, 0, slow_daemon, NULL, 0, NULL);
    if (thread && WaitForSingleObject(daemon_ready, 5000) == WAIT_OBJECT_0 && test_daemon) {
        select_page(PG_GENERAL);
        check(!S.cfg.open_capture && S.cfg.open_capture_hotkeys &&
                  IsDlgButtonChecked(S.page[PG_GENERAL], IDC_OPEN_CAPTURE_HOTKEYS) == BST_CHECKED &&
                  !IsWindowEnabled(GetDlgItem(S.page[PG_GENERAL], IDC_OPEN_CAPTURE_HOTKEYS)),
              "Background hotkeys sub-switch should default to on and disabled while open_capture is off");
        S.state[HK_CAPTURE] = 2;
        bool visible = IsWindowVisible(S.dlg);
        if (!visible)
            ShowWindow(S.dlg, SW_SHOWNOACTIVATE);
        bool motion = style.motion;
        style.motion = false;
        double start = now_ms();
        click(PG_GENERAL, IDC_OPEN_CAPTURE);
        double elapsed = now_ms() - start;
        HWND toggle = GetDlgItem(S.page[PG_GENERAL], IDC_OPEN_CAPTURE);
        check(style.flip != toggle && switch_position(toggle, true) == 1.0,
              "A switch needs its final position immediately when animations are disabled");
        style.motion = motion;
        if (!visible)
            ShowWindow(S.dlg, SW_HIDE);
        check(IsWindowEnabled(GetDlgItem(S.page[PG_GENERAL], IDC_OPEN_CAPTURE_HOTKEYS)),
              "Enabling open_capture did not enable background hotkeys sub-switch");
        click(PG_GENERAL, IDC_OPEN_CAPTURE_HOTKEYS);
        click(PG_GENERAL, IDC_DEBUG_LOG);
        click(PG_CAPTURE, IDC_EXIT_ASK);
        double anno_start = now_ms();
        click(PG_ANNOTATION, PREF_ANNO_SAME_COLOR);
        click(PG_ANNOTATION, PREF_ANNO_PIN_REMEMBER);
        click(PG_ANNOTATION, PREF_ANNO_CAP_REMEMBER);
        click(PG_ANNOTATION, PREF_ANNO_CLIP_SEL);
        check(now_ms() - anno_start < 1000, "Annotation switches waited for the busy daemon");
        select_page(PG_TOOLBAR);
        HWND list = GetDlgItem(S.page[PG_TOOLBAR], PREF_TOOL_LIST);
        HWND act_list = GetDlgItem(S.page[PG_TOOLBAR], PREF_ACTION_LIST);
        double toolbar_start = now_ms();
        tool_row_fold_toggle(list, 6);
        tool_row_fold_toggle(act_list, TB_ACT_TRANSLATE);
        tool_row_fold_toggle(act_list, TB_ACT_REC);
        click(PG_TOOLBAR, PREF_TOOL_FOLD);
        tool_row_drag(list, 1, 0);
        tool_row_toggle(list, 0);
        tool_row_drag(act_list, 1, 0);
        tool_row_toggle(act_list, 0);
        toollist_commit_key(act_list, NULL, TB_ACT_TRANSLATE, true, (TbKey){MOD_ALT, 'T'}, false);
        check(now_ms() - toolbar_start < 1000, "Toolbar edits waited for the busy daemon");
        SetEvent(allow_reload);
        check(elapsed < 1000, "Switch waited for the busy daemon");
        double deadline = now_ms() + 5000;
        while (S.state[HK_CAPTURE] != 1 && now_ms() < deadline) {
            MsgWaitForMultipleObjects(0, NULL, FALSE, 50, QS_ALLINPUT);
            pump();
        }
        check(S.state[HK_CAPTURE] == 1, "Hotkey state did not reach preferences after reload");
        char timing[80];
        int length = wsprintfA(timing, "Busy-daemon switch click: %d ms\r\n", (int)elapsed);
        DWORD written;
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), timing, length, &written, NULL);
    } else {
        check(false, "Could not create the isolated daemon");
    }
    if (thread) {
        SetEvent(allow_reload);
        PostThreadMessageW(GetThreadId(thread), WM_QUIT, 0, 0);
        WaitForSingleObject(thread, INFINITE);
        CloseHandle(thread);
    }
    check(daemon_toolbar.order[0] == T_ELLIPSE && daemon_toolbar.enabled == S.cfg.toolbar.enabled &&
          !(daemon_toolbar.enabled & (1u << T_ELLIPSE)) &&
          daemon_toolbar.folded == S.cfg.toolbar.folded && (daemon_toolbar.folded & (1u << T_MOSAIC)) &&
          daemon_toolbar.action_order[0] == TB_ACT_SAVE &&
          daemon_toolbar.action_enabled == S.cfg.toolbar.action_enabled &&
          !(daemon_toolbar.action_enabled & (1u << TB_ACT_SAVE)) &&
          daemon_toolbar.action_folded == S.cfg.toolbar.action_folded &&
          !(daemon_toolbar.action_folded & (1u << TB_ACT_TRANSLATE)) &&
          (daemon_toolbar.action_folded & (1u << TB_ACT_REC)) && !daemon_toolbar.fold &&
          (daemon_toolbar.action_key_custom & (1u << TB_ACT_TRANSLATE)) &&
          daemon_toolbar.action_key[TB_ACT_TRANSLATE].mod == MOD_ALT &&
          daemon_toolbar.action_key[TB_ACT_TRANSLATE].vk == 'T',
          "Daemon missed the saved toolbar or action edits");
    check(daemon_open_capture, "Daemon did not read the saved switch");
    check(daemon_open_capture_hotkeys_off, "Daemon did not receive open_capture_hotkeys switch off");
    check(daemon_debug_log, "Daemon did not receive debug_log switch on");
    check(daemon_exit_ask_off, "Daemon did not receive exit_ask switch off");
    check(daemon_anno_same_off && daemon_anno_pin_rem_on && daemon_anno_cap_rem_on && daemon_anno_clip_off,
          "Daemon did not receive annotation switch notifications");
    test_daemon = NULL;
    click(PG_GENERAL, IDC_OPEN_CAPTURE_HOTKEYS); /* restore open_capture_hotkeys default */
    click(PG_GENERAL, IDC_DEBUG_LOG); /* restore debug_log default */
    click(PG_CAPTURE, IDC_EXIT_ASK); /* restore exit_ask default */
    click(PG_ANNOTATION, IDC_DEFAULTS); /* restore annotation defaults */
    select_page(PG_TOOLBAR);
    HWND list = GetDlgItem(S.page[PG_TOOLBAR], PREF_TOOL_LIST);
    HWND act_list = GetDlgItem(S.page[PG_TOOLBAR], PREF_ACTION_LIST);
    tool_row_toggle(list, 0); /* restore the ellipse and its original position */
    tool_row_drag(list, 0, 1);
    tool_row_toggle(act_list, 0); /* restore save action and its original position */
    tool_row_drag(act_list, 0, 1);
    click(PG_TOOLBAR, PREF_TOOL_FOLD);
    tool_row_fold_toggle(list, 6);
    tool_row_fold_toggle(act_list, TB_ACT_TRANSLATE);
    tool_row_fold_toggle(act_list, TB_ACT_REC);
    toollist_commit_key(act_list, NULL, TB_ACT_TRANSLATE, false, (TbKey){0, 0}, false);
    CloseHandle(daemon_ready);
    CloseHandle(allow_reload);
}

static void check_layout(int page, int width)
{
    int height = compose_page(page, width, false);
    bool inside = true, text_fits = true;
    for (HWND h = GetWindow(S.page[page], GW_CHILD); h; h = GetWindow(h, GW_HWNDNEXT)) {
        if (!(GetWindowLongPtrW(h, GWL_STYLE) & WS_VISIBLE)) continue;
        RECT r;
        GetWindowRect(h, &r);
        MapWindowPoints(NULL, S.page[page], (POINT *)&r, 2);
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
                char detail[128]; DWORD n;
                int len = wsprintfA(detail, "Text overflow: lang=%d page=%d control=%d width=%d need=%ld have=%ld\r\n",
                                    lang_choice(), page, GetDlgCtrlID(h), width, fit.bottom, r.bottom - r.top);
                WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), detail, len, &n, NULL);
                text_fits = false;
            }
            SelectObject(dc, font);
            ReleaseDC(h, dc);
        }
    }
    check(inside, "A preferences control extends outside its page");
    check(text_fits, "A localized static label is clipped vertically");
}

static void render_window(HWND window, const WCHAR *name)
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

/* The alert is modal: render or auto-confirm it from inside its own loop. */
static const WCHAR *alert_file;
static void CALLBACK render_alert(HWND window, UINT message, UINT_PTR id, DWORD time)
{
    KillTimer(NULL, id);
    HWND shown = FindWindowW(PREF_ALERT_CLASS, NULL);
    if (shown && alert_file)
        render_window(shown, alert_file);
    alert.result = IDOK;
    PostThreadMessageW(GetCurrentThreadId(), WM_NULL, 0, 0);
}

static const WCHAR *pal_render_file;
static int pal_script_mode; /* 0 render+cancel, 1 edit+cancel, 2 full-edit+ok, 3 reset+ok */
static int pal_driven;
static void CALLBACK drive_palette(HWND window, UINT message, UINT_PTR id, DWORD time)
{
    KillTimer(NULL, id);
    HWND shown = FindWindowW(PREF_PALETTE_CLASS, NULL);
    if (shown && pal_render_file) {
        render_window(shown, pal_render_file);
        pal_dlg.result = IDCANCEL;
        PostThreadMessageW(GetCurrentThreadId(), WM_NULL, 0, 0);
        return;
    }
    check(shown != NULL, "Palette dialog window was not open when test timer fired");
    if (!shown) {
        pal_dlg.result = IDCANCEL;
        PostThreadMessageW(GetCurrentThreadId(), WM_NULL, 0, 0);
        return;
    }
    pal_driven++;
    if (pal_script_mode == 1) {
        /* Mutate then cancel: changes must be discarded. */
        mock_color_ok = true;
        mock_color_val = 0x112233u;
        pal_add_interactive(shown, 0);
        mock_color_val = 0x445566u;
        pal_edit_swatch(shown, 0, 0);
        pal_move_color(&pal_dlg.draft, 0, 0, 2);
        pal_remove_color(&pal_dlg.draft, 1, 0);
        pal_dlg.result = IDCANCEL;
    } else if (pal_script_mode == 2) {
        /* Cap at 12, edit, reorder, floor at 1, confirm OK. */
        mock_color_ok = true;
        for (int k = 0; k < 4; k++) {
            mock_color_val = 0x102030u + (uint32_t)(k * 0x010101u);
            pal_add_interactive(shown, 0);
        }
        check(pal_dlg.draft.palette_count == ANNO_PALETTE_MAX, "Palette add did not reach 12-swatch cap");
        check(!pal_add_color(&pal_dlg.draft, 0, 0xABCDEFu), "Palette allowed exceeding 12 swatches");
        mock_color_val = 0x123456u;
        pal_edit_swatch(shown, 0, 0);
        check(pal_dlg.draft.palette[0] == 0x123456u, "Palette swatch edit did not update draft");
        check(pal_move_color(&pal_dlg.draft, 0, 0, 2) && pal_dlg.draft.palette[2] == 0x123456u,
              "Palette reorder did not move swatch cleanly");
        while (pal_dlg.draft.marker_palette_count > ANNO_PALETTE_MIN)
            check(pal_remove_color(&pal_dlg.draft, 1, pal_dlg.draft.marker_palette_count - 1),
                  "Palette remove failed above floor");
        check(pal_dlg.draft.marker_palette_count == ANNO_PALETTE_MIN &&
                  !pal_remove_color(&pal_dlg.draft, 1, 0),
              "Palette allowed deleting below 1-swatch minimum");
        pal_dlg.result = IDOK;
    } else if (pal_script_mode == 3) {
        pal_reset_draft(&pal_dlg.draft);
        pal_dlg.result = IDOK;
    } else {
        pal_dlg.result = IDCANCEL;
    }
    PostThreadMessageW(GetCurrentThreadId(), WM_NULL, 0, 0);
}

static void check_annotation(void)
{
    select_page(PG_ANNOTATION);
    HWND p = S.page[PG_ANNOTATION];
    HWND cb_reedit = GetDlgItem(p, PREF_ANNO_REEDIT);
    HWND cb_quick = GetDlgItem(p, PREF_ANNO_QUICK_MARK);
    HWND cb_cur = GetDlgItem(p, PREF_ANNO_PEN_CURSOR);
    check(GetDlgItem(p, PREF_ANNO_SAME_COLOR) != NULL && GetDlgItem(p, PREF_ANNO_PALETTE_BTN) != NULL &&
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
        check(hb != NULL && htxt[0] != 0, "Annotation page missing ? help button or tooltip text");
    }
    {
        bool was_vis = IsWindowVisible(S.dlg) != 0;
        if (!was_vis)
            ShowWindow(S.dlg, SW_SHOWNOACTIVATE);
        bool same_before = IsDlgButtonChecked(p, PREF_ANNO_SAME_COLOR) == BST_CHECKED;
        HWND hb_same = GetDlgItem(p, PREF_HELP + S_P_ANNO_SAME_COLOR_TIP);
        click(PG_ANNOTATION, PREF_HELP + S_P_ANNO_SAME_COLOR_TIP);
        check(tip_anchor == hb_same && (IsDlgButtonChecked(p, PREF_ANNO_SAME_COLOR) == BST_CHECKED) == same_before,
              "Clicking same-color ? button did not show tip or toggled adjacent checkbox");
        bool clip_before = IsDlgButtonChecked(p, PREF_ANNO_CLIP_SEL) == BST_CHECKED;
        HWND hb_clip = GetDlgItem(p, PREF_HELP + S_P_ANNO_CLIP_SEL_TIP);
        click(PG_ANNOTATION, PREF_HELP + S_P_ANNO_CLIP_SEL_TIP);
        check(tip_anchor == hb_clip && (IsDlgButtonChecked(p, PREF_ANNO_CLIP_SEL) == BST_CHECKED) == clip_before,
              "Clicking clip-selection ? button did not show tip or toggled adjacent switch");
        hide_tip();
        if (!was_vis)
            ShowWindow(S.dlg, SW_HIDE);
    }
    check(IsDlgButtonChecked(p, PREF_ANNO_SAME_COLOR) == BST_CHECKED &&
              SendMessageW(cb_reedit, CB_GETCOUNT, 0, 0) == ANNO_REEDIT_COUNT &&
              SendMessageW(cb_reedit, CB_GETCURSEL, 0, 0) == ANNO_REEDIT_ON &&
              SendMessageW(cb_quick, CB_GETCOUNT, 0, 0) == ANNO_QUICK_COUNT &&
              SendMessageW(cb_quick, CB_GETCURSEL, 0, 0) == ANNO_QUICK_ON &&
              SendMessageW(cb_cur, CB_GETCOUNT, 0, 0) == ANNO_CUR_COUNT &&
              SendMessageW(cb_cur, CB_GETCURSEL, 0, 0) == ANNO_CUR_CROSS_DOT &&
              IsDlgButtonChecked(p, PREF_ANNO_PIN_REMEMBER) == BST_UNCHECKED &&
              IsDlgButtonChecked(p, PREF_ANNO_CAP_REMEMBER) == BST_UNCHECKED &&
              IsDlgButtonChecked(p, PREF_ANNO_CLIP_SEL) == BST_CHECKED &&
              S.cfg.anno_prefs.palette_count == ANNO_PALETTE_DEF &&
              S.cfg.anno_prefs.marker_palette_count == ANNO_PALETTE_MARKER_DEF,
          "Annotation page defaults mismatch");

    /* Toggle all 4 switches + 3 combos and verify INI persistence. */
    click(PG_ANNOTATION, PREF_ANNO_SAME_COLOR);
    choose(PG_ANNOTATION, PREF_ANNO_REEDIT, ANNO_REEDIT_TEXT_ONLY);
    choose(PG_ANNOTATION, PREF_ANNO_QUICK_MARK, ANNO_QUICK_OFF);
    choose(PG_ANNOTATION, PREF_ANNO_PEN_CURSOR, ANNO_CUR_DOT);
    click(PG_ANNOTATION, PREF_ANNO_PIN_REMEMBER);
    click(PG_ANNOTATION, PREF_ANNO_CAP_REMEMBER);
    click(PG_ANNOTATION, PREF_ANNO_CLIP_SEL);
    Config disk;
    config_load(&disk);
    check(!disk.anno_prefs.same_color && disk.anno_prefs.reedit == ANNO_REEDIT_TEXT_ONLY &&
              disk.anno_prefs.quick_mark == ANNO_QUICK_OFF && disk.anno_prefs.pen_cursor == ANNO_CUR_DOT &&
              disk.anno_prefs.pin_remember_tool && disk.anno_prefs.capture_remember_tool &&
              !disk.anno_prefs.clip_selection,
          "Annotation switches or dropdowns did not persist to INI");

    /* Palette dialog: Cancel discards edits. */
    pal_render_file = NULL;
    pal_driven = 0;
    pal_script_mode = 1;
    SetTimer(NULL, 0, 20, drive_palette);
    click(PG_ANNOTATION, PREF_ANNO_PALETTE_BTN);
    check(pal_driven == 1, "Palette dialog Cancel script did not execute");
    config_load(&disk);
    check(S.cfg.anno_prefs.palette_count == ANNO_PALETTE_DEF &&
              S.cfg.anno_prefs.palette[0] == 0xEF4444u &&
              disk.anno_prefs.marker_palette_count == ANNO_PALETTE_MARKER_DEF,
          "Cancelling palette editor modified saved palettes");

    /* Palette dialog: add to 12, edit, reorder, floor to 1, OK saves to INI. */
    pal_driven = 0;
    pal_script_mode = 2;
    SetTimer(NULL, 0, 20, drive_palette);
    click(PG_ANNOTATION, PREF_ANNO_PALETTE_BTN);
    check(pal_driven == 1, "Palette dialog OK script did not execute");
    config_load(&disk);
    check(disk.anno_prefs.palette_count == ANNO_PALETTE_MAX &&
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
    check(disk.anno_prefs.palette_count == ANNO_PALETTE_MAX && disk.anno_prefs.palette[2] == 0x123456u &&
              disk.anno.color_idx == -1 && disk.anno.custom_color == 0x778899u &&
              disk.anno.marker_color == 0x00FFAAu && (disk.anno.tool_color_set & (1u << T_PEN)) &&
              disk.anno.tool_color[T_PEN] == 0xAABBCCu && disk.anno.last_tool == T_ARROW &&
              !lstrcmpW(disk.anno.text_font, L"Segoe UI"),
          "config_set_anno_style clobbered anno_prefs or failed to persist runtime AnnoStyle fields");
    click(PG_ANNOTATION, PREF_ANNO_CLIP_SEL); /* triggers save_settings() from Preferences */
    config_load(&disk);
    check(disk.anno_prefs.clip_selection && disk.anno.color_idx == -1 &&
              disk.anno.marker_color == 0x00FFAAu && disk.anno.tool_color[T_PEN] == 0xAABBCCu &&
              disk.anno.last_tool == T_ARROW && !lstrcmpW(disk.anno.text_font, L"Segoe UI"),
          "Preferences save_settings clobbered runtime AnnoStyle or WIP anno_font");

    /* Palette dialog Reset restores default 8 & 6 palettes on OK. */
    pal_driven = 0;
    pal_script_mode = 3;
    SetTimer(NULL, 0, 20, drive_palette);
    click(PG_ANNOTATION, PREF_ANNO_PALETTE_BTN);
    check(pal_driven == 1, "Palette dialog Reset script did not execute");
    config_load(&disk);
    check(disk.anno_prefs.palette_count == ANNO_PALETTE_DEF &&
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
    check(disk.anno_prefs.same_color && disk.anno_prefs.reedit == ANNO_REEDIT_ON &&
              disk.anno_prefs.quick_mark == ANNO_QUICK_ON && disk.anno_prefs.pen_cursor == ANNO_CUR_CROSS_DOT &&
              !disk.anno_prefs.pin_remember_tool && !disk.anno_prefs.capture_remember_tool &&
              disk.anno_prefs.clip_selection && disk.anno_prefs.palette_count == ANNO_PALETTE_DEF &&
              disk.anno.color_idx == -1,
          "Legacy INI without anno_palette did not preserve defaults or upgrade anno_color_idx=8 to -1");

    WritePrivateProfileStringW(L"Mica", L"anno_palette", L"bad,GGGGGG,12345", path);
    WritePrivateProfileStringW(L"Mica", L"anno_marker_palette", L"nope,112233,bad,#445566", path);
    WritePrivateProfileStringW(L"Mica", L"anno_color_idx", L"5", path);
    config_load(&disk);
    check(disk.anno_prefs.palette_count == ANNO_PALETTE_DEF && disk.anno_prefs.palette[0] == 0xEF4444u &&
              disk.anno_prefs.marker_palette_count == 2 && disk.anno_prefs.marker_palette[0] == 0x112233u &&
              disk.anno_prefs.marker_palette[1] == 0x445566u && disk.anno.color_idx == 5,
          "Malformed palette tokens did not fall back or skip invalid entries cleanly");
    WritePrivateProfileStringW(L"Mica", L"anno_palette", L"112233,445566", path);
    WritePrivateProfileStringW(L"Mica", L"anno_color_idx", L"5", path);
    config_load(&disk);
    check(disk.anno_prefs.palette_count == 2 && disk.anno.color_idx == -1,
          "Out-of-range anno_color_idx against shorter custom palette did not clamp to -1");

    /* Restore clean INI state and verify PG_ANNOTATION Defaults isolation (does not touch other pages or AnnoStyle). */
    choose(PG_GENERAL, IDC_THEME, THEME_DARK);
    choose(PG_ANNOTATION, PREF_ANNO_REEDIT, ANNO_REEDIT_NEVER);
    click(PG_ANNOTATION, PREF_ANNO_PIN_REMEMBER);
    click(PG_ANNOTATION, IDC_DEFAULTS);
    config_load(&disk);
    check(disk.anno_prefs.same_color && disk.anno_prefs.reedit == ANNO_REEDIT_ON &&
              disk.anno_prefs.quick_mark == ANNO_QUICK_ON && disk.anno_prefs.pen_cursor == ANNO_CUR_CROSS_DOT &&
              !disk.anno_prefs.pin_remember_tool && !disk.anno_prefs.capture_remember_tool &&
              disk.anno_prefs.clip_selection && disk.anno_prefs.palette_count == ANNO_PALETTE_DEF &&
              disk.anno_prefs.marker_palette_count == ANNO_PALETTE_MARKER_DEF &&
              disk.theme == THEME_DARK &&
              SendMessageW(cb_reedit, CB_GETCURSEL, 0, 0) == ANNO_REEDIT_ON &&
              IsDlgButtonChecked(p, PREF_ANNO_PIN_REMEMBER) == BST_UNCHECKED,
          "Annotation defaults reset missed fields or modified another page");
    choose(PG_GENERAL, IDC_THEME, THEME_AUTO);
}

static HWND dd_test_cb;
static int dd_script_mode; /* 1 down+down+enter, 2 down+esc, 3 wheel+esc */
static int dd_driven;
static void CALLBACK drive_dropdown(HWND window, UINT message, UINT_PTR id, DWORD time)
{
    KillTimer(NULL, id);
    bool open = dd_test_cb && SendMessageW(dd_test_cb, CB_GETDROPPEDSTATE, 0, 0) != 0;
    check(open, "Dropdown popup was not open when test timer fired");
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

static void check_dropdown(void)
{
    select_page(PG_ANNOTATION);
    HWND cb = GetDlgItem(S.page[PG_ANNOTATION], PREF_ANNO_REEDIT);
    check(cb != NULL && !SendMessageW(cb, CB_GETDROPPEDSTATE, 0, 0) && !ui_dropdown_is_open(cb),
          "Dropdown reported open before opening");
    UiDropdownTheme th;
    pref_dropdown_theme(cb, &th);
    check(th.sep_after == -1, "Non-font dropdown unexpectedly configured a separator");

    HWND pop = ui_dropdown_create_preview(cb, &th, 2);
    check(pop != NULL && SendMessageW(cb, CB_GETDROPPEDSTATE, 0, 0) != 0 && ui_dropdown_is_open(cb),
          "Dropdown preview did not open or report CB_GETDROPPEDSTATE");
    if (pop) {
        RECT crc, prc;
        GetWindowRect(cb, &crc);
        GetWindowRect(pop, &prc);
        MONITORINFO mi = {sizeof mi};
        GetMonitorInfoW(MonitorFromRect(&crc, MONITOR_DEFAULTTONEAREST), &mi);
        int pw = prc.right - prc.left, ph = prc.bottom - prc.top;
        int expect_h = ANNO_REEDIT_COUNT * dip(cb, 30) + 2 * dip(cb, 5);
        check(pw >= (crc.right - crc.left) && pw <= dip(cb, 360) && ph == expect_h,
              "Dropdown preview width or height did not match DPI layout metrics");
        check(prc.left >= mi.rcWork.left && prc.right <= mi.rcWork.right &&
                  prc.top >= mi.rcWork.top && prc.bottom <= mi.rcWork.bottom,
              "Dropdown preview was not clamped inside monitor work area");
        ui_dropdown_destroy_preview(pop);
    }
    check(!SendMessageW(cb, CB_GETDROPPEDSTATE, 0, 0) && !ui_dropdown_is_open(cb),
          "Destroying dropdown preview did not clear open state");

    /* Modal CB_SHOWDROPDOWN + keyboard commit fires CBN_SELCHANGE and persists to INI. */
    dd_test_cb = cb;
    dd_driven = 0;
    dd_script_mode = 1;
    SetTimer(NULL, 0, 20, drive_dropdown);
    SendMessageW(cb, CB_SHOWDROPDOWN, TRUE, 0);
    Config disk;
    config_load(&disk);
    check(dd_driven == 1 && !SendMessageW(cb, CB_GETDROPPEDSTATE, 0, 0) &&
              SendMessageW(cb, CB_GETCURSEL, 0, 0) == ANNO_REEDIT_NEVER &&
              disk.anno_prefs.reedit == ANNO_REEDIT_NEVER,
          "Modal dropdown Enter commit did not update selection or persist CBN_SELCHANGE");

    /* Modal CB_SHOWDROPDOWN + Escape cancels without altering selection. */
    dd_driven = 0;
    dd_script_mode = 2;
    SetTimer(NULL, 0, 20, drive_dropdown);
    SendMessageW(cb, CB_SHOWDROPDOWN, TRUE, 0);
    config_load(&disk);
    check(dd_driven == 1 && !SendMessageW(cb, CB_GETDROPPEDSTATE, 0, 0) &&
              SendMessageW(cb, CB_GETCURSEL, 0, 0) == ANNO_REEDIT_NEVER &&
              disk.anno_prefs.reedit == ANNO_REEDIT_NEVER,
          "Modal dropdown Escape cancel modified selection");
    choose(PG_ANNOTATION, PREF_ANNO_REEDIT, ANNO_REEDIT_ON);

    /* Scrollable font dropdown with recommended-section separator. */
    select_page(PG_GENERAL);
    HWND fcb = GetDlgItem(S.page[PG_GENERAL], PREF_UI_FONT);
    int fcnt = fcb ? (int)SendMessageW(fcb, CB_GETCOUNT, 0, 0) : 0;
    check(fcb != NULL && fcnt > 1, "UI font dropdown missing for separator/scroll test");
    if (fcb && fcnt > 1) {
        UiDropdownTheme fth;
        pref_dropdown_theme(fcb, &fth);
        bool expect_sep = S.ui_font_rec_end > 0 && S.ui_font_rec_end < fcnt - 1;
        check(fth.sep_after == (S.ui_font_rec_end > 0 ? S.ui_font_rec_end : -1),
              "UI font dropdown did not propagate recommended separator index");
        HWND fpop = ui_dropdown_create_preview(fcb, &fth, 1);
        check(fpop != NULL && SendMessageW(fcb, CB_GETDROPPEDSTATE, 0, 0) != 0,
              "UI font dropdown preview failed to open");
        if (fpop) {
            RECT fcrc, fprc;
            GetWindowRect(fcb, &fcrc);
            GetWindowRect(fpop, &fprc);
            MONITORINFO mi = {sizeof mi};
            GetMonitorInfoW(MonitorFromRect(&fcrc, MONITOR_DEFAULTTONEAREST), &mi);
            int fph = fprc.bottom - fprc.top;
            int vis_rows = fcnt < 10 ? fcnt : 10;
            int want_h = vis_rows * dip(fcb, 30) + (expect_sep ? dip(fcb, 9) : 0) + 2 * dip(fcb, 5);
            int work_h = mi.rcWork.bottom - mi.rcWork.top;
            int avail_b = mi.rcWork.bottom - (fcrc.bottom + dip(fcb, 4));
            int avail_a = (fcrc.top - dip(fcb, 4)) - mi.rcWork.top;
            int avail = MAXI(avail_b, avail_a);
            int expect_h = MINI(MINI(want_h, MAXI(dip(fcb, 30) + 2 * dip(fcb, 5), avail)), work_h);
            check(fph == expect_h &&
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
        check(dd_driven == 1 && !SendMessageW(fcb, CB_GETDROPPEDSTATE, 0, 0),
              "Scrollable UI font modal dropdown wheel+Escape did not complete cleanly");
    }
    dd_test_cb = NULL;
}

static bool ctrl_visible(HWND page, int id)
{
    HWND c = GetDlgItem(page, id);
    return c && (GetWindowLongPtrW(c, GWL_STYLE) & WS_VISIBLE) != 0;
}

static void check_translate(HWND window)
{
    select_page(PG_TRANSLATE);
    HWND p = S.page[PG_TRANSLATE];
    check(GetDlgItem(p, PREF_TR_LIST) != NULL && GetDlgItem(p, PREF_TR_ADD_CHAT) != NULL &&
              GetDlgItem(p, PREF_TR_ADD_HTTP) != NULL && GetDlgItem(p, PREF_TR_SRC) != NULL &&
              GetDlgItem(p, PREF_TR_DST) != NULL && GetDlgItem(p, PREF_TR_KEYS) != NULL,
          "Translate page missing list, add buttons, language selectors, or shortcut link");
    int index_row = -1;
    for (int i = 0; i < S.tr_list_count; ++i)
        if (S.tr_items[i].id == TR_INDEX_ID) index_row = i;
    check(index_row >= 0, "Translate service list missing Index");
    if (index_row >= 0) {
        tr_select_row(p, index_row);
        check(ctrl_visible(p, TR_DEFAULT) && !ctrl_visible(p, TR_SAVE), "Index should be a built-in service");
        HWND test = GetDlgItem(p, TR_TEST), languages = GetDlgItem(p, PREF_TR_SRC);
        SetFocus(test);
        int pos = S.scroll[SB_VERT];
        RECT button, below, current;
        GetWindowRect(test, &button);
        GetWindowRect(languages, &below);
        mock_translation = true;
        click(PG_TRANSLATE, TR_TEST);
        check(S.tr_testing && !lstrcmpW(S.tr_status, T(TR_WORKING)), "Test service did not enter working state");
        GetWindowRect(test, &current);
        check(EqualRect(&button, &current) && GetFocus() == test, "Test button moved or lost focus on start");
        DWORD began = GetTickCount();
        while (S.tr_testing && GetTickCount() - began < 2000) {
            pump();
            Sleep(1);
        }
        mock_translation = false;
        GetWindowRect(languages, &current);
        check(!S.tr_testing && wcsstr(S.tr_status, L"Hello!") && EqualRect(&below, &current) &&
                  S.scroll[SB_VERT] == pos && GetFocus() == test,
              "Test result moved the controls, focus, or scroll position");
    }
    int youdao_row = -1;
    for (int i = 0; i < S.tr_list_count; ++i)
        if (S.tr_items[i].id == TR_YOUDAO_ID) youdao_row = i;
    check(youdao_row >= 0, "Translate service list missing built-in Youdao");
    if (youdao_row < 0) return;
    tr_select_row(p, youdao_row);
    check(!ctrl_visible(p, TR_DELETE), "Built-in service should not offer deletion");
    check(ctrl_visible(p, TR_MODEL) && ctrl_visible(p, TR_KEY) && !ctrl_visible(p, TR_AUTH),
          "Official service should expose account and secret fields");
    SetDlgItemTextW(p, TR_KEY, L"fixture-secret");
    SetDlgItemTextW(p, TR_MODEL, L"");
    click(PG_TRANSLATE, TR_TEST);
    check(!S.tr_testing && wcsstr(S.tr_status, T(TR_YOUDAO_APP_ID)),
          "Youdao should identify the missing application ID when only a key is supplied");
    SetDlgItemTextW(p, TR_MODEL, L"app123");
    TrService official = {0};
    check(tr_read_form(p, &official) && !lstrcmpW(official.account, L"app123"),
          "Official service account was not preserved");
    click(PG_TRANSLATE, TR_SAVE);
    check(S.tr_cur.id == TR_YOUDAO_ID && tr_load(TR_YOUDAO_ID, &official) &&
              !lstrcmpW(official.account, L"app123") && !tr_delete(TR_YOUDAO_ID),
          "Saving built-in service lost its fixed ID or account");

    click(PG_TRANSLATE, PREF_TR_ADD_CHAT);
    check(S.tr_is_draft && S.tr_cur.type == TR_CHAT && ctrl_visible(p, TR_NAME) && ctrl_visible(p, TR_URL) &&
              ctrl_visible(p, TR_MODEL) && ctrl_visible(p, TR_KEY) && !ctrl_visible(p, TR_HEADER) &&
              !ctrl_visible(p, TR_OPTIONS),
          "Add AI service did not reveal expected fields or collapse advanced options");
    const int widths[] = {360, 620, 900};
    for (int k = 0; k < COUNTOF(widths); k++)
        check_layout(PG_TRANSLATE, dip(window, widths[k]));

    choose(PG_TRANSLATE, TR_AUTH, TR_AUTH_HEADER);
    check(ctrl_visible(p, TR_HEADER), "Header API Key auth did not show header edit");
    click(PG_TRANSLATE, PREF_TR_ADV_TOGGLE);
    check(S.tr_adv_open && ctrl_visible(p, TR_OPTIONS), "Advanced options toggle did not reveal JSON editor");
    for (int k = 0; k < COUNTOF(widths); k++)
        check_layout(PG_TRANSLATE, dip(window, widths[k]));

    SetDlgItemTextW(p, TR_NAME, L"Test OpenAI");
    SetDlgItemTextW(p, TR_URL, L"https://api.example.com/v1");
    SetDlgItemTextW(p, TR_MODEL, L"gpt-4o-mini");
    SetDlgItemTextW(p, TR_HEADER, L"X-Api-Key");
    SetDlgItemTextW(p, TR_TIMEOUT, L"30");
    WCHAR ep[256] = {0};
    GetDlgItemTextW(p, PREF_TR_ENDPOINT, ep, COUNTOF(ep));
    check(wcsstr(ep, L"/chat/completions") != NULL, "Endpoint preview did not append /chat/completions");

    click(PG_TRANSLATE, TR_SAVE);
    check(!S.tr_is_draft && S.tr_cur.id >= 1, "Saving valid AI service failed");
    int saved_id = S.tr_cur.id;
    TrService disk = {0};
    check(tr_load(saved_id, &disk) && !lstrcmpW(disk.name, L"Test OpenAI"),
          "Saved AI service could not be loaded from translate.ini");

    click(PG_TRANSLATE, TR_DEFAULT);
    int def_id = -1;
    WCHAR src[32], dst[32];
    tr_preferences(&def_id, src, dst, false);
    check(def_id == saved_id && S.tr_default_id == saved_id, "Setting custom AI service as default did not persist");

    alert_file = NULL;
    SetTimer(NULL, 0, 30, render_alert);
    click(PG_TRANSLATE, TR_DELETE);
    check(!tr_load(saved_id, &disk) && S.tr_cur.id == 0, "Deleting custom service did not remove it cleanly");
    tr_make_default(p, 0);

    click(PG_TRANSLATE, PREF_TR_KEYS);
    check(S.active_page == PG_HOTKEYS, "Translate shortcuts link did not jump to Hotkeys");
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, WCHAR *cmd, int show)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    lang_choose(LG_ZH_CN);
    if (wcsstr(GetCommandLineW(), L"--preview"))
        return settings_main(inst, NULL);
    helper_init(inst);
    if (wcsstr(GetCommandLineW(), L"--render")) {
        S.portable = false; /* the installed pages show every control */
        for (int theme = THEME_LIGHT; theme <= THEME_DARK; theme++) {
            config_defaults(&S.cfg);
            S.cfg.theme = theme;
            S.saved = S.cfg;
            HWND window = lang_dialog_create(inst, IDD_SETTINGS, NULL, main_proc);
            KillTimer(window, PREF_PREPARE_TIMER);
            static const WCHAR *const names[PG_COUNT] = {
                [PG_GENERAL] = L"general", [PG_CAPTURE] = L"capture", [PG_ANNOTATION] = L"annotation",
                [PG_TOOLBAR] = L"toolbar", [PG_PIN] = L"pin", [PG_RECORD] = L"record", [PG_PICKER] = L"picker",
                [PG_OCR] = L"ocr", [PG_TRANSLATE] = L"translate", [PG_AGENT] = L"agent",
                [PG_HOTKEYS] = L"hotkeys", [PG_ABOUT] = L"about"};
            for (int page = 0; page < PG_COUNT; page++) {
                WCHAR file[64];
                select_page(page);
                wsprintfW(file, L"%s-%s.bmp", names[page], theme == THEME_LIGHT ? L"light" : L"dark");
                render_window(window, file);
            }
            const WCHAR *mode = theme == THEME_LIGHT ? L"light" : L"dark";
            WCHAR file[64];
            select_page(PG_GENERAL);
            show_tip(GetDlgItem(S.page[PG_GENERAL], PREF_HELP + S_G_OPEN_CAPTURE_NOTE), g_tr[S_G_OPEN_CAPTURE_NOTE], false);
            wsprintfW(file, L"tip-%s.bmp", mode);
            if (tip_anchor)
                render_window(pref_tip, file);
            hide_tip();
            static WCHAR alert_name[64];
            wsprintfW(alert_name, L"alert-%s.bmp", mode);
            alert_file = alert_name;
            SetTimer(NULL, 0, 50, render_alert);
            pref_alert(T(U_CONFIRM), true);
            static WCHAR pal_name[64];
            wsprintfW(pal_name, L"palette-%s.bmp", mode);
            pal_render_file = pal_name;
            SetTimer(NULL, 0, 50, drive_palette);
            pref_palette_editor(&S.cfg.anno_prefs);
            pal_render_file = NULL;
            select_page(PG_ANNOTATION);
            HWND reedit_cb = GetDlgItem(S.page[PG_ANNOTATION], PREF_ANNO_REEDIT);
            if (reedit_cb) {
                UiDropdownTheme dth;
                pref_dropdown_theme(reedit_cb, &dth);
                HWND dpop = ui_dropdown_create_preview(reedit_cb, &dth, 2);
                if (dpop) {
                    pump();
                    DwmFlush();
                    wsprintfW(file, L"dropdown-%s.bmp", mode);
                    render_window(dpop, file);
                    ui_dropdown_destroy_preview(dpop);
                }
            }
            if (theme == THEME_LIGHT) {
                select_page(PG_GENERAL);
                HWND font_cb = GetDlgItem(S.page[PG_GENERAL], PREF_UI_FONT);
                if (font_cb) {
                    UiDropdownTheme fth;
                    pref_dropdown_theme(font_cb, &fth);
                    HWND fpop = ui_dropdown_create_preview(font_cb, &fth, 1);
                    if (fpop) {
                        pump();
                        DwmFlush();
                        render_window(fpop, L"dropdown-font-light.bmp");
                        ui_dropdown_destroy_preview(fpop);
                    }
                }
            }
            DestroyWindow(window);
            pump();
        }
        return 0;
    }
    WCHAR ini[MAX_PATH], stale[MAX_PATH];
    config_path(ini, COUNTOF(ini));
    lstrcpyW(stale, ini);
    wsprintfW(wcsrchr(stale, L'\\') + 1, L"%08lX.tmp", GetCurrentProcessId() ^ 1u);
    HANDLE leftover = CreateFileW(stale, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    check(leftover != INVALID_HANDLE_VALUE, "Could not reserve a stale temporary filename");
    check(config_save(&S.cfg), "A stale temporary filename blocked saving");
    if (leftover != INVALID_HANDLE_VALUE) {
        CloseHandle(leftover);
        check(DeleteFileW(stale), "Save displaced the stale temporary file");
    }
    for (int variant = 0; variant < 2; variant++) {
    S.portable = variant == 0;
    for (int language = 0; language < LG_COUNT; language++) {
        lang_choose(language);
        for (int theme = THEME_LIGHT; theme <= THEME_DARK; theme++) {
            config_defaults(&S.cfg);
            S.cfg.theme = theme;
            S.saved = S.cfg;
            config_save(&S.cfg);
            S.start_page = PG_GENERAL;
            HWND window = lang_dialog_create(inst, IDD_SETTINGS, NULL, main_proc);
            check(window != NULL, "Preferences dialog creation failed");
            if (!window) return 1;
            KillTimer(window, PREF_PREPARE_TIMER);
            for (int page = 0; page < PG_COUNT; page++) {
                select_page(page);
                check(S.active_page == page && S.page[page], "Page navigation failed");
                for (int k = 0; k < PG_COUNT; k++)
                    if (S.page[k])
                        check(((GetWindowLongPtrW(S.page[k], GWL_STYLE) & WS_VISIBLE) != 0) == (k == page),
                              "Inactive page remains visible");
                const int widths[] = {360, 620, 900};
                for (int k = 0; k < COUNTOF(widths); k++)
                    check_layout(page, dip(window, widths[k]));
            }
            DestroyWindow(window);
            pump();
        }
    }
    }
    lang_choose(LG_ZH_CN);
    config_defaults(&S.cfg);
    S.saved = S.cfg;
    config_save(&S.cfg);
    HWND window = lang_dialog_create(inst, IDD_SETTINGS, NULL, main_proc);
    KillTimer(window, PREF_PREPARE_TIMER);
    DWORD dlg_style = (DWORD)GetWindowLongPtrW(window, GWL_STYLE);
    check((dlg_style & (WS_THICKFRAME | WS_MAXIMIZEBOX)) == (WS_THICKFRAME | WS_MAXIMIZEBOX),
          "Preferences dialog missing resizable frame or maximize box");
    RECT wr0, vp0, wr1, vp1;
    GetWindowRect(window, &wr0);
    GetWindowRect(S.viewport, &vp0);
    SetWindowPos(window, NULL, 0, 0, (wr0.right - wr0.left) + dip(window, 140),
                 (wr0.bottom - wr0.top) + dip(window, 110), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    pump();
    GetWindowRect(S.viewport, &vp1);
    check((vp1.right - vp1.left) > (vp0.right - vp0.left) && (vp1.bottom - vp1.top) > (vp0.bottom - vp0.top),
          "Resizing preferences window did not expand the page viewport");
    SetWindowPos(window, NULL, 0, 0, wr0.right - wr0.left, wr0.bottom - wr0.top,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    pump();
    GetWindowRect(S.viewport, &wr1);
    check(wr1.right - wr1.left == vp0.right - vp0.left, "Restoring preferences window size missed viewport reflow");
    check_toolbar();
    check_annotation();
    check_dropdown();
    check_translate(window);
    select_page(PG_ABOUT);
    check(GetDlgItem(S.page[PG_ABOUT], IDC_VERSION) != NULL && GetDlgItem(S.page[PG_ABOUT], IDC_PROJECT) != NULL &&
              GetDlgItem(S.page[PG_ABOUT], IDC_U_VERSION) != NULL && GetDlgItem(S.page[PG_ABOUT], IDC_U_CHECK) != NULL &&
              GetDlgItem(S.page[PG_ABOUT], IDC_U_AUTO) != NULL && GetDlgItem(S.page[PG_ABOUT], IDC_U_AUTO_INSTALL) != NULL,
          "Merged About page missing version, project, or update controls");
    select_page(PG_CAPTURE);
    HWND privacy_mode = GetDlgItem(S.page[PG_CAPTURE], PREF_PRIVACY_MODE);
    check(SendMessageW(privacy_mode, CB_GETCOUNT, 0, 0) == 2 &&
          SendMessageW(privacy_mode, CB_GETCURSEL, 0, 0) == 0, "Privacy mode should default to keywords");
    choose(PG_CAPTURE, PREF_PRIVACY_MODE, 1);
    Config privacy_cfg;
    config_load(&privacy_cfg);
    check(privacy_cfg.privacy_whole_line == 1, "Whole-line privacy setting was not saved");
    click(PG_CAPTURE, IDC_DEFAULTS);
    config_load(&privacy_cfg);
    check(!privacy_cfg.privacy_whole_line && SendMessageW(privacy_mode, CB_GETCURSEL, 0, 0) == 0,
          "Capture defaults should restore keyword privacy mode");
    HWND delay_combo = GetDlgItem(S.page[PG_CAPTURE], PREF_CAPTURE_DELAY);
    check(delay_combo != NULL && SendMessageW(delay_combo, CB_GETCOUNT, 0, 0) == COUNTOF(capture_delay_presets) &&
          SendMessageW(delay_combo, CB_GETCURSEL, 0, 0) == 2,
          "Capture delay should default to 3s");
    choose(PG_CAPTURE, PREF_CAPTURE_DELAY, 4);
    Config delay_cfg;
    config_load(&delay_cfg);
    check(delay_cfg.capture_delay == 10, "Capture delay setting was not saved");
    click(PG_CAPTURE, IDC_DEFAULTS);
    config_load(&delay_cfg);
    check(delay_cfg.capture_delay == 3 && SendMessageW(delay_combo, CB_GETCURSEL, 0, 0) == 2,
          "Capture defaults should restore 3s delay");
    check_switch_latency();
    select_page(PG_PIN);
    check(IsDlgButtonChecked(S.page[PG_PIN], IDC_PIN_FRAME) == BST_CHECKED,
          "Pin shadow and border switch should default to on");
    click(PG_PIN, IDC_PIN_FRAME);
    Config pin_cfg;
    config_load(&pin_cfg);
    check(!pin_cfg.pin_frame, "Pin shadow and border switch did not persist disabled state");
    click(PG_PIN, IDC_DEFAULTS);
    config_load(&pin_cfg);
    check(pin_cfg.pin_frame && IsDlgButtonChecked(S.page[PG_PIN], IDC_PIN_FRAME) == BST_CHECKED,
          "Pin defaults reset did not restore pin shadow and border switch");
    config_set_pin_frame(false);
    click(PG_PIN, IDC_PIN_TEXT);
    config_load(&pin_cfg);
    check(!pin_cfg.pin_frame, "Preferences overwrote external pin shadow and border change");
    SendMessageW(window, WM_ACTIVATE, WA_ACTIVE, 0);
    check(IsDlgButtonChecked(S.page[PG_PIN], IDC_PIN_FRAME) == BST_UNCHECKED,
          "Pin shadow and border switch did not refresh after pin menu change");
    click(PG_PIN, IDC_DEFAULTS);
    config_load(&pin_cfg);
    check(pin_cfg.pin_frame && pin_cfg.pin_text && IsDlgButtonChecked(S.page[PG_PIN], IDC_PIN_FRAME) == BST_CHECKED,
          "Pin defaults reset did not restore external pin shadow and border change");
    choose(PG_RECORD, PREF_REC_FORMAT, REC_FMT_GIF);
    check(!IsWindowEnabled(GetDlgItem(S.page[PG_RECORD], PREF_AUDIO)), "GIF must disable audio selection");
    choose(PG_RECORD, PREF_FPS, 3);
    click(PG_RECORD, PREF_CURSOR);
    Config disk;
    config_load(&disk);
    check(disk.rec_format == REC_FMT_GIF && disk.rec_fps == 60 && disk.rec_cursor == S.cfg.rec_cursor,
          "Recording controls did not persist to the existing configuration");
    choose(PG_RECORD, PREF_REC_FORMAT, REC_FMT_MP4);
    choose(PG_RECORD, PREF_AUDIO, REC_AUD_BOTH);
    check(IsWindowEnabled(GetDlgItem(S.page[PG_RECORD], PREF_AUDIO)), "MP4 must enable audio selection");
    config_load(&disk);
    check(disk.rec_audio == REC_AUD_BOTH, "Audio choice was not saved");
    /* Unified storage-location picker checks across General, Capture, and Record. */
    select_page(PG_GENERAL);
    check(ctrl_visible(S.page[PG_GENERAL], IDC_INI_PATH) && ctrl_visible(S.page[PG_GENERAL], IDC_OPEN_INI) &&
              ctrl_visible(S.page[PG_GENERAL], IDC_OPEN_DIR) &&
              GetWindowLongPtrW(GetDlgItem(S.page[PG_GENERAL], IDC_OPEN_DIR), GWLP_USERDATA) == LOOK_ICON,
          "General config location picker missing path well, open button, or folder icon button");
    {
        /* Font catalog, annotation intern table, and Preferences UI font picker checks. */
        WCHAR clean[LF_FACESIZE];
        check(font_face_sanitize(L"  Segoe UI  ", clean) && !lstrcmpW(clean, L"Segoe UI"),
              "font_face_sanitize did not trim valid face");
        check(!font_face_sanitize(L"@Microsoft YaHei", clean) && !font_face_sanitize(L"Bad\nFace", clean) &&
              !font_face_sanitize(L"   ", clean),
              "font_face_sanitize accepted invalid face");
        static const WCHAR *const kProbeFaces[] = {
            L"Segoe UI", L"Consolas", L"KaiTi", L"SimHei", L"Microsoft YaHei",
            L"Microsoft YaHei UI", L"MicaMissingFontXYZ", L"Segoe UI Symbol",
        };
        font_list_invalidate();
        bool before_cat[COUNTOF(kProbeFaces)];
        for (int i = 0; i < COUNTOF(kProbeFaces); i++)
            before_cat[i] = font_list_installed(kProbeFaces[i]);
        int cat_n = 0;
        const FontEntry *cat = font_list_get(&cat_n);
        check(cat != NULL && cat_n > 0, "font_list_get returned empty font catalog");
        for (int i = 0; i < COUNTOF(kProbeFaces); i++)
            check(font_list_installed(kProbeFaces[i]) == before_cat[i],
                  "font_list_installed parity broke after font_list_get (cross-locale alias regression)");
        check(!before_cat[6] && !before_cat[7], "Missing or denied font reported as installed");
        for (int i = 0; i < cat_n; i++)
            check(cat[i].face[0] != L'@' && lstrcmpiW(cat[i].face, L"Marlett") != 0 &&
                  lstrcmpiW(cat[i].face, L"Webdings") != 0 && lstrcmpiW(cat[i].face, L"Segoe UI Symbol") != 0,
                  "font_list_get included a vertical or denied icon/symbol font");
        int rec_cnt = 0, ord_buf[64];
        int ord_n = font_list_order(true, 2, ord_buf, COUNTOF(ord_buf), &rec_cnt);
        check(ord_n > 0 && rec_cnt > 0 && rec_cnt <= ord_n, "font_list_order(UI) returned no recommended fonts");
        int script_rec = -1;
        int script_n = font_list_order(false, 1, ord_buf, COUNTOF(ord_buf), &script_rec);
        check(script_rec == 0 && script_n >= 0, "font_list_order(script) must report rec_count == 0");

        uint16_t id0 = annot_font_intern(L"");
        uint16_t id1 = annot_font_intern(cat[ord_buf[0]].face);
        uint16_t id2 = annot_font_intern(cat[ord_buf[0]].face);
        uint16_t id_missing = annot_font_intern(L"MicaMissingFontXYZ");
        check(id0 == 0 && id1 > 0 && id1 == id2 && !lstrcmpiW(annot_font_name(id1), cat[ord_buf[0]].face) &&
              !lstrcmpiW(annot_font_resolve(id1), cat[ord_buf[0]].face) &&
              !lstrcmpW(annot_font_resolve(id_missing), ui_font_face()),
              "Annotation font intern/resolve contract failed");

        HWND font_cb = GetDlgItem(S.page[PG_GENERAL], PREF_UI_FONT);
        int font_cnt = font_cb ? (int)SendMessageW(font_cb, CB_GETCOUNT, 0, 0) : 0;
        WCHAR auto_txt[128] = {0}, auto_expect[128] = {0};
        if (font_cb && font_cnt > 0)
            SendMessageW(font_cb, CB_GETLBTEXT, 0, (LPARAM)auto_txt);
        wsprintfW(auto_expect, T(G_FONT_AUTO), T(FONT));
        check(font_cb != NULL && font_cnt > 1 && SendMessageW(font_cb, CB_GETCURSEL, 0, 0) == 0 &&
              !lstrcmpW(auto_txt, auto_expect),
              "UI font combobox missing or default label mismatch");

        /* Prefer picking a non-ASCII (CJK) installed font if available to verify UTF-8 INI round-trip. */
        int pick_idx = -1;
        for (int i = 1; i < S.ui_font_count; i++) {
            bool non_ascii = false;
            for (const WCHAR *q = S.ui_font_items[i]; *q; q++)
                if ((unsigned)*q > 0x7Fu) { non_ascii = true; break; }
            if (non_ascii && lstrcmpiW(S.ui_font_items[i], T(FONT)) != 0) {
                pick_idx = i;
                break;
            }
        }
        if (pick_idx < 0) {
            for (int i = 1; i < S.ui_font_count; i++) {
                if (lstrcmpiW(S.ui_font_items[i], T(FONT)) != 0) {
                    pick_idx = i;
                    break;
                }
            }
        }
        if (pick_idx > 0) {
            uint32_t gen_before = g_ui_font_gen;
            WCHAR picked[LF_FACESIZE];
            lstrcpynW(picked, S.ui_font_items[pick_idx], COUNTOF(picked));
            choose(PG_GENERAL, PREF_UI_FONT, pick_idx);
            config_load(&disk);
            check(!lstrcmpW(S.cfg.ui_font, picked) && !lstrcmpW(disk.ui_font, picked) &&
                  !lstrcmpiW(ui_font_face(), picked) && g_ui_font_gen != gen_before,
                  "Selecting UI font did not persist UTF-8 face or live-update ui_font_face");
            lang_init(ini);
            check(!lstrcmpiW(ui_font_face(), picked), "lang_init did not reload UTF-8 ui_font from INI");
            check_layout(PG_GENERAL, dip(window, 360));
            check_layout(PG_GENERAL, dip(window, 620));
            /* Keep custom UI font set briefly to verify locked-INI rollback and Defaults reset below. */
        }
        Config def_anno;
        config_defaults(&def_anno);
        check(def_anno.anno.number_style == NUM_STYLE_OUTLINE && def_anno.anno.text_font[0] == 0 &&
              def_anno.ui_font[0] == 0,
              "Default AnnoStyle.number_style should be NUM_STYLE_OUTLINE with empty default fonts");
    }
    select_page(PG_CAPTURE);
    HWND save_edit = GetDlgItem(S.page[PG_CAPTURE], IDC_SAVE_DIR);
    check(ctrl_visible(S.page[PG_CAPTURE], IDC_SAVE_DIR) && ctrl_visible(S.page[PG_CAPTURE], IDC_SAVE_PICK) &&
              ctrl_visible(S.page[PG_CAPTURE], PREF_SAVE_OPEN) &&
              GetDlgItem(S.page[PG_CAPTURE], PREF_SCREEN_APPLY) == NULL &&
              GetWindowLongPtrW(GetDlgItem(S.page[PG_CAPTURE], PREF_SAVE_OPEN), GWLP_USERDATA) == LOOK_ICON,
          "Capture location picker missing unified controls or kept stale Apply button");
    WCHAR test_dir[MAX_PATH], quoted_dir[MAX_PATH + 8];
    lstrcpynW(test_dir, ini, COUNTOF(test_dir));
    if (wcsrchr(test_dir, L'\\'))
        *wcsrchr(test_dir, L'\\') = 0;
    wsprintfW(quoted_dir, L"  \"%s\"  ", test_dir);
    SetDlgItemTextW(S.page[PG_CAPTURE], IDC_SAVE_DIR, quoted_dir);
    SendMessageW(save_edit, WM_KEYDOWN, VK_RETURN, 0);
    config_load(&disk);
    check(!lstrcmpW(disk.save_dir, test_dir) && !lstrcmpW(S.cfg.save_dir, test_dir),
          "Capture location picker did not normalize quoted path on Enter");
    SetDlgItemTextW(S.page[PG_CAPTURE], IDC_SAVE_DIR, L"Z:\\Mica-missing-save-folder");
    SendMessageW(save_edit, WM_KEYDOWN, VK_RETURN, 0);
    check(!lstrcmpW(S.cfg.save_dir, test_dir) && style.well_error == save_edit,
          "Invalid screenshot folder was accepted or did not flag error border");
    SendMessageW(save_edit, WM_KEYDOWN, VK_ESCAPE, 0);
    WCHAR restored_dir[MAX_PATH] = {0};
    GetWindowTextW(save_edit, restored_dir, COUNTOF(restored_dir));
    check(!lstrcmpW(restored_dir, test_dir) && style.well_error == NULL,
          "Esc did not revert invalid screenshot folder or clear error border");
    SetDlgItemTextW(S.page[PG_CAPTURE], IDC_SAVE_DIR, L"");
    SendMessageW(save_edit, WM_KEYDOWN, VK_RETURN, 0);
    config_load(&disk);
    check(!*disk.save_dir && !*S.cfg.save_dir, "Clearing screenshot location did not reset to default");

    select_page(PG_RECORD);
    HWND rec_page = S.page[PG_RECORD];
    HWND rec_edit = GetDlgItem(rec_page, IDC_REC_DIR);
    check(ctrl_visible(rec_page, IDC_SAVE_LABEL) && !ctrl_visible(rec_page, IDC_REC_DIR) &&
              ctrl_visible(rec_page, IDC_REC_PICK) && IsWindowEnabled(GetDlgItem(rec_page, IDC_REC_PICK)) &&
              ctrl_visible(rec_page, PREF_REC_OPEN) &&
              GetDlgItem(rec_page, PREF_REC_APPLY) == NULL,
          "Record location picker Follow state mismatch");
    int follow_h = S.page_height[PG_RECORD];
    click(PG_RECORD, PREF_CUSTOM);
    WCHAR rec_init[MAX_PATH] = {0};
    GetWindowTextW(rec_edit, rec_init, COUNTOF(rec_init));
    check(S.custom && ctrl_visible(rec_page, IDC_REC_DIR) && !ctrl_visible(rec_page, IDC_SAVE_LABEL) &&
              !lstrcmpW(rec_init, S.shared_path) && S.page_height[PG_RECORD] == follow_h,
          "Custom recording directory did not swap cleanly in-place without height jump");
    SetDlgItemTextW(rec_page, IDC_REC_DIR, L"Z:\\Mica-missing-test-folder");
    SendMessageW(rec_edit, WM_KEYDOWN, VK_RETURN, 0);
    check(!*S.cfg.rec_dir && style.well_error == rec_edit, "Invalid recording folder was accepted");
    SetDlgItemTextW(rec_page, IDC_REC_DIR, quoted_dir);
    SendMessageW(rec_edit, WM_KEYDOWN, VK_RETURN, 0);
    config_load(&disk);
    check(S.custom && !lstrcmpW(disk.rec_dir, test_dir),
          "Valid quoted recording folder did not persist on Enter");
    click(PG_RECORD, PREF_FOLLOW);
    check(!S.custom && !*S.cfg.rec_dir && ctrl_visible(rec_page, IDC_SAVE_LABEL) &&
              !ctrl_visible(rec_page, IDC_REC_DIR) && S.page_height[PG_RECORD] == follow_h,
          "Following screenshot folder did not clear recording override cleanly");
    click(PG_PICKER, PREF_PICK_FMT + 60);
    config_load(&disk);
    check(!disk.color_hex, "Picker RGB choice was not saved");
    config_set_rec(REC_FMT_GIF, 15, 3, false, true, REC_AUD_MIC);
    choose(PG_GENERAL, IDC_THEME, THEME_DARK);
    config_load(&disk);
    check(disk.rec_format == REC_FMT_GIF && disk.rec_fps == 15 && disk.rec_audio == REC_AUD_MIC,
          "Preferences overwrote recording helper changes");
    SendMessageW(window, WM_ACTIVATE, WA_ACTIVE, 0);
    check(SendDlgItemMessageW(S.page[PG_RECORD], PREF_FPS, CB_GETCURSEL, 0, 0) == 1,
          "Recording controls did not refresh after another helper changed the settings");
    click(PG_RECORD, IDC_DEFAULTS);
    Config defaults;
    config_defaults(&defaults);
    config_load(&disk);
    check(disk.rec_format == defaults.rec_format && disk.rec_fps == defaults.rec_fps &&
          disk.rec_audio == defaults.rec_audio && disk.theme == THEME_DARK,
          "Recording reset changed other pages or missed recording defaults");
    select_page(PG_AGENT);
    check(IsDlgButtonChecked(S.page[PG_AGENT], IDC_CLI_CAPTURE) == BST_CHECKED,
          "CLI capture switch on AI Agent page should default to on");
    click(PG_AGENT, IDC_CLI_CAPTURE);
    config_load(&disk);
    check(!disk.cli_capture, "AI Agent CLI capture switch did not persist to INI");
    click(PG_AGENT, IDC_DEFAULTS);
    config_load(&disk);
    check(disk.cli_capture && IsDlgButtonChecked(S.page[PG_AGENT], IDC_CLI_CAPTURE) == BST_CHECKED,
          "AI Agent defaults reset did not restore CLI capture switch");
    for (int i = 0; i < 6; i++) {
        click(PG_AGENT, PREF_AG_SKILL_BASE + i);
        check(IsDlgButtonChecked(S.page[PG_AGENT], PREF_AG_SKILL_BASE + i) == BST_CHECKED &&
              agent_skill_installed(i), "Toggling AI Agent skill switch did not install SKILL.md");
    }
    click(PG_AGENT, PREF_AG_SKILL_BASE + 2);
    check(IsDlgButtonChecked(S.page[PG_AGENT], PREF_AG_SKILL_BASE + 2) == BST_UNCHECKED &&
          !agent_skill_installed(2), "Unchecking AI Agent skill switch did not remove SKILL.md");
    click(PG_AGENT, PREF_AGENT_INSTALL_ALL);
    for (int i = 0; i < 6; i++) {
        check(IsDlgButtonChecked(S.page[PG_AGENT], PREF_AG_SKILL_BASE + i) == BST_CHECKED &&
              agent_skill_installed(i), "Install all did not install every Agent Skill");
        click(PG_AGENT, PREF_AG_SKILL_BASE + i);
        check(!agent_skill_installed(i), "Agent skill cleanup toggle failed");
    }
    select_page(PG_HOTKEYS);
    check(GetDlgItem(S.page[PG_HOTKEYS], IDC_HK_FIELD1 + HK_DELAY - 1) != NULL &&
          S.cfg.mod[HK_DELAY] == MOD_ALT && S.cfg.vk[HK_DELAY] == VK_F1,
          "Delayed capture hotkey control or default Alt+F1 missing");
    SCROLLINFO info;
    check(scroll_info(SB_VERT, &info), "Hotkeys page has no vertical scrolling");
    scroll_request(SB_VERT, SB_BOTTOM);
    check(S.scroll[SB_VERT] > 0, "Scroll to bottom did not move the page");
    select_page(PG_GENERAL);
    check(S.scroll[SB_VERT] == 0, "Navigation did not reset scroll position");
    HANDLE locked = CreateFileW(ini, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    check(locked != INVALID_HANDLE_VALUE, "Could not lock the test INI for save-failure checks");
    ToolbarLayout locked_before = S.cfg.toolbar;
    tool_row_fold_toggle(GetDlgItem(S.page[PG_TOOLBAR], PREF_TOOL_LIST), 6);
    tool_row_fold_toggle(GetDlgItem(S.page[PG_TOOLBAR], PREF_ACTION_LIST), TB_ACT_REC);
    click(PG_TOOLBAR, PREF_TOOL_FOLD);
    tool_row_toggle(GetDlgItem(S.page[PG_TOOLBAR], PREF_TOOL_LIST), 1);
    tool_row_toggle(GetDlgItem(S.page[PG_TOOLBAR], PREF_ACTION_LIST), 1);
    pump();
    check((S.cfg.toolbar.enabled & (1u << T_ELLIPSE)) != 0 &&
          (S.cfg.toolbar.action_enabled & (1u << TB_ACT_SAVE)) != 0 &&
          S.cfg.toolbar.folded == locked_before.folded &&
          S.cfg.toolbar.action_folded == locked_before.action_folded && S.cfg.toolbar.fold,
          "Failed save changed the annotation toolbar");
    check(IsDlgButtonChecked(S.page[PG_TOOLBAR], PREF_TOOL_FOLD) == BST_CHECKED,
          "Failed save did not restore the fold toolbar switch");
    choose(PG_GENERAL, IDC_THEME, THEME_LIGHT);
    pump();
    check(S.cfg.theme == THEME_DARK && S.saved.theme == THEME_DARK,
          "Failed save did not restore the last saved setting");
    choose(PG_ANNOTATION, PREF_ANNO_REEDIT, ANNO_REEDIT_NEVER);
    click(PG_ANNOTATION, PREF_ANNO_SAME_COLOR);
    pump();
    check(S.cfg.anno_prefs.reedit == ANNO_REEDIT_ON && S.saved.anno_prefs.reedit == ANNO_REEDIT_ON &&
              S.cfg.anno_prefs.same_color && S.saved.anno_prefs.same_color,
          "Failed save did not roll back annotation dropdown or checkbox");
    {
        WCHAR kept_font[LF_FACESIZE];
        lstrcpynW(kept_font, S.saved.ui_font, COUNTOF(kept_font));
        choose(PG_GENERAL, PREF_UI_FONT, kept_font[0] ? 0 : 1);
        pump();
        check(!lstrcmpW(S.cfg.ui_font, kept_font) && !lstrcmpW(S.saved.ui_font, kept_font),
              "Failed save did not roll back UI font selection");
    }
    set_language(LG_EN);
    pump();
    check(lang_choice() == LG_ZH_CN && !S.reopen, "Failed language save changed the active language");
    if (locked != INVALID_HANDLE_VALUE) CloseHandle(locked);
    DWORD attributes = GetFileAttributesW(ini);
    check(SetFileAttributesW(ini, attributes | FILE_ATTRIBUTE_READONLY), "Could not make the test INI read-only");
    bool previous = S.cfg.open_capture;
    click(PG_GENERAL, IDC_OPEN_CAPTURE);
    pump();
    check((IsDlgButtonChecked(S.page[PG_GENERAL], IDC_OPEN_CAPTURE) == BST_CHECKED) == previous &&
          S.cfg.open_capture == previous && S.saved.open_capture == previous && config_load(&disk) && disk.open_capture == previous,
          "Clicking a read-only switch did not roll back the control and preserve the INI");
    check(SetFileAttributesW(ini, attributes), "Could not restore test INI attributes");
    click(PG_GENERAL, IDC_OPEN_CAPTURE_HOTKEYS);
    config_load(&disk);
    check(disk.open_capture && !disk.open_capture_hotkeys,
          "Background hotkeys sub-switch did not persist disabled state");
    lang_choose(LG_AUTO);
    click(PG_GENERAL, IDC_DEFAULTS);
    config_load(&disk);
    check(!disk.open_capture && disk.open_capture_hotkeys &&
              !disk.ui_font[0] && !S.cfg.ui_font[0] && !lstrcmpW(ui_font_face(), T(FONT)) &&
              SendDlgItemMessageW(S.page[PG_GENERAL], PREF_UI_FONT, CB_GETCURSEL, 0, 0) == 0 &&
              IsDlgButtonChecked(S.page[PG_GENERAL], IDC_OPEN_CAPTURE) == BST_UNCHECKED &&
              IsDlgButtonChecked(S.page[PG_GENERAL], IDC_OPEN_CAPTURE_HOTKEYS) == BST_CHECKED &&
              !IsWindowEnabled(GetDlgItem(S.page[PG_GENERAL], IDC_OPEN_CAPTURE_HOTKEYS)),
          "General defaults reset did not restore open_capture, background hotkeys, and UI font");
    DestroyWindow(window);
    pump();
    char result[96]; DWORD n;
    int length = wsprintfA(result, "%d checks, %d failures\r\n", checks, failures);
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), result, length, &n, NULL);
    return failures ? 1 : 0;
}
