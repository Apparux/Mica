/* Annotation font picker subview inside the anchored overlay style popup. */
#include "overlay/ov_popup_internal.h"
#include "core/lang.h"
#include "ui/font_list.h"

#define P g_ov_pop

static bool fp_has_divider(void)
{
    return P.font_rec_count > 0 && P.font_count > P.font_rec_count;
}

static int fp_row_y(int row)
{
    int y = row * P.font_row_h;
    if (fp_has_divider() && row > P.font_rec_count)
        y += P.font_sep_h;
    return y;
}

static int fp_div_y(void)
{
    return (1 + P.font_rec_count) * P.font_row_h + P.font_sep_h / 2;
}

static int fp_row_at_content_y(int cy)
{
    if (cy < 0 || cy >= P.font_content_h || P.font_row_h <= 0)
        return -1;
    if (fp_has_divider()) {
        int div_top = (1 + P.font_rec_count) * P.font_row_h;
        if (cy >= div_top && cy < div_top + P.font_sep_h)
            return -1;
        if (cy >= div_top + P.font_sep_h)
            cy -= P.font_sep_h;
    }
    int r = cy / P.font_row_h;
    return (r >= 0 && r <= P.font_count) ? r : -1;
}

static RECT fp_sb_thumb(void)
{
    if (P.font_max_scroll <= 0)
        return (RECT){0};
    int th = P.fp_sb_track_rc.bottom - P.fp_sb_track_rc.top;
    int vh = P.fp_list_rc.bottom - P.fp_list_rc.top;
    if (th <= 0 || vh <= 0)
        return (RECT){0};
    int thumb_h = MAXI(ov_pop_ps(22), (int)((int64_t)th * (int64_t)vh / MAXI(1, P.font_content_h)));
    if (thumb_h > th)
        thumb_h = th;
    int range = th - thumb_h;
    int ty = P.fp_sb_track_rc.top + (range > 0 ? (int)((int64_t)P.font_scroll * (int64_t)range / P.font_max_scroll) : 0);
    int pad_x = ov_pop_ps(2);
    return (RECT){P.fp_sb_track_rc.left + pad_x, ty, P.fp_sb_track_rc.right - pad_x, ty + thumb_h};
}

static int fp_active_row(void)
{
    uint16_t fid = ov_text_active_font();
    if (fid == 0)
        return 0;
    const WCHAR *name = annot_font_name(fid);
    if (!name || !name[0])
        return 0;
    int total_cat = 0;
    const FontEntry *entries = font_list_get(&total_cat);
    if (!entries || total_cat <= 0)
        return -1;
    for (int i = 0; i < P.font_count; i++) {
        int ci = P.font_idx[i];
        if (ci >= 0 && ci < total_cat && CompareStringOrdinal(entries[ci].face, -1, name, -1, TRUE) == CSTR_EQUAL)
            return i + 1;
    }
    return -1;
}

static void draw_back_arrow(const Surf *s, float cx, float cy, uint32_t col)
{
    float aw = 3.6f * P.s, ah = 3.2f * P.s, w = MAXI(1.3f, 1.4f * P.s);
    d_line(s, cx - aw, cy, cx + aw, cy, w, col, 255);
    d_line(s, cx - aw, cy, cx - aw + ah, cy - ah, w, col, 255);
    d_line(s, cx - aw, cy, cx - aw + ah, cy + ah, w, col, 255);
}

static void draw_check_mark(const Surf *s, float cx, float cy, uint32_t col)
{
    float w = MAXI(1.4f, 1.5f * P.s);
    d_line(s, cx - 3.6f * P.s, cy + 0.2f * P.s, cx - 1.0f * P.s, cy + 2.9f * P.s, w, col, 255);
    d_line(s, cx - 1.0f * P.s, cy + 2.9f * P.s, cx + 4.0f * P.s, cy - 2.6f * P.s, w, col, 255);
}

void ov_fp_format_label(uint16_t fid, WCHAR *out, int cap)
{
    if (!out || cap <= 0)
        return;
    if (fid == 0) {
        WCHAR tmp[128];
        const WCHAR *def = ui_font_face();
        wsprintfW(tmp, T(ANNO_FONT_DEFAULT), (def && def[0]) ? def : L"Segoe UI");
        lstrcpynW(out, tmp, cap);
    } else {
        const WCHAR *name = annot_font_name(fid);
        if (!name || !name[0])
            name = ui_font_face();
        lstrcpynW(out, (name && name[0]) ? name : L"Segoe UI", cap);
    }
}

