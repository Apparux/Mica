/* What a PP-OCR engine does around its two networks, whoever runs them. See pp_ocr.h. */
#include "pp_ocr.h"
#include "../platform.h"
#include "../simd.h"
#include <math.h>
HOT_FILE

#define PP_DET_AREA 600000.0f  /* the detector is given about this many pixels when the screen's scaling allows */
#define PP_DET_CAP 4000000.0f  /* and never more than this many */
#define PP_DET_THRESH 0.3f     /* a pixel is text above this */
#define PP_BOX_THRESH 0.5f     /* a region is a line when its pixels average above this */
#define PP_BOX_GROW 1.6f       /* the detector marks the core of a line: grow the box back */
#define PP_REC_MIN_W 320       /* the width the recognizer was trained at: narrower reads worse (measured) */

/* ---- pixels to the numbers the networks want: a colour byte v becomes v / 127.5 - 1 ---- */

/* The four pixels around a point blended with 8-bit weights (0..256 across, 0..256
 * down), all four channels at once, as four floats: blue, green, red, alpha. */
static inline __m128 sample(uint32_t p00, uint32_t p01, uint32_t p10, uint32_t p11, int wx, int wy)
{
    const __m128i zero = _mm_setzero_si128();
    __m128i wxv = _mm_unpacklo_epi64(_mm_set1_epi16((short)(256 - wx)), _mm_set1_epi16((short)wx));
    __m128i top = _mm_unpacklo_epi8(_mm_unpacklo_epi32(_mm_cvtsi32_si128((int)p00), _mm_cvtsi32_si128((int)p01)), zero);
    __m128i bot = _mm_unpacklo_epi8(_mm_unpacklo_epi32(_mm_cvtsi32_si128((int)p10), _mm_cvtsi32_si128((int)p11)), zero);
    top = _mm_mullo_epi16(top, wxv); /* at most 255 * 256: fits 16 bits */
    bot = _mm_mullo_epi16(bot, wxv);
    top = _mm_srli_epi16(_mm_add_epi16(top, _mm_srli_si128(top, 8)), 8); /* the four channels across the top */
    bot = _mm_srli_epi16(_mm_add_epi16(bot, _mm_srli_si128(bot, 8)), 8);
    __m128i v = _mm_add_epi32(_mm_madd_epi16(_mm_unpacklo_epi16(top, bot), _mm_set1_epi32((wy << 16) | (256 - wy))),
                              _mm_set1_epi32(128));
    return _mm_sub_ps(_mm_mul_ps(_mm_cvtepi32_ps(_mm_srli_epi32(v, 8)), _mm_set1_ps(1.0f / 127.5f)), _mm_set1_ps(1.0f));
}

static inline void put3(__m128 v, float *b, float *g, float *r)
{
    _mm_store_ss(b, v);
    _mm_store_ss(g, _mm_shuffle_ps(v, v, 1));
    _mm_store_ss(r, _mm_shuffle_ps(v, v, 2));
}

/* n packed BGRA pixels to three rows of floats */
static void row_planes(const uint32_t *px, int n, float *b, float *g, float *r)
{
    const __m128i low = _mm_set1_epi32(255);
    const __m128 scale = _mm_set1_ps(1.0f / 127.5f), one = _mm_set1_ps(1.0f);
    int x = 0;
    for (; x + 4 <= n; x += 4) {
        __m128i p = _mm_loadu_si128((const __m128i *)(px + x));
        _mm_storeu_ps(b + x, _mm_sub_ps(_mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(p, low)), scale), one));
        _mm_storeu_ps(g + x, _mm_sub_ps(_mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(p, 8), low)), scale), one));
        _mm_storeu_ps(r + x, _mm_sub_ps(_mm_mul_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(p, 16), low)), scale), one));
    }
    for (; x < n; x++) {
        uint32_t p = px[x];
        b[x] = (float)(p & 255) * (1.0f / 127.5f) - 1.0f;
        g[x] = (float)((p >> 8) & 255) * (1.0f / 127.5f) - 1.0f;
        r[x] = (float)((p >> 16) & 255) * (1.0f / 127.5f) - 1.0f;
    }
}

/* where source pixels fall for each of n output pixels of a resize from sn: the left
 * neighbour and the weight (0..256) of the right one, as OpenCV's linear resize */
