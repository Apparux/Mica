/* Toolbar tab, reorder, fold/More, and custom shortcut checks. */
#include "pref_test.h"

int pt_action_row(int act)
{
    for (int i = 0; i < TB_ACT_COUNT; i++)
        if (g_pref.cfg.toolbar.action_order[i] == act)
            return i;
    return -1;
}

void pt_tool_tab_click(HWND page, int tab)
{
    HWND tabs = GetDlgItem(page, PREF_TOOL_TABS);
    RECT rc;
    GetClientRect(tabs, &rc);
    int x = tab == 0 ? rc.right / 4 : (rc.right * 3) / 4;
    LPARAM pos = MAKELPARAM(x, rc.bottom / 2);
    SendMessageW(tabs, WM_LBUTTONDOWN, MK_LBUTTON, pos);
    SendMessageW(tabs, WM_LBUTTONUP, 0, pos);
}

void pt_tool_row_set_seg(HWND list, int row, int part)
{
    int rh = pref_toollist_row_height(list);
    RECT rc;
    GetClientRect(list, &rc);
    RECT r = {0, row * rh, rc.right, (row + 1) * rh};
    RECT sr = pref_toollist_state_rect(list, r), mr = pref_toollist_more_rect(list, r);
    pt_check(pref_toollist_hit_part(list, row, (sr.left + sr.right) / 2) == HIT_STATE &&
             pref_toollist_hit_part(list, row, (mr.left + mr.right) / 2) == HIT_MORE,
             "Toolbar row status button or menu button hit area mismatch");
    pref_toollist_set_part(list, row, part);
}

void pt_tool_row_move_btn(HWND list, int row, bool down)
{
    pref_toollist_set_part(list, row, down ? HIT_DOWN : HIT_UP);
}

void pt_tool_row_toggle(HWND list, int row)
{
    int item = pref_list_order(list)[row];
    bool en = (*pref_list_enabled(list) & (1u << item)) != 0;
    pt_tool_row_set_seg(list, row, en ? HIT_SEG_OFF : HIT_SEG_BAR);
}

void pt_tool_row_fold_toggle(HWND list, int row)
{
    int item = pref_list_order(list)[row];
    bool fd = (*pref_list_folded(list) & (1u << item)) != 0;
    pt_tool_row_set_seg(list, row, fd ? HIT_SEG_BAR : HIT_SEG_MORE);
}

void pt_tool_row_drag(HWND list, int from, int to)
{
    int rh = pref_toollist_row_height(list);
    int y0 = from * rh + rh / 2, y1 = to * rh + rh / 2;
    int kick = y0 + (to >= from ? pref_dip(list, 6) : -pref_dip(list, 6));
    SendMessageW(list, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(pref_dip(list, 30), y0));
    SendMessageW(list, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(pref_dip(list, 30), kick));
    SendMessageW(list, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(pref_dip(list, 30), y1));
    SendMessageW(list, WM_LBUTTONUP, 0, MAKELPARAM(pref_dip(list, 30), y1));
}

void pt_tool_key(HWND list, UINT vk, bool alt)
{
    SendMessageW(list, alt ? WM_SYSKEYDOWN : WM_KEYDOWN, vk, alt ? (1L << 29) : 0);
}

