/* Image translation card palette, layout, scroll sync, layer visibility, and painting. */
#include "translate/translate_picture_internal.h"
#include "ui/ui_chrome.h"
#include <windowsx.h>

static const TrCardTone kLight = {
    .bg = 0xFFFFFF, .well = 0xF8FAFC, .well_border = 0xE2E8F0,
    .ink = 0x0F172A, .muted = 0x6E6E73, .hair = 0xE5E5EA,
    .fill = 0xF2F2F7, .hover = 0xE5E7EB, .down = 0xD1D5DB,
    .accent = 0x2563EB, .accent_hover = 0x1D4ED8, .accent_down = 0x1E40AF, .on_accent = 0xFFFFFF,
    .pill = 0xFFFFFF, .error = 0xEF4444, .ok = 0x16A34A,
    .badge_bg = 0xEFF6FF, .badge_fg = 0x2563EB, .badge_border = 0xBFDBFE,
    .sb = 0xC7C7CC,
};

static const TrCardTone kDark = {
    .bg = 0x1E293B, .well = 0x0F172A, .well_border = 0x334155,
    .ink = 0xF8FAFC, .muted = 0x94A3B8, .hair = 0x334155,
    .fill = 0x0F172A, .hover = 0x334155, .down = 0x475569,
    .accent = 0x3B82F6, .accent_hover = 0x60A5FA, .accent_down = 0x2563EB, .on_accent = 0xFFFFFF,
    .pill = 0x334155, .error = 0xF87171, .ok = 0x22C55E,
    .badge_bg = 0x1E3A5F, .badge_fg = 0x60A5FA, .badge_border = 0x2563EB,
    .sb = 0x475569,
};

static TrCardTone kHigh;

void tr_card_theme_init(bool dark)
{
    if (g_tr_card.high_contrast) {
        kHigh = (TrCardTone){
            .bg = tr_card_sys_rgb(COLOR_WINDOW), .well = tr_card_sys_rgb(COLOR_WINDOW),
            .well_border = tr_card_sys_rgb(COLOR_WINDOWTEXT), .ink = tr_card_sys_rgb(COLOR_WINDOWTEXT),
            .muted = tr_card_sys_rgb(COLOR_GRAYTEXT), .hair = tr_card_sys_rgb(COLOR_WINDOWTEXT),
            .fill = tr_card_sys_rgb(COLOR_BTNFACE), .hover = tr_card_sys_rgb(COLOR_HIGHLIGHT),
            .down = tr_card_sys_rgb(COLOR_HIGHLIGHT), .accent = tr_card_sys_rgb(COLOR_HIGHLIGHT),
            .accent_hover = tr_card_sys_rgb(COLOR_HIGHLIGHT), .accent_down = tr_card_sys_rgb(COLOR_HIGHLIGHT),
            .on_accent = tr_card_sys_rgb(COLOR_HIGHLIGHTTEXT), .pill = tr_card_sys_rgb(COLOR_WINDOW),
            .error = tr_card_sys_rgb(COLOR_HIGHLIGHT), .ok = tr_card_sys_rgb(COLOR_HIGHLIGHT),
            .badge_bg = tr_card_sys_rgb(COLOR_BTNFACE), .badge_fg = tr_card_sys_rgb(COLOR_HIGHLIGHT),
            .badge_border = tr_card_sys_rgb(COLOR_HIGHLIGHT), .sb = tr_card_sys_rgb(COLOR_BTNTEXT),
        };
        g_tr_card.c = &kHigh;
    } else {
        g_tr_card.c = dark ? &kDark : &kLight;
    }
}

static void round_fill(const Surf *s, RECT r, float radius, uint32_t c)
{
    ui_round_box(s, r, radius, 0.f, c, c);
}

static void chevron(const Surf *s, float x, float y, float size, uint32_t c)
{
    float w = fmaxf(1.2f, size * .16f);
    d_line(s, x - size / 2, y - size / 4, x, y + size / 4, w, c, 255);
    d_line(s, x, y + size / 4, x + size / 2, y - size / 4, w, c, 255);
}

static int text_width(HFONT font, const WCHAR *text)
{
    HDC dc = GetDC(g_tr_card.card);
    HGDIOBJ old = SelectObject(dc, font);
    SIZE sz = {0, 0};
    GetTextExtentPoint32W(dc, text, lstrlenW(text), &sz);
    SelectObject(dc, old);
    ReleaseDC(g_tr_card.card, dc);
    return sz.cx;
}

static void text_at(HFONT font, uint32_t color, const WCHAR *text, RECT r, UINT flags)
{
    HGDIOBJ old = SelectObject(g_tr_card.canvas.dc, font);
    SetBkMode(g_tr_card.canvas.dc, TRANSPARENT);
    SetTextColor(g_tr_card.canvas.dc, tr_card_cref(color));
    DrawTextW(g_tr_card.canvas.dc, text, -1, &r, flags | DT_NOPREFIX | DT_SINGLELINE | DT_VCENTER);
    SelectObject(g_tr_card.canvas.dc, old);
}

