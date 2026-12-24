/* Standalone zero-CRT ISO/IEC 18004 QR code synthetic encoder and image transform helpers
 * for tools/checks/check_qr.c. Supports Versions 1..10, EC levels L/M/Q/H, Byte/ECI modes. */
#include "shared/base.h"

#ifdef __clang__
#pragma STDC FP_CONTRACT OFF
#endif

enum {
    QRG_EC_L = 0,
    QRG_EC_M = 1,
    QRG_EC_Q = 2,
    QRG_EC_H = 3,
    QRG_MAX_SIZE = 57, /* Version 10 = 17 + 4*10 */
};

typedef struct {
    int version;
    int size;
    uint8_t mod[QRG_MAX_SIZE * QRG_MAX_SIZE]; /* 0 = light, 1 = dark */
} QrGenMat;

static const uint8_t kGenEcPerBlk[4][10] = {
    /* L */ { 7, 10, 15, 20, 26, 18, 20, 24, 30, 18},
    /* M */ {10, 16, 26, 18, 24, 16, 18, 22, 22, 26},
    /* Q */ {13, 22, 18, 26, 18, 24, 18, 22, 20, 24},
    /* H */ {17, 28, 22, 16, 22, 28, 26, 26, 24, 28},
};

static const uint8_t kGenNumBlk[4][10] = {
    /* L */ {1, 1, 1, 1, 1, 2, 2, 2, 2, 4},
    /* M */ {1, 1, 1, 2, 2, 4, 4, 4, 5, 5},
    /* Q */ {1, 1, 2, 2, 4, 4, 6, 6, 8, 8},
    /* H */ {1, 1, 2, 4, 4, 4, 5, 6, 8, 8},
};

static const uint8_t kGenFmtEcBits[4] = {1, 0, 3, 2}; /* L=01, M=00, Q=11, H=10 */

static int gen_total_cw(int v)
{
    int s = 17 + 4 * v;
    int bits = s * s - 192 - 2 * (s - 16) - 31 - (v >= 7 ? 36 : 0);
    if (v >= 2) {
        int a = v / 7 + 2;
        bits -= 25 * (a * a - 3) - 10 * (a - 2);
    }
    return bits / 8;
}

static uint8_t gen_gf_mul(uint8_t a, uint8_t b)
{
    uint8_t r = 0;
    for (int i = 0; i < 8; i++) {
        if (b & 1u)
            r ^= a;
        uint8_t hi = a & 0x80u;
        a <<= 1;
        if (hi)
            a ^= 0x1Du;
        b >>= 1;
    }
    return r;
}

static void gen_rs_compute(const uint8_t *data, int dlen, int nsym, uint8_t *ec_out)
{
    uint8_t poly[32];
    memset(poly, 0, sizeof poly);
    poly[0] = 1;
    uint8_t root = 1;
    for (int i = 0; i < nsym; i++) {
        for (int j = i + 1; j >= 1; j--)
            poly[j] = poly[j - 1] ^ gen_gf_mul(poly[j], root);
        poly[0] = gen_gf_mul(poly[0], root);
        root = gen_gf_mul(root, 2);
    }
    /* poly[nsym] = 1 is leading coeff; compute remainder in ec_out[0..nsym-1]. */
    memset(ec_out, 0, (size_t)nsym);
    for (int i = 0; i < dlen; i++) {
        uint8_t f = data[i] ^ ec_out[0];
        memmove(ec_out, ec_out + 1, (size_t)(nsym - 1));
        ec_out[nsym - 1] = 0;
        for (int j = 0; j < nsym; j++)
            ec_out[j] ^= gen_gf_mul(poly[nsym - 1 - j], f);
    }
}

static void gen_put_bits(uint8_t *buf, int *bit_pos, uint32_t val, int n)
{
    for (int i = n - 1; i >= 0; i--) {
        int p = (*bit_pos)++;
        if ((val >> i) & 1u)
            buf[p >> 3] |= (uint8_t)(1u << (7 - (p & 7)));
    }
}

static void gen_set_fn(QrGenMat *m, uint8_t *is_fn, int x, int y, int dark)
{
    if (x >= 0 && x < m->size && y >= 0 && y < m->size) {
        m->mod[y * m->size + x] = (uint8_t)(dark ? 1 : 0);
        is_fn[y * m->size + x] = 1;
    }
}

