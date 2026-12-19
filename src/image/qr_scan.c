/* QR scan orchestration, ISO/IEC 18004 version database, snapshots, and URL allowlist.
 * Derived from Daniel Beer's quirc (ISC license; see res/qr-license.txt). */
#include "image/qr_internal.h"

/* ---- ISO/IEC 18004 Version 1..40 database (indexed by format EC bits: 0=M, 1=L, 2=H, 3=Q) */

static const uint8_t kEccPerBlock[4][QR_MAX_VERSION] = {
    /* 0: M */
    {10, 16, 26, 18, 24, 16, 18, 22, 22, 26,
     30, 22, 22, 24, 24, 28, 28, 26, 26, 26,
     26, 28, 28, 28, 28, 28, 28, 28, 28, 28,
     28, 28, 28, 28, 28, 28, 28, 28, 28, 28},
    /* 1: L */
    { 7, 10, 15, 20, 26, 18, 20, 24, 30, 18,
     20, 24, 26, 30, 22, 24, 28, 30, 28, 28,
     28, 28, 30, 30, 26, 28, 30, 30, 30, 30,
     30, 30, 30, 30, 30, 30, 30, 30, 30, 30},
    /* 2: H */
    {17, 28, 22, 16, 22, 28, 26, 26, 24, 28,
     24, 28, 22, 24, 24, 30, 28, 28, 26, 28,
     30, 24, 30, 30, 30, 30, 30, 30, 30, 30,
     30, 30, 30, 30, 30, 30, 30, 30, 30, 30},
    /* 3: Q */
    {13, 22, 18, 26, 18, 24, 18, 22, 20, 24,
     28, 26, 24, 20, 30, 24, 28, 28, 26, 30,
     28, 30, 30, 30, 30, 28, 30, 30, 30, 30,
     30, 30, 30, 30, 30, 30, 30, 30, 30, 30},
};

static const uint8_t kNumBlocks[4][QR_MAX_VERSION] = {
    /* 0: M */
    { 1,  1,  1,  2,  2,  4,  4,  4,  5,  5,
      5,  8,  9,  9, 10, 10, 11, 13, 14, 16,
     17, 17, 18, 20, 21, 23, 25, 26, 28, 29,
     31, 33, 35, 37, 38, 40, 43, 45, 47, 49},
    /* 1: L */
    { 1,  1,  1,  1,  1,  2,  2,  2,  2,  4,
      4,  4,  4,  4,  6,  6,  6,  6,  7,  8,
      8,  9,  9, 10, 12, 12, 12, 13, 14, 15,
     16, 17, 18, 19, 19, 20, 21, 22, 24, 25},
    /* 2: H */
    { 1,  1,  2,  4,  4,  4,  5,  6,  8,  8,
     11, 11, 16, 16, 18, 16, 19, 21, 25, 25,
     25, 34, 30, 32, 35, 37, 40, 42, 45, 48,
     51, 54, 57, 60, 63, 66, 70, 74, 77, 81},
    /* 3: Q */
    { 1,  1,  2,  2,  4,  4,  6,  6,  8,  8,
      8, 10, 12, 16, 12, 17, 16, 18, 21, 20,
     23, 23, 25, 27, 29, 34, 34, 35, 38, 40,
     43, 45, 48, 51, 53, 56, 59, 62, 65, 68},
};

int qr_version_align_coords(int version, int out[7])
{
    if (version < 2 || version > QR_MAX_VERSION)
        return 0;
    int n = version / 7 + 2;
    int step = (version == 32) ? 26 : ((version * 4 + n * 2 + 1) / (n * 2 - 2)) * 2;
    out[0] = 6;
    for (int i = n - 1, pos = version * 4 + 10; i >= 1; i--, pos -= step)
        out[i] = pos;
    return n;
}

int qr_version_total_codewords(int version)
{
    if (version < 1 || version > QR_MAX_VERSION)
        return 0;
    int s = 17 + 4 * version;
    int bits = s * s - 192 - 2 * (s - 16) - 31;
    if (version >= 7)
        bits -= 36;
    if (version >= 2) {
        int a = version / 7 + 2;
        bits -= 25 * (a * a - 3) - 10 * (a - 2);
    }
    return bits / 8;
}

bool qr_version_rs_params(int version, int ecc_level, int *ec_per_block, int *num_blocks)
{
    if (version < 1 || version > QR_MAX_VERSION || ecc_level < 0 || ecc_level > 3)
        return false;
    *ec_per_block = kEccPerBlock[ecc_level][version - 1];
    *num_blocks = kNumBlocks[ecc_level][version - 1];
    return true;
}

/* ---- Strict URL open allowlist & content classification ------------------------------- */

static bool is_bidi_char(WCHAR c)
{
    return c == 0x061Cu || c == 0x200Eu || c == 0x200Fu ||
           (c >= 0x202Au && c <= 0x202Eu) || (c >= 0x2066u && c <= 0x2069u);
}

