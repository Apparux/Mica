/* Pure C zero-CRT 1D barcode detector and decoder (L1 image capability).
 * Supports Code 128 (A/B/C + Mod 103), EAN-13 / UPC-A / EAN-8 (Mod 10), and Code 39.
 * Thread-safe, zero mutable global state, bounded stack (< 4 KB), and multi-scanline consensus. */
#include "image/qr_internal.h"

enum {
    BC_MAX_LINE = 4096,
    BC_MAX_RUNS = 1024,
    BC_MAX_CANDS = 16,
    BC_MAX_TEXT = 128,
    BC_MIN_HITS = 3,
    BC_MAX_SCAN_LINES = 64,
    BC_MAX_LINE_HITS = 8,
    BC_PAD_Q4 = 64, /* 16 px virtual quiet zone at both ends of each scanline */
};

typedef struct {
    char text[BC_MAX_TEXT];
    int len, orient, hits;
    int hit_coords[BC_MAX_LINE_HITS];
    int min_along, max_along, min_perp, max_perp;
} BcCand;

typedef struct {
    uint8_t line[BC_MAX_LINE];
    uint32_t pref[BC_MAX_LINE + 1];
    int runs[BC_MAX_RUNS], pos[BC_MAX_RUNS + 1];
    int rev_runs[BC_MAX_RUNS], rev_pos[BC_MAX_RUNS + 1];
    BcCand cands[BC_MAX_CANDS];
    int num_cands;
} BcCtx;

/* ISO/IEC 15417 Code 128 patterns (symbols 0..105, 6 runs summing to 11 modules). */
static const uint8_t kC128[106][6] = {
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
static const uint8_t kC128Stop[7] = {2, 3, 3, 1, 1, 1, 2};

/* ISO/IEC 15420 EAN-13 / UPC-A / EAN-8 L-code widths and EAN-13 left-6 parity masks. */
static const uint8_t kEanL[10][4] = {
    {3,2,1,1},{2,2,2,1},{2,1,2,2},{1,4,1,1},{1,1,3,2},
    {1,2,3,1},{1,1,1,4},{1,3,1,2},{1,2,1,3},{3,1,1,2},
};
static const uint8_t kEan13Parity[10] = {0x00,0x0B,0x0D,0x0E,0x13,0x19,0x1C,0x15,0x16,0x1A};

/* ISO/IEC 16388 Code 39 characters and 9-bit wide masks (bit 8 = run 0 .. bit 0 = run 8). */
static const char kC39Chars[45] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ-. $/+%*";
static const uint16_t kC39Mask[44] = {
    0x034,0x121,0x061,0x160,0x031,0x130,0x070,0x025,0x124,0x064,
    0x109,0x049,0x148,0x019,0x118,0x058,0x00D,0x10C,0x04C,0x01C,
    0x103,0x043,0x142,0x013,0x112,0x052,0x007,0x106,0x046,0x016,
    0x181,0x0C1,0x1C0,0x091,0x190,0x0D0,0x085,0x184,0x0C4,0x0A8,
    0x0A2,0x08A,0x02A,0x094,
};

/* ---- Candidate tracking (strict >= 3 independent scanlines) --------------------------- */

static int record_candidate(BcCtx *ctx, const char *text, int len,
                            int orient, int coord, int x0, int x1)
{
    if (len <= 0 || len >= BC_MAX_TEXT)
        return -1;
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }

    int idx = -1;
    for (int i = 0; i < ctx->num_cands; i++) {
        if (ctx->cands[i].len == len && ctx->cands[i].orient == orient &&
            memcmp(ctx->cands[i].text, text, (size_t)len) == 0) {
            idx = i;
            break;
        }
    }
    if (idx < 0) {
        if (ctx->num_cands >= BC_MAX_CANDS)
            return -1;
        idx = ctx->num_cands++;
        BcCand *c = &ctx->cands[idx];
        memset(c, 0, sizeof *c);
        memcpy(c->text, text, (size_t)len);
        c->len = len;
        c->orient = orient;
        c->min_along = x0; c->max_along = x1;
        c->min_perp = c->max_perp = coord;
    }

    BcCand *c = &ctx->cands[idx];
    for (int i = 0; i < c->hits && i < BC_MAX_LINE_HITS; i++) {
        if (c->hit_coords[i] == coord)
            return idx;
    }
    if (c->hits < BC_MAX_LINE_HITS)
        c->hit_coords[c->hits] = coord;
    c->hits++;
    if (x0 < c->min_along) c->min_along = x0;
    if (x1 > c->max_along) c->max_along = x1;
    if (coord < c->min_perp) c->min_perp = coord;
    if (coord > c->max_perp) c->max_perp = coord;
    return idx;
}

