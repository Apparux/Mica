/* QR code finder detection, iterative flood-fill, perspective fitting, and grid sampling.
 * Derived from Daniel Beer's quirc (ISC license; see res/qr-license.txt). */
#include "image/qr_internal.h"

/* ---- Perspective homography helpers --------------------------------------------------- */

static bool gauss_solve8(double a[8][9], double x[8])
{
    for (int col = 0; col < 8; col++) {
        int piv = col;
        double best = qr_fabs(a[col][col]);
        for (int r = col + 1; r < 8; r++) {
            double v = qr_fabs(a[r][col]);
            if (v > best) { best = v; piv = r; }
        }
        if (best < 1e-12)
            return false;
        if (piv != col) {
            for (int j = col; j < 9; j++) { double t = a[col][j]; a[col][j] = a[piv][j]; a[piv][j] = t; }
        }
        double inv = 1.0 / a[col][col];
        for (int r = col + 1; r < 8; r++) {
            double f = a[r][col] * inv;
            a[r][col] = 0.0;
            for (int j = col + 1; j < 9; j++)
                a[r][j] -= f * a[col][j];
        }
    }
    for (int r = 7; r >= 0; r--) {
        double sum = a[r][8];
        for (int j = r + 1; j < 8; j++)
            sum -= a[r][j] * x[j];
        x[r] = sum / a[r][r];
    }
    return true;
}

static bool perspective_setup_4pt(double c[8], const double u[4], const double v[4],
                                  const double dx[4], const double dy[4])
{
    double m[8][9];
    for (int i = 0; i < 4; i++) {
        double ui = u[i], vi = v[i], xi = dx[i], yi = dy[i];
        double *rx = m[2 * i], *ry = m[2 * i + 1];
        rx[0] = ui; rx[1] = vi; rx[2] = 1.0; rx[3] = 0.0; rx[4] = 0.0; rx[5] = 0.0;
        rx[6] = -xi * ui; rx[7] = -xi * vi; rx[8] = xi;
        ry[0] = 0.0; ry[1] = 0.0; ry[2] = 0.0; ry[3] = ui; ry[4] = vi; ry[5] = 1.0;
        ry[6] = -yi * ui; ry[7] = -yi * vi; ry[8] = yi;
    }
    return gauss_solve8(m, c);
}

static bool perspective_setup_rect(double c[8], const QrPoint rect[4], double w, double h)
{
    double u[4] = {0.0, w, w, 0.0};
    double v[4] = {0.0, 0.0, h, h};
    double dx[4] = {(double)rect[0].x, (double)rect[1].x, (double)rect[2].x, (double)rect[3].x};
    double dy[4] = {(double)rect[0].y, (double)rect[1].y, (double)rect[2].y, (double)rect[3].y};
    return perspective_setup_4pt(c, u, v, dx, dy);
}

static void perspective_map(const double c[8], double u, double v, QrPoint *out)
{
    double den = c[6] * u + c[7] * v + 1.0;
    if (qr_fabs(den) < 1e-12) {
        out->x = out->y = 0;
        return;
    }
    double inv = 1.0 / den;
    out->x = qr_round_int((c[0] * u + c[1] * v + c[2]) * inv);
    out->y = qr_round_int((c[3] * u + c[4] * v + c[5]) * inv);
}

static bool perspective_unmap(const double c[8], const QrPoint *in, double *u, double *v)
{
    double x = (double)in->x, y = (double)in->y;
    double a00 = c[0] - x * c[6], a01 = c[1] - x * c[7], b0 = x - c[2];
    double a10 = c[3] - y * c[6], a11 = c[4] - y * c[7], b1 = y - c[5];
    double det = a00 * a11 - a01 * a10;
    if (qr_fabs(det) < 1e-12)
        return false;
    double inv = 1.0 / det;
    *u = (b0 * a11 - b1 * a01) * inv;
    *v = (a00 * b1 - a10 * b0) * inv;
    return true;
}

static bool line_intersect(QrPoint p0, QrPoint p1, QrPoint q0, QrPoint q1, double *ox, double *oy)
{
    double a = (double)-(p1.y - p0.y), b = (double)(p1.x - p0.x);
    double c = (double)-(q1.y - q0.y), d = (double)(q1.x - q0.x);
    double det = a * d - b * c;
    if (qr_fabs(det) < 1e-6)
        return false;
    double e = a * p0.x + b * p0.y, f = c * q0.x + d * q0.y;
    *ox = (d * e - b * f) / det;
    *oy = (-c * e + a * f) / det;
    return true;
}

static double pt_dist(QrPoint a, QrPoint b)
{
    double dx = (double)(a.x - b.x), dy = (double)(a.y - b.y);
    return qr_sqrt(dx * dx + dy * dy);
}

/* ---- Context lifecycle & thresholding ------------------------------------------------- */