static bool ascii_ieq_n(const WCHAR *a, const WCHAR *b, int n)
{
    for (int i = 0; i < n; i++) {
        WCHAR ca = a[i], cb = b[i];
        if (!ca || !cb)
            return false;
        if (ca >= L'A' && ca <= L'Z') ca = (WCHAR)(ca + 32);
        if (cb >= L'A' && cb <= L'Z') cb = (WCHAR)(cb + 32);
        if (ca != cb)
            return false;
    }
    return true;
}

static bool is_valid_host_char(WCHAR c)
{
    return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') ||
           (c >= L'0' && c <= L'9') || c == L'-' || c == L'.' || c == L'_' || c >= 0x80u;
}

static bool is_hex_char(WCHAR c)
{
    return (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f') || (c >= L'A' && c <= L'F');
}

static bool parse_port(const WCHAR *p, int len)
{
    if (len < 1 || len > 5)
        return false;
    int port = 0;
    for (int i = 0; i < len; i++) {
        if (p[i] < L'0' || p[i] > L'9')
            return false;
        port = port * 10 + (p[i] - L'0');
    }
    return port >= 1 && port <= 65535;
}

bool qr_is_safe_web_url(const WCHAR *s)
{
    if (!s)
        return false;
    int scheme_len = 0;
    if (ascii_ieq_n(s, L"https://", 8))
        scheme_len = 8;
    else if (ascii_ieq_n(s, L"http://", 7))
        scheme_len = 7;
    else
        return false;

    int len = 0;
    for (; s[len]; len++) {
        if (len >= 2048)
            return false;
        WCHAR c = s[len];
        if (c <= 0x20u || c == 0x7Fu || c == L'"' || c == L'\\' || c == L'<' || c == L'>' || is_bidi_char(c))
            return false;
    }
    if (len < scheme_len + 1)
        return false;

    int auth_end = scheme_len;
    while (auth_end < len && s[auth_end] != L'/' && s[auth_end] != L'?' && s[auth_end] != L'#') {
        if (s[auth_end] == L'@')
            return false; /* Block userinfo@host phishing confusion. */
        auth_end++;
    }
    if (auth_end <= scheme_len)
        return false;

    if (s[scheme_len] == L'[') {
        /* IPv6 bracketed literal host. */
        int close = scheme_len + 1;
        while (close < auth_end && s[close] != L']') {
            WCHAR c = s[close];
            if (!is_hex_char(c) && c != L':' && c != L'.')
                return false;
            close++;
        }
        if (close <= scheme_len + 1 || close >= auth_end)
            return false;
        if (close + 1 < auth_end) {
            if (s[close + 1] != L':')
                return false;
            return parse_port(s + close + 2, auth_end - (close + 2));
        }
        return true;
    }

    int host_end = scheme_len;
    while (host_end < auth_end && s[host_end] != L':')
        host_end++;
    int host_len = host_end - scheme_len;
    if (host_len < 1 || s[scheme_len] == L'.')
        return false;
    for (int i = scheme_len; i < host_end; i++) {
        if (!is_valid_host_char(s[i]))
            return false;
        if (s[i] == L'.' && i + 1 < host_end && s[i + 1] == L'.')
            return false;
    }
    if (host_end < auth_end)
        return parse_port(s + host_end + 1, auth_end - (host_end + 1));
    return true;
}

static bool is_ascii_alpha(WCHAR c)
{
    return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z');
}

static bool is_bare_label_char(WCHAR c)
{
    return is_ascii_alpha(c) || (c >= L'0' && c <= L'9') || c == L'-';
}

static bool is_allowed_bare_tld(const WCHAR *tld, int len)
{
    static const WCHAR *const kTlds[] = {
        L"com", L"cn", L"net", L"org", L"io", L"dev", L"app", L"ai", L"co", L"me",
        L"gov", L"edu", L"jp", L"uk", L"de", L"fr", L"hk", L"tw", L"cc", L"tv",
        L"top", L"xyz", L"site", L"wiki", L"gg", L"im", L"info", L"biz", L"pro", L"tech",
        L"cloud", L"online", L"store", L"shop", L"work", L"live", L"news", L"so", L"to", L"sh",
        L"us", L"eu", L"ca", L"au", L"kr", L"sg", L"ru",
    };
    for (int i = 0; i < COUNTOF(kTlds); i++) {
        if (lstrlenW(kTlds[i]) == len && ascii_ieq_n(tld, kTlds[i], len))
            return true;
    }
    return false;
}

static bool validate_bare_web_url(const WCHAR *raw, int *out_len)
{
    if (!raw || !raw[0])
        return false;
    int len = 0;
    for (; raw[len]; len++) {
        if (len >= 2048 - 8)
            return false;
        WCHAR c = raw[len];
        if (c <= 0x20u || c == 0x7Fu || c == L'"' || c == L'\\' || c == L'<' || c == L'>' || is_bidi_char(c))
            return false;
    }
    if (len < 4)
        return false;

    int auth_end = 0;
    while (auth_end < len && raw[auth_end] != L'/' && raw[auth_end] != L'?' && raw[auth_end] != L'#') {
        if (raw[auth_end] == L'@')
            return false;
        auth_end++;
    }
    if (auth_end < 4)
        return false;

    int host_end = 0;
    while (host_end < auth_end && raw[host_end] != L':')
        host_end++;
    if (host_end < auth_end && !parse_port(raw + host_end + 1, auth_end - (host_end + 1)))
        return false;
    if (host_end < 4 || raw[0] == L'.' || raw[host_end - 1] == L'.')
        return false;

    int labels = 0, tld_start = 0, tld_len = 0;
    int p = 0;
    while (p < host_end) {
        int start = p;
        while (p < host_end && raw[p] != L'.') {
            if (!is_bare_label_char(raw[p]))
                return false;
            p++;
        }
        int llen = p - start;
        if (llen < 1 || llen > 63 || raw[start] == L'-' || raw[p - 1] == L'-')
            return false;
        labels++;
        tld_start = start;
        tld_len = llen;
        if (p < host_end) {
            p++; /* skip '.' */
            if (p >= host_end)
                return false;
        }
    }
    if (labels < 2 || tld_len < 2 || tld_len > 24)
        return false;
    for (int i = 0; i < tld_len; i++) {
        if (!is_ascii_alpha(raw[tld_start + i]))
            return false;
    }

    bool starts_www = ascii_ieq_n(raw, L"www.", 4);
    if (starts_www) {
        if (labels < 3)
            return false;
    } else if (!is_allowed_bare_tld(raw + tld_start, tld_len)) {
        return false;
    }

    *out_len = len;
    return true;
}

bool qr_format_open_url(const WCHAR *raw, WCHAR *out, int out_cap)
{
    if (out && out_cap > 0)
        out[0] = 0;
    if (!raw || !raw[0])
        return false;
    if (!out && out_cap != 0)
        return false;

    if (ascii_ieq_n(raw, L"https://", 8) || ascii_ieq_n(raw, L"http://", 7)) {
        if (!qr_is_safe_web_url(raw))
            return false;
        int len = lstrlenW(raw);
        if (!out)
            return true;
        if (len + 1 > out_cap)
            return false;
        memcpy(out, raw, (size_t)(len + 1) * sizeof(WCHAR));
        return true;
    }

    int len = 0;
    if (!validate_bare_web_url(raw, &len))
        return false;
    if (!out)
        return true;
    if (8 + len + 1 > out_cap)
        return false;
    memcpy(out, L"https://", 8 * sizeof(WCHAR));
    memcpy(out + 8, raw, (size_t)(len + 1) * sizeof(WCHAR));
    if (!qr_is_safe_web_url(out)) {
        out[0] = 0;
        return false;
    }
    return true;
}

static bool extract_wifi_ssid(const WCHAR *s, WCHAR *out, int cap)
{
    if (!ascii_ieq_n(s, L"WIFI:", 5))
        return false;
    const WCHAR *p = s + 5;
    while (*p) {
        if ((p[0] == L'S' || p[0] == L's') && p[1] == L':') {
            p += 2;
            int n = 0;
            while (*p && *p != L';') {
                if (*p == L'\\' && p[1])
                    p++;
                WCHAR c = *p++;
                if (c < 0x20u || c == 0x7Fu || is_bidi_char(c))
                    continue;
                if (n < cap - 1)
                    out[n++] = c;
            }
            out[n] = 0;
            return n > 0;
        }
        while (*p && *p != L';') {
            if (*p == L'\\' && p[1])
                p++;
            p++;
        }
        if (*p == L';')
            p++;
    }
    return false;
}

static void format_preview(const WCHAR *src, QrKind kind, WCHAR out[QR_PREVIEW_CAP])
{
    out[0] = 0;
    if (kind == QR_KIND_WIFI) {
        WCHAR ssid[QR_PREVIEW_CAP];
        if (extract_wifi_ssid(src, ssid, COUNTOF(ssid))) {
            lstrcpynW(out, L"Wi-Fi: ", QR_PREVIEW_CAP);
            int pre = lstrlenW(out);
            lstrcpynW(out + pre, ssid, QR_PREVIEW_CAP - pre);
            return;
        }
    }
    const WCHAR *p = src;
    if (kind == QR_KIND_URL) {
        if (ascii_ieq_n(p, L"https://", 8))
            p += 8;
        else if (ascii_ieq_n(p, L"http://", 7))
            p += 7;
    }
    int n = 0;
    bool prev_space = true;
    for (; *p && n < QR_PREVIEW_CAP - 1; p++) {
        WCHAR c = *p;
        if (is_bidi_char(c) || c == 0x7Fu)
            continue;
        if (c == L'\r' || c == L'\n' || c == L'\t' || c == L' ') {
            if (!prev_space) {
                out[n++] = L' ';
                prev_space = true;
            }
            continue;
        }
        if (c < 0x20u)
            continue;
        out[n++] = c;
        prev_space = false;
    }
    while (n > 0 && out[n - 1] == L' ')
        n--;
    out[n] = 0;
}

/* ---- Compact grayscale snapshots & box downsampling ----------------------------------- */

static inline uint8_t bgra_to_gray(uint32_t px)
{
    uint32_t b = px & 0xFFu;
    uint32_t g = (px >> 8) & 0xFFu;
    uint32_t r = (px >> 16) & 0xFFu;
    return (uint8_t)((77u * r + 150u * g + 29u * b) >> 8);
}

static bool compute_snap_dims(int w, int h, int *sw, int *sh, int *step_out)
{
    if (w < QR_MIN_DIM || h < QR_MIN_DIM || w > QR_SRC_MAX_DIM || h > QR_SRC_MAX_DIM)
        return false;
    uint64_t pixels = (uint64_t)w * (uint64_t)h;
    if (pixels > (uint64_t)QR_SRC_MAX_PIXELS)
        return false;

    int max_dim = QR_MAX_DIM - 2 * QR_QUIET_PAD;
    int step = 1;
    while ((w / step) > max_dim || (h / step) > max_dim ||
           (uint64_t)(w / step) * (uint64_t)(h / step) > (uint64_t)QR_FULL_MAX_PIXELS) {
        step++;
    }
    int dw = w / step, dh = h / step;
    if (dw < QR_MIN_DIM || dh < QR_MIN_DIM)
        return false;
    *sw = dw;
    *sh = dh;
    *step_out = step;
    return true;
}

bool qr_gray_snap_bgra(const uint32_t *px, int stride, int w, int h, QrGraySnap *out)
{
    if (!out)
        return false;
    memset(out, 0, sizeof *out);
    if (!px || stride < w)
        return false;

    int dw, dh, step;
    if (!compute_snap_dims(w, h, &dw, &dh, &step))
        return false;
    uint8_t *gray = mem_alloc((size_t)dw * (size_t)dh);
    if (!gray)
        return false;

    if (step == 1) {
        for (int y = 0; y < dh; y++) {
            const uint32_t *src = px + (size_t)y * (size_t)stride;
            uint8_t *dst = gray + (size_t)y * (size_t)dw;
            for (int x = 0; x < dw; x++)
                dst[x] = bgra_to_gray(src[x]);
        }
    } else {
        uint32_t area = (uint32_t)step * (uint32_t)step;
        for (int y = 0; y < dh; y++) {
            uint8_t *dst = gray + (size_t)y * (size_t)dw;
            int sy0 = y * step;
            for (int x = 0; x < dw; x++) {
                uint32_t sum = 0;
                int sx0 = x * step;
                for (int dy = 0; dy < step; dy++) {
                    const uint32_t *src = px + (size_t)(sy0 + dy) * (size_t)stride + (size_t)sx0;
                    for (int dx = 0; dx < step; dx++)
                        sum += bgra_to_gray(src[dx]);
                }
                dst[x] = (uint8_t)(sum / area);
            }
        }
    }

    out->gray = gray;
    out->w = dw;
    out->h = dh;
    out->src_w = w;
    out->src_h = h;
    return true;
}

bool qr_gray_snap_rows(int w, int h, QrBgraRowFn read_row, void *ctx, QrGraySnap *out)
{
    if (!out)
        return false;
    memset(out, 0, sizeof *out);
    if (!read_row)
        return false;

    int dw, dh, step;
    if (!compute_snap_dims(w, h, &dw, &dh, &step))
        return false;
    uint8_t *gray = mem_alloc((size_t)dw * (size_t)dh);
    uint32_t *row_buf = mem_alloc((size_t)w * sizeof(uint32_t));
    uint32_t *acc = step > 1 ? mem_alloc((size_t)dw * sizeof(uint32_t)) : NULL;
    if (!gray || !row_buf || (step > 1 && !acc)) {
        mem_free(gray);
        mem_free(row_buf);
        mem_free(acc);
        return false;
    }

    if (step == 1) {
        for (int y = 0; y < dh; y++) {
            read_row(ctx, y, row_buf, w);
            uint8_t *dst = gray + (size_t)y * (size_t)dw;
            for (int x = 0; x < dw; x++)
                dst[x] = bgra_to_gray(row_buf[x]);
        }
    } else {
        uint32_t area = (uint32_t)step * (uint32_t)step;
        for (int y = 0; y < dh; y++) {
            memset(acc, 0, (size_t)dw * sizeof(uint32_t));
            int sy0 = y * step;
            for (int dy = 0; dy < step; dy++) {
                read_row(ctx, sy0 + dy, row_buf, w);
                for (int x = 0; x < dw; x++) {
                    uint32_t s = 0;
                    int sx0 = x * step;
                    for (int dx = 0; dx < step; dx++)
                        s += bgra_to_gray(row_buf[sx0 + dx]);
                    acc[x] += s;
                }
            }
            uint8_t *dst = gray + (size_t)y * (size_t)dw;
            for (int x = 0; x < dw; x++)
                dst[x] = (uint8_t)(acc[x] / area);
        }
    }

    mem_free(row_buf);
    mem_free(acc);
    out->gray = gray;
    out->w = dw;
    out->h = dh;
    out->src_w = w;
    out->src_h = h;
    return true;
}

void qr_gray_snap_free(QrGraySnap *snap)
{
    if (!snap)
        return;
    mem_free(snap->gray);
    memset(snap, 0, sizeof *snap);
}

/* ---- Payload byte-to-UTF16 conversion & result collection ----------------------------- */

static WCHAR *payload_to_wide(const QrDecoded *d, int *out_len)
{
    if (d->payload_len <= 0 || d->payload_len > QR_MAX_PAYLOAD)
        return NULL;
    for (int i = 0; i < d->payload_len; i++) {
        if (d->payload[i] == 0)
            return NULL; /* Reject binary NUL payloads. */
    }

    UINT cp = CP_UTF8;
    bool strict_utf8 = true;
    if (d->has_kanji && (d->eci == 0 || d->eci == 20)) {
        cp = 932;
        strict_utf8 = false;
    } else if (d->eci == 26) {
        cp = CP_UTF8;
    } else if (d->eci == 20) {
        cp = 932;
        strict_utf8 = false;
    } else if (d->eci == 29) {
        cp = 936;
        strict_utf8 = false;
    } else if (d->eci == 30) {
        cp = 949;
        strict_utf8 = false;
    } else if (d->eci == 3) {
        cp = 28591;
        strict_utf8 = false;
    }

    DWORD flags = (cp == CP_UTF8 || cp == 932 || cp == 936 || cp == 949) ? MB_ERR_INVALID_CHARS : 0;
    int wlen = MultiByteToWideChar(cp, flags, (const char *)d->payload, d->payload_len, NULL, 0);
    if (wlen <= 0 && strict_utf8 && d->eci == 0) {
        cp = 28591; /* ISO/IEC 18004 default Latin-1 fallback when not valid UTF-8 */
        flags = 0;
        wlen = MultiByteToWideChar(cp, flags, (const char *)d->payload, d->payload_len, NULL, 0);
    }

    WCHAR *ws = NULL;
    if (wlen > 0 && wlen <= QR_MAX_PAYLOAD) {
        ws = mem_alloc(((size_t)wlen + 1) * sizeof(WCHAR));
        if (!ws)
            return NULL;
        int got = MultiByteToWideChar(cp, flags, (const char *)d->payload, d->payload_len, ws, wlen);
        if (got <= 0) {
            mem_free(ws);
            return NULL;
        }
        wlen = got;
        ws[wlen] = 0;
    } else if (d->eci == 0 || d->eci == 3) {
        /* Direct ISO-8859-1 widening fallback if codepage 28591 is unavailable. */
        wlen = d->payload_len;
        ws = mem_alloc(((size_t)wlen + 1) * sizeof(WCHAR));
        if (!ws)
            return NULL;
        for (int i = 0; i < wlen; i++)
            ws[i] = (WCHAR)d->payload[i];
        ws[wlen] = 0;
    } else {
        return NULL;
    }

    int printable = 0;
    for (int i = 0; i < wlen; i++) {
        WCHAR c = ws[i];
        if ((c < 0x20u && c != L'\r' && c != L'\n' && c != L'\t') || c == 0x7Fu) {
            mem_free(ws);
            return NULL;
        }
        if (c > 0x20u)
            printable++;
    }
    if (printable == 0) {
        mem_free(ws);
        return NULL;
    }
    *out_len = wlen;
    return ws;
}

static RECT map_bounds(const QrCode *code, int work_w, int work_h, int src_w, int src_h)
{
    int min_x = code->corners[0].x, max_x = code->corners[0].x;
    int min_y = code->corners[0].y, max_y = code->corners[0].y;
    for (int i = 1; i < 4; i++) {
        if (code->corners[i].x < min_x) min_x = code->corners[i].x;
        if (code->corners[i].x > max_x) max_x = code->corners[i].x;
        if (code->corners[i].y < min_y) min_y = code->corners[i].y;
        if (code->corners[i].y > max_y) max_y = code->corners[i].y;
    }
    min_x = CLAMPI(min_x - QR_QUIET_PAD, 0, work_w);
    max_x = CLAMPI(max_x - QR_QUIET_PAD, 0, work_w);
    min_y = CLAMPI(min_y - QR_QUIET_PAD, 0, work_h);
    max_y = CLAMPI(max_y - QR_QUIET_PAD, 0, work_h);
    RECT r = {
        (int)((int64_t)min_x * src_w / work_w),
        (int)((int64_t)min_y * src_h / work_h),
        (int)(((int64_t)max_x * src_w + work_w - 1) / work_w),
        (int)(((int64_t)max_y * src_h + work_h - 1) / work_h),
    };
    if (r.right <= r.left) r.right = MINI(src_w, r.left + 1);
    if (r.bottom <= r.top) r.bottom = MINI(src_h, r.top + 1);
    return r;
}

static int64_t rect_area(RECT r)
{
    return (int64_t)MAXI(0, r.right - r.left) * (int64_t)MAXI(0, r.bottom - r.top);
}

void qr_add_or_dedup_item(QrItem *buf, int *count, const QrDecoded *dec, RECT bounds, bool is_barcode)
{
    int wlen = 0;
    WCHAR *ws = payload_to_wide(dec, &wlen);
    if (!ws)
        return;

    for (int i = 0; i < *count; i++) {
        if (buf[i].payload_len == wlen && !lstrcmpW(buf[i].payload, ws)) {
            if (buf[i].is_barcode && !is_barcode) {
                buf[i].is_barcode = false;
                buf[i].bounds = bounds;
            } else if (buf[i].is_barcode == is_barcode && rect_area(bounds) > rect_area(buf[i].bounds)) {
                buf[i].bounds = bounds;
            }
            mem_free(ws);
            return;
        }
    }
    if (*count >= QR_MAX_ITEMS) {
        /* Replace smallest item if this one has larger area. */
        int smallest = 0;
        for (int i = 1; i < *count; i++)
            if (rect_area(buf[i].bounds) < rect_area(buf[smallest].bounds))
                smallest = i;
        if (rect_area(bounds) <= rect_area(buf[smallest].bounds)) {
            mem_free(ws);
            return;
        }
        mem_free(buf[smallest].payload);
        buf[smallest] = buf[--(*count)];
    }

    QrItem *it = &buf[(*count)++];
    memset(it, 0, sizeof *it);
    it->bounds = bounds;
    it->is_barcode = is_barcode;
    it->payload = ws;
    it->payload_len = wlen;
    WCHAR dummy_ssid[8];
    if (qr_format_open_url(ws, NULL, 0))
        it->kind = QR_KIND_URL;
    else if (!is_barcode && extract_wifi_ssid(ws, dummy_ssid, COUNTOF(dummy_ssid)))
        it->kind = QR_KIND_WIFI;
    else
        it->kind = QR_KIND_TEXT;
    format_preview(ws, it->kind, it->preview);
}

static bool item_before(const QrItem *a, const QrItem *b)
{
    int64_t aa = rect_area(a->bounds), ab = rect_area(b->bounds);
    int64_t diff = aa > ab ? aa - ab : ab - aa;
    int64_t ref = aa > ab ? aa : ab;
    /* Area descending; if within 15% area, order top-to-bottom then left-to-right. */
    if (ref > 0 && diff * 100 > ref * 15)
        return aa > ab;
    if (a->bounds.top != b->bounds.top)
        return a->bounds.top < b->bounds.top;
    return a->bounds.left < b->bounds.left;
}

static uint8_t *build_padded_gray(const uint8_t *src, int sw, int sh, int scale, int *out_ww, int *out_wh)
{
    int ww = sw / scale, wh = sh / scale;
    if (ww < QR_MIN_DIM || wh < QR_MIN_DIM)
        return NULL;
    int pw = ww + 2 * QR_QUIET_PAD;
    int ph = wh + 2 * QR_QUIET_PAD;
    if (pw > QR_MAX_DIM || ph > QR_MAX_DIM)
        return NULL;

    uint8_t *buf = mem_alloc((size_t)pw * (size_t)ph);
    if (!buf)
        return NULL;
    memset(buf, 255, (size_t)pw * (size_t)ph);

    if (scale == 1) {
        for (int y = 0; y < wh; y++)
            memcpy(buf + (size_t)(y + QR_QUIET_PAD) * (size_t)pw + QR_QUIET_PAD,
                   src + (size_t)y * (size_t)sw, (size_t)ww);
    } else {
        uint32_t area = (uint32_t)scale * (uint32_t)scale;
        for (int y = 0; y < wh; y++) {
            uint8_t *dst = buf + (size_t)(y + QR_QUIET_PAD) * (size_t)pw + QR_QUIET_PAD;
            int sy0 = y * scale;
            for (int x = 0; x < ww; x++) {
                uint32_t sum = 0;
                int sx0 = x * scale;
                for (int dy = 0; dy < scale; dy++) {
                    const uint8_t *sr = src + (size_t)(sy0 + dy) * (size_t)sw + (size_t)sx0;
                    for (int dx = 0; dx < scale; dx++)
                        sum += sr[dx];
                }
                dst[x] = (uint8_t)(sum / area);
            }
        }
    }
    *out_ww = ww;
    *out_wh = wh;
    return buf;
}

static bool try_decode_grid_roi(const uint8_t *padded, int pw, int ph, const QrPoint hint[4],
                                bool inv, const volatile LONG *cancel, QrCode *code, QrDecoded *dec)
{
    int x0 = hint[0].x, x1 = x0, y0 = hint[0].y, y1 = y0;
    for (int i = 1; i < 4; i++) {
        if (hint[i].x < x0) x0 = hint[i].x;
        if (hint[i].x > x1) x1 = hint[i].x;
        if (hint[i].y < y0) y0 = hint[i].y;
        if (hint[i].y > y1) y1 = hint[i].y;
    }
    int margin = MAXI(6, MINI(x1 - x0, y1 - y0) / 8);
    x0 = CLAMPI(x0 - margin, QR_QUIET_PAD, pw - QR_QUIET_PAD);
    x1 = CLAMPI(x1 + margin + 1, QR_QUIET_PAD, pw - QR_QUIET_PAD);
    y0 = CLAMPI(y0 - margin, QR_QUIET_PAD, ph - QR_QUIET_PAD);
    y1 = CLAMPI(y1 + margin + 1, QR_QUIET_PAD, ph - QR_QUIET_PAD);
    int rw = x1 - x0, rh = y1 - y0;
    if (rw < QR_MIN_DIM || rh < QR_MIN_DIM || (rw >= pw - 2 * QR_QUIET_PAD && rh >= ph - 2 * QR_QUIET_PAD))
        return false;

    int rpw = rw + 2 * QR_QUIET_PAD, rph = rh + 2 * QR_QUIET_PAD;
    uint8_t *rbuf = mem_alloc((size_t)rpw * (size_t)rph);
    QrDetectCtx *rctx = mem_alloc(sizeof *rctx);
    if (!rbuf || !rctx || !qr_detect_init(rctx, rpw, rph, cancel)) {
        if (rctx) qr_detect_free(rctx);
        mem_free(rctx);
        mem_free(rbuf);
        return false;
    }
    memset(rbuf, inv ? 0 : 255, (size_t)rpw * (size_t)rph);
    for (int y = 0; y < rh; y++)
        memcpy(rbuf + (size_t)(y + QR_QUIET_PAD) * (size_t)rpw + QR_QUIET_PAD,
               padded + (size_t)(y0 + y) * (size_t)pw + (size_t)x0, (size_t)rw);

    bool ok = false;
    qr_detect_run(rctx, rbuf, inv ? QR_THRESH_OTSU_INV : QR_THRESH_OTSU);
    for (int gi = 0; gi < rctx->num_grids && !ok && !qr_cancelled(cancel); gi++) {
        int base_sz = rctx->grids[gi].grid_size;
        int try_sz[3] = {base_sz, base_sz + 4, base_sz - 4};
        for (int ti = 0; ti < 3; ti++) {
            int sz = try_sz[ti];
            if (sz < 21 || sz > QR_MAX_GRID_SIZE)
                continue;
            if (qr_detect_extract(rctx, gi, sz, code) && qr_decode_code(code, dec)) {
                for (int c = 0; c < 4; c++) {
                    code->corners[c].x += x0 - QR_QUIET_PAD;
                    code->corners[c].y += y0 - QR_QUIET_PAD;
                }
                ok = true;
                break;
            }
        }
    }
    qr_detect_free(rctx);
    mem_free(rctx);
    mem_free(rbuf);
    return ok;
}

static int scan_one_scale(const QrGraySnap *snap, int scale, const volatile LONG *cancel,
                          QrItem *items, int *count)
{
    if (qr_cancelled(cancel))
        return 0;
    int ww = 0, wh = 0;
    uint8_t *padded = build_padded_gray(snap->gray, snap->w, snap->h, scale, &ww, &wh);
    if (!padded)
        return 0;

    QrDetectCtx *ctx = mem_alloc(sizeof *ctx);
    QrCode *code = mem_alloc(sizeof *code);
    QrDecoded *dec = mem_alloc(sizeof *dec);
    if (!ctx || !code || !dec || !qr_detect_init(ctx, ww + 2 * QR_QUIET_PAD, wh + 2 * QR_QUIET_PAD, cancel)) {
        if (ctx)
            qr_detect_free(ctx);
        mem_free(ctx);
        mem_free(code);
        mem_free(dec);
        mem_free(padded);
        return 0;
    }

    static const int kModes[4] = {
        QR_THRESH_OTSU, QR_THRESH_OTSU_INV, QR_THRESH_ADAPTIVE, QR_THRESH_ADAPTIVE_INV
    };
    int before = *count;
    for (int m = 0; m < 4 && *count == before && !qr_cancelled(cancel); m++) {
        if (m == 1 && ctx->contrast_transitions < 40)
            break; /* Flat/uniform image: skip inverted & adaptive passes. */
        qr_detect_run(ctx, padded, kModes[m]);
        for (int gi = 0; gi < ctx->num_grids && !qr_cancelled(cancel); gi++) {
            int base_sz = ctx->grids[gi].grid_size;
            int try_sz[3] = {base_sz, base_sz + 4, base_sz - 4};
            bool decoded = false;
            for (int ti = 0; ti < 3; ti++) {
                int sz = try_sz[ti];
                if (sz < 21 || sz > QR_MAX_GRID_SIZE)
                    continue;
                if (qr_detect_extract(ctx, gi, sz, code) && qr_decode_code(code, dec)) {
                    decoded = true;
                    break;
                }
            }
            if (!decoded && (kModes[m] == QR_THRESH_ADAPTIVE || kModes[m] == QR_THRESH_ADAPTIVE_INV) &&
                qr_detect_extract(ctx, gi, base_sz, code)) {
                QrPoint hint[4];
                memcpy(hint, code->corners, sizeof hint);
                decoded = try_decode_grid_roi(padded, ww + 2 * QR_QUIET_PAD, wh + 2 * QR_QUIET_PAD,
                                              hint, kModes[m] == QR_THRESH_ADAPTIVE_INV, cancel, code, dec);
            }
            if (decoded) {
                RECT b = map_bounds(code, ww, wh, snap->src_w, snap->src_h);
                qr_add_or_dedup_item(items, count, dec, b, false);
            }
        }
    }

    qr_detect_free(ctx);
    mem_free(ctx);
    mem_free(code);
    mem_free(dec);
    mem_free(padded);
    return *count - before;
}

/* ---- Public scan APIs ----------------------------------------------------------------- */

bool qr_scan_gray(const QrGraySnap *snap, const volatile LONG *cancel, int max_items, QrResult *out)
{
    if (!out)
        return false;
    memset(out, 0, sizeof *out);
    if (!snap || !snap->gray || snap->w < QR_MIN_DIM || snap->h < QR_MIN_DIM || qr_cancelled(cancel))
        return false;

    int cap = CLAMPI(max_items, 1, QR_MAX_ITEMS);
    QrItem found[QR_MAX_ITEMS];
    int count = 0;

    int max_side = MAXI(snap->w, snap->h);
    if (max_side > QR_FAST_MAX_SIDE) {
        int scale = (max_side + QR_FAST_MAX_SIDE - 1) / QR_FAST_MAX_SIDE;
        if (scale < 2)
            scale = 2;
        scan_one_scale(snap, scale, cancel, found, &count);
        if (count == 0 && !qr_cancelled(cancel) &&
            (uint64_t)snap->w * (uint64_t)snap->h <= (uint64_t)QR_FULL_MAX_PIXELS) {
            scan_one_scale(snap, 1, cancel, found, &count);
        }
    } else {
        scan_one_scale(snap, 1, cancel, found, &count);
    }

    if (!qr_cancelled(cancel))
        qr_barcode_scan_gray(snap, cancel, found, &count);

    if (qr_cancelled(cancel) || count == 0) {
        for (int i = 0; i < count; i++)
            mem_free(found[i].payload);
        return false;
    }

    /* Insertion sort (zero CRT qsort). */
    for (int i = 1; i < count; i++) {
        QrItem key = found[i];
        int j = i - 1;
        while (j >= 0 && item_before(&key, &found[j])) {
            found[j + 1] = found[j];
            j--;
        }
        found[j + 1] = key;
    }

    int emit = MINI(count, cap);
    out->items = mem_alloc((size_t)emit * sizeof(QrItem));
    if (!out->items) {
        for (int i = 0; i < count; i++)
            mem_free(found[i].payload);
        return false;
    }
    for (int i = 0; i < emit; i++)
        out->items[i] = found[i];
    for (int i = emit; i < count; i++)
        mem_free(found[i].payload);
    out->count = emit;
    return true;
}

bool qr_scan_bgra(const uint32_t *px, int stride, int w, int h,
                  const volatile LONG *cancel, int max_items, QrResult *out)
{
    if (!out)
        return false;
    memset(out, 0, sizeof *out);
    if (qr_cancelled(cancel))
        return false;
    QrGraySnap snap = {0};
    if (!qr_gray_snap_bgra(px, stride, w, h, &snap))
        return false;
    bool ok = qr_scan_gray(&snap, cancel, max_items, out);
    qr_gray_snap_free(&snap);
    return ok;
}

void qr_result_free(QrResult *r)
{
    if (!r)
        return;
    for (int i = 0; i < r->count; i++)
        mem_free(r->items[i].payload);
    mem_free(r->items);
    memset(r, 0, sizeof *r);
}
