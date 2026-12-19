/* QR code BCH format decoding, unmasking, GF(256) Reed-Solomon ECC, and bitstream decoding.
 * Derived from Daniel Beer's quirc (ISC license; see res/qr-license.txt). */
#include "image/qr_internal.h"

/* ---- GF(256) arithmetic (primitive polynomial x^8 + x^4 + x^3 + x^2 + 1 = 0x11D) ----- */

typedef struct {
    uint8_t exp[256];
    uint8_t log[256];
} QrGf;

typedef struct {
    QrGf gf;
    uint8_t reserved[QR_MAX_BITMAP];
    uint8_t raw[3706];
    uint8_t stream[3706];
    uint8_t block[256];
} QrDecodeWork;

static void gf_init(QrGf *gf)
{
    uint8_t x = 1;
    for (int i = 0; i < 255; i++) {
        gf->exp[i] = x;
        gf->log[x] = (uint8_t)i;
        x = (uint8_t)((x << 1) ^ ((x & 0x80u) ? 0x1Du : 0u));
    }
    gf->exp[255] = 1;
    gf->log[0] = 0;
}

static inline uint8_t gf_mul(const QrGf *gf, uint8_t a, uint8_t b)
{
    if (!a || !b)
        return 0;
    int s = (int)gf->log[a] + (int)gf->log[b];
    if (s >= 255)
        s -= 255;
    return gf->exp[s];
}

static inline uint8_t gf_inv(const QrGf *gf, uint8_t a)
{
    return a ? gf->exp[255 - gf->log[a]] : 0;
}

/* ---- Reed-Solomon correction (Berlekamp-Massey + Chien + Forney, b0 = 0) -------------- */

static bool rs_syndromes(const QrGf *gf, const uint8_t *msg, int len, int nsym, uint8_t *syn)
{
    bool has_err = false;
    for (int i = 0; i < nsym; i++) {
        uint8_t root = gf->exp[i];
        uint8_t v = 0;
        for (int j = 0; j < len; j++)
            v = gf_mul(gf, v, root) ^ msg[j];
        syn[i] = v;
        if (v)
            has_err = true;
    }
    return has_err;
}

static bool rs_correct_block(const QrGf *gf, uint8_t *msg, int len, int nsym)
{
    if (len <= nsym || nsym <= 0 || nsym >= QR_MAX_RS_POLY || len > 255)
        return false;

    uint8_t syn[QR_MAX_RS_POLY];
    if (!rs_syndromes(gf, msg, len, nsym, syn))
        return true;

    /* Berlekamp-Massey for error locator sigma(z) = 1 + sigma[1]*z + ... + sigma[L]*z^L. */
    uint8_t sigma[QR_MAX_RS_POLY];
    uint8_t bpoly[QR_MAX_RS_POLY];
    uint8_t tpoly[QR_MAX_RS_POLY];
    memset(sigma, 0, sizeof sigma);
    memset(bpoly, 0, sizeof bpoly);
    sigma[0] = 1;
    bpoly[0] = 1;

    int L = 0, m = 1;
    uint8_t b = 1;
    for (int n = 0; n < nsym; n++) {
        uint8_t d = syn[n];
        for (int i = 1; i <= L; i++)
            d ^= gf_mul(gf, sigma[i], syn[n - i]);
        if (d == 0) {
            m++;
        } else {
            memcpy(tpoly, sigma, sizeof tpoly);
            uint8_t coef = gf_mul(gf, d, gf_inv(gf, b));
            for (int i = 0; i + m < QR_MAX_RS_POLY; i++) {
                if (bpoly[i])
                    sigma[i + m] ^= gf_mul(gf, coef, bpoly[i]);
            }
            if (2 * L <= n) {
                L = n + 1 - L;
                memcpy(bpoly, tpoly, sizeof bpoly);
                b = d;
                m = 1;
            } else {
                m++;
            }
        }
    }
    if (L <= 0 || L > nsym / 2)
        return false;

    /* Error evaluator omega(z) = S(z) * sigma(z) mod z^nsym. */
    uint8_t omega[QR_MAX_RS_POLY];
    memset(omega, 0, sizeof omega);
    for (int i = 0; i < nsym; i++) {
        uint8_t sum = 0;
        int lim = MINI(i, L);
        for (int j = 0; j <= lim; j++)
            sum ^= gf_mul(gf, sigma[j], syn[i - j]);
        omega[i] = sum;
    }

    /* Chien search + Forney error magnitudes (b0 = 0 => Y = X * omega(X^-1) / sigma'(X^-1)). */
    int found = 0;
    for (int j = 0; j < len; j++) {
        int p = len - 1 - j;
        uint8_t z = gf->exp[(255 - (p % 255)) % 255]; /* X^-1 */
        uint8_t X = gf->exp[p % 255];

        uint8_t eval = 0;
        uint8_t zpow = 1;
        for (int i = 0; i <= L; i++) {
            eval ^= gf_mul(gf, sigma[i], zpow);
            zpow = gf_mul(gf, zpow, z);
        }
        if (eval != 0)
            continue;

        uint8_t deriv = 0;
        uint8_t z2 = gf_mul(gf, z, z);
        zpow = 1;
        for (int i = 1; i <= L; i += 2) {
            deriv ^= gf_mul(gf, sigma[i], zpow);
            zpow = gf_mul(gf, zpow, z2);
        }
        if (deriv == 0)
            return false;

        uint8_t om = 0;
        zpow = 1;
        for (int i = 0; i < L; i++) {
            om ^= gf_mul(gf, omega[i], zpow);
            zpow = gf_mul(gf, zpow, z);
        }
        uint8_t mag = gf_mul(gf, X, gf_mul(gf, om, gf_inv(gf, deriv)));
        msg[j] ^= mag;
        found++;
    }
    if (found != L)
        return false;
    return !rs_syndromes(gf, msg, len, nsym, syn);
}

