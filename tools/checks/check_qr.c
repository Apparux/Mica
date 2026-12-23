/* Standalone zero-CRT verification suite for src/shared/qr. */
#include "core/common.h"
#include "shared/qr/qr.h"

enum {
    QRG_EC_L = 0,
    QRG_EC_M = 1,
    QRG_EC_Q = 2,
    QRG_EC_H = 3,
    QRG_MAX_SIZE = 57,
};

typedef struct {
    int version;
    int size;
    uint8_t mod[QRG_MAX_SIZE * QRG_MAX_SIZE];
} QrGenMat;

bool qr_gen_encode_bytes(const uint8_t *data, int len, int ecl, int min_ver, int mask,
                         bool emit_utf8_eci, QrGenMat *out);
bool qr_gen_encode_raw_stream(const uint8_t *stream, int data_cw, int v, int ecl, int mask, QrGenMat *out);
void qr_gen_fill_bgra(uint32_t *px, int w, int h, uint32_t color);
void qr_gen_blit_mat(const QrGenMat *m, int mod_px, int quiet_px, bool invert,
                     uint32_t *dst, int dst_w, int dst_h, int ox, int oy);
void qr_gen_rotate_90(const uint32_t *src, int w, int h, uint32_t *dst);
void qr_gen_flip_h(uint32_t *px, int w, int h);
void qr_gen_warp_perspective(const uint32_t *src, int sw, int sh,
                             uint32_t *dst, int dw, int dh,
                             float scale, float shear_x, float persp_y);
int bc_gen_c128_syms(const uint8_t *syms, int nsyms, bool corrupt_chk, uint8_t *mods, int cap);
int bc_gen_c128_b(const char *s, bool corrupt_chk, uint8_t *mods, int cap);
int bc_gen_ean13(const char *d13, bool corrupt_chk, uint8_t *mods, int cap);
int bc_gen_ean8(const char *d8, bool corrupt_chk, uint8_t *mods, int cap);
int bc_gen_c39(const char *text, uint8_t *mods, int cap);
void bc_gen_blit(const uint8_t *mods, int nmods, int mod_px, int quiet_px, int bar_h,
                 bool invert, uint32_t *dst, int dst_w, int dst_h, int ox, int oy);

static int g_checks, g_failures;

static void write_str(const char *s)
{
    DWORD n;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, (DWORD)lstrlenA(s), &n, NULL);
}

static void check(bool ok, const char *what)
{
    g_checks++;
    if (!ok) {
        g_failures++;
        write_str("FAIL: ");
        write_str(what);
        write_str("\r\n");
    }
}

static uint32_t *render_single(const QrGenMat *m, int mod_px, int quiet_px, bool invert, int *out_dim)
{
    int dim = m->size * mod_px + 2 * quiet_px;
    uint32_t *px = mem_alloc((size_t)dim * (size_t)dim * sizeof(uint32_t));
    if (!px)
        return NULL;
    qr_gen_fill_bgra(px, dim, dim, invert ? 0x000F172Au : 0x00FFFFFFu);
    qr_gen_blit_mat(m, mod_px, quiet_px, invert, px, dim, dim, 0, 0);
    *out_dim = dim;
    return px;
}

static void test_url_allowlist(void)
{
    /* Positive cases */
    check(qr_is_safe_web_url(L"https://github.com/user/repo?a=1&b=2#top"), "url allow standard https");
    check(qr_is_safe_web_url(L"http://127.0.0.1:8080/health"), "url allow http ipv4+port");
    check(qr_is_safe_web_url(L"HTTPS://Example.COM/Path"), "url allow uppercase scheme");
    check(qr_is_safe_web_url(L"http://[::1]:3000/"), "url allow ipv6 literal");
    check(qr_is_safe_web_url(L"https://sub.domain-1.org/x%20y"), "url allow percent-encoded path");

    /* Malicious / phishing / injection rejections (15+ cases) */
    static const WCHAR *const kReject[] = {
        L"",
        L"http://",
        L"https://",
        L"file:///C:/Windows/win.ini",
        L"file://attacker/share/evil.exe",
        L"FILE://localhost/c$/test",
        L"javascript:alert(1)",
        L"data:text/html,<script>alert(1)</script>",
        L"vbscript:msgbox(1)",
        L"ms-msdt:/id PCWDiagnostic",
        L"ms-officecmd:%7B%7D",
        L"search-ms:query=passwords",
        L"mailto:user@example.com",
        L"weixin://wxpay/bizpayurl?pr=123456",
        L"\\\\attacker\\share\\evil.exe",
        L"C:\\Windows\\System32\\calc.exe",
        L"https://trusted.com@evil.com/login",
        L"https://user:pass@evil.com/",
        L"https://evil.com/a b",
        L"https://evil.com/a\"b",
        L"https://evil.com/a\\b",
        L"https://evil.com/a<script>",
        L"https://evil.com/line1\r\nline2",
        L"https://evil.com/tab\there",
        L"https://evil.com/\x202E" L"exe.txt",
        L"https://evil.com/\x2066" L"spoof",
        L"https://example.com:",
        L"https://example.com:99999",
        L"https://example.com:0",
        L"https://.leadingdot.com/",
        L"https://double..dot.com/",
        L"https://bad%20host.com/",
    };
    check(!qr_is_safe_web_url(NULL), "url reject NULL");
    for (int i = 0; i < COUNTOF(kReject); i++)
        check(!qr_is_safe_web_url(kReject[i]), "url reject unsafe or phishing pattern");

    /* Reject > 2048 chars */
    WCHAR long_url[2100];
    lstrcpyW(long_url, L"https://example.com/");
    int pos = lstrlenW(long_url);
    while (pos < 2060)
        long_url[pos++] = L'a';
    long_url[pos] = 0;
    check(!qr_is_safe_web_url(long_url), "url reject >2048 chars");
}

