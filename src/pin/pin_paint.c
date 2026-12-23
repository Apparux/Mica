/* Pin rendering: original pixels, selection and short-lived labels. */
#include "pin/pin_internal.h"
#include "ui/ui_chrome.h"
#include "shared/draw/draw.h"
#include "core/lang.h"
#include <math.h>

#define PIN_HUD_BG          0x0F172Au
#define PIN_HUD_BORDER      0x334155u
#define PIN_HUD_TEXT        0xF8FAFCu

static bool text_is_ascii(const WCHAR *s)
{
    for (; *s; s++)
        if ((unsigned)*s > 0x7Fu)
            return false;
    return true;
}

HFONT pin_label_font(float s, const WCHAR *text)
{
    const WCHAR *face = (text && text_is_ascii(text)) ? L"Consolas" : ui_font_face();
    return CreateFontW(-(int)lroundf(11.5f * s), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
}

static bool paint_picture(Pin *p, HDC dc, const RECT *rc)
{
    if (rc->right == p->img.w && rc->bottom == p->img.h) {
        return BitBlt(dc, 0, 0, rc->right, rc->bottom, p->img.dc, 0, 0, SRCCOPY);
    } else {
        SetStretchBltMode(dc, p->rough ? COLORONCOLOR : HALFTONE);
        SetBrushOrgEx(dc, 0, 0, NULL);
        return StretchBlt(dc, 0, 0, rc->right, rc->bottom, p->img.dc, 0, 0, p->img.w, p->img.h, SRCCOPY);
    }
}

static void paint_bottom_alpha(Pin *p, HDC dc, const RECT *rc)
{
    int w = rc->right, h = rc->bottom;
    if (w <= 0 || h <= 0)
        return;
    if (w == p->img.w && h == p->img.h) {
        uint32_t *row = mem_alloc((size_t)w * sizeof *row);
        if (!row)
            return;
        const uint32_t *src = p->img.px + (size_t)(h - 1) * (size_t)p->img.w;
        for (int x = 0; x < w; x++)
            row[x] = src[x] | 0xFF000000u;
        BITMAPINFO bi = {{sizeof(BITMAPINFOHEADER), w, -1, 1, 32, BI_RGB}};
        SetStretchBltMode(dc, COLORONCOLOR);
        StretchDIBits(dc, 0, h - 1, w, 1, 0, 0, w, 1, row, &bi, DIB_RGB_COLORS, SRCCOPY);
        mem_free(row);
        return;
    }
    Img row = {0};
    if (!img_create(&row, w, 1))
        return;
    SetViewportOrgEx(row.dc, 0, -(h - 1), NULL);
    SetStretchBltMode(row.dc, p->rough ? COLORONCOLOR : HALFTONE);
    SetBrushOrgEx(row.dc, 0, -(h - 1), NULL);
    StretchBlt(row.dc, 0, 0, w, h, p->img.dc, 0, 0, p->img.w, p->img.h, SRCCOPY);
    GdiFlush();
    for (int x = 0; x < w; x++)
        row.px[x] |= 0xFF000000u;
    BITMAPINFO bi = {{sizeof(BITMAPINFOHEADER), w, -1, 1, 32, BI_RGB}};
    SetStretchBltMode(dc, COLORONCOLOR);
    StretchDIBits(dc, 0, h - 1, w, 1, 0, 0, w, 1, row.px, &bi, DIB_RGB_COLORS, SRCCOPY);
    img_destroy(&row);
}

/* An outline, so a pin stands out from what is behind it: the accent color on the pin in use. Its last row
 * is where the frame reaches into the window (for the shadow). DWM shows the frame through pixels without
 * alpha, which is how GDI paints, so that row is drawn from a pixel that has it. */
static void paint_outline(Pin *p, HDC dc, const RECT *rc)
{
    if (p->win11_border) {
        paint_bottom_alpha(p, dc, rc);
        return;
    }
    uint32_t c = 0xFF000000u | pin_border_rgb(p);
    HBRUSH edge = CreateSolidBrush(ui_cref(c));
    FrameRect(dc, rc, edge);
    if (pin_is_active(p) && rc->right > 4 && rc->bottom > 4) {
        RECT inner = {rc->left + 1, rc->top + 1, rc->right - 1, rc->bottom - 1};
        FrameRect(dc, &inner, edge);
    }
    DeleteObject(edge);
    BITMAPINFO bi = {{sizeof(BITMAPINFOHEADER), 1, 1, 1, 32, BI_RGB}};
    SetStretchBltMode(dc, COLORONCOLOR); /* HALFTONE drops the alpha */
    StretchDIBits(dc, 0, rc->bottom - 1, rc->right, 1, 0, 0, 1, 1, &c, &bi, DIB_RGB_COLORS, SRCCOPY);
}

static void paint_selection(Pin *p, Img *tmp, RECT part, const RECT *rc)
{
    Surf dst = surf_img(tmp, part.left, part.top);
    const POINT (*quads)[4];
    int n = pin_text_sel_quads(p->text, &quads);
    float sx = (float)rc->right / p->img.w, sy = (float)rc->bottom / p->img.h;
    for (int i = 0; i < n; i++) {
        const POINT *q = quads[i];
        if (q[0].y == q[1].y && q[2].y == q[3].y && q[0].x == q[3].x && q[1].x == q[2].x) {
            RECT r = {lroundf(q[0].x*sx), lroundf(q[0].y*sy), lroundf(q[2].x*sx), lroundf(q[2].y*sy)};
            d_fill_alpha(&dst, r, PIN_COL_ACCENT, 88);
        } else {
            float xy[8];
            for (int j = 0; j < 4; j++) {
                xy[2*j] = q[j].x * sx;
                xy[2*j+1] = q[j].y * sy;
            }
            d_convex(&dst, xy, 4, PIN_COL_ACCENT, 88);
        }
    }
}

static void paint_label(Pin *p, Img *tmp, RECT part)
{
    RECT local = p->label_rc;
    OffsetRect(&local, -part.left, -part.top);
    float rad = fminf(6.f * p->label_s,
                      fminf((float)(local.right - local.left), (float)(local.bottom - local.top)) * 0.5f);
    ui_img_round_fill(tmp, NULL, (float)local.left, (float)local.top, (float)local.right, (float)local.bottom,
                      rad, PIN_HUD_BG, 244);
    ui_img_round_ring(tmp, NULL, (float)local.left, (float)local.top, (float)local.right, (float)local.bottom,
                      rad, 1.f, PIN_HUD_BORDER, 220);
    HFONT f = pin_label_font(p->label_s, p->label);
    HGDIOBJ of = SelectObject(tmp->dc, f);
    SetBkMode(tmp->dc, TRANSPARENT);
    SetTextColor(tmp->dc, ui_cref(PIN_HUD_TEXT));
    DrawTextW(tmp->dc, p->label, -1, &local, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(tmp->dc, of);
    DeleteObject(f);
}

/* Cache and dirty paints must agree even after the zoom label disappears. */
static bool render_slice(Pin *p, const RECT *rc, Img *dst, int left, int top, int slice_w, int slice_h, bool filtered,
                         bool fast)
{
    if (fast && pin_resample_fast(&p->img, p->mip, rc->right, rc->bottom, dst->px, dst->w, left, top, slice_w, slice_h))
        return true;
    if (filtered && dst->w == slice_w && dst->h == slice_h &&
        pin_resample(&p->img, rc->right, rc->bottom, dst, left, top))
        return true;
    if (!filtered && !p->rough && (rc->right != p->img.w || rc->bottom != p->img.h) &&
        pin_resample_fast(&p->img, p->mip, rc->right, rc->bottom, dst->px, dst->w, left, top, slice_w, slice_h))
        return true;
    SetViewportOrgEx(dst->dc, -left, -top, NULL);
    bool ok = paint_picture(p, dst->dc, rc);
    SetViewportOrgEx(dst->dc, 0, 0, NULL);
    GdiFlush();
    return ok;
}

/* Keep only the scaled, unmarked pixels while selecting text. */
static HDC selection_base(Pin *p, const RECT *rc, bool filtered)
{
    Img *cache = &p->scaled_cache;
    if (rc->right == p->img.w && rc->bottom == p->img.h) {
        if (cache->dc) img_destroy(cache);
        return p->img.dc;
    }
    if (!pin_text_has_sel(p->text)) return NULL;
    if (cache->w != rc->right || cache->h != rc->bottom) img_destroy(cache);
    if (!cache->dc || p->cache_rough != p->rough) {
        if (!cache->dc && !img_create(cache, rc->right, rc->bottom)) return NULL;
        if (!render_slice(p, rc, cache, 0, 0, rc->right, rc->bottom, filtered, false)) {
            img_destroy(cache);
            return NULL;
        }
        p->cache_rough = p->rough;
    }
    return cache->dc;
}

static bool compose_into(Pin *p, Img *dst, const RECT *rc, RECT part, bool frame, bool filtered, bool fast)
{
    int w = part.right - part.left, h = part.bottom - part.top;
    /* Intermediate wheel sizes are never reused. Composite selection on the
     * frame itself rather than allocating and copying a second full DIB. */
    HDC base = (fast || p->wheel.wait) ? NULL : selection_base(p, rc, filtered);
    bool copied;
    if (base) {
        copied = BitBlt(dst->dc, 0, 0, w, h, base, part.left, part.top, SRCCOPY);
        GdiFlush();
    } else {
        copied = render_slice(p, rc, dst, part.left, part.top, w, h, filtered, fast);
    }
    if (!copied)
        return false;
    if (pin_text_has_sel(p->text)) paint_selection(p, dst, part, rc);
    if (frame && !p->win11_border) {
        SetViewportOrgEx(dst->dc, -part.left, -part.top, NULL);
        paint_outline(p, dst->dc, rc);
        SetViewportOrgEx(dst->dc, 0, 0, NULL);
        GdiFlush();
    }
    RECT pill = rect_isect(p->label_rc, part);
    if (!rect_empty(&pill)) {
        paint_label(p, dst, part);
        GdiFlush();
    }
    if (frame && part.bottom == rc->bottom) {
        uint32_t *last = dst->px + (size_t)(h - 1) * (size_t)dst->w;
        for (int x = 0; x < w; x++) last[x] |= 0xFF000000u;
    }
    return true;
}

static bool compose(Pin *p, Img *out, const RECT *rc, RECT part, bool frame, bool filtered)
{
    Img tmp = {0};
    int w = part.right - part.left, h = part.bottom - part.top;
    if (!img_create(&tmp, w, h)) return false;
    if (!compose_into(p, &tmp, rc, part, frame, filtered, false)) {
        img_destroy(&tmp);
        return false;
    }
    *out = tmp;
    return true;
}

void pin_apply_alpha(Pin *p)
{
    LONG ex = GetWindowLongW(p->hwnd, GWL_EXSTYLE);
    bool was_layered = (ex & WS_EX_LAYERED) != 0;
    if (p->zoom_layer) {
        p->zoom_layer = false;
        ex &= ~WS_EX_LAYERED;
        SetWindowLongW(p->hwnd, GWL_EXSTYLE, ex);
        was_layered = false;
    }
    LONG want_through = p->click_through ? (WS_EX_TRANSPARENT | WS_EX_NOACTIVATE) : 0;
    bool need_layered = p->alpha < 100 || p->click_through;
    LONG next = (ex & ~(WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_LAYERED)) |
                (need_layered ? WS_EX_LAYERED : 0) | want_through;
    if (next != ex)
        SetWindowLongW(p->hwnd, GWL_EXSTYLE, next);
    if (need_layered) {
        SetLayeredWindowAttributes(p->hwnd, 0, (BYTE)(p->alpha * 255 / 100), LWA_ALPHA);
        if (!was_layered)
            InvalidateRect(p->hwnd, NULL, FALSE);
    } else if (was_layered) {
        RedrawWindow(p->hwnd, NULL, NULL, RDW_INVALIDATE | RDW_FRAME);
    }
}

/* When WS_EX_LAYERED turns off DWM non-client rendering, UxTheme gives a WS_CAPTION window a
 * region of its size at that moment and never grows it. A pin has no region of its own, so any
 * region found is that one: left in place, it hides all that a larger pin shows beyond it. */
void pin_clear_stale_rgn(Pin *p)
{
    RECT box;
    if (GetWindowRgnBox(p->hwnd, &box) != ERROR)
        SetWindowRgn(p->hwnd, NULL, !p->zoom_layer);
}

/* GDI and SetWindowPos are separate DWM transactions even with UPDATENOW.
 * During a zoom burst submit position, size and pixels in a single call. */
static bool show_zoom_layer(Pin *p, Img *next, int x, int y, int w, int h, bool frame)
{
    if (frame && p->win11_border) {
        /* The native DWM outline is absent on a bitmap-backed window. */
        RECT rc = {0, 0, w, h};
        HBRUSH edge = CreateSolidBrush(ui_cref(pin_border_rgb(p)));
        FrameRect(next->dc, &rc, edge);
        DeleteObject(edge);
        GdiFlush();
    }
    if (!p->zoom_layer) {
        LONG ex = GetWindowLongW(p->hwnd, GWL_EXSTYLE);
        /* SetLayeredWindowAttributes and UpdateLayeredWindow require a
         * style reset when switching between their two surface types. */
        if (ex & WS_EX_LAYERED) SetWindowLongW(p->hwnd, GWL_EXSTYLE, ex & ~WS_EX_LAYERED);
        SetWindowLongW(p->hwnd, GWL_EXSTYLE, ex | WS_EX_LAYERED);
        p->zoom_layer = true;
    }
    pin_clear_stale_rgn(p);
    POINT at = {x, y}, origin = {0};
    SIZE size = {w, h};
    BLENDFUNCTION blend = {AC_SRC_OVER, 0, (BYTE)(p->alpha * 255 / 100), 0};
    if (!UpdateLayeredWindow(p->hwnd, NULL, &at, &size, next->dc, &origin, 0, &blend, ULW_ALPHA))
        return false;
    ValidateRect(p->hwnd, NULL);
    return true;
}

static bool ensure_zoom_buf(Pin *p, int w, int h)
{
    if (p->zoom_buf.dc && p->zoom_buf.w >= w && p->zoom_buf.h >= h)
        return true;
    int bw = MINI(16000, MAXI(w, (int)((int64_t)w * 5 / 4)));
    int bh = MINI(16000, MAXI(h, (int)((int64_t)h * 5 / 4)));
    if ((int64_t)bw * bh > 4096LL * 4096LL) {
        bw = w;
        bh = h;
    }
    img_destroy(&p->zoom_buf);
    return img_create(&p->zoom_buf, bw, bh);
}

void pin_resize(Pin *p, int x, int y, int w, int h, bool frame)
{
    RECT rc = {0, 0, w, h};
    if (ensure_zoom_buf(p, w, h) &&
        compose_into(p, &p->zoom_buf, &rc, rc, frame, false, true) &&
        show_zoom_layer(p, &p->zoom_buf, x, y, w, h, frame))
        return;

    Img next = {0};
    bool filtered = !p->rough && pin_scale_filtered(&p->img, w, h);
    if (!compose(p, &next, &rc, rc, frame, filtered) || !show_zoom_layer(p, &next, x, y, w, h, frame)) {
        if (p->zoom_layer) pin_apply_alpha(p);
        p->resize_frame = &next;
        SetWindowPos(p->hwnd, NULL, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
        RedrawWindow(p->hwnd, NULL, NULL, RDW_INVALIDATE | RDW_NOERASE | RDW_UPDATENOW);
        p->resize_frame = NULL;
    }
    img_destroy(&next);
}

void pin_apply_resize_now(Pin *p, int x, int y, int w, int h, bool frame)
{
    RECT rc = {0, 0, w, h};
    Img next = {0};
    bool filtered = pin_scale_filtered(&p->img, w, h);
    if (compose(p, &next, &rc, rc, frame, filtered))
        p->resize_frame = &next;
    SetWindowPos(p->hwnd, NULL, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
    RedrawWindow(p->hwnd, NULL, NULL, RDW_INVALIDATE | RDW_FRAME | RDW_NOERASE | RDW_UPDATENOW);
    p->resize_frame = NULL;
    img_destroy(&next);
}

/* Back to native chrome and dirty-rectangle GDI paints at a stable size.
 * Prepare the final pixels before releasing the transient layer. */
void pin_finish_resize(Pin *p, bool frame)
{
    img_destroy(&p->zoom_buf);
    if (!p->zoom_layer && !p->rough) return;
    p->rough = false;
    RECT rc;
    GetClientRect(p->hwnd, &rc);
    Img next = {0};
    bool filtered = pin_scale_filtered(&p->img, rc.right, rc.bottom);
    if (compose(p, &next, &rc, rc, frame, filtered)) p->resize_frame = &next;
    if (p->zoom_layer) {
        pin_clear_stale_rgn(p);
        pin_apply_alpha(p);
    }
    RedrawWindow(p->hwnd, NULL, NULL, RDW_INVALIDATE | RDW_FRAME | RDW_NOERASE | RDW_UPDATENOW);
    p->resize_frame = NULL;
    img_destroy(&next);
}

void pin_paint(Pin *p, bool frame)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(p->hwnd, &ps);
    RECT rc;
    GetClientRect(p->hwnd, &rc);
    bool filtered = !p->rough && pin_scale_filtered(&p->img, rc.right, rc.bottom);
    bool fast_down = !p->rough && !filtered && (rc.right != p->img.w || rc.bottom != p->img.h) &&
                     (int64_t)rc.right * rc.bottom <= 4096LL * 4096LL;
    bool composite = filtered || fast_down || pin_text_has_sel(p->text) || !rect_empty(&p->label_rc);
    const Img *next = p->resize_frame;
    Img tmp = {0};
    bool shown = false;
    if (next && next->w == rc.right && next->h == rc.bottom) {
        shown = BitBlt(dc, 0, 0, rc.right, rc.bottom, next->dc, 0, 0, SRCCOPY);
    } else if (composite && compose(p, &tmp, &rc, ps.rcPaint, frame, filtered)) {
        shown = BitBlt(dc, ps.rcPaint.left, ps.rcPaint.top, tmp.w, tmp.h, tmp.dc, 0, 0, SRCCOPY);
        img_destroy(&tmp);
    }
    if (!shown) {
        paint_picture(p, dc, &rc);
        if (frame) paint_outline(p, dc, &rc);
    }
    EndPaint(p->hwnd, &ps);
}