/* ---- Scanline extraction & quarter-pixel RLE ------------------------------------------ */

static int load_scanline(const QrGraySnap *snap, int orient, int coord, uint8_t *line)
{
    int len = MINI(orient == 0 ? snap->w : snap->h, BC_MAX_LINE);
    if (orient == 0) {
        memcpy(line, snap->gray + (size_t)coord * (size_t)snap->w, (size_t)len);
    } else {
        const uint8_t *src = snap->gray + coord;
        for (int i = 0; i < len; i++)
            line[i] = src[(size_t)i * (size_t)snap->w];
    }
    return len;
}

/* Converts a 1D scanline into quarter-pixel alternating runs (nruns always odd;
 * even indices = white spaces, odd indices = dark bars). */
static int extract_runs(const uint8_t *line, const uint32_t *pref, int len,
                        bool adaptive, bool inv, int *runs, int *pos)
{
    int min_v = 255, max_v = 0;
    for (int x = 0; x < len; x++) {
        if (line[x] < min_v) min_v = line[x];
        if (line[x] > max_v) max_v = line[x];
    }
    if (max_v - min_v < 28)
        return 0;

    int gthr = (min_v + max_v) >> 1;
    int hw = CLAMPI(len / 24, 16, 48);
    int nr = 0, cur_dark = 0, prev_edge = -BC_PAD_Q4;
    pos[0] = 0;

    for (int x = 0; x < len; x++) {
        int v = line[x], thr = gthr;
        if (adaptive) {
            int lo = x > hw ? x - hw : 0, hi = x + hw < len ? x + hw : len - 1;
            int mean = (int)((pref[hi + 1] - pref[lo]) / (uint32_t)(hi - lo + 1));
            thr = inv ? (mean + 8) : (mean - 8);
        }
        int dark = inv ? (v > thr) : (v < thr);
        if (dark != cur_dark) {
            int edge = x << 2;
            if (x > 0) {
                int diff = v - line[x - 1];
                int frac = diff != 0 ? CLAMPI(((thr - line[x - 1]) * 4) / diff, 0, 4) : 2;
                edge = ((x - 1) << 2) + frac;
            }
            if (nr + 3 >= BC_MAX_RUNS)
                return 0;
            runs[nr] = MAXI(1, edge - prev_edge);
            pos[nr + 1] = x;
            nr++;
            prev_edge = edge;
            cur_dark = dark;
        }
    }

    int end_edge = len << 2;
    if (cur_dark) {
        runs[nr++] = MAXI(1, end_edge - prev_edge);
        pos[nr] = len;
        runs[nr++] = BC_PAD_Q4;
        pos[nr] = len;
    } else {
        runs[nr++] = MAXI(BC_PAD_Q4, (end_edge + BC_PAD_Q4) - prev_edge);
        pos[nr] = len;
    }
    return nr;
}

static void reverse_runs(const int *runs, const int *pos, int nruns, int *rev_runs, int *rev_pos)
{
    for (int i = 0; i < nruns; i++)
        rev_runs[i] = runs[nruns - 1 - i];
    for (int i = 0; i <= nruns; i++)
        rev_pos[i] = pos[nruns - i];
}

/* ---- Code 128 decoder (Set A / B / C + mandatory Mod 103) ----------------------------- */

