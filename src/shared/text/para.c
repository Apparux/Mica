/* Native preprocessing and signed partition for line2para, specialized for upright
 * recognized rectangles. See para.h; upstream attribution: docs/line2para.md. */
#include "para_internal.h"
#include <math.h>

/* The program is linked without a math library on Windows: the x87 has these four built in. */
#if defined(_WIN32) && defined(__x86_64__)
#pragma GCC push_options
#pragma GCC optimize("O2", "unsafe-math-optimizations", "no-math-errno")
#pragma GCC target("fpmath=387")
#endif

double para_log(double x)
{
    return log(x);
}
double para_exp(double x)
{
    return exp(x);
}
double para_cos(double x)
{
    return cos(x);
}
double para_sin(double x)
{
    return sin(x);
}

#if defined(_WIN32) && defined(__x86_64__)
#pragma GCC pop_options
#endif
HOT_FILE

typedef struct ParaLine {
    RECT rc, frame;
    bool vertical;
    int nearest, neighbors;
    double left_indent, right_indent, rank, asymmetry;
    float style[10];
} Line;

typedef struct ParaEdge {
    int a, b;
    float priority;
    bool veto;
} Edge;

static double median(double *v, int n, bool lower)
{
    for (int i = 1; i < n; i++) {
        double x = v[i];
        int j = i;
        while (j && x < v[j - 1]) {
            v[j] = v[j - 1];
            j--;
        }
        v[j] = x;
    }
    return lower ? v[(n - 1) / 2] : (v[(n - 1) / 2] + v[n / 2]) * 0.5;
}

static RECT transpose(RECT r)
{
    return (RECT){r.top, r.left, r.bottom, r.right};
}

static int width(RECT r)
{
    return r.right - r.left;
}
static int height(RECT r)
{
    return r.bottom - r.top;
}
static double cx(RECT r)
{
    return (r.left + (double)r.right) * 0.5;
}
static double cy(RECT r)
{
    return (r.top + (double)r.bottom) * 0.5;
}
static double gap(RECT a, RECT b)
{
    return fabs((double)(cy(b) >= cy(a) ? b.top - a.bottom : b.bottom - a.top));
}

static double corner_dist(RECT a, RECT b)
{
    double x = a.left - b.left, y = a.top - b.top;
    return x * x + y * y;
}

static void directions(Line *lines, int n)
{
    int parent[PARA_MAX_LINES], assigned = 0, strongest = 0;
    double ratio = 0;
    for (int i = 0; i < n; i++) {
        int w = width(lines[i].rc), h = height(lines[i].rc);
        double aspect = (double)MAXI(w, h) / MINI(w, h);
        if (aspect > ratio) {
            strongest = i;
            ratio = aspect;
        }
        lines[i].vertical = h > w;
        parent[i] = -1;
        if (aspect >= 1.2) {
            assigned++;
            continue;
        }
        double best = 1e100;
        for (int j = 0; j < n; j++)
            if (i != j) {
                double d = corner_dist(lines[i].rc, lines[j].rc);
                if (d < best) {
                    best = d;
                    parent[i] = j;
                }
            }
    }
    if (!assigned) {
        for (int i = 0; i < n; i++)
            lines[i].vertical = lines[strongest].vertical;
    } else
        while (assigned < n) {
            int before = assigned;
            for (int i = 0; i < n; i++)
                if (parent[i] >= 0 && parent[parent[i]] < 0) {
                    lines[i].vertical = lines[parent[i]].vertical;
                    parent[i] = -1;
                    assigned++;
                }
            if (before != assigned) continue;
            /* Resolve an ambiguous cycle from the closest already assigned line. */
            double best = 1e100;
            int from = 0, to = 0;
            for (int i = 0; i < n; i++)
                if (parent[i] >= 0)
                    for (int j = 0; j < n; j++)
                        if (parent[j] < 0) {
                            double d = corner_dist(lines[i].rc, lines[j].rc);
                            if (d < best) {
                                best = d;
                                from = j;
                                to = i;
                            }
                        }
            lines[to].vertical = lines[from].vertical;
            parent[to] = -1;
            assigned++;
        }
    for (int i = 0; i < n; i++)
        lines[i].frame = lines[i].vertical ? transpose(lines[i].rc) : lines[i].rc;
}

typedef struct {
    double center, spread, thickness;
} Scale;
static double overlap_x(RECT a, RECT b)
{
    return MINI(a.right, b.right) - MAXI(a.left, b.left);
}
static double overlap_y(RECT a, RECT b)
{
    return MINI(a.bottom, b.bottom) - MAXI(a.top, b.top);
}

