/* Preferences toolbar configuration, key binding, and interactive tool/action list. */
#include "settings/settings_internal.h"
#include <windowsx.h>

const uint8_t kPrefActionBtns[TB_ACT_COUNT] = {
    [TB_ACT_PIN] = B_PIN,
    [TB_ACT_SAVE] = B_SAVE,
    [TB_ACT_TRANSLATE] = B_TRANSLATE,
    [TB_ACT_OCR] = B_OCR,
    [TB_ACT_OCRCOPY] = B_OCRCOPY,
    [TB_ACT_LONG] = B_LONG,
    [TB_ACT_REC] = B_REC,
    [TB_ACT_GIF] = B_GIF,
    [TB_ACT_PRIVACY] = B_PRIVACY,
    [TB_ACT_BEAUTIFY] = B_BEAUTIFY,
    [TB_ACT_CLOSE] = B_CLOSE,
    [TB_ACT_COPY] = B_OK,
};

static bool toollist_row_key_readonly(HWND h, int row)
{
    if (!pref_is_action_list(h))
        return false;
    int count = pref_list_count(h);
    return row >= 0 && row < count && toolbar_action_key_readonly(pref_list_order(h)[row]);
}

/* One scalar carries the saved layout to the daemon without a second INI read.
 * Each entry is a four-bit ID with its enabled flag in bit 4 (five bits per slot);
 * for tools, bit 55 carries toolbar_fold. Ten actions fit in 50 bits. */
bool pref_apply_toolbar(void)
{
    if (!pref_save_settings())
        return false;
    uint64_t packed = 0;
    for (int i = T_LAST - 1; i >= 0; i--) {
        unsigned tool = g_pref.cfg.toolbar.order[i];
        unsigned entry = tool | ((g_pref.cfg.toolbar.enabled & (1u << tool)) ? 16u : 0u);
        packed = (packed << 5) | entry;
    }
    if (g_pref.cfg.toolbar.fold)
        packed |= 1ULL << (T_LAST * 5);
    pref_notify_daemon(SETTINGS_TOOLBAR, (LPARAM)packed);

    uint64_t apacked = 0;
    for (int i = TB_ACT_COUNT - 1; i >= 0; i--) {
        unsigned act = g_pref.cfg.toolbar.action_order[i];
        unsigned entry = act | ((g_pref.cfg.toolbar.action_enabled & (1u << act)) ? 16u : 0u);
        apacked = (apacked << 5) | entry;
    }
    pref_notify_daemon(SETTINGS_TOOLBAR_ACTIONS, (LPARAM)apacked);

    uint64_t mpacked = ((uint64_t)(g_pref.cfg.toolbar.folded >> T_RECT) & ((1ULL << T_LAST) - 1)) |
                       ((uint64_t)(g_pref.cfg.toolbar.action_folded & ((1u << TB_ACT_COUNT) - 1u)) << 16);
    pref_notify_daemon(SETTINGS_TOOLBAR_MORE, (LPARAM)mpacked);
    pref_refresh_toolbar_ui();
    return true;
}

bool pref_apply_toolbar_key(bool actions, int item, bool custom, TbKey key)
{
    if (!pref_save_settings())
        return false;
    pref_notify_daemon(SETTINGS_TOOLBAR_KEY, (LPARAM)toolbar_pack_key(actions, item, custom, key));
    pref_refresh_toolbar_ui();
    return true;
}

bool settings_read_toolbar(ToolbarLayout *layout, uint64_t packed)
{
    _Static_assert(T_LAST * 5 + 1 <= 64 && T_LAST < 16, "toolbar layout fits in LPARAM");
    ToolbarLayout saved = *layout;
    saved.enabled = 0;
    unsigned seen = 0;
    for (int i = 0; i < T_LAST; i++, packed >>= 5) {
        unsigned tool = packed & 15;
        if (tool < T_RECT || tool > T_LAST || (seen & (1u << tool)))
            return false;
        seen |= 1u << tool;
        saved.order[i] = (uint8_t)tool;
        if (packed & 16)
            saved.enabled |= 1u << tool;
    }
    saved.fold = (packed & 1u) != 0;
    *layout = saved;
    return true;
}

bool settings_read_toolbar_actions(ToolbarLayout *layout, uint64_t packed)
{
    _Static_assert(TB_ACT_COUNT * 5 <= 64 && TB_ACT_COUNT <= 16, "action layout fits in LPARAM");
    ToolbarLayout saved = *layout;
    saved.action_enabled = 0;
    unsigned seen = 0;
    for (int i = 0; i < TB_ACT_COUNT; i++, packed >>= 5) {
        unsigned act = packed & 15;
        if (act >= TB_ACT_COUNT || (seen & (1u << act)))
            return false;
        seen |= 1u << act;
        saved.action_order[i] = (uint8_t)act;
        if (packed & 16)
            saved.action_enabled |= 1u << act;
    }
    *layout = saved;
    return true;
}