static int match_c128_sym(const int *r, int *out_tot)
{
    int tot = r[0] + r[1] + r[2] + r[3] + r[4] + r[5];
    if (tot < 28)
        return -1;
    int e0 = (r[0] + r[1]) * 11, e1 = (r[1] + r[2]) * 11;
    int e2 = (r[2] + r[3]) * 11, e3 = (r[3] + r[4]) * 11;
    int r11[6] = {r[0] * 11, r[1] * 11, r[2] * 11, r[3] * 11, r[4] * 11, r[5] * 11};
    int best = -1, best_cost = (tot * 42) / 10;
    int max_e = (tot * 85) / 100, max_r = (tot * 24) / 10;

    for (int s = 0; s < 106; s++) {
        const uint8_t *p = kC128[s];
        int de0 = qr_iabs(e0 - (int)(p[0] + p[1]) * tot);
        if (de0 > max_e) continue;
        int de1 = qr_iabs(e1 - (int)(p[1] + p[2]) * tot);
        if (de1 > max_e) continue;
        int de2 = qr_iabs(e2 - (int)(p[2] + p[3]) * tot);
        if (de2 > max_e) continue;
        int de3 = qr_iabs(e3 - (int)(p[3] + p[4]) * tot);
        if (de3 > max_e) continue;
        int er = 0;
        for (int k = 0; k < 6; k++)
            er += qr_iabs(r11[k] - (int)p[k] * tot);
        if (er > max_r) continue;
        int cost = 2 * (de0 + de1 + de2 + de3) + er;
        if (cost < best_cost) { best_cost = cost; best = s; }
    }
    if (best >= 0 && out_tot)
        *out_tot = tot;
    return best;
}

static bool match_c128_stop(const int *r, int prev_tot)
{
    int tot = r[0] + r[1] + r[2] + r[3] + r[4] + r[5] + r[6];
    if (tot < 32 || tot * 110 < prev_tot * 78 || tot * 110 > prev_tot * 208)
        return false;
    int err = 0, max_one = (tot * 85) / 100;
    for (int k = 0; k < 7; k++) {
        int d = qr_iabs(r[k] * 13 - (int)kC128Stop[k] * tot);
        if (d > max_one)
            return false;
        err += d;
    }
    return err <= (tot * 28) / 10;
}

static int decode_c128_symbols(const uint8_t *syms, int nsyms, char *out, int cap)
{
    if (nsyms < 3 || syms[0] < 103 || syms[0] > 105)
        return 0;
    int chk = syms[0];
    for (int i = 1; i < nsyms - 1; i++)
        chk += i * (int)syms[i];
    if ((chk % 103) != (int)syms[nsyms - 1])
        return 0;

    int set = syms[0] - 103, o = 0;
    bool shift = false;
    for (int i = 1; i < nsyms - 1; i++) {
        int v = syms[i], cur = shift ? (set == 0 ? 1 : 0) : set;
        shift = false;
        if (v >= 103) return 0;
        if (v == 102) continue; /* FNC1 */
        if (cur == 2) {
            if (v == 101) { set = 0; continue; }
            if (v == 100) { set = 1; continue; }
            if (v > 99 || o + 2 >= cap) return 0;
            out[o++] = (char)('0' + v / 10);
            out[o++] = (char)('0' + v % 10);
        } else if (cur == 1) {
            if (v == 101) { set = 0; continue; }
            if (v == 99)  { set = 2; continue; }
            if (v == 98)  { shift = true; continue; }
            if (v == 96 || v == 97 || v == 100) continue;
            if (v >= 95 || o + 1 >= cap) return 0;
            out[o++] = (char)(32 + v);
        } else {
            if (v == 100) { set = 1; continue; }
            if (v == 99)  { set = 2; continue; }
            if (v == 98)  { shift = true; continue; }
            if (v == 96 || v == 97 || v == 101) continue;
            if (v <= 63) {
                if (o + 1 >= cap) return 0;
                out[o++] = (char)(32 + v);
            } else if (v <= 95) {
                char c = (char)(v - 64);
                if ((c != '\t' && c != '\r' && c != '\n') || o + 1 >= cap) return 0;
                out[o++] = c;
            } else {
                return 0;
            }
        }
    }
    out[o] = 0;
    return o;
}