static void neighborhood(Line *lines, int n, bool vertical, Scale *scale, double *scratch)
{
    double *values = scratch, *gaps = values + n, *shorts = gaps + n;
    int count = 0, ngaps = 0;
    for (int i = 0; i < n; i++)
        if (lines[i].vertical == vertical) {
            RECT a = lines[i].frame;
            values[count] = height(a);
            shorts[count++] = MINI(width(a), height(a));
            double best_y = 1e100, best_x = 1e100;
            int best_column = 2;
            lines[i].nearest = -1;
            for (int j = 0; j < n; j++)
                if (i != j && lines[j].vertical == vertical) {
                    RECT b = lines[j].frame;
                    int column = overlap_x(a, b) <= 0.1 * MINI(width(a), width(b));
                    double y = fabs(cy(b) - cy(a)), x = fabs(cx(b) - cx(a));
                    if (column < best_column ||
                        (column == best_column && (y < best_y || (y == best_y && x < best_x)))) {
                        best_column = column;
                        best_y = y;
                        best_x = x;
                        lines[i].nearest = j;
                    }
                }
            if (lines[i].nearest >= 0) {
                double g = gap(a, lines[lines[i].nearest].frame);
                if (g > 0) gaps[ngaps++] = g;
            }
        }
    if (!count) return;
    scale->thickness = median(shorts, count, false);
    double typical = median(values, count, false);
    scale->center = ngaps ? median(gaps, ngaps, true) : typical;
    for (int i = 0; i < ngaps; i++)
        gaps[i] = fabs(gaps[i] - scale->center);
    double mad = ngaps ? median(gaps, ngaps, true) : typical;
    scale->spread = MAXI(mad, typical * 0.25);
    for (int i = 0; i < n; i++)
        if (lines[i].vertical == vertical) {
            RECT a = lines[i].frame;
            int k = 1, narrower = 0, equal = 0;
            double side_y[2] = {1e100, 1e100}, side_gap[2] = {scale->center, scale->center};
            values[0] = a.left;
            gaps[0] = a.right;
            for (int j = 0; j < n; j++)
                if (i != j && lines[j].vertical == vertical) {
                    RECT b = lines[j].frame;
                    double dy = cy(b) - cy(a), h = (height(a) + height(b)) * 0.5, g = gap(a, b);
                    if (overlap_x(a, b) < 0.15 * MINI(width(a), width(b)) || fabs(dy) > 7 * h) continue;
                    values[k] = b.left;
                    gaps[k++] = b.right;
                    narrower += width(b) < width(a);
                    equal += width(b) == width(a);
                    lines[i].neighbors += g <= 1.75 * h && fabs(g - scale->center) <= 2.5 * scale->spread;
                    int side = dy > 0;
                    if (dy != 0 && fabs(dy) < side_y[side]) {
                        side_y[side] = fabs(dy);
                        side_gap[side] = g;
                    }
                }
            lines[i].rank = k > 1 ? (narrower + 0.5 * equal) / (k - 1) : 0.5;
            lines[i].left_indent = (a.left - median(values, k, true)) / height(a);
            lines[i].right_indent = (a.right - median(gaps, k, true)) / height(a);
            lines[i].asymmetry = (side_gap[1] - side_gap[0]) / height(a);
        }
}

typedef struct {
    double metric;
    int line;
} Neighbor;
static void nominate(Neighbor *best, int cap, double metric, int line)
{
    for (int i = 0; i < cap; i++)
        if (best[i].line < 0 || metric < best[i].metric) {
            memmove(best + i + 1, best + i, (cap - i - 1) * sizeof *best);
            best[i] = (Neighbor){metric, line};
            break;
        }
}