void tr_card_fonts_make(void)
{
    HFONT *f[] = {&g_tr_card.body, &g_tr_card.label, &g_tr_card.strong, &g_tr_card.small};
    const float size[] = {15.f, 13.f, 13.f, 12.f};
    for (int i = 0; i < 4; i++) {
        if (*f[i])
            DeleteObject(*f[i]);
        *f[i] = CreateFontW(-tr_card_cp(size[i]), 0, 0, 0, i == 2 ? FW_SEMIBOLD : FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, ui_font_face());
    }
    g_tr_card.line_h = MAXI(1, tr_card_cp(18));
    HDC dc = GetDC(g_tr_card.card);
    if (dc) {
        HGDIOBJ old = SelectObject(dc, g_tr_card.body);
        TEXTMETRICW tm = {0};
        if (GetTextMetricsW(dc, &tm) && tm.tmHeight > 0)
            g_tr_card.line_h = MAXI(1, (int)(tm.tmHeight + tm.tmExternalLeading));
        SelectObject(dc, old);
        ReleaseDC(g_tr_card.card, dc);
    }
}

void tr_card_scroll_sync(void)
{
    if (g_tr_card.collapsed || !g_tr_card.edit || !g_tr_card.card) {
        g_tr_card.sb_on = g_tr_card.sb_drag = false;
        g_tr_card.sb_track = g_tr_card.sb_thumb = g_tr_card.hit[K_SCROLL] = (RECT){0};
        return;
    }
    int total = (int)SendMessageW(g_tr_card.edit, EM_GETLINECOUNT, 0, 0);
    int first = (int)SendMessageW(g_tr_card.edit, EM_GETFIRSTVISIBLELINE, 0, 0);
    RECT cr = {0}, wr = {0};
    GetClientRect(g_tr_card.edit, &cr);
    GetWindowRect(g_tr_card.edit, &wr);
    MapWindowPoints(NULL, g_tr_card.card, (POINT *)&wr, 2);
    int lh = MAXI(1, g_tr_card.line_h);
    int vis = MAXI(1, (cr.bottom - cr.top) / lh);
    if (total <= vis || wr.bottom <= wr.top) {
        g_tr_card.sb_on = g_tr_card.sb_drag = false;
        g_tr_card.sb_track = g_tr_card.sb_thumb = g_tr_card.hit[K_SCROLL] = (RECT){0};
        return;
    }
    g_tr_card.sb_on = true;
    int left = g_tr_card.well_rc.right - tr_card_cp(10), right = g_tr_card.well_rc.right - tr_card_cp(3);
    g_tr_card.sb_track = (RECT){left, wr.top, right, wr.bottom};
    int track_h = g_tr_card.sb_track.bottom - g_tr_card.sb_track.top;
    int th = CLAMPI((track_h * vis) / total, tr_card_cp(24), track_h);
    int max_first = MAXI(1, total - vis);
    int clamped = CLAMPI(first, 0, max_first);
    int ty = g_tr_card.sb_track.top + ((track_h - th) * clamped) / max_first;
    g_tr_card.sb_thumb = (RECT){left, ty, right, ty + th};
    g_tr_card.hit[K_SCROLL] = g_tr_card.sb_track;
}

void tr_card_scroll_wheel(WPARAM wp)
{
    if (!g_tr_card.sb_on || !g_tr_card.edit)
        return;
    RECT cr = {0};
    GetClientRect(g_tr_card.edit, &cr);
    int vis = MAXI(1, (cr.bottom - cr.top) / MAXI(1, g_tr_card.line_h));
    UINT ulines = 3;
    SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &ulines, 0);
    int step = ulines == WHEEL_PAGESCROLL ? vis : MAXI(1, (int)ulines);
    g_tr_card.sb_wheel += -GET_WHEEL_DELTA_WPARAM(wp) * step;
    int lines = g_tr_card.sb_wheel / WHEEL_DELTA;
    if (lines) {
        g_tr_card.sb_wheel %= WHEEL_DELTA;
        SendMessageW(g_tr_card.edit, EM_LINESCROLL, 0, lines);
        tr_card_scroll_sync();
        if (g_tr_card.card)
            InvalidateRect(g_tr_card.card, &g_tr_card.sb_track, FALSE);
    }
}

void tr_card_set_edit_text(const WCHAR *txt)
{
    if (!g_tr_card.edit)
        return;
    g_tr_card.sb_wheel = 0;
    SetWindowTextW(g_tr_card.edit, txt ? txt : L"");
    SendMessageW(g_tr_card.edit, EM_SETSEL, 0, 0);
    SendMessageW(g_tr_card.edit, EM_SCROLLCARET, 0, 0);
}

