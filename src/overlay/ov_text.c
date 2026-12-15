/* 2x supersampled grayscale text engine for screenshot annotations.
 *
 * Rendering at 2x height into a scratch DIB and downsampling 2x2 with a mild
 * perceptual gamma LUT avoids Microsoft YaHei's PPEM <= 21 thin-hinting
 * distortion under GDI ANTIALIASED_QUALITY while avoiding ClearType's RGB
 * subpixel color fringes in exported PNGs. Metrics (ov_text_box,
 * ov_text_index_at, ov_text_sel_paint) measure the same 2x font and halve with
 * (v + 1) >> 1 so caret placement and highlight bars stay pixel-locked. */
#include "overlay/ov_text.h"
#include "core/lang.h"
#include "ui/font_list.h"

enum {
    OT_FONT_SLOTS = 32,
    OT_MEMO_SLOTS = 16,
    OT_STRIP_W = 2048, /* max 1x tile width (2x scratch <= 4096 px) */
    OT_STRIP_H = 128,  /* max 1x strip height (2x scratch <= 256 px) */
};

/* Precomputed perceptual contrast curve: round((i / 255)^0.85 * 255).
 * Restores DirectWrite-like stroke weight for 2x grayscale CJK without bloating
 * white-on-dark glyphs or pulling in powf from CRT. */
static const uint8_t kGammaLut[256] = {
      0,   2,   4,   6,   7,   9,  11,  12,  13,  15,  16,  18,  19,  20,  22,  23,
     24,  26,  27,  28,  29,  31,  32,  33,  34,  35,  37,  38,  39,  40,  41,  43,
     44,  45,  46,  47,  48,  49,  51,  52,  53,  54,  55,  56,  57,  58,  59,  61,
     62,  63,  64,  65,  66,  67,  68,  69,  70,  71,  72,  73,  75,  76,  77,  78,
     79,  80,  81,  82,  83,  84,  85,  86,  87,  88,  89,  90,  91,  92,  93,  94,
     95,  96,  97,  98,  99, 100, 101, 102, 103, 104, 105, 106, 107, 108, 109, 110,
    111, 112, 113, 114, 115, 116, 117, 118, 119, 120, 121, 122, 123, 124, 125, 126,
    127, 128, 129, 130, 131, 132, 132, 133, 134, 135, 136, 137, 138, 139, 140, 141,
    142, 143, 144, 145, 146, 147, 148, 149, 149, 150, 151, 152, 153, 154, 155, 156,
    157, 158, 159, 160, 161, 162, 162, 163, 164, 165, 166, 167, 168, 169, 170, 171,
    172, 172, 173, 174, 175, 176, 177, 178, 179, 180, 181, 182, 182, 183, 184, 185,
    186, 187, 188, 189, 190, 191, 191, 192, 193, 194, 195, 196, 197, 198, 199, 199,
    200, 201, 202, 203, 204, 205, 206, 207, 207, 208, 209, 210, 211, 212, 213, 214,
    214, 215, 216, 217, 218, 219, 220, 221, 221, 222, 223, 224, 225, 226, 227, 228,
    228, 229, 230, 231, 232, 233, 234, 234, 235, 236, 237, 238, 239, 240, 240, 241,
    242, 243, 244, 245, 246, 246, 247, 248, 249, 250, 251, 252, 252, 253, 254, 255,
};

typedef struct {
    int px;
    int sf;
    uint32_t ui_gen;
    uint32_t used;
    HFONT font;
    bool follows_ui;
} FontSlot;

typedef struct {
    FontSlot slots[OT_FONT_SLOTS];
    uint32_t tick;
} FontCache;

typedef struct {
    WCHAR *copy;
    int len;
    int px_packed;
    uint32_t ui_gen;
    int w;
    int lines;
    int last;
    int tmh;
} BoxMemo;

static FontCache g_cache_1x;
static FontCache g_cache_2x;
static BoxMemo g_memo[OT_MEMO_SLOTS];
static int g_memo_next;
static Img g_scratch;
static HDC g_fallback_mdc;

static inline uint16_t sf_font_id(int sf)
{
    return (uint16_t)(((unsigned)sf >> 3) & (unsigned)TEXT_FONT_MASK);
}

static inline int packed_px(int px_packed)
{
    int px = (int)((uint32_t)px_packed & (uint32_t)TEXT_PX_MASK);
    return px > 0 ? px : 1;
}

static inline int packed_sf(int px_packed)
{
    return (int)((uint32_t)px_packed >> TEXT_STYLE_SHIFT);
}