static void test_basic_encodings(void)
{
    /* 1. Standard ASCII (Version 1, 0px tight crop = tests auto 8px quiet zone!) */
    QrGenMat m = {0};
    const char *ascii = "Mica QR v1";
    check(qr_gen_encode_bytes((const uint8_t *)ascii, lstrlenA(ascii), QRG_EC_M, 1, 0, false, &m) && m.version == 1,
          "encode ASCII v1");
    int dim = 0;
    uint32_t *px = render_single(&m, 6, 0, false, &dim);
    QrResult r = {0};
    check(px && qr_scan_bgra(px, dim, dim, dim, NULL, 4, &r) && r.count == 1 &&
          r.items[0].kind == QR_KIND_TEXT && !lstrcmpW(r.items[0].payload, L"Mica QR v1"),
          "decode ASCII v1 with 0px tight crop");
    qr_result_free(&r);
    mem_free(px);

    /* 2. UTF-8 Chinese without ECI */
    const uint8_t utf8_cn[] = "\xE6\x97\xA0\xE6\x84\x9F\xE4\xBA\x8C\xE7\xBB\xB4\xE7\xA0\x81 Mica 2026";
    check(qr_gen_encode_bytes(utf8_cn, (int)sizeof(utf8_cn) - 1, QRG_EC_Q, 1, 2, false, &m), "encode UTF-8 raw");
    px = render_single(&m, 5, 16, false, &dim);
    check(px && qr_scan_bgra(px, dim, dim, dim, NULL, 4, &r) && r.count == 1 &&
          !lstrcmpW(r.items[0].payload, L"\x65E0\x611F\x4E8C\x7EF4\x7801 Mica 2026"),
          "decode UTF-8 Chinese without ECI");
    qr_result_free(&r);
    mem_free(px);

    /* 3. UTF-8 Chinese WITH explicit ECI 26 + Version 7 (tests version info block & multi-alignment!) */
    check(qr_gen_encode_bytes(utf8_cn, (int)sizeof(utf8_cn) - 1, QRG_EC_M, 7, 3, true, &m) && m.version == 7,
          "encode UTF-8 ECI26 v7");
    px = render_single(&m, 4, 16, false, &dim);
    check(px && qr_scan_bgra(px, dim, dim, dim, NULL, 4, &r) && r.count == 1 &&
          !lstrcmpW(r.items[0].payload, L"\x65E0\x611F\x4E8C\x7EF4\x7801 Mica 2026"),
          "decode UTF-8 Chinese with ECI 26 on Version 7");
    qr_result_free(&r);
    mem_free(px);

    /* 4. Safe URL classification & host-first preview */
    const char *url = "https://github.com/MrTangLuyao/CapGo";
    check(qr_gen_encode_bytes((const uint8_t *)url, lstrlenA(url), QRG_EC_M, 1, 1, false, &m), "encode https URL");
    px = render_single(&m, 5, 12, false, &dim);
    check(px && qr_scan_bgra(px, dim, dim, dim, NULL, 4, &r) && r.count == 1 &&
          r.items[0].kind == QR_KIND_URL &&
          !lstrcmpW(r.items[0].payload, L"https://github.com/MrTangLuyao/CapGo") &&
          !wcsncmp(r.items[0].preview, L"github.com/", 11),
          "decode https URL as QR_KIND_URL with stripped-scheme preview");
    qr_result_free(&r);
    mem_free(px);

    /* 5. Malicious URI decoded as copy-only TEXT (never URL) */
    const char *evil = "file://attacker/share/dropper.exe";
    check(qr_gen_encode_bytes((const uint8_t *)evil, lstrlenA(evil), QRG_EC_M, 1, 4, false, &m), "encode file:// URI");
    px = render_single(&m, 5, 12, false, &dim);
    check(px && qr_scan_bgra(px, dim, dim, dim, NULL, 4, &r) && r.count == 1 &&
          r.items[0].kind == QR_KIND_TEXT,
          "file:// URI must classify as QR_KIND_TEXT (copy-only)");
    qr_result_free(&r);
    mem_free(px);

    /* 6. Wi-Fi QR hint classification */
    const char *wifi = "WIFI:T:WPA;S:MicaLab_5G;P:topsecret;;";
    check(qr_gen_encode_bytes((const uint8_t *)wifi, lstrlenA(wifi), QRG_EC_M, 1, 5, false, &m), "encode Wi-Fi");
    px = render_single(&m, 5, 12, false, &dim);
    check(px && qr_scan_bgra(px, dim, dim, dim, NULL, 4, &r) && r.count == 1 &&
          r.items[0].kind == QR_KIND_WIFI && !lstrcmpW(r.items[0].preview, L"Wi-Fi: MicaLab_5G") &&
          !lstrcmpW(r.items[0].payload, L"WIFI:T:WPA;S:MicaLab_5G;P:topsecret;;"),
          "Wi-Fi QR shows SSID preview and preserves full payload");
    qr_result_free(&r);
    mem_free(px);
}

