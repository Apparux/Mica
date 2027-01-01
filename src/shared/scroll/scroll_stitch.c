/* Long screenshot stitcher: row features, hash/fuzzy placement, static-occlusion
 * detection/healing, canvas append and preview thumbnailing.
 *
 * Every row of pixels gets one hash per vertical strip (STRIPS of them, the margins
 * left out: a scroll bar moves at its own speed). Each row of the frame whose hash
 * is rare among the canvas rows near the last position votes for the position that
 * would put it on the canvas row with the same hash. Rows of plain background are
 * everywhere and vote for nothing. Neither does anything that looks as it did in
 * the frame before: what stays in place while the page moves (a side bar, a header)
 * knows nothing about where the page went. The position with the most votes wins
 * if it is clear of the runner-up; otherwise the frame is left out and the bar says
 * to scroll back a little, until a frame fits again. For a small region the page around
 * it is asked first (scroll_track.c).
 *
 * Scrolling forward appends newly visible rows. Scrolling back trims the canvas
 * to the matched frame's bottom, down to the initial selection. A fixed header appears once, at
 * the top. Rows at the bottom that did not move with the rest (a fixed footer)
 * are held back and added once at the very end. All of this works along rows; a page that
 * scrolls sideways comes in turned over its diagonal (scroll_axis.c). */
#include "scroll_internal.h"
#include "../platform.h"
HOT_FILE

ScrollState L;

static int sc_absi(int x) { return x < 0 ? -x : x; }

/* ---- rows ---- */

static inline int px_diff(uint32_t a, uint32_t b)
{
    int dr = sc_absi((int)((a >> 16) & 0xFFu) - (int)((b >> 16) & 0xFFu));
    int dg = sc_absi((int)((a >> 8) & 0xFFu) - (int)((b >> 8) & 0xFFu));
    int db = sc_absi((int)(a & 0xFFu) - (int)(b & 0xFFu));
    return MAXI(dr, MAXI(dg, db));
}

static bool flat_patch(const uint32_t *patch, int32_t patch_stride,
                       const uint32_t *existing, int32_t existing_stride,
                       int32_t width, int32_t height)
{
    if (!patch || !existing || width < 1 || height < 1 ||
        patch_stride < width || existing_stride < width)
        return false;
    uint32_t patch_base = patch[0], existing_base = existing[0];
    if (patch_base != 0xFFFFFFFFu)
        return false;
    bool existing_detail = false;
    for (int32_t y = 0; y < height; y++) {
        const uint32_t *patch_row = patch + (size_t)y * (size_t)patch_stride;
        const uint32_t *existing_row = existing + (size_t)y * (size_t)existing_stride;
        for (int32_t x = 0; x < width; x++) {
            if (px_diff(patch_row[x], patch_base) > 2)
                return false;
            if (px_diff(existing_row[x], existing_base) >= 10)
                existing_detail = true;
        }
    }
    return existing_detail;
}

bool scroll_flat_patch(const uint32_t *patch, int32_t patch_stride,
                       const uint32_t *existing, int32_t existing_stride,
                       int32_t width, int32_t height)
{
    return flat_patch(patch, patch_stride, existing, existing_stride, width, height);
}

uint32_t scroll_strip_hash(const uint32_t *p, int n, bool *textured_out)
{
    uint64_t a = 0x9E3779B97F4A7C15ull, b = 0xC2B2AE3D27D4EB4Full, v;
    uint32_t p0 = n > 0 ? p[0] : 0;
    uint64_t p0_pair = (uint64_t)p0 | ((uint64_t)p0 << 32);
    uint64_t diff2 = 0, mask2 = 0x00FFFFFF00FFFFFFull;
    int i = 0;
    for (; i + 4 <= n; i += 4) { /* two chains: the multiplies overlap */
        memcpy(&v, p + i, 8);
        diff2 |= (v ^ p0_pair) & mask2;
        a = (a ^ v) * 0xFF51AFD7ED558CCDull;
        memcpy(&v, p + i + 2, 8);
        diff2 |= (v ^ p0_pair) & mask2;
        b = (b ^ v) * 0xC4CEB9FE1A85EC53ull;
    }
    for (; i < n; i++) {
        diff2 |= (uint64_t)((p[i] ^ p0) & 0x00FFFFFFu);
        a = (a ^ p[i]) * 0xFF51AFD7ED558CCDull;
    }
    if (textured_out)
        *textured_out = (diff2 != 0);
    a = (a ^ (b >> 32 | b << 32)) * 0x9E3779B97F4A7C15ull;
    uint32_t h = (uint32_t)(a >> 32);
    return h + !h; /* 0 marks a free slot */
}

static void row_features(const uint32_t *row_px, uint32_t *hashes_out, uint8_t *tex_out, uint8_t *sig_out)
{
    const uint32_t *base = row_px + L.x0;
    uint8_t tex = 0;
    for (int s = 0; s < L.nstrips; s++) {
        bool t = false;
        hashes_out[s] = scroll_strip_hash(base + s * L.sw, L.sw, &t);
        if (t)
            tex |= (uint8_t)(1u << s);
    }
    for (int s = L.nstrips; s < STRIPS; s++)
        hashes_out[s] = 0;
    *tex_out = tex;

    int span = L.nstrips * L.sw;
    for (int b = 0; b < SIG_BINS; b++) {
        int xa = b * span / SIG_BINS;
        int xb = (b + 1) * span / SIG_BINS;
        if (xa >= span)
            xa = span - 1;
        if (xb <= xa)
            xb = xa + 1;
        if (xb > span)
            xb = span;
        int step = MAXI(1, (xb - xa) / 8);
        unsigned sum = 0, cnt = 0;
        for (int x = xa; x < xb; x += step) {
            uint32_t v = base[x];
            unsigned r = (v >> 16) & 0xFFu, g = (v >> 8) & 0xFFu, bl = v & 0xFFu;
            sum += (r * 77u + g * 150u + bl * 29u) >> 8;
            cnt++;
        }
        sig_out[b] = (uint8_t)(cnt ? (sum / cnt) : 0);
    }
}

/* While lost, fhash still holds the rejected frame; keep phash for matching on recovery. */
static bool hash_frame(void)
{
    const uint32_t *prev = L.lost ? L.fhash : L.phash;
    bool changed = L.first;
    for (int y = 0; y < L.h; y++) {
        const uint32_t *row = L.shot.px + (size_t)y * L.w;
        uint32_t hashes[STRIPS];
        uint8_t tex = 0;
        row_features(row, hashes, &tex, L.fsig + (size_t)y * SIG_BINS);
        size_t offset = (size_t)y * STRIPS;
        if (!changed && memcmp(hashes, prev + offset, sizeof hashes))
            changed = true;
        memcpy(L.fhash + offset, hashes, sizeof hashes);
        L.ftex[y] = tex;
    }
    return changed;
}

