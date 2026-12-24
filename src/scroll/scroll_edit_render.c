/* Long screenshot editor rendering: theme/SDF chrome, annotation slice rasterization,
 * header toolbar layout/hit-testing/painting, and viewport composition. */
#include "scroll/scroll_edit_internal.h"
#include "core/lang.h"
#include "overlay/ov_text.h"

static const int kToolIcons[SE_TOOL_COUNT] = {
    IC_RECT, IC_ELLIPSE, IC_LINE, IC_ARROW, IC_PEN, IC_MARKER, IC_MOSAIC, IC_TEXT, IC_NUMBER, IC_MOSAIC
};

SeTheme se_theme(void)
{
    if (ui_pal == kPalDark) {
        return (SeTheme){
            .rail = 0x0F172Au, .paper = 0x0B1120u, .card = 0x1E293Bu, .line = 0x334155u,
            .hover = 0x334155u, .down = 0x475569u, .pill_bg = 0x334155u,
            .ink = 0xF8FAFCu, .muted = 0x94A3B8u, .disabled = 0x475569u,
            .accent = 0x2563EBu, .accent_hover = 0x3B82F6u, .accent_down = 0x1D4ED8u,
            .ok = 0x16A34Au, .ok_hover = 0x22C55Eu, .ok_down = 0x15803Du,
            .sel_bg = 0x1E3A8Au, .sel_fg = 0x93C5FDu, .on_accent = 0xFFFFFFu,
        };
    }
    return (SeTheme){
        .rail = 0xF1F5F9u, .paper = 0xE2E8F0u, .card = 0xFFFFFFu, .line = 0xCBD5E1u,
        .hover = 0xF1F5F9u, .down = 0xE2E8F0u, .pill_bg = 0xF1F5F9u,
        .ink = 0x0F172Au, .muted = 0x64748Bu, .disabled = 0x94A3B8u,
        .accent = 0x2563EBu, .accent_hover = 0x1D4ED8u, .accent_down = 0x1E40AFu,
        .ok = 0x16A34Au, .ok_hover = 0x15803Du, .ok_down = 0x166534u,
        .sel_bg = 0xDBEAFEu, .sel_fg = 0x2563EBu, .on_accent = 0xFFFFFFu,
    };
}

static uint32_t contrast_ink(uint32_t bg)
{
    int r = (bg >> 16) & 255, g = (bg >> 8) & 255, b = bg & 255;
    return (r * 299 + g * 587 + b * 114) > 150000 ? 0x000000u : 0xFFFFFFu;
}

static HFONT ensure_se_ui_font(void)
{
    int sz = se_px(12);
    if (!SE.ui_font || SE.ui_font_px != sz || SE.ui_font_gen != g_ui_font_gen) {
        if (SE.ui_font)
            DeleteObject(SE.ui_font);
        SE.ui_font = CreateFontW(-sz, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                 CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, ui_font_face());
        SE.ui_font_px = sz;
        SE.ui_font_gen = g_ui_font_gen;
    }
    return SE.ui_font ? SE.ui_font : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
}