/* ---- Grid bit access, format info BCH(15,5), and unmasking ---------------------------- */

static inline int grid_bit(const QrCode *code, int x, int y)
{
    int idx = y * code->size + x;
    return (code->cell_bitmap[idx >> 3] >> (idx & 7)) & 1;
}

static inline void set_reserved(uint8_t *res, int size, int x, int y)
{
    if (x >= 0 && x < size && y >= 0 && y < size) {
        int idx = y * size + x;
        res[idx >> 3] |= (uint8_t)(1u << (idx & 7));
    }
}

static inline bool is_reserved(const uint8_t *res, int size, int x, int y)
{
    int idx = y * size + x;
    return ((res[idx >> 3] >> (idx & 7)) & 1) != 0;
}

static int popcount16(uint16_t v)
{
    int c = 0;
    while (v) {
        v &= (uint16_t)(v - 1);
        c++;
    }
    return c;
}

static uint16_t format_codeword(int data5)
{
    uint32_t v = (uint32_t)data5 << 10;
    for (int i = 4; i >= 0; i--) {
        if (v & (1u << (i + 10)))
            v ^= 0x537u << i;
    }
    return (uint16_t)((((uint32_t)data5 << 10) | v) ^ 0x5412u);
}

static bool bch15_decode(uint16_t raw, int *out_data5, int *out_dist)
{
    int best_d = 16, best_k = -1;
    for (int k = 0; k < 32; k++) {
        int d = popcount16(raw ^ format_codeword(k));
        if (d < best_d) {
            best_d = d;
            best_k = k;
        }
    }
    if (best_d > 3 || best_k < 0)
        return false;
    *out_data5 = best_k;
    *out_dist = best_d;
    return true;
}

static void read_format_copies(const QrCode *code, uint16_t *f1, uint16_t *f2)
{
    static const uint8_t xs1[15] = {0, 1, 2, 3, 4, 5, 7, 8, 8, 8, 8, 8, 8, 8, 8};
    static const uint8_t ys1[15] = {8, 8, 8, 8, 8, 8, 8, 8, 7, 5, 4, 3, 2, 1, 0};
    int s = code->size;
    uint16_t a = 0, b = 0;
    for (int i = 0; i < 15; i++)
        a = (uint16_t)((a << 1) | grid_bit(code, xs1[i], ys1[i]));
    for (int i = 0; i < 7; i++)
        b = (uint16_t)((b << 1) | grid_bit(code, 8, s - 1 - i));
    for (int i = 0; i < 8; i++)
        b = (uint16_t)((b << 1) | grid_bit(code, s - 8 + i, 8));
    *f1 = a;
    *f2 = b;
}