static inline ScrollSlot *slot_of(uint32_t key)
{
    unsigned mask = (unsigned)L.tsize - 1, i = key & mask;
    while (L.table[i].key && L.table[i].key != key)
        i = (i + 1) & mask;
    return &L.table[i];
}

/* Compare one sampled row with the canvas and add it to the totals verify_offset judges by. */
static void verify_sample_row(int y, int cy, int y0, int span, int xstep,
                              int64_t *sum_d, int *total, int *feat_total, int *feat_good)
{
    int ty = y / TILE;
    const uint32_t *cur_row = L.shot.px + (size_t)y * L.w;
    const uint32_t *can_row = L.canvas + (size_t)cy * L.w;
    const uint32_t *cur_prev = (y > y0) ? (L.shot.px + (size_t)(y - 1) * L.w) : cur_row;
    const uint32_t *can_prev = (cy > 0) ? (L.canvas + (size_t)(cy - 1) * L.w) : can_row;
    uint32_t cur_base = cur_row[L.x0];
    uint32_t can_base = can_row[L.x0];
    for (int off = 0; off < span; off += xstep) {
        int x = L.x0 + off;
        if (L.tile_mask[ty * L.gw + (x / TILE)])
            continue;
        uint32_t cp = cur_row[x], kp = can_row[x];
        int d = px_diff(cp, kp);
        *sum_d += MINI(d, 24);
        (*total)++;
        if (px_diff(cp, cur_base) >= 10 || px_diff(kp, can_base) >= 10 ||
            px_diff(cp, cur_prev[x]) >= 10 || px_diff(kp, can_prev[x]) >= 10) {
            (*feat_total)++;
            if (d <= 14)
                (*feat_good)++;
        }
    }
}

/* Pixel-level verification of a candidate canvas offset; rejects pure-white false matches,
 * falls back to textured rows on sparse/narrow selections, and tolerates localized unmasked occlusions. */
static bool verify_offset(int cand, int *mad16_out)
{
    int y0 = MAXI(L.head_est, -cand);
    int y1 = MINI(L.h - L.foot_est, L.rows - cand);
    int ov = y1 - y0;
    if (ov < MAXI(12, L.h / 16))
        return false;
    int span = L.nstrips * L.sw;
    int xstep = MAXI(1, span / 64);
    int xcnt = (span + xstep - 1) / xstep;
    int target_rows = CLAMPI(3072 / MAXI(1, xcnt), 48, 128);
    int ystep = MAXI(1, ov / target_rows);

    int64_t sum_d = 0;
    int total = 0, feat_total = 0, feat_good = 0;
    for (int y = y0; y < y1; y += ystep)
        verify_sample_row(y, cand + y, y0, span, xstep, &sum_d, &total, &feat_total, &feat_good);

    /* Sparse/narrow strips can have most features packed in a few short bands missed by uniform stride. */
    if (feat_total < 32 && ystep > 1) {
        int extra = 0;
        for (int y = y0; y < y1 && extra < 64; y++) {
            int cy = cand + y;
            if (!L.ftex[y] && !L.ctex[cy])
                continue;
            verify_sample_row(y, cy, y0, span, xstep, &sum_d, &total, &feat_total, &feat_good);
            extra++;
        }
    }

    int min_total = MINI(64, MAXI(24, span * 2));
    int min_feat = (span < 64) ? 10 : 16;
    if (total < min_total || feat_total < min_feat || sum_d > (int64_t)total * 6)
        return false;
    if (feat_good * 100 < feat_total * 78)
        return false;
    if (mad16_out)
        *mad16_out = (int)((sum_d * 16) / total);
    return true;
}

/* Prefer a tightly verified continuous step over a far duplicate icon/card match. */
static bool prefer_continuous_cand(int best_cand, int best_mad, int run_cand, int run_mad, int bh)
{
    if (best_mad > 24 || run_mad + 4 < best_mad)
        return false;
    int exp_pos = L.pos + CLAMPI(L.last_vel, -(bh / 2), bh / 2);
    int db_pos = sc_absi(best_cand - L.pos), dr_pos = sc_absi(run_cand - L.pos);
    int db_exp = sc_absi(best_cand - exp_pos), dr_exp = sc_absi(run_cand - exp_pos);
    int near_lim = MINI(160, MAXI(48, bh / 3));
    if (db_pos <= near_lim && dr_pos >= db_pos * 2 + 36)
        return true;
    if (L.last_vel != 0 && db_exp <= near_lim / 2 && dr_exp >= db_exp * 2 + 48)
        return true;
    return false;
}

static inline void fuzzy_accum_row(int y, int cy, int ov0, int64_t *err, int *wcnt, int *nf)
{
    uint32_t m = L.ty_bins[y / TILE];
    if (!m)
        return;
    const uint8_t *fs = L.fsig + (size_t)y * SIG_BINS;
    const uint8_t *cs = L.csig + (size_t)cy * SIG_BINS;
    bool row_nf = (L.ftex[y] != 0 || L.ctex[cy] != 0);
    if (!row_nf && y > ov0 && cy > 0) {
        const uint8_t *fs0 = fs - SIG_BINS, *cs0 = cs - SIG_BINS;
        for (int b = 0; b < SIG_BINS; b += 4) {
            if (sc_absi((int)fs[b] - (int)fs0[b]) >= 6 || sc_absi((int)cs[b] - (int)cs0[b]) >= 6) {
                row_nf = true;
                break;
            }
        }
    }
    if (row_nf)
        (*nf)++;
    int wt = row_nf ? 4 : 1;
    int row_err = 0, row_cnt = 0;
    for (int b = 0; b < SIG_BINS; b++) {
        if (!(m & (1u << b)))
            continue;
        row_err += sc_absi((int)fs[b] - (int)cs[b]);
        row_cnt++;
    }
    *err += (int64_t)row_err * wt;
    *wcnt += row_cnt * wt;
}

