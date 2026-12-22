/* Long screenshot layered control-bar and preview-strip rendering. */
#pragma GCC optimize("O2")
#include "scroll/scroll_internal.h"
#include "render/draw.h"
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
    int y = (L.barimg.h - bs) / 2;
    if (i == BT_COUNT - 1) {
        int x = L.barimg.w - pad_x - ok_w;
        return (RECT){x, y, x + ok_w, y + bs};
    }
    int x = L.barimg.w - pad_x - ok_w - (BT_COUNT - 1 - i) * (bs + gap);
    return (RECT){x, y, x + bs, y + bs};
}

/* the side of the bar that says what the long picture is doing */
static RECT bar_text_rect(void)
{
    RECT r = {scroll_px(10), 0, scroll_bar_button(scroll_bar_first()).left - scroll_px(14), L.barimg.h};
    return r;
}

static void bar_text(WCHAR *t, int cap, int *kind)
{
    *kind = 0; /* 0 = hint, 1 = dims badge, 2 = lost warning, 3 = full */
    if (L.drag_edges) {
        wsprintfW(t, L"%d \x00D7 %d px", L.rc.right - L.rc.left, L.rc.bottom - L.rc.top);
        *kind = 1;
    } else if (L.lost) {
        lstrcpynW(t, T(LONG_LOST), cap);
        *kind = 2;
    } else if (L.rows == L.max_rows) {
        lstrcpynW(t, T(LONG_FULL), cap);
        *kind = 3;
    } else if (L.rows <= L.h) {
        lstrcpynW(t, T(LONG_HINT), cap);
        *kind = 0;
    } else {
        wsprintfW(t, L"%d \x00D7 %d px", L.w, L.rows);
        *kind = 1;
    }
}