/* Stable top-k nominations in six spatial neighborhoods. */
static int candidates(Line *lines, int n, uint8_t *pairs)
{
    int count = 0;
    for (int i = 0; i < n; i++) {
        Neighbor best[23];
        for (int k = 0; k < 23; k++)
            best[k].line = -1;
        RECT a = lines[i].frame;
        for (int j = 0; j < n; j++)
            if (i != j && lines[i].vertical == lines[j].vertical) {
                RECT b = lines[j].frame;
                double dx = cx(b) - cx(a), dy = cy(b) - cy(a), h = (height(a) + height(b)) * 0.5;
                double ox = overlap_x(a, b), oy = overlap_y(a, b);
                double align = MINI(fabs((double)b.left - a.left), fabs((double)b.right - a.right));
                if (fabs(dy) < 15 * h || fabs(dx) < 15 * h) {
                    double d = MAXI(-ox, 0) + 0.18 * fabs(dx);
                    nominate(best, 6, sqrt(d * d + dy * dy), j);
                    nominate(best + 6, 5, sqrt(dx * dx + dy * dy), j);
                }
                if ((ox > 0.16 * MINI(width(a), width(b)) || align < 0.9 * h) && fabs(dy) > 0.35 * h)
                    nominate(best + (dy < 0 ? 11 : 15), 4, (fabs(dy) + 0.25 * align) / h, j);
                if (oy > 0.5 * MINI(height(a), height(b)) && fabs(dy) < 0.75 * h && dx != 0)
                    nominate(best + (dx < 0 ? 19 : 21), 2, (fabs(ox) + fabs(dy)) / h, j);
            }
        for (int k = 0; k < 23; k++)
            if (best[k].line >= 0) {
                int j = best[k].line;
                RECT b = lines[j].frame;
                bool first = cy(a) < cy(b) || (cy(a) == cy(b) && (cx(a) < cx(b) || (cx(a) == cx(b) && i < j)));
                int at = first ? i * n + j : j * n + i;
                if (!pairs[at]) {
                    pairs[at] = 1;
                    count++;
                }
            }
    }
    return count;
}

static double signed_log(double x)
{
    return x < 0 ? -para_log(1 - x) : para_log(1 + x);
}
static void geometry(RECT a, RECT b, float *out)
{
    bool va = height(a) > width(a), vb = height(b) > width(b);
    int la = MAXI(width(a), height(a)), lb = MAXI(width(b), height(b));
    int ta = MINI(width(a), height(a)), tb = MINI(width(b), height(b));
    if (va) {
        a = transpose(a);
        b = transpose(b);
    }
    double scale = sqrt((double)ta * tb), ox = overlap_x(a, b), oy = overlap_y(a, b);
    out[0] = signed_log((cx(b) - cx(a)) / scale);
    out[1] = signed_log((va ? -1 : 1) * (cy(b) - cy(a)) / scale);
    out[2] = signed_log(-ox / scale);
    out[3] = signed_log(-oy / scale);
    out[4] = MAXI(0, ox) / MINI(width(a), width(b));
    out[5] = MAXI(0, oy) / MINI(height(a), height(b));
    out[6] = signed_log((b.left - a.left) / scale);
    out[7] = signed_log((b.right - a.right) / scale);
    out[8] = para_log((double)lb / la);
    out[9] = para_log((double)tb / ta);
    out[10] = va == vb ? 1 : -1;
    out[11] = 0;
}

static void pair_inputs(const Line *lines, int i, int j, const Scale *scale, float *geom, float *style,
                        float *layout)
{
    const Line *a = &lines[i], *b = &lines[j];
    geometry(a->rc, b->rc, geom);
    geometry(b->rc, a->rc, geom + 12);
    for (int k = 0; k < 3; k++)
        style[3 + k] = MINI(a->style[7 + k], b->style[7 + k]);
    for (int k = 0; k < 2; k++) {
        double sum = 0;
        for (int t = 3 * k; t < 3 * k + 3; t++) {
            double d = a->style[t] - b->style[t];
            sum += d * d;
        }
        style[k] = style[3 + k] > 0 ? sqrt(sum / 5) : 0;
    }
    style[2] = style[5] > 0 ? fabs(para_log(MAXI(a->style[6], 1e-6) / MAXI(b->style[6], 1e-6))) : 0;
    layout[0] = para_log(1 + fabs(gap(a->frame, b->frame) - scale->center) / scale->spread);
    layout[1] = a->nearest == j && b->nearest == i;
    layout[2] = para_log(1 + fabs(a->left_indent - b->left_indent));
    layout[3] = para_log(1 + fabs(a->right_indent - b->right_indent));
    layout[4] = fabs(a->rank - b->rank);
    layout[5] = (double)MINI(a->neighbors, b->neighbors) / MAXI(1, MAXI(a->neighbors, b->neighbors));
    layout[6] = para_log(1 + fabs(a->asymmetry - b->asymmetry));
}

static void order_edges(Edge *edges, Edge *tmp, int count)
{
    for (int step = 1; step < count; step *= 2) {
        for (int first = 0; first < count; first += 2 * step) {
            int mid = MINI(first + step, count), end = MINI(mid + step, count), a = first, b = mid;
            for (int i = first; i < end; i++) {
                if (b == end || (a < mid && edges[a].priority >= edges[b].priority))
                    tmp[i] = edges[a++];
                else
                    tmp[i] = edges[b++];
            }
        }
        memcpy(edges, tmp, count * sizeof *edges);
    }
}