static int fuzzy_score(int cand, int max_samples, int by0, int by1, const int *ftex_rows, int nftex, int *nf_rows_out)
{
    int ov0 = MAXI(by0, -cand);
    int ov1 = MINI(by1, L.rows - cand);
    int ov = ov1 - ov0;
    if (ov < 8)
        return -1;
    int step = MAXI(1, ov / max_samples);
    int64_t err = 0;
    int wcnt = 0, nf = 0;
    for (int y = ov0; y < ov1; y += step)
        fuzzy_accum_row(y, cand + y, ov0, &err, &wcnt, &nf);
    if (nf < 6 && nftex > 0) {
        int tstep = MAXI(1, nftex / max_samples);
        for (int i = 0; i < nftex; i += tstep) {
            int y = ftex_rows[i];
            if (y < ov0 || y >= ov1)
                continue;
            fuzzy_accum_row(y, cand + y, ov0, &err, &wcnt, &nf);
        }
    }
    if (nf_rows_out)
        *nf_rows_out = nf;
    if (wcnt < 64)
        return -1;
    return (int)((err * 16) / wcnt);
}

static bool fuzzy_search_window(int cand_lo, int cand_hi, int by0, int by1, int bh,
                                const int *ftex_rows, int nftex, int *at_out)
{
    if (cand_lo > cand_hi)
        return false;
    enum { TOP_K = 6 };
    int top_c[TOP_K], top_s[TOP_K], ntop = 0;
    /* Every offset: a wider stride steps over the true one when neighbouring rows look unlike. */
    for (int cand = cand_lo; cand <= cand_hi; cand++) {
        int nf = 0;
        int sc = fuzzy_score(cand, 24, by0, by1, ftex_rows, nftex, &nf);
        if (sc >= 0 && nf >= 3) {
            int near_idx = -1;
            for (int k = 0; k < ntop; k++) {
                if (sc_absi(cand - top_c[k]) < 10) {
                    near_idx = k;
                    break;
                }
            }
            if (near_idx >= 0) {
                if (sc < top_s[near_idx]) {
                    top_c[near_idx] = cand;
                    top_s[near_idx] = sc;
                }
            } else if (ntop < TOP_K) {
                top_c[ntop] = cand;
                top_s[ntop] = sc;
                ntop++;
            } else {
                int worst = 0;
                for (int k = 1; k < TOP_K; k++)
                    if (top_s[k] > top_s[worst])
                        worst = k;
                if (sc < top_s[worst]) {
                    top_c[worst] = cand;
                    top_s[worst] = sc;
                }
            }
        }
    }
    if (!ntop)
        return false;

    int ref_c[TOP_K * 9], ref_s[TOP_K * 9], nref = 0;
    for (int k = 0; k < ntop; k++) {
        int ca = MAXI(cand_lo, top_c[k] - 4), cb = MINI(cand_hi, top_c[k] + 4);
        for (int c = ca; c <= cb; c++) {
            bool seen = false;
            for (int j = 0; j < nref; j++) {
                if (ref_c[j] == c) {
                    seen = true;
                    break;
                }
            }
            if (seen)
                continue;
            int nf = 0;
            int sc = fuzzy_score(c, 48, by0, by1, ftex_rows, nftex, &nf);
            if (sc >= 0 && nf >= 3 && nref < TOP_K * 9) {
                ref_c[nref] = c;
                ref_s[nref] = sc;
                nref++;
            }
        }
    }
    if (!nref)
        return false;

    /* Verify up to 3 distinct refined minima so a duplicate icon cannot hide the true alignment. */
    int vc[3], vs[3], vm[3], nv = 0;
    bool used[TOP_K * 9] = {0};
    for (int pick = 0; pick < 3; pick++) {
        int bi = -1;
        for (int i = 0; i < nref; i++) {
            if (used[i])
                continue;
            bool is_near = false;
            for (int j = 0; j < nv; j++) {
                if (sc_absi(ref_c[i] - vc[j]) < 8) {
                    is_near = true;
                    break;
                }
            }
            if (is_near)
                continue;
            if (bi < 0 || ref_s[i] < ref_s[bi])
                bi = i;
        }
        if (bi < 0)
            break;
        used[bi] = true;
        int mad = 0;
        if (verify_offset(ref_c[bi], &mad)) {
            vc[nv] = ref_c[bi];
            vs[nv] = ref_s[bi];
            vm[nv] = mad;
            nv++;
        }
    }
    if (!nv)
        return false;

    int best_i = 0;
    for (int i = 1; i < nv; i++) {
        if (vm[i] < vm[best_i] || (vm[i] == vm[best_i] && vs[i] < vs[best_i]))
            best_i = i;
    }
    for (int i = 0; i < nv; i++) {
        if (i == best_i)
            continue;
        if (vs[i] < vs[best_i] * 2 + 24 && vm[i] < vm[best_i] * 2 + 32) {
            if (prefer_continuous_cand(vc[best_i], vm[best_i], vc[i], vm[i], bh))
                continue;
            if (prefer_continuous_cand(vc[i], vm[i], vc[best_i], vm[best_i], bh)) {
                best_i = i;
                continue;
            }
            return false;
        }
    }
    *at_out = vc[best_i];
    return true;
}

/* Stage 2 fallback: handles subpixel DPI smoothing, narrow sparse strips, and small-overlap fast scrolls. */
static bool place_fuzzy(int *at)
{
    int by0 = L.head_est, by1 = L.h - L.foot_est, bh = by1 - by0;
    if (bh < MAXI(16, L.h / 4) || L.rows < MAXI(16, L.h / 4))
        return false;
    int min_ov = MAXI(12, bh / 10);
    int cand_lo = MAXI(L.pos - (L.h - min_ov), -(by1 - min_ov));
    int cand_hi = MINI(L.pos + (L.h - min_ov), L.rows - by0 - min_ov);
    if (cand_lo > cand_hi)
        return false;

    int span = L.nstrips * L.sw;
    for (int ty = 0; ty < L.gh; ty++) {
        if (!L.row_has_mask[ty]) {
            L.ty_bins[ty] = 0xFFFFFFFFu;
            continue;
        }
        uint32_t m = 0;
        const uint8_t *tm = L.tile_mask + (size_t)ty * L.gw;
        for (int b = 0; b < SIG_BINS; b++) {
            int xa = L.x0 + b * span / SIG_BINS;
            int xb = L.x0 + (b + 1) * span / SIG_BINS;
            if (xa >= L.x0 + span)
                xa = L.x0 + span - 1;
            if (xb <= xa)
                xb = xa + 1;
            if (xb > L.x0 + span)
                xb = L.x0 + span;
            int tx0 = xa / TILE, tx1 = (xb - 1) / TILE;
            bool occ = false;
            for (int tx = tx0; tx <= tx1; tx++) {
                if (tm[tx]) {
                    occ = true;
                    break;
                }
            }
            if (!occ)
                m |= (1u << b);
        }
        L.ty_bins[ty] = m;
    }

    int ftex_total = 0;
    for (int y = by0; y < by1; y++)
        if (L.ftex[y])
            ftex_total++;
    int ftex_rows[64], nftex = 0;
    if (ftex_total > 0) {
        int stride = MAXI(1, ftex_total / 64);
        int seen = 0;
        for (int y = by0; y < by1 && nftex < 64; y++) {
            if (!L.ftex[y])
                continue;
            if (seen == 0)
                ftex_rows[nftex++] = y;
            if (++seen >= stride)
                seen = 0;
        }
    }
    return fuzzy_search_window(cand_lo, cand_hi, by0, by1, bh, ftex_rows, nftex, at);
}