static bool try_c128(BcCtx *ctx, const int *runs, const int *pos, int nruns,
                     int orient, int coord, int *out_cand)
{
    bool hit = false;
    uint8_t syms[96];
    for (int i = 1; i + 25 < nruns; i += 2) {
        int tot0 = 0, s0 = match_c128_sym(runs + i, &tot0);
        if (s0 < 103 || s0 > 105 || runs[i - 1] * 11 < tot0 * 2)
            continue;
        int nsyms = 0, prev_tot = tot0, p = i + 6;
        syms[nsyms++] = (uint8_t)s0;
        bool stopped = false;

        while (p + 7 <= nruns && nsyms < 96) {
            if (nsyms >= 3 && match_c128_stop(runs + p, prev_tot) &&
                p + 7 < nruns && runs[p + 7] * 11 >= prev_tot * 2) {
                stopped = true;
                break;
            }
            if (p + 6 > nruns) break;
            int tot = 0, sym = match_c128_sym(runs + p, &tot);
            if (sym < 0 || tot * 10 < prev_tot * 6 || tot * 10 > prev_tot * 16)
                break;
            syms[nsyms++] = (uint8_t)sym;
            prev_tot = (prev_tot + tot) >> 1;
            p += 6;
        }
        if (!stopped) continue;
        char buf[BC_MAX_TEXT];
        int len = decode_c128_symbols(syms, nsyms, buf, COUNTOF(buf));
        if (len > 0) {
            int ci = record_candidate(ctx, buf, len, orient, coord, pos[i], pos[p + 7]);
            if (ci >= 0) {
                hit = true;
                if (out_cand && *out_cand < 0) *out_cand = ci;
            }
            i = p + 6;
        }
    }
    return hit;
}

/* ---- EAN-13 / UPC-A / EAN-8 decoder (strict Guard + Parity + Mod 10) ------------------ */

static bool check_ean_guard(const int *r, int n, int lo, int hi)
{
    for (int k = 0; k < n; k++)
        if (r[k] < lo || r[k] > hi)
            return false;
    return true;
}

static int match_ean_digit(const int *r, bool allow_g, int *is_g, int lo7, int hi7)
{
    int tot = r[0] + r[1] + r[2] + r[3];
    if (tot < lo7 || tot > hi7 || tot < 14)
        return -1;
    int e0 = (r[0] + r[1]) * 7, e1 = (r[1] + r[2]) * 7;
    int r7[4] = {r[0] * 7, r[1] * 7, r[2] * 7, r[3] * 7};
    int best = -1, best_g = 0, best_cost = (tot * 24) / 10;
    int max_e = (tot * 75) / 100, max_r = (tot * 17) / 10;

    for (int d = 0; d < 10; d++) {
        const uint8_t *p = kEanL[d];
        for (int g = 0; g <= (allow_g ? 1 : 0); g++) {
            int p0 = g ? p[3] : p[0], p1 = g ? p[2] : p[1];
            int p2 = g ? p[1] : p[2], p3 = g ? p[0] : p[3];
            int de0 = qr_iabs(e0 - (p0 + p1) * tot);
            int de1 = qr_iabs(e1 - (p1 + p2) * tot);
            if (de0 > max_e || de1 > max_e) continue;
            int er = qr_iabs(r7[0] - p0 * tot) + qr_iabs(r7[1] - p1 * tot) +
                     qr_iabs(r7[2] - p2 * tot) + qr_iabs(r7[3] - p3 * tot);
            if (er > max_r) continue;
            int cost = 2 * (de0 + de1) + er;
            if (cost < best_cost) { best_cost = cost; best = d; best_g = g; }
        }
    }
    if (best >= 0 && is_g)
        *is_g = best_g;
    return best;
}

