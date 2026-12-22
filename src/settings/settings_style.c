/* Preferences owns one palette, one active ink animation and no idle timer.
 * The sidebar uses the same 24x24 Lucide outline icons as the capture toolbar
 * and a subtle selection pill; cards group controls on a bright white canvas
 * with switches and popup buttons. High contrast keeps system colors. */
#include <math.h>
#include "settings/settings_internal.h"
#include <dwmapi.h>
#include <windowsx.h>

const WCHAR kPrefTextWidth[] = L"Mica.text.width"; /* a switch's label, when its help button follows it */
const WCHAR kPrefRowIcon[] = L"Mica.row.icon";     /* optional 1-based tool/agent icon on a switch row */
const WCHAR kPrefExpanded[] = L"Mica.expanded";    /* non-null when a disclosure button is expanded */

PrefStyle g_pref_style;

/* Sidebar icons share the same Lucide outline set as the capture toolbar. */
const int kPrefPageIcon[PG_COUNT] = {
    [PG_GENERAL] = IC_SLIDERS,      [PG_CAPTURE] = IC_CAPTURE,   [PG_ANNOTATION] = IC_PEN,
    [PG_TOOLBAR] = IC_TOOLBAR,      [PG_PIN] = IC_PIN,           [PG_RECORD] = IC_VIDEO,
    [PG_PICKER] = IC_EYEDROPPER,    [PG_OCR] = IC_OCR,           [PG_TRANSLATE] = IC_TRANSLATE,
    [PG_AGENT] = IC_AGENT,          [PG_HOTKEYS] = IC_KEYBOARD,  [PG_ABOUT] = IC_INFO,
};
_Static_assert(COUNTOF(kPrefPageIcon) == PG_COUNT, "one icon per page");

void pref_colors(int theme)
{
    HIGHCONTRASTW hc = {sizeof hc};
    SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof hc, &hc, 0);
    g_pref_style.high = (hc.dwFlags & HCF_HIGHCONTRASTON) != 0;
    bool dark = theme_is_dark(theme);
    g_pref_style.dark = dark && !g_pref_style.high;
    if (g_pref_style.high) {
        g_pref_style.paper = g_pref_style.card = g_pref_style.field = g_pref_style.well = GetSysColor(COLOR_WINDOW);
        g_pref_style.rail = GetSysColor(COLOR_BTNFACE);
        g_pref_style.ink = g_pref_style.slate = g_pref_style.nav_icon = GetSysColor(COLOR_WINDOWTEXT);
        g_pref_style.muted = g_pref_style.line = g_pref_style.hairline = g_pref_style.off = GetSysColor(COLOR_GRAYTEXT);
        g_pref_style.accent = g_pref_style.selected = g_pref_style.chip_done_bg = GetSysColor(COLOR_HIGHLIGHT);
        g_pref_style.sel_accent = g_pref_style.on_accent = g_pref_style.chip_done_fg = GetSysColor(COLOR_HIGHLIGHTTEXT);
        g_pref_style.danger = g_pref_style.ink;
    } else if (dark) {
        g_pref_style.rail = RGB(11, 17, 32);
        g_pref_style.paper = RGB(15, 23, 42);
        g_pref_style.card = RGB(30, 41, 59);
        g_pref_style.line = RGB(51, 65, 85);
        g_pref_style.hairline = RGB(40, 53, 72);
        g_pref_style.field = RGB(42, 55, 76);
        g_pref_style.well = RGB(19, 28, 46);
        g_pref_style.off = RGB(71, 85, 105);
        g_pref_style.ink = RGB(248, 250, 252);
        g_pref_style.slate = RGB(248, 250, 252);
        g_pref_style.muted = RGB(148, 163, 184);
        g_pref_style.nav_icon = RGB(148, 163, 184);
        g_pref_style.accent = RGB(32, 196, 133);
        g_pref_style.selected = RGB(30, 41, 59);
        g_pref_style.sel_accent = RGB(52, 211, 153);
        g_pref_style.on_accent = RGB(255, 255, 255);
        g_pref_style.danger = RGB(248, 113, 113);
        g_pref_style.chip_done_bg = RGB(15, 46, 36);
        g_pref_style.chip_done_fg = RGB(110, 231, 183);
    } else {
        g_pref_style.rail = RGB(255, 255, 255);
        g_pref_style.paper = RGB(252, 252, 253);
        g_pref_style.card = RGB(255, 255, 255);
        g_pref_style.line = RGB(229, 231, 235);
        g_pref_style.hairline = RGB(243, 244, 246);
        g_pref_style.field = RGB(244, 245, 246);
        g_pref_style.well = RGB(250, 250, 250);
        g_pref_style.off = RGB(226, 229, 233);
        g_pref_style.ink = RGB(17, 24, 39);
        g_pref_style.slate = RGB(17, 24, 39);
        g_pref_style.muted = RGB(107, 114, 128);
        g_pref_style.nav_icon = RGB(75, 85, 99);
        g_pref_style.accent = RGB(21, 172, 112);
        g_pref_style.selected = RGB(244, 245, 246);
        g_pref_style.sel_accent = RGB(21, 172, 112);
        g_pref_style.on_accent = RGB(255, 255, 255);
        g_pref_style.danger = RGB(220, 38, 38);
        g_pref_style.chip_done_bg = RGB(234, 248, 242);
        g_pref_style.chip_done_fg = RGB(16, 138, 89);
    }
}

void pref_palette(void)
{
    pref_colors(g_pref.cfg.theme);
    g_pref_style.motion = ripple_motion();
    HBRUSH *brushes[] = {&g_pref_style.paper_brush, &g_pref_style.rail_brush, &g_pref_style.field_brush,
                         &g_pref_style.card_brush, &g_pref_style.well_brush};
    COLORREF colors[] = {g_pref_style.paper, g_pref_style.rail, g_pref_style.field, g_pref_style.card,
                         g_pref_style.well};
    for (int i = 0; i < COUNTOF(brushes); i++) {
        if (*brushes[i])
            DeleteObject(*brushes[i]);
        *brushes[i] = CreateSolidBrush(colors[i]);
    }
    BOOL use_dark = g_pref_style.dark;
    DwmSetWindowAttribute(g_pref.dlg, 20, &use_dark, sizeof use_dark);
    COLORREF caption = g_pref_style.high ? 0xFFFFFFFF : g_pref_style.rail; /* DWMWA_CAPTION_COLOR (Windows 11); default in high contrast */
    DwmSetWindowAttribute(g_pref.dlg, 35, &caption, sizeof caption);
}