static bool place_stationary(void)
{
    int y0 = MAXI(L.head_est, -L.pos), y1 = MINI(L.h - L.foot_est, L.rows - L.pos);
    if (y1 - y0 < 8) {
        y0 = MAXI(0, -L.pos);
        y1 = MINI(L.h, L.rows - L.pos);
    }
    int same = 0, all = 0, nf_same = 0, nf_all = 0;
    for (int y = y0; y < y1; y++) {
        int r = L.pos + y;
        const uint32_t *f = L.fhash + (size_t)y * STRIPS;
        const uint32_t *c = L.chash + (size_t)r * STRIPS;
        uint8_t ft = L.ftex[y], ct = L.ctex[r];
        const uint32_t *fp = (y > y0) ? (f - STRIPS) : f;
        const uint32_t *cp = (r > 0) ? (c - STRIPS) : c;
        for (int s = 0; s < L.nstrips; s++) {
            bool eq = (f[s] == c[s]);
            same += eq;
            all++;
            bool nf = (((ft | ct) & (1u << s)) != 0) ||
                      (y > y0 && r > 0 && (f[s] != fp[s] || c[s] != cp[s]));
            if (nf) {
                nf_all++;
                nf_same += eq;
            }
        }
    }
    if (nf_all > 0)
        return nf_same * 2 >= nf_all;
    return all > 0 && same * 4 >= all * 3;
}

/* Where on the canvas this frame's top row is; false when it cannot be told. */
static bool place(int *at)
{
    int h = L.h, base = L.pos - h, nbin = 2 * h + 1;
    int lo = MAXI(L.pos - h, 0), hi = MINI(L.pos + 2 * h, L.rows);
    int probes = 0;
    memset(L.vote, 0, (size_t)nbin * sizeof(int));
    for (int s = 0; s < L.nstrips; s++) {
        memset(L.table, 0, (size_t)L.tsize * sizeof(ScrollSlot));
        for (int r = lo; r < hi; r++) {
            uint32_t key = L.chash[(size_t)r * STRIPS + s];
            ScrollSlot *e = slot_of(key);
            e->key = key;
            if (e->n < 3)
                e->row[e->n] = r;
            e->n++;
        }
        for (int y = 0; y < h; y++) {
            uint32_t key = L.fhash[(size_t)y * STRIPS + s];
            if (key == L.phash[(size_t)y * STRIPS + s])
                continue; /* as in the frame before: it did not move, so it says nothing about where */
            const ScrollSlot *e = slot_of(key);
            if (!e->key || e->n > 3)
                continue; /* not on the canvas here, or everywhere on it */
            probes++;
            for (int j = 0; j < e->n; j++) {
                unsigned bin = (unsigned)(e->row[j] - y - base);
                if (bin < (unsigned)nbin)
                    L.vote[bin]++;
            }
        }
    }
    int best = -1, most = 0, next = 0, need = MAXI(16, h / 8);
    int peak_b[4], peak_v[4], npeaks = 0;
    for (int i = 0; i < nbin; i++) {
        int v = L.vote[i];
        if (v > most) {
            next = most;
            best = i;
            most = v;
        } else if (v > next) {
            next = v;
        }
        if (v < 4)
            continue;
        int near_idx = -1;
        for (int k = 0; k < npeaks; k++) {
            if (sc_absi(i - peak_b[k]) < 6) {
                near_idx = k;
                break;
            }
        }
        if (near_idx >= 0) {
            if (v > peak_v[near_idx]) {
                peak_b[near_idx] = i;
                peak_v[near_idx] = v;
            }
        } else if (npeaks < 4) {
            peak_b[npeaks] = i;
            peak_v[npeaks] = v;
            npeaks++;
        } else {
            int low = 0;
            for (int k = 1; k < 4; k++)
                if (peak_v[k] < peak_v[low])
                    low = k;
            if (v > peak_v[low]) {
                peak_b[low] = i;
                peak_v[low] = v;
            }
        }
    }
    if (most >= need && most >= 2 * next) {
        *at = base + best;
        return true;
    }
    int min_peak = MAXI(6, MINI(need / 2, probes > 0 ? probes / 8 : 6));
    if (best >= 0 && most >= min_peak && npeaks > 0) {
        int bh = MAXI(16, L.h - L.head_est - L.foot_est);
        int vc[4], vm[4], vv[4], nv = 0;
        for (int k = 0; k < npeaks; k++) {
            if (peak_v[k] < MAXI(4, most / 3))
                continue;
            int cand = base + peak_b[k], mad = 0;
            if (verify_offset(cand, &mad)) {
                vc[nv] = cand;
                vm[nv] = mad;
                vv[nv] = peak_v[k];
                nv++;
            }
        }
        if (nv == 1) {
            *at = vc[0];
            return true;
        }
        if (nv > 1) {
            int bi = 0;
            for (int k = 1; k < nv; k++) {
                if (vm[k] < vm[bi] || (vm[k] == vm[bi] && vv[k] > vv[bi]))
                    bi = k;
            }
            bool ambig = false;
            for (int k = 0; k < nv; k++) {
                if (k == bi)
                    continue;
                if (vm[k] < vm[bi] * 2 + 24) {
                    if (prefer_continuous_cand(vc[bi], vm[bi], vc[k], vm[k], bh))
                        continue;
                    if (prefer_continuous_cand(vc[k], vm[k], vc[bi], vm[bi], bh)) {
                        bi = k;
                        continue;
                    }
                    ambig = true;
                    break;
                }
            }
            if (!ambig) {
                *at = vc[bi];
                return true;
            }
        }
    }
    if (place_fuzzy(at))
        return true;
    /* What changed is on the canvas nowhere near (something on the page changed where it
     * stands, or the page went too far). Still in place if the frame looks like the
     * canvas does there, checked on non-flat content strips. */
    *at = L.pos;
    return place_stationary();
}

