/* No GUI, engine, live clipboard, or runtime dependencies. */
#include "pin/pin_internal.h"

static int checks, failures;
static void check(bool ok, const char *what)
{
    checks++;
    if (!ok) {
        DWORD written;
        failures++;
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), what, lstrlenA(what), &written, NULL);
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), "\r\n", 2, &written, NULL);
    }
}

static OcrLine lines[16];
static OcrOut out = {.line = lines};

static OcrLine *add(const WCHAR *s, int x, int y, int w, int h)
{
    OcrLine *l = &lines[out.n++];
    *l = (OcrLine){.rc = {x, y, x+w, y+h}, .text = out.chars.n, .len = lstrlenW(s)};
    ocr_horizontal_quad(l);
    str_add(&out.chars, s);
    for (int i = 0; i < l->len; i++) {
        WCHAR pos = (WCHAR)((2*i+1)*65535/(2*l->len));
        str_addn(&out.centers, &pos, 1);
    }
    return l;
}

static PinOcrWire *pack(size_t *size)
{
    PinOcrWire *w = pin_text_pack(37, &out, size);
    str_free(&out.chars);
    str_free(&out.centers);
    out.n = 0;
    return w;
}

static PinText *model(void)
{
    size_t size = 0;
    PinOcrWire *w = pack(&size);
    PinText *t = pin_text_from_wire(w, size);
    mem_free(w);
    check(t != NULL, "Round trip failed");
    return t;
}

static void expect(PinText *t, const WCHAR *text, const char *what)
{
    Str s = {0};
    check(pin_text_copy_sel(t, &s) && s.p && !lstrcmpW(s.p, text), what);
    str_free(&s);
}

static void gaps(void)
{
    add(L"abcd", 0, 0, 100, 12);
    for (int i = 0; i < 4; i++) out.centers.p[i] = 19660 + i * 6553;
    add(L"Z", 0, 30, 100, 10);
    PinText *t = model();
    if (!t) return;
    check(!pin_text_hit(t, 24, 5) && pin_text_hit(t, 26, 5) &&
          pin_text_hit(t, 64, 5) && !pin_text_hit(t, 66, 5), "Trimmed hit range");
    check(pin_text_hit(t, 1, 36) && pin_text_hit(t, 99, 36), "Single glyph should use full box");
    PinPos a, b;
    check(pin_text_locate(t, -40, 10, true, &a) && !a.line && !a.ch, "Snap left");
    check(pin_text_locate(t, 160, 10, true, &b) && !b.line && b.ch == 4, "Snap right");
    check(pin_text_locate(t, 10000, 10, true, &b) && !b.line && b.ch == 4, "Far outside the window");
    pin_text_select(t, b, a);
    expect(t, L"abcd", "Reverse line");
    RECT r = pin_text_sel_bounds(t);
    check(r.left == 25 && r.right == 65, "Trimmed highlight bounds");
    check(!pin_text_locate(t, 50, 20, false, &a), "Whitespace cannot begin selection");
    check(pin_text_locate(t, 50, 18, true, &a) && !a.line, "Snap to preceding row");
    check(pin_text_locate(t, 50, 28, true, &b) && b.line == 1, "Snap to following row");
    pin_text_select(t, (PinPos){0,1}, (PinPos){0,3});
    expect(t, L"bc", "Forward partial selection");
    pin_text_extend(t, (PinPos){1,0});
    expect(t, L"bcd", "An empty endpoint must not add a trailing newline");
    pin_text_clear_sel(t);
    check(!pin_text_has_sel(t), "Clear selection");
    pin_text_free(t);
}