static bool try_ean_at(BcCtx *ctx, const int *runs, const int *pos, int nruns,
                       int i, bool ean8, int orient, int coord, int *out_cand)
{
    int half = ean8 ? 4 : 6, need = 11 + half * 8;
    if (i + need >= nruns)
        return false;
    int g0 = runs[i] + runs[i + 1] + runs[i + 2];
    int gmin = (g0 * 45) / 300, gmax = (g0 * 185) / 300;
    if (g0 < 9 || !check_ean_guard(runs + i, 3, gmin, gmax) || runs[i - 1] * 3 < g0 * 2)
        return false;

    int dmin = (g0 * 7 * 62) / 300, dmax = (g0 * 7 * 148) / 300;
    int digits[13], pmask = 0, p = i + 3;
    for (int k = 0; k < half; k++, p += 4) {
        int is_g = 0, d = match_ean_digit(runs + p, !ean8, &is_g, dmin, dmax);
        if (d < 0) return false;
        digits[ean8 ? k : (k + 1)] = d;
        pmask = (pmask << 1) | is_g;
    }
    if (!check_ean_guard(runs + p, 5, gmin, gmax))
        return false;
    p += 5;
    for (int k = 0; k < half; k++, p += 4) {
        int d = match_ean_digit(runs + p, false, NULL, dmin, dmax);
        if (d < 0) return false;
        digits[ean8 ? (4 + k) : (7 + k)] = d;
    }
    if (!check_ean_guard(runs + p, 3, gmin, gmax) || runs[p + 3] * 3 < g0 * 2)
        return false;

    char buf[16];
    int len = 0;
    if (ean8) {
        int sum = 3 * (digits[0] + digits[2] + digits[4] + digits[6]) +
                  (digits[1] + digits[3] + digits[5] + digits[7]);
        if (sum % 10 != 0) return false;
        for (int k = 0; k < 8; k++) buf[k] = (char)('0' + digits[k]);
        len = 8;
    } else {
        int first = -1;
        for (int d0 = 0; d0 < 10; d0++)
            if (kEan13Parity[d0] == (uint8_t)pmask) { first = d0; break; }
        if (first < 0) return false;
        digits[0] = first;
        int sum = (digits[0] + digits[2] + digits[4] + digits[6] + digits[8] + digits[10] + digits[12]) +
                  3 * (digits[1] + digits[3] + digits[5] + digits[7] + digits[9] + digits[11]);
        if (sum % 10 != 0) return false;
        int off = first == 0 ? 1 : 0; /* UPC-A outputs 12 digits; EAN-13 outputs 13 digits. */
        len = 13 - off;
        for (int k = 0; k < len; k++) buf[k] = (char)('0' + digits[k + off]);
    }
    buf[len] = 0;
    int ci = record_candidate(ctx, buf, len, orient, coord, pos[i], pos[p + 3]);
    if (ci >= 0 && out_cand && *out_cand < 0) *out_cand = ci;
    return ci >= 0;
}

static bool try_ean(BcCtx *ctx, const int *runs, const int *pos, int nruns,
                    int orient, int coord, int *out_cand)
{
    bool hit = false;
    for (int i = 1; i + 43 < nruns; i += 2) {
        if (try_ean_at(ctx, runs, pos, nruns, i, false, orient, coord, out_cand)) {
            hit = true; i += 58;
        } else if (try_ean_at(ctx, runs, pos, nruns, i, true, orient, coord, out_cand)) {
            hit = true; i += 42;
        }
    }
    return hit;
}

/* ---- Code 39 decoder (strict '*' start/stop + 3-of-9 wide/narrow + len >= 3) ---------- */

static int match_c39_char(const int *r, int *out_narrow)
{
    int s[9];
    for (int k = 0; k < 9; k++) s[k] = r[k];
    for (int a = 1; a < 9; a++) {
        int key = s[a], b = a - 1;
        while (b >= 0 && s[b] > key) { s[b + 1] = s[b]; b--; }
        s[b + 1] = key;
    }
    if (s[0] < 2 || s[6] * 10 < s[5] * 15)
        return -1;
    int avg_n = (s[0] + s[1] + s[2] + s[3] + s[4] + s[5]) / 6;
    int avg_w = (s[6] + s[7] + s[8]) / 3;
    if (avg_n < 2 || avg_w * 4 < avg_n * 7 || avg_w * 10 > avg_n * 38 ||
        s[5] * 10 > avg_n * 16 || s[8] * 10 > s[6] * 18)
        return -1;

    int thr = (s[5] + s[6]) >> 1;
    uint16_t mask = 0;
    for (int k = 0; k < 9; k++)
        mask = (uint16_t)((mask << 1) | (r[k] > thr ? 1u : 0u));
    for (int idx = 0; idx < 44; idx++) {
        if (kC39Mask[idx] == mask) {
            if (out_narrow) *out_narrow = avg_n;
            return idx;
        }
    }
    return -1;
}