bool qr_detect_init(QrDetectCtx *ctx, int w, int h, const volatile LONG *cancel)
{
    memset(ctx, 0, sizeof *ctx);
    if (w < QR_MIN_DIM || h < QR_MIN_DIM || w > QR_MAX_DIM || h > QR_MAX_DIM)
        return false;
    size_t n = (size_t)w * (size_t)h;
    ctx->pixels = mem_alloc(n * sizeof(uint16_t));
    ctx->regions = mem_alloc(512 * sizeof(QrRegion));
    ctx->flood_stack = mem_alloc(1024 * sizeof(QrSpan));
    if (!ctx->pixels || !ctx->regions || !ctx->flood_stack) {
        qr_detect_free(ctx);
        return false;
    }
    ctx->w = w;
    ctx->h = h;
    ctx->cap_regions = 512;
    ctx->flood_cap = 1024;
    ctx->cancel = cancel;
    return true;
}

void qr_detect_free(QrDetectCtx *ctx)
{
    mem_free(ctx->pixels);
    mem_free(ctx->integral);
    mem_free(ctx->regions);
    mem_free(ctx->flood_stack);
    memset(ctx, 0, sizeof *ctx);
}

static int compute_otsu(const uint8_t *img, int w, int h, int pad, bool *has_contrast)
{
    uint32_t hist[256];
    memset(hist, 0, sizeof hist);
    int x0 = pad, y0 = pad, x1 = w - pad, y1 = h - pad;
    if (x1 <= x0 || y1 <= y0) { x0 = y0 = 0; x1 = w; y1 = h; }

    uint64_t total = 0, sum_all = 0;
    int lo = 255, hi = 0;
    for (int y = y0; y < y1; y++) {
        const uint8_t *row = img + (size_t)y * (size_t)w;
        for (int x = x0; x < x1; x++) {
            uint8_t v = row[x];
            hist[v]++;
            sum_all += v;
            if (v < lo) lo = v;
            if (v > hi) hi = v;
        }
        total += (uint64_t)(x1 - x0);
    }
    if (has_contrast)
        *has_contrast = (hi - lo) >= 16;
    if (!total || hi - lo < 16)
        return 128;

    uint64_t w_bg = 0, sum_bg = 0;
    double best_var = -1.0;
    int best_t = (lo + hi) / 2;
    for (int t = lo; t < hi; t++) {
        w_bg += hist[t];
        if (!w_bg) continue;
        uint64_t w_fg = total - w_bg;
        if (!w_fg) break;
        sum_bg += (uint64_t)t * hist[t];
        double diff = (double)sum_bg / (double)w_bg - (double)(sum_all - sum_bg) / (double)w_fg;
        double var = (double)w_bg * (double)w_fg * diff * diff;
        if (var > best_var) { best_var = var; best_t = t; }
    }
    return best_t;
}

static bool threshold_adaptive(QrDetectCtx *ctx, bool inv)
{
    int w = ctx->w, h = ctx->h, iw = w + 1;
    if (!ctx->integral) {
        ctx->integral = mem_alloc((size_t)(w + 1) * (size_t)(h + 1) * sizeof(uint32_t));
        if (!ctx->integral)
            return false;
        memset(ctx->integral, 0, (size_t)iw * sizeof(uint32_t));
        for (int y = 0; y < h; y++) {
            if ((y & 31) == 0 && qr_cancelled(ctx->cancel))
                return false;
            const uint8_t *src = ctx->image + (size_t)y * (size_t)w;
            const uint32_t *prev = ctx->integral + (size_t)y * (size_t)iw;
            uint32_t *cur = ctx->integral + (size_t)(y + 1) * (size_t)iw;
            uint32_t row_sum = 0;
            cur[0] = 0;
            for (int x = 0; x < w; x++) {
                row_sum += src[x];
                cur[x + 1] = prev[x + 1] + row_sum;
            }
        }
    }

    int pad = (w > 2 * QR_QUIET_PAD && h > 2 * QR_QUIET_PAD) ? QR_QUIET_PAD : 0;
    int rad = CLAMPI(MINI(w - 2 * pad, h - 2 * pad) / 24, 9, 25);
    int x0 = pad, y0 = pad, x1 = w - pad, y1 = h - pad;
    memset(ctx->pixels, 0, (size_t)w * (size_t)h * sizeof(uint16_t));
    for (int y = y0; y < y1; y++) {
        if ((y & 31) == 0 && qr_cancelled(ctx->cancel))
            return false;
        int ty0 = MAXI(y0, y - rad), ty1 = MINI(y1, y + rad + 1);
        const uint32_t *r0 = ctx->integral + (size_t)ty0 * (size_t)iw;
        const uint32_t *r1 = ctx->integral + (size_t)ty1 * (size_t)iw;
        const uint8_t *src = ctx->image + (size_t)y * (size_t)w;
        uint16_t *dst = ctx->pixels + (size_t)y * (size_t)w;
        for (int x = x0; x < x1; x++) {
            int tx0 = MAXI(x0, x - rad), tx1 = MINI(x1, x + rad + 1);
            uint32_t sum = r1[tx1] - r0[tx1] - r1[tx0] + r0[tx0];
            uint32_t cnt = (uint32_t)(tx1 - tx0) * (uint32_t)(ty1 - ty0);
            int mean = (int)(sum / cnt);
            int delta = MAXI(6, (inv ? (255 - mean) : mean) / 12);
            dst[x] = inv ? (src[x] > mean + delta ? QR_PX_BLACK : QR_PX_WHITE)
                         : (src[x] < mean - delta ? QR_PX_BLACK : QR_PX_WHITE);
        }
    }
    return true;
}