static void gen_draw_finder(QrGenMat *m, uint8_t *is_fn, int ox, int oy)
{
    for (int dy = -1; dy <= 7; dy++) {
        for (int dx = -1; dx <= 7; dx++) {
            int d = MAXI(dx >= 3 ? dx - 3 : 3 - dx, dy >= 3 ? dy - 3 : 3 - dy);
            int dark = (dx >= 0 && dx < 7 && dy >= 0 && dy < 7) && (d != 2);
            gen_set_fn(m, is_fn, ox + dx, oy + dy, dark);
        }
    }
}

static void gen_draw_align(QrGenMat *m, uint8_t *is_fn, int cx, int cy)
{
    for (int dy = -2; dy <= 2; dy++) {
        for (int dx = -2; dx <= 2; dx++) {
            int d = MAXI(dx < 0 ? -dx : dx, dy < 0 ? -dy : dy);
            gen_set_fn(m, is_fn, cx + dx, cy + dy, d != 1);
        }
    }
}

static void gen_draw_format(QrGenMat *m, uint8_t *is_fn, int ecl, int mask)
{
    int data = (kGenFmtEcBits[ecl] << 3) | (mask & 7);
    uint32_t rem = (uint32_t)data << 10;
    for (int i = 4; i >= 0; i--)
        if (rem & (1u << (i + 10)))
            rem ^= 0x537u << i;
    uint16_t bits = (uint16_t)((((uint32_t)data << 10) | rem) ^ 0x5412u);

    static const uint8_t xs1[15] = {0, 1, 2, 3, 4, 5, 7, 8, 8, 8, 8, 8, 8, 8, 8};
    static const uint8_t ys1[15] = {8, 8, 8, 8, 8, 8, 8, 8, 7, 5, 4, 3, 2, 1, 0};
    int s = m->size;
    for (int i = 0; i < 15; i++) {
        int bit = (bits >> (14 - i)) & 1;
        gen_set_fn(m, is_fn, xs1[i], ys1[i], bit);
    }
    for (int i = 0; i < 7; i++)
        gen_set_fn(m, is_fn, 8, s - 1 - i, (bits >> (14 - i)) & 1);
    gen_set_fn(m, is_fn, 8, s - 8, 1); /* Dark module */
    for (int i = 0; i < 8; i++)
        gen_set_fn(m, is_fn, s - 8 + i, 8, (bits >> (7 - i)) & 1);
}

static void gen_draw_version(QrGenMat *m, uint8_t *is_fn, int v)
{
    if (v < 7)
        return;
    uint32_t rem = (uint32_t)v << 12;
    for (int i = 5; i >= 0; i--)
        if (rem & (1u << (i + 12)))
            rem ^= 0x1F25u << i;
    uint32_t bits = ((uint32_t)v << 12) | rem;
    int s = m->size;
    for (int i = 0; i < 18; i++) {
        int bit = (int)((bits >> i) & 1u);
        int a = s - 11 + (i % 3), b = i / 3;
        gen_set_fn(m, is_fn, a, b, bit);
        gen_set_fn(m, is_fn, b, a, bit);
    }
}

static bool gen_mask_fn(int mask, int x, int y)
{
    switch (mask) {
    case 0: return ((y + x) & 1) == 0;
    case 1: return (y & 1) == 0;
    case 2: return (x % 3) == 0;
    case 3: return ((y + x) % 3) == 0;
    case 4: return (((y / 2) + (x / 3)) & 1) == 0;
    case 5: return ((y * x) & 1) + ((y * x) % 3) == 0;
    case 6: return ((((y * x) & 1) + ((y * x) % 3)) & 1) == 0;
    case 7: return ((((y + x) & 1) + ((y * x) % 3)) & 1) == 0;
    }
    return false;
}

bool qr_gen_encode_raw_stream(const uint8_t *stream, int data_cw, int v, int ecl, int mask, QrGenMat *out);

