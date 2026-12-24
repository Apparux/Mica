/* Preferences toolbar owner-draw list rows, live preview bar, and category tabs. */
#include "settings/settings_internal.h"
#include <windowsx.h>

static void draw_three_dots(HWND h, RECT box, COLORREF c)
{
    float r = MAXI(1.1f, (float)pref_dip(h, 13) / 10.f);
    float cy = (box.top + box.bottom) * 0.5f;
    float cx = (box.left + box.right) * 0.5f;
    float step = (float)pref_dip(h, 4);
    for (int d = -1; d <= 1; d++) {
        float x = cx + (float)d * step;
        pref_px_round(x - r, cy - r, x + r, cy + r, r, c);
    }
}

static void draw_tool_row(HWND h, HDC dc, RECT row, int row_idx, int count, bool actions, int item, bool enabled,
                          bool folded, bool hovered, int hover_part, bool lifted, bool focused, bool recording,
                          const ToolbarKeys *resolved)
{
    COLORREF bg = lifted  ? pref_tone(g_pref_style.card, g_pref_style.ink, g_pref_style.dark ? 22 : 12)
                : hovered ? pref_tone(g_pref_style.card, g_pref_style.ink, g_pref_style.dark ? 12 : 5)
                          : g_pref_style.card;
    if (lifted || hovered)
        pref_px_round((float)row.left, (float)row.top + 1.f, (float)row.right, (float)row.bottom - 1.f,
                      (float)pref_dip(h, 7), bg);
    if (lifted)
        pref_px_shape((float)row.left, (float)row.top + 1.f, (float)row.right, (float)row.bottom - 1.f,
                      (float)pref_dip(h, 7), 1.f, g_pref_style.line);

    if (hovered || focused || lifted) {
        float dr = MAXI(1.0f, (float)pref_dip(h, 11) / 10.f);
        float gy = (row.top + row.bottom) * 0.5f;
        COLORREF grip = enabled ? pref_tone(bg, g_pref_style.muted, 180) : pref_tone(bg, g_pref_style.muted, 110);
        for (int rr = -1; rr <= 1; rr++) {
            float cy = gy + (float)(rr * pref_dip(h, 4));
            for (int cc = 0; cc < 2; cc++) {
                float cx = (float)(row.left + pref_dip(h, 4)) + dr + (float)(cc * pref_dip(h, 4));
                pref_px_round(cx - dr, cy - dr, cx + dr, cy + dr, dr, grip);
            }
        }
    }

    int isz = pref_dip(h, 16), ix = row.left + pref_dip(h, 18);
    RECT ibox = {ix, row.top, ix + isz, row.bottom};
    int icon = actions ? IC_UNDO + (kPrefActionBtns[item] - B_UNDO) : IC_RECT + item - T_RECT;
    pref_icon(ibox, icon, enabled ? (g_pref_style.dark ? g_pref_style.ink : g_pref_style.nav_icon) : g_pref_style.muted);

    bool fold_on = g_pref.cfg.toolbar.fold;
    HGDIOBJ old = SelectObject(dc, g_pref_style.body);
    SetBkMode(dc, TRANSPARENT);

    RECT mr = pref_toollist_more_rect(h, row);
    bool m_hot = !lifted && hovered && hover_part == HIT_MORE;
    if (m_hot) {
        float mrad = (float)pref_dip(h, 6);
        pref_px_round((float)mr.left, (float)mr.top, (float)mr.right, (float)mr.bottom, mrad,
                      pref_tone(bg, g_pref_style.ink, g_pref_style.dark ? 22 : 10));
        pref_px_shape((float)mr.left, (float)mr.top, (float)mr.right, (float)mr.bottom, mrad, 1.f,
                      g_pref_style.high ? g_pref_style.ink : g_pref_style.line);
    }
    draw_three_dots(h, mr, m_hot ? g_pref_style.ink : pref_tone(bg, g_pref_style.muted, 190));

    RECT sr = pref_toollist_state_rect(h, row);
    bool s_hot = !lifted && hovered && hover_part == HIT_STATE;
    bool is_bar = enabled && (!fold_on || !folded);
    bool is_more = enabled && fold_on && folded;
    const WCHAR *stxt = is_bar ? (fold_on ? T(P_TOOL_BAR) : T(P_TOOL_SHOW)) : is_more ? T(P_TOOL_MORE) : T(P_TOOL_OFF);
    float srad = (float)pref_dip(h, 6);
    COLORREF sbg = g_pref_style.high ? g_pref_style.card
                 : is_bar     ? (s_hot ? pref_tone(g_pref_style.card, g_pref_style.ink, g_pref_style.dark ? 18 : 6)
                                       : (g_pref_style.dark ? g_pref_style.field : g_pref_style.card))
                 : is_more    ? (s_hot ? pref_tone(g_pref_style.field, g_pref_style.ink, g_pref_style.dark ? 18 : 8)
                                       : (g_pref_style.dark ? pref_tone(g_pref_style.card, g_pref_style.field, 180)
                                                            : g_pref_style.field))
                              : (s_hot ? pref_tone(bg, g_pref_style.ink, g_pref_style.dark ? 16 : 6) : bg);
    COLORREF sbd = g_pref_style.high ? g_pref_style.ink
                 : s_hot             ? pref_tone(g_pref_style.line, g_pref_style.ink, 35)
                 : (!enabled)        ? pref_tone(bg, g_pref_style.line, 180)
                                     : g_pref_style.line;
    pref_px_round((float)sr.left, (float)sr.top, (float)sr.right, (float)sr.bottom, srad, sbg);
    pref_px_shape((float)sr.left, (float)sr.top, (float)sr.right, (float)sr.bottom, srad, 1.f, sbd);

    float dot_d = (float)pref_dip(h, 6);
    float dot_x = (float)(sr.left + pref_dip(h, 9));
    float dot_y = (sr.top + sr.bottom - dot_d) * 0.5f;
    if (is_bar) {
        pref_px_round(dot_x, dot_y, dot_x + dot_d, dot_y + dot_d, dot_d * 0.5f,
                      g_pref_style.high ? g_pref_style.ink : g_pref_style.accent);
    } else if (is_more) {
        pref_px_round(dot_x, dot_y, dot_x + dot_d, dot_y + dot_d, dot_d * 0.5f,
                      g_pref_style.high ? g_pref_style.ink : g_pref_style.muted);
    } else {
        pref_px_shape(dot_x, dot_y, dot_x + dot_d, dot_y + dot_d, dot_d * 0.5f,
                      MAXI(1.1f, pref_dip(h, 12) / 10.f), g_pref_style.muted);
    }
    RECT sl = {sr.left + pref_dip(h, 19), sr.top, sr.right - pref_dip(h, 8), sr.bottom};
    SelectObject(dc, g_pref_style.small ? g_pref_style.small : g_pref_style.body);
    SetTextColor(dc, is_bar ? g_pref_style.ink : (s_hot ? g_pref_style.ink : g_pref_style.muted));
    DrawTextW(dc, stxt, -1, &sl, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    const WCHAR *name, *sc;
    int nlen;
    pref_toollist_split_tip(actions, item, &name, &nlen, &sc);
    int tx0 = ix + isz + pref_dip(h, 10);
    int key_left = sr.left;

    RECT kr = pref_toollist_key_rect(h, row);
    if (kr.right > kr.left) {
        if (actions && toolbar_action_key_readonly(item)) {
            const WCHAR *ktxt = sc ? sc : L"";
            HFONT kf = g_pref_style.small ? g_pref_style.small : g_pref_style.body;
            COLORREF kfg = !enabled ? pref_tone(bg, g_pref_style.muted, 135) : g_pref_style.muted;
            SelectObject(dc, kf);
            SIZE ksz = {0};
            GetTextExtentPoint32W(dc, ktxt, lstrlenW(ktxt), &ksz);
            int max_ro_w = MINI(pref_dip(h, 118), MAXI(kr.right - kr.left, (kr.right - tx0) - pref_dip(h, 64)));
            int vis_w = CLAMPI(ksz.cx + pref_dip(h, 16), pref_dip(h, 40), max_ro_w);
            RECT vis_kr = {kr.right - vis_w, kr.top, kr.right, kr.bottom};
            key_left = vis_kr.left;
            float krad = (float)pref_dip(h, 5);
            COLORREF kbg = g_pref_style.high ? g_pref_style.card
                         : g_pref_style.dark ? pref_tone(g_pref_style.card, g_pref_style.field, 120)
                                             : pref_tone(g_pref_style.card, g_pref_style.field, 180);
            pref_px_round((float)vis_kr.left, (float)vis_kr.top, (float)vis_kr.right, (float)vis_kr.bottom, krad, kbg);
            if (g_pref_style.high)
                pref_px_shape((float)vis_kr.left, (float)vis_kr.top, (float)vis_kr.right, (float)vis_kr.bottom, krad,
                              1.f, g_pref_style.muted);
            RECT ktr = {vis_kr.left + pref_dip(h, 6), vis_kr.top, vis_kr.right - pref_dip(h, 6), vis_kr.bottom};
            SetTextColor(dc, kfg);
            DrawTextW(dc, ktxt, -1, &ktr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        } else {
            TbKey k = actions ? resolved->action[item] : resolved->tool[item];
            bool is_auto = !actions && ((resolved->tool_auto & (1u << item)) != 0);
            bool is_custom = actions ? ((g_pref.cfg.toolbar.action_key_custom & (1u << item)) != 0)
                                     : ((g_pref.cfg.toolbar.tool_key_custom & (1u << item)) != 0);
            bool key_hot = !lifted && hovered && hover_part == HIT_KEY;

            WCHAR ktxt[64];
            COLORREF kfg;
            HFONT kf = g_pref_style.small ? g_pref_style.small : g_pref_style.body;
            if (recording) {
                UINT m = pref_held_mods();
                ktxt[0] = 0;
                if (m) {
                    if (m & MOD_WIN) lstrcatW(ktxt, L"Win+");
                    if (m & MOD_CONTROL) lstrcatW(ktxt, L"Ctrl+");
                    if (m & MOD_ALT) lstrcatW(ktxt, L"Alt+");
                    if (m & MOD_SHIFT) lstrcatW(ktxt, L"Shift+");
                } else {
                    lstrcpynW(ktxt, T(HKF_PRESS), COUNTOF(ktxt));
                }
                kfg = g_pref_style.high ? g_pref_style.ink : g_pref_style.chip_done_fg;
                kf = g_pref_style.small_sel ? g_pref_style.small_sel : g_pref_style.body;
            } else if (k.vk) {
                hotkey_format(k.mod, k.vk, ktxt);
                kfg = !enabled ? pref_tone(bg, g_pref_style.muted, 135) : is_auto ? g_pref_style.muted : g_pref_style.ink;
                if (is_custom && enabled && g_pref_style.small_sel)
                    kf = g_pref_style.small_sel;
            } else {
                lstrcpynW(ktxt, T(UNSET), COUNTOF(ktxt));
                kfg = !enabled ? pref_tone(bg, g_pref_style.muted, 115) : pref_tone(bg, g_pref_style.muted, 175);
            }

            SelectObject(dc, kf);
            RECT vis_kr = kr;
            if (!recording) {
                SIZE ksz = {0};
                GetTextExtentPoint32W(dc, ktxt, lstrlenW(ktxt), &ksz);
                int vis_w = CLAMPI(ksz.cx + pref_dip(h, 16), pref_dip(h, 40), kr.right - kr.left);
                vis_kr.left = kr.right - vis_w;
            }
            float krad = (float)pref_dip(h, 5);
            if (recording || k.vk || key_hot) {
                float kbw = recording ? MAXI(1.5f, pref_dip(h, 15) / 10.f) : 1.f;
                COLORREF kbg = recording ? (g_pref_style.high ? g_pref_style.card : g_pref_style.chip_done_bg)
                             : key_hot   ? pref_tone(g_pref_style.card, g_pref_style.ink, g_pref_style.dark ? 16 : 6)
                             : g_pref_style.dark ? pref_tone(g_pref_style.card, g_pref_style.field, 140)
                                                 : g_pref_style.card;
                COLORREF kbd = recording ? (g_pref_style.high ? g_pref_style.ink : g_pref_style.accent)
                             : g_pref_style.high ? g_pref_style.ink
                             : key_hot    ? pref_tone(g_pref_style.line, g_pref_style.accent, 110)
                             : (is_custom && k.vk && enabled) ? pref_tone(g_pref_style.line, g_pref_style.accent,
                                                                          g_pref_style.dark ? 110 : 85)
                             : g_pref_style.dark ? g_pref_style.line
                                                 : pref_tone(g_pref_style.card, g_pref_style.line, 210);
                pref_px_round((float)vis_kr.left, (float)vis_kr.top, (float)vis_kr.right, (float)vis_kr.bottom, krad, kbg);
                pref_px_shape((float)vis_kr.left, (float)vis_kr.top, (float)vis_kr.right, (float)vis_kr.bottom, krad, kbw,
                              kbd);
            }
            RECT ktr = {vis_kr.left + pref_dip(h, 6), vis_kr.top, vis_kr.right - pref_dip(h, 6), vis_kr.bottom};
            SetTextColor(dc, kfg);
            DrawTextW(dc, ktxt, -1, &ktr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
            key_left = kr.left;
        }
    }

    SelectObject(dc, g_pref_style.body);
    int tx1 = key_left - pref_dip(h, 10);
    if (tx1 > tx0) {
        RECT nr = {tx0, row.top, tx1, row.bottom};
        SetTextColor(dc, enabled ? g_pref_style.ink : g_pref_style.muted);
        DrawTextW(dc, name, nlen, &nr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    }
    SelectObject(dc, old);
    if (focused && !recording)
        pref_focus_ring(h, dc, (RECT){row.left + 1, row.top + 1, row.right - 1, row.bottom - 1}, pref_dip(h, 7),
                        g_pref_style.high ? g_pref_style.ink : g_pref_style.accent);
}

void pref_draw_tool_list(HWND h, HDC dc)
{
    ToolListState *st = (ToolListState *)GetWindowLongPtrW(h, GWLP_USERDATA);
    RECT rc;
    GetClientRect(h, &rc);
    SetDCBrushColor(dc, g_pref_style.card);
    FillRect(dc, &rc, GetStockObject(DC_BRUSH));
    if (!st)
        return;

    int rh = pref_toollist_row_height(h);
    bool actions = pref_is_action_list(h);
    int count = actions ? TB_ACT_COUNT : T_LAST;
    const uint8_t *src_order = pref_list_order(h);
    unsigned en_mask = *pref_list_enabled(h);
    unsigned fold_mask = *pref_list_folded(h);
    int order[LIST_MAX];
    for (int i = 0; i < count; i++)
        order[i] = src_order[i];
    int dragged_item = (st->dragging && st->drag_src >= 0 && st->drag_src < count) ? order[st->drag_src] : -1;
    if (st->dragging && dragged_item >= 0 && st->drag_dst >= 0 && st->drag_dst < count && st->drag_src != st->drag_dst) {
        int tmp = order[st->drag_src];
        if (st->drag_src < st->drag_dst)
            for (int i = st->drag_src; i < st->drag_dst; i++) order[i] = order[i + 1];
        else
            for (int i = st->drag_src; i > st->drag_dst; i--) order[i] = order[i - 1];
        order[st->drag_dst] = tmp;
    }

    ToolbarLayout preview = g_pref.cfg.toolbar;
    if (!actions && st->dragging) {
        for (int i = 0; i < count; i++)
            preview.order[i] = (uint8_t)order[i];
    }
    ToolbarKeys resolved;
    toolbar_resolve_keys(&preview, &resolved);

    bool show_key = pref_show_focus(h);
    for (int i = 0; i < count; i++) {
        RECT row = {0, i * rh, rc.right, (i + 1) * rh};
        bool skip_div = (!st->dragging && (st->hover_row == i || st->hover_row == i - 1)) ||
                        (st->dragging && (st->drag_dst == i || st->drag_dst == i - 1));
        if (i > 0 && !skip_div) {
            SetDCBrushColor(dc, g_pref_style.hairline);
            FillRect(dc, &(RECT){pref_dip(h, 4), row.top, rc.right - pref_dip(h, 4), row.top + 1},
                     GetStockObject(DC_BRUSH));
        }
        if (st->dragging && i == st->drag_dst) {
            pref_px_round((float)row.left, (float)row.top + 1.f, (float)row.right, (float)row.bottom - 1.f,
                          (float)pref_dip(h, 6), pref_tone(g_pref_style.card, g_pref_style.accent, 18));
            continue;
        }
        int item = order[i];
        bool en = (en_mask & (1u << item)) != 0;
        bool fd = (fold_mask & (1u << item)) != 0;
        bool hov = !st->dragging && st->hover_row == i;
        draw_tool_row(h, dc, row, i, count, actions, item, en, fd, hov, hov ? st->hover_part : HIT_ROW, false,
                      show_key && st->focus_row == i, !st->dragging && st->rec_row == i, &resolved);
    }

    if (st->dragging && dragged_item >= 0) {
        int top = CLAMPI(st->drag_y - rh / 2, 0, MAXI(0, rc.bottom - rh));
        RECT row = {0, top, rc.right, top + rh};
        bool en = (en_mask & (1u << dragged_item)) != 0;
        bool fd = (fold_mask & (1u << dragged_item)) != 0;
        draw_tool_row(h, dc, row, st->drag_dst, count, actions, dragged_item, en, fd, true, HIT_ROW, true, false,
                      false, &resolved);
    }
}

void pref_draw_tool_preview(HWND h, HDC dc)
{
    ToolPreviewState *st = (ToolPreviewState *)GetWindowLongPtrW(h, GWLP_USERDATA);
    RECT rc;
    GetClientRect(h, &rc);
    SetDCBrushColor(dc, g_pref_style.card);
    FillRect(dc, &rc, GetStockObject(DC_BRUSH));
    if (!st)
        return;

    st->nslots = 0;
    COLORREF stage_bg = g_pref_style.high ? g_pref_style.paper
                      : g_pref_style.dark ? g_pref_style.well
                                          : pref_tone(g_pref_style.card, g_pref_style.ink, 4);
    float srad = (float)pref_dip(h, 10), rad = (float)pref_dip(h, 9);
    pref_px_round((float)rc.left, (float)rc.top, (float)rc.right, (float)rc.bottom, srad, stage_bg);
    if (g_pref_style.high)
        pref_px_shape((float)rc.left, (float)rc.top, (float)rc.right, (float)rc.bottom, srad, 1.f, g_pref_style.ink);

    bool fold_on = g_pref.cfg.toolbar.fold;
    uint8_t bar_tools[T_LAST], bar_acts[TB_ACT_COUNT], more_items[T_LAST + TB_ACT_COUNT];
    bool more_act[T_LAST + TB_ACT_COUNT];
    int n_bt = 0, n_ba = 0, n_more = 0;

    for (int i = 0; i < T_LAST; i++) {
        uint8_t t = g_pref.cfg.toolbar.order[i];
        unsigned bit = 1u << t;
        if (!(g_pref.cfg.toolbar.enabled & bit))
            continue;
        if (fold_on && (g_pref.cfg.toolbar.folded & bit)) {
            more_items[n_more] = t;
            more_act[n_more++] = false;
        } else {
            bar_tools[n_bt++] = t;
        }
    }
    for (int i = 0; i < TB_ACT_COUNT; i++) {
        uint8_t a = g_pref.cfg.toolbar.action_order[i];
        unsigned bit = 1u << a;
        if (!(g_pref.cfg.toolbar.action_enabled & bit))
            continue;
        if (fold_on && (g_pref.cfg.toolbar.action_folded & bit)) {
            more_items[n_more] = a;
            more_act[n_more++] = true;
        } else {
            bar_acts[n_ba++] = a;
        }
    }

    /* Main bar button count + separators */
    int n_hist = fold_on ? 1 : 2;
    bool has_right = n_ba > 0 || fold_on;
    int n_seps = (n_bt > 0 ? 1 : 0) + (has_right ? 1 : 0);
    int n_btns = n_bt + n_hist + n_ba + (fold_on ? 1 : 0);
    int avail = MAXI(pref_dip(h, 80), (rc.right - rc.left) - pref_dip(h, 24));
    int bs = pref_dip(h, 24), sep_w = pref_dip(h, 7), pad_x = pref_dip(h, 8);
    while (bs > pref_dip(h, 14) && n_btns * bs + n_seps * sep_w + 2 * pad_x > avail)
        bs--;
    int bh = pref_dip(h, 34);
    int bar_w = MINI(avail + pref_dip(h, 8), n_btns * bs + n_seps * sep_w + 2 * pad_x);
    int x = (rc.left + rc.right - bar_w) / 2;
    int mh = pref_dip(h, 28);
    int total_h = n_more > 0 ? bh + pref_dip(h, 8) + mh : bh;
    int bar_y = rc.top + ((rc.bottom - rc.top) - total_h) / 2;

    if (!g_pref_style.high)
        pref_px_round((float)x, (float)bar_y + 1.f, (float)(x + bar_w), (float)(bar_y + bh) + 1.5f, rad,
                      pref_tone(stage_bg, g_pref_style.ink, g_pref_style.dark ? 45 : 14));
    pref_px_round((float)x, (float)bar_y, (float)(x + bar_w), (float)(bar_y + bh), rad, g_pref_style.card);
    pref_px_shape((float)x, (float)bar_y, (float)(x + bar_w), (float)(bar_y + bh), rad, 1.f, g_pref_style.line);

    int cx = x + pad_x;
    int isz = CLAMPI(bs - pref_dip(h, 9), pref_dip(h, 10), pref_dip(h, 15));
    int iy = bar_y + (bh - bs) / 2;
    COLORREF hot_bg = pref_tone(g_pref_style.card, g_pref_style.ink, g_pref_style.dark ? 22 : 12);

    for (int i = 0; i < n_bt; i++) {
        RECT br = {cx, iy, cx + bs, iy + bs};
        int si = st->nslots;
        if (si < COUNTOF(st->slots)) {
            st->slots[si].rc = br;
            st->slots[si].actions = false;
            st->slots[si].item = bar_tools[i];
            st->nslots++;
        }
        if (st->hover_idx == si)
            pref_px_round((float)br.left + 1.f, (float)br.top + 1.f, (float)br.right - 1.f, (float)br.bottom - 1.f,
                          (float)pref_dip(h, 5), hot_bg);
        RECT ib = {br.left + (bs - isz) / 2, br.top, br.left + (bs + isz) / 2, br.bottom};
        pref_icon(ib, IC_RECT + bar_tools[i] - T_RECT, g_pref_style.ink);
        cx += bs;
    }
    if (n_bt > 0) {
        int sx = cx + sep_w / 2;
        SetDCBrushColor(dc, g_pref_style.line);
        FillRect(dc, &(RECT){sx, bar_y + pref_dip(h, 7), sx + 1, bar_y + bh - pref_dip(h, 7)}, GetStockObject(DC_BRUSH));
        cx += sep_w;
    }
    for (int u = 0; u < n_hist; u++) {
        RECT br = {cx, iy, cx + bs, iy + bs};
        RECT ib = {br.left + (bs - isz) / 2, br.top, br.left + (bs + isz) / 2, br.bottom};
        pref_icon(ib, u == 0 ? IC_UNDO : IC_REDO, g_pref_style.muted);
        cx += bs;
    }
    if (has_right) {
        int sx = cx + sep_w / 2;
        SetDCBrushColor(dc, g_pref_style.line);
        FillRect(dc, &(RECT){sx, bar_y + pref_dip(h, 7), sx + 1, bar_y + bh - pref_dip(h, 7)}, GetStockObject(DC_BRUSH));
        cx += sep_w;
    }
    int more_pos = n_ba;
    if (fold_on) {
        while (more_pos > 0 && (bar_acts[more_pos - 1] == TB_ACT_CLOSE || bar_acts[more_pos - 1] == TB_ACT_COPY))
            more_pos--;
    }
    for (int i = 0; i <= n_ba; i++) {
        if (fold_on && i == more_pos) {
            RECT br = {cx, iy, cx + bs, iy + bs};
            if (n_more > 0)
                pref_px_round((float)br.left + 1.f, (float)br.top + 1.f, (float)br.right - 1.f, (float)br.bottom - 1.f,
                              (float)pref_dip(h, 5), pref_tone(g_pref_style.card, g_pref_style.ink,
                                                               g_pref_style.dark ? 22 : 10));
            draw_three_dots(h, br, g_pref_style.ink);
            cx += bs;
        }
        if (i == n_ba)
            break;
        RECT br = {cx, iy, cx + bs, iy + bs};
        int si = st->nslots;
        if (si < COUNTOF(st->slots)) {
            st->slots[si].rc = br;
            st->slots[si].actions = true;
            st->slots[si].item = bar_acts[i];
            st->nslots++;
        }
        bool is_copy = bar_acts[i] == TB_ACT_COPY;
        if (is_copy) {
            COLORREF cbg = g_pref_style.high ? g_pref_style.selected : g_pref_style.accent;
            if (st->hover_idx == si && !g_pref_style.high)
                cbg = pref_tone(cbg, g_pref_style.ink, g_pref_style.dark ? 18 : 24);
            pref_px_round((float)br.left + 1.f, (float)br.top + 1.f, (float)br.right - 1.f, (float)br.bottom - 1.f,
                          (float)pref_dip(h, 6), cbg);
            if (g_pref_style.high)
                pref_px_shape((float)br.left + 1.f, (float)br.top + 1.f, (float)br.right - 1.f,
                              (float)br.bottom - 1.f, (float)pref_dip(h, 6), 1.f, g_pref_style.ink);
        } else if (st->hover_idx == si) {
            pref_px_round((float)br.left + 1.f, (float)br.top + 1.f, (float)br.right - 1.f, (float)br.bottom - 1.f,
                          (float)pref_dip(h, 5), hot_bg);
        }
        RECT ib = {br.left + (bs - isz) / 2, br.top, br.left + (bs + isz) / 2, br.bottom};
        pref_icon(ib, IC_UNDO + (kPrefActionBtns[bar_acts[i]] - B_UNDO),
                  is_copy ? g_pref_style.on_accent : g_pref_style.ink);
        cx += bs;
    }

    if (n_more > 0) {
        int m_bs = pref_dip(h, 22), m_pad = pref_dip(h, 8);
        while (m_bs > pref_dip(h, 13) && (n_more + 1) * m_bs + 2 * m_pad > avail)
            m_bs--;
        int mw = MINI(avail + pref_dip(h, 8), (n_more + 1) * m_bs + 2 * m_pad);
        int mx = (rc.left + rc.right - mw) / 2;
        int my = bar_y + bh + pref_dip(h, 8);
        if (!g_pref_style.high)
            pref_px_round((float)mx, (float)my + 1.f, (float)(mx + mw), (float)(my + mh) + 1.f,
                          (float)pref_dip(h, 7), pref_tone(stage_bg, g_pref_style.ink, g_pref_style.dark ? 45 : 14));
        pref_px_round((float)mx, (float)my, (float)(mx + mw), (float)(my + mh), (float)pref_dip(h, 7),
                      g_pref_style.card);
        pref_px_shape((float)mx, (float)my, (float)(mx + mw), (float)(my + mh), (float)pref_dip(h, 7), 1.f,
                      g_pref_style.line);

        int mcx = mx + m_pad, miy = my + (mh - m_bs) / 2;
        int misz = CLAMPI(m_bs - pref_dip(h, 8), pref_dip(h, 10), pref_dip(h, 13));
        draw_three_dots(h, (RECT){mcx, miy, mcx + m_bs, miy + m_bs},
                        g_pref_style.high ? g_pref_style.ink : g_pref_style.muted);
        mcx += m_bs;
        for (int i = 0; i < n_more; i++) {
            RECT br = {mcx, miy, mcx + m_bs, miy + m_bs};
            int si = st->nslots;
            if (si < COUNTOF(st->slots)) {
                st->slots[si].rc = br;
                st->slots[si].actions = more_act[i];
                st->slots[si].item = more_items[i];
                st->nslots++;
            }
            if (st->hover_idx == si)
                pref_px_round((float)br.left + 1.f, (float)br.top + 1.f, (float)br.right - 1.f, (float)br.bottom - 1.f,
                              (float)pref_dip(h, 5), hot_bg);
            RECT ib = {br.left + (m_bs - misz) / 2, br.top, br.left + (m_bs + misz) / 2, br.bottom};
            int ic = more_act[i] ? IC_UNDO + (kPrefActionBtns[more_items[i]] - B_UNDO) : IC_RECT + more_items[i] - T_RECT;
            pref_icon(ib, ic, g_pref_style.ink);
            mcx += m_bs;
        }
    }
}

LRESULT CALLBACK pref_toolpreview_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    ToolPreviewState *st = (ToolPreviewState *)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (m == WM_NCCREATE) {
        st = mem_alloc(sizeof *st);
        if (!st)
            return FALSE;
        memset(st, 0, sizeof *st);
        st->hover_idx = -1;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)st);
        return TRUE;
    }
    if (!st)
        return DefWindowProcW(h, m, wp, lp);
    switch (m) {
    case WM_NCDESTROY:
        SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        mem_free(st);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
    case WM_PRINTCLIENT: {
        PAINTSTRUCT ps;
        HDC dc = m == WM_PAINT ? BeginPaint(h, &ps) : (HDC)wp;
        pref_paint_control(h, dc, pref_draw_tool_preview);
        if (m == WM_PAINT)
            EndPaint(h, &ps);
        return 0;
    }
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT && (HWND)wp == h) {
            SetCursor(LoadCursorW(NULL, st->hover_idx >= 0 ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_MOUSEMOVE: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        int hit = -1;
        for (int i = 0; i < st->nslots; i++)
            if (PtInRect(&st->slots[i].rc, p)) {
                hit = i;
                break;
            }
        if (hit != st->hover_idx) {
            st->hover_idx = hit;
            InvalidateRect(h, NULL, FALSE);
        }
        TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (st->hover_idx != -1) {
            st->hover_idx = -1;
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_LBUTTONUP: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        for (int i = 0; i < st->nslots; i++) {
            if (PtInRect(&st->slots[i].rc, p)) {
                bool actions = st->slots[i].actions;
                uint8_t item = st->slots[i].item;
                pref_set_toolbar_tab(actions ? 1 : 0);
                HWND page = g_pref.page[PG_TOOLBAR];
                HWND list = page ? GetDlgItem(page, actions ? PREF_ACTION_LIST : PREF_TOOL_LIST) : NULL;
                if (list) {
                    const uint8_t *ord = pref_list_order(list);
                    int cnt = pref_list_count(list), row = 0;
                    for (int k = 0; k < cnt; k++)
                        if (ord[k] == item) {
                            row = k;
                            break;
                        }
                    ToolListState *lst = (ToolListState *)GetWindowLongPtrW(list, GWLP_USERDATA);
                    if (lst)
                        lst->focus_row = row;
                    g_pref_style.key_focus = true;
                    SendMessageW(g_pref.dlg, WM_CHANGEUISTATE, MAKEWPARAM(UIS_CLEAR, UISF_HIDEFOCUS), 0);
                    SetFocus(list);
                    pref_reveal_tool_row(list, row);
                    InvalidateRect(list, NULL, FALSE);
                }
                break;
            }
        }
        return 0;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}

typedef struct {
    int hover;
} ToolTabsState;

static void toolbar_tab_counts(bool actions, int *bar_cnt, int *more_cnt, int *en_cnt)
{
    int cnt = actions ? TB_ACT_COUNT : T_LAST;
    unsigned en = actions ? g_pref.cfg.toolbar.action_enabled : g_pref.cfg.toolbar.enabled;
    unsigned fd = actions ? g_pref.cfg.toolbar.action_folded : g_pref.cfg.toolbar.folded;
    int b = 0, m = 0, e = 0;
    for (int i = 0; i < cnt; i++) {
        unsigned bit = 1u << (actions ? i : i + T_RECT);
        if (!(en & bit))
            continue;
        e++;
        if (g_pref.cfg.toolbar.fold && (fd & bit))
            m++;
        else
            b++;
    }
    *bar_cnt = b;
    *more_cnt = m;
    *en_cnt = e;
}

static void draw_tool_tabs(HWND h, HDC dc)
{
    ToolTabsState *st = (ToolTabsState *)GetWindowLongPtrW(h, GWLP_USERDATA);
    RECT rc;
    GetClientRect(h, &rc);
    SetDCBrushColor(dc, g_pref_style.card);
    FillRect(dc, &rc, GetStockObject(DC_BRUSH));
    if (!st)
        return;

    int half = (rc.right - rc.left) / 2;
    HGDIOBJ old = SelectObject(dc, g_pref_style.body);
    SetBkMode(dc, TRANSPARENT);
    for (int t = 0; t < 2; t++) {
        RECT tr = {rc.left + t * half, rc.top, t == 0 ? rc.left + half : rc.right, rc.bottom};
        bool active = g_pref.toolbar_tab == t;
        bool hot = !active && st->hover == t;
        if (hot) {
            RECT hr = tr;
            InflateRect(&hr, -pref_dip(h, 6), -pref_dip(h, 6));
            pref_px_round((float)hr.left, (float)hr.top, (float)hr.right, (float)hr.bottom, (float)pref_dip(h, 6),
                          pref_tone(g_pref_style.card, g_pref_style.ink, g_pref_style.dark ? 16 : 6));
        }
        int bc, mc, ec;
        toolbar_tab_counts(t == 1, &bc, &mc, &ec);
        WCHAR label[96];
        const WCHAR *base = t == 0 ? T(P_TOOLBAR) : T(P_TOOLBAR_ACTIONS);
        if (g_pref.cfg.toolbar.fold)
            wsprintfW(label, L"%s (%d/%d)", base, bc, mc);
        else
            wsprintfW(label, L"%s (%d)", base, ec);
        HFONT tf = active && g_pref_style.nav_sel ? g_pref_style.nav_sel : g_pref_style.body;
        SelectObject(dc, tf);
        SetTextColor(dc, active ? g_pref_style.ink : (hot ? g_pref_style.ink : g_pref_style.muted));
        RECT lr = tr;
        InflateRect(&lr, -pref_dip(h, 6), 0);
        DrawTextW(dc, label, -1, &lr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        if (active) {
            SIZE lsz = {0};
            GetTextExtentPoint32W(dc, label, lstrlenW(label), &lsz);
            int max_bw = MAXI(pref_dip(h, 16), (tr.right - tr.left) - pref_dip(h, 12));
            int bw = MINI(max_bw, MAXI(pref_dip(h, 36), lsz.cx + pref_dip(h, 16)));
            int bx = (tr.left + tr.right - bw) / 2;
            float bar_h = MAXI(2.f, (float)pref_dip(h, 25) / 10.f);
            pref_px_round((float)bx, (float)rc.bottom - bar_h, (float)(bx + bw), (float)rc.bottom, bar_h * 0.5f,
                          g_pref_style.high ? g_pref_style.ink : g_pref_style.accent);
        }
    }
    SelectObject(dc, old);
    if (pref_show_focus(h))
        pref_focus_ring(h, dc, (RECT){rc.left + 1, rc.top + 1, rc.right - 1, rc.bottom - 1}, pref_dip(h, 7),
                        g_pref_style.high ? g_pref_style.ink : g_pref_style.accent);
}

LRESULT CALLBACK pref_tooltabs_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    ToolTabsState *st = (ToolTabsState *)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (m == WM_NCCREATE) {
        st = mem_alloc(sizeof *st);
        if (!st)
            return FALSE;
        st->hover = -1;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)st);
        return TRUE;
    }
    if (!st)
        return DefWindowProcW(h, m, wp, lp);
    pref_track_key_focus(m, wp);
    switch (m) {
    case WM_NCDESTROY:
        SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        mem_free(st);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
    case WM_PRINTCLIENT: {
        PAINTSTRUCT ps;
        HDC dc = m == WM_PAINT ? BeginPaint(h, &ps) : (HDC)wp;
        pref_paint_control(h, dc, draw_tool_tabs);
        if (m == WM_PAINT)
            EndPaint(h, &ps);
        return 0;
    }
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT && (HWND)wp == h) {
            SetCursor(LoadCursorW(NULL, IDC_HAND));
            return TRUE;
        }
        break;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS;
    case WM_MOUSEMOVE: {
        RECT rc;
        GetClientRect(h, &rc);
        int x = GET_X_LPARAM(lp);
        int hv = x < (rc.left + rc.right) / 2 ? 0 : 1;
        if (hv != st->hover) {
            st->hover = hv;
            InvalidateRect(h, NULL, FALSE);
        }
        TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (st->hover != -1) {
            st->hover = -1;
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_LBUTTONUP: {
        RECT rc;
        GetClientRect(h, &rc);
        int tab = GET_X_LPARAM(lp) < (rc.left + rc.right) / 2 ? 0 : 1;
        SetFocus(h);
        pref_set_toolbar_tab(tab);
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == VK_LEFT || wp == VK_RIGHT || wp == VK_SPACE) {
            pref_set_toolbar_tab(wp == VK_SPACE ? 1 - g_pref.toolbar_tab : (wp == VK_LEFT ? 0 : 1));
            g_pref_style.key_focus = true;
            SendMessageW(g_pref.dlg, WM_CHANGEUISTATE, MAKEWPARAM(UIS_CLEAR, UISF_HIDEFOCUS), 0);
            return 0;
        }
        break;
    }
    return DefWindowProcW(h, m, wp, lp);
}