static inline int floor_div2(int v)
{
    return (v - (v & 1)) / 2;
}

static inline COLORREF cref_rgb(uint32_t c)
{
    return RGB((c >> 16) & 255u, (c >> 8) & 255u, c & 255u);
}

static HDC ensure_mdc(HDC mdc)
{
    if (mdc)
        return mdc;
    if (!g_fallback_mdc)
        g_fallback_mdc = CreateCompatibleDC(NULL);
    return g_fallback_mdc;
}

static HFONT create_font_raw(int height_px, int style, const WCHAR *face)
{
    if (height_px < 1)
        height_px = 1;
    if (!face || !face[0])
        face = ui_font_face();
    if (!face || !face[0])
        face = L"Segoe UI";
    return CreateFontW(-height_px, 0, 0, 0,
                       (style & TEXT_BOLD) ? FW_BOLD : FW_NORMAL,
                       (style & TEXT_ITALIC) ? 1 : 0,
                       (style & TEXT_UNDERLINE) ? 1 : 0,
                       0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       ANTIALIASED_QUALITY, DEFAULT_PITCH, face);
}

static HFONT cache_get(FontCache *c, int px, int style_and_font, int scale)
{
    if (px < 1)
        px = 1;
    int sf = style_and_font & 0xFFFF;
    uint16_t fid = sf_font_id(sf);
    uint32_t gen = g_ui_font_gen;

    int free_i = -1;
    int lru_i = 0;
    uint32_t lru_used = 0xFFFFFFFFu;

    for (int i = 0; i < OT_FONT_SLOTS; i++) {
        FontSlot *s = &c->slots[i];
        if (!s->font) {
            if (free_i < 0)
                free_i = i;
            continue;
        }
        if (s->px == px && s->sf == sf && (!s->follows_ui || s->ui_gen == gen)) {
            s->used = ++c->tick;
            return s->font;
        }
        if (s->used < lru_used) {
            lru_used = s->used;
            lru_i = i;
        }
    }

    int idx = free_i >= 0 ? free_i : lru_i;
    FontSlot *dst = &c->slots[idx];
    if (dst->font) {
        DeleteObject(dst->font);
        dst->font = NULL;
    }

    const WCHAR *face = annot_font_resolve(fid);
    const WCHAR *def = ui_font_face();
    HFONT f = create_font_raw(px * scale, sf & TEXT_STYLE_MASK, face);
    if (!f)
        return NULL;
    dst->px = px;
    dst->sf = sf;
    dst->ui_gen = gen;
    dst->follows_ui = (fid == 0 || face == def);
    dst->used = ++c->tick;
    dst->font = f;
    return f;
}

HFONT ov_text_get_font(int px, int style_and_font)
{
    return cache_get(&g_cache_1x, px, style_and_font, 1);
}

HFONT ov_text_get_font_2x(int px, int style_and_font)
{
    return cache_get(&g_cache_2x, px, style_and_font, 2);
}

static void cache_free(FontCache *c)
{
    for (int i = 0; i < OT_FONT_SLOTS; i++) {
        if (c->slots[i].font)
            DeleteObject(c->slots[i].font);
    }
    memset(c, 0, sizeof *c);
}

void ov_text_free(void)
{
    cache_free(&g_cache_1x);
    cache_free(&g_cache_2x);
    for (int i = 0; i < OT_MEMO_SLOTS; i++) {
        mem_free(g_memo[i].copy);
        memset(&g_memo[i], 0, sizeof g_memo[i]);
    }
    g_memo_next = 0;
    img_destroy(&g_scratch);
    if (g_fallback_mdc) {
        DeleteDC(g_fallback_mdc);
        g_fallback_mdc = NULL;
    }
}

/* ---- 2x-consistent metrics ------------------------------------------------------------- */

static int line_height_for(HDC dc, HFONT f2, int px, bool *out_fail)
{
    TEXTMETRICW tm2 = {0};
    if (!f2 || !GetTextMetricsW(dc, &tm2) || tm2.tmHeight <= 0) {
        if (out_fail)
            *out_fail = true;
        return MAXI(1, px);
    }
    return MAXI(1, (tm2.tmHeight + 1) >> 1);
}