/* Where everything is, for a card w pixels wide and h high. */
static void card_layout(int w, int h)
{
    RECT *k = g_tr_card.hit;
    int pad = tr_card_cp(PAD), chip = tr_card_cp(28), mid = tr_card_cp(HEAD_H) / 2;
    int close = tr_card_cp(26);
    k[K_CLOSE] = (RECT){w - tr_card_cp(12) - close, mid - close / 2, w - tr_card_cp(12), mid + close / 2};
    k[K_FOLD] = k[K_CLOSE];
    OffsetRect(&k[K_FOLD], -close - tr_card_cp(2), 0);
    int svc_sh = tr_card_cp(24);
    int svc_w = MINI(text_width(g_tr_card.small, g_tr_card.service) + tr_card_cp(24), (w - 2 * pad) * 40 / 100);
    svc_w = MAXI(tr_card_cp(54), svc_w);
    int svc_right = k[K_FOLD].left - tr_card_cp(6);
    k[K_SERVICE] = (RECT){svc_right - svc_w, mid - svc_sh / 2, svc_right, mid + svc_sh / 2};

    int swap_w = tr_card_cp(26), gap = tr_card_cp(4);
    int lang_room = MAXI(tr_card_cp(48), k[K_SERVICE].left - tr_card_cp(8) - pad - swap_w - 2 * gap);
    int src_want = text_width(g_tr_card.strong, tr_code_name(tr_card_code_index(g_tr_card.source))) + tr_card_cp(28);
    int dst_want = text_width(g_tr_card.strong, tr_code_name(tr_card_code_index(g_tr_card.target))) + tr_card_cp(28);
    int src_w = src_want, dst_w = dst_want;
    if (src_w + dst_w > lang_room) {
        int half = lang_room / 2;
        if (src_w <= half)
            dst_w = lang_room - src_w;
        else if (dst_w <= half)
            src_w = lang_room - dst_w;
        else
            src_w = half, dst_w = lang_room - half;
    }
    k[K_SOURCE] = (RECT){pad, mid - chip / 2, pad + src_w, mid + chip / 2};
    k[K_SWAP] = (RECT){k[K_SOURCE].right + gap, mid - chip / 2, k[K_SOURCE].right + gap + swap_w, mid + chip / 2};
    k[K_TARGET] = (RECT){k[K_SWAP].right + gap, mid - chip / 2, k[K_SWAP].right + gap + dst_w, mid + chip / 2};

    /* Segmented mode row below header */
    int seg_mid = tr_card_cp(HEAD_H) + tr_card_cp(SEG_H) / 2, sh = tr_card_cp(30), tp = tr_card_cp(3);
    int seg = MAXI(text_width(g_tr_card.label, T(TR_PIC_ORIGINAL)),
                   text_width(g_tr_card.label, T(TR_PIC_RESULT))) + tr_card_cp(24);
    int max_seg = MAXI(tr_card_cp(44), (w - 2 * pad - text_width(g_tr_card.label, T(TR_RESULT)) - tr_card_cp(12) - 2 * tp) / 2);
    seg = MINI(seg, max_seg);
    int track_w = 2 * seg + 2 * tp;
    g_tr_card.seg_track = (RECT){w - pad - track_w, seg_mid - sh / 2, w - pad, seg_mid + sh / 2};
    k[K_ORIGINAL] = (RECT){g_tr_card.seg_track.left + tp, g_tr_card.seg_track.top + tp,
                           g_tr_card.seg_track.left + tp + seg, g_tr_card.seg_track.bottom - tp};
    k[K_RESULT] = (RECT){k[K_ORIGINAL].right, g_tr_card.seg_track.top + tp,
                         g_tr_card.seg_track.right - tp, g_tr_card.seg_track.bottom - tp};

    /* Body well & status row */
    g_tr_card.well_rc = (RECT){pad, tr_card_cp(HEAD_H) + tr_card_cp(SEG_H) + tr_card_cp(2),
                               w - pad, h - tr_card_cp(FOOT_H) - tr_card_cp(STATUS_H)};
    RECT st = (RECT){pad, h - tr_card_cp(FOOT_H) - tr_card_cp(STATUS_H), w - pad, h - tr_card_cp(FOOT_H)};
    RECT retry_rc = {0};
    if (g_tr_card.retry_id >= 0 && !g_tr_card.busy) {
        WCHAR rtxt[64];
        tr_retry_label(g_tr_card.retry_id, rtxt, COUNTOF(rtxt));
        if (rtxt[0]) {
            int rw = CLAMPI(text_width(g_tr_card.small, rtxt) + tr_card_cp(18), tr_card_cp(72), (w - 2 * pad) / 2);
            int rh = tr_card_cp(22);
            int rmid = (st.top + st.bottom) / 2;
            retry_rc = (RECT){st.right - rw, rmid - rh / 2, st.right, rmid + rh / 2};
            st.right = retry_rc.left - tr_card_cp(8);
        }
    }
    g_tr_card.status_rc = st;

    /* Footer row: primary Copy Image pill on left (flex), secondary Pin / Save / Copy Text pills on right */
    int fy = h - tr_card_cp(FOOT_H) / 2, bh = tr_card_cp(32), fg = tr_card_cp(8);
    int w_copy_txt = text_width(g_tr_card.label, T(TR_COPY_RESULT)) + tr_card_cp(22);
    int w_save = text_width(g_tr_card.label, T(SC_SAVE)) + tr_card_cp(22);
    int w_pin = text_width(g_tr_card.label, T(M_PIN)) + tr_card_cp(22);
    int sec_total = w_copy_txt + w_save + w_pin + 3 * fg;
    int max_sec = (w - 2 * pad) * 66 / 100;
    if (sec_total > max_sec && sec_total > 0) {
        w_copy_txt = MAXI(tr_card_cp(54), w_copy_txt * max_sec / sec_total);
        w_save = MAXI(tr_card_cp(44), w_save * max_sec / sec_total);
        w_pin = MAXI(tr_card_cp(44), w_pin * max_sec / sec_total);
    }
    int x = w - pad;
    k[K_COPY_TEXT] = (RECT){x - w_copy_txt, fy - bh / 2, x, fy + bh / 2};
    x = k[K_COPY_TEXT].left - fg;
    k[K_SAVE] = (RECT){x - w_save, fy - bh / 2, x, fy + bh / 2};
    x = k[K_SAVE].left - fg;
    k[K_PIN] = (RECT){x - w_pin, fy - bh / 2, x, fy + bh / 2};
    x = k[K_PIN].left - fg;
    k[K_COPY_IMAGE] = (RECT){pad, fy - bh / 2, MAXI(pad + tr_card_cp(64), x), fy + bh / 2};
    k[K_SCROLL] = (RECT){0};
    k[K_RETRY] = retry_rc;
}