static void resize_map(int n, int sn, int *at, int *weight)
{
    float step = (float)sn / (float)n;
    for (int i = 0; i < n; i++) {
        float s = ((float)i + 0.5f) * step - 0.5f;
        if (s < 0)
            s = 0;
        at[i] = MINI((int)s, sn - 1);
        weight[i] = at[i] + 1 < sn ? (int)((s - (float)(int)s) * 256.0f) : 0;
    }
}

/* ---- finding the lines ---- */

/* How much smaller the detector may see the picture. It finds text down to about 9
 * pixels high (measured), and what is 12 pixels on a 100% screen is 24 on a 200% one:
 * so a big picture is shrunk towards PP_DET_AREA, but never below its 100% size. */
float pp_det_scale(int w, int h, float screen)
{
    float area = (float)w * (float)h, s = 1, least = screen > 1 ? 1 / screen : 1;
    if (area > PP_DET_AREA)
        s = __builtin_sqrtf(PP_DET_AREA / area);
    if (s < least)
        s = least;
    if (area * s * s > PP_DET_CAP)
        s = __builtin_sqrtf(PP_DET_CAP / area);
    return s;
}

bool pp_det_input(const uint32_t *px, int stride, int w, int h, float scale, PpDetIn *d)
{
    d->scale = scale;
    d->sw = scale < 1 ? MAXI(1, (int)((float)w * scale + 0.5f)) : w;
    d->sh = scale < 1 ? MAXI(1, (int)((float)h * scale + 0.5f)) : h;
    d->W = (d->sw + 2 * PP_DET_PAD + 31) & ~31;
    d->H = (d->sh + 2 * PP_DET_PAD + 31) & ~31;
    size_t plane = (size_t)d->W * d->H;
    d->t = mem_raw(plane * 3 * sizeof(float));
    int *xi = scale < 1 ? mem_raw((size_t)d->sw * sizeof(int) * 2) : NULL;
    if (!d->t || (scale < 1 && !xi)) {
        mem_free(d->t);
        mem_free(xi);
        d->t = NULL;
        return false;
    }
    int *xw = xi ? xi + d->sw : NULL;
    if (scale < 1)
        resize_map(d->sw, w, xi, xw);
    float step = (float)h / (float)d->sh;
    for (int y = 0; y < d->sh; y++) {
        float *b = d->t + (size_t)(y + PP_DET_PAD) * d->W + PP_DET_PAD, *g = b + plane, *r = g + plane;
        if (scale < 1) {
            float s = ((float)y + 0.5f) * step - 0.5f;
            if (s < 0)
                s = 0;
            int y0 = MINI((int)s, h - 1), wy = y0 + 1 < h ? (int)((s - (float)(int)s) * 256.0f) : 0;
            const uint32_t *a = px + (size_t)y0 * stride, *c = px + (size_t)MINI(y0 + 1, h - 1) * stride;
            for (int x = 0; x < d->sw; x++) {
                int x0 = xi[x], x1 = MINI(x0 + 1, w - 1);
                put3(sample(a[x0], a[x1], c[x0], c[x1], xw[x], wy), b + x, g + x, r + x);
            }
        } else {
            row_planes(px + (size_t)y * stride, w, b, g, r);
        }
        /* the margin left and right repeats the first and the last pixel */
        for (float *p = b; p <= r; p += r - g) {
            for (int x = -PP_DET_PAD; x < 0; x++)
                p[x] = p[0];
            for (int x = d->sw; x < d->W - PP_DET_PAD; x++)
                p[x] = p[d->sw - 1];
        }
    }
    /* and above and below, the first and the last row */
    for (int c = 0; c < 3; c++) {
        float *p = d->t + plane * c;
        for (int y = 0; y < PP_DET_PAD; y++)
            memcpy(p + (size_t)y * d->W, p + (size_t)PP_DET_PAD * d->W, (size_t)d->W * sizeof(float));
        for (int y = PP_DET_PAD + d->sh; y < d->H; y++)
            memcpy(p + (size_t)y * d->W, p + (size_t)(PP_DET_PAD + d->sh - 1) * d->W, (size_t)d->W * sizeof(float));
    }
    mem_free(xi);
    return true;
}

/* A run of text pixels in one row. Runs that touch, across rows too, are one region:
 * each run points towards its region's first run, which carries the region's box. */
typedef struct {
    int x0, x1, y; /* x1 inclusive */
    int shape;
    int up;        /* a run of the same region nearer its first; itself for the first */
    int l, r, b;   /* the region's box, kept in its first run (its top is that run's y) */
} Run;