static void test_robustness_and_transforms(void)
{
    QrGenMat m = {0};
    const char *txt = "https://mica.dev/qr-test";
    check(qr_gen_encode_bytes((const uint8_t *)txt, lstrlenA(txt), QRG_EC_H, 3, 6, false, &m), "encode EC-H v3");

    /* 1. High-ECC partial occlusion (~18% center logo block) */
    int dim = 0;
    uint32_t *px = render_single(&m, 8, 20, false, &dim);
    int c0 = dim / 2 - dim / 10, c1 = dim / 2 + dim / 10;
    for (int y = c0; y < c1; y++)
        for (int x = c0; x < c1; x++)
            px[(size_t)y * (size_t)dim + (size_t)x] = 0x002563EBu;
    QrResult r = {0};
    check(qr_scan_bgra(px, dim, dim, dim, NULL, 4, &r) && r.count == 1 &&
          !lstrcmpW(r.items[0].payload, L"https://mica.dev/qr-test"),
          "decode EC-H QR with center logo occlusion");
    qr_result_free(&r);
    mem_free(px);

    /* 2. Inverted (white-on-dark) QR */
    px = render_single(&m, 6, 16, true, &dim);
    check(qr_scan_bgra(px, dim, dim, dim, NULL, 4, &r) && r.count == 1 &&
          !lstrcmpW(r.items[0].payload, L"https://mica.dev/qr-test"),
          "decode inverted white-on-black QR");
    qr_result_free(&r);
    mem_free(px);

    /* 2b. Low-contrast gray QR on white card inside dark desktop (tests 2D adaptive pass) */
    {
        int cw = 520, ch = 400;
        uint32_t *lc = mem_alloc((size_t)cw * (size_t)ch * sizeof(uint32_t));
        qr_gen_fill_bgra(lc, cw, ch, 0x00181818u);
        int qpx = m.size * 5;
        int ox = 160, oy = 100;
        for (int y = -16; y < qpx + 16; y++)
            for (int x = -16; x < qpx + 16; x++)
                lc[(size_t)(oy + y) * (size_t)cw + (size_t)(ox + x)] = 0x00F0F0F0u;
        for (int y = 0; y < qpx; y++)
            for (int x = 0; x < qpx; x++)
                if (m.mod[(y / 5) * m.size + (x / 5)])
                    lc[(size_t)(oy + y) * (size_t)cw + (size_t)(ox + x)] = 0x009B9B9Bu;
        check(qr_scan_bgra(lc, cw, cw, ch, NULL, 4, &r) && r.count == 1 &&
              !lstrcmpW(r.items[0].payload, L"https://mica.dev/qr-test"),
              "decode low-contrast gray QR card inside dark desktop");
        qr_result_free(&r);

        /* 2c. Inverted white QR on dark card inside bright desktop (tests adaptive-inv pass) */
        qr_gen_fill_bgra(lc, cw, ch, 0x00F5F5F5u);
        for (int y = -16; y < qpx + 16; y++)
            for (int x = -16; x < qpx + 16; x++)
                lc[(size_t)(oy + y) * (size_t)cw + (size_t)(ox + x)] = 0x00282828u;
        for (int y = 0; y < qpx; y++)
            for (int x = 0; x < qpx; x++)
                if (m.mod[(y / 5) * m.size + (x / 5)])
                    lc[(size_t)(oy + y) * (size_t)cw + (size_t)(ox + x)] = 0x00DCDCDCu;
        check(qr_scan_bgra(lc, cw, cw, ch, NULL, 4, &r) && r.count == 1 &&
              !lstrcmpW(r.items[0].payload, L"https://mica.dev/qr-test"),
              "decode inverted white QR on dark card inside bright page");
        qr_result_free(&r);
        mem_free(lc);
    }

    /* 3. 90 / 180 / 270 degree rotations */
    uint32_t *cur = render_single(&m, 6, 16, false, &dim);
    uint32_t *rot = mem_alloc((size_t)dim * (size_t)dim * sizeof(uint32_t));
    for (int turn = 1; turn <= 3; turn++) {
        qr_gen_rotate_90(cur, dim, dim, rot);
        memcpy(cur, rot, (size_t)dim * (size_t)dim * sizeof(uint32_t));
        check(qr_scan_bgra(cur, dim, dim, dim, NULL, 4, &r) && r.count == 1 &&
              !lstrcmpW(r.items[0].payload, L"https://mica.dev/qr-test"),
              "decode 90/180/270 rotated QR");
        qr_result_free(&r);
    }

    /* 4. Mirrored QR must NOT decode; flipping horizontally back MUST decode! */
    qr_gen_rotate_90(cur, dim, dim, rot); /* back to 0 deg */
    memcpy(cur, rot, (size_t)dim * (size_t)dim * sizeof(uint32_t));
    qr_gen_flip_h(cur, dim, dim);
    check(!qr_scan_bgra(cur, dim, dim, dim, NULL, 4, &r) && r.count == 0,
          "mirrored QR must not falsely decode");
    qr_result_free(&r);
    qr_gen_flip_h(cur, dim, dim);
    check(qr_scan_bgra(cur, dim, dim, dim, NULL, 4, &r) && r.count == 1 &&
          !lstrcmpW(r.items[0].payload, L"https://mica.dev/qr-test"),
          "un-mirrored QR after horizontal flip must decode");
    qr_result_free(&r);

    /* 5. Mild perspective + non-integer bilinear scaling */
    int wdim = 320;
    uint32_t *warped = mem_alloc((size_t)wdim * (size_t)wdim * sizeof(uint32_t));
    qr_gen_warp_perspective(cur, dim, dim, warped, wdim, wdim, 1.13f, 0.08f, 0.14f);
    check(qr_scan_bgra(warped, wdim, wdim, wdim, NULL, 4, &r) && r.count == 1 &&
          !lstrcmpW(r.items[0].payload, L"https://mica.dev/qr-test"),
          "decode non-integer scaled + mild perspective warped QR");
    qr_result_free(&r);
    mem_free(warped);
    mem_free(rot);
    mem_free(cur);
}

