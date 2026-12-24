/* Cases of check_shared: records of past captures. Packed bytes differ from system to system and are never hashed:
 * what goes in, and what comes out again, is. */
#include "shared_cases.h"
#include "shared/history/history.h"
#include "shared/platform.h"
#include <stdio.h>

/* These cases know their answers; a wrong one is told by name. */
static void must(Hash *h, bool ok, const char *what)
{
    if (!ok)
        fprintf(stderr, "history: %s\n", what);
    hash_int(h, ok);
}

static const int AREA[4] = {-61, -8, 158, 90};
static const HistoryScreen SCREENS[] = {{{0, 8, 61, 90}, 1.f}, {{61, 0, 158, 41}, 1.5f}, {{61, 41, 62, 42}, 2.25f}};
#define NSCREEN COUNTOF(SCREENS)

static POINT s_box[] = {{3, -4}, {900, 700}}, s_pen[40], s_at[] = {{12, 34}};
static WCHAR s_text[] = u"Mica 截图\n第二行 \xD83D\xDE00", s_note[] = u"note";
static const struct {
    OvAnno a;
    const WCHAR *font;
} ANNO[] = {
    {{T_RECT, 0xE5484D, 3, 12, s_box, 2, 2, NULL, 0, {5}}, u""},
    {{T_PEN, 0x30A46C, 7, 0, s_pen, COUNTOF(s_pen), 64, NULL, 0, {0}}, u""},
    {{T_TEXT, 0x0090FF, 24, 0, s_at, 1, 1, s_text, COUNTOF(s_text) - 1, {0x20000003}}, u"Microsoft YaHei UI"},
    {{T_NUMBER, 0xFFB224, 14, 0, s_box, 2, 2, s_note, COUNTOF(s_note) - 1, {9}},
     u"A font whose name is longer than the thirty-two units there are"},
};

static void fill_layout(Blob *b)
{
    history_add_layout(b, AREA, SCREENS, NSCREEN);
}

static void fill_meta(Blob *b)
{
    const RECT sel = {10, 11, 150, 88};
    for (int i = 0; i < COUNTOF(s_pen); i++)
        s_pen[i] = (POINT){i * 3, 50 - i * i % 17};
    fill_layout(b);
    history_add_scene(b, &sel, COUNTOF(ANNO));
    for (int i = 0; i < COUNTOF(ANNO); i++)
        history_add_anno(b, &ANNO[i].a, ANNO[i].font);
}

/* A picture for every monitor: a drawn one, one of noise in all four bytes, and a single pixel. */
static bool fill_pictures(HistoryPx *px)
{
    Dice d = {77};
    bool ok = true;
    for (int i = 0; i < NSCREEN; i++) {
        RECT r = SCREENS[i].rc;
        int w = r.right - r.left, hh = r.bottom - r.top;
        px[i] = (HistoryPx){mem_alloc((size_t)(w * hh) * 4), w, hh};
        ok = ok && px[i].px;
        if (px[i].px && !i)
            paint_scene(px[i].px, w, hh, 5);
        else
            for (int k = 0; px[i].px && k < w * hh; k++)
                px[i].px[k] = roll(&d);
    }
    return ok;
}

static bool open_as(const Blob *file, size_t size, const Blob *layout, Blob *meta, Img *im, int n)
{
    for (int i = 0; i < n; i++) {
        RECT r = SCREENS[i].rc;
        im[i] = (Img){.w = r.right - r.left, .h = r.bottom - r.top};
    }
    return history_unpack(file->p, size, layout->p, layout->n, meta, im, n);
}

static void meta_case(Hash *h)
{
    Blob b = {0}, layout = {0};
    fill_layout(&layout);
    fill_meta(&b);
    hash_int(h, (int64_t)b.n);
    hash_bytes(h, b.p, b.n); /* how a record lies in the file */
    RECT sel = {0};
    int n = 0;
    size_t at = layout.n;
    must(h, history_take_scene(&b, &at, &sel, &n) && n == COUNTOF(ANNO), "scene");
    hash_rect(h, sel);
    for (int i = 0; i < n; i++) {
        const OvAnno *want = &ANNO[i].a;
        OvAnno a;
        WCHAR font[HISTORY_FONT];
        bool ok = history_take_anno(&b, &at, &a, font, 100);
        must(h, ok && a.tool == want->tool && a.color == want->color && a.size == want->size && a.radius == want->radius &&
                    a.style == want->style && a.npt == want->npt && a.cap >= a.npt && a.ntext == want->ntext, "annotation");
        must(h, ok && !memcmp(a.pt, want->pt, (size_t)a.npt * sizeof *a.pt), "points");
        must(h, ok && !memcmp(font, ANNO[i].font, (size_t)MINI(u16_len(ANNO[i].font), HISTORY_FONT - 1) * sizeof *font) &&
                    u16_len(font) < HISTORY_FONT, "font");
        must(h, ok && (a.ntext ? !memcmp(a.text, want->text, (size_t)a.ntext * sizeof *a.text) && !a.text[a.ntext] : !a.text),
             "text");
        mem_free(a.pt);
        mem_free(a.text);
    }
    must(h, at == b.n, "nothing left over");
    /* Cut short anywhere, it ends without an annotation and without reading on. */
    for (size_t cut = layout.n; cut < b.n; cut++) {
        Blob part = {b.p, cut, cut, false};
        int got = 0;
        at = layout.n;
        bool ok = history_take_scene(&part, &at, &sel, &n);
        while (ok && got < n) {
            OvAnno a;
            WCHAR font[HISTORY_FONT];
            ok = history_take_anno(&part, &at, &a, font, 100);
            got += ok;
            if (!ok && (a.pt || a.text || a.npt || a.ntext))
                must(h, false, "something of a broken annotation");
            mem_free(a.pt);
            mem_free(a.text);
        }
        if (ok)
            must(h, false, "a part taken for the whole");
        hash_int(h, got);
    }
    OvAnno a;
    WCHAR font[HISTORY_FONT];
    at = layout.n + sizeof(RECT) + sizeof(int);
    for (int i = 0; i < 2; i++)
        if (history_take_anno(&b, &at, &a, font, 100)) {
            mem_free(a.pt);
            mem_free(a.text);
        }
    must(h, !history_take_anno(&b, &at, &a, font, 5), "text longer than allowed");
    blob_free(&b);
    blob_free(&layout);
}