RECT ov_text_box(HDC mdc, const WCHAR *t, int n, POINT pos, int px_packed, POINT *caret, int *line_h)
{
    int px = packed_px(px_packed);
    int sf = packed_sf(px_packed);
    uint32_t gen = g_ui_font_gen;

    int widest = 0, lines = 0, last = 0, tmh = MAXI(1, px);
    bool hit = false;

    if (n >= 0 && (n == 0 || t)) {
        for (int i = 0; i < OT_MEMO_SLOTS; i++) {
            const BoxMemo *m = &g_memo[i];
            if (m->lines == 0 || m->len != n || m->px_packed != px_packed || m->ui_gen != gen)
                continue;
            if (n == 0 || (m->copy && memcmp(m->copy, t, (size_t)n * sizeof(WCHAR)) == 0)) {
                widest = m->w;
                lines = m->lines;
                last = m->last;
                tmh = m->tmh;
                hit = true;
                break;
            }
        }
    }

    if (!hit) {
        HDC dc = ensure_mdc(mdc);
        bool failed = !dc;
        HFONT f2 = ov_text_get_font_2x(px, sf);
        if (!f2)
            failed = true;
        HGDIOBJ old = (dc && f2) ? SelectObject(dc, f2) : NULL;
        tmh = dc ? line_height_for(dc, f2, px, &failed) : MAXI(1, px);

        if (n >= 0) {
            int start = 0;
            for (;;) {
                int end = start;
                if (t) {
                    while (end < n && t[end] != L'\n')
                        end++;
                }
                int w = 0;
                int seg = end - start;
                if (seg > 0 && t && t[end - 1] == L'\r')
                    seg--;
                if (seg > 0 && dc && f2) {
                    SIZE sz2 = {0};
                    if (GetTextExtentPoint32W(dc, t + start, seg, &sz2))
                        w = (sz2.cx + 1) >> 1;
                    else
                        failed = true;
                }
                if (w > widest)
                    widest = w;
                last = w;
                lines++;
                start = end + 1;
                if (start > n)
                    break;
            }
        }

        if (dc && old)
            SelectObject(dc, old);

        if (n >= 0 && !failed && (n == 0 || t)) {
            int slot = g_memo_next;
            g_memo_next = (slot + 1) & (OT_MEMO_SLOTS - 1);
            BoxMemo *m = &g_memo[slot];
            mem_free(m->copy);
            m->copy = NULL;
            m->lines = 0;
            bool ok = true;
            if (n > 0) {
                m->copy = mem_alloc((size_t)n * sizeof(WCHAR));
                if (m->copy)
                    memcpy(m->copy, t, (size_t)n * sizeof(WCHAR));
                else
                    ok = false;
            }
            if (ok) {
                m->len = n;
                m->px_packed = px_packed;
                m->ui_gen = gen;
                m->w = widest;
                m->last = last;
                m->tmh = tmh;
                m->lines = lines;
            }
        }
    }

    if (caret) {
        caret->x = pos.x + last;
        caret->y = pos.y + (lines - 1) * tmh;
    }
    if (line_h)
        *line_h = tmh;
    return (RECT){pos.x, pos.y, pos.x + MAXI(1, widest), pos.y + lines * tmh};
}

int ov_text_index_at(HDC mdc, const WCHAR *t, int len, POINT pos, int px_packed, POINT p)
{
    if (!t || len <= 0)
        return 0;

    int lh = 1;
    ov_text_box(mdc, t, len, pos, px_packed, NULL, &lh);
    if (lh < 1)
        lh = 1;

    int dy = p.y - pos.y;
    if (dy < 0)
        dy = 0;
    int line = dy / lh;

    int ls = 0, le = 0;
    while (le < len) {
        if (t[le] == L'\n') {
            if (line == 0)
                break;
            line--;
            le++;
            ls = le;
            continue;
        }
        le++;
    }

    int dx = p.x - pos.x;
    if (dx <= 0 || le <= ls)
        return ls;
    int x2 = dx * 2;

    HDC dc = ensure_mdc(mdc);
    HFONT f2 = ov_text_get_font_2x(packed_px(px_packed), packed_sf(px_packed));
    if (!dc || !f2)
        return ls;

    HGDIOBJ old = SelectObject(dc, f2);
    int fit = 0;
    SIZE sz2 = {0};
    GetTextExtentExPointW(dc, t + ls, le - ls, x2, &fit, NULL, &sz2);

    int idx = ls + fit;
    if (idx > le)
        idx = le;
    if (idx > ls && idx < le && (t[idx] & 0xFC00) == 0xDC00 && (t[idx - 1] & 0xFC00) == 0xD800)
        idx--;

    if (idx < le) {
        int next = idx + 1;
        if ((t[idx] & 0xFC00) == 0xD800 && next < le && (t[next] & 0xFC00) == 0xDC00)
            next++;
        SIZE s0 = {0}, s1 = {0};
        if (idx > ls)
            GetTextExtentPoint32W(dc, t + ls, idx - ls, &s0);
        GetTextExtentPoint32W(dc, t + ls, next - ls, &s1);
        if (x2 - s0.cx > s1.cx - x2)
            idx = next;
    }

    SelectObject(dc, old);
    return idx;
}