static bool threshold_image(QrDetectCtx *ctx, int mode)
{
    int w = ctx->w, h = ctx->h;
    if (mode == QR_THRESH_ADAPTIVE || mode == QR_THRESH_ADAPTIVE_INV)
        return threshold_adaptive(ctx, mode == QR_THRESH_ADAPTIVE_INV);

    int pad = (w > 2 * QR_QUIET_PAD && h > 2 * QR_QUIET_PAD) ? QR_QUIET_PAD : 0;
    bool has_contrast = false;
    int t = compute_otsu(ctx->image, w, h, pad, &has_contrast);
    if (!has_contrast) {
        ctx->contrast_transitions = 0;
        return false;
    }

    int x0 = pad, y0 = pad, x1 = w - pad, y1 = h - pad;
    memset(ctx->pixels, 0, (size_t)w * (size_t)h * sizeof(uint16_t));
    int transitions = 0;
    bool inv = (mode == QR_THRESH_OTSU_INV);
    for (int y = y0; y < y1; y++) {
        if ((y & 31) == 0 && qr_cancelled(ctx->cancel))
            return false;
        const uint8_t *src = ctx->image + (size_t)y * (size_t)w;
        uint16_t *dst = ctx->pixels + (size_t)y * (size_t)w;
        uint16_t prev = QR_PX_WHITE;
        for (int x = x0; x < x1; x++) {
            uint16_t px = inv ? (src[x] > t ? QR_PX_BLACK : QR_PX_WHITE)
                              : (src[x] <= t ? QR_PX_BLACK : QR_PX_WHITE);
            dst[x] = px;
            if (px != prev) { transitions++; prev = px; }
        }
    }
    ctx->contrast_transitions = transitions;
    return transitions >= 40;
}

/* ---- Iterative scanline flood-fill (stack-safe, DoS-bounded) -------------------------- */

typedef void (*QrSpanFn)(void *user, int y, int left, int right);

static bool flood_push(QrDetectCtx *ctx, int *sp, int y, int x0, int x1)
{
    if (y < 0 || y >= ctx->h || x0 > x1)
        return false;
    if (*sp >= ctx->flood_cap) {
        if (ctx->flood_cap >= QR_FLOOD_STACK_CAP)
            return false;
        int ncap = MINI(QR_FLOOD_STACK_CAP, ctx->flood_cap * 2);
        QrSpan *ns = mem_grow(ctx->flood_stack, (size_t)ncap * sizeof(QrSpan));
        if (!ns)
            return false;
        ctx->flood_stack = ns;
        ctx->flood_cap = ncap;
    }
    ctx->flood_stack[(*sp)++] = (QrSpan){y, x0, x1};
    return true;
}

static void flood_fill_seed(QrDetectCtx *ctx, int x, int y, uint16_t from, uint16_t to,
                            QrSpanFn func, void *user)
{
    int w = ctx->w;
    if (from == to || x < 0 || x >= w || y < 0 || y >= ctx->h)
        return;
    if (ctx->pixels[(size_t)y * (size_t)w + (size_t)x] != from)
        return;

    int sp = 0;
    flood_push(ctx, &sp, y, x, x);
    while (sp > 0) {
        QrSpan s = ctx->flood_stack[--sp];
        uint16_t *row = ctx->pixels + (size_t)s.y * (size_t)w;
        int xx = s.x0;
        while (xx <= s.x1) {
            while (xx <= s.x1 && row[xx] != from)
                xx++;
            if (xx > s.x1)
                break;
            int left = xx, right = xx;
            while (left > 0 && row[left - 1] == from) left--;
            while (right + 1 < w && row[right + 1] == from) right++;
            for (int i = left; i <= right; i++)
                row[i] = to;
            if (func)
                func(user, s.y, left, right);
            flood_push(ctx, &sp, s.y - 1, left, right);
            flood_push(ctx, &sp, s.y + 1, left, right);
            xx = right + 1;
        }
    }
}

static void area_count_cb(void *user, int y, int left, int right)
{
    (void)y;
    ((QrRegion *)user)->count += right - left + 1;
}