static void file_case(Hash *h)
{
    Blob layout = {0}, meta = {0}, file = {0}, got = {0};
    HistoryPx px[NSCREEN];
    Img im[NSCREEN];
    fill_layout(&layout);
    fill_meta(&meta);
    bool ok = fill_pictures(px) && history_pack(&meta, px, NSCREEN, &file);
    must(h, ok, "pack");
    if (ok) {
        hash_bytes(h, file.p, 16); /* the head, up to the sum of what is packed */
        ok = open_as(&file, file.n, &layout, &got, im, NSCREEN);
        must(h, ok && got.n == meta.n && !memcmp(got.p, meta.p, meta.n), "unpack");
        for (int i = 0; ok && i < NSCREEN; i++) {
            must(h, im[i].w == px[i].w && im[i].h == px[i].h &&
                        !memcmp(im[i].px, px[i].px, (size_t)(px[i].w * px[i].h) * 4), "pixels");
            hash_px(h, im[i].px, (size_t)(px[i].w * px[i].h));
            img_destroy(&im[i]);
        }
        blob_free(&got);
        bool any = false; /* damaged anywhere, cut anywhere, or with something after its end */
        for (size_t i = 0; i < file.n; i++) {
            file.p[i] ^= (uint8_t)(1 + i % 255);
            any = any || open_as(&file, file.n, &layout, &got, im, NSCREEN) || got.p || im[0].px || im[1].px || im[2].px;
            file.p[i] ^= (uint8_t)(1 + i % 255);
            any = any || open_as(&file, i, &layout, &got, im, NSCREEN) || got.p;
        }
        must(h, !any, "damaged files");
        blob_add(&file, "", 1);
        must(h, !open_as(&file, file.n, &layout, &got, im, NSCREEN), "a byte too many");
        file.n--;
        must(h, !open_as(&file, file.n, &layout, &got, im, NSCREEN - 1), "a monitor less");
        layout.p[layout.n - 1] ^= 1;
        must(h, !open_as(&file, file.n, &layout, &got, im, NSCREEN), "another layout");
    }
    file.n = 0;
    px[0].w = 0;
    must(h, !history_pack(&meta, px, NSCREEN, &file), "a picture of nothing");
    for (int i = 0; i < NSCREEN; i++)
        mem_free(px[i].px);
    blob_free(&layout);
    blob_free(&meta);
    blob_free(&file);
}

static void names_case(Hash *h)
{
    static const uint64_t ids[] = {0, 1, 0x01DD93979F95D471ull, 0xFEDCBA9876543210ull, ~0ull};
    WCHAR name[HISTORY_NAME + 8];
    uint64_t v = 5;
    for (int i = 0; i < COUNTOF(ids); i++) {
        history_name(ids[i], name);
        hash_text(h, name, HISTORY_NAME);
        u16_copy(name + HISTORY_NAME - 1, u".rec", 8);
        must(h, history_name_id(name, &v) && v == ids[i], "a name there and back");
    }
    static const WCHAR *const wrong[] = {u"", u"01DD93979F95D47", u"01dd93979f95d471", u"01DD93979F95D47G.rec", u"holiday picture.rec"};
    for (int i = 0; i < COUNTOF(wrong); i++)
        must(h, !history_name_id(wrong[i], &v), "a name of another file");
    Dice d = {9};
    for (int cap = 1; cap <= 12; cap += 11) {
        uint64_t top[12];
        int n = 0;
        for (int i = 0; i < 60; i++) {
            n = history_newest(top, n, cap, (uint64_t)between(&d, 0, 1000));
            for (int k = 1; k < n; k++)
                if (top[k - 1] < top[k])
                    must(h, false, "order");
            for (int k = 0; k < n; k++)
                hash_int(h, (int64_t)top[k]);
        }
        must(h, n == cap, "how many are kept");
    }
}

const SharedCase kHistoryCases[] = {
    {"history_meta", meta_case}, {"history_file", file_case}, {"history_names", names_case},
    {NULL, NULL},
};