bool settings_read_toolbar_more(ToolbarLayout *layout, uint64_t packed)
{
    _Static_assert(T_LAST <= 16 && TB_ACT_COUNT <= 16, "more masks fit in LPARAM");
    layout->folded = (unsigned)((packed & ((1ULL << T_LAST) - 1)) << T_RECT);
    layout->action_folded = (unsigned)((packed >> 16) & ((1u << TB_ACT_COUNT) - 1u));
    return true;
}

void pref_refresh_toolbar_ui(void)
{
    HWND page = g_pref.page[PG_TOOLBAR];
    if (!page)
        return;
    static const int ids[] = {PREF_TOOL_PREVIEW, PREF_TOOL_TABS, PREF_TOOL_LIST, PREF_ACTION_LIST};
    for (int i = 0; i < COUNTOF(ids); i++) {
        HWND c = GetDlgItem(page, ids[i]);
        if (c)
            InvalidateRect(c, NULL, FALSE);
    }
}

static void toollist_record_end(HWND h, ToolListState *st, bool reclaim_keys, bool keep_tip)
{
    if (!st || st->rec_row < 0)
        return;
    st->rec_row = -1;
    if (!keep_tip)
        pref_hide_tip();
    if (st->keys_released) {
        st->keys_released = false;
        if (reclaim_keys)
            pref_notify_daemon(SETTINGS_RELOAD, false);
    }
    InvalidateRect(h, NULL, FALSE);
}

void pref_toollist_cancel_all(void)
{
    HWND page = g_pref.page[PG_TOOLBAR];
    if (!page)
        return;
    static const int ids[] = {PREF_TOOL_LIST, PREF_ACTION_LIST};
    for (int i = 0; i < COUNTOF(ids); i++) {
        HWND list = GetDlgItem(page, ids[i]);
        if (!list)
            continue;
        ToolListState *st = (ToolListState *)GetWindowLongPtrW(list, GWLP_USERDATA);
        if (st && st->rec_row >= 0)
            toollist_record_end(list, st, true, false);
    }
}

void pref_set_toolbar_tab(int tab)
{
    tab = CLAMPI(tab, 0, 1);
    if (g_pref.toolbar_tab == tab)
        return;
    pref_toollist_cancel_all();
    g_pref.toolbar_tab = tab;
    g_pref.page_width[PG_TOOLBAR] = 0;
    pref_layout_pages();
    pref_refresh_toolbar_ui();
}

void pref_toollist_split_tip(bool actions, int item, const WCHAR **name, int *nlen, const WCHAR **sc)
{
    _Static_assert(IC_BEAUTIFY - IC_UNDO == B_BEAUTIFY - B_UNDO, "action icon order");
    _Static_assert(S_TIP_BEAUTIFY - S_TIP_UNDO == B_BEAUTIFY - B_UNDO, "action tip order");
    const WCHAR *txt = actions ? g_tr[S_TIP_UNDO + (kPrefActionBtns[item] - B_UNDO)] : g_tr[S_TIP_TOOL1 + item - T_RECT];
    *name = txt ? txt : L"";
    const WCHAR *gap = txt ? wcsstr(txt, L"  ") : NULL;
    if (gap) {
        *nlen = (int)(gap - txt);
        const WCHAR *p = gap;
        while (*p == L' ')
            p++;
        *sc = *p ? p : NULL;
    } else {
        *nlen = lstrlenW(*name);
        *sc = NULL;
    }
}

static void toollist_item_name(bool actions, int item, WCHAR *out, int cap)
{
    const WCHAR *name, *sc;
    int nlen;
    pref_toollist_split_tip(actions, item, &name, &nlen, &sc);
    if (nlen >= cap)
        nlen = cap - 1;
    if (nlen > 0)
        memcpy(out, name, (size_t)nlen * sizeof(WCHAR));
    out[nlen > 0 ? nlen : 0] = 0;
}

RECT pref_toollist_more_rect(HWND h, RECT row)
{
    int mw = pref_dip(h, 26), mh = pref_dip(h, 24);
    int right = row.right - pref_dip(h, 2);
    int top = row.top + (row.bottom - row.top - mh) / 2;
    return (RECT){right - mw, top, right, top + mh};
}