static SIZE card_size(int room, int height)
{
    if (g_tr_card.collapsed)
        return (SIZE){tr_card_cp(36), tr_card_cp(36)};
    int pad = tr_card_cp(PAD);
    int seg = 2 * (MAXI(text_width(g_tr_card.label, T(TR_PIC_ORIGINAL)),
                        text_width(g_tr_card.label, T(TR_PIC_RESULT))) + tr_card_cp(24)) + tr_card_cp(6);
    int need_seg = 2 * pad + text_width(g_tr_card.label, T(TR_RESULT)) + tr_card_cp(16) + seg;
    int need_foot = 2 * pad + (text_width(g_tr_card.strong, T(SH_COPY)) + tr_card_cp(26)) + tr_card_cp(8)
                  + (text_width(g_tr_card.label, T(M_PIN)) + tr_card_cp(22)) + tr_card_cp(8)
                  + (text_width(g_tr_card.label, T(SC_SAVE)) + tr_card_cp(22)) + tr_card_cp(8)
                  + (text_width(g_tr_card.label, T(TR_COPY_RESULT)) + tr_card_cp(22));
    int need = MAXI(need_seg, need_foot);
    int w = MINI(MAXI(tr_card_cp(CARD_W), MINI(need, tr_card_cp(CARD_MAX_W))), room);
    int body = tr_card_cp(BODY_MIN);
    if (g_tr_card.text.n) {
        HDC dc = GetDC(g_tr_card.card);
        HGDIOBJ old = SelectObject(dc, g_tr_card.body);
        RECT r = {0, 0, MAXI(1, w - 2 * pad - tr_card_cp(24)), 0};
        DrawTextW(dc, g_tr_card.text.p, g_tr_card.text.n, &r, DT_CALCRECT | DT_WORDBREAK | DT_EDITCONTROL | DT_NOPREFIX);
        SelectObject(dc, old);
        ReleaseDC(g_tr_card.card, dc);
        body = CLAMPI(r.bottom + tr_card_cp(22), tr_card_cp(BODY_MIN), tr_card_cp(BODY_MAX));
    }
    int h = tr_card_cp(HEAD_H) + tr_card_cp(SEG_H) + body + tr_card_cp(STATUS_H) + tr_card_cp(FOOT_H);
    return (SIZE){w, MINI(h, height)};
}