bool qr_gen_encode_bytes(const uint8_t *data, int len, int ecl, int min_ver, int mask,
                         bool emit_utf8_eci, QrGenMat *out)
{
    if (!out || ecl < 0 || ecl > 3 || len < 0)
        return false;
    int v = MAXI(1, min_ver);
    int total_cw = 0, ec_per = 0, nblk = 0, data_cw = 0;
    for (; v <= 10; v++) {
        total_cw = gen_total_cw(v);
        ec_per = kGenEcPerBlk[ecl][v - 1];
        nblk = kGenNumBlk[ecl][v - 1];
        data_cw = total_cw - ec_per * nblk;
        int hdr_bits = (emit_utf8_eci ? 12 : 0) + 4 + (v <= 9 ? 8 : 16);
        if (hdr_bits + len * 8 <= data_cw * 8)
            break;
    }
    if (v > 10)
        return false;

    uint8_t *stream = mem_alloc((size_t)data_cw);
    if (!stream)
        return false;
    int bp = 0;
    if (emit_utf8_eci) {
        gen_put_bits(stream, &bp, 7, 4);  /* ECI mode */
        gen_put_bits(stream, &bp, 26, 8); /* UTF-8 */
    }
    gen_put_bits(stream, &bp, 4, 4); /* Byte mode */
    gen_put_bits(stream, &bp, (uint32_t)len, v <= 9 ? 8 : 16);
    for (int i = 0; i < len; i++)
        gen_put_bits(stream, &bp, data[i], 8);
    int term = MINI(4, data_cw * 8 - bp);
    gen_put_bits(stream, &bp, 0, term);
    while (bp & 7)
        gen_put_bits(stream, &bp, 0, 1);
    uint8_t pad[2] = {0xEC, 0x11};
    for (int pi = 0; bp < data_cw * 8; pi ^= 1)
        gen_put_bits(stream, &bp, pad[pi], 8);

    bool ok = qr_gen_encode_raw_stream(stream, data_cw, v, ecl, mask, out);
    mem_free(stream);
    return ok;
}

bool qr_gen_encode_raw_stream(const uint8_t *stream, int data_cw, int v, int ecl, int mask, QrGenMat *out)
{
    if (!stream || !out || v < 1 || v > 10 || ecl < 0 || ecl > 3)
        return false;
    int total_cw = gen_total_cw(v);
    int ec_per = kGenEcPerBlk[ecl][v - 1];
    int nblk = kGenNumBlk[ecl][v - 1];
    if (data_cw != total_cw - ec_per * nblk)
        return false;

    uint8_t *codewords = mem_alloc((size_t)total_cw);
    uint8_t *is_fn = mem_alloc(QRG_MAX_SIZE * QRG_MAX_SIZE);
    if (!codewords || !is_fn) {
        mem_free(codewords);
        mem_free(is_fn);
        return false;
    }

    /* Split blocks, compute RS ECC, and interleave. */
    int short_tot = total_cw / nblk;
    int long_cnt = total_cw % nblk;
    int short_cnt = nblk - long_cnt;
    int short_data = short_tot - ec_per;
    int ec_off = short_data * nblk + long_cnt;
    int pos = 0;
    for (int b = 0; b < nblk; b++) {
        bool is_long = b >= short_cnt;
        int dlen = is_long ? (short_data + 1) : short_data;
        uint8_t ec[32];
        gen_rs_compute(stream + pos, dlen, ec_per, ec);
        for (int i = 0; i < short_data; i++)
            codewords[i * nblk + b] = stream[pos + i];
        if (is_long)
            codewords[short_data * nblk + (b - short_cnt)] = stream[pos + short_data];
        for (int i = 0; i < ec_per; i++)
            codewords[ec_off + i * nblk + b] = ec[i];
        pos += dlen;
    }

    memset(out, 0, sizeof *out);
    out->version = v;
    out->size = 17 + 4 * v;
    int s = out->size;
    for (int i = 0; i < s; i++) {
        gen_set_fn(out, is_fn, i, 6, (i & 1) == 0);
        gen_set_fn(out, is_fn, 6, i, (i & 1) == 0);
    }
    gen_draw_finder(out, is_fn, 0, 0);
    gen_draw_finder(out, is_fn, s - 7, 0);
    gen_draw_finder(out, is_fn, 0, s - 7);
    if (v >= 2) {
        int n = v / 7 + 2;
        int step = ((v * 4 + n * 2 + 1) / (n * 2 - 2)) * 2;
        int ac[4];
        ac[0] = 6;
        for (int i = n - 1, p = v * 4 + 10; i >= 1; i--, p -= step)
            ac[i] = p;
        for (int iy = 0; iy < n; iy++)
            for (int ix = 0; ix < n; ix++)
                if (!((ix == 0 && iy == 0) || (ix == 0 && iy == n - 1) || (ix == n - 1 && iy == 0)))
                    gen_draw_align(out, is_fn, ac[ix], ac[iy]);
    }
    gen_draw_format(out, is_fn, ecl, mask);
    gen_draw_version(out, is_fn, v);

    int bit_idx = 0, total_bits = total_cw * 8;
    bool up = true;
    for (int right = s - 1; right >= 1; right -= 2) {
        if (right == 6)
            right = 5;
        for (int st = 0; st < s; st++) {
            int y = up ? (s - 1 - st) : st;
            for (int k = 0; k < 2; k++) {
                int x = right - k;
                if (is_fn[y * s + x])
                    continue;
                int bit = 0;
                if (bit_idx < total_bits)
                    bit = (codewords[bit_idx >> 3] >> (7 - (bit_idx & 7))) & 1;
                bit_idx++;
                out->mod[y * s + x] = (uint8_t)(bit ^ (gen_mask_fn(mask, x, y) ? 1 : 0));
            }
        }
        up = !up;
    }

    mem_free(codewords);
    mem_free(is_fn);
    return true;
}