static int region_code(QrDetectCtx *ctx, int x, int y)
{
    if (x < 0 || x >= ctx->w || y < 0 || y >= ctx->h)
        return -1;
    uint16_t px = ctx->pixels[(size_t)y * (size_t)ctx->w + (size_t)x];
    if (px >= QR_PX_FIRST_REG && px <= QR_MAX_REGIONS)
        return (int)px;
    if (px != QR_PX_BLACK || ctx->num_regions >= QR_MAX_REGIONS)
        return -1;

    int reg_id = ctx->num_regions;
    if (reg_id >= ctx->cap_regions) {
        int ncap = MINI(QR_MAX_REGIONS + 1, ctx->cap_regions * 2);
        QrRegion *nr = mem_grow(ctx->regions, (size_t)ncap * sizeof(QrRegion));
        if (!nr)
            return -1;
        ctx->regions = nr;
        ctx->cap_regions = ncap;
    }
    ctx->num_regions++;
    QrRegion *box = &ctx->regions[reg_id];
    box->seed = (QrPoint){x, y};
    box->count = 0;
    box->capstone = -1;
    flood_fill_seed(ctx, x, y, QR_PX_BLACK, (uint16_t)reg_id, area_count_cb, box);
    return reg_id;
}

/* ---- Finder capstone extraction ------------------------------------------------------- */

typedef struct {
    QrPoint ref;
    QrPoint corners[4];
    int scores[4];
} CornerSearch;

static void find_one_corner_cb(void *user, int y, int left, int right)
{
    CornerSearch *cs = user;
    int dy = y - cs->ref.y, xs[2] = {left, right};
    for (int i = 0; i < 2; i++) {
        int dx = xs[i] - cs->ref.x, d = dx * dx + dy * dy;
        if (d > cs->scores[0]) { cs->scores[0] = d; cs->corners[0] = (QrPoint){xs[i], y}; }
    }
}

static void find_other_corners_cb(void *user, int y, int left, int right)
{
    CornerSearch *cs = user;
    int dx = cs->ref.x, dy = cs->ref.y, xs[2] = {left, right};
    for (int i = 0; i < 2; i++) {
        int x = xs[i];
        int sc[4] = {-dx * x - dy * y, dy * x - dx * y, dx * x + dy * y, -dy * x + dx * y};
        for (int k = 0; k < 4; k++)
            if (sc[k] > cs->scores[k]) { cs->scores[k] = sc[k]; cs->corners[k] = (QrPoint){x, y}; }
    }
}

static void find_region_corners(QrDetectCtx *ctx, int rcode, QrPoint ref, QrPoint out[4])
{
    QrRegion *reg = &ctx->regions[rcode];
    CornerSearch cs = {0};
    cs.ref = ref;
    cs.scores[0] = -1;
    flood_fill_seed(ctx, reg->seed.x, reg->seed.y, (uint16_t)rcode, QR_PX_MARK, find_one_corner_cb, &cs);
    cs.ref = (QrPoint){ref.x - cs.corners[0].x, ref.y - cs.corners[0].y};
    for (int k = 0; k < 4; k++) { cs.scores[k] = INT32_MIN; cs.corners[k] = reg->seed; }
    flood_fill_seed(ctx, reg->seed.x, reg->seed.y, QR_PX_MARK, (uint16_t)rcode, find_other_corners_cb, &cs);
    memcpy(out, cs.corners, 4 * sizeof(QrPoint));
}

static int fitness_cell(const QrDetectCtx *ctx, const double c[8], double u, double v);
static int fitness_capstone(const QrDetectCtx *ctx, const double c[8], int x, int y);

static void record_capstone(QrDetectCtx *ctx, int ring, int stone, QrPoint stone_ref)
{
    if (ctx->num_capstones >= QR_MAX_CAPSTONES)
        return;
    int idx = ctx->num_capstones;
    QrCapstone *cap = &ctx->capstones[idx];
    memset(cap, 0, sizeof *cap);
    cap->ring = ring;
    cap->stone = stone;
    cap->qr_grid = -1;

    find_region_corners(ctx, ring, stone_ref, cap->corners);
    if (!perspective_setup_rect(cap->c, cap->corners, 7.0, 7.0))
        return;
    if (fitness_capstone(ctx, cap->c, 0, 0) < 20)
        return;
    perspective_map(cap->c, 3.5, 3.5, &cap->center);
    ctx->regions[ring].capstone = idx;
    ctx->regions[stone].capstone = idx;
    ctx->num_capstones++;
}

static void test_capstone(QrDetectCtx *ctx, int y, int x_end, const int pb[5])
{
    int x_stone = x_end - pb[4] - pb[3] - pb[2] / 2;
    int x_ring_r = x_end - pb[4] / 2;
    int x_ring_l = x_end - pb[4] - pb[3] - pb[2] - pb[1] - pb[0] / 2;

    int ring_l = region_code(ctx, x_ring_l, y);
    int stone = region_code(ctx, x_stone, y);
    int ring_r = region_code(ctx, x_ring_r, y);
    if (ring_l < 0 || stone < 0 || ring_r < 0 || ring_l != ring_r || ring_l == stone)
        return;

    const QrRegion *rr = &ctx->regions[ring_l], *rs = &ctx->regions[stone];
    if (rr->capstone >= 0 || rs->capstone >= 0 || rs->count < 4 || rr->count < 12)
        return;
    if (rr->count * 10 < rs->count * 11 || rr->count > rs->count * 6)
        return;
    record_capstone(ctx, ring_l, stone, (QrPoint){x_stone, y});
}