typedef struct {
    const uint32_t *px;
    int w;
} RowCtx;

static void read_row_cb(void *ctx, int y, uint32_t *row_buf, int w)
{
    const RowCtx *rc = ctx;
    memcpy(row_buf, rc->px + (size_t)y * (size_t)rc->w, (size_t)w * sizeof(uint32_t));
}

static void test_multi_4k_and_safety(void)
{
    QrGenMat m1 = {0}, m2 = {0};
    qr_gen_encode_bytes((const uint8_t *)"SMALL_QR", 8, QRG_EC_M, 1, 0, false, &m1);
    qr_gen_encode_bytes((const uint8_t *)"LARGE_QR", 8, QRG_EC_M, 1, 1, false, &m2);

    /* 1. Multi-QR sorting (area desc) + duplicate payload deduplication */
    int cw = 640, ch = 360;
    uint32_t *canvas = mem_alloc((size_t)cw * (size_t)ch * sizeof(uint32_t));
    qr_gen_fill_bgra(canvas, cw, ch, 0x00F1F5F9u);
    qr_gen_blit_mat(&m1, 4, 10, false, canvas, cw, ch, 20, 40);   /* small */
    qr_gen_blit_mat(&m2, 8, 12, false, canvas, cw, ch, 200, 40);  /* large */
    qr_gen_blit_mat(&m1, 3, 10, false, canvas, cw, ch, 460, 200); /* duplicate of SMALL_QR */
    QrResult r = {0};
    check(qr_scan_bgra(canvas, cw, cw, ch, NULL, 4, &r) && r.count == 2 &&
          !lstrcmpW(r.items[0].payload, L"LARGE_QR") &&
          !lstrcmpW(r.items[1].payload, L"SMALL_QR"),
          "multi-QR sorts by area desc and deduplicates identical payloads");
    qr_result_free(&r);
    mem_free(canvas);

    /* 2. 4K large image (3840x2160) via qr_gray_snap_rows + coordinate mapping */
    int fw = 3840, fh = 2160;
    uint32_t *big = mem_alloc((size_t)fw * (size_t)fh * sizeof(uint32_t));
    qr_gen_fill_bgra(big, fw, fh, 0x00E2E8F0u);
    qr_gen_blit_mat(&m2, 12, 24, false, big, fw, fh, 2400, 1200);
    RowCtx rctx = {big, fw};
    QrGraySnap snap = {0};
    check(qr_gray_snap_rows(fw, fh, read_row_cb, &rctx, &snap) && snap.w <= 2048,
          "4K qr_gray_snap_rows produces compact downsampled snapshot");
    check(qr_scan_gray(&snap, NULL, 4, &r) && r.count == 1 &&
          !lstrcmpW(r.items[0].payload, L"LARGE_QR") &&
          r.items[0].bounds.left >= 2300 && r.items[0].bounds.top >= 1100 &&
          r.items[0].bounds.right <= 2800 && r.items[0].bounds.bottom <= 1600,
          "4K image decodes QR and maps bounds back to 4K coords");
    qr_result_free(&r);

    /* 3. Cancel flag immediately aborts */
    volatile LONG cancel = 1;
    check(!qr_scan_gray(&snap, &cancel, 4, &r) && r.count == 0, "cancel=1 aborts scan immediately");
    qr_gray_snap_free(&snap);
    mem_free(big);

    /* 4. Blank, high-density checkerboard DoS, tiny/invalid dims, NUL binary payload */
    int dw = 512, dh = 512;
    uint32_t *dos = mem_alloc((size_t)dw * (size_t)dh * sizeof(uint32_t));
    qr_gen_fill_bgra(dos, dw, dh, 0x00FFFFFFu);
    check(!qr_scan_bgra(dos, dw, dw, dh, NULL, 4, &r), "solid white returns false");
    for (int y = 0; y < dh; y++)
        for (int x = 0; x < dw; x++)
            dos[(size_t)y * (size_t)dw + (size_t)x] = ((x ^ y) & 1) ? 0x00000000u : 0x00FFFFFFu;
    check(!qr_scan_bgra(dos, dw, dw, dh, NULL, 4, &r), "512x512 1px checkerboard hits budget safely without crash");
    check(!qr_scan_bgra(dos, 16, 16, 16, NULL, 4, &r), "tiny 16x16 returns false");
    check(!qr_scan_bgra(NULL, 100, 100, 100, NULL, 4, &r), "NULL pixels returns false");
    check(!qr_gray_snap_bgra(dos, 20000, 20000, 20000, &snap), "oversized dims rejected");
    mem_free(dos);

    /* 5. Embedded NUL binary payload rejected cleanly */
    const uint8_t bin_nul[6] = {'A', 'B', 0, 'C', 'D', 'E'};
    QrGenMat mb = {0};
    check(qr_gen_encode_bytes(bin_nul, 6, QRG_EC_M, 1, 0, false, &mb), "encode NUL binary QR");
    int bdim = 0;
    uint32_t *bpx = render_single(&mb, 6, 12, false, &bdim);
    check(!qr_scan_bgra(bpx, bdim, bdim, bdim, NULL, 4, &r), "binary NUL payload rejected cleanly");
    mem_free(bpx);

    /* 6. Heavily corrupted QR (beyond ECC capacity) rejected cleanly */
    int cdim = 0;
    uint32_t *cpx = render_single(&m1, 6, 12, false, &cdim);
    for (int y = cdim / 3; y < cdim; y++)
        for (int x = cdim / 3; x < cdim; x++)
            cpx[(size_t)y * (size_t)cdim + (size_t)x] ^= 0x00FFFFFFu;
    check(!qr_scan_bgra(cpx, cdim, cdim, cdim, NULL, 4, &r), "unrecoverable corrupted QR rejected");
    mem_free(cpx);

    /* 7. Malformed bitstreams with valid RS ECC (invalid mode 0xF & truncated count=255) */
    uint8_t bad_mode[16] = {0xF0, 0xEC, 0x11, 0xEC, 0x11, 0xEC, 0x11, 0xEC,
                            0x11, 0xEC, 0x11, 0xEC, 0x11, 0xEC, 0x11, 0xEC};
    QrGenMat mm = {0};
    check(qr_gen_encode_raw_stream(bad_mode, 16, 1, QRG_EC_M, 0, &mm), "encode bad-mode v1");
    int mdim = 0;
    uint32_t *mpx = render_single(&mm, 6, 12, false, &mdim);
    check(!qr_scan_bgra(mpx, mdim, mdim, mdim, NULL, 4, &r), "malformed mode nibble rejected cleanly");
    mem_free(mpx);

    uint8_t bad_len[16] = {0x4F, 0xF0, 0x41, 0x42, 0x00}; /* Byte mode, cnt=255 in 16B stream */
    check(qr_gen_encode_raw_stream(bad_len, 16, 1, QRG_EC_M, 1, &mm), "encode truncated-len v1");
    mpx = render_single(&mm, 6, 12, false, &mdim);
    check(!qr_scan_bgra(mpx, mdim, mdim, mdim, NULL, 4, &r), "truncated byte count rejected without OOB");
    mem_free(mpx);
}