/* ---- Image rendering & geometric transforms for tests --------------------------------- */

void qr_gen_fill_bgra(uint32_t *px, int w, int h, uint32_t color)
{
    for (int i = 0; i < w * h; i++)
        px[i] = color;
}

void qr_gen_blit_mat(const QrGenMat *m, int mod_px, int quiet_px, bool invert,
                     uint32_t *dst, int dst_w, int dst_h, int ox, int oy)
{
    uint32_t fg = invert ? 0x00F8FAFCu : 0x000F172Au;
    uint32_t bg = invert ? 0x000F172Au : 0x00FFFFFFu;
    int total = m->size * mod_px + 2 * quiet_px;
    for (int y = 0; y < total; y++) {
        int dy = oy + y;
        if (dy < 0 || dy >= dst_h)
            continue;
        for (int x = 0; x < total; x++) {
            int dx = ox + x;
            if (dx < 0 || dx >= dst_w)
                continue;
            int mx = x - quiet_px, my = y - quiet_px;
            bool dark = false;
            if (mx >= 0 && my >= 0 && mx < m->size * mod_px && my < m->size * mod_px)
                dark = m->mod[(my / mod_px) * m->size + (mx / mod_px)] != 0;
            dst[(size_t)dy * (size_t)dst_w + (size_t)dx] = dark ? fg : bg;
        }
    }
}

void qr_gen_rotate_90(const uint32_t *src, int w, int h, uint32_t *dst)
{
    /* 90 deg clockwise: dst is h x w. */
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            dst[(size_t)x * (size_t)h + (size_t)(h - 1 - y)] = src[(size_t)y * (size_t)w + (size_t)x];
}

void qr_gen_flip_h(uint32_t *px, int w, int h)
{
    for (int y = 0; y < h; y++) {
        uint32_t *row = px + (size_t)y * (size_t)w;
        for (int x = 0; x < w / 2; x++) {
            uint32_t t = row[x];
            row[x] = row[w - 1 - x];
            row[w - 1 - x] = t;
        }
    }
}