static int run_first(Run *run, int i)
{
    while (run[i].up != i) {
        run[i].up = run[run[i].up].up; /* halve the path on the way */
        i = run[i].up;
    }
    return i;
}

/* Estimate the text baseline from the connected component, excluding other
 * lines in its bounding rectangle. Project the two ends of every run to
 * obtain the oriented extents without storing a point per detector pixel. */
typedef struct {
    double x, y, xx, xy, yy;
    int pixels;
    float ux, uy, u0, u1, v0, v1, score;
    bool rotated;
} Shape;

static Shape *line_shapes(Run *runs, int n, const float *map, int stride)
{
    int count = 0;
    for (int i = 0; i < n; i++) {
        Run *r = runs+i;
        r->shape = -1;
        if (r->up == i && r->r-r->l >= 3 && r->b-r->y >= 3) r->shape = count++;
    }
    Shape *s = mem_alloc((size_t)count * sizeof *s);
    if (!s) return NULL;
    for (int i = 0; i < n; i++) {
        Run *r = runs+i, *root = runs+run_first(runs,i);
        r->shape = root->shape;
        if (r->shape < 0) continue;
        Shape *a = s+r->shape;
        int length = r->x1-r->x0+1;
        double mid = .5*(r->x0+r->x1)-root->l, y = r->y-root->y;
        a->pixels += length;
        a->x += length*mid; a->y += length*y;
        a->xx += length*(mid*mid+((double)length*length-1)/12);
        a->xy += length*mid*y; a->yy += length*y*y;
    }
    for (int i = 0; i < count; i++) {
        Shape *a = s+i;
        double xx = a->xx-a->x*a->x/a->pixels, yy = a->yy-a->y*a->y/a->pixels;
        double xy = a->xy-a->x*a->y/a->pixels, diff = xx-yy;
        double spread = sqrt(diff*diff+4*xy*xy);
        if (spread < .55*(xx+yy) || xy == 0) continue;
        double dx = diff >= 0 ? diff+spread : 2*xy;
        double dy = diff >= 0 ? 2*xy : spread-diff;
        double norm = sqrt(dx*dx+dy*dy);
        bool vertical = fabs(dy) > .85*norm;
        if ((vertical && dy < 0) || (!vertical && dx < 0)) norm = -norm;
        a->ux = dx/norm; a->uy = dy/norm;
        a->rotated = fabsf(a->ux) > .035f && fabsf(a->uy) > .035f;
        a->u0 = a->v0 = 1e20f; a->u1 = a->v1 = -1e20f;
    }
    for (int i = 0; i < n; i++) {
        Run *r = runs+i;
        if (r->shape < 0 || !s[r->shape].rotated) continue;
        Shape *a = s+r->shape;
        for (int side = 0; side < 2; side++) {
            int x = side ? r->x1 : r->x0;
            float u = x*a->ux+r->y*a->uy, v = -x*a->uy+r->y*a->ux;
            a->u0 = MINI(a->u0,u); a->u1 = MAXI(a->u1,u);
            a->v0 = MINI(a->v0,v); a->v1 = MAXI(a->v1,v);
        }
        const float *row = map+(size_t)r->y*stride;
        for (int x = r->x0; x <= r->x1; x++) a->score += row[x];
    }
    return s;
}

static void orient_box(PpBox *b, const Shape *s, float inv, int w, int h)
{
    float length = s->u1-s->u0, thickness = s->v1-s->v0;
    float pad = length*thickness*PP_BOX_GROW/(2*(length+thickness));
    b->direction = fabsf(s->uy) > .85f ? OCR_VERTICAL : OCR_SLANTED;
    b->length = MAXI(1,(int)((length+2*pad)*inv+.5f));
    b->thickness = MAXI(1,(int)((thickness+2*pad)*inv+.5f));
    b->l = w-1; b->r = 0; b->t = h-1; b->b = 0;
    for (int k = 0; k < 4; k++) {
        float u = k == 1 || k == 2 ? s->u1+pad : s->u0-pad;
        float v = k >= 2 ? s->v1+pad : s->v0-pad;
        int x = CLAMPI((int)((u*s->ux-v*s->uy-PP_DET_PAD)*inv+.5f),0,w-1);
        int y = CLAMPI((int)((u*s->uy+v*s->ux-PP_DET_PAD)*inv+.5f),0,h-1);
        b->quad[k] = (POINT){x,y};
        b->l = MINI(b->l,x); b->r = MAXI(b->r,x);
        b->t = MINI(b->t,y); b->b = MAXI(b->b,y);
    }
}