static HFONT ensure_se_mono_font(void)
{
    int sz = se_px(11);
    if (!SE.mono_font || SE.mono_font_px != sz) {
        if (SE.mono_font)
            DeleteObject(SE.mono_font);
        SE.mono_font = CreateFontW(-sz, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                   CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
        SE.mono_font_px = sz;
    }
    return SE.mono_font ? SE.mono_font : ensure_se_ui_font();
}

/* ---- annotation rendering ---------------------------------------------------------------- */

static void draw_one_anno(const Surf *dst, const Surf *orig_s, HDC dc, const SeAnno *a)
{
    int ox = dst->ox, oy = dst->oy;
    switch (a->tool) {
    case SE_T_RECT: {
        RECT r = rect_corners(a->a, a->b);
        d_frame(dst, r, kStroke[a->size_idx], a->color);
        break;
    }
    case SE_T_ELLIPSE: {
        RECT r = rect_corners(a->a, a->b);
        float w = (float)kStroke[a->size_idx], hw = w * 0.5f;
        float rx = (float)(r.right - r.left) * 0.5f - hw;
        float ry = (float)(r.bottom - r.top) * 0.5f - hw;
        if (rx > 0.f && ry > 0.f)
            d_ellipse(dst, (float)(r.left + r.right) * 0.5f, (float)(r.top + r.bottom) * 0.5f,
                      rx, ry, w, a->color, 255);
        else
            d_frame(dst, r, kStroke[a->size_idx], a->color);
        break;
    }
    case SE_T_LINE:
        d_line(dst, (float)a->a.x + 0.5f, (float)a->a.y + 0.5f, (float)a->b.x + 0.5f, (float)a->b.y + 0.5f,
               (float)kStroke[a->size_idx], a->color, 255);
        break;
    case SE_T_ARROW:
        d_arrow(dst, (float)a->a.x + 0.5f, (float)a->a.y + 0.5f, (float)a->b.x + 0.5f, (float)a->b.y + 0.5f,
                (float)kStroke[a->size_idx], a->color);
        break;
    case SE_T_PEN:
    case SE_T_MARKER: {
        bool marker = a->tool == SE_T_MARKER;
        float w = (float)(marker ? kMarker[a->size_idx] : kStroke[a->size_idx]);
        int alpha = marker ? 110 : 255;
        if (a->npts <= 1) {
            if (a->npts == 1)
                d_disc(dst, (float)a->pts[0].x + 0.5f, (float)a->pts[0].y + 0.5f, w * 0.5f, a->color, alpha);
            break;
        }
        float *xy = mem_alloc((size_t)a->npts * 2 * sizeof(float));
        if (xy) {
            for (int i = 0; i < a->npts; i++) {
                xy[i * 2] = (float)a->pts[i].x + 0.5f;
                xy[i * 2 + 1] = (float)a->pts[i].y + 0.5f;
            }
            d_polyline(dst, xy, a->npts, w, a->color, alpha, marker);
            mem_free(xy);
        }
        break;
    }
    case SE_T_MOSAIC_BRUSH:
        d_mosaic_brush(dst, orig_s, a->pts, a->npts, kBlock[a->size_idx] * 2);
        break;
    case SE_T_MOSAIC: {
        RECT r = rect_corners(a->a, a->b);
        d_mosaic(dst, orig_s, r, kBlock[a->size_idx]);
        if (SE.drawing && a == &SE.live) {
            int thick = MAXI(1, (int)lroundf(1.5f / (SE.zoom > 0.f ? SE.zoom : 1.f)));
            d_frame(dst, r, thick, 0x2563EBu);
        }
        break;
    }
    case SE_T_NUMBER: {
        int rad = kNumber[a->size_idx];
        d_disc(dst, (float)a->a.x + 0.5f, (float)a->a.y + 0.5f, (float)rad, a->color, 255);
        if (dc) {
            WCHAR num[16];
            wsprintfW(num, L"%d", a->num);
            RECT tr = {a->a.x - ox - rad, a->a.y - oy - rad, a->a.x - ox + rad + 1, a->a.y - oy + rad + 1};
            ov_text_draw_centered(dc, num, -1, tr, MAXI(8, rad * 13 / 10), TEXT_BOLD, ui_font_face(),
                                  contrast_ink(a->color));
        }
        break;
    }
    case SE_T_TEXT:
        if (dc && a->text && a->ntext > 0) {
            int fsz = kFont[a->size_idx];
            ov_text_draw(dc, a->text, a->ntext, (POINT){a->a.x - ox, a->a.y - oy},
                         ov_text_pack(fsz, 0, SE.anno_font_id), a->color);
        }
        break;
    }
}

void se_render_slice(const Img *target, int ix0, int iy0, int sw, int sh)
{
    for (int y = 0; y < sh; y++)
        memcpy(target->px + (size_t)y * target->w, SE.orig + (size_t)(iy0 + y) * SE.w + ix0, (size_t)sw * 4);
    Surf dst = {target->px, target->w, ix0, iy0, {ix0, iy0, ix0 + sw, iy0 + sh}};
    Surf orig_s = {SE.orig, SE.w, 0, 0, {0, 0, SE.w, SE.h}};
    for (int i = 0; i < SE.nann; i++)
        draw_one_anno(&dst, &orig_s, target->dc, &SE.ann[i]);
    if (SE.drawing)
        draw_one_anno(&dst, &orig_s, target->dc, &SE.live);
    GdiFlush();
}

/* ---- header toolbar & property bar ------------------------------------------------------- */

void se_layout_header(void)
{
    RECT cr = {0};
    if (SE.hwnd)
        GetClientRect(SE.hwnd, &cr);
    int w = MAXI(se_px(640), (int)cr.right);
    SE.tb_h = se_px(46);
    SE.pb_h = se_px(38);
    SE.header_h = SE.tb_h + SE.pb_h;
    SE.nitems = 0;

    int margin = se_px(12), pad = se_px(6), bs = se_px(30), step = se_px(32), sep_w = se_px(10);
    int y1 = (SE.tb_h - bs) / 2;

    /* Row 1 left card: annotation tools + undo/redo */
    int lx = margin + pad;
    int l_start = margin;
    for (int i = 0; i < SE_TOOL_COUNT; i++) {
        SE.items[SE.nitems++] = (SeItem){i, {lx, y1, lx + bs, y1 + bs}};
        lx += step;
    }
    lx += sep_w - (step - bs);
    SE.items[SE.nitems++] = (SeItem){SE_B_UNDO, {lx, y1, lx + bs, y1 + bs}};
    lx += step;
    SE.items[SE.nitems++] = (SeItem){SE_B_REDO, {lx, y1, lx + bs, y1 + bs}};
    lx += bs + pad;
    SE.card_left = (RECT){l_start, y1 - se_px(4), lx, y1 + bs + se_px(4)};

    /* Row 1 right card: Pin, Save, Cancel | primary Copy OK; for a pin: Copy, Save, Cancel | Done */
    int ok_w = se_px(42);
    int r_w = pad * 2 + step * 3 + (sep_w - (step - bs)) + ok_w;
    int rx0 = MAXI(SE.card_left.right + se_px(12), w - margin - r_w);
    SE.card_right = (RECT){rx0, y1 - se_px(4), rx0 + r_w, y1 + bs + se_px(4)};
    int rx = rx0 + pad;
    SE.items[SE.nitems++] = (SeItem){SE.given ? SE_B_COPY : SE_B_PIN, {rx, y1, rx + bs, y1 + bs}};
    rx += step;
    SE.items[SE.nitems++] = (SeItem){SE_B_SAVE, {rx, y1, rx + bs, y1 + bs}};
    rx += step;
    SE.items[SE.nitems++] = (SeItem){SE_B_CLOSE, {rx, y1, rx + bs, y1 + bs}};
    rx += bs + sep_w;
    SE.items[SE.nitems++] = (SeItem){SE_B_OK, {rx, y1, rx + ok_w, y1 + bs}};

    /* Row 2 left style card: 3 sizes + 8 circular color dots */
    int ph = se_px(26);
    int y2 = SE.tb_h + (SE.pb_h - ph) / 2;
    int sx = margin + pad;
    for (int i = 0; i < 3; i++) {
        int sw = i == 1 ? se_px(30) : se_px(24);
        SE.items[SE.nitems++] = (SeItem){SE_B_SIZE0 + i, {sx, y2, sx + sw, y2 + ph}};
        sx += sw + se_px(2);
    }
    sx += sep_w - se_px(2);
    int cw = se_px(24);
    for (int i = 0; i < 8; i++) {
        SE.items[SE.nitems++] = (SeItem){SE_B_COLOR0 + i, {sx, y2, sx + cw, y2 + ph}};
        sx += cw + se_px(2);
    }
    SE.card_style = (RECT){margin, y2 - se_px(3), sx - se_px(2) + pad, y2 + ph + se_px(3)};

    /* Row 2 right zoom + dimensions pill */
    WCHAR ztxt[64];
    wsprintfW(ztxt, L"%d%% \x00B7 %d \x00D7 %d", (int)lroundf(SE.zoom * 100.f), SE.w, SE.h);
    int zw = se_px(136);
    HDC dc = GetDC(NULL);
    if (dc) {
        HGDIOBJ old = SelectObject(dc, ensure_se_mono_font());
        SIZE sz = {0};
        if (GetTextExtentPoint32W(dc, ztxt, lstrlenW(ztxt), &sz))
            zw = MAXI(se_px(116), (int)sz.cx + se_px(24));
        SelectObject(dc, old);
        ReleaseDC(NULL, dc);
    }
    int zr = w - margin;
    int zl = MAXI(SE.card_style.right + se_px(12), zr - zw);
    SE.zoom_rc = (RECT){zl, y2 - se_px(2), zr, y2 + ph + se_px(2)};
}

int se_hit_header(POINT pt)
{
    for (int i = 0; i < SE.nitems; i++)
        if (PtInRect(&SE.items[i].rc, pt))
            return SE.items[i].id;
    if (PtInRect(&SE.zoom_rc, pt))
        return SE_B_ZOOM;
    return -1;
}

static const WCHAR *header_status_text(void)
{
    int id = SE.hover;
    if (id == SE_T_MOSAIC_BRUSH) return T(MOSAIC_BRUSH_LABEL);
    if (id >= 0 && id < SE_TOOL_COUNT)
        return g_tr[S_TIP_TOOL1 + id];
    switch (id) {
    case SE_B_UNDO: return T(TIP_UNDO);
    case SE_B_REDO: return T(TIP_REDO);
    case SE_B_PIN: return T(TIP_PIN);
    case SE_B_COPY: return T(SC_COPY); /* TIP_COPY names Enter, which does not copy here */
    case SE_B_SAVE: return T(TIP_SAVE);
    case SE_B_CLOSE: return T(TIP_QUIT);
    case SE_B_OK: return SE.given ? T(PIN_EDIT_DONE) : T(TIP_COPY);
    default: return SE.given ? T(PIN_EDIT_HINT) : T(LONG_EDIT_HINT);
    }
}

void se_paint_header(HWND h)
{
    PAINTSTRUCT ps;
    HDC win = BeginPaint(h, &ps);
    RECT cr = {0};
    GetClientRect(h, &cr);
    int w = MAXI(1, (int)cr.right), hh = SE.header_h;
    if (SE.hdr_buf.w != w || SE.hdr_buf.h != hh) {
        img_destroy(&SE.hdr_buf);
        img_create(&SE.hdr_buf, w, hh);
    }
    if (!SE.hdr_buf.px) {
        EndPaint(h, &ps);
        return;
    }
    se_layout_header();
    SeTheme th = se_theme();
    Surf s = surf_img(&SE.hdr_buf, 0, 0);
    d_fill(&s, (RECT){0, 0, w, hh}, th.rail);
    d_fill(&s, (RECT){0, hh - 1, w, hh}, th.line);

    float card_rad = (float)se_px(10), btn_rad = (float)se_px(7);
    ui_round_box(&s, SE.card_left, card_rad, 1.f, th.card, th.line);
    ui_round_box(&s, SE.card_right, card_rad, 1.f, th.card, th.line);
    ui_round_box(&s, SE.card_style, card_rad, 1.f, th.card, th.line);
    ui_round_box(&s, SE.zoom_rc, btn_rad, 1.f, SE.hover == SE_B_ZOOM ? th.hover : th.card,
                 SE.hover == SE_B_ZOOM ? th.accent : th.line);

    int isz = se_px(17);
    for (int i = 0; i < SE.nitems; i++) {
        int id = SE.items[i].id;
        RECT r = SE.items[i].rc;
        if (id >= 0 && id < SE_TOOL_COUNT) {
            bool act = SE.tool == id, hov = SE.hover == id, dn = SE.down == id && hov;
            if (act || hov) {
                uint32_t c = act ? th.sel_bg : dn ? th.down : th.hover;
                ui_round_box(&s, r, btn_rad, 0.f, c, c);
            }
            float pad = (float)(r.right - r.left - isz) * 0.5f;
            d_icon(&s, kToolIcons[id], (float)r.left + pad, (float)r.top + pad, (float)isz,
                   act ? th.sel_fg : th.ink);
            if (id == SE_T_MOSAIC_BRUSH)
                d_icon(&s, IC_PEN, r.left + pad + isz * .4f, r.top + pad + isz * .4f,
                       isz * .8f, act ? th.sel_fg : th.ink);
        } else if (id >= SE_B_BASE && id <= SE_B_OK) {
            if (id == SE_B_UNDO || id == SE_B_OK)
                d_fill(&s, (RECT){r.left - se_px(5), r.top + se_px(6), r.left - se_px(4), r.bottom - se_px(6)},
                       th.line);
            bool dis = (id == SE_B_UNDO && SE.nann == 0) || (id == SE_B_REDO && SE.nann >= SE.n_all);
            bool hov = !dis && SE.hover == id, dn = hov && SE.down == id;
            if (id == SE_B_OK) {
                uint32_t c = dn ? th.ok_down : hov ? th.ok_hover : th.ok;
                ui_round_box(&s, r, btn_rad, 0.f, c, c);
            } else if (hov) {
                uint32_t c = dn ? th.down : th.hover;
                ui_round_box(&s, r, btn_rad, 0.f, c, c);
            }
            int ic = id == SE_B_UNDO ? IC_UNDO : id == SE_B_REDO ? IC_REDO : id == SE_B_PIN ? IC_PIN
                     : id == SE_B_SAVE ? IC_SAVE : id == SE_B_CLOSE ? IC_CLOSE
                     : id == SE_B_OK && SE.given ? IC_CHECK : IC_OK;
            uint32_t fg = dis ? th.disabled : id == SE_B_OK ? th.on_accent : th.ink;
            float ix = (float)(r.left + r.right - isz) * 0.5f;
            float iy = (float)(r.top + r.bottom - isz) * 0.5f;
            d_icon(&s, ic, ix, iy, (float)isz, fg);
        } else if (id >= SE_B_SIZE0 && id <= SE_B_SIZE2) {
            int si = id - SE_B_SIZE0;
            bool act = SE.size_idx == si, hov = SE.hover == id, dn = hov && SE.down == id;
            if (act || hov) {
                uint32_t c = act ? th.sel_bg : dn ? th.down : th.hover;
                ui_round_box(&s, r, (float)se_px(6), 0.f, c, c);
            }
            float cx = (float)(r.left + r.right) * 0.5f, cy = (float)(r.top + r.bottom) * 0.5f;
            float rad = (float)se_px(si == 0 ? 2.6f : si == 1 ? 4.6f : 6.8f);
            d_disc(&s, cx, cy, rad, act ? th.sel_fg : th.ink, 255);
        } else if (id >= SE_B_COLOR0 && id < SE_B_COLOR0 + 8) {
            int ci = id - SE_B_COLOR0;
            if (ci == 0)
                d_fill(&s, (RECT){r.left - se_px(5), r.top + se_px(4), r.left - se_px(4), r.bottom - se_px(4)},
                       th.line);
            float cx = (float)(r.left + r.right) * 0.5f, cy = (float)(r.top + r.bottom) * 0.5f;
            float cr_rad = (float)se_px(7.5f);
            if (SE.color_idx == ci) {
                d_disc(&s, cx, cy, cr_rad + (float)se_px(3.2f), th.accent, 255);
                d_disc(&s, cx, cy, cr_rad + (float)se_px(1.5f), th.card, 255);
            } else {
                d_disc(&s, cx, cy, cr_rad + 1.0f, th.line, 255);
            }
            d_disc(&s, cx, cy, cr_rad, kColors[ci], 255);
        }
    }

    HFONT f = ensure_se_ui_font();
    HGDIOBJ old = SelectObject(SE.hdr_buf.dc, f);
    SetBkMode(SE.hdr_buf.dc, TRANSPARENT);
    const WCHAR *hint = header_status_text();
    int h_left = SE.card_style.right + se_px(14), h_right = SE.zoom_rc.left - se_px(14);
    if (h_right - h_left >= se_px(80)) {
        RECT hr = {h_left, SE.tb_h, h_right, SE.header_h};
        SetTextColor(SE.hdr_buf.dc, se_cref(SE.hover >= 0 ? th.ink : th.muted));
        DrawTextW(SE.hdr_buf.dc, hint, -1, &hr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    }
    WCHAR ztxt[64];
    wsprintfW(ztxt, L"%d%% \x00B7 %d \x00D7 %d", (int)lroundf(SE.zoom * 100.f), SE.w, SE.h);
    SelectObject(SE.hdr_buf.dc, ensure_se_mono_font());
    SetTextColor(SE.hdr_buf.dc, se_cref(SE.hover == SE_B_ZOOM ? th.sel_fg : th.muted));
    DrawTextW(SE.hdr_buf.dc, ztxt, -1, &SE.zoom_rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(SE.hdr_buf.dc, old);
    GdiFlush();

    BitBlt(win, 0, 0, w, hh, SE.hdr_buf.dc, 0, 0, SRCCOPY);
    EndPaint(h, &ps);
}

/* ---- viewport painting ------------------------------------------------------------------- */

void se_paint_view(HWND h)
{
    PAINTSTRUCT ps;
    HDC win = BeginPaint(h, &ps);
    int vw, vh, dw, dh, ox, oy;
    se_view_metrics(&vw, &vh, &dw, &dh, &ox, &oy);
    if (SE.vp_buf.w != vw || SE.vp_buf.h != vh) {
        img_destroy(&SE.vp_buf);
        img_create(&SE.vp_buf, vw, vh);
    }
    if (!SE.vp_buf.px) {
        EndPaint(h, &ps);
        return;
    }
    SeTheme th = se_theme();
    Surf vp = surf_img(&SE.vp_buf, 0, 0);
    d_fill(&vp, (RECT){0, 0, vw, vh}, th.paper);
    for (int sh = 3; sh >= 1; sh--) {
        int off = se_px((float)(sh * 2));
        RECT sr = {ox + 1 - sh, oy + off, ox + dw + off, oy + dh + off + sh};
        d_fill_alpha(&vp, sr, 0x000000u, se_is_dark_pal() ? (28 - sh * 6) : (16 - sh * 3));
    }

    int vis_l = MAXI(0, ox), vis_t = MAXI(0, oy);
    int vis_r = MINI(vw, ox + dw), vis_b = MINI(vh, oy + dh);
    if (vis_r > vis_l && vis_b > vis_t && SE.orig) {
        int ix0 = CLAMPI(se_floor(((float)vis_l - (float)ox) / SE.zoom), 0, SE.w - 1);
        int iy0 = CLAMPI(se_floor(((float)vis_t - (float)oy) / SE.zoom), 0, SE.h - 1);
        int ix1 = CLAMPI(se_ceil(((float)vis_r - (float)ox) / SE.zoom), ix0 + 1, SE.w);
        int iy1 = CLAMPI(se_ceil(((float)vis_b - (float)oy) / SE.zoom), iy0 + 1, SE.h);
        int sw = ix1 - ix0, sh = iy1 - iy0;
        if (SE.slice.w != sw || SE.slice.h != sh) {
            img_destroy(&SE.slice);
            img_create(&SE.slice, sw, sh);
        }
        if (SE.slice.px) {
            se_render_slice(&SE.slice, ix0, iy0, sw, sh);
            int dx0 = ox + (int)lroundf((float)ix0 * SE.zoom);
            int dy0 = oy + (int)lroundf((float)iy0 * SE.zoom);
            int dx1 = ox + (int)lroundf((float)ix1 * SE.zoom);
            int dy1 = oy + (int)lroundf((float)iy1 * SE.zoom);
            if (se_absf(SE.zoom - 1.0f) < 0.001f) {
                BitBlt(SE.vp_buf.dc, dx0, dy0, sw, sh, SE.slice.dc, 0, 0, SRCCOPY);
            } else {
                SetStretchBltMode(SE.vp_buf.dc, HALFTONE);
                SetBrushOrgEx(SE.vp_buf.dc, 0, 0, NULL);
                StretchBlt(SE.vp_buf.dc, dx0, dy0, MAXI(1, dx1 - dx0), MAXI(1, dy1 - dy0),
                           SE.slice.dc, 0, 0, sw, sh, SRCCOPY);
            }
            GdiFlush();
        }
    }
    d_frame(&vp, (RECT){ox - 1, oy - 1, ox + dw + 1, oy + dh + 1}, 1, SE.drawing ? th.accent : th.line);
    BitBlt(win, 0, 0, vw, vh, SE.vp_buf.dc, 0, 0, SRCCOPY);
    EndPaint(h, &ps);
}