static bool try_c39(BcCtx *ctx, const int *runs, const int *pos, int nruns,
                    int orient, int coord, int *out_cand)
{
    bool hit = false;
    for (int i = 1; i + 49 < nruns; i += 2) {
        int n0 = 0;
        if (match_c39_char(runs + i, &n0) != 43 || runs[i - 1] < n0 * 3)
            continue;
        char buf[68];
        int len = 0, p = i + 9, narrow = n0;
        bool stopped = false;

        while (p + 10 < nruns && len < 64) {
            int gap = runs[p], nc = 0;
            if (gap * 10 > narrow * 24 || gap * 10 < narrow * 3) break;
            int ch = match_c39_char(runs + p + 1, &nc);
            if (ch < 0 || nc * 10 < narrow * 6 || nc * 10 > narrow * 16) break;
            p += 10;
            narrow = (narrow + nc) >> 1;
            if (ch == 43) { stopped = true; break; }
            buf[len++] = kC39Chars[ch];
        }
        if (!stopped || len < 3 || (p < nruns && runs[p] < narrow * 3))
            continue;
        buf[len] = 0;
        int ci = record_candidate(ctx, buf, len, orient, coord, pos[i], pos[p]);
        if (ci >= 0) {
            hit = true;
            if (out_cand && *out_cand < 0) *out_cand = ci;
        }
        i = p - 1;
    }
    return hit;
}

/* ---- Scanline driver & adaptive confirmation probes ----------------------------------- */

static bool decode_runs_both_dirs(BcCtx *ctx, int nruns, int orient, int coord, int *out_cand)
{
    bool hit = false;
    if (try_c128(ctx, ctx->runs, ctx->pos, nruns, orient, coord, out_cand)) hit = true;
    if (try_ean(ctx, ctx->runs, ctx->pos, nruns, orient, coord, out_cand)) hit = true;
    if (try_c39(ctx, ctx->runs, ctx->pos, nruns, orient, coord, out_cand)) hit = true;
    reverse_runs(ctx->runs, ctx->pos, nruns, ctx->rev_runs, ctx->rev_pos);
    if (try_c128(ctx, ctx->rev_runs, ctx->rev_pos, nruns, orient, coord, out_cand)) hit = true;
    if (try_ean(ctx, ctx->rev_runs, ctx->rev_pos, nruns, orient, coord, out_cand)) hit = true;
    if (try_c39(ctx, ctx->rev_runs, ctx->rev_pos, nruns, orient, coord, out_cand)) hit = true;
    return hit;
}

static bool scan_single_line(BcCtx *ctx, const QrGraySnap *snap, int orient, int coord,
                             bool inv, int *out_cand)
{
    int len = load_scanline(snap, orient, coord, ctx->line);
    if (len < 32)
        return false;
    int nruns = extract_runs(ctx->line, NULL, len, false, inv, ctx->runs, ctx->pos);
    if (nruns >= 21 && decode_runs_both_dirs(ctx, nruns, orient, coord, out_cand))
        return true;

    ctx->pref[0] = 0;
    for (int x = 0; x < len; x++)
        ctx->pref[x + 1] = ctx->pref[x] + ctx->line[x];
    nruns = extract_runs(ctx->line, ctx->pref, len, true, inv, ctx->runs, ctx->pos);
    return nruns >= 21 && decode_runs_both_dirs(ctx, nruns, orient, coord, out_cand);
}

static int count_confirmed(const BcCtx *ctx)
{
    int n = 0;
    for (int i = 0; i < ctx->num_cands; i++)
        if (ctx->cands[i].hits >= BC_MIN_HITS)
            n++;
    return n;
}