void ov_fp_reload_list(void)
{
    P.font_has_script = (font_lang_script_cap() != FONT_CAP_LATIN);
    if (!P.font_has_script && P.font_filter == 1)
        P.font_filter = 2;
    int total_cat = 0;
    font_list_get(&total_cat);
    if (total_cat > P.font_idx_cap) {
        int ncap = MAXI(total_cat, 64);
        int *ni = mem_grow(P.font_idx, (size_t)ncap * sizeof *ni);
        if (ni) {
            P.font_idx = ni;
            P.font_idx_cap = ncap;
        }
    }
    P.font_rec_count = 0;
    P.font_count = (P.font_idx && P.font_idx_cap > 0)
                       ? font_list_order(false, P.font_filter, P.font_idx, P.font_idx_cap, &P.font_rec_count)
                       : 0;
    P.font_content_h = (1 + P.font_count) * P.font_row_h + (fp_has_divider() ? P.font_sep_h : 0);
    int list_h = P.fp_list_rc.bottom - P.fp_list_rc.top;
    P.font_max_scroll = MAXI(0, P.font_content_h - list_h);
    P.font_scroll = CLAMPI(P.font_scroll, 0, P.font_max_scroll);
}

void ov_fp_scroll_to_active(void)
{
    int r = fp_active_row();
    if (r < 0) {
        P.font_scroll = 0;
        return;
    }
    int ry = fp_row_y(r);
    int list_h = P.fp_list_rc.bottom - P.fp_list_rc.top;
    if (ry < P.font_scroll || ry + P.font_row_h > P.font_scroll + list_h)
        P.font_scroll = CLAMPI(ry - (list_h - P.font_row_h) / 2, 0, P.font_max_scroll);
}

void ov_fp_build_layout(void)
{
    int pad = ov_pop_ps(8), gap = ov_pop_ps(5), hdr_h = ov_pop_ps(26), pill_h = ov_pop_ps(24);
    P.w = ov_pop_ps(268);
    int y0 = pad;
    P.fp_back_rc = (RECT){pad, y0, pad + ov_pop_ps(74), y0 + hdr_h};
    P.fp_title_rc = (RECT){P.fp_back_rc.right + ov_pop_ps(6), y0, P.w - pad - ov_pop_ps(2), y0 + hdr_h};

    int y1 = y0 + hdr_h + ov_pop_ps(6);
    P.font_has_script = (font_lang_script_cap() != FONT_CAP_LATIN);
    if (P.font_has_script) {
        P.fp_pill_cnt = 3;
        P.fp_pill_filter[0] = 0;
        P.fp_pill_filter[1] = 1;
        P.fp_pill_filter[2] = 2;
    } else {
        P.fp_pill_cnt = 2;
        P.fp_pill_filter[0] = 0;
        P.fp_pill_filter[1] = 2;
    }
    int avail_w = P.w - pad * 2 - gap * (P.fp_pill_cnt - 1);
    int pw = avail_w / P.fp_pill_cnt;
    int px = pad;
    for (int i = 0; i < P.fp_pill_cnt; i++) {
        int r = (i == P.fp_pill_cnt - 1) ? (P.w - pad) : (px + pw);
        P.fp_pill_rc[i] = (RECT){px, y1, r, y1 + pill_h};
        px += pw + gap;
    }

    P.fp_hdr_div_y = y1 + pill_h + ov_pop_ps(6);
    int list_top = P.fp_hdr_div_y + 1 + ov_pop_ps(5);
    P.font_row_h = ov_pop_ps(26);
    P.font_sep_h = ov_pop_ps(9);
    int list_h = P.font_row_h * 8 + ov_pop_ps(12);
    int sb_w = ov_pop_ps(10);
    P.fp_list_rc = (RECT){pad, list_top, P.w - pad, list_top + list_h};
    P.fp_sb_track_rc = (RECT){P.fp_list_rc.right - sb_w, list_top + ov_pop_ps(2),
                              P.fp_list_rc.right, list_top + list_h - ov_pop_ps(2)};
    P.h = list_top + list_h + pad;
    ov_fp_reload_list();
}

int ov_fp_hit_test(POINT pt)
{
    if (PtInRect(&P.fp_back_rc, pt))
        return FP_HIT_BACK;
    for (int i = 0; i < P.fp_pill_cnt; i++)
        if (PtInRect(&P.fp_pill_rc[i], pt))
            return FP_HIT_PILL0 + i;
    if (P.font_max_scroll > 0 && PtInRect(&P.fp_sb_track_rc, pt))
        return FP_HIT_SB;
    if (PtInRect(&P.fp_list_rc, pt)) {
        int right_lim = P.font_max_scroll > 0 ? P.fp_sb_track_rc.left : P.fp_list_rc.right;
        if (pt.x < right_lim) {
            int row = fp_row_at_content_y(pt.y - P.fp_list_rc.top + P.font_scroll);
            if (row >= 0)
                return FP_HIT_ROW_BASE + row;
        }
    }
    return -1;
}