static HFONT font_at(UINT dpi, int size, int weight)
{
    LOGFONTW lf = {0};
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfOutPrecision = OUT_DEFAULT_PRECIS;
    lf.lfClipPrecision = CLIP_DEFAULT_PRECIS;
    lf.lfQuality = CLEARTYPE_QUALITY;
    lf.lfPitchAndFamily = DEFAULT_PITCH;
    lstrcpynW(lf.lfFaceName, ui_font_face(), LF_FACESIZE);
    lf.lfHeight = -pref_dip_for(dpi, size);
    lf.lfWeight = weight;
    return CreateFontIndirectW(&lf);
}

HFONT pref_font(HWND window, int size, int weight)
{
    return font_at(GetDpiForWindow(window), size, weight);
}

void pref_popup_fonts_free(PrefPopupFonts *f)
{
    HFONT all[] = {f->title, f->heading, f->body, f->strong, f->small};
    for (int i = 0; i < (int)COUNTOF(all); i++)
        if (all[i])
            DeleteObject(all[i]);
    memset(f, 0, sizeof *f);
}

/* A popup can be at another scale than the page, whose controls keep using the shared fonts. */
void pref_popup_fonts(PrefPopupFonts *f, UINT dpi)
{
    pref_popup_fonts_free(f);
    f->title = font_at(dpi, 18, FW_SEMIBOLD);
    f->heading = font_at(dpi, 12, FW_SEMIBOLD);
    f->body = font_at(dpi, 14, FW_NORMAL);
    f->strong = font_at(dpi, 14, FW_SEMIBOLD);
    f->small = font_at(dpi, 12, FW_NORMAL);
}

void pref_fonts(HWND h)
{
    if (g_pref_style.body)
        DeleteObject(g_pref_style.body);
    g_pref_style.body = pref_font(h, 14, FW_NORMAL);
    if (g_pref_style.nav_sel)
        DeleteObject(g_pref_style.nav_sel);
    g_pref_style.nav_sel = pref_font(h, 14, FW_SEMIBOLD);
    if (g_pref_style.heading)
        DeleteObject(g_pref_style.heading);
    g_pref_style.heading = pref_font(h, 12, FW_SEMIBOLD);
    if (g_pref_style.brand)
        DeleteObject(g_pref_style.brand);
    g_pref_style.brand = pref_font(h, 13, FW_BOLD);
    if (g_pref_style.title)
        DeleteObject(g_pref_style.title);
    g_pref_style.title = pref_font(h, 21, FW_BOLD);
    if (g_pref_style.small)
        DeleteObject(g_pref_style.small);
    g_pref_style.small = pref_font(h, 12, FW_NORMAL);
    if (g_pref_style.small_sel)
        DeleteObject(g_pref_style.small_sel);
    g_pref_style.small_sel = pref_font(h, 12, FW_SEMIBOLD);
    LOGFONTW mlf = {.lfCharSet = DEFAULT_CHARSET, .lfQuality = CLEARTYPE_QUALITY};
    mlf.lfPitchAndFamily = FIXED_PITCH | FF_MODERN;
    lstrcpynW(mlf.lfFaceName, L"Consolas", LF_FACESIZE);
    mlf.lfHeight = -pref_dip(h, 13);
    mlf.lfWeight = FW_NORMAL;
    if (g_pref_style.mono)
        DeleteObject(g_pref_style.mono);
    g_pref_style.mono = CreateFontIndirectW(&mlf);
}

/* GDI's rounded rectangle, for what is not composed (the scroll bar's thumb). */
void pref_shape(HDC dc, RECT r, int radius, COLORREF color)
{
    HGDIOBJ pen = SelectObject(dc, GetStockObject(NULL_PEN)), brush = SelectObject(dc, GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc, color);
    RoundRect(dc, r.left, r.top, r.right + 1, r.bottom + 1, radius, radius);
    SelectObject(dc, brush);
    SelectObject(dc, pen);
}

/* ---- antialiased shapes, straight into the pixels being composed ---- */

static COLORREF ref_color(DWORD d)
{
    return RGB(d >> 16 & 255, d >> 8 & 255, d & 255);
}

static void px_put(DWORD *d, COLORREF c, float coverage)
{
    if (coverage >= .999f)
        *d = pref_dib_color(c);
    else if (coverage > .002f)
        *d = pref_dib_color(pref_tone(ref_color(*d), c, (int)(coverage * 255.f + .5f)));
}

/* A rounded rectangle by its signed distance: corners are smooth at any radius. With a
 * ring width, only the band of that width inside its edge. */
void pref_px_shape(float l, float t, float r, float b, float radius, float ring, COLORREF c)
{
    const Pix *p = &g_pref_style.pix;
    if (!p->px || r <= l || b <= t)
        return;
    GdiFlush();
    float cx = (l + r) * .5f, cy = (t + b) * .5f, hw = (r - l) * .5f, hh = (b - t) * .5f;
    radius = CLAMPI(radius, 0.f, MINI(hw, hh));
    int x0 = MAXI(p->ox, (int)l - 1), y0 = MAXI(p->oy, (int)t - 1);
    int x1 = MINI(p->ox + p->w, (int)r + 1), y1 = MINI(p->oy + p->h, (int)b + 1);
    for (int y = y0; y < y1; y++) {
        float qy = fabsf(y + .5f - cy) - (hh - radius);
        DWORD *row = p->px + (size_t)(y - p->oy) * p->w - p->ox;
        for (int x = x0; x < x1; x++) {
            float qx = fabsf(x + .5f - cx) - (hw - radius), d;
            if (qx <= 0.f && qy <= 0.f)
                d = MAXI(qx, qy) - radius;
            else {
                float ax = MAXI(qx, 0.f), ay = MAXI(qy, 0.f);
                d = sqrtf(ax * ax + ay * ay) - radius;
            }
            float cover = CLAMPI(.5f - d, 0.f, 1.f);
            if (ring > 0.f)
                cover -= CLAMPI(.5f - d - ring, 0.f, 1.f);
            px_put(row + x, c, cover);
        }
    }
}

void pref_px_round(float l, float t, float r, float b, float radius, COLORREF c)
{
    pref_px_shape(l, t, r, b, radius, 0.f, c);
}

/* Keyboard focus: a ring in the accent, subtle and crisp. */
void pref_focus_ring(HWND h, HDC dc, RECT box, int radius, COLORREF c)
{
    if (!g_pref_style.pix.px) {
        DrawFocusRect(dc, &box);
        return;
    }
    float w = MAXI(1.5f, pref_dip(h, 15) / 10.f);
    pref_px_shape((float)box.left, (float)box.top, (float)box.right, (float)box.bottom, (float)radius, w, c);
}