/* Bilinear inverse-mapped mild perspective + non-integer scale warp. */
void qr_gen_warp_perspective(const uint32_t *src, int sw, int sh,
                             uint32_t *dst, int dw, int dh,
                             float scale, float shear_x, float persp_y)
{
    float cx = (float)sw * 0.5f, cy = (float)sh * 0.5f;
    float dcx = (float)dw * 0.5f, dcy = (float)dh * 0.5f;
    for (int y = 0; y < dh; y++) {
        float ny = ((float)y - dcy) / scale;
        float row_scale = 1.0f + persp_y * (ny / (float)sh);
        for (int x = 0; x < dw; x++) {
            float nx = ((float)x - dcx) / scale;
            float sx = nx * row_scale - shear_x * ny + cx;
            float sy = ny + cy;
            int x0 = (int)sx, y0 = (int)sy;
            if (sx < 0.f || sy < 0.f || x0 + 1 >= sw || y0 + 1 >= sh) {
                dst[(size_t)y * (size_t)dw + (size_t)x] = 0x00FFFFFFu;
                continue;
            }
            float fx = sx - (float)x0, fy = sy - (float)y0;
            uint32_t p00 = src[(size_t)y0 * (size_t)sw + (size_t)x0] & 0xFFu;
            uint32_t p10 = src[(size_t)y0 * (size_t)sw + (size_t)(x0 + 1)] & 0xFFu;
            uint32_t p01 = src[(size_t)(y0 + 1) * (size_t)sw + (size_t)x0] & 0xFFu;
            uint32_t p11 = src[(size_t)(y0 + 1) * (size_t)sw + (size_t)(x0 + 1)] & 0xFFu;
            float v0 = (float)p00 * (1.f - fx) + (float)p10 * fx;
            float v1 = (float)p01 * (1.f - fx) + (float)p11 * fx;
            uint32_t g = (uint32_t)CLAMPI((int)(v0 * (1.f - fy) + v1 * fy + 0.5f), 0, 255);
            dst[(size_t)y * (size_t)dw + (size_t)x] = (g << 16) | (g << 8) | g;
        }
    }
}

/* ---- 1D Barcode synthetic encoders (Code 128, EAN-13 / UPC-A, EAN-8, Code 39) --------- */

static const uint8_t kGenC128[106][6] = {
    {2,1,2,2,2,2},{2,2,2,1,2,2},{2,2,2,2,2,1},{1,2,1,2,2,3},{1,2,1,3,2,2},{1,3,1,2,2,2},
    {1,2,2,2,1,3},{1,2,2,3,1,2},{1,3,2,2,1,2},{2,2,1,2,1,3},{2,2,1,3,1,2},{2,3,1,2,1,2},
    {1,1,2,2,3,2},{1,2,2,1,3,2},{1,2,2,2,3,1},{1,1,3,2,2,2},{1,2,3,1,2,2},{1,2,3,2,2,1},
    {2,2,3,2,1,1},{2,2,1,1,3,2},{2,2,1,2,3,1},{2,1,3,2,1,2},{2,2,3,1,1,2},{3,1,2,1,3,1},
    {3,1,1,2,2,2},{3,2,1,1,2,2},{3,2,1,2,2,1},{3,1,2,2,1,2},{3,2,2,1,1,2},{3,2,2,2,1,1},
    {2,1,2,1,2,3},{2,1,2,3,2,1},{2,3,2,1,2,1},{1,1,1,3,2,3},{1,3,1,1,2,3},{1,3,1,3,2,1},
    {1,1,2,3,1,3},{1,3,2,1,1,3},{1,3,2,3,1,1},{2,1,1,3,1,3},{2,3,1,1,1,3},{2,3,1,3,1,1},
    {1,1,2,1,3,3},{1,1,2,3,3,1},{1,3,2,1,3,1},{1,1,3,1,2,3},{1,1,3,3,2,1},{1,3,3,1,2,1},
    {3,1,3,1,2,1},{2,1,1,3,3,1},{2,3,1,1,3,1},{2,1,3,1,1,3},{2,1,3,3,1,1},{2,1,3,1,3,1},
    {3,1,1,1,2,3},{3,1,1,3,2,1},{3,3,1,1,2,1},{3,1,2,1,1,3},{3,1,2,3,1,1},{3,3,2,1,1,1},
    {3,1,4,1,1,1},{2,2,1,4,1,1},{4,3,1,1,1,1},{1,1,1,2,2,4},{1,1,1,4,2,2},{1,2,1,1,2,4},
    {1,2,1,4,2,1},{1,4,1,1,2,2},{1,4,1,2,2,1},{1,1,2,2,1,4},{1,1,2,4,1,2},{1,2,2,1,1,4},
    {1,2,2,4,1,1},{1,4,2,1,1,2},{1,4,2,2,1,1},{2,4,1,2,1,1},{2,2,1,1,1,4},{4,1,3,1,1,1},
    {2,4,1,1,1,2},{1,3,4,1,1,1},{1,1,1,2,4,2},{1,2,1,1,4,2},{1,2,1,2,4,1},{1,1,4,2,1,2},
    {1,2,4,1,1,2},{1,2,4,2,1,1},{4,1,1,2,1,2},{4,2,1,1,1,2},{4,2,1,2,1,1},{2,1,2,1,4,1},
    {2,1,4,1,2,1},{4,1,2,1,2,1},{1,1,1,1,4,3},{1,1,1,3,4,1},{1,3,1,1,4,1},{1,1,4,1,1,3},
    {1,1,4,3,1,1},{4,1,1,1,1,3},{4,1,1,3,1,1},{1,1,3,1,4,1},{1,1,4,1,3,1},{3,1,1,1,4,1},
    {4,1,1,1,3,1},{2,1,1,4,1,2},{2,1,1,2,1,4},{2,1,1,2,3,2},
};
static const uint8_t kGenC128Stop[7] = {2,3,3,1,1,1,2};
static const uint8_t kGenEanL[10][4] = {
    {3,2,1,1},{2,2,2,1},{2,1,2,2},{1,4,1,1},{1,1,3,2},
    {1,2,3,1},{1,1,1,4},{1,3,1,2},{1,2,1,3},{3,1,1,2},
};
static const uint8_t kGenEanParity[10] = {0x00,0x0B,0x0D,0x0E,0x13,0x19,0x1C,0x15,0x16,0x1A};
static const char kGenC39Chars[45] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ-. $/+%*";
static const uint16_t kGenC39Mask[44] = {
    0x034,0x121,0x061,0x160,0x031,0x130,0x070,0x025,0x124,0x064,
    0x109,0x049,0x148,0x019,0x118,0x058,0x00D,0x10C,0x04C,0x01C,
    0x103,0x043,0x142,0x013,0x112,0x052,0x007,0x106,0x046,0x016,
    0x181,0x0C1,0x1C0,0x091,0x190,0x0D0,0x085,0x184,0x0C4,0x0A8,
    0x0A2,0x08A,0x02A,0x094,
};

