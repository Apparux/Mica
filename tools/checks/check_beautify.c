/* Beautify presets, config compatibility, 32bpp RGBA PNG export, matte flatten, and preview check. */
#include "core/config.h"
#include "core/lang.h"
#include "shared/beautify/beautify.h"
#include "image/image.h"
#include "shared/draw/draw.h"

static int checks, failures;

static void check(bool ok, const char *what)
{
    checks++;
    if (!ok) {
        DWORD n;
        failures++;
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), "FAIL: ", 6, &n, NULL);
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), what, lstrlenA(what), &n, NULL);
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), "\r\n", 2, &n, NULL);
    }
}

void save_dialog_args(Str *cmd, int x, int y) { (void)cmd; (void)x; (void)y; }
void save_dialog_done(const WCHAR *path) { (void)path; }
void save_dialog_file(int argc, WCHAR **argv, WCHAR *file) { (void)argc; (void)argv; (void)file; }

static bool read_png_ihdr(const WCHAR *path, uint32_t *w_out, uint32_t *h_out, uint8_t *depth, uint8_t *ctype)
{
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return false;
    uint8_t hdr[32];
    DWORD rd = 0;
    BOOL ok = ReadFile(f, hdr, sizeof hdr, &rd, NULL);
    CloseHandle(f);
    if (!ok || rd < 26)
        return false;
    static const uint8_t kSig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    if (memcmp(hdr, kSig, 8) || memcmp(hdr + 12, "IHDR", 4))
        return false;
    *w_out = ((uint32_t)hdr[16] << 24) | ((uint32_t)hdr[17] << 16) | ((uint32_t)hdr[18] << 8) | hdr[19];
    *h_out = ((uint32_t)hdr[20] << 24) | ((uint32_t)hdr[21] << 16) | ((uint32_t)hdr[22] << 8) | hdr[23];
    *depth = hdr[24];
    *ctype = hdr[25];
    return true;
}

