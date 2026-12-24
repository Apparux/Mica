/* Cases of check_shared: whole pictures: beautifying, scaling, long screenshots, panels, codes. */
#include "shared_cases.h"
#include "shared/beautify/beautify.h"
#include "shared/detect/panels.h"
#include "shared/draw/draw.h"
#include "shared/image/pin_scale.h"
#include "shared/image/pin_xform.h"
#include "shared/image/zoom.h"
#include "shared/platform.h"
#include "shared/qr/qr.h"
#include "shared/scroll/scroll_layout.h"
#include "shared/scroll/scroll_stitch.h"

static void hash_img(Hash *h, const Img *im)
{
    img_sync();
    hash_int(h, im->w);
    hash_int(h, im->h);
    hash_px(h, im->px, (size_t)im->w * im->h);
}

static bool scene(Img *im, int w, int h)
{
    if (!img_create(im, w, h))
        return false;
    paint_scene(im->px, w, h, (uint32_t)(w * h));
    return true;
}

static void beautify(Hash *h)
{
    Img src;
    if (!scene(&src, 97, 61))
        return;
    for (int i = 0; i < BEAUTIFY_BG_COUNT * BEAUTIFY_FRAME_COUNT; i++) {
        BeautifyPrefs p = {true, i % BEAUTIFY_BG_COUNT, i % BEAUTIFY_PAD_COUNT, i / BEAUTIFY_BG_COUNT, i % 4 != 0, i % 5 != 0};
        Img out = {0};
        bool alpha = false;
        if (beautify_apply(src.px, src.w, src.w, src.h, &p, &out, &alpha))
            hash_img(h, &out);
        hash_int(h, alpha);
        img_destroy(&out);
    }
    img_destroy(&src);
}

static void scale(Hash *h)
{
    static const POINT sizes[] = {{40, 33}, {151, 87}, {200, 131}, {301, 173}, {777, 420}};
    Img src;
    PinMip mip[3] = {{0}};
    if (!scene(&src, 200, 131))
        return;
    for (int i = 0; i < COUNTOF(sizes); i++) {
        int w = sizes[i].x, ht = sizes[i].y;
        Img whole, slice;
        if (img_create(&whole, w, ht)) {
            hash_int(h, pin_resample(&src, w, ht, &whole, 0, 0));
            hash_img(h, &whole);
            hash_int(h, pin_resample_fast(&src, mip, w, ht, whole.px, w, 0, 0, w, ht));
            hash_img(h, &whole);
            img_destroy(&whole);
        }
        if (img_create(&slice, w / 2, ht / 3)) {
            hash_int(h, pin_resample(&src, w, ht, &slice, w / 4, ht / 5));
            hash_img(h, &slice);
            img_destroy(&slice);
        }
    }
    pin_mip_free(mip);
    img_destroy(&src);
}

static void turn(Hash *h)
{
    Img src, out;
    if (!scene(&src, 83, 57))
        return;
    for (int cw = 0; cw < 2; cw++)
        if (pin_img_rotate_90(&src, &out, cw)) {
            hash_img(h, &out);
            img_destroy(&out);
        }
    pin_img_flip_h(&src);
    pin_img_flip_v(&src);
    hash_img(h, &src);
    img_destroy(&src);
    Dice d = {4711};
    for (int i = 0; i < 200; i++) {
        int x = between(&d, -500, 3000), y = between(&d, -200, 1500), w = between(&d, 20, 1500), t = between(&d, 20, 1200);
        RECT now = {x, y, x + w, y + t}, work = {0, 0, 2560, 1400};
        hash_rect(h, pin_rotate_rect(now, t, w, work, i & 1));
    }
}

/* Where a pin is edited: two screens of different heights, one of them left of the origin. */
static void edit_place(Hash *h)
{
    static const RECT screens[] = {{0, 0, 1920, 1080}, {-1280, 200, 0, 1000}};
    Dice d = {8128};
    for (int i = 0; i < 400; i++) {
        int w = between(&d, 1, i % 4 ? 900 : 3400), t = between(&d, 1, i % 4 ? 700 : 1300);
        POINT at = {between(&d, -2600, 2600), between(&d, -900, 1500)}, to = {0};
        hash_int(h, pin_edit_place(w, t, at, screens, COUNTOF(screens), &to));
        hash_int(h, to.x);
        hash_int(h, to.y);
    }
}