static int scan_orientation(BcCtx *ctx, const QrGraySnap *snap, int orient, bool inv,
                            const volatile LONG *cancel)
{
    int perp = orient == 0 ? snap->h : snap->w;
    int along = orient == 0 ? snap->w : snap->h;
    if (perp < 5 || along < 32)
        return 0;

    static const int kProbes[4] = {-4, -2, 2, 4};
    static const int kTight[4] = {-2, -1, 1, 2};
    const int *probes = perp < 18 ? kTight : kProbes;
    int lines = MINI(perp, BC_MAX_SCAN_LINES), before = count_confirmed(ctx);

    for (int li = 0; li < lines; li++) {
        if (qr_cancelled(cancel))
            return 0;
        int coord = CLAMPI((int)(((int64_t)(2 * li + 1) * perp) / (2 * lines)), 0, perp - 1);
        int ci = -1;
        if (scan_single_line(ctx, snap, orient, coord, inv, &ci) &&
            ci >= 0 && ctx->cands[ci].hits < BC_MIN_HITS) {
            for (int pi = 0; pi < 4 && ctx->cands[ci].hits < BC_MIN_HITS && !qr_cancelled(cancel); pi++) {
                int pc = coord + probes[pi];
                if (pc >= 0 && pc < perp)
                    scan_single_line(ctx, snap, orient, pc, inv, NULL);
            }
        }
    }
    return count_confirmed(ctx) - before;
}

static RECT map_bc_bounds(const BcCand *c, const QrGraySnap *snap)
{
    int x0 = c->orient == 0 ? c->min_along : c->min_perp;
    int x1 = c->orient == 0 ? c->max_along : c->max_perp;
    int y0 = c->orient == 0 ? c->min_perp : c->min_along;
    int y1 = c->orient == 0 ? c->max_perp : c->max_along;
    RECT r = {
        (int)((int64_t)CLAMPI(x0, 0, snap->w) * snap->src_w / snap->w),
        (int)((int64_t)CLAMPI(y0, 0, snap->h) * snap->src_h / snap->h),
        (int)(((int64_t)CLAMPI(x1, 0, snap->w) * snap->src_w + snap->w - 1) / snap->w),
        (int)(((int64_t)CLAMPI(y1, 0, snap->h) * snap->src_h + snap->h - 1) / snap->h),
    };
    if (r.right <= r.left) r.right = MINI(snap->src_w, r.left + 1);
    if (r.bottom <= r.top) r.bottom = MINI(snap->src_h, r.top + 1);
    return r;
}

void qr_barcode_scan_gray(const QrGraySnap *snap, const volatile LONG *cancel,
                          QrItem *items, int *count)
{
    if (!snap || !snap->gray || !items || !count || qr_cancelled(cancel) ||
        snap->w < QR_MIN_DIM || snap->h < QR_MIN_DIM)
        return;
    BcCtx *ctx = mem_alloc(sizeof *ctx);
    if (!ctx)
        return;

    int found = scan_orientation(ctx, snap, 0, false, cancel);
    if (!qr_cancelled(cancel))
        found += scan_orientation(ctx, snap, 1, false, cancel);
    if (found == 0 && !qr_cancelled(cancel)) {
        ctx->num_cands = 0;
        scan_orientation(ctx, snap, 0, true, cancel);
        if (!qr_cancelled(cancel))
            scan_orientation(ctx, snap, 1, true, cancel);
    }

    if (!qr_cancelled(cancel)) {
        QrDecoded *dec = mem_alloc(sizeof *dec);
        if (dec) {
            for (int i = 0; i < ctx->num_cands; i++) {
                const BcCand *c = &ctx->cands[i];
                if (c->hits < BC_MIN_HITS)
                    continue;
                memset(dec, 0, sizeof *dec);
                dec->payload_len = c->len;
                memcpy(dec->payload, c->text, (size_t)c->len);
                qr_add_or_dedup_item(items, count, dec, map_bc_bounds(c, snap), true);
            }
            mem_free(dec);
        }
    }
    mem_free(ctx);
}