static int toollist_state_width(HWND h)
{
    int w = pref_dip(h, 60);
    HDC dc = GetDC(h);
    if (dc) {
        HGDIOBJ old = SelectObject(dc, g_pref_style.small ? g_pref_style.small : g_pref_style.body);
        static const int labels[] = {S_P_TOOL_BAR, S_P_TOOL_MORE, S_P_TOOL_OFF, S_P_TOOL_SHOW};
        int mx = 0;
        for (int i = 0; i < COUNTOF(labels); i++) {
            SIZE sz = {0};
            const WCHAR *t = g_tr[labels[i]];
            if (t && GetTextExtentPoint32W(dc, t, lstrlenW(t), &sz))
                mx = MAXI(mx, sz.cx);
        }
        SelectObject(dc, old);
        ReleaseDC(h, dc);
        w = mx + pref_dip(h, 30);
    }
    return CLAMPI(w, pref_dip(h, 58), pref_dip(h, 96));
}

RECT pref_toollist_state_rect(HWND h, RECT row)
{
    RECT mr = pref_toollist_more_rect(h, row);
    int sw = toollist_state_width(h), sh = pref_dip(h, 24);
    int right = mr.left - pref_dip(h, 6);
    int top = row.top + (row.bottom - row.top - sh) / 2;
    return (RECT){right - sw, top, right, top + sh};
}

RECT pref_toollist_key_rect(HWND h, RECT row)
{
    RECT sr = pref_toollist_state_rect(h, row);
    int tx0 = row.left + pref_dip(h, 44);
    int right = sr.left - pref_dip(h, 10);
    int avail = right - tx0;
    int min_name = pref_dip(h, 64);
    int pw = CLAMPI(avail - min_name, 0, pref_dip(h, 88));
    if (pw < pref_dip(h, 48))
        return (RECT){0, 0, 0, 0};
    int ph = pref_dip(h, 24);
    int top = row.top + (row.bottom - row.top - ph) / 2;
    return (RECT){right - pw, top, right, top + ph};
}

static bool toollist_is_reserved(UINT mods, UINT vk)
{
    if (vk == VK_ESCAPE || vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU)
        return true;
    if (!mods && (vk == VK_RETURN || vk == VK_BACK || vk == VK_DELETE))
        return true;
    if ((vk >= VK_LEFT && vk <= VK_DOWN) && !(mods & (MOD_ALT | MOD_WIN)))
        return true;
    if (mods == MOD_CONTROL && (vk == 'C' || vk == 'Z' || vk == 'Y' || vk == 'A' || vk == 'R'))
        return true;
    if (mods == (MOD_CONTROL | MOD_SHIFT) && vk == 'Z')
        return true;
    if (mods == MOD_SHIFT && (vk == 'W' || vk == 'A' || vk == 'S' || vk == 'D'))
        return true;
    return false;
}

static bool toollist_find_conflict(bool self_actions, int self_item, UINT mods, UINT vk, WCHAR *who, int cap)
{
    if (!vk)
        return false;
    for (int act = 0; act < TB_ACT_COUNT; act++) {
        if (self_actions && act == self_item)
            continue;
        TbKey k = g_pref.cfg.toolbar.action_key[act];
        if (k.vk == vk && k.mod == mods) {
            toollist_item_name(true, act, who, cap);
            return true;
        }
    }
    for (int tool = T_RECT; tool <= T_LAST; tool++) {
        if (!self_actions && tool == self_item)
            continue;
        if (!(g_pref.cfg.toolbar.tool_key_custom & (1u << tool)))
            continue;
        TbKey k = g_pref.cfg.toolbar.tool_key[tool];
        if (k.vk == vk && k.mod == mods) {
            toollist_item_name(false, tool, who, cap);
            return true;
        }
    }
    return false;
}

static bool toollist_matches_global(UINT mods, UINT vk)
{
    if (!vk)
        return false;
    for (int hk = 1; hk < HK_COUNT; hk++)
        if (g_pref.cfg.vk[hk] == vk && g_pref.cfg.mod[hk] == mods)
            return true;
    return false;
}

static void toollist_record_begin(HWND h, ToolListState *st, int row)
{
    int count = pref_list_count(h);
    if (!st || row < 0 || row >= count || toollist_row_key_readonly(h, row))
        return;
    if (st->dragging) {
        g_pref.cfg.toolbar = st->backup;
        st->dragging = false;
        KillTimer(h, 1);
    }
    bool was_rec = st->rec_row >= 0;
    st->rec_row = row;
    st->focus_row = row;
    if (!was_rec) {
        pref_notify_daemon(SETTINGS_RELEASE_KEYS, false);
        st->keys_released = true;
    }
    pref_show_tip(h, T(P_TOOL_KEY_HINT), false);
    InvalidateRect(h, NULL, FALSE);
}