static void finder_scan(QrDetectCtx *ctx)
{
    int w = ctx->w, h = ctx->h;
    for (int y = 0; y < h; y++) {
        if (((y & 15) == 0 && qr_cancelled(ctx->cancel)) || ctx->num_capstones >= QR_MAX_CAPSTONES)
            return;
        const uint16_t *row = ctx->pixels + (size_t)y * (size_t)w;
        int pb[5] = {0}, last_color = 0, run_len = 0, run_cnt = 0;

        for (int x = 0; x <= w; x++) {
            int color = (x < w) ? (row[x] != QR_PX_WHITE ? 1 : 0) : 0;
            if (x < w && color == last_color) {
                run_len++;
                continue;
            }
            if (run_len > 0) {
                memmove(pb, pb + 1, 4 * sizeof(int));
                pb[4] = run_len;
                run_cnt++;
                if (last_color == 1 && run_cnt >= 5) {
                    int avg4 = pb[0] + pb[1] + pb[3] + pb[4];
                    int err4 = MAXI(2, avg4 / 2);
                    if (qr_iabs(4 * pb[0] - avg4) <= err4 &&
                        qr_iabs(4 * pb[1] - avg4) <= err4 &&
                        qr_iabs(4 * pb[2] - 3 * avg4) <= 3 * err4 &&
                        qr_iabs(4 * pb[3] - avg4) <= err4 &&
                        qr_iabs(4 * pb[4] - avg4) <= err4) {
                        test_capstone(ctx, y, x - 1, pb);
                    }
                }
            }
            last_color = color;
            run_len = 1;
        }
    }
}

/* ---- Grid assembly, alignment centroid refinement, and perspective jiggle ------------- */

static void rotate_capstone(QrCapstone *cap, double ux, double uy, double vx, double vy)
{
    double sx = ux + vx, sy = uy + vy, best_score = 1e30;
    int best = 0;
    for (int i = 0; i < 4; i++) {
        double sc = (double)(cap->corners[i].x - cap->center.x) * sx +
                    (double)(cap->corners[i].y - cap->center.y) * sy;
        if (sc < best_score) { best_score = sc; best = i; }
    }
    if (best != 0) {
        QrPoint tmp[4];
        for (int i = 0; i < 4; i++)
            tmp[i] = cap->corners[(best + i) & 3];
        memcpy(cap->corners, tmp, sizeof tmp);
        perspective_setup_rect(cap->c, cap->corners, 7.0, 7.0);
    }
}

static int fitness_cell(const QrDetectCtx *ctx, const double c[8], double u, double v)
{
    QrPoint p;
    perspective_map(c, u + 0.5, v + 0.5, &p);
    if (p.x < 0 || p.x >= ctx->w || p.y < 0 || p.y >= ctx->h)
        return 0;
    return ctx->pixels[(size_t)p.y * (size_t)ctx->w + (size_t)p.x] != QR_PX_WHITE ? 1 : -1;
}

static int fitness_ring(const QrDetectCtx *ctx, const double c[8], int cx, int cy, int r)
{
    int score = 0;
    for (int i = 0; i < r * 2; i++) {
        score += fitness_cell(ctx, c, (double)(cx - r + i), (double)(cy - r));
        score += fitness_cell(ctx, c, (double)(cx + r), (double)(cy - r + i));
        score += fitness_cell(ctx, c, (double)(cx + r - i), (double)(cy + r));
        score += fitness_cell(ctx, c, (double)(cx - r), (double)(cy + r - i));
    }
    return score;
}

static int fitness_capstone(const QrDetectCtx *ctx, const double c[8], int x, int y)
{
    return fitness_cell(ctx, c, (double)(x + 3), (double)(y + 3)) +
           fitness_ring(ctx, c, x + 3, y + 3, 1) -
           fitness_ring(ctx, c, x + 3, y + 3, 2) +
           fitness_ring(ctx, c, x + 3, y + 3, 3);
}

static int fitness_apat(const QrDetectCtx *ctx, const double c[8], int cx, int cy)
{
    return fitness_cell(ctx, c, (double)cx, (double)cy) -
           fitness_ring(ctx, c, cx, cy, 1) +
           fitness_ring(ctx, c, cx, cy, 2);
}