static void check_parsers_and_config(void)
{
    int v = -1;
    check(beautify_parse_preset(L"transparent", &v) && v == BEAUTIFY_BG_TRANSPARENT, "parse transparent preset");
    check(beautify_parse_preset(L"Ocean", &v) && v == BEAUTIFY_BG_OCEAN, "parse Ocean case-insensitively");
    check(beautify_parse_preset(L"violet", &v) && v == BEAUTIFY_BG_VIOLET, "parse violet preset");
    check(beautify_parse_preset(L"dawn", &v) && v == BEAUTIFY_BG_DAWN, "parse dawn preset");
    check(beautify_parse_preset(L"Aurora", &v) && v == BEAUTIFY_BG_AURORA, "parse Aurora preset");
    check(beautify_parse_preset(L"mist", &v) && v == BEAUTIFY_BG_MIST, "parse mist preset");
    check(!beautify_parse_preset(L"neon", &v) && !beautify_parse_preset(L"", &v) && !beautify_parse_preset(NULL, &v),
          "reject invalid beautify preset");
    check(beautify_parse_frame(L"none", &v) && v == BEAUTIFY_FRAME_NONE, "parse none frame");
    check(beautify_parse_frame(L"glass", &v) && v == BEAUTIFY_FRAME_GLASS, "parse glass frame");
    check(beautify_parse_frame(L"macOS", &v) && v == BEAUTIFY_FRAME_MACOS, "parse macOS frame");
    check(beautify_parse_frame(L"browser", &v) && v == BEAUTIFY_FRAME_BROWSER, "parse browser frame");
    check(beautify_parse_frame(L"stack", &v) && v == BEAUTIFY_FRAME_STACK, "parse stack frame");
    check(beautify_parse_frame(L"mbp_black", &v) && v == BEAUTIFY_FRAME_MBP_BLACK, "parse mbp_black frame");
    check(beautify_parse_frame(L"mbp-black", &v) && v == BEAUTIFY_FRAME_MBP_BLACK, "parse mbp-black alias");
    check(beautify_parse_frame(L"mbp_silver", &v) && v == BEAUTIFY_FRAME_MBP_SILVER, "parse mbp_silver frame");
    check(beautify_parse_frame(L"mbp-silver", &v) && v == BEAUTIFY_FRAME_MBP_SILVER, "parse mbp-silver alias");
    check(!beautify_parse_frame(L"iphone", &v) && !beautify_parse_frame(L"", &v) && !beautify_parse_frame(NULL, &v),
          "reject invalid frame");
    check(beautify_parse_padding(L"compact", &v) && v == BEAUTIFY_PAD_COMPACT, "parse compact pad");
    check(beautify_parse_padding(L"STANDARD", &v) && v == BEAUTIFY_PAD_STANDARD, "parse standard pad");
    check(beautify_parse_padding(L"wide", &v) && v == BEAUTIFY_PAD_WIDE, "parse wide pad");
    check(!beautify_parse_padding(L"huge", &v) && !beautify_parse_padding(NULL, &v), "reject invalid pad");

    WCHAR ini[MAX_PATH];
    config_path(ini, MAX_PATH);
    DeleteFileW(ini);

    Config c;
    config_defaults(&c);
    check(!c.beautify.enabled && c.beautify.preset == BEAUTIFY_BG_OCEAN &&
          c.beautify.padding == BEAUTIFY_PAD_COMPACT && c.beautify.frame == BEAUTIFY_FRAME_NONE &&
          c.beautify.shadow && c.beautify.round,
          "beautify defaults mismatch");
    check((c.toolbar.action_folded & (1u << TB_ACT_BEAUTIFY)) != 0,
          "beautify should default to folded inside More menu");
    check(c.toolbar.action_key[TB_ACT_BEAUTIFY].mod == (MOD_CONTROL | MOD_SHIFT) &&
          c.toolbar.action_key[TB_ACT_BEAUTIFY].vk == 'B',
          "beautify default hotkey should be Ctrl+Shift+B");

    c.beautify.enabled = true;
    c.beautify.preset = BEAUTIFY_BG_TRANSPARENT;
    c.beautify.padding = BEAUTIFY_PAD_WIDE;
    c.beautify.frame = BEAUTIFY_FRAME_MBP_BLACK;
    c.beautify.shadow = false;
    c.beautify.round = false;
    c.toolbar.action_folded &= ~(1u << TB_ACT_BEAUTIFY);
    check(config_save(&c), "config_save beautify round-trip failed");

    Config loaded;
    check(config_load(&loaded), "config_load beautify round-trip failed");
    check(loaded.beautify.enabled && loaded.beautify.preset == BEAUTIFY_BG_TRANSPARENT &&
          loaded.beautify.padding == BEAUTIFY_PAD_WIDE && loaded.beautify.frame == BEAUTIFY_FRAME_MBP_BLACK &&
          !loaded.beautify.shadow && !loaded.beautify.round &&
          !(loaded.toolbar.action_folded & (1u << TB_ACT_BEAUTIFY)),
          "config round-trip lost beautify or unfolded action state");

    WritePrivateProfileStringW(L"Mica", L"toolbar_actions", L"pin,save,translate,ocr,ocrcopy,long,rec,gif,privacy", ini);
    WritePrivateProfileStringW(L"Mica", L"toolbar_actions_more", L"translate,ocrcopy", ini);
    WritePrivateProfileStringW(L"Mica", L"beautify_padding", NULL, ini);
    config_load(&loaded);
    check(loaded.beautify.padding == BEAUTIFY_PAD_COMPACT, "missing padding should default to compact");
    check((loaded.toolbar.action_folded & (1u << TB_ACT_BEAUTIFY)) != 0 &&
          (loaded.toolbar.action_enabled & (1u << TB_ACT_BEAUTIFY)) != 0,
          "legacy INI missing beautify did not auto-fold beautify");
    DeleteFileW(ini);
}