/* The detector's map to boxes in the picture: the connected regions of text pixels,
 * each kept when it is big and sure enough, and grown by PP_BOX_GROW.
 *
 * The map becomes one bit per pixel (4 pixels a comparison), each text pixel is
 * widened by one to the right and down as PaddleOCR does (two shifts and an OR), and
 * the rows are walked as runs of set bits found by bit scans: the cost is that of
 * reading the map once, plus a little per run. */
int pp_det_boxes(const float *p, const PpDetIn *d, int w, int h, PpBox *out)
{
    int W = d->W, H = d->H, nw = W / 64 + 1, n = 0;
    uint64_t *bits = mem_alloc((size_t)nw * 3 * sizeof(uint64_t)); /* this row, the one above, both widened */
    int cap = 4096, nrun = 0, above = 0, above_end = 0;
    Run *run = mem_raw((size_t)cap * sizeof(Run));
    if (!bits || !run) {
        mem_free(bits);
        mem_free(run);
        return 0;
    }
    uint64_t *cur = bits, *prev = bits + nw, *wide = bits + 2 * nw;
    const __m128 thresh = _mm_set1_ps(PP_DET_THRESH);
    for (int y = 0; y < H; y++) {
        const float *row = p + (size_t)y * W;
        for (int x = 0, k = 0; x < W; x += 64, k++) {
            uint64_t v = 0;
            for (int i = 0; i < 64 && x + i < W; i += 4)
                v |= (uint64_t)_mm_movemask_ps(_mm_cmpgt_ps(_mm_loadu_ps(row + x + i), thresh)) << i;
            cur[k] = v;
        }
        uint64_t carry = 0, any = 0;
        for (int k = 0; k < nw; k++) {
            uint64_t v = cur[k] | prev[k];
            wide[k] = v | v << 1 | carry;
            carry = v >> 63;
            any |= wide[k];
        }
        wide[nw - 1] &= ((uint64_t)1 << (W & 63)) - 1; /* nothing is widened past the right edge */
        int first = nrun;
        if (any) {
            /* a run starts at a set bit whose left neighbour is clear, and ends at one
             * whose right neighbour is clear: as many starts as ends, in the same order */
            uint64_t left = 0;
            for (int k = 0; k < nw; k++) {
                uint64_t v = wide[k], starts = v & ~(v << 1 | left);
                left = v >> 63;
                for (; starts; starts &= starts - 1) {
                    if (nrun == cap) {
                        Run *more = mem_grow(run, (size_t)(cap *= 2) * sizeof(Run));
                        if (!more) {
                            mem_free(bits);
                            mem_free(run);
                            return 0;
                        }
                        run = more;
                    }
                    Run *q = &run[nrun];
                    q->x0 = k * 64 + __builtin_ctzll(starts);
                    q->y = y;
                    q->up = nrun++;
                }
            }
            int at = first;
            for (int k = 0; k < nw; k++) {
                uint64_t v = wide[k], right = k + 1 < nw ? wide[k + 1] << 63 : 0, ends = v & ~(v >> 1 | right);
                for (; ends; ends &= ends - 1) {
                    Run *q = &run[at++];
                    q->x1 = k * 64 + __builtin_ctzll(ends);
                    q->l = q->x0, q->r = q->x1, q->b = y;
                }
            }
            /* join with the runs of the row above that touch, corners included */
            for (int i = above, j = first; i < above_end && j < nrun;) {
                if (run[j].x0 <= run[i].x1 + 1 && run[i].x0 <= run[j].x1 + 1) {
                    int a = run_first(run, i), b = run_first(run, j);
                    if (a != b) {
                        int keep = MINI(a, b), gone = MAXI(a, b);
                        run[gone].up = keep;
                        run[keep].l = MINI(run[keep].l, run[gone].l);
                        run[keep].r = MAXI(run[keep].r, run[gone].r);
                        run[keep].b = MAXI(run[keep].b, run[gone].b);
                    }
                }
                run[i].x1 < run[j].x1 ? i++ : j++;
            }
        }
        above = first, above_end = nrun;
        uint64_t *swap = cur;
        cur = prev, prev = swap;
    }
    Shape *shapes = line_shapes(run,nrun,p,W);
    float inv = 1.0f / d->scale;
    for (int i = 0; i < nrun && n < PP_MAX_BOXES; i++) {
        const Run *q = &run[i];
        if (q->up != i)
            continue;
        int x0 = q->l, x1 = q->r, y0 = q->y, y1 = q->b;
        int bw = x1 - x0, bh = y1 - y0; /* as PaddleOCR measures: between the centres of the edge pixels */
        if (MINI(bw, bh) < 3)
            continue;
        __m128 sum4 = _mm_setzero_ps();
        float sum = 0;
        for (int y = y0; y <= y1; y++) {
            const float *row = p + (size_t)y * W;
            int x = x0;
            for (; x + 4 <= x1 + 1; x += 4)
                sum4 = _mm_add_ps(sum4, _mm_loadu_ps(row + x));
            for (; x <= x1; x++)
                sum += row[x];
        }
        float part[4];
        _mm_storeu_ps(part, sum4);
        float score = (sum + part[0] + part[1] + part[2] + part[3]) / (float)((bw + 1) * (bh + 1));
        Shape *shape = shapes && q->shape >= 0 ? shapes+q->shape : NULL;
        bool oriented = shape && shape->rotated &&
            (shape->u1-shape->u0)*(shape->v1-shape->v0) < .9f*bw*bh;
        if (oriented) score = shape->score/shape->pixels;
        if (score < PP_BOX_THRESH)
            continue;
        float grow = (float)bw * (float)bh * PP_BOX_GROW / (2.0f * (float)(bw + bh));
        if ((float)MINI(bw, bh) + 2 * grow < 5)
            continue;
        /* back to the picture: off with the margin, undo the scaling */
        PpBox *b = &out[n];
        b->l = CLAMPI((int)(((float)x0 - grow - PP_DET_PAD) * inv + 0.5f), 0, w - 1);
        b->t = CLAMPI((int)(((float)y0 - grow - PP_DET_PAD) * inv + 0.5f), 0, h - 1);
        b->r = CLAMPI((int)(((float)x1 + grow - PP_DET_PAD) * inv + 0.5f), 0, w - 1);
        b->b = CLAMPI((int)(((float)y1 + grow - PP_DET_PAD) * inv + 0.5f), 0, h - 1);
        b->direction = OCR_HORIZONTAL; b->length = 0;
        if (oriented) orient_box(b,shape,inv,w,h);
        else if ((b->b-b->t)*2 >= (b->r-b->l)*3) {
            b->direction = OCR_VERTICAL;
            b->quad[0] = (POINT){b->r,b->t}; b->quad[1] = (POINT){b->r,b->b};
            b->quad[2] = (POINT){b->l,b->b}; b->quad[3] = (POINT){b->l,b->t};
        }
        b->score = score;
        if (b->r - b->l > 3 && b->b - b->t > 3)
            n++;
    }
    mem_free(shapes);
    mem_free(bits);
    mem_free(run);
    return n;
}