static int fitness_all(const QrDetectCtx *ctx, const double c[8], int size)
{
    int score = fitness_capstone(ctx, c, 0, 0) +
                fitness_capstone(ctx, c, size - 7, 0) +
                fitness_capstone(ctx, c, 0, size - 7);
    for (int i = 7; i < size - 7; i++) {
        int want = (i & 1) ? -1 : 1;
        score += want * (fitness_cell(ctx, c, (double)i, 6.0) + fitness_cell(ctx, c, 6.0, (double)i));
    }
    int version = (size - 17) / 4;
    if (version >= 2 && version <= QR_MAX_VERSION) {
        int coords[7], n = qr_version_align_coords(version, coords);
        if (n >= 2)
            score += fitness_apat(ctx, c, coords[n - 1], coords[n - 1]);
        if (n >= 3) {
            score += fitness_apat(ctx, c, coords[1], coords[1]) +
                     fitness_apat(ctx, c, coords[n - 1], coords[1]) +
                     fitness_apat(ctx, c, coords[1], coords[n - 1]);
        }
    }
    return score;
}

static void jiggle_perspective(const QrDetectCtx *ctx, double c[8], int size)
{
    double adjust[8];
    for (int i = 0; i < 6; i++)
        adjust[i] = MAXI(0.02 * qr_fabs(c[i]), 0.04);
    adjust[6] = MAXI(0.02 * qr_fabs(c[6]), 0.0004);
    adjust[7] = MAXI(0.02 * qr_fabs(c[7]), 0.0004);

    int best = fitness_all(ctx, c, size);
    for (int pass = 0; pass < 5; pass++) {
        for (int i = 0; i < 8; i++) {
            double orig = c[i], step = adjust[i];
            c[i] = orig + step;
            int s_pos = fitness_all(ctx, c, size);
            c[i] = orig - step;
            int s_neg = fitness_all(ctx, c, size);
            if (s_pos > best && s_pos >= s_neg) { best = s_pos; c[i] = orig + step; }
            else if (s_neg > best) { best = s_neg; c[i] = orig - step; }
            else { c[i] = orig; }
            adjust[i] *= 0.5;
        }
    }
}

/* Search alignment center around (cx, cy) within +/-rad at given stride, averaging tied maxima. */
static bool align_scan_window(const QrDetectCtx *ctx, const double au[4], const double av[4],
                              const double base_x[4], const double base_y[4], int size,
                              int cx, int cy, int rad, int stride,
                              double *out_x, double *out_y, int *out_score)
{
    int best_score = -1000, best_cnt = 0;
    double sum_x = 0.0, sum_y = 0.0;
    double dx[4] = {base_x[0], base_x[1], 0.0, base_x[3]};
    double dy[4] = {base_y[0], base_y[1], 0.0, base_y[3]};

    for (int oy = -rad; oy <= rad; oy += stride) {
        int y = cy + oy;
        if (y < 2 || y >= ctx->h - 2)
            continue;
        for (int ox = -rad; ox <= rad; ox += stride) {
            int x = cx + ox;
            if (x < 2 || x >= ctx->w - 2 ||
                ctx->pixels[(size_t)y * (size_t)ctx->w + (size_t)x] == QR_PX_WHITE)
                continue;
            dx[2] = (double)x;
            dy[2] = (double)y;
            double tc[8];
            if (!perspective_setup_4pt(tc, au, av, dx, dy))
                continue;
            int sc = fitness_apat(ctx, tc, size - 7, size - 7);
            if (sc > best_score) { best_score = sc; sum_x = (double)x; sum_y = (double)y; best_cnt = 1; }
            else if (sc == best_score) { sum_x += (double)x; sum_y += (double)y; best_cnt++; }
        }
    }
    if (best_cnt <= 0 || best_score < 12)
        return false;
    *out_x = sum_x / (double)best_cnt;
    *out_y = sum_y / (double)best_cnt;
    *out_score = best_score;
    return true;
}