static bool mask_bit(int mask, int x, int y)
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

static void build_reserved_mask(uint8_t *res, int version)
{
    int s = 17 + 4 * version;
    memset(res, 0, QR_MAX_BITMAP);

    /* Three finder + separator + format areas (and dark module). */
    for (int y = 0; y < 9; y++)
        for (int x = 0; x < 9; x++)
            set_reserved(res, s, x, y);
    for (int y = 0; y < 9; y++)
        for (int x = s - 8; x < s; x++)
            set_reserved(res, s, x, y);
    for (int y = s - 8; y < s; y++)
        for (int x = 0; x < 9; x++)
            set_reserved(res, s, x, y);

    /* Timing patterns. */
    for (int i = 0; i < s; i++) {
        set_reserved(res, s, i, 6);
        set_reserved(res, s, 6, i);
    }

    /* Version information blocks for version >= 7. */
    if (version >= 7) {
        for (int i = 0; i < 6; i++) {
            for (int j = 0; j < 3; j++) {
                set_reserved(res, s, s - 11 + j, i);
                set_reserved(res, s, i, s - 11 + j);
            }
        }
    }

    /* Alignment patterns. */
    int coords[7];
    int nc = qr_version_align_coords(version, coords);
    for (int iy = 0; iy < nc; iy++) {
        for (int ix = 0; ix < nc; ix++) {
            if ((ix == 0 && iy == 0) || (ix == 0 && iy == nc - 1) || (ix == nc - 1 && iy == 0))
                continue;
            int cx = coords[ix], cy = coords[iy];
            for (int dy = -2; dy <= 2; dy++)
                for (int dx = -2; dx <= 2; dx++)
                    set_reserved(res, s, cx + dx, cy + dy);
        }
    }
}

static int read_raw_codewords(const QrCode *code, const uint8_t *res, int mask, uint8_t *raw, int max_bytes)
{
    int s = code->size;
    int nbytes = 0;
    uint8_t cur = 0;
    int bit_cnt = 0;
    bool up = true;

    for (int right = s - 1; right >= 1; right -= 2) {
        if (right == 6)
            right = 5;
        for (int step = 0; step < s; step++) {
            int y = up ? (s - 1 - step) : step;
            for (int k = 0; k < 2; k++) {
                int x = right - k;
                if (is_reserved(res, s, x, y))
                    continue;
                int b = grid_bit(code, x, y) ^ (mask_bit(mask, x, y) ? 1 : 0);
                cur = (uint8_t)((cur << 1) | b);
                if (++bit_cnt == 8) {
                    if (nbytes < max_bytes)
                        raw[nbytes++] = cur;
                    cur = 0;
                    bit_cnt = 0;
                }
            }
        }
        up = !up;
    }
    return nbytes;
}

/* ---- Bitstream payload parser --------------------------------------------------------- */

typedef struct {
    const uint8_t *data;
    int total_bits;
    int pos;
} BitReader;

static bool take_bits(BitReader *br, int n, uint32_t *out)
{
    if (n < 0 || n > 24 || br->pos + n > br->total_bits)
        return false;
    uint32_t v = 0;
    for (int i = 0; i < n; i++) {
        int p = br->pos++;
        v = (v << 1) | ((br->data[p >> 3] >> (7 - (p & 7))) & 1u);
    }
    *out = v;
    return true;
}

static bool emit_byte(QrDecoded *out, uint8_t b)
{
    if (out->payload_len >= QR_MAX_PAYLOAD)
        return false;
    out->payload[out->payload_len++] = b;
    return true;
}

static int count_bits(int version, int mode)
{
    int grp = version <= 9 ? 0 : version <= 26 ? 1 : 2;
    static const uint8_t kBits[4][3] = {
        {10, 12, 14}, /* Numeric */
        { 9, 11, 13}, /* Alphanumeric */
        { 8, 16, 16}, /* Byte */
        { 8, 10, 12}, /* Kanji */
    };
    switch (mode) {
    case 1: return kBits[0][grp];
    case 2: return kBits[1][grp];
    case 4: return kBits[2][grp];
    case 8: return kBits[3][grp];
    }
    return 0;
}