static uint32_t *render_bc(const uint8_t *mods, int nmods, int mod_px, int quiet_px, int bar_h,
                           bool invert, int *out_w, int *out_h)
{
    int w = nmods * mod_px + 2 * quiet_px;
    int h = bar_h + 2 * quiet_px;
    uint32_t *px = mem_alloc((size_t)w * (size_t)h * sizeof(uint32_t));
    if (!px) return NULL;
    qr_gen_fill_bgra(px, w, h, invert ? 0x00000000u : 0x00FFFFFFu);
    bc_gen_blit(mods, nmods, mod_px, quiet_px, bar_h, invert, px, w, h, 0, 0);
    *out_w = w;
    *out_h = h;
    return px;
}

static void test_bare_urls(void)
{
    WCHAR out[256];
    check(qr_format_open_url(L"https://example.com/a", out, COUNTOF(out)) &&
          !lstrcmpW(out, L"https://example.com/a"), "explicit https kept verbatim");
    check(qr_format_open_url(L"http://example.com:8080/x", out, COUNTOF(out)) &&
          !lstrcmpW(out, L"http://example.com:8080/x"), "explicit http kept verbatim");
    check(qr_format_open_url(L"www.baidu.com", out, COUNTOF(out)) &&
          !lstrcmpW(out, L"https://www.baidu.com"), "bare www.baidu.com -> https://www.baidu.com");
    check(qr_format_open_url(L"www.ecjson.com", out, COUNTOF(out)) &&
          !lstrcmpW(out, L"https://www.ecjson.com"), "bare www.ecjson.com -> https://www.ecjson.com");
    check(qr_format_open_url(L"WWW.FOO.MUSEUM:8443/p?a=1#h", out, COUNTOF(out)) &&
          !lstrcmpW(out, L"https://WWW.FOO.MUSEUM:8443/p?a=1#h"), "www. with 2..24 TLD + port/path/query/frag");
    check(qr_format_open_url(L"github.com/dark-hxx/Mica", out, COUNTOF(out)) &&
          !lstrcmpW(out, L"https://github.com/dark-hxx/Mica"), "bare allowlisted TLD com");
    check(qr_format_open_url(L"docs.example.dev/wiki/Help:Ref", out, COUNTOF(out)) &&
          !lstrcmpW(out, L"https://docs.example.dev/wiki/Help:Ref"), "bare allowlisted TLD dev with path colon");
    check(qr_format_open_url(L"www.baidu.com", NULL, 0), "validate-only mode accepts bare URL");
    check(!qr_format_open_url(L"www.baidu.com", out, 10), "buffer too small rejected");

    WCHAR *long_bare = mem_alloc(2060 * sizeof(WCHAR));
    WCHAR *long_out = mem_alloc(2060 * sizeof(WCHAR));
    if (long_bare && long_out) {
        lstrcpyW(long_bare, L"www.example.com/");
        int base = lstrlenW(long_bare);
        for (int i = base; i < 2040; i++) long_bare[i] = L'a';
        long_bare[2040] = 0;
        check(qr_format_open_url(long_bare, NULL, 0) &&
              qr_format_open_url(long_bare, long_out, 2060) && lstrlenW(long_out) == 2048,
              "2040-char bare URL passes both validate-only and format (total 2048)");
        long_bare[2040] = L'b';
        long_bare[2041] = 0;
        check(!qr_format_open_url(long_bare, NULL, 0) &&
              !qr_format_open_url(long_bare, long_out, 2060),
              "2041-char bare URL rejected consistently by validate-only and format");
    }
    mem_free(long_bare);
    mem_free(long_out);

    static const WCHAR *const kReject[] = {
        L"Mica.exe", L"config.ini", L"shot.png", L"v2.2.6", L"1.2.3", L"a.txt",
        L"www.com", L"www.foo.123", L"www.foo.a", L"-bad.com", L"bad-.com",
        L"a..b.com", L".example.com", L"example.com.", L"user@example.com",
        L"javascript:alert(1)", L"file:///C:/a.com", L"ftp://example.com",
        L"mailto:a@b.com", L"www.baidu.com/a b", L"www.baidu.com\"x",
        L"www.baidu.com\\x", L"www.baidu.com<x>", L"www.baidu.com\x202E",
        L"www.baidu.com:0", L"www.baidu.com:99999", L"foo_bar.com",
    };
    for (int i = 0; i < COUNTOF(kReject); i++)
        check(!qr_format_open_url(kReject[i], out, COUNTOF(out)), "bare URL allowlist rejects non-web / unsafe input");

    /* Bare URL QR keeps raw payload while classifying as QR_KIND_URL. */
    QrGenMat bm = {0};
    QrResult r = {0};
    check(qr_gen_encode_bytes((const uint8_t *)"www.baidu.com", 13, QRG_EC_M, 1, 2, false, &bm), "encode bare URL QR");
    int dim = 0;
    uint32_t *px = render_single(&bm, 5, 16, false, &dim);
    check(qr_scan_bgra(px, dim, dim, dim, NULL, 4, &r) && r.count == 1 &&
          r.items[0].kind == QR_KIND_URL && !r.items[0].is_barcode &&
          !lstrcmpW(r.items[0].payload, L"www.baidu.com"),
          "bare URL QR preserves raw payload and marks QR_KIND_URL");
    qr_result_free(&r);
    mem_free(px);
}

