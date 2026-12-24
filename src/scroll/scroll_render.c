/* Long screenshot layered control-bar and preview-strip rendering. */
#pragma GCC optimize("O2")
#include "scroll/scroll_internal.h"
#include "shared/draw/draw.h"
#include "core/lang.h"
#include "ocr/ocr.h"
#include "ui/ui_chrome.h"

static const int kIcon[BT_COUNT] = {IC_OCR, IC_OCRCOPY, IC_PEN, IC_PIN, IC_SAVE, IC_CLOSE, IC_OK};

/* ---- bar & preview drawing ---- */

/* the first button the bar has: without the module, not the two for text */
int scroll_bar_first(void) { return ocr_there ? 0 : BT_EDIT; }

RECT scroll_bar_button(int i)
{
    int pad_x = scroll_px(10), bs = scroll_px(30), ok_w = scroll_px(38), gap = scroll_px(4);
    int y = (U.barimg.h - bs) / 2;
    if (i == BT_COUNT - 1) {
        int x = U.barimg.w - pad_x - ok_w;
        return (RECT){x, y, x + ok_w, y + bs};
    }
    int x = U.barimg.w - pad_x - ok_w - (BT_COUNT - 1 - i) * (bs + gap);
    return (RECT){x, y, x + bs, y + bs};
}

/* the side of the bar that says what the long picture is doing */
static RECT bar_text_rect(void)
{
    RECT r = {scroll_px(10), 0, scroll_bar_button(scroll_bar_first()).left - scroll_px(14), U.barimg.h};
    return r;
}

static void bar_text(WCHAR *t, int cap, int *kind)
{
    *kind = 0; /* 0 = hint, 1 = dims badge, 2 = lost warning, 3 = full */
    if (U.drag_edges) {
        wsprintfW(t, L"%d \x00D7 %d px", L.rc.right - L.rc.left, L.rc.bottom - L.rc.top);
        *kind = 1;
    } else if (L.lost) {
        lstrcpynW(t, L.across && L.rows > L.h ? T(LONG_LOST_ACROSS) : T(LONG_LOST), cap);
        *kind = 2;
    } else if (L.rows == L.max_rows) {
        lstrcpynW(t, T(LONG_FULL), cap);
        *kind = 3;
    } else if (L.rows <= L.h) {
        lstrcpynW(t, T(LONG_HINT), cap);
        *kind = 0;
    } else {
        wsprintfW(t, L"%d \x00D7 %d px", L.across ? L.rows : L.w, L.across ? L.w : L.rows);
        *kind = 1;
    }
}