static bool parse_bitstream(const uint8_t *stream, int nbytes, int version, QrDecoded *out)
{
    static const char kAlnum[46] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ $%*+-./:";
    BitReader br = {stream, nbytes * 8, 0};
    out->payload_len = 0;
    out->eci = 0;
    out->has_kanji = false;

    while (br.pos + 4 <= br.total_bits) {
        uint32_t mode = 0;
        if (!take_bits(&br, 4, &mode))
            return false;
        if (mode == 0)
            break; /* Terminator */
        if (mode == 5 || mode == 9) {
            if (mode == 9) {
                uint32_t app_id = 0;
                if (!take_bits(&br, 8, &app_id))
                    return false;
            }
            continue; /* FNC1 */
        }
        if (mode == 3) {
            uint32_t skip = 0;
            if (!take_bits(&br, 16, &skip))
                return false;
            continue; /* Structured append header */
        }
        if (mode == 7) {
            uint32_t b0 = 0;
            if (!take_bits(&br, 8, &b0))
                return false;
            if ((b0 & 0x80u) == 0) {
                out->eci = b0 & 0x7Fu;
            } else if ((b0 & 0xC0u) == 0x80u) {
                uint32_t b1 = 0;
                if (!take_bits(&br, 8, &b1))
                    return false;
                out->eci = ((b0 & 0x3Fu) << 8) | b1;
            } else if ((b0 & 0xE0u) == 0xC0u) {
                uint32_t b12 = 0;
                if (!take_bits(&br, 16, &b12))
                    return false;
                out->eci = ((b0 & 0x1Fu) << 16) | b12;
            } else {
                return false;
            }
            continue;
        }

        int cb = count_bits(version, (int)mode);
        if (!cb)
            return false;
        uint32_t cnt = 0;
        if (!take_bits(&br, cb, &cnt))
            return false;

        if (mode == 1) { /* Numeric */
            while (cnt >= 3) {
                uint32_t v = 0;
                if (!take_bits(&br, 10, &v) || v >= 1000)
                    return false;
                if (!emit_byte(out, (uint8_t)('0' + v / 100)) ||
                    !emit_byte(out, (uint8_t)('0' + (v / 10) % 10)) ||
                    !emit_byte(out, (uint8_t)('0' + v % 10)))
                    return false;
                cnt -= 3;
            }
            if (cnt == 2) {
                uint32_t v = 0;
                if (!take_bits(&br, 7, &v) || v >= 100)
                    return false;
                if (!emit_byte(out, (uint8_t)('0' + v / 10)) ||
                    !emit_byte(out, (uint8_t)('0' + v % 10)))
                    return false;
            } else if (cnt == 1) {
                uint32_t v = 0;
                if (!take_bits(&br, 4, &v) || v >= 10)
                    return false;
                if (!emit_byte(out, (uint8_t)('0' + v)))
                    return false;
            }
        } else if (mode == 2) { /* Alphanumeric */
            while (cnt >= 2) {
                uint32_t v = 0;
                if (!take_bits(&br, 11, &v) || v >= 45u * 45u)
                    return false;
                if (!emit_byte(out, (uint8_t)kAlnum[v / 45]) ||
                    !emit_byte(out, (uint8_t)kAlnum[v % 45]))
                    return false;
                cnt -= 2;
            }
            if (cnt == 1) {
                uint32_t v = 0;
                if (!take_bits(&br, 6, &v) || v >= 45u)
                    return false;
                if (!emit_byte(out, (uint8_t)kAlnum[v]))
                    return false;
            }
        } else if (mode == 4) { /* Byte */
            for (uint32_t i = 0; i < cnt; i++) {
                uint32_t v = 0;
                if (!take_bits(&br, 8, &v) || !emit_byte(out, (uint8_t)v))
                    return false;
            }
        } else if (mode == 8) { /* Kanji (13-bit Shift-JIS) */
            out->has_kanji = true;
            for (uint32_t i = 0; i < cnt; i++) {
                uint32_t v = 0;
                if (!take_bits(&br, 13, &v))
                    return false;
                uint32_t sj = ((v / 0xC0u) << 8) | (v % 0xC0u);
                sj += (sj < 0x1F00u) ? 0x8140u : 0xC140u;
                if (!emit_byte(out, (uint8_t)(sj >> 8)) || !emit_byte(out, (uint8_t)(sj & 0xFFu)))
                    return false;
            }
        } else {
            return false;
        }
    }
    return out->payload_len > 0;
}