static void unicode_text(void)
{
    add(L"A\U0001F600e\u0301B", 0, 0, 120, 14);
    add(L"foo_42 bar", 0, 24, 100, 14);
    add(L"文字", 0, 48, 40, 14);
    add(L"\U0001F600", 0, 72, 40, 14);
    PinText *t = model();
    if (!t) return;
    PinPos a, b;
    bool intact = true;
    for (int x = -10; x <= 130; x++)
        if (!pin_text_locate(t, x, 7, true, &a) || a.ch == 2 || a.ch == 4) intact = false;
    check(intact, "A gap split a surrogate pair or combining mark");
    check(pin_text_word_range(t, 42, 7, &a, &b), "Emoji hit");
    pin_text_select(t, a, b);
    expect(t, L"\U0001F600", "Emoji copy");
    check(pin_text_word_range(t, 72, 7, &a, &b), "Combining mark hit");
    pin_text_select(t, a, b);
    expect(t, L"e\u0301B", "Combining mark word");
    check(pin_text_word_range(t, 59, 31, &a, &b), "Right half of word's last glyph");
    pin_text_select(t, a, b);
    expect(t, L"foo_42", "Double click must select the actual word");
    check(!pin_text_word_range(t, 65, 31, &a, &b), "An inter-word space is not a double-click target");
    check(!pin_text_word_range(t, 42, 43, &a, &b), "Double click must not snap across a blank row");
    check(pin_text_word_range(t, 26, 55, &a, &b), "CJK hit");
    pin_text_select(t, a, b);
    expect(t, L"字", "CJK double click");
    check(pin_text_word_range(t, 10, 77, &a, &b) && !a.ch && b.ch == 2, "Surrogate at the end of the payload");
    pin_text_select(t, a, b);
    expect(t, L"\U0001F600", "Final emoji copy");
    pin_text_free(t);
}

static void rows(void)
{
    add(L"洛", 0, 0, 12, 12);
    add(L"杉矶", 14, 1, 24, 12);
    add(L"City", 42, 0, 40, 12);
    add(L"of", 86, 0, 20, 12);
    add(L"Angels", 0, 25, 60, 12);
    PinText *t = model();
    if (!t) return;
    pin_text_select_all(t);
    expect(t, L"洛杉矶 City of\r\nAngels", "CJK, mixed and Latin separators");
    pin_text_select(t, (PinPos){4,3}, (PinPos){1,1});
    expect(t, L"矶 City of\r\nAng", "Reverse multi-block selection");
    pin_text_select(t, (PinPos){1,1}, (PinPos){4,3});
    expect(t, L"矶 City of\r\nAng", "Forward multi-block selection");
    pin_text_free(t);
}

static void heading(void)
{
    add(L"Body", 0, 50, 100, 12);
    add(L"Title", 200, 0, 100, 12);
    /* Real OCR output can store the characters in a different order. */
    OcrLine tmp = lines[0];
    lines[0] = lines[1];
    lines[1] = tmp;
    PinText *t = model();
    if (!t) return;
    pin_text_select_all(t);
    expect(t, L"Title\r\nBody", "Right-aligned heading must stay before the body");
    pin_text_free(t);
}

static void cards(bool title)
{
    if (title) add(L"Heading", 0, 0, 320, 20);
    for (int row = 0; row < 3; row++) {
        for (int col = 0; col < 3; col++) {
            WCHAR s[] = {L'A' + col, L'1' + row, 0};
            add(s, 120*col, 40 + 30*row, 80, 12);
        }
    }
    PinText *t = model();
    if (!t) return;
    pin_text_select_all(t);
    const WCHAR *all = L"Heading\r\nA1\r\nA2\r\nA3\r\nB1\r\nB2\r\nB3\r\nC1\r\nC2\r\nC3";
    expect(t, all + (title ? 0 : 9), "Three columns in reading order");
    PinPos a, b;
    check(pin_text_locate(t, 1, 46, false, &a) && pin_text_locate(t, 79, 106, true, &b), "Locate first column");
    pin_text_select(t, a, b);
    expect(t, L"A1\r\nA2\r\nA3", "Vertical selection crossed a gutter");
    pin_text_free(t);
}