/* ---- 2x supersampled grayscale renderer ------------------------------------------------ */

static bool scratch_ensure(int w2, int h2)
{
    if (w2 <= 0 || h2 <= 0)
        return false;
    if (g_scratch.px && g_scratch.w >= w2 && g_scratch.h >= h2)
        return true;
    int nw = MAXI(g_scratch.w, (w2 + 63) & ~63);
    int nh = MAXI(g_scratch.h, (h2 + 31) & ~31);
    if (nw > OT_STRIP_W * 2)
        nw = OT_STRIP_W * 2;
    if (nh > OT_STRIP_H * 2)
        nh = OT_STRIP_H * 2;
    if (nw < w2)
        nw = w2;
    if (nh < h2)
        nh = h2;
    img_destroy(&g_scratch);
    return img_create(&g_scratch, nw, nh);
}

static void scratch_clear(int w2, int h2)
{
    if (w2 == g_scratch.w) {
        memset(g_scratch.px, 0, (size_t)w2 * (size_t)h2 * sizeof(uint32_t));
        return;
    }
    size_t row_bytes = (size_t)w2 * sizeof(uint32_t);
    uint32_t *p = g_scratch.px;
    for (int y = 0; y < h2; y++, p += g_scratch.w)
        memset(p, 0, row_bytes);
}

static void blend_2x_strip(uint32_t *dst_bits, int dst_pitch_px, int dst_h, bool top_down,
                           int sx0, int sy0, int rw, int rh, uint32_t color)
{
    int fr = (int)((color >> 16) & 255u);
    int fg = (int)((color >> 8) & 255u);
    int fb = (int)(color & 255u);
    uint32_t solid = 0xFF000000u | (color & 0xFFFFFFu);
    int sw = g_scratch.w;

    for (int y = 0; y < rh; y++) {
        const uint32_t *m0 = g_scratch.px + (size_t)(y * 2) * (size_t)sw;
        const uint32_t *m1 = m0 + sw;
        int dy = sy0 + y;
        int row_idx = top_down ? dy : (dst_h - 1 - dy);
        uint32_t *dst = dst_bits + (size_t)row_idx * (size_t)dst_pitch_px + (size_t)sx0;

        for (int x = 0; x < rw; x++) {
            int x2 = x * 2;
            uint32_t cov = ((m0[x2] & 255u) + (m0[x2 + 1] & 255u) +
                            (m1[x2] & 255u) + (m1[x2 + 1] & 255u) + 2u) >> 2;
            if (cov == 0u)
                continue;
            uint32_t a = kGammaLut[cov];
            if (a == 0u)
                continue;
            if (a == 255u) {
                dst[x] = solid;
                continue;
            }
            uint32_t d = dst[x];
            int dr = (int)((d >> 16) & 255u);
            int dg = (int)((d >> 8) & 255u);
            int db = (int)(d & 255u);
            int ia = 255 - (int)a;
            int r = (fr * (int)a + dr * ia + 127) / 255;
            int g = (fg * (int)a + dg * ia + 127) / 255;
            int b = (fb * (int)a + db * ia + 127) / 255;
            dst[x] = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
        }
    }
}

static bool get_target_dib(HDC dc, DIBSECTION *ds, RECT *clip_dp)
{
    HBITMAP hbm = (HBITMAP)GetCurrentObject(dc, OBJ_BITMAP);
    if (!hbm || GetObjectW(hbm, sizeof *ds, ds) != (int)sizeof *ds ||
        !ds->dsBm.bmBits || ds->dsBm.bmBitsPixel != 32 ||
        ds->dsBm.bmWidth <= 0 || ds->dsBm.bmHeight <= 0 ||
        ds->dsBm.bmWidthBytes <= 0 || (ds->dsBm.bmWidthBytes & 3) != 0)
        return false;

    int bw = ds->dsBm.bmWidth;
    int bh = ds->dsBm.bmHeight;
    RECT clip_lp = {0};
    int kind = GetClipBox(dc, &clip_lp);
    if (kind == COMPLEXREGION)
        return false;
    if (kind == NULLREGION) {
        *clip_dp = (RECT){0, 0, 0, 0};
        return true;
    }
    if (kind == ERROR) {
        *clip_dp = (RECT){0, 0, bw, bh};
        return true;
    }

    POINT pts[2] = {{clip_lp.left, clip_lp.top}, {clip_lp.right, clip_lp.bottom}};
    LPtoDP(dc, pts, 2);
    clip_dp->left = CLAMPI(MINI(pts[0].x, pts[1].x), 0, bw);
    clip_dp->top = CLAMPI(MINI(pts[0].y, pts[1].y), 0, bh);
    clip_dp->right = CLAMPI(MAXI(pts[0].x, pts[1].x), 0, bw);
    clip_dp->bottom = CLAMPI(MAXI(pts[0].y, pts[1].y), 0, bh);
    return true;
}