/* A stroke with round ends from a to b, w wide. */
static void px_line(float ax, float ay, float bx, float by, float w, COLORREF c)
{
    const Pix *p = &g_pref_style.pix;
    if (!p->px)
        return;
    GdiFlush();
    float half = w * .5f, dx = bx - ax, dy = by - ay, len2 = dx * dx + dy * dy;
    int x0 = MAXI(p->ox, (int)(MINI(ax, bx) - half) - 1), y0 = MAXI(p->oy, (int)(MINI(ay, by) - half) - 1);
    int x1 = MINI(p->ox + p->w, (int)(MAXI(ax, bx) + half) + 2);
    int y1 = MINI(p->oy + p->h, (int)(MAXI(ay, by) + half) + 2);
    for (int y = y0; y < y1; y++) {
        DWORD *row = p->px + (size_t)(y - p->oy) * p->w - p->ox;
        for (int x = x0; x < x1; x++) {
            float qx = x + .5f - ax, qy = y + .5f - ay;
            float k = len2 > 0.f ? CLAMPI((qx * dx + qy * dy) / len2, 0.f, 1.f) : 0.f;
            qx -= k * dx;
            qy -= k * dy;
            px_put(row + x, c, CLAMPI(half + .5f - sqrtf(qx * qx + qy * qy), 0.f, 1.f));
        }
    }
}

void pref_px_check(RECT box, float w, COLORREF c) /* a check mark filling box */
{
    float l = (float)box.left, t = (float)box.top, s = (float)(box.right - box.left);
    px_line(l + s * .14f, t + s * .54f, l + s * .40f, t + s * .78f, w, c);
    px_line(l + s * .40f, t + s * .78f, l + s * .88f, t + s * .24f, w, c);
}

void pref_px_chevrons(HWND h, int cx, int cy, COLORREF c, bool up) /* dropdown chevron of a popup button */
{
    float d = (float)pref_dip(h, 4), dy = (float)pref_dip(h, 2), w = MAXI(1.3f, pref_dip(h, 15) / 10.f);
    if (up) {
        px_line(cx - d, cy + dy, (float)cx, cy - dy, w, c);
        px_line((float)cx, cy - dy, cx + d, cy + dy, w, c);
    } else {
        px_line(cx - d, cy - dy, (float)cx, cy + dy, w, c);
        px_line((float)cx, cy + dy, cx + d, cy - dy, w, c);
    }
}

static void start_wave(HWND h, int x, int y)
{
    if (!g_pref_style.motion || !IsWindowEnabled(h))
        return;
    HWND old = g_pref_style.wave;
    g_pref_style.wave = h;
    g_pref_style.ripple.point = (POINT){x, y};
    g_pref_style.last_ink = g_pref_style.ripple.began = now_ms();
    if (old && old != h)
        InvalidateRect(old, NULL, FALSE);
    if (!SetTimer(g_pref.dlg, PREF_WAVE_TIMER, USER_TIMER_MINIMUM, NULL))
        g_pref_style.wave = NULL;
    InvalidateRect(h, NULL, FALSE);
}

void pref_ink_wave(HWND h, HDC dc, RECT box, COLORREF bg)
{
    if (h != g_pref_style.wave || h == g_pref_style.flip)
        return;
    g_pref_style.last_ink = now_ms();
    double progress = (g_pref_style.last_ink - g_pref_style.ripple.began) / RIPPLE_MS;
    if (progress < 0.0 || progress >= 1.0)
        return;
    double left = 1.0 - progress;
    int alpha = (int)(30.0 * left + .5);
    int dx = MAXI(g_pref_style.ripple.point.x - box.left, box.right - g_pref_style.ripple.point.x);
    int dy = MAXI(g_pref_style.ripple.point.y - box.top, box.bottom - g_pref_style.ripple.point.y);
    int radius = 1 + (int)(sqrt((double)dx * dx + (double)dy * dy) * (1.0 - left * left));
    ripple_ellipse(dc, box, 0, pref_dip(h, 7), g_pref_style.ripple.point, radius,
                   pref_tone(bg, g_pref_style.ink, alpha));
}

/* Render a toolbar-style Lucide outline icon straight into the composed surface, centered vertically in box. */
void pref_icon(RECT box, int icon, COLORREF fg)
{
    const Pix *p = &g_pref_style.pix;
    int side = box.right - box.left;
    if (!p->px || side < 1)
        return;
    GdiFlush();
    Surf s = {(uint32_t *)p->px, p->w, p->ox, p->oy, {p->ox, p->oy, p->ox + p->w, p->oy + p->h}};
    float top = (box.top + box.bottom - side) * 0.5f;
    d_icon(&s, icon, (float)box.left, top, (float)side, pref_dib_color(fg));
}

void pref_skill_chip_labels(WCHAR *done, int done_cap, WCHAR *todo, int todo_cap)
{
    if (done && done_cap > 0) {
        const WCHAR *src = T(AG_SKILL_COUNT);
        const WCHAR *pct = wcschr(src, L'%');
        int n = pct ? (int)(pct - src) : lstrlenW(src);
        n = MINI(n, done_cap - 1);
        if (n > 0)
            memcpy(done, src, (size_t)n * sizeof(WCHAR));
        done[n > 0 ? n : 0] = 0;
        while (n > 0 && (done[n - 1] == L' ' || done[n - 1] == L':' || done[n - 1] == L'\xFF1A'))
            done[--n] = 0;
    }
    if (todo && todo_cap > 0) {
        static const WCHAR *const seps[] = {L"\x5E76", L"\x4E26", L" and ", L"\x3057\x3066", L" \xBC0F ", L" et ",
                                            L" und ", L" e "};
        const WCHAR *src = T(O_INSTALL_BTN), *picked = NULL;
        for (int i = 0; i < COUNTOF(seps); i++) {
            const WCHAR *hit = wcsstr(src, seps[i]);
            if (hit) {
                picked = hit + lstrlenW(seps[i]);
                break;
            }
        }
        if (picked && *picked) {
            lstrcpynW(todo, picked, todo_cap);
            if (todo[0] >= L'a' && todo[0] <= L'z')
                todo[0] -= L'a' - L'A';
        } else {
            lstrcpynW(todo, T(AG_INSTALL_ALL), todo_cap);
        }
    }
}

bool pref_is_switch(HWND h)
{
    int look = (int)GetWindowLongPtrW(h, GWLP_USERDATA);
    return ((DWORD)GetWindowLongPtrW(h, GWL_STYLE) & BS_TYPEMASK) == BS_AUTOCHECKBOX &&
           look != LOOK_BOX && look != LOOK_CHIP;
}

double pref_switch_position(HWND h, bool on)
{
    double target = on ? 1.0 : 0.0;
    if (g_pref_style.motion && g_pref_style.flip == h && g_pref_style.wave == h) {
        double k = (now_ms() - g_pref_style.ripple.began) / 150.0;
        if (k >= 0.0 && k < 1.0)
            return g_pref_style.flip_from + (target - g_pref_style.flip_from) * k * (2.0 - k);
    }
    return target;
}