/* Room for n more canvas rows; false when full or out of memory. */
static bool canvas_reserve(int n)
{
    if (n <= 0 || n > L.max_rows - L.rows)
        return false;
    size_t row = (size_t)L.w * 4, need = (size_t)(L.rows + n) * row;
    if (need > L.committed) {
        size_t upto = (need + (4u << 20)) & ~(size_t)0xFFFF, all = (size_t)L.max_rows * row;
        upto = MINI(upto, all);
        if (!mem_commit(L.canvas, upto))
            return false;
        L.committed = upto;
    }
    return true;
}

/* n rows of the frame, from row y, to the end of the canvas */
static void append(int y, int n)
{
    n = MINI(n, L.max_rows - L.rows);
    if (!canvas_reserve(n))
        return;
    size_t row = (size_t)L.w * 4;
    memcpy(L.canvas + (size_t)L.rows * L.w, L.shot.px + (size_t)y * L.w, (size_t)n * row);
    memcpy(L.chash + (size_t)L.rows * STRIPS, L.fhash + (size_t)y * STRIPS, (size_t)n * STRIPS * sizeof(uint32_t));
    memcpy(L.ctex + (size_t)L.rows, L.ftex + y, (size_t)n);
    memcpy(L.csig + (size_t)L.rows * SIG_BINS, L.fsig + (size_t)y * SIG_BINS, (size_t)n * SIG_BINS);
    for (int i = 0; i < n; i++)
        L.csy[L.rows + i] = (uint16_t)(y + i);
    memset(L.chealed + (size_t)L.rows * L.chealed_stride, 0, (size_t)n * L.chealed_stride);
    L.rows += n;
}

/* Whether the tracker shows every row between the canvas and a frame whose top is at. Starts
 * half a region early: a footer first seen in this frame takes that much back at most. */
static bool gap_covered(int at)
{
    for (int r = MINI(L.rows, MAXI(0, L.pos) + L.h / 2); r < at; r++)
        if (!scroll_track_row(r - at, r - L.pos))
            return false;
    return true;
}

/* Canvas rows up to upto that this frame does not show (scrolled past, or under a fixed
 * header): from the page around the region, now or in the frame before. */
static void append_gap(int at, int was, int upto)
{
    while (L.rows < upto) {
        const uint32_t *px = scroll_track_row(L.rows - at, L.rows - was);
        if (!px || !canvas_reserve(1))
            return;
        uint32_t *row = L.canvas + (size_t)L.rows * L.w;
        memcpy(row, px, (size_t)L.w * 4);
        row_features(row, L.chash + (size_t)L.rows * STRIPS, L.ctex + L.rows, L.csig + (size_t)L.rows * SIG_BINS);
        L.csy[L.rows] = (uint16_t)(L.h / 2);
        memset(L.chealed + (size_t)L.rows * L.chealed_stride, 0, (size_t)L.chealed_stride);
        L.rows++;
    }
}

static void thumb_render_row(int tr)
{
    int w = L.w, tw = L.tw;
    if (!L.thumb || !tw || tr < 0 || tr >= L.tcap)
        return;
    int y0 = tr * w / tw, y1 = (tr + 1) * w / tw;
    if (y1 > L.rows)
        return;
    if (y1 <= y0)
        y1 = y0 + 1; /* upscale: repeat the nearest source row */
    uint32_t *d = L.thumb + (size_t)tr * tw;
    for (int x = 0; x < tw; x++) {
        int xa = x * w / tw, xb = (x + 1) * w / tw;
        if (xb <= xa)
            xb = xa + 1; /* upscale: repeat the nearest source column */
        unsigned b = 0, g = 0, r = 0, n = (unsigned)((xb - xa) * (y1 - y0));
        for (int y = y0; y < y1; y++) {
            const uint32_t *p = L.canvas + (size_t)y * w;
            for (int i = xa; i < xb; i++) {
                uint32_t v = p[i];
                b += v & 255, g += v >> 8 & 255, r += v >> 16 & 255;
            }
        }
        d[x] = (r / n) << 16 | (g / n) << 8 | b / n;
    }
}

/* the small copy of the canvas: every finished row of it, each pixel the average of
 * the canvas pixels it stands for */
void scroll_thumb_update(void)
{
    int w = L.w, tw = L.tw;
    if (!tw)
        return;
    bool up = tw > w;
    for (; L.trows < L.tcap && (up ? L.trows * w / tw < L.rows : (L.trows + 1) * w / tw <= L.rows); L.trows++)
        thumb_render_row(L.trows);
}

/* ---- static-occlusion mask & healing ---- */

/* Classify one pixel using two-sided motion consistency: +1 static, -1 moving, 0 unknown. */
static inline int static_eval_px(int x, int y, int d, int ad, const uint32_t *prev_px, const uint32_t *cur_px)
{
    const uint32_t *cr = cur_px + (size_t)y * L.w;
    uint32_t pv = prev_px[(size_t)y * L.w + x], cv = cr[x];
    int ds = px_diff(cv, pv);
    bool has_up = y >= ad, has_dn = y + ad < L.h;
    int dm_up = 0, dm_dn = 0;
    uint32_t cu = 0, pu = 0, cd = 0, pd = 0;
    if (has_up) {
        cu = cur_px[(size_t)(y - ad) * L.w + x];
        pu = prev_px[(size_t)(y - ad) * L.w + x];
        dm_up = (d > 0) ? px_diff(pv, cu) : px_diff(cv, pu);
    }
    if (has_dn) {
        cd = cur_px[(size_t)(y + ad) * L.w + x];
        pd = prev_px[(size_t)(y + ad) * L.w + x];
        dm_dn = (d > 0) ? px_diff(cv, pd) : px_diff(pv, cd);
    }
    if (ds <= 5) {
        if (has_up && has_dn) {
            if (dm_up >= 12 && dm_dn >= 12)
                return 1;
            /* Solid-filled fixed bars (e.g. dark-mode bottom input) share color with y +/- ad:
             * accept when the partner inside the bar stays put while the scrolling side moved. */
            if (y >= L.h / 2 && dm_up >= 12 && px_diff(cd, pd) <= 5 && px_diff(cu, pu) >= 10)
                return 1;
            if (y < L.h / 3 && dm_dn >= 12 && px_diff(cu, pu) <= 5 && px_diff(cd, pd) >= 10)
                return 1;
            return 0;
        }
        if (has_up && dm_up >= 12) {
            bool ctx = px_diff(cu, pu) >= 10 ||
                       (y > 0 && px_diff(cv, cur_px[(size_t)(y - 1) * L.w + x]) >= 8) ||
                       (x > 0 && px_diff(cv, cr[x - 1]) >= 8);
            return ctx ? 1 : 0;
        }
        if (has_dn && dm_dn >= 12) {
            bool ctx = px_diff(cd, pd) >= 10 ||
                       (y > 0 && px_diff(cv, cur_px[(size_t)(y - 1) * L.w + x]) >= 8) ||
                       (x > 0 && px_diff(cv, cr[x - 1]) >= 8);
            return ctx ? 1 : 0;
        }
        return 0;
    }
    if (ds >= 10 && ((has_up && dm_up <= 8) || (has_dn && dm_dn <= 8)))
        return -1;
    return 0;
}