/* Windows GetObjectW(hbm, sizeof(DIBSECTION), &ds) always reports positive
 * dsBmih.biHeight even for top-down DIBs. Probe device pixel (0,0) with a 1x1
 * BitBlt into g_scratch (ignoring source clip) to distinguish top-down from
 * bottom-up without leaving any pixel modified. */
static bool detect_top_down(HDC dc, const DIBSECTION *ds)
{
    if (ds->dsBmih.biHeight < 0 || ds->dsBm.bmHeight <= 1)
        return true;

    uint32_t *bits = (uint32_t *)ds->dsBm.bmBits;
    int pitch = ds->dsBm.bmWidthBytes / 4;
    int h = ds->dsBm.bmHeight;
    uint32_t *p_top = bits;
    uint32_t *p_bot = bits + (size_t)(h - 1) * (size_t)pitch;
    uint32_t orig_top = *p_top;
    uint32_t top_rgb = orig_top & 0x00FFFFFFu;
    uint32_t bot_rgb = *p_bot & 0x00FFFFFFu;
    bool mutated = false;
    if (top_rgb == bot_rgb) {
        *p_top = orig_top ^ 0x00FFFFFFu;
        top_rgb = (*p_top) & 0x00FFFFFFu;
        mutated = true;
    }

    POINT pt = {0, 0};
    DPtoLP(dc, &pt, 1);
    g_scratch.px[0] = top_rgb;
    BOOL ok = BitBlt(g_scratch.dc, 0, 0, 1, 1, dc, pt.x, pt.y, SRCCOPY);
    GdiFlush();
    if (mutated)
        *p_top = orig_top;
    if (!ok)
        return true;
    return (g_scratch.px[0] & 0x00FFFFFFu) != bot_rgb;
}

static void draw_fallback_gdi(HDC dc, const WCHAR *t, int n, POINT pos, HFONT f1, uint32_t color)
{
    HGDIOBJ old = f1 ? SelectObject(dc, f1) : NULL;
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, cref_rgb(color));
    RECT rc = {pos.x, pos.y, pos.x + 32000, pos.y + 32000};
    DrawTextW(dc, t, n, &rc, DT_LEFT | DT_TOP | DT_NOPREFIX | DT_NOCLIP);
    if (old)
        SelectObject(dc, old);
}

/* Core 2x renderer: pos_x2/pos_y2 are the text origin in 2x device pixels,
 * extra_clip_dp optionally tightens the clip box (e.g. selection highlight rect).
 * Returns false if dc is not a 32bpp DIB so caller can run its 1x GDI fallback. */