/* BN_CLICKED sees the new value. Paint before saving the INI or changing a startup link. */
void pref_switch_feedback(HWND h, bool on)
{
    if (!IsWindowVisible(h))
        return;
    if (g_pref_style.motion) {
        g_pref_style.flip_from = pref_switch_position(h, !on);
        start_wave(h, 0, 0);
        g_pref_style.flip = g_pref_style.wave == h ? h : NULL;
    } else
        g_pref_style.flip = NULL;
    RedrawWindow(h, NULL, NULL, RDW_INVALIDATE | RDW_UPDATENOW | RDW_NOERASE);
}

/* On the right of the row: an accent track when on, a gray one when off, and a white knob
 * that slides between them once the value changed. */
static void draw_switch(HWND h, RECT r, bool on, bool enabled, COLORREF bg)
{
    float w = (float)pref_dip(h, 38), ht = (float)pref_dip(h, 22);
    float x = r.right - w, y = (float)((r.top + r.bottom - (int)ht) / 2);
    double t = pref_switch_position(h, on);
    COLORREF track = pref_tone(g_pref_style.off, g_pref_style.accent, (int)(t * 255.0 + .5));
    if (!enabled)
        track = pref_tone(track, bg, 110);
    pref_px_round(x, y, x + w, y + ht, ht / 2.f, track);
    if (g_pref_style.high)
        pref_px_shape(x, y, x + w, y + ht, ht / 2.f, 1.f, g_pref_style.ink);
    float m = (float)pref_dip(h, 2), d = ht - 2.f * m, k = x + m + (float)t * (w - ht);
    COLORREF knob = g_pref_style.high ? g_pref_style.paper
                  : enabled           ? RGB(255, 255, 255)
                                      : pref_tone(RGB(255, 255, 255), bg, 70);
    if (!g_pref_style.high) {
        pref_px_round(k - .8f, y + m + .4f, k + d + .8f, y + m + d + 1.8f, d / 2.f + .8f,
                      pref_tone(track, RGB(0, 0, 0), 34));
        pref_px_round(k - .3f, y + m + .1f, k + d + .3f, y + m + d + 1.1f, d / 2.f + .3f,
                      pref_tone(track, RGB(0, 0, 0), 56));
    }
    pref_px_round(k, y + m, k + d, y + m + d, d / 2.f, knob);
}

static void box_mark(HWND h, RECT box, bool checked, bool enabled, COLORREF bg)
{
    float l = (float)box.left, t = (float)box.top, r = (float)box.right, b = (float)box.bottom,
          rad = (float)pref_dip(h, 5);
    if (checked) {
        pref_px_round(l, t, r, b, rad, enabled ? g_pref_style.accent : g_pref_style.muted);
        RECT in = box;
        InflateRect(&in, -pref_dip(h, 3), -pref_dip(h, 3));
        pref_px_check(in, MAXI(1.4f, pref_dip(h, 17) / 10.f), g_pref_style.on_accent);
        return;
    }
    pref_px_round(l, t, r, b, rad,
                  g_pref_style.high   ? g_pref_style.ink
                  : g_pref_style.dark ? pref_tone(bg, g_pref_style.ink, 90)
                                      : pref_tone(bg, g_pref_style.ink, 45));
    pref_px_round(l + 1.f, t + 1.f, r - 1.f, b - 1.f, rad - 1.f, bg);
}

static void text_in(HDC dc, const WCHAR *text, RECT box, COLORREF fg, UINT flags)
{
    SetTextColor(dc, fg);
    RECT tm = box;
    DrawTextW(dc, text, -1, &tm, flags | DT_CALCRECT);
    box.top += MAXI(0, (box.bottom - box.top - (tm.bottom - tm.top)) / 2);
    DrawTextW(dc, text, -1, &box, flags);
}

/* Windows shows focus cues again after Alt as well, Alt+Tab included; only the keys that move the
 * focus show the ring. */
static bool nav_key_down(void)
{
    static const int keys[] = {VK_TAB, VK_LEFT, VK_RIGHT, VK_UP, VK_DOWN, VK_HOME, VK_END, VK_PRIOR, VK_NEXT};
    for (int i = 0; i < COUNTOF(keys); i++)
        if (GetKeyState(keys[i]) < 0)
            return true;
    return false;
}

void pref_track_key_focus(UINT m, WPARAM w)
{
    if ((m == WM_UPDATEUISTATE && LOWORD(w) == UIS_CLEAR && (HIWORD(w) & UISF_HIDEFOCUS)) || m == WM_SETFOCUS) {
        if (nav_key_down())
            g_pref_style.key_focus = true;
    } else if (m == WM_UPDATEUISTATE && LOWORD(w) == UIS_SET && (HIWORD(w) & UISF_HIDEFOCUS))
        g_pref_style.key_focus = false;
}