bool pref_toollist_commit_key(HWND h, ToolListState *st, int row, bool custom, TbKey key, bool keep_tip)
{
    int count = pref_list_count(h);
    if (row < 0 || row >= count || toollist_row_key_readonly(h, row))
        return false;
    bool actions = pref_is_action_list(h);
    int item = pref_list_order(h)[row];
    if (actions) {
        TbKey def = toolbar_action_default_key(item);
        if (!custom) {
            WCHAR who[64];
            if (def.vk && toollist_find_conflict(true, item, def.mod, def.vk, who, COUNTOF(who))) {
                WCHAR msg[160];
                wsprintfW(msg, T(P_TOOL_KEY_CONFLICT), who);
                pref_show_tip(h, msg, true);
                MessageBeep(MB_OK);
                return false;
            }
            key = def;
            g_pref.cfg.toolbar.action_key[item] = def;
            g_pref.cfg.toolbar.action_key_custom &= ~(1u << item);
        } else {
            g_pref.cfg.toolbar.action_key[item] = key;
            if (key.mod == def.mod && key.vk == def.vk) {
                g_pref.cfg.toolbar.action_key_custom &= ~(1u << item);
                custom = false;
            } else {
                g_pref.cfg.toolbar.action_key_custom |= 1u << item;
            }
        }
    } else {
        if (!custom) {
            key = (TbKey){0, 0};
            g_pref.cfg.toolbar.tool_key[item] = key;
            g_pref.cfg.toolbar.tool_key_custom &= ~(1u << item);
        } else {
            g_pref.cfg.toolbar.tool_key[item] = key;
            g_pref.cfg.toolbar.tool_key_custom |= 1u << item;
        }
    }
    pref_apply_toolbar_key(actions, item, custom, key);
    if (st && st->rec_row >= 0)
        toollist_record_end(h, st, true, keep_tip);
    return true;
}

bool pref_toollist_try_bind(HWND h, ToolListState *st, int row, UINT mods, UINT vk)
{
    if (toollist_row_key_readonly(h, row))
        return false;
    WCHAR name[40];
    hotkey_format(0, vk, name);
    if ((!mods && !pref_ok_without_modifier(vk)) || !name[0] || vk > 0xFFu) {
        MessageBeep(MB_OK);
        return false;
    }
    if (toollist_is_reserved(mods, vk)) {
        pref_show_tip(h, T(P_TOOL_KEY_RESERVED), true);
        MessageBeep(MB_OK);
        return false;
    }
    bool actions = pref_is_action_list(h);
    int item = pref_list_order(h)[row];
    WCHAR who[64];
    if (toollist_find_conflict(actions, item, mods, vk, who, COUNTOF(who))) {
        WCHAR msg[160];
        wsprintfW(msg, T(P_TOOL_KEY_CONFLICT), who);
        pref_show_tip(h, msg, true);
        MessageBeep(MB_OK);
        return false;
    }
    bool warn_global = toollist_matches_global(mods, vk);
    if (warn_global)
        pref_show_tip(h, T(P_TOOL_KEY_GLOBAL), true);
    return pref_toollist_commit_key(h, st, row, true, (TbKey){(uint8_t)mods, (uint8_t)vk}, warn_global);
}

int pref_toollist_hit_part(HWND h, int row, int x)
{
    RECT rc;
    GetClientRect(h, &rc);
    RECT r = {0, 0, rc.right, pref_toollist_row_height(h)};
    RECT mr = pref_toollist_more_rect(h, r);
    if (x >= mr.left && x <= mr.right)
        return HIT_MORE;
    RECT sr = pref_toollist_state_rect(h, r);
    if (x >= sr.left && x <= sr.right)
        return HIT_STATE;
    if (!toollist_row_key_readonly(h, row)) {
        RECT kr = pref_toollist_key_rect(h, r);
        if (kr.right > kr.left && x >= kr.left && x <= kr.right)
            return HIT_KEY;
    }
    return HIT_ROW;
}

void pref_reveal_tool_row(HWND h, int row)
{
    if (!g_pref.viewport || g_pref.active_page < 0 || !IsChild(g_pref.page[g_pref.active_page], h))
        return;
    RECT view;
    if (!GetClientRect(g_pref.viewport, &view))
        return;
    int rh = pref_toollist_row_height(h);
    RECT r = {0, row * rh, 1, (row + 1) * rh};
    MapWindowPoints(h, g_pref.viewport, (POINT *)&r, 2);
    SCROLLINFO info;
    if (pref_scroll_info(SB_VERT, &info)) {
        int delta = r.top < 0 ? r.top : MAXI(0, r.bottom - view.bottom);
        if (delta)
            pref_scroll_to(SB_VERT, &info, info.nPos + delta);
    }
}