/* the bar, into its picture: what the picture is now, and the buttons */
static void bar_draw(void)
{
    if (!U.barimg.px)
        return;
    int bw = U.barimg.w, bh = U.barimg.h;
    RECT rc = {0, 0, bw, bh};
    Surf s = surf_img(&U.barimg, 0, 0);
    bool dark = ui_pal == kPalDark;
    uint32_t card_bg = dark ? 0x1E293Bu : 0xFFFFFFu;
    uint32_t card_edge = dark ? 0x334155u : 0xCBD5E1u;
    uint32_t sep_c = dark ? 0x334155u : 0xE2E8F0u;
    uint32_t sec_bg = dark ? 0x334155u : 0xF1F5F9u;
    uint32_t sec_hov = dark ? 0x475569u : 0xE2E8F0u;
    uint32_t sec_dn = dark ? 0x1E293Bu : 0xCBD5E1u;
    uint32_t sec_fg = dark ? 0xE2E8F0u : 0x334155u;

    d_fill(&s, rc, card_bg);

    int sep_x = scroll_bar_button(scroll_bar_first()).left - scroll_px(7);
    if (sep_x > scroll_px(16))
        d_fill(&s, (RECT){sep_x, scroll_px(10), sep_x + 1, bh - scroll_px(10)}, sep_c);

    float btn_rad = (float)scroll_px(7);
    float isz = (float)scroll_px(17);
    for (int i = scroll_bar_first(); i < BT_COUNT; i++) {
        RECT b = scroll_bar_button(i);
        bool hov = i == U.hover;
        bool dn = hov && i == U.down;
        bool act = i == BT_OCR && U.reading;
        uint32_t bfill, fg;
        if (i == BT_OK) {
            bfill = dn ? 0x1E40AFu : hov ? 0x1D4ED8u : 0x2563EBu;
            fg = 0xFFFFFFu;
        } else if (act) {
            bfill = dark ? 0x1E3A5Fu : 0xDBEAFEu;
            fg = dark ? 0x60A5FAu : 0x2563EBu;
        } else if (i == BT_CLOSE && hov) {
            bfill = dn ? (dark ? 0x991B1Bu : 0xFECACAu) : (dark ? 0x7F1D1Du : 0xFEE2E2u);
            fg = dark ? 0xFCA5A5u : 0xEF4444u;
        } else {
            bfill = dn ? sec_dn : hov ? sec_hov : sec_bg;
            fg = sec_fg;
        }
        ui_img_round_fill(&U.barimg, NULL, (float)b.left, (float)b.top, (float)b.right, (float)b.bottom, btn_rad, bfill, 255);
        d_icon(&s, kIcon[i], (float)(b.left + b.right) * 0.5f - isz * 0.5f,
               (float)(b.top + b.bottom) * 0.5f - isz * 0.5f, isz, fg);
    }

    WCHAR t[96];
    int kind = 0;
    bar_text(t, COUNTOF(t), &kind);
    bool mono = (kind == 1);
    HFONT f = CreateFontW(-scroll_px(mono ? 12 : 12), 0, 0, 0,
                          kind == 0 ? FW_NORMAL : FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET,
                          OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                          mono ? (FIXED_PITCH | FF_MODERN) : DEFAULT_PITCH,
                          mono ? L"Consolas" : ui_font_face());
    HGDIOBJ old = SelectObject(U.barimg.dc, f ? f : GetStockObject(DEFAULT_GUI_FONT));
    RECT tr = bar_text_rect();
    SIZE tsz = {0, 0};
    GetTextExtentPoint32W(U.barimg.dc, t, lstrlenW(t), &tsz);

    uint32_t text_col = dark ? 0x94A3B8u : 0x64748Bu;
    if (kind == 1 || kind == 3) {
        uint32_t pill_c = dark ? 0x1E3A5Fu : 0xEFF6FFu;
        text_col = dark ? 0x93C5FDu : 0x1D4ED8u;
        int pw = MINI(tr.right - tr.left, (int)tsz.cx + scroll_px(16));
        int ph = scroll_px(24);
        int py = (bh - ph) / 2;
        if (pw > scroll_px(24)) {
            ui_img_round_fill(&U.barimg, NULL, (float)tr.left, (float)py, (float)(tr.left + pw), (float)(py + ph),
                          (float)scroll_px(6), pill_c, 255);
            tr.left += scroll_px(8);
            tr.right = tr.left + pw - scroll_px(16);
        }
    } else if (kind == 2) {
        uint32_t pill_c = dark ? 0x450A0Au : 0xFEF2F2u;
        uint32_t pill_ed = dark ? 0x991B1Bu : 0xFECACAu;
        text_col = dark ? 0xFCA5A5u : 0xDC2626u;
        int pw = MINI(tr.right - tr.left, (int)tsz.cx + scroll_px(16));
        int ph = scroll_px(24);
        int py = (bh - ph) / 2;
        if (pw > scroll_px(24)) {
            ui_img_round_fill(&U.barimg, NULL, (float)tr.left, (float)py, (float)(tr.left + pw), (float)(py + ph),
                          (float)scroll_px(6), pill_c, 255);
            ui_img_round_ring(&U.barimg, NULL, (float)tr.left, (float)py, (float)(tr.left + pw), (float)(py + ph),
                          (float)scroll_px(6), 1.f, pill_ed, 255);
            tr.left += scroll_px(8);
            tr.right = tr.left + pw - scroll_px(16);
        }
    }

    SetBkMode(U.barimg.dc, TRANSPARENT);
    SetTextColor(U.barimg.dc, RGB(text_col >> 16, text_col >> 8 & 255, text_col & 255));
    DrawTextW(U.barimg.dc, t, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(U.barimg.dc, old);
    if (f) DeleteObject(f);

    ui_img_panel_finish(&U.barimg, 0.f, 0.f, (float)bw, (float)bh, (float)scroll_px(11), 1.f, card_edge);
}

void scroll_bar_update(void)
{
    if (!U.bar || !IsWindow(U.bar))
        return;
    bar_draw();
    ui_ulw_commit(U.bar, &U.barimg, NULL, 255);
}

void scroll_bar_paint(HWND h)
{
    PAINTSTRUCT ps;
    BeginPaint(h, &ps);
    scroll_bar_update();
    EndPaint(h, &ps);
}

/* The copy fading into the card at its beginning: there is more above, or to the left. */
static void view_fade(RECT r, bool across, uint32_t bg)
{
    int n = across ? r.right - r.left : r.bottom - r.top;
    for (int y = r.top; y < r.bottom; y++) {
        uint32_t *row = U.viewimg.px + (size_t)y * U.viewimg.w;
        for (int x = r.left; x < r.right; x++) {
            unsigned a = (unsigned)((across ? x - r.left : y - r.top) + 1) * 256u / (unsigned)(n + 1), inv = 256u - a;
            uint32_t v = row[x];
            uint32_t rb = ((v & 0xFF00FFu) * a + (bg & 0xFF00FFu) * inv) >> 8 & 0xFF00FFu;
            uint32_t g = ((v & 0x00FF00u) * a + (bg & 0x00FF00u) * inv) >> 8 & 0x00FF00u;
            row[x] = 0xFF000000u | rb | g;
        }
    }
}

/* The preview: the end of the long picture so far, as large as the card can show, and a
 * mark beside the part that is on the screen now. The window keeps its size; what the card
 * does not fill yet is transparent, all of it until there is more than the region shows.
 * Across, the card grows to the left instead of up, and the mark is below the copy. */
static void view_draw(void)
{
    if (!U.viewimg.px)
        return;
    if (!L.thumb || L.rows <= L.h) {
        memset(U.viewimg.px, 0, (size_t)U.viewimg.w * U.viewimg.h * 4);
        return;
    }
    int vw = U.viewimg.w, vh = U.viewimg.h, pad = scroll_view_pad(L.s);
    bool dark = ui_pal == kPalDark, across = L.across;
    uint32_t card_bg = dark ? 0x1E293Bu : 0xFFFFFFu;
    uint32_t card_edge = L.lost ? (dark ? 0xF87171u : 0xDC2626u) : (dark ? 0x475569u : 0xCBD5E1u);
    uint32_t mark = L.lost ? 0xDC2626u : 0x2563EBu;

    int shown = CLAMPI(L.trows, 1, (across ? vw : vh) - 2 * pad), from = L.trows - shown;
    RECT r = across ? (RECT){vw - pad - shown, pad, vw - pad, pad + L.tw}
                    : (RECT){pad, vh - pad - shown, pad + L.tw, vh - pad}; /* the copy in the card */
    Surf s = surf_img(&U.viewimg, 0, 0);
    d_fill(&s, (RECT){0, 0, vw, vh}, card_bg);
    for (int i = 0; i < shown; i++) {
        const uint32_t *src = L.thumb + (size_t)(from + i) * L.tw;
        if (!across)
            memcpy(U.viewimg.px + (size_t)(r.top + i) * vw + r.left, src, (size_t)L.tw * 4);
        for (int j = 0; across && j < L.tw; j++)
            U.viewimg.px[(size_t)(r.top + j) * vw + r.left + i] = src[j];
    }
    if (from > 0) {
        RECT f = r;
        if (across)
            f.right = f.left + MINI(scroll_px(28), shown);
        else
            f.bottom = f.top + MINI(scroll_px(28), shown);
        view_fade(f, across, card_bg);
    }
    ui_img_round_mask_outside(&U.viewimg, NULL, (float)r.left, (float)r.top, (float)r.right, (float)r.bottom,
                              (float)MINI(scroll_px(4), L.tw / 6), card_bg);
    int m0 = MAXI(0, L.pos * L.tw / L.w - from), m1 = MINI(shown, (L.pos + L.h) * L.tw / L.w - from);
    float t = (float)scroll_px(2), in = ((float)pad - t) * 0.5f + 0.5f;
    if (m1 > m0 && across)
        ui_img_round_fill(&U.viewimg, NULL, (float)(r.left + m0), (float)r.bottom + in, (float)(r.left + m1),
                          (float)r.bottom + in + t, t * 0.5f, mark, 255);
    else if (m1 > m0)
        ui_img_round_fill(&U.viewimg, NULL, in, (float)(r.top + m0), in + t, (float)(r.top + m1), t * 0.5f, mark, 255);
    ui_img_panel_finish(&U.viewimg, (float)(r.left - pad), (float)(r.top - pad), (float)vw, (float)vh,
                        (float)scroll_px(9), L.lost ? (float)scroll_px(2) : 1.f, card_edge);
}

void scroll_view_update(void)
{
    if (!U.view || !IsWindow(U.view))
        return;
    view_draw();
    ui_ulw_commit(U.view, &U.viewimg, NULL, 255);
}

void scroll_view_paint(HWND h)
{
    PAINTSTRUCT ps;
    BeginPaint(h, &ps);
    scroll_view_update();
    EndPaint(h, &ps);
}