/* Keep the same visible window while folded: the OCR host tracks it by class and visibility. */
void tr_card_fit(bool beside)
{
    if (!g_tr_card.card)
        return;
    MONITORINFO mi = {sizeof mi};
    GetMonitorInfoW(MonitorFromRect(&g_tr_card.at, MONITOR_DEFAULTTONEAREST), &mi);
    const RECT *mon = &mi.rcWork;
    int gap = tr_card_cp(10);
    SIZE size = card_size(mon->right - mon->left - 2 * gap, mon->bottom - mon->top - 2 * gap);
    int w = size.cx, h = size.cy;
    RECT now;
    GetWindowRect(g_tr_card.card, &now);
    int x = now.left, y = now.top;
    if (beside) { /* to the right of the selection, else to its left, else below or above it, else inside it */
        const RECT *a = &g_tr_card.at;
        if (mon->right - gap - (a->right + gap) >= w)
            x = a->right + gap, y = a->top;
        else if (a->left - gap - (mon->left + gap) >= w)
            x = a->left - gap - w, y = a->top;
        else if (mon->bottom - gap - (a->bottom + gap) >= h)
            x = a->right - w, y = a->bottom + gap;
        else if (a->top - gap - (mon->top + gap) >= h)
            x = a->right - w, y = a->top - gap - h;
        else
            x = MINI(a->right, mon->right) - gap - w, y = MINI(a->bottom, mon->bottom) - gap - h;
    }
    x = CLAMPI(x, mon->left + gap, MAXI(mon->left + gap, mon->right - gap - w));
    y = CLAMPI(y, mon->top + gap, MAXI(mon->top + gap, mon->bottom - gap - h));
    g_tr_card.w = w;
    if (g_tr_card.collapsed) {
        ShowWindow(g_tr_card.edit, SW_HIDE);
        memset(g_tr_card.hit, 0, sizeof g_tr_card.hit);
        g_tr_card.hit[K_FOLD] = g_tr_card.status_rc = (RECT){0, 0, w, h};
        tr_card_scroll_sync();
    } else {
        card_layout(w, h);
    }
    SetWindowTextW(g_tr_card.card, g_tr_card.collapsed ? T(TR_PIC_EXPAND) : T(TR_CAPTURE));
    SetWindowPos(g_tr_card.card, HWND_TOP, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    if (g_tr_card.collapsed) {
        InvalidateRect(g_tr_card.card, NULL, FALSE);
        return;
    }
    int ex = g_tr_card.well_rc.left + tr_card_cp(12), er = g_tr_card.well_rc.right - tr_card_cp(12);
    int ey0 = g_tr_card.well_rc.top + tr_card_cp(10), eb0 = g_tr_card.well_rc.bottom - tr_card_cp(10);
    int avail = MAXI(1, eb0 - ey0);
    int lh = MAXI(1, g_tr_card.line_h);
    int edit_h = avail >= lh ? (avail / lh) * lh : avail;
    int edit_y = ey0 + (avail - edit_h) / 2;
    int full_w = MAXI(1, er - ex);
    SetWindowPos(g_tr_card.edit, NULL, ex, edit_y, full_w, edit_h, SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    tr_card_scroll_sync();
    if (g_tr_card.sb_on) {
        SetWindowPos(g_tr_card.edit, NULL, ex, edit_y, MAXI(1, full_w - tr_card_cp(12)), edit_h,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        tr_card_scroll_sync();
    }
    InvalidateRect(g_tr_card.card, NULL, FALSE);
}

void tr_card_layer_show(void)
{
    if (!g_tr_card.layer)
        return;
    if (g_tr_card.paused || !tr_card_image_ready()) {
        KillTimer(g_tr_card.layer, TIMER_FADE);
        ShowWindow(g_tr_card.layer, SW_HIDE);
        return;
    }
    const Img *im = tr_card_shown_image();
    if (!IsWindowVisible(g_tr_card.layer)) { /* fades in, as a picture that settles there */
        g_tr_card.alpha = 0;
        SetLayeredWindowAttributes(g_tr_card.layer, 0, 0, LWA_ALPHA);
        SetTimer(g_tr_card.layer, TIMER_FADE, 15, NULL);
    }
    SetWindowPos(g_tr_card.layer, g_tr_card.card, g_tr_card.at.left, g_tr_card.at.top, im->w, im->h,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(g_tr_card.layer, NULL, FALSE);
}

/* ---- painting ---- */

static void paint_lang_pill(const Surf *s, int k, const WCHAR *text)
{
    RECT r = g_tr_card.hit[k];
    bool en = tr_card_key_enabled(k);
    uint32_t bg = (g_tr_card.hover == k && en)
                      ? (g_tr_card.down == k ? g_tr_card.c->down : g_tr_card.c->hover)
                      : g_tr_card.c->fill;
    if (g_tr_card.c == &kDark || g_tr_card.high_contrast)
        ui_round_box(s, r, (float)tr_card_cp(8), 1.f, bg, g_tr_card.c->hair);
    else
        round_fill(s, r, (float)tr_card_cp(8), bg);
    text_at(g_tr_card.strong, en ? g_tr_card.c->ink : g_tr_card.c->muted, text,
            (RECT){r.left + tr_card_cp(10), r.top, r.right - tr_card_cp(20), r.bottom}, DT_LEFT | DT_END_ELLIPSIS);
    chevron(s, (float)r.right - tr_card_cp(11), (r.top + r.bottom) / 2.f, (float)tr_card_cp(7), g_tr_card.c->muted);
}

static void paint_service_pill(const Surf *s)
{
    RECT r = g_tr_card.hit[K_SERVICE];
    bool hot = g_tr_card.hover == K_SERVICE;
    uint32_t bg = hot ? (g_tr_card.down == K_SERVICE ? g_tr_card.c->hover
                                                     : ui_mix_rgb(g_tr_card.c->badge_bg, g_tr_card.c->badge_fg, 0.12f))
                      : g_tr_card.c->badge_bg;
    ui_round_box(s, r, (float)tr_card_cp(6), g_tr_card.c == &kDark || g_tr_card.high_contrast ? 1.f : 0.f, bg,
              g_tr_card.c->badge_border);
    text_at(g_tr_card.small, g_tr_card.c->badge_fg, g_tr_card.service,
            (RECT){r.left + tr_card_cp(8), r.top, r.right - tr_card_cp(16), r.bottom}, DT_LEFT | DT_END_ELLIPSIS);
    chevron(s, (float)r.right - tr_card_cp(9), (r.top + r.bottom) / 2.f, (float)tr_card_cp(6), g_tr_card.c->badge_fg);
}

static void paint_swap(const Surf *s)
{
    RECT r = g_tr_card.hit[K_SWAP];
    bool en = tr_card_key_enabled(K_SWAP);
    if (g_tr_card.hover == K_SWAP && en)
        round_fill(s, r, (float)tr_card_cp(8), g_tr_card.down == K_SWAP ? g_tr_card.c->hover : g_tr_card.c->fill);
    float mx = (r.left + r.right) / 2.f, my = (r.top + r.bottom) / 2.f;
    float a = (float)tr_card_cp(5.5f), w = fmaxf(1.2f, g_tr_card.s * 1.4f);
    uint32_t c = en ? g_tr_card.c->ink : g_tr_card.c->muted;
    d_line(s, mx - a, my - a * .45f, mx + a, my - a * .45f, w, c, 255);
    d_line(s, mx + a, my - a * .45f, mx + a * .4f, my - a, w, c, 255);
    d_line(s, mx + a, my + a * .45f, mx - a, my + a * .45f, w, c, 255);
    d_line(s, mx - a, my + a * .45f, mx - a * .4f, my + a, w, c, 255);
}

static void paint_sec_button(const Surf *s, int k, const WCHAR *text)
{
    RECT r = g_tr_card.hit[k];
    bool en = tr_card_key_enabled(k);
    uint32_t bg = !en ? g_tr_card.c->fill
                      : g_tr_card.hover == k ? (g_tr_card.down == k ? g_tr_card.c->down : g_tr_card.c->hover)
                                             : g_tr_card.c->fill;
    if (g_tr_card.c == &kDark || g_tr_card.high_contrast)
        ui_round_box(s, r, (float)tr_card_cp(8), 1.f, bg, g_tr_card.c->hair);
    else
        round_fill(s, r, (float)tr_card_cp(8), bg);
    text_at(g_tr_card.label, en ? g_tr_card.c->ink : g_tr_card.c->muted, text,
            (RECT){r.left + tr_card_cp(6), r.top, r.right - tr_card_cp(6), r.bottom}, DT_CENTER | DT_END_ELLIPSIS);
}

/* The activity indicator: eight spokes, the brightest going round. */
static void paint_spinner(const Surf *s, float cx, float cy, float r)
{
    static const float kx[8] = {1.f, .70710678f, 0.f, -.70710678f, -1.f, -.70710678f, 0.f, .70710678f};
    for (int i = 0; i < 8; i++) {
        float x = kx[i], y = kx[(i + 6) % 8]; /* cos and sin of i * 45 degrees */
        int fade = (g_tr_card.spin - i + 8) % 8;
        d_line(s, cx + x * r * .45f, cy + y * r * .45f, cx + x * r, cy + y * r,
               r * .24f > 1.5f ? r * .24f : 1.5f, g_tr_card.c->muted, 255 - fade * 28);
    }
}

static void paint_folded(const Surf *s, RECT rc)
{
    const TrCardTone *c = g_tr_card.c;
    bool hot = g_tr_card.hover == K_FOLD;
    uint32_t bg = g_tr_card.down == K_FOLD ? c->accent_down : hot ? c->accent : c->badge_bg;
    uint32_t fg = hot || g_tr_card.down == K_FOLD ? c->on_accent : c->badge_fg;
    d_fill(s, rc, bg);
    float size = (float)tr_card_cp(21), offset = (rc.right - size) * .5f;
    d_icon(s, IC_TRANSLATE, offset, offset, size, fg);
    if (g_tr_card.busy || !g_tr_card.ok) {
        int d = tr_card_cp(13);
        RECT badge = {rc.right - d, 0, rc.right, d};
        round_fill(s, badge, d * .5f, c->bg);
        if (g_tr_card.busy)
            paint_spinner(s, rc.right - d * .5f, d * .5f, (float)tr_card_cp(5));
        else
            text_at(g_tr_card.strong, g_tr_card.error ? c->error : c->ink, L"!", badge, DT_CENTER);
    }
}

void tr_card_paint(HWND h)
{
    PAINTSTRUCT ps;
    HDC win = BeginPaint(h, &ps);
    RECT rc;
    GetClientRect(h, &rc);
    if (g_tr_card.canvas.w != rc.right || g_tr_card.canvas.h != rc.bottom) {
        img_destroy(&g_tr_card.canvas);
        img_create(&g_tr_card.canvas, rc.right, rc.bottom);
    }
    if (g_tr_card.canvas.px) {
        const TrCardTone *c = g_tr_card.c;
        Surf s = surf_img(&g_tr_card.canvas, 0, 0);
        int pad = tr_card_cp(PAD), w = rc.right, h_px = rc.bottom;
        if (g_tr_card.collapsed) {
            paint_folded(&s, rc);
            BitBlt(win, 0, 0, w, h_px, g_tr_card.canvas.dc, 0, 0, SRCCOPY);
            EndPaint(h, &ps);
            return;
        }
        d_fill(&s, rc, c->bg);

        /* Header: language pills, service badge pill, close button */
        paint_lang_pill(&s, K_SOURCE, tr_code_name(tr_card_code_index(g_tr_card.source)));
        paint_swap(&s);
        paint_lang_pill(&s, K_TARGET, tr_code_name(tr_card_code_index(g_tr_card.target)));
        paint_service_pill(&s);
        RECT fold = g_tr_card.hit[K_FOLD];
        if (g_tr_card.hover == K_FOLD)
            round_fill(&s, fold, (fold.right - fold.left) * .5f, g_tr_card.down == K_FOLD ? c->down : c->fill);
        float cy = (fold.top + fold.bottom) * .5f;
        d_line(&s, fold.left + tr_card_cp(7), cy, fold.right - tr_card_cp(7), cy, 1.6f * g_tr_card.s, c->muted, 255);
        RECT cl = g_tr_card.hit[K_CLOSE];
        if (g_tr_card.hover == K_CLOSE)
            round_fill(&s, cl, (float)(cl.right - cl.left) * 0.5f, g_tr_card.down == K_CLOSE ? c->down : c->fill);
        float cs = (float)tr_card_cp(11);
        d_icon(&s, IC_CLOSE, (cl.left + cl.right - cs) / 2.f, (cl.top + cl.bottom - cs) / 2.f, cs, c->muted);
        d_fill(&s, (RECT){0, tr_card_cp(HEAD_H) - 1, w, tr_card_cp(HEAD_H)}, c->hair);

        /* Mode row: Translation label + Original | Translated segmented control */
        text_at(g_tr_card.label, c->muted, T(TR_RESULT),
                (RECT){pad, g_tr_card.seg_track.top, g_tr_card.seg_track.left - tr_card_cp(8),
                       g_tr_card.seg_track.bottom}, DT_LEFT | DT_END_ELLIPSIS);
        RECT so = g_tr_card.hit[K_ORIGINAL], sr = g_tr_card.hit[K_RESULT];
        bool images = tr_card_image_ready();
        round_fill(&s, g_tr_card.seg_track, (float)tr_card_cp(9), c->fill);
        if (images) {
            RECT pick = g_tr_card.original ? so : sr;
            ui_round_box(&s, pick, (float)tr_card_cp(7), g_tr_card.high_contrast ? 1.f : 0.f, c->pill, c->hair);
        }
        text_at(g_tr_card.strong, images && g_tr_card.original ? c->ink : c->muted, T(TR_PIC_ORIGINAL), so, DT_CENTER);
        text_at(g_tr_card.strong, images && !g_tr_card.original ? c->ink : c->muted, T(TR_PIC_RESULT), sr, DT_CENTER);

        /* Rounded body well */
        ui_round_box(&s, g_tr_card.well_rc, (float)tr_card_cp(10), 1.f, c->well, c->well_border);

        /* Status row: spinner, green verified status, error, or button hover hint */
        RECT st = g_tr_card.status_rc;
        const WCHAR *hint = !tr_card_key_enabled(g_tr_card.hover) ? NULL
                          : g_tr_card.hover == K_FOLD ? T(TR_PIC_FOLD)
                          : g_tr_card.hover == K_COPY_IMAGE ? T(TR_PIC_COPY)
                          : g_tr_card.hover == K_PIN ? T(TR_PIC_PIN)
                          : g_tr_card.hover == K_SAVE ? T(TR_PIC_SAVE)
                          : g_tr_card.hover == K_COPY_TEXT ? T(TR_COPY_RESULT) : NULL;
        if (hint) {
            text_at(g_tr_card.small, c->muted, hint, st, DT_LEFT | DT_END_ELLIPSIS);
        } else if (g_tr_card.busy) {
            paint_spinner(&s, st.left + tr_card_cp(7), (st.top + st.bottom) / 2.f, (float)tr_card_cp(6));
            st.left += tr_card_cp(19);
            text_at(g_tr_card.small, c->muted, g_tr_card.status, st, DT_LEFT | DT_END_ELLIPSIS);
        } else if (g_tr_card.ok && !g_tr_card.error) {
            float isz = (float)tr_card_cp(13);
            d_icon(&s, IC_OK, (float)st.left, (st.top + st.bottom - isz) * 0.5f, isz, c->ok);
            st.left += tr_card_cp(18);
            text_at(g_tr_card.small, c->ok, g_tr_card.status, st, DT_LEFT | DT_END_ELLIPSIS);
        } else {
            text_at(g_tr_card.small, g_tr_card.error ? c->error : c->muted, g_tr_card.status, st,
                    DT_LEFT | DT_END_ELLIPSIS);
        }
        if (tr_card_key_enabled(K_RETRY) && !IsRectEmpty(&g_tr_card.hit[K_RETRY])) {
            RECT rr = g_tr_card.hit[K_RETRY];
            WCHAR rtxt[64];
            tr_retry_label(g_tr_card.retry_id, rtxt, COUNTOF(rtxt));
            bool hot = g_tr_card.hover == K_RETRY;
            uint32_t bg = hot ? (g_tr_card.down == K_RETRY ? c->hover : ui_mix_rgb(c->badge_bg, c->badge_fg, 0.12f))
                              : c->badge_bg;
            ui_round_box(&s, rr, (float)tr_card_cp(6), 1.f, bg, c->badge_border);
            text_at(g_tr_card.small, c->badge_fg, rtxt,
                    (RECT){rr.left + tr_card_cp(6), rr.top, rr.right - tr_card_cp(6), rr.bottom},
                    DT_CENTER | DT_END_ELLIPSIS);
        }

        /* Footer: primary Copy Image pill + secondary Pin / Save / Copy Text pills */
        d_fill(&s, (RECT){0, h_px - tr_card_cp(FOOT_H), w, h_px - tr_card_cp(FOOT_H) + 1}, c->hair);
        bool img_ok = tr_card_key_enabled(K_COPY_IMAGE);
        uint32_t pfill = !img_ok ? c->fill : g_tr_card.hover != K_COPY_IMAGE ? c->accent
                       : g_tr_card.down == K_COPY_IMAGE ? c->accent_down : c->accent_hover;
        round_fill(&s, g_tr_card.hit[K_COPY_IMAGE], (float)tr_card_cp(8), pfill);
        text_at(g_tr_card.strong, img_ok ? c->on_accent : c->muted, T(SH_COPY),
                (RECT){g_tr_card.hit[K_COPY_IMAGE].left + tr_card_cp(8), g_tr_card.hit[K_COPY_IMAGE].top,
                       g_tr_card.hit[K_COPY_IMAGE].right - tr_card_cp(8), g_tr_card.hit[K_COPY_IMAGE].bottom},
                DT_CENTER | DT_END_ELLIPSIS);
        paint_sec_button(&s, K_PIN, T(M_PIN));
        paint_sec_button(&s, K_SAVE, T(SC_SAVE));
        paint_sec_button(&s, K_COPY_TEXT, T(TR_COPY_RESULT));

        if (g_tr_card.sb_on && !IsRectEmpty(&g_tr_card.sb_thumb)) {
            bool hot = g_tr_card.hover == K_SCROLL || g_tr_card.sb_drag;
            int tw = MAXI(2, hot ? tr_card_cp(6) : tr_card_cp(4));
            int cx = (g_tr_card.sb_track.left + g_tr_card.sb_track.right) / 2;
            RECT pill = {cx - tw / 2, g_tr_card.sb_thumb.top, cx + (tw + 1) / 2, g_tr_card.sb_thumb.bottom};
            uint32_t col = g_tr_card.high_contrast ? tr_card_sys_rgb(hot ? COLOR_HIGHLIGHT : COLOR_BTNTEXT)
                                                   : (hot ? c->muted : c->sb);
            round_fill(&s, pill, tw * 0.5f, col);
        }
        BitBlt(win, 0, 0, w, h_px, g_tr_card.canvas.dc, 0, 0, SRCCOPY);
    }
    EndPaint(h, &ps);
}