/* the bar, into its picture: what the picture is now, and the buttons */
static void bar_draw(void)
{
    if (!L.barimg.px)
        return;
    int bw = L.barimg.w, bh = L.barimg.h;
    RECT rc = {0, 0, bw, bh};
    Surf s = surf_img(&L.barimg, 0, 0);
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
        bool hov = i == L.hover;
        bool dn = hov && i == L.down;
        bool act = i == BT_OCR && L.reading;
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
        ui_img_round_fill(&L.barimg, NULL, (float)b.left, (float)b.top, (float)b.right, (float)b.bottom, btn_rad, bfill, 255);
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
    HGDIOBJ old = SelectObject(L.barimg.dc, f ? f : GetStockObject(DEFAULT_GUI_FONT));
    RECT tr = bar_text_rect();
    SIZE tsz = {0, 0};
    GetTextExtentPoint32W(L.barimg.dc, t, lstrlenW(t), &tsz);

    uint32_t text_col = dark ? 0x94A3B8u : 0x64748Bu;
    if (kind == 1 || kind == 3) {
        uint32_t pill_c = dark ? 0x1E3A5Fu : 0xEFF6FFu;
        text_col = dark ? 0x93C5FDu : 0x1D4ED8u;
        int pw = MINI(tr.right - tr.left, (int)tsz.cx + scroll_px(16));
        int ph = scroll_px(24);
        int py = (bh - ph) / 2;
        if (pw > scroll_px(24)) {
            ui_img_round_fill(&L.barimg, NULL, (float)tr.left, (float)py, (float)(tr.left + pw), (float)(py + ph),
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
            ui_img_round_fill(&L.barimg, NULL, (float)tr.left, (float)py, (float)(tr.left + pw), (float)(py + ph),
                          (float)scroll_px(6), pill_c, 255);
            ui_img_round_ring(&L.barimg, NULL, (float)tr.left, (float)py, (float)(tr.left + pw), (float)(py + ph),
                          (float)scroll_px(6), 1.f, pill_ed, 255);
            tr.left += scroll_px(8);
            tr.right = tr.left + pw - scroll_px(16);
        }
    }

    SetBkMode(L.barimg.dc, TRANSPARENT);
    SetTextColor(L.barimg.dc, RGB(text_col >> 16, text_col >> 8 & 255, text_col & 255));
    DrawTextW(L.barimg.dc, t, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(L.barimg.dc, old);
    if (f) DeleteObject(f);

    ui_img_panel_finish(&L.barimg, 0.f, 0.f, (float)bw, (float)bh, (float)scroll_px(11), 1.f, card_edge);
}

void scroll_bar_update(void)
{
    if (!L.bar || !IsWindow(L.bar))
        return;
    bar_draw();
    ui_ulw_commit(L.bar, &L.barimg, NULL, 255);
}

void scroll_bar_paint(HWND h)
{
    PAINTSTRUCT ps;
    BeginPaint(h, &ps);
    scroll_bar_update();
    EndPaint(h, &ps);
}

/* the strip: the end of the long picture so far, and a mark where the page is now */
static void view_draw(void)
{
    if (!L.viewimg.px)
        return;
    int vw = L.viewimg.w, vh = L.viewimg.h;
    bool dark = ui_pal == kPalDark;
    uint32_t card_bg = dark ? 0x1E293Bu : 0xFFFFFFu;
    uint32_t card_edge = dark ? 0x334155u : 0xCBD5E1u;
    uint32_t well_bg = dark ? 0x0F172Au : 0xF8FAFCu;
    uint32_t well_edge = dark ? 0x334155u : 0xE2E8F0u;

    Surf s = surf_img(&L.viewimg, 0, 0);
    d_fill(&s, (RECT){0, 0, vw, vh}, card_bg);

    int pad = scroll_px(8);
    bool show_hdr = vh >= scroll_px(136);
    int hdr_h = show_hdr ? scroll_px(22) : 0;
    if (show_hdr) {
        WCHAR dim[32];
        wsprintfW(dim, L"%d \x00D7 %d", L.w, MAXI(L.h, L.rows));
        RECT pr = {pad, pad, vw - pad, pad + hdr_h};
        uint32_t pbg = dark ? 0x0F172Au : 0xEFF6FFu;
        uint32_t pfg = dark ? 0x93C5FDu : 0x1D4ED8u;
        ui_img_round_fill(&L.viewimg, NULL, (float)pr.left, (float)pr.top, (float)pr.right, (float)pr.bottom,
                      (float)scroll_px(6), pbg, 255);
        HFONT f = CreateFontW(-scroll_px(11), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                              CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
        HGDIOBJ old = SelectObject(L.viewimg.dc, f ? f : GetStockObject(DEFAULT_GUI_FONT));
        SetBkMode(L.viewimg.dc, TRANSPARENT);
        SetTextColor(L.viewimg.dc, RGB(pfg >> 16, pfg >> 8 & 255, pfg & 255));
        DrawTextW(L.viewimg.dc, dim, -1, &pr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(L.viewimg.dc, old);
        if (f) DeleteObject(f);
    }

    RECT well = scroll_view_well(vw, vh);
    int well_w = well.right - well.left;
    int well_h = well.bottom - well.top;
    if (well_w > 4 && well_h > 4) {
        float well_rad = (float)scroll_px(9);
        ui_img_round_fill(&L.viewimg, NULL, (float)well.left, (float)well.top, (float)well.right, (float)well.bottom,
                      well_rad, well_bg, 255);
        int shown = MINI(L.trows, well_h), from = L.trows - shown;
        int copy_w = MINI(L.tw, well_w);
        int img_x = well.left + (well_w - copy_w) / 2;
        if (shown > 0 && copy_w > 0 && L.thumb) {
            for (int y = 0; y < shown; y++) {
                const uint32_t *src = L.thumb + (size_t)(from + y) * (size_t)L.tw;
                uint32_t *dst = L.viewimg.px + (size_t)(well.top + y) * (size_t)vw + img_x;
                for (int x = 0; x < copy_w; x++)
                    dst[x] = src[x] | 0xFF000000u;
            }
            if (copy_w < well_w) {
                if (img_x > well.left)
                    d_fill(&s, (RECT){img_x - 1, well.top, img_x, well.top + shown}, well_edge);
                if (img_x + copy_w < well.right)
                    d_fill(&s, (RECT){img_x + copy_w, well.top, img_x + copy_w + 1, well.top + shown}, well_edge);
                if (well.top + shown < well.bottom)
                    d_fill(&s, (RECT){MAXI(well.left, img_x - 1), well.top + shown,
                                      MINI(well.right, img_x + copy_w + 1), well.top + shown + 1}, well_edge);
            }
        }
        ui_img_round_mask_outside(&L.viewimg, NULL, (float)well.left, (float)well.top, (float)well.right, (float)well.bottom,
                              well_rad, card_bg);

        int ind_l = (copy_w < well_w) ? MAXI(well.left + 1, img_x) : (well.left + 1);
        int ind_r = (copy_w < well_w) ? MINI(well.right - 1, img_x + copy_w) : (well.right - 1);
        if (!L.lost && shown > 0 && L.w > 0 && ind_r > ind_l) {
            int y0 = well.top + L.pos * L.tw / L.w - from;
            int y1 = well.top + (L.pos + L.h) * L.tw / L.w - from;
            y0 = MAXI(y0, well.top);
            y1 = MINI(y1, well.top + MAXI(shown, 1));
            if (y1 > y0) {
                float ind_rad = (float)MINI(scroll_px(5), MINI((ind_r - ind_l) / 4, (y1 - y0) / 4));
                ui_img_round_fill(&L.viewimg, NULL, (float)ind_l, (float)y0, (float)ind_r, (float)y1,
                              ind_rad, 0x2563EBu, 28);
                ui_img_round_ring(&L.viewimg, NULL, (float)ind_l, (float)y0, (float)ind_r, (float)y1,
                              ind_rad, 2.f, 0x2563EBu, 255);
            }
        } else if (L.lost && shown > 0 && ind_r > ind_l) {
            int yb = well.top + shown;
            int yt = MAXI(well.top, yb - scroll_px(6));
            float ind_rad = (float)MINI(scroll_px(3), (ind_r - ind_l) / 4);
            ui_img_round_fill(&L.viewimg, NULL, (float)ind_l, (float)yt, (float)ind_r, (float)yb,
                          ind_rad, 0xEF4444u, 220);
        }
        ui_img_round_ring(&L.viewimg, NULL, (float)well.left, (float)well.top, (float)well.right, (float)well.bottom,
                      well_rad, 1.f, well_edge, 255);
    }

    ui_img_panel_finish(&L.viewimg, 0.f, 0.f, (float)vw, (float)vh, (float)scroll_px(14), 1.f, card_edge);
}

void scroll_view_update(void)
{
    if (!L.view || !IsWindow(L.view))
        return;
    view_draw();
    ui_ulw_commit(L.view, &L.viewimg, NULL, 255);
}

void scroll_view_paint(HWND h)
{
    PAINTSTRUCT ps;
    BeginPaint(h, &ps);
    scroll_view_update();
    EndPaint(h, &ps);
}