static bool render_2x_core(HDC dc, const WCHAR *t, int n, int pos_x2, int pos_y2, int px, HFONT f2,
                           const RECT *extra_clip_dp, uint32_t color)
{
    if (!dc || !t || n <= 0)
        return true;

    GdiFlush();

    DIBSECTION ds;
    RECT clip_dp = {0};
    if (!get_target_dib(dc, &ds, &clip_dp))
        return false;
    if (extra_clip_dp)
        clip_dp = rect_isect(clip_dp, *extra_clip_dp);
    if (rect_empty(&clip_dp) || !f2)
        return true;

    /* Scratch DC doubles as the measurement DC for visible lines. */
    if (!scratch_ensure(64, 32))
        return true;

    HGDIOBJ old_f = SelectObject(g_scratch.dc, f2);
    int lh = line_height_for(g_scratch.dc, f2, px, NULL);
    int lh2 = lh * 2;
    int pad_y = 2;
    int pad_y2 = pad_y * 2;
    int pad_l = MAXI(4, px / 3 + 2);
    int pad_r = MAXI(4, px / 2 + 4);

    int clip_t2 = clip_dp.top * 2;
    int clip_b2 = clip_dp.bottom * 2;
    if (clip_b2 - pos_y2 + pad_y2 <= 0) {
        SelectObject(g_scratch.dc, old_f);
        return true;
    }

    int y_rel_top = clip_t2 - pos_y2 - pad_y2;
    int first_line = y_rel_top > 0 ? (y_rel_top / lh2) : 0;
    int last_line = (clip_b2 - pos_y2 + pad_y2 - 1) / lh2;

    /* Skip invisible lines above clip_dp.top. */
    int vis_off = 0;
    int cur_line = 0;
    while (cur_line < first_line && vis_off < n) {
        if (t[vis_off] == L'\n')
            cur_line++;
        vis_off++;
    }
    if (cur_line < first_line) {
        SelectObject(g_scratch.dc, old_f);
        return true;
    }

    /* Measure visible lines to bound the destination rect tightly. */
    int max_w2 = 0;
    int actual_last = first_line - 1;
    bool any_text = false;
    int clip_r_need2 = (clip_dp.right - pad_r) * 2 - pos_x2;
    bool width_saturated = (clip_r_need2 <= 0);

    int p = vis_off;
    for (int k = first_line; k <= last_line;) {
        int e = p;
        while (e < n && t[e] != L'\n')
            e++;
        int seg = e - p;
        if (seg > 0 && t[e - 1] == L'\r')
            seg--;
        actual_last = k;
        if (seg > 0) {
            any_text = true;
            if (!width_saturated) {
                SIZE sz2 = {0};
                if (GetTextExtentPoint32W(g_scratch.dc, t + p, seg, &sz2)) {
                    if (sz2.cx > max_w2)
                        max_w2 = sz2.cx;
                    if (max_w2 >= clip_r_need2)
                        width_saturated = true;
                }
            }
        }
        k++;
        if (e >= n)
            break;
        p = e + 1;
    }

    if (!any_text || actual_last < first_line) {
        SelectObject(g_scratch.dc, old_f);
        return true;
    }

    int tx0 = floor_div2(pos_x2) - pad_l;
    int tx1 = floor_div2(pos_x2 + max_w2 + 1) + pad_r;
    int ty0 = floor_div2(pos_y2 + first_line * lh2 - pad_y2);
    int ty1 = floor_div2(pos_y2 + (actual_last + 1) * lh2 + pad_y2 + 1);

    int dst_x0 = MAXI(clip_dp.left, tx0);
    int dst_x1 = MINI(clip_dp.right, tx1);
    int dst_y0 = MAXI(clip_dp.top, ty0);
    int dst_y1 = MINI(clip_dp.bottom, ty1);

    SelectObject(g_scratch.dc, old_f);
    if (dst_x0 >= dst_x1 || dst_y0 >= dst_y1)
        return true;

    uint32_t *dst_bits = (uint32_t *)ds.dsBm.bmBits;
    int dst_pitch_px = ds.dsBm.bmWidthBytes / 4;
    int dst_h = ds.dsBm.bmHeight;
    bool top_down = detect_top_down(dc, &ds);

    for (int sy0 = dst_y0; sy0 < dst_y1; sy0 += OT_STRIP_H) {
        int sy1 = MINI(sy0 + OT_STRIP_H, dst_y1);
        int rh = sy1 - sy0;
        int h2 = rh * 2;

        for (int sx0 = dst_x0; sx0 < dst_x1; sx0 += OT_STRIP_W) {
            int sx1 = MINI(sx0 + OT_STRIP_W, dst_x1);
            int rw = sx1 - sx0;
            int w2 = rw * 2;

            if (!scratch_ensure(w2, h2))
                return true;
            scratch_clear(w2, h2);

            HGDIOBJ prev_f = SelectObject(g_scratch.dc, f2);
            SetBkMode(g_scratch.dc, TRANSPARENT);
            SetTextColor(g_scratch.dc, RGB(255, 255, 255));
            RECT clip2 = {0, 0, w2, h2};

            int x2 = pos_x2 - sx0 * 2;
            int cur = vis_off;
            for (int k = first_line; k <= actual_last;) {
                int e = cur;
                while (e < n && t[e] != L'\n')
                    e++;
                int seg = e - cur;
                if (seg > 0 && t[e - 1] == L'\r')
                    seg--;
                int y2 = pos_y2 + k * lh2 - sy0 * 2;
                if (y2 - pad_y2 >= h2)
                    break;
                if (seg > 0 && y2 + lh2 + pad_y2 > 0)
                    ExtTextOutW(g_scratch.dc, x2, y2, ETO_CLIPPED, &clip2, t + cur, (UINT)seg, NULL);
                k++;
                if (e >= n)
                    break;
                cur = e + 1;
            }

            SelectObject(g_scratch.dc, prev_f);
            GdiFlush();

            blend_2x_strip(dst_bits, dst_pitch_px, dst_h, top_down, sx0, sy0, rw, rh, color);
        }
    }
    return true;
}