static void zoom(Hash *h)
{
    Dice d = {90210};
    for (int i = 0; i < 200; i++) {
        int w = between(&d, 10, 4000), t = between(&d, 10, 3000);
        float z = part(&d, 1, 4), to = zoom_wheel(w, t, z, between(&d, -400, 400));
        RECT window = {100, 80, 100 + (int)((float)w * z), 80 + (int)((float)t * z)};
        ZoomAnchor a;
        zoom_hold(&a, window, (POINT){100 + w / 3, 80 + t / 4});
        hash_about(h, to);
        for (int k = 0; k < 40 && zoom_step(w, t, &z, to, 8.3); k++)
            hash_about(h, z);
        hash_rect(h, zoom_rect(&a, w, t, to));
    }
}

/* ---- a page scrolled past a fixed header, stitched ---- */

enum { PAGE_W = 420, PAGE_H = 2600, VIEW_H = 330 };

static void paint_page(const Surf *s)
{
    Dice d = {1234567};
    d_fill(s, s->clip, 0xF8F8F8);
    for (int y = 30; y < PAGE_H; y += 26)
        for (int x = 24, words = between(&d, 1, 9); words-- && x < PAGE_W - 60;) {
            int w = between(&d, 12, 60);
            uint32_t c = roll(&d) & 0x5F5F5F;
            d_fill(s, (RECT){x, y, x + w, y + between(&d, 7, 12)}, c);
            x += w + 9;
        }
    for (int y = 300; y < PAGE_H; y += 700)
        d_disc(s, 200.f, (float)y, 60.f, 0x3070C0, 255);
}

static void scroll(Hash *h)
{
    static const int steps[] = {0, 0, 40, 97, 150, 3, 210, 120, -60, 90, 250, 250, 180, 33, 199, 240, 110};
    ScrollState *s = &scroll_state;
    Img page;
    if (!img_create(&page, PAGE_W, PAGE_H))
        return;
    Surf from = surf_img(&page, 0, 0);
    paint_page(&from);
    memset(s, 0, sizeof *s);
    s->rc = (RECT){50, 60, 50 + PAGE_W, 60 + VIEW_H};
    s->s = 1.f;
    if (scroll_stitch_start(PAGE_W, VIEW_H)) {
        for (int i = 0, at = 0; i < COUNTOF(steps); i++) {
            RECT where;
            Img *im = scroll_frame(&where);
            at += steps[i];
            memcpy(im->px, page.px + (size_t)at * PAGE_W, (size_t)PAGE_W * VIEW_H * 4);
            Surf view = surf_img(im, 0, 0);
            d_fill(&view, (RECT){0, 0, PAGE_W, 28}, 0x224466);
            scroll_frame_done();
            hash_int(h, scroll_stitch_frame());
            hash_int(h, s->rows);
            hash_int(h, s->pos);
        }
        scroll_stitch_finish();
        hash_int(h, s->rows);
        hash_px(h, s->canvas, (size_t)PAGE_W * s->rows);
    }
    scroll_stitch_free();
    img_destroy(&page);
}

/* A page wider than its window, moved sideways: the picture grows to the right, because of the
 * first move or because the program said so. */
static void stitch_across(Hash *h, bool decided)
{
    enum { WIDE = 2400, HIGH = 700, SCREEN = 900 };
    static const int steps[] = {0, 40, 97, 150, -60, 210, 120, 3, 90, 180, 240, 110};
    ScrollState *s = &scroll_state;
    Img page;
    if (!img_create(&page, WIDE, HIGH))
        return;
    Dice d = {7654321};
    Surf from = surf_img(&page, 0, 0);
    d_fill(&from, from.clip, 0xF8F8F8);
    for (int y = 10; y < HIGH - 12; y += 26)
        for (int x = 6; x < WIDE - 70; x += between(&d, 30, 130)) {
            uint32_t c = roll(&d) & 0x5F5F5F;
            d_fill(&from, (RECT){x, y, x + between(&d, 6, 60), y + between(&d, 7, 14)}, c);
        }
    memset(s, 0, sizeof *s);
    s->rc = (RECT){150, 120, 650, 450};
    s->s = 1.f;
    if (scroll_stitch_start(500, 330)) {
        scroll_track_open(rect_isect(scroll_track_area(), (RECT){0, 0, SCREEN, HIGH}));
        if (decided)
            hash_int(h, scroll_stitch_across());
        for (int i = 0, at = 0; i < COUNTOF(steps); i++) {
            RECT where;
            Img *im = scroll_frame(&where);
            at += steps[i];
            for (int y = where.top; y < where.bottom; y++)
                memcpy(im->px + (size_t)(y - where.top) * im->w, page.px + (size_t)y * WIDE + at + where.left,
                       (size_t)(where.right - where.left) * 4);
            scroll_frame_done();
            hash_int(h, scroll_stitch_frame());
            hash_int(h, s->across);
            hash_int(h, s->rows);
            hash_int(h, s->pos);
        }
        scroll_stitch_finish();
        int w, t;
        uint32_t *px = scroll_picture(&w, &t);
        hash_int(h, w);
        hash_int(h, t);
        if (px)
            hash_px(h, px, (size_t)w * t);
        if (px && px != s->canvas)
            mem_release(px, (size_t)w * t * 4);
    }
    scroll_stitch_free();
    img_destroy(&page);
}