void pref_toollist_set_part(HWND h, int row, int part)
{
    int count = pref_list_count(h);
    if (row < 0 || row >= count)
        return;
    int item = pref_list_order(h)[row];
    unsigned bit = 1u << item;
    if (part == HIT_SEG_BAR) {
        *pref_list_enabled(h) |= bit;
        if (g_pref.cfg.toolbar.fold)
            *pref_list_folded(h) &= ~bit;
    } else if (part == HIT_SEG_MORE && g_pref.cfg.toolbar.fold) {
        *pref_list_enabled(h) |= bit;
        *pref_list_folded(h) |= bit;
    } else if (part == HIT_SEG_OFF) {
        *pref_list_enabled(h) &= ~bit;
    } else if (part == HIT_UP || part == HIT_DOWN) {
        int next = part == HIT_UP ? row - 1 : row + 1;
        if (next < 0 || next >= count)
            return;
        uint8_t *ord = pref_list_order(h);
        uint8_t tmp = ord[row];
        ord[row] = ord[next];
        ord[next] = tmp;
        ToolListState *st = (ToolListState *)GetWindowLongPtrW(h, GWLP_USERDATA);
        if (st)
            st->focus_row = next;
    } else {
        return;
    }
    pref_apply_toolbar();
}

static void toollist_open_menu(HWND h, ToolListState *st, int row, POINT screen_pt, UINT align, bool with_keys)
{
    int count = pref_list_count(h);
    if (row < 0 || row >= count)
        return;
    bool fold_on = g_pref.cfg.toolbar.fold;
    bool actions = pref_is_action_list(h);
    int item = pref_list_order(h)[row];
    unsigned bit = 1u << item;
    bool en = (*pref_list_enabled(h) & bit) != 0;
    bool fd = (*pref_list_folded(h) & bit) != 0;
    HMENU menu = CreatePopupMenu();
    if (!menu)
        return;
    AppendMenuW(menu, MF_STRING, 10, fold_on ? T(P_TOOL_BAR) : T(P_TOOL_SHOW));
    if (fold_on)
        AppendMenuW(menu, MF_STRING, 11, T(P_TOOL_MORE));
    AppendMenuW(menu, MF_STRING, 12, T(P_TOOL_OFF));
    int active_cmd = !en ? 12 : (fold_on && fd) ? 11 : 10;
    CheckMenuRadioItem(menu, 10, 12, active_cmd, MF_BYCOMMAND);
    if (with_keys && !(actions && toolbar_action_key_readonly(item))) {
        ToolbarKeys resolved;
        toolbar_resolve_keys(&g_pref.cfg.toolbar, &resolved);
        TbKey cur = actions ? resolved.action[item] : resolved.tool[item];
        bool is_custom = actions ? ((g_pref.cfg.toolbar.action_key_custom & bit) != 0)
                                 : ((g_pref.cfg.toolbar.tool_key_custom & bit) != 0);
        AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
        AppendMenuW(menu, MF_STRING, 1, T(P_TOOL_KEY_EDIT));
        AppendMenuW(menu, MF_STRING | ((!cur.vk && (actions || is_custom)) ? MF_GRAYED : 0), 2, T(P_TOOL_KEY_CLEAR));
        AppendMenuW(menu, MF_STRING | (!is_custom ? MF_GRAYED : 0), 3, T(P_TOOL_KEY_RESET));
    }
    int cmd = TrackPopupMenu(menu, align | TPM_TOPALIGN | TPM_RETURNCMD | TPM_RIGHTBUTTON, screen_pt.x, screen_pt.y, 0,
                             h, NULL);
    DestroyMenu(menu);
    if (cmd == 10)
        pref_toollist_set_part(h, row, HIT_SEG_BAR);
    else if (cmd == 11)
        pref_toollist_set_part(h, row, HIT_SEG_MORE);
    else if (cmd == 12)
        pref_toollist_set_part(h, row, HIT_SEG_OFF);
    else if (cmd == 1) {
        SetFocus(h);
        toollist_record_begin(h, st, row);
    } else if (cmd == 2) {
        pref_toollist_commit_key(h, st, row, true, (TbKey){0, 0}, false);
    } else if (cmd == 3) {
        pref_toollist_commit_key(h, st, row, false, (TbKey){0, 0}, false);
    }
}

