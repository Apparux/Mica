/* Long screenshot layered control-bar and preview-strip rendering. */
#pragma GCC optimize("O2")
#include "scroll/scroll_internal.h"
#include "shared/draw/draw.h"
#include "core/lang.h"
#include "ocr/ocr.h"
#include "ui/ui_chrome.h"

static const int kIcon[BT_COUNT] = {IC_SCROLL_DOWN, IC_OCR, IC_OCRCOPY, IC_PEN, IC_PIN, IC_SAVE, IC_CLOSE, IC_OK};

/* ---- bar & preview drawing ---- */

/* without the module, not the two for text */
bool scroll_bar_has(int i) { return ocr_there || (i != BT_OCR && i != BT_OCRCOPY); }
int scroll_bar_count(void) { return ocr_there ? BT_COUNT : BT_COUNT - 2; }

RECT scroll_bar_button(int i)
{
    int pad_x = scroll_px(10), bs = scroll_px(30), ok_w = scroll_px(38), gap = scroll_px(4);
    int y = (U.barimg.h - bs) / 2;
    if (i == BT_COUNT - 1) {
        int x = U.barimg.w - pad_x - ok_w;
        return (RECT){x, y, x + ok_w, y + bs};
    }
    int x = U.barimg.w - pad_x - ok_w - (i == BT_AUTO ? scroll_bar_count() - 1 : BT_COUNT - 1 - i) * (bs + gap);
    return (RECT){x, y, x + bs, y + bs};
}

/* the side of the bar that says what the long picture is doing */
static RECT bar_text_rect(void)
{
    RECT r = {scroll_px(10), 0, scroll_bar_button(BT_AUTO).left - scroll_px(14), U.barimg.h};
    return r;
}

/* What scrolling by itself has to say, before or instead of the size; false: nothing. */
static bool auto_text(WCHAR *t, int cap, int *kind)
{
    const WCHAR *line = NULL, *before = NULL;
    *kind = 3;
    if (U.run.on)
        line = U.want_mouse ? T(LONG_AUTO_MOUSE) : L.rows <= L.h ? T(LONG_AUTO_ON) : NULL;
    else if (U.run.stop == SCROLL_STOP_STILL)
        line = T(LONG_AUTO_STILL);
    else if (U.run.stop == SCROLL_STOP_LOST)
        line = T(LONG_AUTO_LOST), *kind = 2;
    else if (U.run.stop == SCROLL_STOP_END)
        before = T(LONG_AT_END);
    else if ((U.run.stop == SCROLL_STOP_ASKED || U.run.stop == SCROLL_STOP_BACK) &&
             L.rows > L.h && !L.lost && L.rows < L.max_rows)
        before = T(LONG_PAUSED);
    if (!line && !before && U.hover == BT_AUTO && !U.run.on && !L.lost)
        line = T(LONG_AUTO_TIP), *kind = 0;
    if (before)
        wsprintfW(t, L"%s \x00B7 %d \x00D7 %d px", before, L.across ? L.rows : L.w, L.across ? L.w : L.rows);
    else if (line)
        lstrcpynW(t, line, cap);
    return before || line;
}

static void bar_text(WCHAR *t, int cap, int *kind)
{
    *kind = 0; /* 0 = hint, 1 = dims badge, 2 = lost warning, 3 = full */
    if (U.drag_edges) {
        wsprintfW(t, L"%d \x00D7 %d px", L.rc.right - L.rc.left, L.rc.bottom - L.rc.top);
        *kind = 1;
    } else if (auto_text(t, cap, kind)) {
        return;
    } else if (scroll_shows_lost()) {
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

    d_fill(&s, rc, ui_pal[P_BG]);

    int sep_x = scroll_bar_button(BT_AUTO).left - scroll_px(7);
    if (sep_x > scroll_px(16))
        d_fill(&s, (RECT){sep_x, scroll_px(10), sep_x + 1, bh - scroll_px(10)}, ui_pal[P_SEP]);

    float btn_rad = (float)scroll_px(7);
    float isz = (float)scroll_px(17);
    for (int i = 0; i < BT_COUNT; i++) {
        if (!scroll_bar_has(i))
            continue;
        RECT b = scroll_bar_button(i);
        bool hov = i == U.hover;
        bool dn = hov && i == U.down;
        bool act = (i == BT_OCR && U.reading) || (i == BT_AUTO && U.run.on);
        UiBtnLook k = ui_btn_look(i == BT_OK ? UI_BTN_OK : act ? UI_BTN_ON : UI_BTN_PLAIN, hov, dn);
        if (k.filled)
            ui_img_round_fill(&U.barimg, NULL, (float)b.left, (float)b.top, (float)b.right, (float)b.bottom, btn_rad,
                              k.fill, 255);
        int icon = i != BT_AUTO ? kIcon[i] : U.run.on ? IC_PAUSE : L.across ? IC_SCROLL_RIGHT : IC_SCROLL_DOWN;
        d_icon(&s, icon, (float)(b.left + b.right) * 0.5f - isz * 0.5f,
               (float)(b.top + b.bottom) * 0.5f - isz * 0.5f, isz, k.ink);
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

    uint32_t text_col = ui_pal[P_NOTE];
    if (kind == 1 || kind == 3) {
        text_col = ui_pal[P_ICON_ON];
        int pw = MINI(tr.right - tr.left, (int)tsz.cx + scroll_px(16));
        int ph = scroll_px(24);
        int py = (bh - ph) / 2;
        if (pw > scroll_px(24)) {
            ui_img_round_fill(&U.barimg, NULL, (float)tr.left, (float)py, (float)(tr.left + pw), (float)(py + ph),
                          (float)scroll_px(6), ui_pal[P_ON], 255);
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

    ui_img_panel_finish(&U.barimg, 0.f, 0.f, (float)bw, (float)bh, (float)scroll_px(11), 1.f, ui_pal[P_EDGE]);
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
    uint32_t card_bg = ui_pal[P_BG];
    uint32_t card_edge = scroll_shows_lost() ? (dark ? 0xF87171u : 0xDC2626u) : ui_pal[P_EDGE];
    uint32_t mark = scroll_shows_lost() ? 0xDC2626u : ui_pal[P_ACCENT];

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
                        (float)scroll_px(9), scroll_shows_lost() ? (float)scroll_px(2) : 1.f, card_edge);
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