static void rotated(void)
{
    OcrLine *l = add(L"tilt", 0, 0, 90, 60);
    l->direction = OCR_SLANTED;
    POINT tilt[4] = {{10,0},{90,40},{80,60},{0,20}};
    memcpy(l->quad, tilt, sizeof tilt);
    l = add(L"竖排", 110, 0, 16, 80);
    l->direction = OCR_VERTICAL;
    POINT vert[4] = {{126,0},{126,80},{110,80},{110,0}};
    memcpy(l->quad, vert, sizeof vert);
    PinText *t = model();
    if (!t) return;
    PinPos p;
    check(!pin_text_hit(t, 80, 5) && pin_text_locate(t, 45, 30, false, &p) && !p.line && p.ch == 2,
          "Slanted inverse transform");
    const POINT (*q)[4];
    pin_text_select(t, (PinPos){0}, p);
    check(pin_text_sel_quads(t, &q) == 1 && q[0][1].x == 50 && q[0][1].y == 20 &&
          q[0][2].x == 40 && q[0][2].y == 40, "Slanted polygon");
    check(pin_text_locate(t, 118, 42, false, &p) && p.line == 1 && p.ch == 1, "Vertical inverse transform");
    pin_text_select(t, (PinPos){1,0}, p);
    check(pin_text_sel_quads(t, &q) == 1 && q[0][1].y == 40 && q[0][2].x == 110, "Vertical polygon");
    expect(t, L"竖", "Vertical text");
    pin_text_free(t);
}

static void malformed(void)
{
    size_t size;
    add(L"abc", 0, 0, 30, 10);
    PinOcrWire *w = pack(&size);
    if (!w) { check(false, "Packing failed"); return; }
    check(!pin_text_from_wire(NULL, size), "Missing data");
    check(!pin_text_from_wire(w, sizeof *w - 1), "Truncated header");
    check(!pin_text_from_wire(w, size - 1) && !pin_text_from_wire(w, size + 1), "Incorrect payload length");
    check(!pin_text_from_wire(w, PIN_OCR_WIRE_LIMIT + 1), "Oversized packet");
    w->nlines = PIN_OCR_MAX_LINES + 1;
    check(!pin_text_from_wire(w, size), "Line limit");
    w->nlines = 1;
    w->nchars = PIN_OCR_MAX_CHARS + 1;
    check(!pin_text_from_wire(w, size), "Text limit");
    w->nchars = 3;
    w->lines[0].text = -1;
    check(!pin_text_from_wire(w, size), "Negative text index");
    w->lines[0].text = 0;
    w->lines[0].len = INT32_MAX;
    check(!pin_text_from_wire(w, size), "Length overflow");
    w->lines[0].len = 3;
    WCHAR *s = (WCHAR *)(w->lines + 1);
    s[2] = 0xd800;
    check(!pin_text_from_wire(w, size), "Truncated surrogate pair");
    s[2] = 'c';
    w->lines[0].quad[1] = w->lines[0].quad[0];
    check(!pin_text_from_wire(w, size), "Degenerate reading axis");
    mem_free(w);
}