static void check_render_and_export(void)
{
    enum { SW = 64, SH = 48 };
    uint32_t src[SW * SH];
    for (int i = 0; i < SW * SH; i++)
        src[i] = 0x00123456u; /* zero alpha byte mirrors live shot/GDI surface */

    int prev_w = 0;
    for (int pad = 0; pad < BEAUTIFY_PAD_COUNT; pad++) {
        BeautifyPrefs bp = {.enabled = true, .preset = BEAUTIFY_BG_OCEAN, .padding = pad, .shadow = true, .round = true};
        Img out = {0};
        bool alpha = true;
        check(beautify_apply(src, SW, SW, SH, &bp, &out, &alpha) && !alpha && out.px && out.w > SW && out.h > SH,
              "opaque ocean beautify_apply failed");
        check(out.w > prev_w && (out.w - SW) == (out.h - SH), "beautify padding dimensions inconsistent");
        prev_w = out.w;
        check((out.px[0] >> 24) == 255u && (out.px[out.w * out.h / 2 + out.w / 2] >> 24) == 255u,
              "opaque preset must yield full alpha");
        check((out.px[out.w * out.h / 2 + out.w / 2] & 0xFFFFFFu) == 0x123456u,
              "center pixel should preserve screenshot RGB regardless of input high byte");
        img_destroy(&out);
    }

    for (int bg = BEAUTIFY_BG_WHITE; bg < BEAUTIFY_BG_COUNT; bg++) {
        BeautifyPrefs bp = {.enabled = true, .preset = bg, .padding = BEAUTIFY_PAD_STANDARD, .shadow = true, .round = true};
        Img out = {0};
        bool alpha = true;
        check(beautify_apply(src, SW, SW, SH, &bp, &out, &alpha) && !alpha && (out.px[0] >> 24) == 255u,
              "opaque preset output mismatch");
        img_destroy(&out);
    }

    /* Transparent preset: straight alpha PNG + white matte flattening for non-PNG and Pin/Shelf */
    BeautifyPrefs tr = {.enabled = true, .preset = BEAUTIFY_BG_TRANSPARENT, .padding = BEAUTIFY_PAD_STANDARD,
                        .shadow = true, .round = true};
    Img tout = {0};
    bool has_alpha = false;
    check(beautify_apply(src, SW, SW, SH, &tr, &tout, &has_alpha) && has_alpha, "transparent beautify_apply failed");
    check(tout.px[0] == 0u, "transparent outer corner should be alpha=0");
    int pad = (tout.w - SW) / 2;
    uint32_t center = tout.px[(size_t)(pad + SH / 2) * tout.w + (pad + SW / 2)];
    check(center == 0xFF123456u, "transparent center pixel must be opaque source pixel");
    uint32_t sh_px = tout.px[(size_t)(pad + SH + 2) * tout.w + (pad + SW / 2)];
    uint32_t sh_a = sh_px >> 24;
    check(sh_a > 0u && sh_a < 255u && (sh_px & 0xFFFFFFu) == 0u,
          "transparent drop shadow should have soft black straight alpha");

    WCHAR png_path[MAX_PATH], bmp_path[MAX_PATH], exe_dir[MAX_PATH];
    GetModuleFileNameW(NULL, exe_dir, COUNTOF(exe_dir));
    WCHAR *sl = wcsrchr(exe_dir, L'\\');
    if (sl) sl[1] = 0;
    wsprintfW(png_path, L"%sbeautify_test.png", exe_dir);
    wsprintfW(bmp_path, L"%sbeautify_test.bmp", exe_dir);
    DeleteFileW(png_path);
    DeleteFileW(bmp_path);

    check(image_save_rgba(png_path, tout.px, tout.w, tout.w, tout.h), "image_save_rgba PNG failed");
    uint32_t pw = 0, ph = 0;
    uint8_t pdepth = 0, pctype = 0;
    check(read_png_ihdr(png_path, &pw, &ph, &pdepth, &pctype) &&
          (int)pw == tout.w && (int)ph == tout.h && pdepth == 8 && pctype == 6,
          "transparent PNG did not encode as 8-bit color_type=6 (32bpp RGBA)");

    check(image_save_rgba(bmp_path, tout.px, tout.w, tout.w, tout.h), "image_save_rgba BMP matte fallback failed");
    Img loaded_bmp = {0};
    check(image_load(bmp_path, &loaded_bmp) && loaded_bmp.w == tout.w && loaded_bmp.h == tout.h &&
          (loaded_bmp.px[0] & 0xFFFFFFu) == 0xFFFFFFu &&
          (loaded_bmp.px[(size_t)(pad + SH / 2) * loaded_bmp.w + (pad + SW / 2)] & 0xFFFFFFu) == 0x123456u,
          "non-PNG save did not auto-flatten transparent backdrop to white");
    img_destroy(&loaded_bmp);

    image_flatten_matte(tout.px, tout.w, tout.w, tout.h, 0xFFFFFFu);
    check(tout.px[0] == 0xFFFFFFFFu && tout.px[(size_t)(pad + SH / 2) * tout.w + (pad + SW / 2)] == 0xFF123456u,
          "image_flatten_matte failed on transparent/opaque pixels");
    img_destroy(&tout);
    DeleteFileW(png_path);
    DeleteFileW(bmp_path);

    /* Shadow off on transparent removes soft shadow */
    BeautifyPrefs tr_nosh = {.enabled = true, .preset = BEAUTIFY_BG_TRANSPARENT, .padding = BEAUTIFY_PAD_COMPACT,
                              .shadow = false, .round = false};
    Img ns = {0};
    check(beautify_apply(src, SW, SW, SH, &tr_nosh, &ns, &has_alpha) && has_alpha, "no-shadow beautify failed");
    int npad = (ns.w - SW) / 2;
    check(ns.px[(size_t)(npad + SH + 2) * ns.w + (npad + SW / 2)] == 0u, "disabled shadow should keep alpha=0 outside card");
    img_destroy(&ns);

    /* Tiny image boundary check + preview rendering */
    uint32_t tiny[12 * 12];
    for (int i = 0; i < 12 * 12; i++) tiny[i] = 0x00336699u;
    Img tiny_out = {0};
    check(beautify_apply(tiny, 12, 12, 12, &tr, &tiny_out, &has_alpha) && tiny_out.w > 12, "tiny image beautify failed");
    img_destroy(&tiny_out);

    for (int fr = 0; fr < BEAUTIFY_FRAME_COUNT; fr++) {
        BeautifyPrefs bp = {.enabled = true, .preset = BEAUTIFY_BG_AURORA, .padding = BEAUTIFY_PAD_STANDARD,
                            .frame = fr, .shadow = true, .round = true};
        Img fout = {0};
        bool fa = true;
        check(beautify_apply(src, SW, SW, SH, &bp, &fout, &fa) && !fa && fout.px && fout.w > SW && fout.h > SH,
              "frame beautify_apply failed");
        if (fr == BEAUTIFY_FRAME_NONE)
            check((fout.w - SW) == (fout.h - SH), "none frame padding mismatch");
        img_destroy(&fout);
    }

    BeautifyPrefs tr_mbp = {.enabled = true, .preset = BEAUTIFY_BG_TRANSPARENT, .padding = BEAUTIFY_PAD_STANDARD,
                            .frame = BEAUTIFY_FRAME_MBP_SILVER, .shadow = true, .round = true};
    Img tm = {0};
    bool tma = false;
    check(beautify_apply(src, SW, SW, SH, &tr_mbp, &tm, &tma) && tma && tm.px[0] == 0u,
          "transparent MBP frame failed");
    img_destroy(&tm);

    static uint32_t pv[280 * 160];
    for (int fr = 0; fr < BEAUTIFY_FRAME_COUNT; fr++) {
        BeautifyPrefs pbp = {.enabled = true, .preset = BEAUTIFY_BG_OCEAN, .padding = BEAUTIFY_PAD_STANDARD,
                             .frame = fr, .shadow = true, .round = true};
        beautify_render_preview(pv, 280, 280, 160, &pbp, fr == BEAUTIFY_FRAME_MBP_BLACK);
        check((pv[0] >> 24) == 255u && (pv[280 * 80 + 140] >> 24) == 255u, "preview frame failed");
    }
    static uint32_t swbuf[40 * 40];
    for (int bg = 0; bg < BEAUTIFY_BG_COUNT; bg++) {
        beautify_render_swatch(swbuf, 40, 40, 40, bg, false);
        check((swbuf[0] >> 24) == 255u && (swbuf[20 * 40 + 20] >> 24) == 255u, "swatch render failed");
    }
}

