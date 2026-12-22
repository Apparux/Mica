/* Exercise AI-chat overlays, healing, fuzzy fallback, and lost recovery with synthetic pixels. */
#include "scroll/scroll_stitch.c"
#include "core/util.c"
#include <stdio.h>

enum { W = 640, H = 480, TW = 128 };
static int failures, checks;

static void check(bool ok, const char *what, const char *ctx)
{
    checks++;
    if (!ok) {
        fprintf(stderr, "FAIL [%s]: %s\n", ctx, what);
        failures++;
    }
}

static uint32_t hash32(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

static void fill_solid(uint32_t *buf, int w, int h, uint32_t col)
{
    for (int i = 0; i < w * h; i++)
        buf[i] = col;
}

/* Build a realistic AI chat document with wide white margins, paragraphs, and code blocks. */
static void make_chat_doc(uint32_t *doc, int doc_h, bool dark)
{
    uint32_t bg = dark ? 0xFF212121u : 0xFFFFFFFFu;
    uint32_t fg = dark ? 0xFFE5E7EBu : 0xFF1F2937u;
    uint32_t code_bg = dark ? 0xFF171717u : 0xFFE5E7EBu;
    uint32_t code_fg = dark ? 0xFF93C5FDu : 0xFF1D4ED8u;
    fill_solid(doc, W, doc_h, bg);

    for (int y = 40; y < doc_h; y++) {
        int block = (y / 240) % 3;
        bool in_code = (block == 1) && ((y % 240) >= 30 && (y % 240) < 200);
        if (in_code) {
            for (int x = 140; x < 500; x++)
                doc[(size_t)y * W + x] = code_bg;
            int line = y % 20;
            if (line >= 4 && line < 14) {
                int len = 120 + (int)(hash32((uint32_t)(y / 20 * 31u)) % 180u);
                for (int x = 160; x < 160 + len; x++) {
                    if (((hash32((uint32_t)(y * 131 + x * 17)) & 3u) != 0))
                        doc[(size_t)y * W + x] = code_fg;
                }
            }
        } else {
            int line = y % 36;
            if (line >= 6 && line < 20) {
                int len = 140 + (int)(hash32((uint32_t)(y / 36 * 53u)) % 200u);
                for (int x = 140; x < 140 + len; x++) {
                    if (((hash32((uint32_t)(y * 97 + x * 29)) & 3u) != 0))
                        doc[(size_t)y * W + x] = fg;
                }
            }
        }
    }
}

/* Build a sparse wide-margin document (>55% pure white margins & gaps). */
static void make_sparse_doc(uint32_t *doc, int doc_h)
{
    fill_solid(doc, W, doc_h, 0xFFFFFFFFu);
    for (int y = 0; y < doc_h; y++) {
        int line = y % 44;
        if (line >= 10 && line < 24) {
            int len = 140 + (int)(hash32((uint32_t)(y / 44 * 71u)) % 140u);
            for (int x = 180; x < 180 + len; x++) {
                if ((hash32((uint32_t)(y * 101 + x * 19)) & 3u) != 0)
                    doc[(size_t)y * W + x] = 0xFF111827u;
            }
        }
    }
}

static uint32_t blend_px(uint32_t dst, uint32_t src, int alpha)
{
    int inv = 255 - alpha;
    uint32_t r = (((dst >> 16) & 0xFFu) * (uint32_t)inv + ((src >> 16) & 0xFFu) * (uint32_t)alpha + 127u) / 255u;
    uint32_t g = (((dst >> 8) & 0xFFu) * (uint32_t)inv + ((src >> 8) & 0xFFu) * (uint32_t)alpha + 127u) / 255u;
    uint32_t b = ((dst & 0xFFu) * (uint32_t)inv + (src & 0xFFu) * (uint32_t)alpha + 127u) / 255u;
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

static void render_chat_frame(const uint32_t *doc, int doc_h, int at, int tick_idx,
                              bool show_jump, bool dark, bool borderless_dark)
{
    for (int y = 0; y < H; y++) {
        int dy = at + y;
        if (dy >= 0 && dy < doc_h)
            memcpy(L.shot.px + (size_t)y * W, doc + (size_t)dy * W, (size_t)W * 4);
        else
            fill_solid(L.shot.px + (size_t)y * W, W, 1, dark ? 0xFF212121u : 0xFFFFFFFFu);
    }

    /* 1. Fixed header (y = 0..39) */
    uint32_t hdr_bg = dark ? 0xFF212121u : 0xFFF8FAFCu;
    uint32_t hdr_edge = dark ? 0xFF333333u : 0xFFE2E8F0u;
    uint32_t hdr_fg = dark ? 0xFFE5E7EBu : 0xFF0F172Au;
    for (int y = 0; y < 40; y++) {
        for (int x = 0; x < W; x++)
            L.shot.px[(size_t)y * W + x] = (y == 39) ? hdr_edge : hdr_bg;
    }
    for (int y = 12; y < 28; y++) {
        for (int x = 20; x < 120; x++)
            if (((x + y) & 3) != 0) L.shot.px[(size_t)y * W + x] = hdr_fg;
        for (int x = 590; x < 620; x++)
            if (((x ^ y) & 1) == 0) L.shot.px[(size_t)y * W + x] = hdr_fg;
    }

    /* 2. Floating scroll-to-bottom button (cx=320, cy=348, r=18) */
    if (show_jump) {
        uint32_t btn_bg = dark ? 0xFF2A2A2Au : 0xFFFFFFFFu;
        uint32_t btn_bd = dark ? 0xFF4B5563u : 0xFFCBD5E1u;
        uint32_t btn_fg = dark ? 0xFFF9FAFBu : 0xFF1E293Bu;
        for (int y = 328; y <= 368; y++) {
            for (int x = 300; x <= 340; x++) {
                int dx = x - 320, dy = y - 348, r2 = dx * dx + dy * dy;
                if (r2 <= 16 * 16)
                    L.shot.px[(size_t)y * W + x] = btn_bg;
                else if (r2 <= 18 * 18)
                    L.shot.px[(size_t)y * W + x] = btn_bd;
                else if (r2 <= 20 * 20)
                    L.shot.px[(size_t)y * W + x] = blend_px(L.shot.px[(size_t)y * W + x], btn_bd, 96);
            }
        }
        for (int y = 340; y <= 356; y++) {
            for (int x = 318; x <= 321; x++)
                L.shot.px[(size_t)y * W + x] = btn_fg;
            if (y >= 350) {
                int span = 356 - y;
                for (int x = 320 - span; x <= 320 + span; x++)
                    L.shot.px[(size_t)y * W + x] = btn_fg;
            }
        }
    }

    /* 3. Translucent fade above bottom input box (y = 380..395) */
    uint32_t fade_bg = dark ? 0xFF212121u : 0xFFFFFFFFu;
    for (int y = 380; y < 396; y++) {
        int a = (y - 380 + 1) * 15;
        for (int x = 0; x < W; x++)
            L.shot.px[(size_t)y * W + x] = blend_px(L.shot.px[(size_t)y * W + x], fade_bg, a);
    }

    /* 4. Fixed bottom input box (y = 396..479) with rounded card & blinking cursor */
    uint32_t page_bg = dark ? 0xFF212121u : 0xFFFFFFFFu;
    uint32_t card_bg = dark ? 0xFF303030u : 0xFFFFFFFFu;
    uint32_t card_bd = dark ? (borderless_dark ? 0xFF303030u : 0xFF424242u) : 0xFFD1D5DBu;
    uint32_t box_fg = dark ? 0xFFD1D5DBu : 0xFF4B5563u;
    for (int y = 396; y < H; y++) {
        for (int x = 0; x < W; x++)
            L.shot.px[(size_t)y * W + x] = page_bg;
    }
    for (int y = 396; y < 466; y++) {
        int inset = (y < 404) ? (404 - y) : (y >= 458 ? (y - 457) : 0);
        int lx = 120 + inset, rx = 520 - inset;
        for (int x = lx; x < rx; x++) {
            bool bd = (y <= 397 || y >= 464 || x <= lx + 1 || x >= rx - 2);
            L.shot.px[(size_t)y * W + x] = bd ? card_bd : card_bg;
        }
    }
    for (int y = 414; y < 428; y++) {
        for (int x = 148; x < 260; x++)
            if ((x & 3) != 0) L.shot.px[(size_t)y * W + x] = box_fg;
    }
    if ((tick_idx & 1) == 0) {
        for (int y = 412; y < 430; y++) {
            L.shot.px[(size_t)y * W + 266] = dark ? 0xFF60A5FAu : 0xFF2563EBu;
            L.shot.px[(size_t)y * W + 267] = dark ? 0xFF60A5FAu : 0xFF2563EBu;
        }
    }
    for (int y = 436; y < 454; y++) {
        for (int x = 478; x < 498; x++)
            L.shot.px[(size_t)y * W + x] = 0xFF2563EBu;
    }
    for (int y = 471; y < 476; y++) {
        for (int x = 250; x < 390; x += 2)
            L.shot.px[(size_t)y * W + x] = dark ? 0xFF9CA3AFu : 0xFF94A3B8u;
    }
}

static bool verify_thumb_matches_canvas(void)
{
    int tw = L.tw, w = L.w;
    for (int tr = 0; tr < L.trows; tr++) {
        int y0 = tr * w / tw, y1 = (tr + 1) * w / tw;
        for (int x = 0; x < tw; x++) {
            int xa = x * w / tw, xb = (x + 1) * w / tw;
            unsigned b = 0, g = 0, r = 0, n = (unsigned)((xb - xa) * (y1 - y0));
            for (int y = y0; y < y1; y++) {
                const uint32_t *p = L.canvas + (size_t)y * w;
                for (int i = xa; i < xb; i++) {
                    uint32_t v = p[i];
                    b += v & 255, g += v >> 8 & 255, r += v >> 16 & 255;
                }
            }
            uint32_t want = (r / n) << 16 | (g / n) << 8 | b / n;
            if (L.thumb[(size_t)tr * tw + x] != want)
                return false;
        }
    }
    return true;
}

static void init_thumb(uint32_t *thumb, int tcap)
{
    L.thumb = thumb;
    L.tw = TW;
    L.trows = 0;
    L.tcap = tcap;
}

static void test_ai_chat(bool dark, bool borderless_dark, const char *tag)
{
    enum { DOC_H = 1800, TCAP = (DOC_H * TW / W) + 4 };
    uint32_t *doc = mem_alloc((size_t)DOC_H * W * 4);
    uint32_t *thumb = mem_alloc((size_t)TCAP * TW * 4);
    check(scroll_stitch_start(W, H), "stitch_start", tag);
    make_chat_doc(doc, DOC_H, dark);
    init_thumb(thumb, TCAP);

    const int steps[] = {0, 20, 45, 80, 140, 260, 380, 500, 620, 740, 860, 980, 1100, 1220, 1320};
    for (int i = 0; i < COUNTOF(steps); i++) {
        bool show_jump = (steps[i] < 1320);
        render_chat_frame(doc, DOC_H, steps[i], i, show_jump, dark, borderless_dark);
        scroll_stitch_frame();
        scroll_thumb_update();
        check(!L.lost, "no lost frame during AI chat scroll", tag);
        check(L.pos == steps[i], "exact alignment at step", tag);
    }

    scroll_stitch_finish();
    scroll_thumb_update();
    check(L.rows == DOC_H, "final height equals document height", tag);

    /* Body from y=40 up to final frame's fade top (1320 + 380 = 1700) must match clean doc pixel-for-pixel. */
    int body_diff = 0;
    for (int y = 40; y < 1320 + 380; y++) {
        for (int x = 0; x < W; x++) {
            if (L.canvas[(size_t)y * W + x] != doc[(size_t)y * W + x])
                body_diff++;
        }
    }
    check(body_diff == 0, "middle body has zero floating button, fade, or input box artifacts", tag);

    /* Final footer (1320 + 396 .. 1799) must preserve the complete bottom input box once at the end. */
    int foot_diff = 0;
    for (int y = 396; y < H; y++) {
        int cy = 1320 + y;
        for (int x = 0; x < W; x++) {
            if (L.canvas[(size_t)cy * W + x] != L.shot.px[(size_t)y * W + x])
                foot_diff++;
        }
    }
    check(foot_diff == 0, "final footer preserved intact once at bottom", tag);
    check(verify_thumb_matches_canvas(), "preview thumbnail updated after healing", tag);

    scroll_stitch_free();
    mem_free(doc);
    mem_free(thumb);
}

static void test_sparse_fast_scroll(void)
{
    const char *tag = "sparse_fast_20pct";
    enum { DOC_H = 2000 };
    uint32_t *doc = mem_alloc((size_t)DOC_H * W * 4);
    check(scroll_stitch_start(W, H), "stitch_start", tag);
    make_sparse_doc(doc, DOC_H);

    const int steps[] = {0, 384, 768, 1152, 1520};
    for (int i = 0; i < COUNTOF(steps); i++) {
        memcpy(L.shot.px, doc + (size_t)steps[i] * W, (size_t)W * H * 4);
        scroll_stitch_frame();
        check(!L.lost && L.pos == steps[i], "20% overlap sparse page matches cleanly", tag);
    }
    scroll_stitch_finish();
    check(L.rows == DOC_H, "full document stitched", tag);
    int diff = 0;
    for (int i = 0; i < DOC_H * W; i++)
        if (L.canvas[i] != doc[i]) diff++;
    check(diff == 0, "canvas matches document", tag);

    scroll_stitch_free();
    mem_free(doc);
}

static void test_subpixel_jitter(void)
{
    const char *tag = "subpixel_jitter";
    enum { DOC_H = 1400 };
    uint32_t *doc = mem_alloc((size_t)DOC_H * W * 4);
    check(scroll_stitch_start(W, H), "stitch_start", tag);
    make_sparse_doc(doc, DOC_H);

    /* Moves with every remainder of 4, so no search stride can pass by luck. */
    const int steps[] = {0, 100, 221, 363, 500, 640, 801, 920};
    for (int i = 0; i < COUNTOF(steps); i++) {
        for (int y = 0; y < H; y++) {
            int dy = steps[i] + y;
            for (int x = 0; x < W; x++) {
                uint32_t c = doc[(size_t)dy * W + x];
                if (i > 0 && (c & 0xFFFFFFu) != 0xFFFFFFu) {
                    int jit = ((x + y + i) % 5) - 2; /* -2..+2 RGB jitter breaks exact strip hashes */
                    int r = CLAMPI((int)((c >> 16) & 0xFFu) + jit, 0, 255);
                    int g = CLAMPI((int)((c >> 8) & 0xFFu) + jit, 0, 255);
                    int b = CLAMPI((int)(c & 0xFFu) + jit, 0, 255);
                    c = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
                }
                L.shot.px[(size_t)y * W + x] = c;
            }
        }
        scroll_stitch_frame();
        check(!L.lost && L.pos == steps[i], "subpixel jitter matches via fuzzy fallback", tag);
    }
    scroll_stitch_finish();
    check(L.rows == DOC_H, "full document stitched despite jitter", tag);

    scroll_stitch_free();
    mem_free(doc);
}

static void test_jump_lost_and_recover(void)
{
    const char *tag = "jump_lost_recover";
    enum { DOC_H = 2000 };
    uint32_t *doc = mem_alloc((size_t)DOC_H * W * 4);
    check(scroll_stitch_start(W, H), "stitch_start", tag);
    make_sparse_doc(doc, DOC_H);

    memcpy(L.shot.px, doc, (size_t)W * H * 4);
    scroll_stitch_frame();
    memcpy(L.shot.px, doc + (size_t)100 * W, (size_t)W * H * 4);
    scroll_stitch_frame();
    int r1 = L.rows;
    if (L.lost || L.pos != 100 || r1 <= H)
        fprintf(stderr, "  diag step1: lost=%d pos=%d rows=%d\n", L.lost, L.pos, L.rows);
    check(!L.lost && L.pos == 100 && r1 > H && r1 <= 580, "initial scroll succeeds", tag);

    /* Jump past overlap on wide-margin page: must report L.lost immediately, not eat the frame. */
    memcpy(L.shot.px, doc + (size_t)750 * W, (size_t)W * H * 4);
    scroll_stitch_frame();
    if (!L.lost || L.pos != 100 || L.rows != r1)
        fprintf(stderr, "  diag step2: lost=%d pos=%d rows=%d (want rows=%d)\n", L.lost, L.pos, L.rows, r1);
    check(L.lost && L.pos == 100 && L.rows == r1, "jump past overlap triggers L.lost immediately", tag);

    /* Stationary unmatched frame keeps lost state. */
    check(!scroll_stitch_frame() && L.lost, "stationary lost frame stays lost", tag);

    /* Scroll back into overlap (at=450 overlaps 130 rows with canvas 0..r1-1). */
    memcpy(L.shot.px, doc + (size_t)450 * W, (size_t)W * H * 4);
    scroll_stitch_frame();
    if (L.lost || L.pos != 450)
        fprintf(stderr, "  diag step4: lost=%d pos=%d rows=%d\n", L.lost, L.pos, L.rows);
    check(!L.lost && L.pos == 450 && L.rows > r1 && L.rows <= 930, "scroll back into overlap recovers cleanly", tag);
    scroll_stitch_finish();
    check(L.rows == 930, "final height after recovery equals 930", tag);

    scroll_stitch_free();
    mem_free(doc);
}

static void test_stationary_animation(void)
{
    const char *tag = "stationary_anim";
    enum { DOC_H = 800 };
    uint32_t *doc = mem_alloc((size_t)DOC_H * W * 4);
    check(scroll_stitch_start(W, H), "stitch_start", tag);
    make_sparse_doc(doc, DOC_H);

    memcpy(L.shot.px, doc, (size_t)W * H * 4);
    scroll_stitch_frame();
    for (int f = 1; f <= 3; f++) {
        memcpy(L.shot.px, doc, (size_t)W * H * 4);
        uint32_t anim_c = (f & 1) ? 0xFF2563EBu : 0xFF93C5FDu;
        for (int y = 220; y < 244; y++)
            for (int x = 200; x < 224; x++)
                L.shot.px[(size_t)y * W + x] = anim_c;
        scroll_stitch_frame();
        check(!L.lost && L.pos == 0 && L.rows == H, "in-place animation keeps position without false lost", tag);
    }

    scroll_stitch_free();
    mem_free(doc);
}

static void test_rollback_after_heal(void)
{
    const char *tag = "rollback_after_heal";
    enum { DOC_H = 1400, TCAP = (DOC_H * TW / W) + 4 };
    uint32_t *doc = mem_alloc((size_t)DOC_H * W * 4);
    uint32_t *thumb = mem_alloc((size_t)TCAP * TW * 4);
    check(scroll_stitch_start(W, H), "stitch_start", tag);
    make_chat_doc(doc, DOC_H, false);
    init_thumb(thumb, TCAP);

    const int down[] = {0, 120, 260, 400, 520};
    for (int i = 0; i < COUNTOF(down); i++) {
        render_chat_frame(doc, DOC_H, down[i], i, true, false, false);
        scroll_stitch_frame();
        scroll_thumb_update();
        check(!L.lost && L.pos == down[i], "downward scroll", tag);
    }

    render_chat_frame(doc, DOC_H, 240, 5, true, false, false);
    scroll_stitch_frame();
    scroll_thumb_update();
    check(!L.lost && L.pos == 240, "scroll back trims canvas", tag);

    render_chat_frame(doc, DOC_H, 360, 6, false, false, false);
    scroll_stitch_frame();
    scroll_thumb_update();
    check(!L.lost && L.pos == 360, "scroll forward re-appends cleanly", tag);

    scroll_stitch_finish();
    scroll_thumb_update();
    check(L.rows == 840, "output height matches trimmed + re-appended end", tag);
    int body_diff = 0;
    for (int y = 40; y < 360 + 380; y++) {
        for (int x = 0; x < W; x++) {
            if (L.canvas[(size_t)y * W + x] != doc[(size_t)y * W + x])
                body_diff++;
        }
    }
    check(body_diff == 0, "body remains clean after rollback and re-append", tag);
    check(verify_thumb_matches_canvas(), "preview thumbnail matches canvas after rollback", tag);

    scroll_stitch_free();
    mem_free(doc);
    mem_free(thumb);
}

static void test_blank_margins_no_false_footer(void)
{
    const char *tag = "blank_margins_no_false_foot";
    enum { DOC_H = 1200 };
    uint32_t *doc = mem_alloc((size_t)DOC_H * W * 4);
    check(scroll_stitch_start(W, H), "stitch_start", tag);
    fill_solid(doc, W, DOC_H, 0xFFFFFFFFu);

    /* Put unique content at y=120..240, y=500..660, y=880..1040 with >=140px solid white gaps. */
    const int bands[][2] = {{120, 240}, {500, 660}, {880, 1040}};
    for (int b = 0; b < 3; b++) {
        for (int y = bands[b][0]; y < bands[b][1]; y++) {
            for (int x = 180; x < 460; x++) {
                if ((hash32((uint32_t)(y * 137 + x * 41)) & 3u) != 0)
                    doc[(size_t)y * W + x] = 0xFF1F2937u;
            }
        }
    }

    const int steps[] = {0, 40, 120, 360, 480, 720};
    for (int i = 0; i < COUNTOF(steps); i++) {
        memcpy(L.shot.px, doc + (size_t)steps[i] * W, (size_t)W * H * 4);
        scroll_stitch_frame();
        check(!L.lost && L.pos == steps[i], "scroll across large white gaps matches", tag);
        check(L.head_est == 0 && L.foot_est == 0, "blank white gaps never inflate head_est/foot_est", tag);
    }
    scroll_stitch_finish();
    check(L.rows == DOC_H, "full document height preserved", tag);

    scroll_stitch_free();
    mem_free(doc);
}

static void test_narrow_preview_upscale(void)
{
    const char *tag = "narrow_preview_upscale";
    enum { NW = 56, NH = 211, NTW = 94 };
    int tcap = NH * NTW / NW + 2;
    L.w = NW;
    L.h = NH;
    L.rows = NH;
    L.tw = NTW;
    L.tcap = tcap;
    L.trows = 0;
    L.canvas = mem_alloc((size_t)NW * NH * 4);
    L.thumb = mem_alloc((size_t)tcap * NTW * 4);
    fill_solid(L.canvas, NW, NH, 0xFFFFFFu);
    scroll_thumb_update();
    check(L.trows == (NH * NTW + NW - 1) / NW, "upscaled thumbnail covers every source row", tag);
    int holes = 0;
    for (int i = 0; i < L.trows * NTW; i++) {
        if ((L.thumb[i] & 0xFFFFFFu) != 0xFFFFFFu)
            holes++;
    }
    check(holes == 0, "upscaled thumbnail has no empty grid pixels", tag);
    mem_free(L.canvas);
    mem_free(L.thumb);
    L.canvas = NULL;
    L.thumb = NULL;
}

static bool rects_overlap(RECT a, RECT b)
{
    return a.left < b.right && a.right > b.left && a.top < b.bottom && a.bottom > b.top;
}

static void test_preview_layout_small_regions(void)
{
    const char *tag = "preview_layout_small";
    RECT mon = {0, 0, 1920, 1080};
    RECT work = {0, 0, 1920, 1032};
    ScrollViewLayout vl;

    /* 1. Narrow vertical 51x261 at 100% and 150% DPI: never upscale, full first frame fits. */
    RECT rc1 = {1000, 300, 1051, 561};
    RECT bar1 = {591, 571, 1051, 613};
    check(scroll_view_layout(rc1, mon, work, bar1, 4, 1.0f, &vl), "51x261@100% layout succeeds", tag);
    RECT well1 = scroll_view_well_s(vl.rc.right - vl.rc.left, vl.rc.bottom - vl.rc.top, 1.0f);
    int wh1 = well1.bottom - well1.top;
    check(vl.tw <= 51 && vl.tw >= 24, "51x261@100% never upscales and stays readable", tag);
    check(261 * vl.tw / 51 < wh1, "51x261@100% fits full first frame inside well", tag);
    check(!rects_overlap(vl.rc, bar1), "51x261@100% clears control bar", tag);

    RECT bar1_hi = {400, 577, 1051, 640};
    check(scroll_view_layout(rc1, mon, work, bar1_hi, 6, 1.5f, &vl), "51x261@150% layout succeeds", tag);
    RECT well1_hi = scroll_view_well_s(vl.rc.right - vl.rc.left, vl.rc.bottom - vl.rc.top, 1.5f);
    int wh1_hi = well1_hi.bottom - well1_hi.top;
    check(vl.tw <= 51 && vl.tw >= 24, "51x261@150% never upscales", tag);
    check(261 * vl.tw / 51 < wh1_hi, "51x261@150% fits full first frame inside well", tag);
    check(!rects_overlap(vl.rc, bar1_hi), "51x261@150% clears control bar", tag);

    /* 2. Minimum 32x32 at 200% DPI: expands to usable card height, 1:1 thumbnail without upscale. */
    RECT rc_min = {500, 400, 532, 432};
    RECT bar_min = {100, 452, 532, 536};
    check(scroll_view_layout(rc_min, mon, work, bar_min, 8, 2.0f, &vl), "32x32@200% layout succeeds", tag);
    RECT well_min = scroll_view_well_s(vl.rc.right - vl.rc.left, vl.rc.bottom - vl.rc.top, 2.0f);
    check(well_min.bottom - well_min.top >= 100, "32x32@200% gets usable well height", tag);
    check(vl.tw == 32, "32x32@200% stays 1:1 instead of magnifying", tag);
    check(!rects_overlap(vl.rc, bar_min), "32x32@200% clears control bar", tag);

    /* 3. Short selection near bottom-right corner where bar sits above selection. */
    RECT rc_br = {1840, 960, 1891, 1020};
    RECT bar_br = {1431, 908, 1891, 950};
    check(scroll_view_layout(rc_br, mon, work, bar_br, 4, 1.0f, &vl), "bottom-right short layout succeeds", tag);
    check(!rects_overlap(vl.rc, bar_br), "bottom-right short preview clears bar above", tag);
    check(vl.rc.bottom - vl.rc.top >= 200, "bottom-right short preview keeps full card height", tag);
    check(vl.rc.left >= mon.left && vl.rc.right <= mon.right && vl.rc.top >= mon.top && vl.rc.bottom <= mon.bottom,
          "bottom-right short preview stays on monitor", tag);

    /* 4. Normal 800x600 keeps exact full-well width and selection alignment. */
    RECT rc_norm = {400, 200, 1200, 800};
    RECT bar_norm = {740, 810, 1200, 852};
    check(scroll_view_layout(rc_norm, mon, work, bar_norm, 4, 1.0f, &vl), "800x600 layout succeeds", tag);
    RECT well_norm = scroll_view_well_s(vl.rc.right - vl.rc.left, vl.rc.bottom - vl.rc.top, 1.0f);
    check(vl.rc.top == rc_norm.top && vl.rc.bottom == rc_norm.bottom, "800x600 preserves vertical alignment", tag);
    check(vl.tw == well_norm.right - well_norm.left, "800x600 fills full well width", tag);

    /* 5. Fullscreen selection stops preview above bottom-inside toolbar. */
    RECT bar_full = {1460, 984, 1920, 1026};
    check(scroll_view_layout(mon, mon, work, bar_full, 4, 1.0f, &vl), "fullscreen layout succeeds", tag);
    check(vl.rc.bottom <= bar_full.top, "fullscreen preview stops above toolbar", tag);
}

static void test_narrow_stitch_and_preview(void)
{
    const char *tag = "narrow_stitch_preview";
    enum { NW = 51, NH = 261, DOC_H = 620 };
    RECT mon = {0, 0, 1920, 1080}, work = {0, 0, 1920, 1032};
    RECT rc = {1000, 300, 1000 + NW, 300 + NH};
    RECT bar = {591, 300 + NH + 10, 1000 + NW, 300 + NH + 52};
    ScrollViewLayout vl;
    check(scroll_view_layout(rc, mon, work, bar, 4, 1.0f, &vl), "narrow layout succeeds", tag);

    uint32_t *doc = mem_alloc((size_t)DOC_H * NW * 4);
    int tcap = (int)((int64_t)DOC_H * vl.tw / NW) + 4;
    uint32_t *thumb = mem_alloc((size_t)tcap * vl.tw * 4);
    for (int y = 0; y < DOC_H; y++) {
        for (int x = 0; x < NW; x++) {
            uint32_t h = hash32((uint32_t)(y * 131 + x * 17 + 7));
            doc[(size_t)y * NW + x] = 0xFF000000u | (h & 0xFFFFFFu);
        }
    }
    check(scroll_stitch_start(NW, NH), "narrow stitch_start", tag);
    L.thumb = thumb;
    L.tw = vl.tw;
    L.trows = 0;
    L.tcap = tcap;

    const int steps[] = {0, 70, 150, 240, 359};
    for (int i = 0; i < COUNTOF(steps); i++) {
        memcpy(L.shot.px, doc + (size_t)steps[i] * NW, (size_t)NW * NH * 4);
        scroll_stitch_frame();
        scroll_thumb_update();
        check(!L.lost && L.pos == steps[i], "narrow region aligns cleanly", tag);
    }
    scroll_stitch_finish();
    scroll_thumb_update();
    check(L.rows == DOC_H, "narrow stitched height matches document", tag);
    check(L.tw <= NW && verify_thumb_matches_canvas(), "narrow downscaled thumbnail matches canvas", tag);

    scroll_stitch_free();
    mem_free(doc);
    mem_free(thumb);
    L.thumb = NULL;
    L.tw = L.trows = L.tcap = 0;
}

/* Reproduces a 58px-wide WeChat-style strip: large solid gaps, two identical rounded blue icons,
 * and small smooth-scroll steps with subpixel jitter (must never shrink canvas or misalign). */
static void test_narrow_sparse_repeating_small_steps(void)
{
    const char *tag = "narrow_58_sparse_repeat";
    enum { NW = 58, NH = 600, DOC_H = 1400 };
    uint32_t *doc = mem_alloc((size_t)DOC_H * NW * 4);
    fill_solid(doc, NW, DOC_H, 0xFFF3F4F6u);

    /* Draw a sequence of 38x38 avatars every 110px, with two identical blue rounded squares
     * and a >200px solid blank gap near the bottom of the initial viewport. */
    const int ys[] = {24, 134, 244, 620, 730, 840, 960, 1090, 1220};
    for (int k = 0; k < COUNTOF(ys); k++) {
        int y0 = ys[k];
        bool dup_blue = (k == 1 || k == 2);
        for (int dy = 0; dy < 38; dy++) {
            for (int dx = 0; dx < 38; dx++) {
                int rx = dx < 6 ? 6 - dx : (dx >= 32 ? dx - 31 : 0);
                int ry = dy < 6 ? 6 - dy : (dy >= 32 ? dy - 31 : 0);
                if (rx * rx + ry * ry > 36)
                    continue;
                uint32_t col;
                if (dup_blue) {
                    col = ((dx >= 12 && dx <= 25 && dy >= 14 && dy <= 23) ? 0xFF93C5FDu : 0xFF1D4ED8u);
                } else {
                    uint32_t h = hash32((uint32_t)(k * 997 + dy * 37 + dx * 13));
                    col = 0xFF000000u | (h & 0xFFFFFFu);
                }
                doc[(size_t)(y0 + dy) * NW + (10 + dx)] = col;
            }
        }
    }

    check(scroll_stitch_start(NW, NH), "narrow 58x600 stitch_start", tag);
    const int steps[] = {0, 6, 14, 23, 36, 52, 74, 104, 144, 196, 260, 340, 440, 560, 680, 800};
    for (int i = 0; i < COUNTOF(steps); i++) {
        for (int y = 0; y < NH; y++) {
            int sy = steps[i] + y;
            for (int x = 0; x < NW; x++) {
                uint32_t c = doc[(size_t)sy * NW + x];
                if (i > 0 && (c & 0xFFFFFFu) != 0xF3F4F6u) {
                    int jit = ((x + y + i) % 3) - 1;
                    int r = CLAMPI((int)((c >> 16) & 0xFFu) + jit, 0, 255);
                    int g = CLAMPI((int)((c >> 8) & 0xFFu) + jit, 0, 255);
                    int b = CLAMPI((int)(c & 0xFFu) + jit, 0, 255);
                    c = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
                }
                L.shot.px[(size_t)y * NW + x] = c;
            }
        }
        scroll_stitch_frame();
        if (L.lost || L.pos != steps[i])
            fprintf(stderr, "  diag narrow step %d (want %d): lost=%d pos=%d rows=%d foot=%d\n",
                    i, steps[i], L.lost, L.pos, L.rows, L.foot_est);
        check(!L.lost && L.pos == steps[i], "narrow sparse small-step aligns cleanly", tag);
        check(L.rows >= NH + steps[i], "blank bottom never shrinks canvas mid-scroll", tag);
    }
    scroll_stitch_finish();
    check(L.rows == DOC_H, "narrow sparse final height matches document", tag);
    scroll_stitch_free();
    mem_free(doc);
}

/* Complex page with an unmasked 15% fixed sidebar + hovered row from frame 1 (breaks cold-start deadlock). */
static void test_unmasked_sidebar_and_hover(void)
{
    const char *tag = "unmasked_sidebar_hover";
    enum { DOC_H = 1200 };
    uint32_t *doc = mem_alloc((size_t)DOC_H * W * 4);
    make_chat_doc(doc, DOC_H, false);
    check(scroll_stitch_start(W, H), "stitch_start", tag);

    const int steps[] = {0, 28, 64, 112, 180, 260, 360, 480, 600, 720};
    for (int i = 0; i < COUNTOF(steps); i++) {
        memcpy(L.shot.px, doc + (size_t)steps[i] * W, (size_t)W * H * 4);
        /* 15% fixed right sidebar with textured items */
        for (int y = 0; y < H; y++) {
            for (int x = W - 96; x < W; x++) {
                bool txt = ((y % 24) >= 8 && (y % 24) < 16 && x >= W - 80 && x < W - 20 && ((x + y) & 1));
                L.shot.px[(size_t)y * W + x] = txt ? 0xFF334155u : 0xFFE2E8F0u;
            }
        }
        /* Simulated mouse-hover tint band at fixed screen y=210..242 */
        for (int y = 210; y < 242; y++) {
            for (int x = 120; x < W - 110; x++) {
                if ((L.shot.px[(size_t)y * W + x] & 0xFFFFFFu) == 0xFFFFFFu)
                    L.shot.px[(size_t)y * W + x] = 0xFFEFF6FFu;
            }
        }
        scroll_stitch_frame();
        if (L.lost || L.pos != steps[i])
            fprintf(stderr, "  diag sidebar step %d (want %d): lost=%d pos=%d rows=%d\n",
                    i, steps[i], L.lost, L.pos, L.rows);
        check(!L.lost && L.pos == steps[i], "tracks cleanly despite unmasked sidebar and hover", tag);
    }
    scroll_stitch_finish();
    check(L.rows == DOC_H, "final height matches document", tag);
    scroll_stitch_free();
    mem_free(doc);
}

int main(void)
{
    test_ai_chat(false, false, "ai_chat_light");
    test_ai_chat(true, false, "ai_chat_dark");
    test_ai_chat(true, true, "ai_chat_dark_borderless");
    test_sparse_fast_scroll();
    test_subpixel_jitter();
    test_jump_lost_and_recover();
    test_stationary_animation();
    test_rollback_after_heal();
    test_blank_margins_no_false_footer();
    test_narrow_preview_upscale();
    test_preview_layout_small_regions();
    test_narrow_stitch_and_preview();
    test_narrow_sparse_repeating_small_steps();
    test_unmasked_sidebar_and_hover();
    check(!L.canvas && !L.chash && !L.ctex && !L.csig && !L.ref_px &&
          !L.tile_stat && !L.tile_mask && !L.row_stat && !L.row_has_mask &&
          !L.csy && !L.chealed && !L.ty_bins && !L.shot.px,
          "all stitch resources freed", "cleanup");
    printf("Scroll stitch checks: %d checks, %d failures.\n", checks, failures);
    return failures ? 1 : 0;
}