/* ---- reading the lines ---- */

/* Index and value of the largest of n numbers. When they are probabilities (they add
 * up to 1), nothing can beat one above a half, so the search stops there: for the
 * blank, which is most steps, at the first number. */
static int argmax(const float *v, int n, bool probabilities, float *best)
{
    int at = 0;
    float b = v[0], enough = probabilities ? 0.5f : 3.0e38f;
    for (int i = 1; i < n && b <= enough; i++)
        if (v[i] > b) {
            b = v[i];
            at = i;
        }
    *best = b;
    return at;
}

/* One line of the picture as the recognizer's input: its box scaled to PP_REC_H high and
 * rw wide into 3 planes of row length W, the rest of each row zero (the padding the
 * model was trained with). A box much taller than wide is vertical text and is
 * turned on its side first, as PaddleOCR does. */
static void rec_fill(const uint32_t *px, int stride, const PpBox *bx, bool turn, float *t, int W, int rw, int *xi)
{
    int cw = bx->r - bx->l, ch = bx->b - bx->t;
    int sw = turn ? ch : cw, sh = turn ? cw : ch; /* the source as the recognizer sees it */
    if (bx->length) {
        const POINT *q = bx->quad;
        size_t plane = (size_t)W * PP_REC_H;
        for (int y = 0; y < PP_REC_H; y++) {
            float v = (y+.5f)/PP_REC_H;
            float lx = q[0].x+(q[3].x-q[0].x)*v, ly = q[0].y+(q[3].y-q[0].y)*v;
            float dx = (q[1].x+(q[2].x-q[1].x)*v-lx)/rw;
            float dy = (q[1].y+(q[2].y-q[1].y)*v-ly)/rw;
            float *blue = t+(size_t)y*W, *green = blue+plane, *red = green+plane;
            for (int x = 0; x < rw; x++) {
                float fx = CLAMPI(lx+(x+.5f)*dx,bx->l,bx->r), fy = CLAMPI(ly+(x+.5f)*dy,bx->t,bx->b);
                int x0 = (int)fx, x1 = MINI(x0+1,bx->r), y0 = (int)fy, y1 = MINI(y0+1,bx->b);
                const uint32_t *a = px+(size_t)y0*stride, *b = px+(size_t)y1*stride;
                put3(sample(a[x0],a[x1],b[x0],b[x1],(int)((fx-x0)*256),(int)((fy-y0)*256)),blue+x,green+x,red+x);
            }
            for (int x = rw; x < W; x++) blue[x] = green[x] = red[x] = 0;
        }
        return;
    }
    int *xw = xi + rw;
    resize_map(rw, sw, xi, xw);
    size_t plane = (size_t)W * PP_REC_H;
    float step = (float)sh / (float)PP_REC_H;
    const uint32_t *o = px + (size_t)bx->t * stride + bx->l;
    for (int y = 0; y < PP_REC_H; y++) {
        float s = ((float)y + 0.5f) * step - 0.5f;
        if (s < 0)
            s = 0;
        int y0 = MINI((int)s, sh - 1), y1 = MINI(y0 + 1, sh - 1), wy = y0 + 1 < sh ? (int)((s - (float)(int)s) * 256.0f) : 0;
        float *b = t + (size_t)y * W, *g = b + plane, *r = g + plane;
        if (!turn) {
            const uint32_t *a = o + (size_t)y0 * stride, *c = o + (size_t)y1 * stride;
            for (int x = 0; x < rw; x++) {
                int x0 = xi[x], x1 = MINI(x0 + 1, sw - 1);
                put3(sample(a[x0], a[x1], c[x0], c[x1], xw[x], wy), b + x, g + x, r + x);
            }
        } else { /* turned a quarter left: (x, y) of the turned line is (cw - 1 - y, x) of the box */
            const uint32_t *a = o + (cw - 1 - y0), *c = o + (cw - 1 - y1);
            for (int x = 0; x < rw; x++) {
                size_t r0 = (size_t)xi[x] * stride, r1 = (size_t)MINI(xi[x] + 1, sw - 1) * stride;
                put3(sample(a[r0], a[r1], c[r0], c[r1], xw[x], wy), b + x, g + x, r + x);
            }
        }
        if (rw < W) {
            memset(b + rw, 0, (size_t)(W - rw) * sizeof(float));
            memset(g + rw, 0, (size_t)(W - rw) * sizeof(float));
            memset(r + rw, 0, (size_t)(W - rw) * sizeof(float));
        }
    }
}