static void test_barcodes_and_false_positives(void)
{
    uint8_t mods[1024];
    QrResult r = {0};
    WCHAR open_buf[256];
    int w = 0, h = 0;

    /* 1. Code 128 Set B bare URL (www.ecjson.com) + bad checksum rejected */
    int n = bc_gen_c128_b("www.ecjson.com", false, mods, COUNTOF(mods));
    uint32_t *px = render_bc(mods, n, 2, 20, 80, false, &w, &h);
    check(n > 0 && qr_scan_bgra(px, w, w, h, NULL, 4, &r) && r.count == 1 &&
          r.items[0].is_barcode && r.items[0].kind == QR_KIND_URL &&
          !lstrcmpW(r.items[0].payload, L"www.ecjson.com") &&
          qr_format_open_url(r.items[0].payload, open_buf, COUNTOF(open_buf)) &&
          !lstrcmpW(open_buf, L"https://www.ecjson.com"),
          "Code 128 Set B decodes www.ecjson.com as openable barcode URL");
    qr_result_free(&r);

    /* 90 deg vertical & 180 deg upside-down & inverted Code 128 */
    uint32_t *rot90 = mem_alloc((size_t)w * (size_t)h * sizeof(uint32_t));
    qr_gen_rotate_90(px, w, h, rot90);
    check(qr_scan_bgra(rot90, h, h, w, NULL, 4, &r) && r.count == 1 &&
          r.items[0].is_barcode && !lstrcmpW(r.items[0].payload, L"www.ecjson.com"),
          "90 deg vertical Code 128 decodes");
    qr_result_free(&r);
    uint32_t *rot180 = mem_alloc((size_t)w * (size_t)h * sizeof(uint32_t));
    qr_gen_rotate_90(rot90, h, w, rot180);
    check(qr_scan_bgra(rot180, w, w, h, NULL, 4, &r) && r.count == 1 &&
          r.items[0].is_barcode && !lstrcmpW(r.items[0].payload, L"www.ecjson.com"),
          "180 deg upside-down Code 128 decodes");
    qr_result_free(&r);
    mem_free(rot90); mem_free(rot180); mem_free(px);

    px = render_bc(mods, n, 2, 20, 80, true, &w, &h);
    check(qr_scan_bgra(px, w, w, h, NULL, 4, &r) && r.count == 1 &&
          r.items[0].is_barcode && !lstrcmpW(r.items[0].payload, L"www.ecjson.com"),
          "inverted white-on-black Code 128 decodes");
    qr_result_free(&r); mem_free(px);

    n = bc_gen_c128_b("www.ecjson.com", true, mods, COUNTOF(mods));
    px = render_bc(mods, n, 2, 20, 80, false, &w, &h);
    check(!qr_scan_bgra(px, w, w, h, NULL, 4, &r), "Code 128 bad Mod-103 checksum rejected");
    mem_free(px);

    /* 2. Code 128 Set A, Set C, and Set B->C mixed switch */
    const uint8_t sym_a[] = {103, 'M'-32, 'I'-32, 'C'-32, 'A'-32, '-'-32, 'A'-32, '1'-32};
    n = bc_gen_c128_syms(sym_a, COUNTOF(sym_a), false, mods, COUNTOF(mods));
    px = render_bc(mods, n, 2, 20, 60, false, &w, &h);
    check(qr_scan_bgra(px, w, w, h, NULL, 4, &r) && r.count == 1 && !lstrcmpW(r.items[0].payload, L"MICA-A1"),
          "Code 128 Set A decodes MICA-A1");
    qr_result_free(&r); mem_free(px);

    const uint8_t sym_c[] = {105, 12, 34, 56, 78, 90};
    n = bc_gen_c128_syms(sym_c, COUNTOF(sym_c), false, mods, COUNTOF(mods));
    px = render_bc(mods, n, 2, 20, 60, false, &w, &h);
    check(qr_scan_bgra(px, w, w, h, NULL, 4, &r) && r.count == 1 && !lstrcmpW(r.items[0].payload, L"1234567890"),
          "Code 128 Set C decodes 1234567890");
    qr_result_free(&r); mem_free(px);

    const uint8_t sym_mix[] = {104, 'I'-32, 'D'-32, '-'-32, 99, 20, 26, 12, 18};
    n = bc_gen_c128_syms(sym_mix, COUNTOF(sym_mix), false, mods, COUNTOF(mods));
    px = render_bc(mods, n, 2, 20, 60, false, &w, &h);
    check(qr_scan_bgra(px, w, w, h, NULL, 4, &r) && r.count == 1 && !lstrcmpW(r.items[0].payload, L"ID-20261218"),
          "Code 128 Set B->C switch decodes ID-20261218");
    qr_result_free(&r); mem_free(px);

    /* 3. EAN-13, UPC-A (12 digits), EAN-8 + bad Mod-10 rejected */
    n = bc_gen_ean13("6901234567892", false, mods, COUNTOF(mods));
    px = render_bc(mods, n, 3, 24, 80, false, &w, &h);
    check(qr_scan_bgra(px, w, w, h, NULL, 4, &r) && r.count == 1 && r.items[0].is_barcode &&
          !lstrcmpW(r.items[0].payload, L"6901234567892"), "EAN-13 decodes 13 digits");
    qr_result_free(&r); mem_free(px);

    n = bc_gen_ean13("6901234567892", true, mods, COUNTOF(mods));
    px = render_bc(mods, n, 3, 24, 80, false, &w, &h);
    check(!qr_scan_bgra(px, w, w, h, NULL, 4, &r), "EAN-13 bad Mod-10 checksum rejected");
    mem_free(px);

    n = bc_gen_ean13("0036000291452", false, mods, COUNTOF(mods));
    px = render_bc(mods, n, 3, 24, 80, false, &w, &h);
    check(qr_scan_bgra(px, w, w, h, NULL, 4, &r) && r.count == 1 && r.items[0].is_barcode &&
          !lstrcmpW(r.items[0].payload, L"036000291452"), "UPC-A outputs standard 12 digits");
    qr_result_free(&r); mem_free(px);

    n = bc_gen_ean8("96385074", false, mods, COUNTOF(mods));
    px = render_bc(mods, n, 3, 24, 70, false, &w, &h);
    check(qr_scan_bgra(px, w, w, h, NULL, 4, &r) && r.count == 1 && r.items[0].is_barcode &&
          !lstrcmpW(r.items[0].payload, L"96385074"), "EAN-8 decodes 8 digits");
    qr_result_free(&r); mem_free(px);

    /* 4. Code 39 valid & too-short (<3 chars) rejected */
    n = bc_gen_c39("MICA-2026", mods, COUNTOF(mods));
    px = render_bc(mods, n, 2, 20, 70, false, &w, &h);
    check(qr_scan_bgra(px, w, w, h, NULL, 4, &r) && r.count == 1 && r.items[0].is_barcode &&
          !lstrcmpW(r.items[0].payload, L"MICA-2026"), "Code 39 decodes MICA-2026");
    qr_result_free(&r); mem_free(px);

    n = bc_gen_c39("AB", mods, COUNTOF(mods));
    px = render_bc(mods, n, 2, 20, 70, false, &w, &h);
    check(!qr_scan_bgra(px, w, w, h, NULL, 4, &r), "Code 39 < 3 chars rejected");
    mem_free(px);

    /* 5. Scaled/blurry Code 128 + mixed QR + Barcode in one image */
    n = bc_gen_c128_b("MICA-1D", false, mods, COUNTOF(mods));
    px = render_bc(mods, n, 2, 24, 70, false, &w, &h);
    int sw = (int)(w * 1.35f), sh = (int)(h * 1.35f);
    uint32_t *spx = mem_alloc((size_t)sw * (size_t)sh * sizeof(uint32_t));
    qr_gen_warp_perspective(px, w, h, spx, sw, sh, 1.35f, 0.0f, 0.0f);
    check(qr_scan_bgra(spx, sw, sw, sh, NULL, 4, &r) && r.count == 1 && !lstrcmpW(r.items[0].payload, L"MICA-1D"),
          "non-integer scaled Code 128 decodes");
    qr_result_free(&r); mem_free(spx); mem_free(px);

    QrGenMat qm = {0};
    qr_gen_encode_bytes((const uint8_t *)"https://mica.dev", 16, QRG_EC_M, 1, 2, false, &qm);
    int mw = 520, mh = 220;
    uint32_t *mix = mem_alloc((size_t)mw * (size_t)mh * sizeof(uint32_t));
    qr_gen_fill_bgra(mix, mw, mh, 0x00FFFFFFu);
    qr_gen_blit_mat(&qm, 4, 16, false, mix, mw, mh, 16, 40);
    n = bc_gen_ean13("6901234567892", false, mods, COUNTOF(mods));
    bc_gen_blit(mods, n, 2, 16, 90, false, mix, mw, mh, 200, 40);
    check(qr_scan_bgra(mix, mw, mw, mh, NULL, 4, &r) && r.count == 2 &&
          (r.items[0].is_barcode != r.items[1].is_barcode),
          "mixed QR + 1D barcode image returns both with distinct is_barcode flags");
    qr_result_free(&r); mem_free(mix);

    /* 6. Zero false positives on dense UI table grids and dense text-like stripes */
    int gw = 480, gh = 300;
    uint32_t *grid = mem_alloc((size_t)gw * (size_t)gh * sizeof(uint32_t));
    qr_gen_fill_bgra(grid, gw, gh, 0x00FFFFFFu);
    for (int y = 20; y < gh - 20; y += 24)
        for (int x = 20; x < gw - 20; x++) grid[(size_t)y * (size_t)gw + (size_t)x] = 0x00333333u;
    for (int x = 20; x < gw - 20; x += 18)
        for (int y = 20; y < gh - 20; y++) grid[(size_t)y * (size_t)gw + (size_t)x] = 0x00333333u;
    check(!qr_scan_bgra(grid, gw, gw, gh, NULL, 4, &r), "UI table grid yields 0 false positives");

    qr_gen_fill_bgra(grid, gw, gh, 0x00FFFFFFu);
    for (int row = 16; row < gh - 16; row += 18) {
        for (int dy = 0; dy < 10; dy++) {
            for (int x = 20; x < gw - 20; x++) {
                uint32_t hash = (uint32_t)((x * 2654435761u) ^ ((row + dy) * 2246822519u));
                if ((hash >> 29) < 3u)
                    grid[(size_t)(row + dy) * (size_t)gw + (size_t)x] = 0x00101010u;
            }
        }
    }
    check(!qr_scan_bgra(grid, gw, gw, gh, NULL, 4, &r), "dense text-like stripes yield 0 false positives");
    mem_free(grid);
}

int wmain(int argc, WCHAR **argv)
{
    (void)argc;
    (void)argv;
    test_url_allowlist();
    test_bare_urls();
    test_basic_encodings();
    test_robustness_and_transforms();
    test_multi_4k_and_safety();
    test_barcodes_and_false_positives();

    char summary[128];
    wsprintfA(summary, "check_qr: %d checks, %d failed\r\n", g_checks, g_failures);
    write_str(summary);
    return g_failures ? 1 : 0;
}