static bool setup_grid_perspective(const QrDetectCtx *ctx, QrGridSpec *g, int size, double out_c[8])
{
    const QrCapstone *ca = &ctx->capstones[g->caps[0]]; /* BL */
    const QrCapstone *cb = &ctx->capstones[g->caps[1]]; /* TL */
    const QrCapstone *cc = &ctx->capstones[g->caps[2]]; /* TR */

    double mod_h = (pt_dist(cb->corners[0], cb->corners[1]) + pt_dist(cc->corners[0], cc->corners[1]) + 2.0) / 14.0;
    double mod_v = (pt_dist(cb->corners[0], cb->corners[3]) + pt_dist(ca->corners[0], ca->corners[3]) + 2.0) / 14.0;
    double ex = 0.5 / MAXI(1.0, mod_h);
    double ey = 0.5 / MAXI(1.0, mod_v);

    double brx = (double)(cc->corners[1].x + ca->corners[3].x - cb->corners[0].x);
    double bry = (double)(cc->corners[1].y + ca->corners[3].y - cb->corners[0].y);
    double ix, iy;
    if (line_intersect(cc->corners[1], cc->corners[2], ca->corners[3], ca->corners[2], &ix, &iy)) {
        double span = pt_dist(cb->corners[0], cc->corners[1]) + pt_dist(cb->corners[0], ca->corners[3]);
        if (qr_fabs(ix - brx) + qr_fabs(iy - bry) <= span) { brx = ix; bry = iy; }
    }

    double u[4] = {ex, (double)size - ex, (double)size - ex, ex};
    double v[4] = {ey, ey, (double)size - ey, (double)size - ey};
    double dx[4] = {(double)cb->corners[0].x, (double)cc->corners[1].x, brx, (double)ca->corners[3].x};
    double dy[4] = {(double)cb->corners[0].y, (double)cc->corners[1].y, bry, (double)ca->corners[3].y};
    if (!perspective_setup_4pt(out_c, u, v, dx, dy))
        return false;

    if (size >= 25) {
        double u_al = (double)(size - 7) + 0.5;
        QrPoint est;
        perspective_map(out_c, u_al, u_al, &est);
        double au[4] = {ex, (double)size - ex, u_al, ex};
        double av[4] = {ey, ey, u_al, (double)size - ey};
        int search_r = CLAMPI(qr_round_int(MAXI(mod_h, mod_v) * 3.5), 4, 48);
        int stride = MAXI(1, search_r / 10);
        double ax = 0.0, ay = 0.0;
        int sc = 0;
        if (align_scan_window(ctx, au, av, dx, dy, size, est.x, est.y, search_r, stride, &ax, &ay, &sc)) {
            /* Sub-pixel 1px centroid refinement around the coarse alignment hit. */
            int fine_r = MAXI(stride + 2, qr_round_int(MAXI(mod_h, mod_v)));
            align_scan_window(ctx, au, av, dx, dy, size, qr_round_int(ax), qr_round_int(ay),
                              MINI(fine_r, 16), 1, &ax, &ay, &sc);
            double adx[4] = {dx[0], dx[1], ax, dx[3]};
            double ady[4] = {dy[0], dy[1], ay, dy[3]};
            double refined[8];
            if (perspective_setup_4pt(refined, au, av, adx, ady) &&
                fitness_all(ctx, refined, size) >= fitness_all(ctx, out_c, size)) {
                memcpy(out_c, refined, sizeof refined);
                g->align = (QrPoint){qr_round_int(ax), qr_round_int(ay)};
            }
        }
    }
    jiggle_perspective(ctx, out_c, size);
    return true;
}

static void record_qr_grid(QrDetectCtx *ctx, int a, int b, int c)
{
    if (ctx->num_grids >= QR_MAX_GRIDS)
        return;
    QrCapstone *ca = &ctx->capstones[a], *cb = &ctx->capstones[b], *cc = &ctx->capstones[c];

    double udx = (double)(cc->center.x - cb->center.x), udy = (double)(cc->center.y - cb->center.y);
    double vdx = (double)(ca->center.x - cb->center.x), vdy = (double)(ca->center.y - cb->center.y);
    double ulen = qr_sqrt(udx * udx + udy * udy), vlen = qr_sqrt(vdx * vdx + vdy * vdy);
    if (ulen < 10.0 || vlen < 10.0)
        return;

    rotate_capstone(ca, udx / ulen, udy / ulen, vdx / vlen, vdy / vlen);
    rotate_capstone(cb, udx / ulen, udy / ulen, vdx / vlen, vdy / vlen);
    rotate_capstone(cc, udx / ulen, udy / ulen, vdx / vlen, vdy / vlen);

    /* Add +1 pixel per span to account for inclusive corner coordinates [0 .. W-1]. */
    double mod_h = (pt_dist(cb->corners[0], cb->corners[1]) + pt_dist(cc->corners[0], cc->corners[1]) + 2.0) / 14.0;
    double mod_v = (pt_dist(cb->corners[0], cb->corners[3]) + pt_dist(ca->corners[0], ca->corners[3]) + 2.0) / 14.0;
    if (mod_h < 0.7 || mod_v < 0.7)
        return;

    double size_h = (pt_dist(cb->corners[0], cc->corners[1]) + 1.0) / mod_h;
    double size_v = (pt_dist(cb->corners[0], ca->corners[3]) + 1.0) / mod_v;
    int version = CLAMPI(qr_round_int(((size_h + size_v) * 0.5 - 17.0) / 4.0), 1, QR_MAX_VERSION);
    int grid_size = 17 + 4 * version;

    QrGridSpec *g = &ctx->grids[ctx->num_grids];
    memset(g, 0, sizeof *g);
    g->caps[0] = a; g->caps[1] = b; g->caps[2] = c;
    g->grid_size = grid_size;
    if (!setup_grid_perspective(ctx, g, grid_size, g->c))
        return;
    ca->qr_grid = cb->qr_grid = cc->qr_grid = ctx->num_grids++;
}

typedef struct {
    int idx;
    float dist;
} Neighbor;