static void check_window_edges(void)
{
    enum { W = 320, H = 200, STRIDE = W + 3 };
    static uint32_t src[STRIDE * H];
    BeautifyPrefs bp = {.preset = BEAUTIFY_BG_TRANSPARENT, .frame = BEAUTIFY_FRAME_BROWSER, .round = true};

    /* A light captured window with a dark 2px desktop rim, then a square
     * dark graphic with an intentional white border. Only the former blends. */
    for (int square = 0; square < 2; square++) {
        uint32_t fill = square ? 0x151515 : 0xFFFFFF;
        uint32_t edge = square ? 0xFFFFFF : 0x303030;
        for (int y = 0; y < H; y++) {
            for (int x = 0; x < W; x++) {
                int dx = MINI(x, W - x - 1), dy = MINI(y, H - y - 1);
                int rx = MAXI(0, 16 - dx), ry = MAXI(0, 16 - dy);
                bool rim = dx < 2 || dy < 2 || (!square && rx * rx + ry * ry > 14 * 14);
                src[y * STRIDE + x] = rim ? edge : fill;
            }
        }
        Img out = {0};
        check(beautify_apply(src, STRIDE, W, H, &bp, &out, NULL), "browser compositing failed");
        if (!out.px)
            continue;
        int pad = (out.w - W) / 2, start = out.h - pad - H;
        uint32_t *content = out.px + start * out.w + pad;
        uint32_t want = 0xFF000000u | (square ? edge : fill);
        check(content[0] == want && content[W - 1] == want && content[H / 2 * out.w] == want &&
              content[(H - 1) * out.w + W / 2] == want, "native rim cleanup or square border preservation failed");
        uint32_t address = out.px[((pad + start) / 2) * out.w + out.w / 2];
        check(((address & 255) > 128) == !square, "browser theme followed the rim instead of the content");
        bool opaque = true;
        int bar_h = start - pad;
        for (int y = pad; y < start; y++)
            for (int x = pad + bar_h; x < pad + W - bar_h; x++)
                opaque &= (out.px[y * out.w + x] >> 24) == 255;
        check(out.px[pad * out.w + pad] == 0 && out.px[(pad + bar_h - 1) * out.w + pad] >> 24 == 255,
              "browser corner should join the card without a gap");
        check(opaque, "browser glyphs punched holes in transparent PNG");
        img_destroy(&out);

        BeautifyPrefs stack = bp;
        stack.frame = BEAUTIFY_FRAME_STACK;
        check(beautify_apply(src, STRIDE, W, H, &stack, &out, NULL), "stack compositing failed");
        if (out.px) {
            pad = (out.w - W) / 2;
            start = out.h - pad - H;
            content = out.px + start * out.w + pad;
            check(content[W / 2] == want && content[H / 2 * out.w] == want &&
                  content[H / 2 * out.w + W - 1] == want && content[(H - 1) * out.w + W / 2] == want,
                  "stack must clean a native window rim and preserve a square image border");
            uint32_t sheet = out.px[(start - 2) * out.w + out.w / 2];
            check(((sheet & 255) > 128) == !square, "stack tone should follow the capture inside its border");
            img_destroy(&out);
        }
    }

    bp.round = false;
    for (int i = 0; i < STRIDE * H; i++)
        src[i] = 0x123456;
    for (int x = 0; x < W; x++)
        src[x] = (x & 1) ? 0x1268FA : 0xF02892;
    const int widths[] = {H, W};
    for (int fr = BEAUTIFY_FRAME_MBP_BLACK; fr <= BEAUTIFY_FRAME_MBP_SILVER; fr++) {
        bp.frame = fr;
        for (int i = 0; i < COUNTOF(widths); i++) {
            int width = widths[i];
            Img out = {0};
            check(beautify_apply(src, STRIDE, width, H, &bp, &out, NULL), "laptop compositing failed");
            if (!out.px)
                continue;
            int first = 0;
            while (first < out.w * out.h && out.px[first] != 0xFFF02892u)
                first++;
            bool fits = first >= out.w && first % out.w + width <= out.w && first / out.w + H <= out.h;
            bool same = fits;
            for (int y = 0; y < H && same; y++)
                for (int x = 0; x < width; x++)
                    same &= out.px[first + y * out.w + x] == (0xFF000000u | src[y * STRIDE + x]);
            check(same, "laptop notch obscured or rescaled capture content");
            if (width == W)
                check(fits && out.px[first - out.w + 32] == 0xFF123456u && out.px[first - out.w + 33] == 0xFF123456u,
                      "camera safe area duplicated the first scanline");
            else
                check(fits && first % out.w > (out.w - width) / 2 - 2 && first % out.w <= (out.w - width) / 2 &&
                      out.w * 10 > out.h * 13, "square capture should be centered in a landscape laptop");
            img_destroy(&out);
        }
    }
    bp.frame = BEAUTIFY_FRAME_BROWSER;
    Img tiny = {0};
    check(beautify_apply(src, STRIDE, 12, 12, &bp, &tiny, NULL), "tiny browser export failed");
    if (tiny.px) {
        int pad = (tiny.w - 12) / 2;
        bool clear = true;
        for (int y = 0; y < tiny.h; y++)
            for (int x = 0; x < tiny.w; x++)
                if (x < pad || x >= pad + 12)
                    clear &= tiny.px[y * tiny.w + x] == 0;
        check(clear, "browser controls overflowed the frame");
        img_destroy(&tiny);
    }
}