static void scaled_strokes(void)
{
    /* A one-pixel cross on white. Arbitrary input alpha must not affect RGB. */
    static uint32_t pixels[100 * 100], full[121 * 121], slice[13 * 11];
    Img src = {.px = pixels, .w = 100, .h = 100};
    Img part = {.px = slice, .w = 13, .h = 11};
    for (int y = 0; y < 100; y++)
        for (int x = 0; x < 100; x++)
            pixels[y * 100 + x] = x == 49 || y == 49 ? 0 : 0x00FFFFFFu;
    check(!pin_scale_filtered(&src, 100, 100) && !pin_scale_preview(&src, 100, 100), "Keep original at 100%");
    check(!pin_scale_filtered(&src, 50, 50), "Strong reductions require a wider filter");
    check(pin_scale_preview(&src, 1500, 1500) && !pin_scale_filtered(&src, 9000, 9000), "Bound large previews");
    const int sizes[] = {90, 91, 110, 121};
    for (int i = 0; i < COUNTOF(sizes); i++) {
        int n = sizes[i];
        Img dst = {.px = full, .w = n, .h = n};
        check(pin_scale_filtered(&src, n, n) && !pin_scale_preview(&src, n, n), "Filter small pins immediately");
        if (!pin_resample(&src, n, n, &dst, 0, 0)) {
            check(false, "Full repaint failed");
            continue;
        }
        int ink = 0, peak = 0, partial = 0;
        bool symmetric = true;
        for (int x = 0; x < n; x++) {
            int dark = 255 - (int)(full[x] & 255);
            ink += dark;
            peak = MAXI(peak, dark);
            if (dark > 0 && dark < 255) partial++;
            if (full[x] != full[x * n]) symmetric = false;
        }
        check(symmetric && partial > 0, "Smooth horizontal and vertical strokes equally");
        check(peak > 125 && ink > 190 && ink < 370, "Keep thin stroke contrast without doubling or dropping it");
        check(full[0] == 0xFFFFFFFFu && full[n*n-1] == 0xFFFFFFFFu, "Keep flat colours and opaque corners");
        int l = n / 2 - 6, t = n / 2 - 5;
        bool same = pin_resample(&src, n, n, &part, l, t);
        for (int y = 0; y < part.h && same; y++)
            for (int x = 0; x < part.w; x++)
                if (slice[y * part.w + x] != full[(t + y) * n + l + x]) same = false;
        check(same, "Dirty label/selection repaint must match the full image");
    }
    src = (Img){.px = pixels, .w = 1, .h = 1};
    pixels[0] = 0x00123456;
    check(pin_resample(&src, 13, 11, &part, 0, 0) && slice[0] == 0xFF123456u &&
          slice[COUNTOF(slice) - 1] == 0xFF123456u && pixels[0] == 0x00123456u, "Clamp edge samples without changing the source");

    /* Fast SSE2 bilinear + lazy mipmap path: stride > slice_w, slice consistency, and 2x/4x reduction. */
    Pin fake = {0};
    for (int y = 0; y < 100; y++)
        for (int x = 0; x < 100; x++)
            pixels[y * 100 + x] = (x == 49 || y == 49) ? 0xFF000000u : 0xFFFFFFFFu;
    fake.img = (Img){.px = pixels, .w = 100, .h = 100};
    static uint32_t strided[160 * 121];
    check(pin_resample_fast(&fake.img, fake.mip, 121, 121, strided, 160, 0, 0, 121, 121), "Fast upscale succeeds with wider stride");
    check(strided[0] == 0xFFFFFFFFu && strided[120 * 160 + 120] == 0xFFFFFFFFu, "Fast upscale preserves flat corners");
    bool fast_slice_ok = pin_resample_fast(&fake.img, fake.mip, 121, 121, slice, 13, 54, 55, 13, 11);
    for (int y = 0; y < 11 && fast_slice_ok; y++)
        for (int x = 0; x < 13; x++)
            if (slice[y * 13 + x] != strided[(55 + y) * 160 + 54 + x]) fast_slice_ok = false;
    check(fast_slice_ok, "Fast bilinear dirty slice matches full frame");
    check(pin_resample_fast(&fake.img, fake.mip, 24, 24, full, 24, 0, 0, 24, 24) && fake.mip[0].px != NULL && fake.mip[1].px != NULL,
          "Strong reduction builds lazy 2x and 4x mipmaps");
    bool mip_kept_cross = false;
    for (int x = 0; x < 24; x++)
        if ((full[x] & 0xFFu) < 250u) mip_kept_cross = true;
    check(mip_kept_cross && full[0] == 0xFFFFFFFFu, "Mipmap reduction preserves thin line without dropping it");
    pin_mip_free(fake.mip);
    check(!fake.mip[0].px && !fake.mip[1].px && !fake.mip[2].px, "pin_mip_free clears all mip levels");
}

static uint32_t xform_px(int x, int y) { return 0xFF000000u | ((uint32_t)(y & 0xFF) << 12) | (uint32_t)(x & 0xFFF); }