void pt_check_toolbar(void)
{
    pref_select_page(PG_TOOLBAR);
    HWND page = g_pref.page[PG_TOOLBAR], list = GetDlgItem(page, PREF_TOOL_LIST);
    HWND act_list = GetDlgItem(page, PREF_ACTION_LIST);
    HWND preview = GetDlgItem(page, PREF_TOOL_PREVIEW);
    HWND tabs = GetDlgItem(page, PREF_TOOL_TABS);
    pt_check(list != NULL && act_list != NULL && preview != NULL && tabs != NULL &&
             GetDlgItem(page, PREF_TOOL_FOLD) != NULL,
             "Toolbar preview, tabs, fold, tool list, or action list control missing");
    pt_check((GetWindowLongPtrW(list, GWL_STYLE) & WS_VISIBLE) != 0 &&
             (GetWindowLongPtrW(act_list, GWL_STYLE) & WS_VISIBLE) == 0,
             "Initial toolbar tab visibility mismatch");
    pt_check(IsDlgButtonChecked(page, PREF_TOOL_FOLD) == BST_CHECKED && g_pref.cfg.toolbar.fold,
             "Fold toolbar switch did not default to checked");
    pt_click(PG_TOOLBAR, PREF_TOOL_FOLD);
    Config disk;
    config_load(&disk);
    pt_check(!disk.toolbar.fold, "Fold toolbar switch did not persist disabled state");
    pt_click(PG_TOOLBAR, PREF_TOOL_FOLD);
    config_load(&disk);
    pt_check(disk.toolbar.fold, "Fold toolbar switch did not persist re-enabled state");

    unsigned def_tools_more = 0;
    for (int t = T_NUMBER; t <= T_LAST; t++)
        def_tools_more |= 1u << t;
    unsigned def_act_more = (1u << TB_ACT_TRANSLATE) | (1u << TB_ACT_OCRCOPY) | (1u << TB_ACT_BEAUTIFY);
    pt_check(disk.toolbar.folded == def_tools_more && disk.toolbar.action_folded == def_act_more &&
             !(disk.toolbar.action_folded & ((1u << TB_ACT_PIN) | (1u << TB_ACT_SAVE) |
                                             (1u << TB_ACT_OCR) | (1u << TB_ACT_LONG) | (1u << TB_ACT_REC) |
                                             (1u << TB_ACT_GIF) | (1u << TB_ACT_PRIVACY) |
                                             (1u << TB_ACT_CLOSE) | (1u << TB_ACT_COPY))),
             "Default More-menu fold masks missed keeping OCR/Long/Record/GIF/Privacy/Close/Copy unfolded");

    pt_tool_row_set_seg(list, 6, HIT_SEG_MORE); /* fold mosaic */
    pt_tool_tab_click(page, 1);
    pt_check(g_pref.toolbar_tab == 1 && (GetWindowLongPtrW(act_list, GWL_STYLE) & WS_VISIBLE) != 0 &&
             (GetWindowLongPtrW(list, GWL_STYLE) & WS_VISIBLE) == 0,
             "Switching to action tab did not toggle list visibility");
    pt_tool_row_set_seg(act_list, pt_action_row(TB_ACT_REC), HIT_SEG_MORE); /* fold record */
    pt_tool_row_set_seg(act_list, pt_action_row(TB_ACT_TRANSLATE), HIT_SEG_BAR); /* unfold translate */
    config_load(&disk);
    pt_check(disk.toolbar.folded == (def_tools_more | (1u << T_MOSAIC)) &&
             disk.toolbar.action_folded == ((def_act_more & ~(1u << TB_ACT_TRANSLATE)) | (1u << TB_ACT_REC)),
             "Segmented Bar/More toggles did not persist");

    /* Hover up/down micro-buttons reorder items cleanly. */
    pt_tool_row_move_btn(act_list, 1, false); /* move OCR (row 1) to 0 */
    config_load(&disk);
    pt_check(disk.toolbar.action_order[0] == TB_ACT_OCR && disk.toolbar.action_order[1] == TB_ACT_TRANSLATE,
             "Hover up button did not move action up");
    pt_tool_row_move_btn(act_list, 0, true); /* move OCR back to 1 */
    config_load(&disk);
    pt_check(disk.toolbar.action_order[0] == TB_ACT_TRANSLATE && disk.toolbar.action_order[1] == TB_ACT_OCR,
             "Hover down button did not move action down");

    /* Preview bar renders slots and clicking a main-bar tool jumps back to tab 0. */
    HDC pdc = GetDC(preview);
    if (pdc) {
        pref_paint_control(preview, pdc, pref_draw_tool_preview);
        ReleaseDC(preview, pdc);
    }
    ToolPreviewState *pst = (ToolPreviewState *)GetWindowLongPtrW(preview, GWLP_USERDATA);
    pt_check(pst && pst->nslots > 0, "Live toolbar preview produced no clickable slots");
    if (pst && pst->nslots > 0) {
        POINT pt = {(pst->slots[0].rc.left + pst->slots[0].rc.right) / 2,
                    (pst->slots[0].rc.top + pst->slots[0].rc.bottom) / 2};
        SendMessageW(preview, WM_LBUTTONUP, 0, MAKELPARAM(pt.x, pt.y));
        pt_check(g_pref.toolbar_tab == 0, "Clicking a tool in live preview did not switch to tools tab");
    }

    for (int i = 0; i < T_LAST; i++)
        if (g_pref.cfg.toolbar.folded & (1u << g_pref.cfg.toolbar.order[i]))
            pt_tool_row_set_seg(list, i, HIT_SEG_BAR);
    for (int i = 0; i < TB_ACT_COUNT; i++)
        if (g_pref.cfg.toolbar.action_folded & (1u << g_pref.cfg.toolbar.action_order[i]))
            pt_tool_row_set_seg(act_list, i, HIT_SEG_BAR);
    config_load(&disk);
    pt_check(!disk.toolbar.folded && !disk.toolbar.action_folded,
             "Setting all items to Bar did not persist empty fold masks");

    pt_tool_row_set_seg(list, 1, HIT_SEG_OFF); /* disable ellipse */
    pt_tool_row_drag(list, 1, 0); /* drag ellipse to first slot */
    config_load(&disk);
    pt_check(disk.toolbar.order[0] == T_ELLIPSE && disk.toolbar.order[1] == T_RECT &&
             !(disk.toolbar.enabled & (1u << T_ELLIPSE)), "Disabled tool lost its order or enabled state on disk");

    /* Canceling a drag with Esc must keep the existing order. */
    int rh = pref_toollist_row_height(list);
    SendMessageW(list, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(pref_dip(list, 30), rh / 2));
    SendMessageW(list, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(pref_dip(list, 30), rh / 2 + pref_dip(list, 8)));
    SendMessageW(list, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(pref_dip(list, 30), 2 * rh + rh / 2));
    SendMessageW(list, WM_KEYDOWN, VK_ESCAPE, 0);
    SendMessageW(list, WM_LBUTTONUP, 0, MAKELPARAM(pref_dip(list, 30), 2 * rh + rh / 2));
    pt_check(g_pref.cfg.toolbar.order[0] == T_ELLIPSE, "Canceling tool drag with Esc changed the order");

    for (int i = 0; i < T_LAST; i++)
        pt_tool_key(list, VK_DOWN, false);
    pt_tool_key(list, VK_DOWN, true); /* Alt+Down at last row must be a no-op */
    pt_check(g_pref.cfg.toolbar.order[T_LAST - 1] == T_LENS, "Last tool can move past the list");

    for (int i = 1; i < T_LAST; i++)
        pt_tool_row_set_seg(list, i, HIT_SEG_OFF);
    config_load(&disk);
    pt_check(!disk.toolbar.enabled, "All annotation tools can be disabled");

    for (int i = 0; i < T_LAST; i++)
        pt_tool_key(list, VK_UP, false);
    pt_tool_key(list, VK_SPACE, false); /* re-enable ellipse at row 0 */
    pt_tool_key(list, VK_RIGHT, false); /* switch row 0 to More via keyboard */
    pt_check((g_pref.cfg.toolbar.enabled & (1u << T_ELLIPSE)) && (g_pref.cfg.toolbar.folded & (1u << T_ELLIPSE)),
             "Right arrow did not move focused tool to More");
    pt_tool_key(list, VK_LEFT, false); /* back to Bar */
    pt_tool_key(list, VK_DOWN, true); /* Alt+Down back to row 1 */
    config_load(&disk);
    pt_check(disk.toolbar.enabled == (1u << T_ELLIPSE) && !(disk.toolbar.folded & (1u << T_ELLIPSE)) &&
             disk.toolbar.order[1] == T_ELLIPSE && disk.toolbar.order[0] == T_RECT,
             "Re-enabling or moving a tool changed another tool");

    /* Right-side action list: toggle, drag, Esc cancel, disable all, keyboard reorder/toggle. */
    pt_tool_tab_click(page, 1);
    pt_tool_row_set_seg(act_list, 1, HIT_SEG_OFF); /* disable ocr */
    pt_tool_row_drag(act_list, 1, 0); /* drag ocr to first slot */
    config_load(&disk);
    pt_check(disk.toolbar.action_order[0] == TB_ACT_OCR && disk.toolbar.action_order[1] == TB_ACT_TRANSLATE &&
             !(disk.toolbar.action_enabled & (1u << TB_ACT_OCR)),
             "Disabled action lost its order or enabled state on disk");

    int arh = pref_toollist_row_height(act_list);
    SendMessageW(act_list, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(pref_dip(act_list, 30), arh / 2));
    SendMessageW(act_list, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(pref_dip(act_list, 30), arh / 2 + pref_dip(act_list, 8)));
    SendMessageW(act_list, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(pref_dip(act_list, 30), 2 * arh + arh / 2));
    SendMessageW(act_list, WM_KEYDOWN, VK_ESCAPE, 0);
    SendMessageW(act_list, WM_LBUTTONUP, 0, MAKELPARAM(pref_dip(act_list, 30), 2 * arh + arh / 2));
    pt_check(g_pref.cfg.toolbar.action_order[0] == TB_ACT_OCR, "Canceling action drag with Esc changed the order");

    for (int i = 0; i < TB_ACT_COUNT; i++)
        pt_tool_key(act_list, VK_DOWN, false);
    pt_tool_key(act_list, VK_DOWN, true);
    pt_check(g_pref.cfg.toolbar.action_order[TB_ACT_COUNT - 1] == TB_ACT_COPY, "Last action can move past the list");

    for (int i = 1; i < TB_ACT_COUNT; i++)
        pt_tool_row_set_seg(act_list, i, HIT_SEG_OFF);
    config_load(&disk);
    pt_check(!disk.toolbar.action_enabled, "All right-side actions can be disabled");

    for (int i = 0; i < TB_ACT_COUNT; i++)
        pt_tool_key(act_list, VK_UP, false);
    pt_tool_key(act_list, VK_SPACE, false); /* re-enable ocr at row 0 */
    pt_tool_key(act_list, VK_DOWN, true); /* Alt+Down back to row 1 */
    config_load(&disk);
    pt_check(disk.toolbar.action_enabled == (1u << TB_ACT_OCR) && disk.toolbar.action_order[1] == TB_ACT_OCR &&
             disk.toolbar.action_order[0] == TB_ACT_TRANSLATE, "Re-enabling or moving an action changed another action");

    pt_tool_tab_click(page, 0);
    pt_click(PG_TOOLBAR, IDC_DEFAULTS);
    ToolbarLayout restored = g_pref.cfg.toolbar;
    config_load(&disk);
    unsigned all = (1u << T_COUNT) - 2;
    unsigned all_act = (1u << TB_ACT_COUNT) - 1u;
    static const uint8_t kDefActionOrder[TB_ACT_COUNT] = {
        TB_ACT_TRANSLATE, TB_ACT_OCR, TB_ACT_OCRCOPY, TB_ACT_LONG, TB_ACT_REC,
        TB_ACT_GIF, TB_ACT_PRIVACY, TB_ACT_BEAUTIFY, TB_ACT_PIN, TB_ACT_SAVE,
        TB_ACT_CLOSE, TB_ACT_COPY,
    };
    bool ordered = true, act_ordered = true;
    for (int i = 0; i < T_LAST; i++)
        ordered = ordered && disk.toolbar.order[i] == i + T_RECT;
    for (int i = 0; i < TB_ACT_COUNT; i++)
        act_ordered = act_ordered && disk.toolbar.action_order[i] == kDefActionOrder[i];
    pt_check(ordered && disk.toolbar.enabled == all && disk.toolbar.fold &&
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
    pt_check(disk.toolbar.enabled == restored.enabled && disk.toolbar.action_enabled == restored.action_enabled &&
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
    pt_check(disk.toolbar.order[0] == T_PEN && disk.toolbar.order[1] == T_ELLIPSE &&
             disk.toolbar.order[2] == T_RECT && disk.toolbar.order[T_LAST - 1] == T_LENS &&
             disk.toolbar.enabled == (all & ~(1u << T_PEN)) &&
             disk.toolbar.folded == (1u << T_RECT) &&
             disk.toolbar.action_order[0] == TB_ACT_SAVE && disk.toolbar.action_order[1] == TB_ACT_OCR &&
             disk.toolbar.action_order[2] == TB_ACT_TRANSLATE &&
             disk.toolbar.action_order[TB_ACT_COUNT - 3] == TB_ACT_PIN &&
             disk.toolbar.action_order[TB_ACT_COUNT - 2] == TB_ACT_CLOSE &&
             disk.toolbar.action_order[TB_ACT_COUNT - 1] == TB_ACT_COPY &&
             disk.toolbar.action_enabled == (all_act & ~(1u << TB_ACT_SAVE)) &&
             disk.toolbar.action_folded == ((1u << TB_ACT_REC) | (1u << TB_ACT_BEAUTIFY)) && !disk.toolbar.fold,
             "Partial or repeated toolbar/action entries corrupted the order or fold setting");

    WritePrivateProfileStringW(L"Mica", L"toolbar_ver", NULL, path);
    WritePrivateProfileStringW(L"Mica", L"toolbar_actions",
                               L"pin,save,translate,ocr,ocrcopy,long,rec,gif,privacy", path);
    WritePrivateProfileStringW(L"Mica", L"toolbar_actions_more", L"translate,ocrcopy,gif", path);
    WritePrivateProfileStringW(L"Mica", L"toolbar_fold", L"1", path);
    config_load(&disk);
    pt_check(!(disk.toolbar.action_folded & (1u << TB_ACT_GIF)) && disk.toolbar.action_folded == def_act_more &&
             !memcmp(disk.toolbar.action_order, kDefActionOrder, sizeof kDefActionOrder),
             "Legacy toolbar upgrade did not unfold GIF or migrate Pin/Save to the right end");
    disk.toolbar.action_folded |= 1u << TB_ACT_GIF;
    config_save(&disk);
    config_load(&disk);
    pt_check((disk.toolbar.action_folded & (1u << TB_ACT_GIF)) != 0,
             "Manually re-folding GIF after upgrade was not preserved");

    /* Upgrading a toolbar_ver=3 INI lacking close/copy preserves custom order and appends them enabled/unfolded. */
    WritePrivateProfileStringW(L"Mica", L"toolbar_ver", L"3", path);
    WritePrivateProfileStringW(L"Mica", L"toolbar_actions",
                               L"pin,save,translate,ocr,ocrcopy,long,rec,gif,privacy,beautify", path);
    WritePrivateProfileStringW(L"Mica", L"toolbar_actions_more", L"translate,ocrcopy,beautify", path);
    WritePrivateProfileStringW(L"Mica", L"toolbar_fold", L"1", path);
    config_load(&disk);
    pt_check(disk.toolbar.action_order[0] == TB_ACT_PIN && disk.toolbar.action_order[1] == TB_ACT_SAVE &&
             disk.toolbar.action_order[TB_ACT_COUNT - 2] == TB_ACT_CLOSE &&
             disk.toolbar.action_order[TB_ACT_COUNT - 1] == TB_ACT_COPY &&
             (disk.toolbar.action_enabled & ((1u << TB_ACT_CLOSE) | (1u << TB_ACT_COPY))) ==
                 ((1u << TB_ACT_CLOSE) | (1u << TB_ACT_COPY)) &&
             !(disk.toolbar.action_folded & ((1u << TB_ACT_CLOSE) | (1u << TB_ACT_COPY))),
             "toolbar_ver=3 INI missing close/copy did not append them enabled and unfolded");

    /* With toolbar_ver=3, intentionally moving Pin/Save to the front persists and renders in preview. */
    pt_click(PG_TOOLBAR, IDC_DEFAULTS);
    pt_tool_tab_click(page, 1);
    pt_tool_row_drag(act_list, pt_action_row(TB_ACT_PIN), 0);
    pt_tool_row_drag(act_list, pt_action_row(TB_ACT_SAVE), 1);
    config_load(&disk);
    pt_check(disk.toolbar.action_order[0] == TB_ACT_PIN && disk.toolbar.action_order[1] == TB_ACT_SAVE,
             "Intentional Pin/Save reordering did not persist across toolbar_ver=3 reload");
    pdc = GetDC(preview);
    if (pdc) {
        pref_paint_control(preview, pdc, pref_draw_tool_preview);
        ReleaseDC(preview, pdc);
    }
    if (pst) {
        int first_act = -1, close_slot = -1, copy_slot = -1;
        for (int i = 0; i < pst->nslots; i++) {
            if (pst->slots[i].actions) {
                if (first_act < 0)
                    first_act = i;
                if (pst->slots[i].item == TB_ACT_CLOSE)
                    close_slot = i;
                if (pst->slots[i].item == TB_ACT_COPY)
                    copy_slot = i;
            }
        }
        pt_check(first_act >= 0 && first_act + 1 < pst->nslots &&
                 pst->slots[first_act].item == TB_ACT_PIN &&
                 pst->slots[first_act + 1].item == TB_ACT_SAVE &&
                 close_slot >= 0 && copy_slot >= 0,
                 "Live preview did not reflect reordered Pin/Save or Close/Copy slots");
        if (copy_slot >= 0) {
            pt_tool_tab_click(page, 0);
            POINT cpt = {(pst->slots[copy_slot].rc.left + pst->slots[copy_slot].rc.right) / 2,
                         (pst->slots[copy_slot].rc.top + pst->slots[copy_slot].rc.bottom) / 2};
            SendMessageW(preview, WM_LBUTTONUP, 0, MAKELPARAM(cpt.x, cpt.y));
            ToolListState *alst_tmp = (ToolListState *)GetWindowLongPtrW(act_list, GWLP_USERDATA);
            pt_check(g_pref.toolbar_tab == 1 && alst_tmp && alst_tmp->focus_row == pt_action_row(TB_ACT_COPY),
                     "Clicking Copy in live preview did not switch to action tab and focus Copy row");
        }
    }

    /* Reordering, folding, and disabling Close/Copy persist through INI and daemon unpacking. */
    pt_click(PG_TOOLBAR, IDC_DEFAULTS);
    pt_tool_tab_click(page, 1);
    pt_tool_row_drag(act_list, pt_action_row(TB_ACT_COPY), pt_action_row(TB_ACT_CLOSE));
    pt_tool_row_drag(act_list, pt_action_row(TB_ACT_COPY), pt_action_row(TB_ACT_SAVE));
    pt_tool_row_set_seg(act_list, pt_action_row(TB_ACT_CLOSE), HIT_SEG_MORE);
    pt_tool_row_set_seg(act_list, pt_action_row(TB_ACT_COPY), HIT_SEG_OFF);
    config_load(&disk);
    pt_check(disk.toolbar.action_order[pt_action_row(TB_ACT_COPY)] == TB_ACT_COPY &&
             pt_action_row(TB_ACT_COPY) < pt_action_row(TB_ACT_SAVE) &&
             pt_action_row(TB_ACT_SAVE) < pt_action_row(TB_ACT_CLOSE) &&
             (disk.toolbar.action_folded & (1u << TB_ACT_CLOSE)) &&
             !(disk.toolbar.action_enabled & (1u << TB_ACT_COPY)),
             "Reordering, folding, or disabling Close/Copy did not persist to INI");
    {
        uint64_t apacked = 0;
        for (int i = TB_ACT_COUNT - 1; i >= 0; i--) {
            unsigned act = g_pref.cfg.toolbar.action_order[i];
            unsigned entry = act | ((g_pref.cfg.toolbar.action_enabled & (1u << act)) ? 16u : 0u);
            apacked = (apacked << 5) | entry;
        }
        uint64_t mpacked = ((uint64_t)(g_pref.cfg.toolbar.folded >> T_RECT) & ((1ULL << T_LAST) - 1)) |
                           ((uint64_t)(g_pref.cfg.toolbar.action_folded & ((1u << TB_ACT_COUNT) - 1u)) << 16);
        ToolbarLayout ipc_copy = g_pref.cfg.toolbar;
        ipc_copy.action_enabled = ~0u;
        ipc_copy.action_folded = 0;
        memset(ipc_copy.action_order, 0, sizeof ipc_copy.action_order);
        pt_check(settings_read_toolbar_actions(&ipc_copy, apacked) &&
                 settings_read_toolbar_more(&ipc_copy, mpacked) &&
                 !memcmp(ipc_copy.action_order, disk.toolbar.action_order, sizeof ipc_copy.action_order) &&
                 ipc_copy.action_enabled == disk.toolbar.action_enabled &&
                 ipc_copy.action_folded == disk.toolbar.action_folded,
                 "Daemon IPC unpacking missed reordered/folded/disabled Close and Copy");
    }
    pt_tool_tab_click(page, 0);

    /* Customizable toolbar shortcuts + dynamic Ctrl+1..9 order-following. */
    pt_click(PG_TOOLBAR, IDC_DEFAULTS);
    ToolbarKeys tk;
    toolbar_resolve_keys(&g_pref.cfg.toolbar, &tk);
    pt_check(tk.tool[T_RECT].mod == MOD_CONTROL && tk.tool[T_RECT].vk == '1' &&
             tk.tool[T_ELLIPSE].mod == MOD_CONTROL && tk.tool[T_ELLIPSE].vk == '2' &&
             tk.tool[T_NUMBER].mod == MOD_CONTROL && tk.tool[T_NUMBER].vk == '9' &&
             tk.tool[T_SPOT].vk == 0 && tk.tool[T_LENS].vk == 0 &&
             (tk.tool_auto & (1u << T_RECT)) && !(tk.tool_auto & (1u << T_SPOT)) &&
             tk.action[TB_ACT_PIN].mod == MOD_CONTROL && tk.action[TB_ACT_PIN].vk == 'T' &&
             tk.action[TB_ACT_TRANSLATE].vk == 0,
             "Default toolbar shortcuts did not resolve as expected");

    /* Reordering updates dynamic Ctrl+1..9 for auto tools. */
    pt_tool_row_drag(list, 1, 0); /* Ellipse now row 0, Rect row 1 */
    toolbar_resolve_keys(&g_pref.cfg.toolbar, &tk);
    pt_check(tk.tool[T_ELLIPSE].vk == '1' && tk.tool[T_RECT].vk == '2',
             "Dynamic Ctrl+1..9 did not follow toolbar reorder");

    /* Customizing a tool pins its shortcut across reorders; auto tools flow around claimed Ctrl+2. */
    ToolListState *lst = (ToolListState *)GetWindowLongPtrW(list, GWLP_USERDATA);
    pt_check(lst != NULL, "Tool list state missing");
    pt_check(pref_toollist_try_bind(list, lst, 9, MOD_ALT, 'S'), "Customizing Spotlight to Alt+S failed");
    pt_check(pref_toollist_try_bind(list, lst, 10, MOD_CONTROL, '2'), "Customizing Magnifier to Ctrl+2 failed");
    toolbar_resolve_keys(&g_pref.cfg.toolbar, &tk);
    pt_check(tk.tool[T_SPOT].mod == MOD_ALT && tk.tool[T_SPOT].vk == 'S' && !(tk.tool_auto & (1u << T_SPOT)) &&
             tk.tool[T_LENS].mod == MOD_CONTROL && tk.tool[T_LENS].vk == '2' && !(tk.tool_auto & (1u << T_LENS)) &&
             tk.tool[T_ELLIPSE].vk == '1' && tk.tool[T_RECT].vk == '3' && tk.tool[T_LINE].vk == '4',
             "Custom tool shortcuts did not pin or re-flow auto Ctrl+1..9 around claimed Ctrl+2");
    pt_tool_row_drag(list, 9, 0); /* move Spotlight to row 0: custom Alt+S must stay pinned */
    toolbar_resolve_keys(&g_pref.cfg.toolbar, &tk);
    pt_check(tk.tool[T_SPOT].mod == MOD_ALT && tk.tool[T_SPOT].vk == 'S' && tk.tool[T_ELLIPSE].vk == '1',
             "Reordering moved a customized tool back to auto Ctrl+1");

    /* Explicit clear stops auto-assignment; single-item reset restores auto Ctrl+1..9. */
    pt_check(pref_toollist_commit_key(list, lst, 1, true, (TbKey){0, 0}, false), "Clearing Ellipse shortcut failed");
    toolbar_resolve_keys(&g_pref.cfg.toolbar, &tk);
    pt_check(tk.tool[T_ELLIPSE].vk == 0 && (g_pref.cfg.toolbar.tool_key_custom & (1u << T_ELLIPSE)) &&
             tk.tool[T_RECT].vk == '1',
             "Cleared tool still received an auto Ctrl+1..9 slot");
    pt_check(pref_toollist_commit_key(list, lst, 1, false, (TbKey){0, 0}, false), "Resetting Ellipse to auto failed");
    toolbar_resolve_keys(&g_pref.cfg.toolbar, &tk);
    pt_check(tk.tool[T_ELLIPSE].vk == '1' && (tk.tool_auto & (1u << T_ELLIPSE)) &&
             !(g_pref.cfg.toolbar.tool_key_custom & (1u << T_ELLIPSE)),
             "Single-item reset did not return tool to auto Ctrl+1..9");

    /* Reserved & conflict rejection; right-side action customization & clear. */
    pt_check(!pref_toollist_try_bind(list, lst, 1, MOD_CONTROL, 'C'), "Reserved Ctrl+C was accepted");
    pt_check(!pref_toollist_try_bind(list, lst, 1, MOD_CONTROL, 'Z'), "Reserved Ctrl+Z was accepted");
    pt_check(!pref_toollist_try_bind(list, lst, 1, MOD_ALT, 'S'), "Duplicate custom Alt+S was accepted");
    ToolListState *alst = (ToolListState *)GetWindowLongPtrW(act_list, GWLP_USERDATA);
    pt_check(alst != NULL, "Action list state missing");
    pt_check(!pref_toollist_try_bind(act_list, alst, pt_action_row(TB_ACT_TRANSLATE), MOD_CONTROL, 'S'),
             "Duplicate action Ctrl+S was accepted");
    pt_check(pref_toollist_try_bind(act_list, alst, pt_action_row(TB_ACT_TRANSLATE), MOD_CONTROL | MOD_SHIFT, 'T'),
             "Customizing Translate shortcut failed");
    pt_check(pref_toollist_commit_key(act_list, alst, pt_action_row(TB_ACT_SAVE), true, (TbKey){0, 0}, false),
             "Clearing Save shortcut failed");

    /* Close and Copy shortcuts are read-only across hit-testing, UI/keyboard, IPC unpack, and INI load. */
    {
        int row_close = pt_action_row(TB_ACT_CLOSE), row_copy = pt_action_row(TB_ACT_COPY);
        RECT arc;
        GetClientRect(act_list, &arc);
        RECT r = {0, 0, arc.right, pref_toollist_row_height(act_list)};
        RECT kr = pref_toollist_key_rect(act_list, r);
        int kx = (kr.left + kr.right) / 2;
        pt_check(kr.right > kr.left &&
                 pref_toollist_hit_part(act_list, row_close, kx) == HIT_ROW &&
                 pref_toollist_hit_part(act_list, row_copy, kx) == HIT_ROW,
                 "Read-only Close/Copy shortcut badge still hit-tested as editable HIT_KEY");
        pt_check(!pref_toollist_try_bind(act_list, alst, row_close, MOD_ALT, 'X') &&
                 !pref_toollist_try_bind(act_list, alst, row_copy, MOD_ALT, 'C') &&
                 !pref_toollist_commit_key(act_list, alst, row_close, true, (TbKey){MOD_ALT, 'X'}, false) &&
                 !pref_toollist_commit_key(act_list, alst, row_copy, true, (TbKey){MOD_ALT, 'C'}, false) &&
                 !toolbar_unpack_key(&g_pref.cfg.toolbar,
                                     toolbar_pack_key(true, TB_ACT_CLOSE, true, (TbKey){MOD_ALT, 'X'})) &&
                 !toolbar_unpack_key(&g_pref.cfg.toolbar,
                                     toolbar_pack_key(true, TB_ACT_COPY, true, (TbKey){MOD_ALT, 'C'})),
                 "Read-only Close/Copy shortcut accepted modification");
        alst->focus_row = row_close;
        pt_tool_key(act_list, VK_RETURN, false);
        pt_tool_key(act_list, VK_F2, false);
        pt_check(alst->rec_row == -1, "Enter/F2 started shortcut recording on Close row");
        alst->focus_row = row_copy;
        pt_tool_key(act_list, VK_RETURN, false);
        pt_tool_key(act_list, VK_F2, false);
        pt_check(alst->rec_row == -1, "Enter/F2 started shortcut recording on Copy row");
    }

    /* INI roundtrip, legacy compatibility, and malformed entry resilience. */
    config_load(&disk);
    pt_check((disk.toolbar.tool_key_custom & (1u << T_SPOT)) && disk.toolbar.tool_key[T_SPOT].mod == MOD_ALT &&
             disk.toolbar.tool_key[T_SPOT].vk == 'S' &&
             (disk.toolbar.tool_key_custom & (1u << T_LENS)) && disk.toolbar.tool_key[T_LENS].mod == MOD_CONTROL &&
             disk.toolbar.tool_key[T_LENS].vk == '2' &&
             (disk.toolbar.action_key_custom & (1u << TB_ACT_TRANSLATE)) &&
             disk.toolbar.action_key[TB_ACT_TRANSLATE].mod == (MOD_CONTROL | MOD_SHIFT) &&
             disk.toolbar.action_key[TB_ACT_TRANSLATE].vk == 'T' &&
             (disk.toolbar.action_key_custom & (1u << TB_ACT_SAVE)) && disk.toolbar.action_key[TB_ACT_SAVE].vk == 0,
             "Custom toolbar shortcuts did not survive INI save/load");

    WritePrivateProfileStringW(L"Mica", L"toolbar_tool_keys", L"bogus=Ctrl+Q,pen=badkey,mosaic=none,rect=F2", path);
    WritePrivateProfileStringW(L"Mica", L"toolbar_action_keys",
                               L"bad=F5,close=Alt+X,copy=Alt+C,pin=Alt+P,gif=none", path);
    config_load(&disk);
    pt_check((disk.toolbar.tool_key_custom & (1u << T_MOSAIC)) && disk.toolbar.tool_key[T_MOSAIC].vk == 0 &&
             (disk.toolbar.tool_key_custom & (1u << T_RECT)) && disk.toolbar.tool_key[T_RECT].vk == VK_F2 &&
             !(disk.toolbar.tool_key_custom & (1u << T_PEN)) &&
             !(disk.toolbar.action_key_custom & ((1u << TB_ACT_CLOSE) | (1u << TB_ACT_COPY))) &&
             !disk.toolbar.action_key[TB_ACT_CLOSE].vk && !disk.toolbar.action_key[TB_ACT_COPY].vk &&
             (disk.toolbar.action_key_custom & (1u << TB_ACT_PIN)) && disk.toolbar.action_key[TB_ACT_PIN].mod == MOD_ALT &&
             disk.toolbar.action_key[TB_ACT_PIN].vk == 'P' &&
             (disk.toolbar.action_key_custom & (1u << TB_ACT_GIF)) && disk.toolbar.action_key[TB_ACT_GIF].vk == 0,
             "Malformed or read-only toolbar shortcut entries corrupted valid ones");

    pt_click(PG_TOOLBAR, IDC_DEFAULTS);
    config_load(&disk);
    pt_check(!disk.toolbar.tool_key_custom && !disk.toolbar.action_key_custom &&
             disk.toolbar.action_key[TB_ACT_SAVE].mod == MOD_CONTROL && disk.toolbar.action_key[TB_ACT_SAVE].vk == 'S' &&
             disk.toolbar.action_key[TB_ACT_TRANSLATE].vk == 0,
             "Toolbar defaults reset did not restore default shortcuts");
    config_save(&g_pref.cfg);
}