static void scroll_across(Hash *h) { stitch_across(h, false); }
static void scroll_across_set(Hash *h) { stitch_across(h, true); }

static void scroll_view(Hash *h)
{
    Dice d = {31337};
    RECT mon = {0, 0, 1920, 1080}, work = {0, 0, 1920, 1040};
    for (int i = 0; i < 300; i++) {
        int x = between(&d, 0, 1700), y = between(&d, 0, 900), w = between(&d, 40, 1900), t = between(&d, 40, 1000);
        float s = (float)between(&d, 4, 12) / 4.f;
        RECT rc = {x, y, MINI(1920, x + w), MINI(1080, y + t)}, bar = {rc.left, rc.bottom, rc.left + 300, rc.bottom + 40};
        ScrollViewLayout out = {{0}, 0};
        hash_int(h, scroll_view_layout(rc, mon, work, bar, 3, s, &out));
        hash_rect(h, out.rc);
        hash_int(h, out.tw);
    }
}

static void scroll_view_across(Hash *h)
{
    Dice d = {73313};
    RECT mon = {0, 0, 1920, 1080}, work = {0, 0, 1920, 1040};
    for (int i = 0; i < 300; i++) {
        int x = between(&d, 0, 1700), y = between(&d, 0, 900), w = between(&d, 40, 1900), t = between(&d, 40, 1000);
        float s = (float)between(&d, 4, 12) / 4.f;
        RECT rc = {x, y, MINI(1920, x + w), MINI(1080, y + t)}, bar = {rc.left, rc.bottom, rc.left + 300, rc.bottom + 40};
        ScrollViewLayout out = {{0}, 0};
        hash_int(h, scroll_view_layout_across(rc, mon, work, bar, 3, s, &out));
        hash_rect(h, out.rc);
        hash_int(h, out.tw);
    }
}

static void panels(Hash *h)
{
    enum { W = 900, H = 600 };
    Img im;
    if (!img_create(&im, W, H))
        return;
    Surf s = surf_img(&im, 0, 0);
    d_fill(&s, s.clip, 0xF3F4F6);
    d_fill(&s, (RECT){0, 0, 220, H}, 0x1F2937);
    for (int i = 0; i < 6; i++) {
        RECT card = {250 + i % 2 * 320, 40 + i / 2 * 180, 550 + i % 2 * 320, 200 + i / 2 * 180};
        d_fill(&s, card, 0xFFFFFF);
        d_frame(&s, card, 1, 0xC0C4CC);
        for (int k = 0; k < 3; k++)
            d_frame(&s, (RECT){card.left + 20, card.top + 20 + k * 40, card.right - 20, card.top + 48 + k * 40}, 1, 0x9098A8);
    }
    PanelTile *t = mem_alloc(sizeof *t);
    if (t) {
        *t = (PanelTile){.bits = (const uint8_t *)im.px, .pitch = W * 4, .width = W, .height = H};
        panel_detect(t);
        hash_int(h, t->list.count);
        hash_int(h, t->list.group_start);
        hash_int(h, t->list.row_start);
        for (int i = 0; i < t->list.count; i++)
            hash_rect(h, t->list.boxes[i]);
    }
    mem_free(t);
    img_destroy(&im);
}

/* Borders laid over a page with a header, round buttons and the lines of a table. */
static void cuts(Hash *h)
{
    enum { W = 640, H = 400 };
    static const RECT covers[] = {{100, 60, 220, 140}, {400, 0, 460, H}};
    Img im;
    if (!img_create(&im, W, H))
        return;
    Surf s = surf_img(&im, 0, 0);
    d_fill(&s, s.clip, 0xF3F4F7);
    d_fill(&s, (RECT){0, 0, W, 40}, 0x2C5AA4);
    d_fill(&s, (RECT){20, 60, W - 20, H - 20}, 0xFFFFFF);
    for (int x = 60; x < W - 60; x += 130)
        d_disc(&s, (float)x, 100.f, 20.f, 0x1F6FE0, 255);
    for (int y = 160; y < H - 20; y += 40)
        d_fill(&s, (RECT){20, y, W - 20, y + 1}, 0x909399);
    img_sync();
    const PanelPixels px = {(const uint8_t *)im.px, W * 4, W, H};
    for (int x = 20; x < 200; x += 5) { /* a container as high as the buttons, begun ever further right */
        const RECT r = {x, 80, x + 230, 120};
        hash_int(h, panel_cuts(&px, r, NULL, 0));
        hash_int(h, panel_cuts(&px, r, covers, COUNTOF(covers)));
    }
    Dice d = {271828};
    for (int i = 0; i < 400; i++) {
        int x = between(&d, -40, W - 20), y = between(&d, -40, H - 20);
        const RECT r = {x, y, x + between(&d, 1, W), y + between(&d, 1, H)};
        hash_int(h, panel_cuts(&px, r, covers, i % 3));
    }
    img_destroy(&im);
}