void ov_text_draw(HDC dc, const WCHAR *t, int n, POINT pos, int px_packed, uint32_t color)
{
    if (!dc || !t || n <= 0)
        return;
    int px = packed_px(px_packed);
    int sf = packed_sf(px_packed);
    HFONT f2 = ov_text_get_font_2x(px, sf);
    POINT pos_dp = pos;
    LPtoDP(dc, &pos_dp, 1);

    if (!render_2x_core(dc, t, n, pos_dp.x * 2, pos_dp.y * 2, px, f2, NULL, color))
        draw_fallback_gdi(dc, t, n, pos, ov_text_get_font(px, sf), color);
}

void ov_text_draw_face(HDC dc, const WCHAR *t, int n, POINT pos, int px, int style, const WCHAR *face, uint32_t color)
{
    if (!dc || !t)
        return;
    if (n < 0)
        n = (int)wcslen(t);
    if (n <= 0)
        return;
    if (px < 1)
        px = 1;
    style &= TEXT_STYLE_MASK;

    const WCHAR *def = ui_font_face();
    bool use_default = (!face || !face[0] || (def && arg_eq(face, def)));
    HFONT f2 = use_default ? ov_text_get_font_2x(px, ov_text_pack_sf(style, 0)) : create_font_raw(px * 2, style, face);

    POINT pos_dp = pos;
    LPtoDP(dc, &pos_dp, 1);
    if (!render_2x_core(dc, t, n, pos_dp.x * 2, pos_dp.y * 2, px, f2, NULL, color)) {
        HFONT f1 = use_default ? ov_text_get_font(px, ov_text_pack_sf(style, 0)) : create_font_raw(px, style, face);
        draw_fallback_gdi(dc, t, n, pos, f1, color);
        if (!use_default && f1)
            DeleteObject(f1);
    }

    if (!use_default && f2)
        DeleteObject(f2);
}

void ov_text_draw_centered(HDC dc, const WCHAR *t, int n, RECT rc, int px, int style, const WCHAR *face,
                           uint32_t color)
{
    if (!dc || !t)
        return;
    if (n < 0)
        n = (int)wcslen(t);
    if (n <= 0)
        return;
    if (px < 1)
        px = 1;
    style &= TEXT_STYLE_MASK;

    const WCHAR *def = ui_font_face();
    bool use_default = (!face || !face[0] || (def && arg_eq(face, def)));
    HFONT f2 = use_default ? ov_text_get_font_2x(px, ov_text_pack_sf(style, 0)) : create_font_raw(px * 2, style, face);
    if (!f2)
        return;

    DIBSECTION ds;
    RECT clip_dp = {0};
    if (!get_target_dib(dc, &ds, &clip_dp)) {
        HFONT f1 = use_default ? ov_text_get_font(px, ov_text_pack_sf(style, 0)) : create_font_raw(px, style, face);
        HGDIOBJ old = f1 ? SelectObject(dc, f1) : NULL;
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, cref_rgb(color));
        DrawTextW(dc, t, n, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_NOCLIP);
        if (old)
            SelectObject(dc, old);
        if (!use_default && f1)
            DeleteObject(f1);
        if (!use_default)
            DeleteObject(f2);
        return;
    }

    if (rect_empty(&clip_dp) || !scratch_ensure(64, 32)) {
        if (!use_default)
            DeleteObject(f2);
        return;
    }

    HGDIOBJ old_f = SelectObject(g_scratch.dc, f2);
    SIZE sz2 = {0};
    GetTextExtentPoint32W(g_scratch.dc, t, n, &sz2);
    SelectObject(g_scratch.dc, old_f);

    POINT pts[2] = {{rc.left, rc.top}, {rc.right, rc.bottom}};
    LPtoDP(dc, pts, 2);
    int l = MINI(pts[0].x, pts[1].x);
    int r = MAXI(pts[0].x, pts[1].x);
    int top = MINI(pts[0].y, pts[1].y);
    int bot = MAXI(pts[0].y, pts[1].y);

    int pos_x2 = floor_div2((l + r) * 2 - sz2.cx);
    int pos_y2 = floor_div2((top + bot) * 2 - sz2.cy);

    render_2x_core(dc, t, n, pos_x2, pos_y2, px, f2, NULL, color);

    if (!use_default)
        DeleteObject(f2);
}