LRESULT CALLBACK pref_toollist_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    ToolListState *st = (ToolListState *)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (m == WM_NCCREATE) {
        st = mem_alloc(sizeof *st);
        if (!st)
            return FALSE;
        memset(st, 0, sizeof *st);
        st->hover_row = st->press_row = st->drag_src = st->drag_dst = st->rec_row = -1;
        st->hover_part = st->press_part = HIT_ROW;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)st);
        return TRUE;
    }
    if (!st)
        return DefWindowProcW(h, m, wp, lp);

    int rh = pref_toollist_row_height(h);
    int count = pref_list_count(h);
    pref_track_key_focus(m, wp);
    switch (m) {
    case WM_NCDESTROY:
        if (st->rec_row >= 0)
            toollist_record_end(h, st, true, false);
        SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        mem_free(st);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
    case WM_PRINTCLIENT: {
        PAINTSTRUCT ps;
        HDC dc = m == WM_PAINT ? BeginPaint(h, &ps) : (HDC)wp;
        pref_paint_control(h, dc, pref_draw_tool_list);
        if (m == WM_PAINT)
            EndPaint(h, &ps);
        return 0;
    }
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT && (HWND)wp == h) {
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(h, &p);
            int at = (p.y >= 0 && p.y < count * rh) ? p.y / rh : -1;
            int part = at >= 0 ? pref_toollist_hit_part(h, at, p.x) : HIT_ROW;
            SetCursor(LoadCursorW(NULL, st->dragging ? IDC_SIZENS : part != HIT_ROW ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_SETFOCUS:
        if (g_pref_style.key_focus)
            pref_reveal_tool_row(h, st->focus_row);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_KILLFOCUS:
        if (st->rec_row >= 0)
            toollist_record_end(h, st, true, false);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_GETDLGCODE:
        if (st->rec_row >= 0)
            return DLGC_WANTALLKEYS;
        if (wp == VK_ESCAPE && st->dragging)
            return DLGC_WANTMESSAGE;
        return DLGC_WANTARROWS | DLGC_WANTCHARS;
    case WM_LBUTTONDOWN: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (g_pref_style.key_focus) {
            HWND prev = GetFocus();
            g_pref_style.key_focus = false;
            if (prev && prev != h)
                InvalidateRect(prev, NULL, FALSE);
        }
        if (!(SendMessageW(g_pref.dlg, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS))
            SendMessageW(g_pref.dlg, WM_CHANGEUISTATE, MAKEWPARAM(UIS_SET, UISF_HIDEFOCUS), 0);
        SetFocus(h);
        int row = CLAMPI(p.y < 0 ? 0 : p.y / rh, 0, count - 1);
        int part = pref_toollist_hit_part(h, row, p.x);
        if (st->rec_row >= 0 && !(part == HIT_KEY && row == st->rec_row))
            toollist_record_end(h, st, part != HIT_KEY, false);
        st->focus_row = row;
        st->press_row = row;
        st->press_y = p.y;
        st->drag_y = p.y;
        st->press_part = part;
        st->dragging = false;
        SetCapture(h);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    case WM_MOUSEMOVE: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (st->press_row >= 0 && st->press_part == HIT_ROW) {
            int dy = p.y >= st->press_y ? p.y - st->press_y : st->press_y - p.y;
            if (!st->dragging && dy >= pref_dip(h, 4)) {
                st->dragging = true;
                st->drag_src = st->press_row;
                st->drag_dst = st->press_row;
                st->backup = g_pref.cfg.toolbar;
                SetTimer(h, 1, 30, NULL);
            }
            if (st->dragging) {
                st->drag_y = p.y;
                st->drag_dst = CLAMPI(p.y < 0 ? 0 : p.y / rh, 0, count - 1);
                InvalidateRect(h, NULL, FALSE);
                return 0;
            }
        }
        int at = (p.y >= 0 && p.y < count * rh) ? p.y / rh : -1;
        int part = at >= 0 ? pref_toollist_hit_part(h, at, p.x) : HIT_ROW;
        if (at != st->hover_row || part != st->hover_part) {
            st->hover_row = at;
            st->hover_part = part;
            InvalidateRect(h, NULL, FALSE);
        }
        TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (!st->dragging && (st->hover_row != -1 || st->hover_part != HIT_ROW)) {
            st->hover_row = -1;
            st->hover_part = HIT_ROW;
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_TIMER:
        if (wp == 1 && st->dragging && g_pref.viewport) {
            POINT cp;
            GetCursorPos(&cp);
            POINT vp = cp, hp = cp;
            ScreenToClient(g_pref.viewport, &vp);
            ScreenToClient(h, &hp);
            RECT vrc;
            GetClientRect(g_pref.viewport, &vrc);
            int margin = pref_dip(h, 28);
            bool moved = false;
            if (vp.y < margin)
                moved = pref_scroll_request(SB_VERT, SB_LINEUP);
            else if (vp.y > vrc.bottom - margin)
                moved = pref_scroll_request(SB_VERT, SB_LINEDOWN);
            if (moved) {
                ScreenToClient(h, &cp);
                st->drag_y = cp.y;
                st->drag_dst = CLAMPI(cp.y < 0 ? 0 : cp.y / rh, 0, count - 1);
                InvalidateRect(h, NULL, FALSE);
            } else if (hp.y != st->drag_y) {
                st->drag_y = hp.y;
                st->drag_dst = CLAMPI(hp.y < 0 ? 0 : hp.y / rh, 0, count - 1);
                InvalidateRect(h, NULL, FALSE);
            }
        }
        return 0;
    case WM_LBUTTONUP: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (st->dragging) {
            int src = st->drag_src, dst = st->drag_dst;
            st->dragging = false;
            st->press_row = st->drag_src = st->drag_dst = -1;
            st->press_part = HIT_ROW;
            KillTimer(h, 1);
            if (GetCapture() == h)
                ReleaseCapture();
            if (src != dst && src >= 0 && dst >= 0 && src < count && dst < count) {
                uint8_t *ord = pref_list_order(h);
                uint8_t moved = ord[src];
                if (src < dst)
                    for (int i = src; i < dst; i++) ord[i] = ord[i + 1];
                else
                    for (int i = src; i > dst; i--) ord[i] = ord[i - 1];
                ord[dst] = moved;
                st->focus_row = dst;
                pref_apply_toolbar();
            }
            InvalidateRect(h, NULL, FALSE);
            return 0;
        }
        int was_part = st->press_part;
        int was_row = st->press_row;
        st->press_part = HIT_ROW;
        st->press_row = -1;
        if (GetCapture() == h)
            ReleaseCapture();
        if (was_part != HIT_ROW && was_row >= 0 && was_row < count) {
            int at = p.y < 0 ? -1 : p.y / rh;
            if (at == was_row && pref_toollist_hit_part(h, at, p.x) == was_part) {
                RECT rc;
                GetClientRect(h, &rc);
                RECT row_rc = {0, was_row * rh, rc.right, (was_row + 1) * rh};
                if (was_part == HIT_KEY) {
                    toollist_record_begin(h, st, was_row);
                } else if (was_part == HIT_STATE) {
                    RECT sr = pref_toollist_state_rect(h, row_rc);
                    POINT sp = {sr.left, sr.bottom + pref_dip(h, 4)};
                    ClientToScreen(h, &sp);
                    toollist_open_menu(h, st, was_row, sp, TPM_LEFTALIGN, false);
                } else if (was_part == HIT_MORE) {
                    RECT mr = pref_toollist_more_rect(h, row_rc);
                    POINT sp = {mr.right, mr.bottom + pref_dip(h, 4)};
                    ClientToScreen(h, &sp);
                    toollist_open_menu(h, st, was_row, sp, TPM_RIGHTALIGN, true);
                } else {
                    pref_toollist_set_part(h, was_row, was_part);
                }
            }
        }
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    case WM_RBUTTONDOWN:
        if (st->dragging) {
            g_pref.cfg.toolbar = st->backup;
            st->dragging = false;
            KillTimer(h, 1);
            st->press_part = HIT_ROW;
            st->press_row = st->drag_src = st->drag_dst = -1;
            if (GetCapture() == h)
                ReleaseCapture();
            InvalidateRect(h, NULL, FALSE);
            return 0;
        }
        if (st->rec_row >= 0)
            toollist_record_end(h, st, true, false);
        return 0;
    case WM_RBUTTONUP: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        int at = (p.y >= 0 && p.y < count * rh) ? p.y / rh : -1;
        if (at < 0 || at >= count)
            return 0;
        st->focus_row = at;
        InvalidateRect(h, NULL, FALSE);
        POINT sp = p;
        ClientToScreen(h, &sp);
        toollist_open_menu(h, st, at, sp, TPM_LEFTALIGN, true);
        return 0;
    }
    case WM_CAPTURECHANGED:
        if (st->dragging) {
            g_pref.cfg.toolbar = st->backup;
            st->dragging = false;
            KillTimer(h, 1);
        }
        st->press_part = HIT_ROW;
        st->press_row = st->drag_src = st->drag_dst = -1;
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_CHAR:
    case WM_SYSCHAR:
    case WM_DEADCHAR:
    case WM_SYSDEADCHAR:
        if (st->rec_row >= 0)
            return 0;
        break;
    case WM_KEYUP:
    case WM_SYSKEYUP:
        if (st->rec_row >= 0) {
            if (wp == VK_SNAPSHOT)
                pref_toollist_try_bind(h, st, st->rec_row, pref_held_mods(), VK_SNAPSHOT);
            else
                InvalidateRect(h, NULL, FALSE);
            return 0;
        }
        break;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
        if (st->rec_row >= 0) {
            UINT vk = (UINT)wp, mods = pref_held_mods();
            if (pref_is_modifier(vk)) {
                InvalidateRect(h, NULL, FALSE);
                return 0;
            }
            if (!mods && vk == VK_ESCAPE) {
                toollist_record_end(h, st, true, false);
                return 0;
            }
            if (!mods && vk == VK_BACK) {
                pref_toollist_commit_key(h, st, st->rec_row, true, (TbKey){0, 0}, false);
                return 0;
            }
            if (!mods && vk == VK_DELETE) {
                pref_toollist_commit_key(h, st, st->rec_row, false, (TbKey){0, 0}, false);
                return 0;
            }
            pref_toollist_try_bind(h, st, st->rec_row, mods, vk);
            return 0;
        }
        if (wp == VK_ESCAPE && st->dragging) {
            g_pref.cfg.toolbar = st->backup;
            st->dragging = false;
            KillTimer(h, 1);
            st->press_part = HIT_ROW;
            st->press_row = st->drag_src = st->drag_dst = -1;
            if (GetCapture() == h)
                ReleaseCapture();
            InvalidateRect(h, NULL, FALSE);
            return 0;
        }
        if ((wp == VK_RETURN || wp == VK_F2) && !st->dragging) {
            toollist_record_begin(h, st, st->focus_row);
            return 0;
        }
        if (wp == VK_UP || wp == VK_DOWN) {
            int dir = wp == VK_UP ? -1 : 1;
            int next = CLAMPI(st->focus_row + dir, 0, count - 1);
            bool alt = (m == WM_SYSKEYDOWN && (lp & (1L << 29))) || GetKeyState(VK_MENU) < 0;
            if (alt && next != st->focus_row) {
                pref_toollist_set_part(h, st->focus_row, dir < 0 ? HIT_UP : HIT_DOWN);
            } else {
                st->focus_row = next;
            }
            g_pref_style.key_focus = true;
            SendMessageW(g_pref.dlg, WM_CHANGEUISTATE, MAKEWPARAM(UIS_CLEAR, UISF_HIDEFOCUS), 0);
            pref_reveal_tool_row(h, st->focus_row);
            InvalidateRect(h, NULL, FALSE);
            return 0;
        }
        if (wp == VK_LEFT || wp == VK_RIGHT) {
            int item = pref_list_order(h)[st->focus_row];
            unsigned bit = 1u << item;
            bool en = (*pref_list_enabled(h) & bit) != 0;
            bool fd = (*pref_list_folded(h) & bit) != 0;
            bool fold_on = g_pref.cfg.toolbar.fold;
            int cur = !en ? (fold_on ? 2 : 1) : (fold_on && fd) ? 1 : 0;
            int next = CLAMPI(cur + (wp == VK_LEFT ? -1 : 1), 0, fold_on ? 2 : 1);
            int part = next == 0 ? HIT_SEG_BAR : (fold_on && next == 1) ? HIT_SEG_MORE : HIT_SEG_OFF;
            pref_toollist_set_part(h, st->focus_row, part);
            g_pref_style.key_focus = true;
            SendMessageW(g_pref.dlg, WM_CHANGEUISTATE, MAKEWPARAM(UIS_CLEAR, UISF_HIDEFOCUS), 0);
            InvalidateRect(h, NULL, FALSE);
            return 0;
        }
        if (wp == VK_SPACE && !st->dragging) {
            int item = pref_list_order(h)[st->focus_row];
            unsigned bit = 1u << item;
            if (g_pref.cfg.toolbar.fold && GetKeyState(VK_SHIFT) < 0)
                pref_toollist_set_part(h, st->focus_row, (*pref_list_folded(h) & bit) ? HIT_SEG_BAR : HIT_SEG_MORE);
            else
                pref_toollist_set_part(h, st->focus_row, (*pref_list_enabled(h) & bit) ? HIT_SEG_OFF : HIT_SEG_BAR);
            InvalidateRect(h, NULL, FALSE);
            return 0;
        }
        break;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}