/* one UTF-8 character list entry appended as UTF-16 */
static void add_utf8(Str *s, const char *u, int len)
{
    for (int i = 0; i < len;) {
        unsigned c = (unsigned char)u[i++], more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        if (more)
            c &= 0x3Fu >> more;
        for (; more && i < len; more--)
            c = c << 6 | ((unsigned char)u[i++] & 0x3F);
        WCHAR w[2] = {(WCHAR)c, 0};
        if (c >= 0x10000) {
            c -= 0x10000;
            w[0] = (WCHAR)(0xD800 + (c >> 10));
            w[1] = (WCHAR)(0xDC00 + (c & 0x3FF));
        }
        str_addn(s, w, w[1] ? 2 : 1);
    }
}

/* The recognizer's answer for one line (T steps of C probabilities) as text: the best
 * character of every step, without repeats and blanks. Returns the mean probability
 * of the characters kept, 0 when there are none. */
static float decode(const float *p, int T, int C, const PpDict *dict, Str *s, Str *centers,
                    float position_scale)
{
    int last = 0, kept = 0;
    float sum = 0, one = 0;
    for (int i = 0; i < C; i++)
        one += p[i];
    bool probabilities = one > 0.99f && one < 1.01f;
    for (int t = 0; t < T; t++, p += C) {
        float best;
        int at = argmax(p, C, probabilities, &best);
        if (at && at != last) { /* 0 is the blank */
            int before = s->n;
            if (at <= dict->n)
                add_utf8(s, dict->text + dict->at[at - 1], dict->at[at] - dict->at[at - 1] - 1);
            else
                str_addn(s, u" ", 1); /* the entry after the list is the space */
            if (centers) {
                WCHAR x = (WCHAR)MINI(65535.f, (t + 0.5f) * position_scale);
                for (int k = before; k < s->n; ++k) str_addn(centers, &x, 1);
            }
            sum += best;
            kept++;
        }
        last = at;
    }
    return kept ? sum / (float)kept : 0;
}