static void static_build_mask(void)
{
    int gw = L.gw, gh = L.gh;
    memset(L.tile_mask, 0, (size_t)gw * gh);
    for (int ty = 0; ty < gh; ty++) {
        for (int tx = 0; tx < gw; tx++) {
            if (L.tile_stat[ty * gw + tx] < 3)
                continue;
            int ya = MAXI(0, ty - 1), yb = MINI(gh - 1, ty + 1);
            int xa = MAXI(0, tx - 1), xb = MINI(gw - 1, tx + 1);
            for (int ny = ya; ny <= yb; ny++)
                for (int nx = xa; nx <= xb; nx++)
                    L.tile_mask[ny * gw + nx] = 1;
        }
    }
    int close_r = (L.s >= 1.4f || L.w >= 900) ? 3 : 2;
    for (int ty = 0; ty < gh; ty++) {
        uint8_t *rowm = L.tile_mask + (size_t)ty * gw;
        for (int tx = 0; tx < gw; tx++) {
            if (rowm[tx])
                continue;
            bool l = false, r = false;
            for (int k = 1; k <= close_r; k++) {
                if (tx - k >= 0 && rowm[tx - k] == 1) l = true;
                if (tx + k < gw && rowm[tx + k] == 1) r = true;
            }
            if (l && r)
                rowm[tx] = 2;
        }
    }
    for (int tx = 0; tx < gw; tx++) {
        for (int ty = 0; ty < gh; ty++) {
            if (L.tile_mask[ty * gw + tx])
                continue;
            bool u = false, dn = false;
            for (int k = 1; k <= close_r; k++) {
                if (ty - k >= 0 && L.tile_mask[(ty - k) * gw + tx] == 1) u = true;
                if (ty + k < gh && L.tile_mask[(ty + k) * gw + tx] == 1) dn = true;
            }
            if (u && dn)
                L.tile_mask[ty * gw + tx] = 2;
        }
    }
    for (int ty = 0; ty < gh; ty++) {
        uint8_t any = 0;
        uint8_t *rowm = L.tile_mask + (size_t)ty * gw;
        for (int tx = 0; tx < gw; tx++) {
            if (rowm[tx]) {
                rowm[tx] = 1;
                any = 1;
            }
        }
        L.row_has_mask[ty] = any;
    }
}

static void static_update(int at, int *foot_wide_out, int *head_wide_out)
{
    int min_delta = MAXI(12, L.h / 32);
    int d = at - L.ref_pos;
    int ad = sc_absi(d);
    if (ad >= min_delta && ad < L.h) {
        const uint32_t *prev_px = L.ref_px, *cur_px = L.shot.px;
        int gw = L.gw, gh = L.gh;
        int xstep = (L.w > 256) ? 2 : 1;
        for (int ty = 0; ty < gh; ty++) {
            int y0 = ty * TILE, y1 = MINI(L.h, y0 + TILE);
            for (int tx = 0; tx < gw; tx++) {
                int x0 = tx * TILE, x1 = MINI(L.w, x0 + TILE);
                int stat_hits = 0, mov_hits = 0;
                for (int y = y0; y < y1; y += xstep) {
                    for (int x = x0; x < x1; x += xstep) {
                        int c = static_eval_px(x, y, d, ad, prev_px, cur_px);
                        if (c > 0) stat_hits++;
                        else if (c < 0) mov_hits++;
                    }
                }
                int idx = ty * gw + tx;
                uint8_t st = L.tile_stat[idx];
                if (stat_hits >= 2 && mov_hits == 0)
                    st = (uint8_t)MINI(15, st + 5);
                else if (stat_hits > mov_hits && stat_hits >= 2)
                    st = (uint8_t)MINI(15, st + 2);
                else if (mov_hits >= 2 && stat_hits == 0)
                    st = (uint8_t)MAXI(0, (int)st - 1);
                L.tile_stat[idx] = st;
            }
        }
        static_build_mask();

        int rxstep = MAXI(1, L.w / 256);
        int head_lim = L.h / 3, foot_lim = L.h / 2;
        int min_wide = MINI(L.w / 2, MAXI(L.w / 5, 96));
        for (int y = 0; y < L.h; y++) {
            if (y >= head_lim && y < foot_lim)
                continue;
            int rstat = 0, rmov = 0, min_sx = L.w, max_sx = -1;
            for (int x = 0; x < L.w; x += rxstep) {
                int c = static_eval_px(x, y, d, ad, prev_px, cur_px);
                if (c > 0) {
                    rstat++;
                    if (x < min_sx) min_sx = x;
                    if (x > max_sx) max_sx = x;
                } else if (c < 0) {
                    rmov++;
                }
            }
            bool wide_hit = rstat >= 4 && ((max_sx - min_sx) >= min_wide || rstat * rxstep >= L.w / 4);
            if (wide_hit)
                L.row_stat[y] = (uint8_t)MINI(12, L.row_stat[y] + 4);
            else if (rmov >= 4)
                L.row_stat[y] = (uint8_t)MAXI(0, (int)L.row_stat[y] - 2);
        }

        memcpy(L.ref_px, L.shot.px, (size_t)L.w * L.h * 4);
        L.ref_pos = at;
    } else if (ad >= L.h) {
        memcpy(L.ref_px, L.shot.px, (size_t)L.w * L.h * 4);
        L.ref_pos = at;
    }

    int fw = 0;
    for (int y = L.h / 2; y < L.h; y++) {
        if (L.row_stat[y] >= 3) {
            fw = L.h - y;
            break;
        }
    }
    int hw = 0;
    for (int y = L.h / 3 - 1; y >= 0; y--) {
        if (L.row_stat[y] >= 3) {
            hw = y + 1;
            break;
        }
    }
    *foot_wide_out = fw;
    *head_wide_out = hw;
}