/* ---- QR codes and barcodes: check_qr_gen.c makes them ---- */

enum { QRG_MAX_SIZE = 57 };
typedef struct {
    int version, size;
    uint8_t mod[QRG_MAX_SIZE * QRG_MAX_SIZE];
} QrGenMat;
bool qr_gen_encode_bytes(const uint8_t *data, int len, int ecl, int min_ver, int mask, bool emit_utf8_eci, QrGenMat *out);
void qr_gen_blit_mat(const QrGenMat *m, int mod_px, int quiet_px, bool invert, uint32_t *dst, int dst_w, int dst_h, int ox,
                     int oy);
void qr_gen_warp_perspective(const uint32_t *src, int sw, int sh, uint32_t *dst, int dw, int dh, float scale, float shear_x,
                             float persp_y);
int bc_gen_c128_b(const char *s, bool corrupt_chk, uint8_t *mods, int cap);
void bc_gen_blit(const uint8_t *mods, int nmods, int mod_px, int quiet_px, int bar_h, bool invert, uint32_t *dst, int dst_w,
                 int dst_h, int ox, int oy);

static void hash_scan(Hash *h, const uint32_t *px, int w, int ht)
{
    QrResult found = {0};
    hash_int(h, qr_scan_bgra(px, w, w, ht, NULL, QR_MAX_ITEMS, &found));
    hash_int(h, found.count);
    for (int i = 0; i < found.count; i++) {
        hash_rect(h, found.items[i].bounds);
        hash_int(h, found.items[i].kind);
        hash_text(h, found.items[i].payload, found.items[i].payload_len);
    }
    qr_result_free(&found);
}

static void codes(Hash *h)
{
    enum { W = 420, H = 420 };
    static const char *const texts[] = {
        "https://example.org/a?b=1", "WIFI:S:guest;T:WPA;P:12345678;;", "\xE6\x88\xAA\xE5\x9B\xBE \xF0\x9F\x98\x80",
        "\xBD\xD8\xCD\xBC", /* GBK */ "A rather longer text that needs a larger code, with 0123456789 in it."};
    uint32_t *px = mem_alloc(W * H * 4), *bent = mem_alloc(W * H * 4);
    QrGenMat *m = mem_alloc(sizeof *m);
    uint8_t bars[400];
    for (int i = 0; px && bent && m && i < COUNTOF(texts); i++) {
        for (int k = 0; k < W * H; k++)
            px[k] = 0xFFE0E4E8u;
        if (!qr_gen_encode_bytes((const uint8_t *)texts[i], (int)strlen(texts[i]), i % 4, 1, i, false, m))
            continue;
        qr_gen_blit_mat(m, 6, 24, i & 1, px, W, H, 30, 20);
        hash_scan(h, px, W, H);
        qr_gen_warp_perspective(px, W, H, bent, W, H, .9f, .08f, .0003f);
        hash_scan(h, bent, W, H);
    }
    if (px) {
        for (int k = 0; k < W * H; k++)
            px[k] = 0xFFFFFFFFu;
        bc_gen_blit(bars, bc_gen_c128_b("MICA-2026", false, bars, COUNTOF(bars)), 2, 24, 60, false, px, W, H, 20, 100);
        hash_scan(h, px, W, H);
    }
    mem_free(m);
    mem_free(bent);
    mem_free(px);
}

const SharedCase kPictureCases[] = {
    {"beautify", beautify}, {"image_scale", scale}, {"image_turn", turn},
    {"image_edit_place", edit_place}, {"image_zoom", zoom},
    {"scroll_stitch", scroll}, {"scroll_across", scroll_across}, {"scroll_across_set", scroll_across_set}, {"scroll_view", scroll_view},
    {"scroll_view_across", scroll_view_across}, {"detect_panels", panels}, {"detect_cuts", cuts},
    {"qr_codes", codes},
    {NULL, NULL},
};