static int bc_push_runs(uint8_t *mods, int n, int cap, const uint8_t *r, int nr, bool start_bar)
{
    bool bar = start_bar;
    for (int i = 0; i < nr; i++) {
        for (int k = 0; k < r[i]; k++) {
            if (n >= cap) return -1;
            mods[n++] = bar ? 1u : 0u;
        }
        bar = !bar;
    }
    return n;
}

int bc_gen_c128_syms(const uint8_t *syms, int nsyms, bool corrupt_chk, uint8_t *mods, int cap)
{
    if (nsyms < 2) return 0;
    int chk = syms[0], n = 0;
    for (int i = 0; i < nsyms; i++) {
        if (i > 0) chk += i * syms[i];
        n = bc_push_runs(mods, n, cap, kGenC128[syms[i]], 6, true);
        if (n < 0) return 0;
    }
    int cval = (chk + (corrupt_chk ? 1 : 0)) % 103;
    n = bc_push_runs(mods, n, cap, kGenC128[cval], 6, true);
    if (n < 0) return 0;
    n = bc_push_runs(mods, n, cap, kGenC128Stop, 7, true);
    return n > 0 ? n : 0;
}

int bc_gen_c128_b(const char *s, bool corrupt_chk, uint8_t *mods, int cap)
{
    uint8_t syms[96];
    int n = 0;
    syms[n++] = 104; /* Start B */
    for (int i = 0; s[i] && n < 95; i++)
        syms[n++] = (uint8_t)(s[i] - 32);
    return bc_gen_c128_syms(syms, n, corrupt_chk, mods, cap);
}