static void group_capstones(QrDetectCtx *ctx)
{
    int n = ctx->num_capstones;
    for (int b = 0; b < n; b++) {
        if (qr_cancelled(ctx->cancel) || ctx->num_grids >= QR_MAX_GRIDS)
            return;
        const QrCapstone *cb = &ctx->capstones[b];
        if (cb->qr_grid >= 0)
            continue;

        Neighbor axes[4][QR_MAX_CAPSTONES];
        int cnt[4] = {0};
        for (int i = 0; i < n; i++) {
            if (i == b || ctx->capstones[i].qr_grid >= 0)
                continue;
            double u, v;
            if (!perspective_unmap(cb->c, &ctx->capstones[i].center, &u, &v))
                continue;
            double du = u - 3.5, dv = v - 3.5, au = qr_fabs(du), av = qr_fabs(dv);
            if (au > 7.0 && av <= MAXI(3.5, 0.30 * au))
                axes[du > 0.0 ? 0 : 2][cnt[du > 0.0 ? 0 : 2]++] = (Neighbor){i, (float)au};
            else if (av > 7.0 && au <= MAXI(3.5, 0.30 * av))
                axes[dv > 0.0 ? 1 : 3][cnt[dv > 0.0 ? 1 : 3]++] = (Neighbor){i, (float)av};
        }

        int best_a = -1, best_c = -1;
        double best_err = 1e30;
        for (int ax = 0; ax < 4; ax++) {
            int nx = (ax + 1) & 3;
            for (int ic = 0; ic < cnt[ax]; ic++) {
                for (int ia = 0; ia < cnt[nx]; ia++) {
                    int ci = axes[ax][ic].idx, ai = axes[nx][ia].idx;
                    if (ci == ai) continue;
                    double dc = axes[ax][ic].dist, da = axes[nx][ia].dist;
                    if (dc > da * 2.0 || da > dc * 2.0) continue;
                    int rb = ctx->regions[cb->ring].count;
                    int rc = ctx->regions[ctx->capstones[ci].ring].count;
                    int ra = ctx->regions[ctx->capstones[ai].ring].count;
                    int rmin = MINI(rb, MINI(rc, ra)), rmax = MAXI(rb, MAXI(rc, ra));
                    if (rmax > rmin * 4) continue;
                    int bcx = ctx->capstones[ci].center.x - cb->center.x;
                    int bcy = ctx->capstones[ci].center.y - cb->center.y;
                    int bax = ctx->capstones[ai].center.x - cb->center.x;
                    int bay = ctx->capstones[ai].center.y - cb->center.y;
                    if ((int64_t)bcx * bay - (int64_t)bcy * bax <= 0) continue;
                    double err = qr_fabs(dc - da) / (dc + da) + 0.0001 * (dc + da);
                    if (err < best_err) { best_err = err; best_a = ai; best_c = ci; }
                }
            }
        }
        if (best_a >= 0 && best_c >= 0)
            record_qr_grid(ctx, best_a, b, best_c);
    }
}

/* ---- Internal entry points ------------------------------------------------------------ */

void qr_detect_run(QrDetectCtx *ctx, uint8_t *gray_buf, int thresh_mode)
{
    ctx->image = gray_buf;
    ctx->num_regions = QR_PX_FIRST_REG;
    ctx->num_capstones = 0;
    ctx->num_grids = 0;
    if (!threshold_image(ctx, thresh_mode))
        return;
    finder_scan(ctx);
    if (qr_cancelled(ctx->cancel) || ctx->num_capstones < 3)
        return;
    group_capstones(ctx);
}

bool qr_detect_extract(const QrDetectCtx *ctx, int grid_idx, int override_size, QrCode *out)
{
    if (grid_idx < 0 || grid_idx >= ctx->num_grids)
        return false;
    QrGridSpec g = ctx->grids[grid_idx];
    double c[8];
    int size = override_size > 0 ? override_size : g.grid_size;
    if (size < 21 || size > QR_MAX_GRID_SIZE || ((size - 17) & 3) != 0)
        return false;
    if (size == g.grid_size)
        memcpy(c, g.c, sizeof c);
    else if (!setup_grid_perspective(ctx, &g, size, c))
        return false;

    memset(out, 0, sizeof *out);
    out->size = size;
    perspective_map(c, 0.0, 0.0, &out->corners[0]);
    perspective_map(c, (double)size, 0.0, &out->corners[1]);
    perspective_map(c, (double)size, (double)size, &out->corners[2]);
    perspective_map(c, 0.0, (double)size, &out->corners[3]);

    int bit = 0;
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++, bit++) {
            QrPoint p;
            perspective_map(c, (double)x + 0.5, (double)y + 0.5, &p);
            if (p.x >= 0 && p.x < ctx->w && p.y >= 0 && p.y < ctx->h &&
                ctx->pixels[(size_t)p.y * (size_t)ctx->w + (size_t)p.x] != QR_PX_WHITE) {
                out->cell_bitmap[bit >> 3] |= (uint8_t)(1u << (bit & 7));
            }
        }
    }
    return true;
}