static void partition(int n, int e, const int64_t *pairs, const float *logits, uint8_t *excluded, Edge *edges,
                      Edge *tmp, int *ids)
{
    int count = 0;
    for (int i = 0; i < e; i++) {
        float s = logits[i];
        if (s >= 1.625f || s <= -0.5f)
            edges[count++] =
                (Edge){(int)pairs[i], (int)pairs[e + i], s >= 1.625f ? s - 1.625f : (-0.5f - s) - 0.65f, s <= -0.5f};
    }
    order_edges(edges, tmp, count);
    memset(excluded, 0, (size_t)n * n);
    for (int i = 0; i < n; i++)
        ids[i] = i;
    for (int i = 0; i < count; i++) {
        int a = ids[edges[i].a], b = ids[edges[i].b];
        if (a == b) continue;
        if (edges[i].veto) {
            excluded[a * n + b] = excluded[b * n + a] = 1;
            continue;
        }
        if (excluded[a * n + b]) continue;
        for (int j = 0; j < n; j++) {
            if (ids[j] == a) ids[j] = b;
            if (excluded[a * n + j]) excluded[b * n + j] = excluded[j * n + b] = 1;
        }
    }
    int dense[PARA_MAX_LINES], next = 0;
    for (int i = 0; i < n; i++)
        dense[i] = -1;
    for (int i = 0; i < n; i++) {
        if (dense[ids[i]] < 0) dense[ids[i]] = next++;
        ids[i] = dense[ids[i]];
    }
}

bool para_open(ParaWork *w, const OcrOut *ocr)
{
    memset(w, 0, sizeof *w);
    int n = ocr->n;
    if (n < 1 || n > PARA_MAX_LINES)
        return false;
    w->n = n;
    w->line = mem_alloc((size_t)n * sizeof *w->line);
    w->pair = mem_alloc((size_t)n * n);
    if (!w->line || !w->pair) {
        para_close(w);
        return false;
    }
    for (int i = 0; i < n; i++)
        w->line[i].rc = ocr->line[i].rc;
    directions(w->line, n);
    w->e = candidates(w->line, n, w->pair);
    return true;
}

static void line_inputs(const Line *l, const Scale *scale, float *node)
{
    double length = MAXI(width(l->rc), height(l->rc));
    node[0] = para_log(1 + length / scale->thickness);
    node[1] = MINI(width(l->rc), height(l->rc)) / length;
    node[2] = l->style[2];
}

bool para_inputs(ParaWork *w, const Img *image, bool (*stopped)(void *), void *arg)
{
    size_t n = w->n, e = w->e;
    Line *lines = w->line;
    w->node = mem_alloc((n * 3 + e * (24 + 6 + 7 + 1)) * sizeof(float));
    w->index = mem_alloc(2 * e * sizeof *w->index);
    w->edge = mem_alloc(2 * e * sizeof *w->edge);
    double *scratch = mem_alloc(n * 3 * sizeof *scratch);
    StrokeWork *stroke = mem_alloc(sizeof *stroke);
    bool ok = w->node && w->index && w->edge && scratch && stroke;
    if (ok) {
        w->geometry = w->node + 3 * n, w->style = w->geometry + 24 * e;
        w->layout = w->style + 6 * e, w->logits = w->layout + 7 * e;
        Scale scales[2] = {{0}};
        for (int v = 0; v < 2; v++)
            neighborhood(lines, w->n, v, &scales[v], scratch);
        for (int i = 0; i < w->n && ok; i++) {
            ok = !stopped || !stopped(arg);
            if (!ok)
                break;
            para_appearance(image, lines[i].rc, stroke, lines[i].style);
            line_inputs(&lines[i], &scales[lines[i].vertical], w->node + 3 * i);
        }
        int k = 0;
        for (int v = 0; v < 2 && ok; v++)
            for (int i = 0; i < w->n; i++)
                for (int j = 0; j < w->n && lines[i].vertical == v; j++)
                    if (w->pair[i * w->n + j]) {
                        w->index[k] = i;
                        w->index[e + k] = j;
                        pair_inputs(lines, i, j, &scales[v], w->geometry + 24 * k, w->style + 6 * k, w->layout + 7 * k);
                        k++;
                    }
    }
    mem_free(stroke);
    mem_free(scratch);
    return ok;
}

void para_ids(ParaWork *w, int *ids)
{
    if (w->e)
        partition(w->n, w->e, w->index, w->logits, w->pair, w->edge, w->edge + w->e, ids);
    else
        for (int i = 0; i < w->n; i++)
            ids[i] = i;
}

void para_close(ParaWork *w)
{
    mem_free(w->edge);
    mem_free(w->index);
    mem_free(w->node);
    mem_free(w->pair);
    mem_free(w->line);
    memset(w, 0, sizeof *w);
}