int bc_gen_ean13(const char *d13, bool corrupt_chk, uint8_t *mods, int cap)
{
    uint8_t d[13];
    for (int i = 0; i < 13; i++) {
        if (d13[i] < '0' || d13[i] > '9') return 0;
        d[i] = (uint8_t)(d13[i] - '0');
    }
    if (corrupt_chk) d[12] = (uint8_t)((d[12] + 1) % 10);
    static const uint8_t g3[3] = {1,1,1}, g5[5] = {1,1,1,1,1};
    int n = bc_push_runs(mods, 0, cap, g3, 3, true);
    uint8_t pm = kGenEanParity[d[0]];
    for (int i = 0; i < 6; i++) {
        const uint8_t *p = kGenEanL[d[i + 1]];
        uint8_t rev[4] = {p[3], p[2], p[1], p[0]};
        n = bc_push_runs(mods, n, cap, ((pm >> (5 - i)) & 1) ? rev : p, 4, false);
    }
    n = bc_push_runs(mods, n, cap, g5, 5, false);
    for (int i = 0; i < 6; i++)
        n = bc_push_runs(mods, n, cap, kGenEanL[d[7 + i]], 4, true);
    n = bc_push_runs(mods, n, cap, g3, 3, true);
    return n > 0 ? n : 0;
}

int bc_gen_ean8(const char *d8, bool corrupt_chk, uint8_t *mods, int cap)
{
    uint8_t d[8];
    for (int i = 0; i < 8; i++) {
        if (d8[i] < '0' || d8[i] > '9') return 0;
        d[i] = (uint8_t)(d8[i] - '0');
    }
    if (corrupt_chk) d[7] = (uint8_t)((d[7] + 1) % 10);
    static const uint8_t g3[3] = {1,1,1}, g5[5] = {1,1,1,1,1};
    int n = bc_push_runs(mods, 0, cap, g3, 3, true);
    for (int i = 0; i < 4; i++)
        n = bc_push_runs(mods, n, cap, kGenEanL[d[i]], 4, false);
    n = bc_push_runs(mods, n, cap, g5, 5, false);
    for (int i = 0; i < 4; i++)
        n = bc_push_runs(mods, n, cap, kGenEanL[d[4 + i]], 4, true);
    n = bc_push_runs(mods, n, cap, g3, 3, true);
    return n > 0 ? n : 0;
}

int bc_gen_c39(const char *text, uint8_t *mods, int cap)
{
    int n = 0;
    for (int pass = -1;; pass++) {
        bool last = pass >= 0 && !text[pass];
        char ch = pass < 0 || last ? '*' : text[pass];
        int idx = -1;
        for (int k = 0; k < 44; k++) if (kGenC39Chars[k] == ch) { idx = k; break; }
        if (idx < 0) return 0;
        uint8_t r[9];
        for (int k = 0; k < 9; k++)
            r[k] = ((kGenC39Mask[idx] >> (8 - k)) & 1u) ? 3u : 1u;
        n = bc_push_runs(mods, n, cap, r, 9, true);
        if (n < 0) return 0;
        if (last) return n;
        uint8_t gap = 1;
        n = bc_push_runs(mods, n, cap, &gap, 1, false);
        if (n < 0) return 0;
    }
}

void bc_gen_blit(const uint8_t *mods, int nmods, int mod_px, int quiet_px, int bar_h,
                 bool invert, uint32_t *dst, int dst_w, int dst_h, int ox, int oy)
{
    uint32_t fg = invert ? 0x00FFFFFFu : 0x00000000u;
    uint32_t bg = invert ? 0x00000000u : 0x00FFFFFFu;
    int tot_w = nmods * mod_px + 2 * quiet_px;
    int tot_h = bar_h + 2 * quiet_px;
    for (int y = 0; y < tot_h; y++) {
        int dy = oy + y;
        if (dy < 0 || dy >= dst_h) continue;
        bool in_bar_y = (y >= quiet_px && y < quiet_px + bar_h);
        for (int x = 0; x < tot_w; x++) {
            int dx = ox + x;
            if (dx < 0 || dx >= dst_w) continue;
            int mx = x - quiet_px;
            bool dark = in_bar_y && mx >= 0 && mx < nmods * mod_px && mods[mx / mod_px] != 0;
            dst[(size_t)dy * (size_t)dst_w + (size_t)dx] = dark ? fg : bg;
        }
    }
}