/* Overwrite canvas tiles previously occluded by floating buttons, headers, or footer fade. */
static bool heal_canvas(int at)
{
    int shadow_pad = (L.foot_est >= 16) ? MINI(24, L.foot_est / 2) : 0;
    int cy0 = L.head_est;
    int cy1 = L.h - L.foot_est - shadow_pad;
    if (cy1 <= cy0)
        return false;
    int r0 = MAXI(L.head_est, at + cy0);
    int r1 = MINI(L.rows, at + cy1);
    if (r1 <= r0)
        return false;

    int healed_min = L.rows, healed_max = -1;
    uint8_t checked[L.gw];
    uint8_t protected_tile[L.gw];
    memset(checked, 0, (size_t)L.gw);
    memset(protected_tile, 0, (size_t)L.gw);
    int checked_row = -1;
    for (int R = r0; R < r1; R++) {
        int y_new = R - at;
        int ty_new = y_new / TILE;
        int canvas_tile_row = R / TILE;
        if (canvas_tile_row != checked_row) {
            memset(checked, 0, (size_t)L.gw);
            memset(protected_tile, 0, (size_t)L.gw);
            checked_row = canvas_tile_row;
        }
        int sy_old = (int)L.csy[R];
        bool old_band_occ = (sy_old < cy0) || (sy_old >= cy1);
        if (!old_band_occ && !L.row_has_mask[sy_old / TILE])
            continue;

        int ty_old = sy_old / TILE;
        uint8_t *hb = L.chealed + (size_t)R * L.chealed_stride;
        bool row_healed = false;
        for (int tx = 0; tx < L.gw; tx++) {
            if (hb[tx >> 3] & (1u << (tx & 7)))
                continue;
            if (!checked[tx]) {
                int block_y = canvas_tile_row * TILE;
                int source_y = block_y - at;
                int block_h = MINI(TILE, MINI(r1 - block_y, L.h - source_y));
                int xa = tx * TILE, xb = MINI(L.w, xa + TILE);
                if (source_y >= 0 && block_h > 0)
                    protected_tile[tx] = flat_patch(L.shot.px + (size_t)source_y * L.w + xa, L.w,
                                                    L.canvas + (size_t)block_y * L.w + xa, L.w,
                                                    xb - xa, block_h);
                checked[tx] = 1;
            }
            if (protected_tile[tx])
                continue;
            bool old_occ = old_band_occ || (L.tile_mask[ty_old * L.gw + tx] != 0);
            if (!old_occ || L.tile_mask[ty_new * L.gw + tx] != 0)
                continue;
            int xa = tx * TILE, xb = MINI(L.w, xa + TILE);
            uint32_t *old_patch = L.canvas + (size_t)R * L.w + xa;
            uint32_t *new_patch = L.shot.px + (size_t)y_new * L.w + xa;
            memcpy(old_patch, new_patch,
                   (size_t)(xb - xa) * sizeof(uint32_t));
            hb[tx >> 3] |= (uint8_t)(1u << (tx & 7));
            row_healed = true;
        }
        if (row_healed) {
            row_features(L.canvas + (size_t)R * L.w, L.chash + (size_t)R * STRIPS,
                         L.ctex + R, L.csig + (size_t)R * SIG_BINS);
            if (R < healed_min) healed_min = R;
            if (R > healed_max) healed_max = R;
        }
    }
    if (healed_max < healed_min)
        return false;
    if (L.thumb && L.tw > 0 && L.trows > 0) {
        int tr0 = MAXI(0, healed_min * L.tw / L.w);
        int tr1 = MINI(L.trows - 1, ((healed_max + 1) * L.tw) / L.w);
        for (int tr = tr0; tr <= tr1; tr++)
            thumb_render_row(tr);
    }
    return true;
}

static void frame_fitted(void)
{
    uint32_t *th = L.fhash; L.fhash = L.phash; L.phash = th;
    uint8_t *tx = L.ftex;  L.ftex = L.ptex;   L.ptex = tx;
    uint8_t *ts = L.fsig;  L.fsig = L.psig;   L.psig = ts;
}

static void canvas_begin(void)
{
    L.first = false;
    append(0, L.h);
    memcpy(L.ref_px, L.shot.px, (size_t)L.w * L.h * 4);
    L.ref_pos = 0;
}

void scroll_stitch_first(void)
{
    hash_frame();
    canvas_begin();
    frame_fitted();
}

/* The frame in L.shot goes onto the canvas. False when it is the same as the one before. */
bool scroll_stitch_frame(void)
{
    L.healed_any = false;
    bool around = scroll_track_hash(), changed = hash_frame();
    if (!changed && !around)
        return false;
    int moved = 0;
    bool tracked = !L.first && around && scroll_track_find(&moved);
    if (!L.first && around && scroll_axis_turn(tracked, &moved))
        tracked = changed = true, hash_frame();
    /* half of it went the other way: the start of such a move, or a frame half painted */
    bool wait = !L.first && around && !tracked && scroll_track_partly();
    bool blind = !L.first && !tracked && scroll_track_blind();
    if (!changed && !tracked && !blind && !L.lost) {
        scroll_track_keep(); /* only something around the region changed: the next move starts from here */
        return false;
    }
    if (L.first) {
        canvas_begin();
    } else {
        int at = L.pos + moved;
        L.lost = blind || !(tracked ? gap_covered(at) : place(&at) && scroll_track_allows(at - L.pos));
        if (L.lost) {
            L.last_vel = 0;
            return true;
        }
        if (wait) { /* the next frame is measured from the same one */
            L.lost = at != L.pos;
            return true;
        }
        if (at != L.pos) {
            int foot_exact = 0; /* rows at the bottom that stayed where they were while the rest moved */
            while (foot_exact < L.h / 2 &&
                   !memcmp(L.fhash + (size_t)(L.h - 1 - foot_exact) * STRIPS,
                           L.phash + (size_t)(L.h - 1 - foot_exact) * STRIPS, STRIPS * sizeof(uint32_t)))
                foot_exact++;
            int head_exact = 0;
            while (head_exact < L.h / 3 &&
                   !memcmp(L.fhash + (size_t)head_exact * STRIPS,
                           L.phash + (size_t)head_exact * STRIPS, STRIPS * sizeof(uint32_t)))
                head_exact++;

            int foot_wide = 0, head_wide = 0;
            static_update(at, &foot_wide, &head_wide);

            /* Only rows with internal vertical variation inside the unchanged span prove a fixed
             * header/footer; vertically uniform margins or scrolling card side borders stay 0. */
            int foot_tex = 0;
            for (int i = 1; i < foot_exact; i++) {
                int y = L.h - 1 - i;
                if (memcmp(L.fhash + (size_t)y * STRIPS,
                           L.fhash + (size_t)(y + 1) * STRIPS, STRIPS * sizeof(uint32_t)))
                    foot_tex = i + 1;
            }
            int head_tex = 0;
            for (int i = 1; i < head_exact; i++) {
                if (memcmp(L.fhash + (size_t)i * STRIPS,
                           L.fhash + (size_t)(i - 1) * STRIPS, STRIPS * sizeof(uint32_t)))
                    head_tex = i + 1;
            }
            int foot_est = MINI(L.h / 2, MAXI(foot_tex, foot_wide));
            int head_est = MINI(L.h / 3, MAXI(head_tex, head_wide));
            if (head_est + foot_est > (L.h * 2) / 3)
                head_est = MAXI(0, (L.h * 2) / 3 - foot_est);
            L.foot_est = foot_est;
            L.head_est = head_est;

            /* Use filtered foot_est so plain blank margins never chop the canvas in half. */
            int foot = foot_est;
            int step = at - L.pos, was = L.pos;
            L.last_vel = (L.last_vel == 0) ? step : (L.last_vel + step * 2) / 3;
            int keep = MAXI(0, MINI(L.pos, at)) + L.h - foot;
            if (L.rows > keep) {
                L.rows = keep;
                L.trows = MINI(L.trows, keep * L.tw / L.w);
            }
            L.pos = at;
            if (tracked)
                append_gap(at, was, MINI(at + head_est, at + L.h - foot));
            if (at + L.h - foot > L.rows && L.rows - at >= 0)
                append(L.rows - at, at + L.h - foot - L.rows);
            L.healed_any = heal_canvas(at);
        }
    }
    frame_fitted();
    scroll_track_keep();
    return true;
}