/* ---- Single-candidate full decode ----------------------------------------------------- */

static bool decode_with_format(QrDecodeWork *wk, const QrCode *code, int version, int data5, QrDecoded *out)
{
    int ecc_level = (data5 >> 3) & 3;
    int mask = data5 & 7;
    int ec_per_block = 0, num_blocks = 0;
    if (!qr_version_rs_params(version, ecc_level, &ec_per_block, &num_blocks))
        return false;
    int total = qr_version_total_codewords(version);
    if (total <= 0 || total > (int)sizeof(wk->raw) || num_blocks <= 0)
        return false;

    int got = read_raw_codewords(code, wk->reserved, mask, wk->raw, total);
    if (got < total)
        return false;

    int short_tot = total / num_blocks;
    int long_cnt = total % num_blocks;
    int short_cnt = num_blocks - long_cnt;
    int short_data = short_tot - ec_per_block;
    int long_data = short_data + 1;
    if (short_data <= 0 || short_tot + 1 > (int)sizeof(wk->block))
        return false;

    /* De-interleave blocks, apply RS error correction, and assemble sequential data stream. */
    int stream_len = 0;
    int ec_offset = short_data * num_blocks + long_cnt;
    for (int b = 0; b < num_blocks; b++) {
        bool is_long = b >= short_cnt;
        int dlen = is_long ? long_data : short_data;
        int blen = dlen + ec_per_block;
        for (int i = 0; i < short_data; i++)
            wk->block[i] = wk->raw[i * num_blocks + b];
        if (is_long)
            wk->block[short_data] = wk->raw[short_data * num_blocks + (b - short_cnt)];
        for (int i = 0; i < ec_per_block; i++)
            wk->block[dlen + i] = wk->raw[ec_offset + i * num_blocks + b];

        if (!rs_correct_block(&wk->gf, wk->block, blen, ec_per_block))
            return false;
        if (stream_len + dlen > (int)sizeof(wk->stream))
            return false;
        memcpy(wk->stream + stream_len, wk->block, (size_t)dlen);
        stream_len += dlen;
    }

    out->version = version;
    out->ecc_level = ecc_level;
    out->mask = mask;
    return parse_bitstream(wk->stream, stream_len, version, out);
}

bool qr_decode_code(const QrCode *code, QrDecoded *out)
{
    if (!code || !out)
        return false;
    int s = code->size;
    if (s < 21 || s > QR_MAX_GRID_SIZE || ((s - 17) & 3) != 0)
        return false;
    int version = (s - 17) / 4;
    if (version < 1 || version > QR_MAX_VERSION)
        return false;

    uint16_t raw1 = 0, raw2 = 0;
    read_format_copies(code, &raw1, &raw2);
    int d1 = -1, dist1 = 99, d2 = -1, dist2 = 99;
    bool ok1 = bch15_decode(raw1, &d1, &dist1);
    bool ok2 = bch15_decode(raw2, &d2, &dist2);
    if (!ok1 && !ok2)
        return false;

    int cand[2], ncand = 0;
    if (ok1 && ok2) {
        if (dist1 <= dist2) {
            cand[ncand++] = d1;
            if (d2 != d1)
                cand[ncand++] = d2;
        } else {
            cand[ncand++] = d2;
            if (d1 != d2)
                cand[ncand++] = d1;
        }
    } else {
        cand[ncand++] = ok1 ? d1 : d2;
    }

    QrDecodeWork *wk = mem_alloc(sizeof *wk);
    if (!wk)
        return false;
    gf_init(&wk->gf);
    build_reserved_mask(wk->reserved, version);

    bool ok = false;
    for (int i = 0; i < ncand && !ok; i++) {
        memset(out, 0, sizeof *out);
        ok = decode_with_format(wk, code, version, cand[i], out);
    }
    mem_free(wk);
    return ok;
}