bool pref_show_focus(HWND h)
{
    return g_pref_style.key_focus && GetFocus() == h && !(SendMessageW(h, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS);
}

void pref_draw_button(HWND h, HDC dc)
{
    int id = GetDlgCtrlID(h);
    bool nav = id >= PREF_NAV && id < PREF_NAV + PG_COUNT;
    bool sel = nav && id == PREF_NAV + g_pref.active_page;
    DWORD type = (DWORD)GetWindowLongPtrW(h, GWL_STYLE) & BS_TYPEMASK;
    bool check = type == BS_AUTOCHECKBOX, radio = type == BS_AUTORADIOBUTTON;
    bool checked = (check || radio) && SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED;
    bool enabled = IsWindowEnabled(h), focus = pref_show_focus(h);
    bool pushed = (SendMessageW(h, BM_GETSTATE, 0, 0) & BST_PUSHED) != 0, hot = g_pref_style.hover == h && enabled;
    int look = (int)GetWindowLongPtrW(h, GWLP_USERDATA);
    RECT r;
    GetClientRect(h, &r);
    COLORREF bg = pref_ground(h), fg = enabled ? g_pref_style.ink : g_pref_style.muted;
    SetDCBrushColor(dc, bg);
    FillRect(dc, &r, GetStockObject(DC_BRUSH));
    SetBkMode(dc, TRANSPARENT);
    HGDIOBJ orig = SelectObject(dc, g_pref_style.body);
    WCHAR text[512];
    GetWindowTextW(h, text, COUNTOF(text));
    RECT focus_box = r; /* the row, unless the control has a shape of its own */
    int focus_radius = pref_dip(h, 7);
    COLORREF focus_color = g_pref_style.high ? g_pref_style.ink : g_pref_style.accent;
    if (id >= PREF_HELP && id < PREF_HELP + S_COUNT) {
        bool lit = hot || focus;
        focus = false; /* the glyph takes the accent instead */
        int side = MINI(pref_dip(h, 18), MINI(r.right, r.bottom)), x = (r.right - side) / 2;
        RECT glyph = {x, 0, x + side, r.bottom};
        pref_icon(glyph, IC_HELP, lit ? g_pref_style.sel_accent : g_pref_style.muted);
    } else if (nav) {
        float top = (float)pref_dip(h, 2), bottom = (float)(r.bottom - pref_dip(h, 2)), rad = (float)pref_dip(h, 8);
        if (sel) {
            COLORREF pill = g_pref_style.high ? g_pref_style.selected
                          : hot ? pref_tone(g_pref_style.selected, g_pref_style.ink, g_pref_style.dark ? 12 : 6)
                                : g_pref_style.selected;
            pref_px_round(0.f, top, (float)r.right, bottom, rad, pill);
            if (g_pref_style.high) {
                float iw = MAXI(3.f, (float)pref_dip(h, 3));
                float ih = MINI((float)pref_dip(h, 18), (bottom - top) * 0.56f);
                float ix = (float)pref_dip(h, 2), iy = (top + bottom - ih) * 0.5f;
                pref_px_round(ix, iy, ix + iw, iy + ih, iw * 0.5f, g_pref_style.on_accent);
            } else if (g_pref_style.dark) {
                pref_px_shape(0.f, top, (float)r.right, bottom, rad, 1.f, g_pref_style.line);
            }
        } else if (hot)
            pref_px_round(0.f, top, (float)r.right, bottom, rad,
                          pref_tone(bg, g_pref_style.ink, g_pref_style.dark ? 16 : 8));
        COLORREF ink = sel ? (g_pref_style.high ? g_pref_style.on_accent : g_pref_style.slate) : g_pref_style.ink;
        COLORREF icon_fg = g_pref_style.high ? ink
                         : sel               ? g_pref_style.sel_accent
                         : hot               ? g_pref_style.ink
                                             : g_pref_style.nav_icon;
        int left = pref_dip(h, 10);
        if (r.right >= pref_dip(h, 106)) {
            int side = pref_dip(h, 18);
            RECT glyph = {left, 0, left + side, r.bottom};
            pref_icon(glyph, kPrefPageIcon[id - PREF_NAV], icon_fg);
            left += side + pref_dip(h, 10);
        }
        RECT label = {left, 0, r.right - pref_dip(h, 6), r.bottom};
        SelectObject(dc, sel ? g_pref_style.nav_sel : g_pref_style.body);
        SetTextColor(dc, ink);
        DrawTextW(dc, text, -1, &label, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        focus_box = (RECT){0, (int)top, r.right, (int)bottom};
        focus_radius = pref_dip(h, 8);
        focus_color = g_pref_style.high ? g_pref_style.ink : g_pref_style.sel_accent;
    } else if (check && look == LOOK_CHIP) {
        int icon = (int)(INT_PTR)GetPropW(h, kPrefRowIcon) - 1;
        HANDLE width = GetPropW(h, kPrefTextWidth);
        int tleft = 0;
        if (icon >= 0) {
            int well = pref_dip(h, 28), top = (r.bottom - well) / 2;
            COLORREF wbg = g_pref_style.high
                               ? bg
                               : pref_tone(bg, checked ? g_pref_style.accent : g_pref_style.ink,
                                           g_pref_style.dark ? (checked ? 36 : 14) : (checked ? 20 : 6));
            pref_px_round(0.f, (float)top, (float)well, (float)(top + well), (float)pref_dip(h, 7), wbg);
            if (g_pref_style.high)
                pref_px_shape(0.f, (float)top, (float)well, (float)(top + well), (float)pref_dip(h, 7), 1.f, fg);
            int side = pref_dip(h, 16), ix = (well - side) / 2;
            RECT glyph = {ix, 0, ix + side, r.bottom};
            COLORREF ic_fg = g_pref_style.high ? fg
                           : !enabled          ? g_pref_style.muted
                           : checked           ? g_pref_style.sel_accent
                                               : pref_tone(bg, g_pref_style.ink, g_pref_style.dark ? 190 : 185);
            pref_icon(glyph, icon, ic_fg);
            tleft = well + pref_dip(h, 10);
        }
        WCHAR done_txt[48], todo_txt[48];
        pref_skill_chip_labels(done_txt, COUNTOF(done_txt), todo_txt, COUNTOF(todo_txt));
        const WCHAR *chip_txt = checked ? done_txt : todo_txt;
        HFONT cf = g_pref_style.small_sel ? g_pref_style.small_sel : g_pref_style.body;
        SelectObject(dc, cf);
        SIZE csz = {0};
        GetTextExtentPoint32W(dc, chip_txt, lstrlenW(chip_txt), &csz);
        int check_w = checked ? pref_dip(h, 14) : 0;
        int cw = csz.cx + check_w + pref_dip(h, 18), ch = pref_dip(h, 24);
        int right = r.right - pref_dip(h, 3);
        int max_cw = MAXI(pref_dip(h, 40), right - tleft - pref_dip(h, 8));
        cw = MINI(cw, max_cw);
        RECT chip = {right - cw, (r.bottom - ch) / 2, right, (r.bottom + ch) / 2};
        int label_right = width ? MINI((int)(INT_PTR)width, chip.left - pref_dip(h, 8)) : chip.left - pref_dip(h, 8);
        RECT label = {tleft, 0, MAXI(tleft + 1, label_right), r.bottom};
        SelectObject(dc, g_pref_style.body);
        text_in(dc, text, label, fg, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
        float rad = (float)pref_dip(h, 7);
        COLORREF cbg, cfg;
        if (checked) {
            cbg = g_pref_style.high ? g_pref_style.selected
                : pushed            ? pref_tone(g_pref_style.chip_done_bg, g_pref_style.chip_done_fg, 28)
                : hot               ? pref_tone(g_pref_style.chip_done_bg, g_pref_style.chip_done_fg, 14)
                                    : g_pref_style.chip_done_bg;
            cfg = g_pref_style.high ? g_pref_style.on_accent : g_pref_style.chip_done_fg;
            pref_px_round((float)chip.left, (float)chip.top, (float)chip.right, (float)chip.bottom, rad, cbg);
            if (g_pref_style.high || hot || pushed)
                pref_px_shape((float)chip.left, (float)chip.top, (float)chip.right, (float)chip.bottom, rad, 1.f,
                              g_pref_style.high ? g_pref_style.ink : pref_tone(cbg, cfg, 60));
            int cs = pref_dip(h, 10), cx = chip.left + pref_dip(h, 8), cy = (chip.top + chip.bottom - cs) / 2;
            pref_px_check((RECT){cx, cy, cx + cs, cy + cs}, MAXI(1.4f, pref_dip(h, 15) / 10.f), cfg);
            RECT cl = {cx + cs + pref_dip(h, 4), chip.top, chip.right - pref_dip(h, 8), chip.bottom};
            SelectObject(dc, cf);
            SetTextColor(dc, cfg);
            DrawTextW(dc, chip_txt, -1, &cl, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        } else {
            COLORREF base = (!g_pref_style.dark && !g_pref_style.high) ? g_pref_style.card : g_pref_style.field;
            cbg = g_pref_style.high ? g_pref_style.card
                : pushed            ? pref_tone(base, g_pref_style.ink, g_pref_style.dark ? 24 : 18)
                : hot               ? pref_tone(base, g_pref_style.ink, g_pref_style.dark ? 10 : 8)
                                    : base;
            COLORREF cbd = g_pref_style.high ? g_pref_style.ink
                         : hot               ? pref_tone(g_pref_style.line, g_pref_style.ink, 30)
                                             : g_pref_style.line;
            cfg = enabled ? g_pref_style.ink : g_pref_style.muted;
            pref_px_round((float)chip.left, (float)chip.top, (float)chip.right, (float)chip.bottom, rad, cbd);
            pref_px_round(chip.left + 1.f, chip.top + 1.f, chip.right - 1.f, chip.bottom - 1.f, rad - 1.f, cbg);
            RECT cl = {chip.left + pref_dip(h, 8), chip.top, chip.right - pref_dip(h, 8), chip.bottom};
            SelectObject(dc, cf);
            SetTextColor(dc, cfg);
            DrawTextW(dc, chip_txt, -1, &cl, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        }
        focus_box = chip;
        InflateRect(&focus_box, pref_dip(h, 2), pref_dip(h, 2));
        focus_radius = pref_dip(h, 8);
    } else if (check && look != LOOK_BOX) {
        int icon = (int)(INT_PTR)GetPropW(h, kPrefRowIcon) - 1;
        HANDLE width = GetPropW(h, kPrefTextWidth);
        int tleft = 0;
        if (icon >= 0) {
            int well = pref_dip(h, 28), top = (r.bottom - well) / 2;
            COLORREF wbg = g_pref_style.high
                               ? bg
                               : pref_tone(bg, checked ? g_pref_style.accent : g_pref_style.ink,
                                           g_pref_style.dark ? (checked ? 36 : 14) : (checked ? 20 : 6));
            pref_px_round(0.f, (float)top, (float)well, (float)(top + well), (float)pref_dip(h, 7), wbg);
            if (g_pref_style.high)
                pref_px_shape(0.f, (float)top, (float)well, (float)(top + well), (float)pref_dip(h, 7), 1.f, fg);
            int side = pref_dip(h, 16), ix = (well - side) / 2;
            RECT glyph = {ix, 0, ix + side, r.bottom};
            COLORREF ic_fg = g_pref_style.high ? fg
                           : !enabled          ? g_pref_style.muted
                           : checked           ? g_pref_style.sel_accent
                                               : pref_tone(bg, g_pref_style.ink, g_pref_style.dark ? 190 : 185);
            pref_icon(glyph, icon, ic_fg);
            tleft = well + pref_dip(h, 10);
        }
        RECT label = {tleft, 0, width ? (int)(INT_PTR)width : r.right - pref_dip(h, 50), r.bottom};
        text_in(dc, text, label, fg, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
        int g = pref_dip(h, 3), sw = pref_dip(h, 38), sh = pref_dip(h, 22), top = (r.bottom - sh) / 2;
        RECT track = {0, 0, r.right - g, r.bottom}; /* room for the ring on its right */
        draw_switch(h, track, checked, enabled, bg);
        focus_box = (RECT){track.right - sw - g, top - g, r.right, top + sh + g};
        focus_radius = sh / 2 + g;
    } else if (check) {
        int side = pref_dip(h, 16), top = (r.bottom - side) / 2;
        RECT mark = {0, top, side, top + side};
        box_mark(h, mark, checked, enabled, bg);
        RECT label = {side + pref_dip(h, 8), 0, r.right, r.bottom};
        text_in(dc, text, label, fg, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
    } else if (radio) {
        int side = pref_dip(h, 15);
        RECT label = {0, 0, r.right - side - pref_dip(h, 12), r.bottom};
        text_in(dc, text, label, fg, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
        if (checked) {
            RECT mark = {r.right - side, (r.bottom - side) / 2, r.right, (r.bottom - side) / 2 + side};
            pref_px_check(mark, MAXI(1.4f, pref_dip(h, 20) / 10.f), enabled ? g_pref_style.accent : g_pref_style.muted);
        }
    } else if (look == LOOK_LINK || look == LOOK_DISCLOSE) {
        if (pushed)
            pref_px_round(0.f, 0.f, (float)r.right, (float)r.bottom, (float)pref_dip(h, 6),
                          pref_tone(bg, g_pref_style.ink, 14));
        else if (look == LOOK_DISCLOSE && hot)
            pref_px_round(0.f, 0.f, (float)r.right, (float)r.bottom, (float)pref_dip(h, 6),
                          pref_tone(bg, g_pref_style.ink, g_pref_style.dark ? 12 : 8));
        RECT label = {0, 0, r.right - pref_dip(h, 22), r.bottom};
        text_in(dc, text, label, fg, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
        float cx = (float)(r.right - pref_dip(h, 6)), cy = r.bottom / 2.f, d = (float)pref_dip(h, 4),
              w = MAXI(1.f, pref_dip(h, 16) / 10.f);
        if (look == LOOK_DISCLOSE && GetPropW(h, kPrefExpanded) != NULL) {
            px_line(cx - d * 1.5f, cy - d * .5f, cx - d * .5f, cy + d * .5f, w, g_pref_style.muted);
            px_line(cx - d * .5f, cy + d * .5f, cx + d * .5f, cy - d * .5f, w, g_pref_style.muted);
        } else {
            px_line(cx - d, cy - d, cx, cy, w, g_pref_style.muted);
            px_line(cx, cy, cx - d, cy + d, w, g_pref_style.muted);
        }
    } else if (look == LOOK_PRIMARY) {
        COLORREF face = g_pref_style.accent;
        if (!enabled)
            face = g_pref_style.high ? bg
                 : g_pref_style.dark ? pref_tone(bg, g_pref_style.accent, 68)
                                     : pref_tone(g_pref_style.field, g_pref_style.accent, 34);
        else if (pushed)
            face = pref_tone(face, g_pref_style.ink, 45);
        else if (hot)
            face = g_pref_style.dark ? pref_tone(face, RGB(255, 255, 255), 20) : pref_tone(face, g_pref_style.ink, 18);
        float rad = (float)pref_dip(h, 8);
        pref_px_round(0.f, 0.f, (float)r.right, (float)r.bottom, rad, face);
        if (g_pref_style.high)
            pref_px_shape(0.f, 0.f, (float)r.right, (float)r.bottom, rad, 1.f,
                          enabled ? g_pref_style.ink : g_pref_style.muted);
        pref_ink_wave(h, dc, r, face);
        RECT label = r;
        InflateRect(&label, -pref_dip(h, 8), 0);
        SelectObject(dc, g_pref_style.nav_sel ? g_pref_style.nav_sel : g_pref_style.body);
        COLORREF pfg = enabled           ? g_pref_style.on_accent
                     : g_pref_style.high ? g_pref_style.muted
                     : g_pref_style.dark ? pref_tone(g_pref_style.muted, g_pref_style.sel_accent, 110)
                                         : pref_tone(g_pref_style.muted, g_pref_style.sel_accent, 100);
        text_in(dc, text, label, pfg, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);
    } else if (look == LOOK_ICON) {
        COLORREF face = (!g_pref_style.dark && !g_pref_style.high) ? g_pref_style.card
                      : (bg == g_pref_style.card ? g_pref_style.field : g_pref_style.card);
        if (enabled) {
            if (pushed)
                face = pref_tone(face, g_pref_style.ink, g_pref_style.dark ? 30 : 18);
            else if (hot)
                face = pref_tone(face, g_pref_style.ink, g_pref_style.dark ? 12 : 8);
        }
        float rad = (float)pref_dip(h, 8);
        COLORREF border = g_pref_style.high ? g_pref_style.ink
                        : (enabled && hot) ? pref_tone(g_pref_style.line, g_pref_style.ink, g_pref_style.dark ? 45 : 30)
                                           : g_pref_style.line;
        pref_px_round(0.f, 0.f, (float)r.right, (float)r.bottom, rad, border);
        pref_px_round(1.f, 1.f, (float)r.right - 1.f, (float)r.bottom - 1.f, rad - 1.f, face);
        pref_ink_wave(h, dc, r, face);
        int icon = (int)(INT_PTR)GetPropW(h, kPrefRowIcon) - 1;
        if (icon >= 0) {
            int side = MINI(pref_dip(h, 16), MAXI(pref_dip(h, 12), MINI(r.right, r.bottom) - pref_dip(h, 10)));
            int ix = (r.right - side) / 2;
            RECT glyph = {ix, 0, ix + side, r.bottom};
            COLORREF ic_fg = g_pref_style.high ? fg
                           : !enabled          ? g_pref_style.muted
                           : hot               ? g_pref_style.ink
                                               : pref_tone(bg, g_pref_style.ink, g_pref_style.dark ? 215 : 205);
            pref_icon(glyph, icon, ic_fg);
        }
    } else {
        bool danger = look == LOOK_DANGER;
        COLORREF face = (!g_pref_style.dark && !g_pref_style.high) ? g_pref_style.card
                      : (bg == g_pref_style.card ? g_pref_style.field : g_pref_style.card);
        if (danger && enabled) {
            if (pushed)
                face = pref_tone(face, g_pref_style.danger, g_pref_style.dark ? 65 : 38);
            else if (hot)
                face = pref_tone(face, g_pref_style.danger, g_pref_style.dark ? 40 : 22);
        } else if (enabled) {
            if (pushed)
                face = pref_tone(face, g_pref_style.ink, g_pref_style.dark ? 30 : 18);
            else if (hot)
                face = pref_tone(face, g_pref_style.ink, g_pref_style.dark ? 12 : 8);
        }
        float rad = (float)pref_dip(h, 8);
        COLORREF border = g_pref_style.high ? g_pref_style.ink
                        : (danger && enabled && (hot || pushed)) ? pref_tone(g_pref_style.line, g_pref_style.danger, 120)
                                                                 : g_pref_style.line;
        pref_px_round(0.f, 0.f, (float)r.right, (float)r.bottom, rad, border);
        pref_px_round(1.f, 1.f, (float)r.right - 1.f, (float)r.bottom - 1.f, rad - 1.f, face);
        pref_ink_wave(h, dc, r, face);
        RECT label = r;
        InflateRect(&label, -pref_dip(h, 8), 0);
        text_in(dc, text, label, danger && enabled ? g_pref_style.danger : fg, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);
    }
    if (focus)
        pref_focus_ring(h, dc, focus_box, focus_radius, focus_color);
    SelectObject(dc, orig);
}

/* Each control is composed in one 32-bit surface (shared, or its own while another is
 * being composed), so shapes, ink, icon and label reach the screen as one frame. */
void pref_paint_control(HWND h, HDC target, void (*draw)(HWND, HDC))
{
    RECT r;
    GetClientRect(h, &r);
    if (!target || r.right <= 0 || r.bottom <= 0)
        return;
    if (!g_pref_style.painting && !g_pref_style.button_dc)
        g_pref_style.button_dc = CreateCompatibleDC(target);
    if (!g_pref_style.painting && g_pref_style.button_dc &&
        (r.right > g_pref_style.button_w || r.bottom > g_pref_style.button_h)) {
        int w = MAXI(r.right, g_pref_style.button_w), ht = MAXI(r.bottom, g_pref_style.button_h);
        BITMAPINFO bi = {.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -ht, 1, 32, BI_RGB}};
        DWORD *bits = NULL;
        HBITMAP bmp = CreateDIBSection(target, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
        if (bmp) {
            SelectObject(g_pref_style.button_dc, bmp);
            if (g_pref_style.button_bitmap)
                DeleteObject(g_pref_style.button_bitmap);
            g_pref_style.button_bitmap = bmp;
            g_pref_style.button_bits = bits;
            g_pref_style.button_w = w;
            g_pref_style.button_h = ht;
        }
    }
    bool shared = !g_pref_style.painting && g_pref_style.button_dc && r.right <= g_pref_style.button_w &&
                  r.bottom <= g_pref_style.button_h;
    HDC dc = shared ? g_pref_style.button_dc : CreateCompatibleDC(target);
    DWORD *bits = shared ? g_pref_style.button_bits : NULL;
    HBITMAP own = NULL;
    HGDIOBJ old = NULL;
    if (!shared && dc) {
        BITMAPINFO bi = {.bmiHeader = {sizeof(BITMAPINFOHEADER), r.right, -r.bottom, 1, 32, BI_RGB}};
        own = CreateDIBSection(target, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
        if (own)
            old = SelectObject(dc, own);
    }
    Pix saved = g_pref_style.pix;
    bool was = g_pref_style.painting;
    if (dc && bits) {
        g_pref_style.pix = (Pix){bits, shared ? g_pref_style.button_w : r.right,
                                 shared ? g_pref_style.button_h : r.bottom, 0, 0};
        g_pref_style.painting = true;
        draw(h, dc);
        GdiFlush();
        BitBlt(target, 0, 0, r.right, r.bottom, dc, 0, 0, SRCCOPY);
    } else {
        g_pref_style.pix = (Pix){0};
        draw(h, target); /* no surface to be had: the labels at least */
    }
    g_pref_style.pix = saved;
    g_pref_style.painting = was;
    if (!shared) {
        if (own) {
            SelectObject(dc, old);
            DeleteObject(own);
        }
        if (dc)
            DeleteDC(dc);
    }
}

LRESULT CALLBACK pref_button_proc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data)
{
    if (m == WM_PAINT || m == WM_PRINTCLIENT || (m == WM_PRINT && (l & PRF_CLIENT))) {
        PAINTSTRUCT ps;
        HDC dc = m == WM_PAINT ? BeginPaint(h, &ps) : (HDC)w;
        pref_paint_control(h, dc, pref_draw_button);
        if (m == WM_PAINT)
            EndPaint(h, &ps);
        return 0;
    }
    if (m == WM_ERASEBKGND)
        return 1;
    int cid = GetDlgCtrlID(h);
    bool sw = pref_is_switch(h);
    if (cid >= PREF_HELP && cid < PREF_HELP + S_COUNT) {
        if ((m == WM_MOUSEMOVE && g_pref_style.hover != h) || m == WM_SETFOCUS || m == BM_CLICK ||
            (m == WM_KEYDOWN && (w == VK_SPACE || w == VK_RETURN)))
            pref_show_tip(h, g_tr[cid - PREF_HELP], false);
        if (g_pref_tip_anchor == h && (m == WM_KILLFOCUS || m == WM_NCDESTROY ||
            (m == WM_MOUSELEAVE && GetFocus() != h)))
            pref_hide_tip();
        if (m == WM_GETDLGCODE && w == VK_ESCAPE && g_pref_tip_anchor == h)
            return DLGC_WANTMESSAGE;
        if (m == WM_KEYDOWN && w == VK_ESCAPE && g_pref_tip_anchor == h) {
            pref_hide_tip();
            return 0;
        }
    }
    pref_track_key_focus(m, w);
    if (cid >= PREF_NAV && cid < PREF_NAV + PG_COUNT) {
        if (m == WM_GETDLGCODE && (w == VK_UP || w == VK_DOWN || w == VK_HOME || w == VK_END))
            return DLGC_WANTMESSAGE;
        if (m == WM_KEYDOWN && (w == VK_UP || w == VK_DOWN || w == VK_HOME || w == VK_END)) {
            int page = w == VK_HOME  ? 0
                       : w == VK_END ? PG_COUNT - 1
                                     : (cid - PREF_NAV + PG_COUNT + (w == VK_DOWN ? 1 : -1)) % PG_COUNT;
            HWND next = g_pref.nav[page];
            g_pref_style.key_focus = true;
            SendMessageW(g_pref.dlg, WM_CHANGEUISTATE, MAKEWPARAM(UIS_CLEAR, UISF_HIDEFOCUS), 0);
            SetFocus(next);
            SendMessageW(g_pref.dlg, WM_COMMAND, MAKEWPARAM(PREF_NAV + page, BN_CLICKED), (LPARAM)next);
            return 0;
        }
    }
    if (m == WM_LBUTTONDOWN) {
        if (g_pref_style.key_focus) {
            HWND prev = GetFocus();
            g_pref_style.key_focus = false;
            if (prev)
                InvalidateRect(prev, NULL, FALSE);
        }
        if (!(SendMessageW(g_pref.dlg, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS))
            SendMessageW(g_pref.dlg, WM_CHANGEUISTATE, MAKEWPARAM(UIS_SET, UISF_HIDEFOCUS), 0);
    }
    /* Switches and skill chips answer directly; the other buttons answer with ink. */
    if (!sw && GetWindowLongPtrW(h, GWLP_USERDATA) != LOOK_CHIP) {
        if (m == BM_CLICK && h != g_pref_style.wave && GetFocus() == h) {
            RECT r;
            GetClientRect(h, &r);
            start_wave(h, r.right / 2, r.bottom / 2);
        }
        if (m == WM_LBUTTONDOWN)
            start_wave(h, GET_X_LPARAM(l), GET_Y_LPARAM(l));
        if (m == WM_KEYDOWN && (w == VK_SPACE || w == VK_RETURN) && !(l & (1L << 30))) {
            RECT r;
            GetClientRect(h, &r);
            start_wave(h, r.right / 2, r.bottom / 2);
        }
    }
    if (m == WM_MOUSEMOVE && g_pref_style.hover != h) {
        HWND old = g_pref_style.hover;
        g_pref_style.hover = h;
        DWORD flags = TME_LEAVE | (GetWindowLongPtrW(h, GWLP_USERDATA) == LOOK_ICON ? TME_HOVER : 0);
        TRACKMOUSEEVENT t = {sizeof t, flags, h, HOVER_DEFAULT};
        TrackMouseEvent(&t);
        if (old)
            InvalidateRect(old, NULL, FALSE);
        InvalidateRect(h, NULL, FALSE);
    }
    if (m == WM_MOUSEHOVER && GetWindowLongPtrW(h, GWLP_USERDATA) == LOOK_ICON) {
        WCHAR tip[128];
        if (GetWindowTextW(h, tip, COUNTOF(tip)) > 0)
            pref_show_tip(h, tip, false);
    }
    if (m == WM_SETFOCUS && g_pref_style.key_focus && GetWindowLongPtrW(h, GWLP_USERDATA) == LOOK_ICON) {
        WCHAR tip[128];
        if (GetWindowTextW(h, tip, COUNTOF(tip)) > 0)
            pref_show_tip(h, tip, false);
    }
    if ((m == WM_MOUSELEAVE || m == WM_LBUTTONDOWN || m == WM_KILLFOCUS || m == WM_NCDESTROY) &&
        g_pref_tip_anchor == h && GetWindowLongPtrW(h, GWLP_USERDATA) == LOOK_ICON)
        pref_hide_tip();
    if (m == WM_MOUSELEAVE && g_pref_style.hover == h) {
        g_pref_style.hover = NULL;
        InvalidateRect(h, NULL, FALSE);
    }
    if (m == WM_NCDESTROY) {
        if (g_pref_style.wave == h)
            g_pref_style.wave = NULL;
        if (g_pref_style.hover == h)
            g_pref_style.hover = NULL;
        if (g_pref_style.flip == h)
            g_pref_style.flip = NULL;
        RemovePropW(h, kPrefTextWidth);
        RemovePropW(h, kPrefRowIcon);
        RemovePropW(h, kPrefExpanded);
    }
    LRESULT result = g_pref.subclass_default(h, m, w, l);
    if (m == BM_SETCHECK || m == WM_SETFOCUS || m == WM_KILLFOCUS || m == WM_ENABLE || m == WM_SETTEXT ||
        m == WM_UPDATEUISTATE || m == BM_SETSTATE || m == WM_LBUTTONUP || m == WM_CAPTURECHANGED)
        InvalidateRect(h, NULL, FALSE);
    return result;
}