void ov_fp_paint(const Surf *s, float btn_rad)
{
    int pad = ov_pop_ps(8);
    /* Header: Back button + Font title */
    {
        bool hov = P.hover == FP_HIT_BACK;
        bool dn = P.down == FP_HIT_BACK && hov;
        if (hov || dn)
            ui_round_fill(s, P.fp_back_rc, btn_rad, ui_pal[dn ? P_DOWN : P_HOVER], 255);
        float cy = (P.fp_back_rc.top + P.fp_back_rc.bottom) * 0.5f;
        uint32_t fg = ui_pal[P_ICON];
        draw_back_arrow(s, (float)(P.fp_back_rc.left + ov_pop_ps(10)), cy, fg);
        RECT btr = {P.fp_back_rc.left + ov_pop_ps(19), P.fp_back_rc.top,
                    P.fp_back_rc.right - ov_pop_ps(3), P.fp_back_rc.bottom};
        SetTextColor(P.canvas.dc, ov_pop_cref(fg));
        DrawTextW(P.canvas.dc, T(ANNO_FONT_BACK), -1, &btr,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        SetTextColor(P.canvas.dc, ov_pop_cref(ui_pal[P_NOTE]));
        DrawTextW(P.canvas.dc, T(ANNO_FONT), -1, &P.fp_title_rc,
                  DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    }

    /* Filter pills (Recommended / Script / All) */
    for (int i = 0; i < P.fp_pill_cnt; i++) {
        int hit = FP_HIT_PILL0 + i;
        int filt = P.fp_pill_filter[i];
        RECT pr = P.fp_pill_rc[i];
        bool act = (P.font_filter == filt);
        bool hov = P.hover == hit;
        bool dn = P.down == hit && hov;
        uint32_t bg = act ? ui_pal[P_ON] : dn ? ui_pal[P_DOWN] : hov ? ui_pal[P_HOVER] : ui_pal[P_SEP];
        int alpha = (act || hov || dn) ? 255 : 95;
        ui_round_fill(s, pr, btn_rad, bg, alpha);
        const WCHAR *plbl = filt == 0 ? T(ANNO_FONT_REC) : filt == 1 ? T(ANNO_FONT_SCRIPT) : T(ANNO_FONT_ALL);
        SetTextColor(P.canvas.dc, ov_pop_cref(ui_pal[act ? P_ICON_ON : P_ICON]));
        DrawTextW(P.canvas.dc, plbl, -1, &pr,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    }

    d_fill(s, (RECT){pad, P.fp_hdr_div_y, P.w - pad, P.fp_hdr_div_y + 1}, ui_pal[P_SEP]);

    /* Clipped scrollable font list */
    int total_cat = 0;
    const FontEntry *entries = font_list_get(&total_cat);
    int active_row = fp_active_row();
    int row_right = P.font_max_scroll > 0 ? (P.fp_sb_track_rc.left - ov_pop_ps(2)) : P.fp_list_rc.right;

    GdiFlush();
    Surf s_list = *s;
    s_list.clip = P.fp_list_rc;
    int saved_dc = SaveDC(P.canvas.dc);
    IntersectClipRect(P.canvas.dc, P.fp_list_rc.left, P.fp_list_rc.top, P.fp_list_rc.right, P.fp_list_rc.bottom);

    for (int r = 0; r <= P.font_count; r++) {
        int ry = P.fp_list_rc.top + fp_row_y(r) - P.font_scroll;
        if (ry + P.font_row_h <= P.fp_list_rc.top)
            continue;
        if (ry >= P.fp_list_rc.bottom)
            break;
        RECT rr = {P.fp_list_rc.left, ry, row_right, ry + P.font_row_h};
        bool act = (r == active_row);
        bool hov = P.hover == (FP_HIT_ROW_BASE + r);
        bool dn = P.down == (FP_HIT_ROW_BASE + r) && hov;
        if (act || hov || dn) {
            RECT pill = {rr.left, rr.top + 1, rr.right, rr.bottom - 1};
            ui_round_fill(&s_list, pill, btn_rad, ui_pal[act ? P_ON : dn ? P_DOWN : P_HOVER], 255);
        }
        WCHAR def_lbl[128];
        const WCHAR *txt = L"";
        if (r == 0) {
            ov_fp_format_label(0, def_lbl, COUNTOF(def_lbl));
            txt = def_lbl;
        } else if (entries && r - 1 < P.font_count) {
            int ci = P.font_idx[r - 1];
            if (ci >= 0 && ci < total_cat)
                txt = entries[ci].face;
        }
        RECT tr = {rr.left + ov_pop_ps(8), rr.top, rr.right - ov_pop_ps(20), rr.bottom};
        SetTextColor(P.canvas.dc, ov_pop_cref(ui_pal[act ? P_ICON_ON : P_ICON]));
        DrawTextW(P.canvas.dc, txt, -1, &tr,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        if (act)
            draw_check_mark(&s_list, (float)(rr.right - ov_pop_ps(10)), (float)(rr.top + rr.bottom) * 0.5f,
                            ui_pal[P_ICON_ON]);
    }
    if (fp_has_divider()) {
        int dy = P.fp_list_rc.top + fp_div_y() - P.font_scroll;
        if (dy >= P.fp_list_rc.top && dy < P.fp_list_rc.bottom)
            d_fill(&s_list, (RECT){P.fp_list_rc.left + ov_pop_ps(6), dy, row_right - ov_pop_ps(6), dy + 1},
                   ui_pal[P_SEP]);
    }

    GdiFlush();
    RestoreDC(P.canvas.dc, saved_dc);

    /* Right-edge scrollbar thumb */
    if (P.font_max_scroll > 0) {
        RECT thumb = fp_sb_thumb();
        if (!IsRectEmpty(&thumb)) {
            bool sb_hot = P.font_sb_drag || P.hover == FP_HIT_SB;
            ui_round_fill(s, thumb, (float)(thumb.right - thumb.left) * 0.5f,
                          ui_pal[sb_hot ? P_NOTE : P_SEP], sb_hot ? 220 : 180);
        }
    }
}

void ov_fp_scroll_by(int step, POINT screen_pt)
{
    if (step == 0 || P.font_max_scroll <= 0)
        return;
    int ns = CLAMPI(P.font_scroll + step, 0, P.font_max_scroll);
    if (ns != P.font_scroll) {
        P.font_scroll = ns;
        POINT pt = screen_pt;
        ScreenToClient(P.hwnd, &pt);
        P.hover = ov_fp_hit_test(pt);
        ov_pop_render(NULL);
    }
}

bool ov_fp_sb_drag_move(POINT pt)
{
    if (!P.font_sb_drag || P.kind != POP_SIZE || !P.font_view)
        return false;
    RECT thumb = fp_sb_thumb();
    int th = P.fp_sb_track_rc.bottom - P.fp_sb_track_rc.top;
    int thumb_h = thumb.bottom - thumb.top;
    int range = MAXI(1, th - thumb_h);
    int dy = pt.y - P.font_sb_drag_y0;
    int ns = CLAMPI(P.font_sb_scroll0 + (int)((int64_t)dy * (int64_t)P.font_max_scroll / range),
                    0, P.font_max_scroll);
    if (ns != P.font_scroll) {
        P.font_scroll = ns;
        ov_pop_render(NULL);
    }
    return true;
}

bool ov_fp_sb_lbutton_down(HWND h, POINT pt)
{
    if (P.font_max_scroll <= 0)
        return false;
    RECT thumb = fp_sb_thumb();
    int th = P.fp_sb_track_rc.bottom - P.fp_sb_track_rc.top;
    int thumb_h = thumb.bottom - thumb.top;
    int range = MAXI(1, th - thumb_h);
    if (pt.y < thumb.top || pt.y >= thumb.bottom) {
        int new_top = CLAMPI(pt.y - thumb_h / 2, P.fp_sb_track_rc.top, P.fp_sb_track_rc.bottom - thumb_h);
        P.font_scroll = CLAMPI((int)((int64_t)(new_top - P.fp_sb_track_rc.top) *
                                     (int64_t)P.font_max_scroll / range),
                               0, P.font_max_scroll);
    }
    P.font_sb_drag = true;
    P.font_sb_drag_y0 = pt.y;
    P.font_sb_scroll0 = P.font_scroll;
    SetCapture(h);
    ov_pop_render(NULL);
    return true;
}

void ov_fp_click(POINT pt, int at)
{
    if (at == FP_HIT_BACK) {
        ov_pop_reopen_size(false);
    } else if (at >= FP_HIT_PILL0 && at < FP_HIT_PILL0 + P.fp_pill_cnt) {
        P.font_filter = P.fp_pill_filter[at - FP_HIT_PILL0];
        P.font_scroll = 0;
        ov_fp_reload_list();
        ov_fp_scroll_to_active();
        P.hover = ov_fp_hit_test(pt);
        ov_pop_render(NULL);
    } else if (at >= FP_HIT_ROW_BASE) {
        int row = at - FP_HIT_ROW_BASE;
        uint16_t fid = 0;
        if (row > 0 && row <= P.font_count) {
            int total_cat = 0;
            const FontEntry *entries = font_list_get(&total_cat);
            int ci = P.font_idx[row - 1];
            if (entries && ci >= 0 && ci < total_cat)
                fid = annot_font_intern(entries[ci].face);
        }
        ov_text_set_font(fid);
    }
}