static void check_stack_layers(void)
{
    enum { W = 321, H = 240 };
    static uint32_t src[W * H];
    BeautifyPrefs bp = {.preset = BEAUTIFY_BG_TRANSPARENT, .frame = BEAUTIFY_FRAME_STACK};
    for (int round = 0; round <= 1; round++) {
        bp.round = round;
        Img out = {0};
        check(beautify_apply(src, W, W, H, &bp, &out, NULL), "transparent stack failed");
        if (!out.px)
            continue;
        int pad = (out.w - W) / 2, front = out.h - pad - H, mid = out.w / 2;
        uint32_t *back = out.px + (pad + 2) * out.w;
        uint32_t *next = out.px + (front - 2) * out.w;
        check((back[mid] >> 24) > 0 && (back[mid] >> 24) < (next[mid] >> 24) && (next[mid] >> 24) < 255,
              "stack layers should become more opaque toward the front");
        int shoulder = pad + W / 16;
        check(!back[shoulder] && next[shoulder] == next[mid], "back sheet showed through the wider sheet");
        bool symmetric = true;
        for (int y = pad; y < front; y++)
            for (int x = 0; x < mid; x++)
                symmetric &= out.px[y * out.w + x] == out.px[y * out.w + out.w - 1 - x];
        check(symmetric, "odd-width stack should be centered");
        check(!out.px[(pad - 1) * out.w + mid] && !out.px[(front + H) * out.w + mid],
              "stack leaked outside the frame with shadows disabled");
        check(out.px[front * out.w + pad] == (round ? 0u : 0xFF000000u), "stack corner setting ignored");
        img_destroy(&out);
    }
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmd, int show)
{
    (void)inst;
    (void)prev;
    (void)cmd;
    (void)show;
    lang_init(NULL);
    check_parsers_and_config();
    check_render_and_export();
    check_window_edges();
    check_stack_layers();
    draw_release();

    char summary[64];
    wsprintfA(summary, "beautify checks: %d/%d passed\r\n", checks - failures, checks);
    DWORD written;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), summary, lstrlenA(summary), &written, NULL);
    return failures ? 1 : 0;
}