void ov_text_sel_paint(const Surf *s, HDC dc, HDC mdc, const WCHAR *t, int len, POINT pos, int px_packed, int caret,
                       int anchor)
{
    if (!s || !dc || !t || len <= 0)
        return;
    caret = CLAMPI(caret, 0, len);
    anchor = CLAMPI(anchor, 0, len);
    int sel_a = MINI(caret, anchor);
    int sel_b = MAXI(caret, anchor);
    if (sel_a >= sel_b)
        return;

    int px = packed_px(px_packed);
    int sf = packed_sf(px_packed);
    int lh = 1;
    ov_text_box(mdc, t, len, pos, px_packed, NULL, &lh);
    if (lh < 1)
        lh = 1;

    DWORD sys_hl = GetSysColor(COLOR_HIGHLIGHT);
    DWORD sys_ht = GetSysColor(COLOR_HIGHLIGHTTEXT);
    uint32_t hl_col = ((sys_hl & 0xFFu) << 16) | (sys_hl & 0xFF00u) | ((sys_hl >> 16) & 0xFFu);
    uint32_t ht_col = ((sys_ht & 0xFFu) << 16) | (sys_ht & 0xFF00u) | ((sys_ht >> 16) & 0xFFu);

    HDC meas_dc = ensure_mdc(mdc);
    HFONT f2 = ov_text_get_font_2x(px, sf);
    if (!meas_dc || !f2)
        return;

    HGDIOBJ old_m = SelectObject(meas_dc, f2);
    GdiFlush();
    int ls = 0;
    int line_y = pos.y;

    while (ls < sel_b && ls <= len) {
        int le = ls;
        while (le < len && t[le] != L'\n')
            le++;
        int line_n = le - ls;
        if (line_n > 0 && t[le - 1] == L'\r')
            line_n--;

        int a = MAXI(sel_a, ls);
        int b = MINI(sel_b, ls + line_n);
        if (a < b) {
            SIZE sa = {0}, sb = {0};
            if (a > ls)
                GetTextExtentPoint32W(meas_dc, t + ls, a - ls, &sa);
            GetTextExtentPoint32W(meas_dc, t + ls, b - ls, &sb);

            int x0 = pos.x + ((sa.cx + 1) >> 1);
            int x1 = pos.x + ((sb.cx + 1) >> 1);
            RECT hl_rc = {x0, line_y, x1, line_y + lh};
            RECT hl_vis = rect_isect(hl_rc, s->clip);
            if (!rect_empty(&hl_vis)) {
                d_fill(s, hl_rc, hl_col);

                POINT p_dp[3] = {
                    {pos.x, line_y},
                    {hl_vis.left, hl_vis.top},
                    {hl_vis.right, hl_vis.bottom},
                };
                LPtoDP(dc, p_dp, 3);
                RECT hl_dp = {
                    MINI(p_dp[1].x, p_dp[2].x),
                    MINI(p_dp[1].y, p_dp[2].y),
                    MAXI(p_dp[1].x, p_dp[2].x),
                    MAXI(p_dp[1].y, p_dp[2].y),
                };

                /* Render the full line at its exact origin clipped to hl_dp so
                 * selected glyphs preserve kerning, overhang, and 0.5px phase
                 * with zero horizontal shift relative to ov_text_draw. */
                if (!render_2x_core(dc, t + ls, line_n, p_dp[0].x * 2, p_dp[0].y * 2, px, f2, &hl_dp, ht_col)) {
                    HFONT f1 = ov_text_get_font(px, sf);
                    HGDIOBJ old_d = f1 ? SelectObject(dc, f1) : NULL;
                    SetBkMode(dc, TRANSPARENT);
                    SetTextColor(dc, cref_rgb(ht_col));
                    ExtTextOutW(dc, pos.x, line_y, ETO_CLIPPED, &hl_vis, t + ls, (UINT)line_n, NULL);
                    if (old_d)
                        SelectObject(dc, old_d);
                }
            }
        }

        if (le >= sel_b || le >= len)
            break;
        ls = le + 1;
        line_y += lh;
    }

    SelectObject(meas_dc, old_m);
}