/* The end: what the last frame has below the canvas, the footer that was held back. */
void scroll_stitch_finish(void)
{
    int rest = L.rows - MAXI(0, L.pos);
    if (!L.lost && rest >= 0 && rest < L.h)
        append(rest, L.h - rest);
}

void scroll_stitch_free(void)
{
    scroll_track_close();
    scroll_stitch_release();
}

void scroll_stitch_release(void)
{
    mem_release(L.canvas, (size_t)L.max_cells * 4);
    img_destroy(&L.shot);
    mem_free(L.chash);
    mem_free(L.fhash);
    mem_free(L.phash);
    mem_free(L.ctex);
    mem_free(L.ftex);
    mem_free(L.ptex);
    mem_free(L.csig);
    mem_free(L.fsig);
    mem_free(L.psig);
    mem_free(L.ref_px);
    mem_free(L.tile_stat);
    mem_free(L.tile_mask);
    mem_free(L.row_stat);
    mem_free(L.row_has_mask);
    mem_free(L.csy);
    mem_free(L.chealed);
    mem_free(L.ty_bins);
    mem_free(L.table);
    mem_free(L.vote);
    L.canvas = NULL;
    L.chash = L.fhash = L.phash = NULL;
    L.ctex = L.ftex = L.ptex = NULL;
    L.csig = L.fsig = L.psig = NULL;
    L.ref_px = NULL;
    L.tile_stat = L.tile_mask = L.row_stat = L.row_has_mask = NULL;
    L.csy = NULL;
    L.chealed = NULL;
    L.ty_bins = NULL;
    L.table = NULL;
    L.vote = NULL;
    L.gw = L.gh = L.chealed_stride = 0;
    L.ref_pos = L.foot_est = L.head_est = L.last_vel = 0;
    L.healed_any = false;
}

/* a region w by h: everything the stitching needs, the canvas empty */
bool scroll_stitch_start(int w, int h)
{
    L.w = w, L.h = h;
    L.first = true, L.lost = L.across = L.decided = false;
    L.rows = L.pos = 0, L.committed = 0;
    L.ref_pos = L.foot_est = L.head_est = L.last_vel = 0;
    L.healed_any = false;
    L.max_rows = MAXI(MINI(MAX_ROWS, MAX_PIXELS / w), 2 * h);
    L.x0 = (w <= 96) ? MINI(w / 16, 2) : (w / 16);
    int inner = MAXI(1, w - 2 * L.x0);
    L.nstrips = (inner >= 128) ? STRIPS : CLAMPI(inner / 16, 1, STRIPS);
    L.sw = MAXI(inner / L.nstrips, 1);
    L.gw = (w + TILE - 1) / TILE;
    L.gh = (h + TILE - 1) / TILE;
    L.chealed_stride = (L.gw + 7) / 8;
    for (L.tsize = 1024; L.tsize < 6 * h; L.tsize *= 2)
        ;
    L.max_cells = L.max_rows * w;
    L.canvas = mem_reserve((size_t)L.max_cells * 4);
    L.chash = mem_alloc((size_t)L.max_rows * STRIPS * sizeof(uint32_t));
    L.fhash = mem_alloc((size_t)h * STRIPS * sizeof(uint32_t));
    L.phash = mem_alloc((size_t)h * STRIPS * sizeof(uint32_t));
    L.ctex = mem_alloc((size_t)L.max_rows);
    L.ftex = mem_alloc((size_t)h);
    L.ptex = mem_alloc((size_t)h);
    L.csig = mem_alloc((size_t)L.max_rows * SIG_BINS);
    L.fsig = mem_alloc((size_t)h * SIG_BINS);
    L.psig = mem_alloc((size_t)h * SIG_BINS);
    L.ref_px = mem_alloc((size_t)w * h * 4);
    L.tile_stat = mem_alloc((size_t)L.gw * L.gh);
    L.tile_mask = mem_alloc((size_t)L.gw * L.gh);
    L.row_stat = mem_alloc((size_t)h);
    L.row_has_mask = mem_alloc((size_t)L.gh);
    L.csy = mem_alloc((size_t)L.max_rows * sizeof(uint16_t));
    L.chealed = mem_alloc((size_t)L.max_rows * L.chealed_stride);
    L.ty_bins = mem_alloc((size_t)L.gh * sizeof(uint32_t));
    L.table = mem_alloc((size_t)L.tsize * sizeof(ScrollSlot));
    L.vote = mem_alloc((size_t)(2 * h + 1) * sizeof(int));
    return L.canvas && L.chash && L.fhash && L.phash && L.ctex && L.ftex && L.ptex &&
           L.csig && L.fsig && L.psig && L.ref_px && L.tile_stat && L.tile_mask &&
           L.row_stat && L.row_has_mask && L.csy && L.chealed && L.ty_bins &&
           L.table && L.vote && img_create(&L.shot, w, h);
}