static void xform_pixels(void)
{
    static const int dims[][2] = {{65, 33}, {64, 34}, {1, 17}, {1, 1}, {4, 3}};
    for (int k = 0; k < COUNTOF(dims); k++) {
        int w = dims[k][0], h = dims[k][1];
        Img orig = {0}, cw = {0}, ccw = {0}, cur = {0}, next = {0};
        if (!img_create(&orig, w, h)) { check(false, "xform img_create failed"); continue; }
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
                orig.px[(size_t)y * (size_t)w + (size_t)x] = xform_px(x, y);
        bool ok_cw = pin_img_rotate_90(&orig, &cw, true) && cw.w == h && cw.h == w;
        bool ok_ccw = pin_img_rotate_90(&orig, &ccw, false) && ccw.w == h && ccw.h == w;
        for (int y = 0; y < h && ok_cw && ok_ccw; y++) {
            for (int x = 0; x < w; x++) {
                uint32_t p = orig.px[(size_t)y * (size_t)w + (size_t)x];
                if (cw.px[(size_t)x * (size_t)h + (size_t)(h - 1 - y)] != p) ok_cw = false;
                if (ccw.px[(size_t)(w - 1 - x) * (size_t)h + (size_t)y] != p) ok_ccw = false;
            }
        }
        check(ok_cw && ok_ccw, "90-degree CW/CCW pixel mapping mismatch");
        Img back = {0};
        bool inv = ok_cw && pin_img_rotate_90(&cw, &back, false) && back.w == w && back.h == h &&
                   !memcmp(back.px, orig.px, (size_t)w * (size_t)h * 4);
        check(inv, "CW followed by CCW must restore exact pixels");
        img_destroy(&back);

        /* 4x CW90 == identity, and 2x CW90 == flip_h + flip_v */
        if (ok_cw && img_create(&cur, w, h)) {
            memcpy(cur.px, orig.px, (size_t)w * (size_t)h * 4);
            Img rot180 = {0};
            bool ok4 = true;
            for (int step = 0; step < 4 && ok4; step++) {
                ok4 = pin_img_rotate_90(&cur, &next, true);
                img_destroy(&cur);
                cur = next;
                memset(&next, 0, sizeof next);
                if (step == 1 && ok4 && img_create(&rot180, cur.w, cur.h))
                    memcpy(rot180.px, cur.px, (size_t)cur.w * (size_t)cur.h * 4);
            }
            check(ok4 && cur.w == w && cur.h == h && !memcmp(cur.px, orig.px, (size_t)w * (size_t)h * 4),
                  "Four 90-degree rotations must be lossless identity");
            pin_img_flip_h(&cur);
            pin_img_flip_v(&cur);
            check(rot180.px && !memcmp(cur.px, rot180.px, (size_t)w * (size_t)h * 4),
                  "Flip H + Flip V must equal 180-degree rotation");
            pin_img_flip_h(&cur);
            pin_img_flip_v(&cur);
            check(!memcmp(cur.px, orig.px, (size_t)w * (size_t)h * 4),
                  "Double H/V flip must restore original pixels");
            img_destroy(&rot180);
            img_destroy(&cur);
        }
        img_destroy(&cw);
        img_destroy(&ccw);
        img_destroy(&orig);
    }
}

static void xform_rect(void)
{
    RECT work = {0, 0, 1920, 1040};
    RECT r = pin_rotate_rect((RECT){100, 200, 500, 400}, 200, 400, work, true);
    check(r.left == 200 && r.top == 100 && r.right == 400 && r.bottom == 500,
          "90-degree rotation must keep window centered");
    r = pin_rotate_rect((RECT){1700, 900, 1920, 1040}, 140, 220, work, true);
    check(r.left >= work.left && r.right <= work.right && r.top >= work.top && r.bottom <= work.bottom,
          "Single-monitor rotation near edge must clamp into work area");
    r = pin_rotate_rect((RECT){100, 100, 2100, 400}, 2200, 1400, work, true);
    check(r.left <= work.left && r.right >= work.right && r.top <= work.top && r.bottom >= work.bottom,
          "Oversized pin rotation must span work area without CLAMPI inversion");
    RECT neg = {-1920, 0, 0, 1040};
    r = pin_rotate_rect((RECT){-300, 100, -20, 200}, 100, 280, neg, true);
    check(r.left >= neg.left && r.right <= neg.right && r.top >= neg.top && r.bottom <= neg.bottom,
          "Negative-coordinate secondary monitor clamp failed");
    r = pin_rotate_rect((RECT){-100, 200, 300, 300}, 100, 400, work, false);
    check(r.left == 50 && r.top == 50 && r.right == 150 && r.bottom == 450,
          "Multi-monitor spanning rotation must preserve center without snapping inward");
}

int wmain(int argc, WCHAR **argv)
{
    scaled_strokes();
    xform_pixels();
    xform_rect();
    gaps();
    unicode_text();
    rows();
    heading();
    cards(false);
    cards(true);
    rotated();
    malformed();
    char msg[80];
    DWORD n;
    int len = wsprintfA(msg, "%d pin text checks, %d failures\r\n", checks, failures);
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), msg, len, &n, NULL);
    return failures != 0;
}