bool pp_dict_open(PpDict *d, const char *text)
{
    int n = 1, len = 0;
    for (; text[len]; len++)
        n += text[len] == '\n';
    int *at = mem_alloc(((size_t)n + 1) * sizeof(int));
    if (!at)
        return false;
    n = 0;
    at[n++] = 0;
    for (int i = 0; i < len; i++)
        if (text[i] == '\n')
            at[n++] = i + 1;
    at[n] = len + 1;
    *d = (PpDict){text, at, n};
    return true;
}

void pp_dict_free(PpDict *d)
{
    mem_free(d->at);
    memset(d, 0, sizeof *d);
}

static bool on_its_side(const PpBox *b)
{
    return (b->b - b->t) * 2 >= (b->r - b->l) * 3;
}

const float *pp_rec_input(PpScratch *sc, const uint32_t *px, int stride, const PpBox *b, int *width)
{
    int cw = b->r - b->l, ch = b->b - b->t;
    bool turn = on_its_side(b);
    float want = b->length ? (float)PP_REC_H*b->length/b->thickness : (float)PP_REC_H * (turn ? (float)ch / (float)cw : (float)cw / (float)ch);
    int rw = MAXI(1, (int)want + ((float)(int)want < want)), W = MAXI(PP_REC_MIN_W, rw);
    size_t need = (size_t)W * PP_REC_H * 3;
    if (need > sc->tcap) {
        mem_free(sc->t);
        sc->t = mem_raw((sc->tcap = need + need / 2) * sizeof(float));
    }
    if (rw * 2 > sc->mapcap) {
        mem_free(sc->map);
        sc->map = mem_raw((size_t)(sc->mapcap = rw * 3) * sizeof(int));
    }
    if (!sc->t || !sc->map) {
        mem_free(sc->t);
        mem_free(sc->map);
        sc->t = NULL, sc->map = NULL, sc->tcap = 0, sc->mapcap = 0;
        return NULL;
    }
    rec_fill(px, stride, b, turn, sc->t, W, rw, sc->map);
    sc->W = W, sc->rw = rw;
    *width = W;
    return sc->t;
}

bool pp_rec_text(PpScratch *sc, const PpDict *dict, const PpBox *b, const float *p, int T, int C, bool locate_chars,
                 OcrLine *ln)
{
    int steps = MINI(T, (int)((int64_t)sc->rw * T / sc->W) + 2); /* the rest is padding */
    ln->text = sc->chars.n;
    ln->score = decode(p, steps, C, dict, &sc->chars, locate_chars ? &sc->centers : NULL,
                       65535.f * sc->W / ((float)T * sc->rw));
    ln->len = sc->chars.n - ln->text;
    ln->rc = (RECT){b->l, b->t, b->r, b->b};
    ln->direction = b->direction;
    if (ln->direction == OCR_HORIZONTAL) ocr_horizontal_quad(ln);
    else memcpy(ln->quad, b->quad, sizeof ln->quad);
    return !locate_chars || sc->centers.n == sc->chars.n;
}

bool pp_rec_keep(const PpScratch *sc, const OcrLine *ln, bool locate_chars, OcrOut *out)
{
    if (ln->score < PP_TEXT_SCORE || !ln->len)
        return true;
    OcrLine *o = &out->line[out->n++];
    *o = *ln;
    return ocr_take_text(out, o, sc->chars.p + ln->text, locate_chars ? sc->centers.p + ln->text : NULL);
}

void pp_scratch_free(PpScratch *sc)
{
    mem_free(sc->t);
    mem_free(sc->map);
    str_free(&sc->chars);
    str_free(&sc->centers);
    memset(sc, 0, sizeof *sc);
}
