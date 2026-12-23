/* Local OCR geometry and selections. No window or clipboard state here. */
#include "pin/pin_text.h"
#include <math.h>

_Static_assert(sizeof(PinOcrLine) == 64 && sizeof(PinOcrWire) == 16, "pin OCR wire layout");

enum { SEP_NONE, SEP_SPACE, SEP_CRLF };
typedef struct {
    PinOcrLine box;
    int sep;
    float *cut; /* gaps in 0..65535, a cluster's interior repeats its leading gap */
} TextLine;

struct PinText {
    int n;
    WCHAR *chars;
    float *cuts;
    PinPos anchor, first, last;
    RECT bounds;
    int nquads;
    POINT (*quads)[4];
    TextLine lines[];
};

static size_t wire_size(int lines, int chars)
{
    if (lines < 1 || lines > PIN_OCR_MAX_LINES || chars < 1 || chars > PIN_OCR_MAX_CHARS) return 0;
    return sizeof(PinOcrWire) + lines * sizeof(PinOcrLine) + chars * (sizeof(WCHAR) + sizeof(uint16_t));
}

PinOcrWire *pin_text_pack(int id, const OcrOut *out, DWORD *size)
{
    size_t bytes = wire_size(out->n, out->chars.n);
    if (!bytes || bytes > PIN_OCR_WIRE_LIMIT || out->centers.n != out->chars.n) return NULL;
    PinOcrWire *w = mem_alloc(bytes);
    if (!w) return NULL;
    w->pin_id = id;
    w->nlines = out->n;
    w->nchars = out->chars.n;
    w->flags = out->system ? PIN_OCR_SYSTEM : 0;
    WCHAR *chars = (WCHAR *)(w->lines + w->nlines);
    /* Pack in reading order even though ocr_arrange only reorders the line records. */
    int at = 0;
    for (int i = 0; i < out->n; i++) {
        const OcrLine *s = &out->line[i];
        PinOcrLine *d = &w->lines[i];
        d->rc = s->rc;
        memcpy(d->quad, s->quad, sizeof d->quad);
        d->row = s->row;
        d->direction = s->direction;
        d->text = at;
        d->len = s->len;
        memcpy(chars + at, out->chars.p + s->text, s->len * sizeof(WCHAR));
        memcpy(chars + w->nchars + at, out->centers.p + s->text, s->len * sizeof(WCHAR));
        at += s->len;
    }
    *size = (DWORD)bytes;
    return w;
}

static bool valid_wire(const PinOcrWire *w, size_t size)
{
    if (!w || size < sizeof *w || size > PIN_OCR_WIRE_LIMIT || w->pin_id <= 0 ||
        size != wire_size(w->nlines, w->nchars) || (w->flags & ~PIN_OCR_SYSTEM)) return false;
    int at = 0;
    const WCHAR *s = (const WCHAR *)(w->lines + w->nlines);
    for (int i = 0; i < w->nlines; i++) {
        const PinOcrLine *l = &w->lines[i];
        if (l->text != at || l->len <= 0 || l->len > w->nchars - at ||
            (unsigned)l->direction > OCR_VERTICAL || rect_empty(&l->rc) ||
            l->rc.left < 0 || l->rc.top < 0 || l->rc.right > (1 << 26) || l->rc.bottom > (1 << 26)) return false;
        const POINT *q = l->quad;
        for (int k = 0; k < 4; k++)
            if (q[k].x < l->rc.left || q[k].x > l->rc.right ||
                q[k].y < l->rc.top || q[k].y > l->rc.bottom) return false;
        if ((int64_t)(q[1].x-q[0].x)*(q[3].y-q[0].y) == (int64_t)(q[1].y-q[0].y)*(q[3].x-q[0].x)) return false;
        int end = at + l->len;
        while (at < end) {
            WCHAR c = s[at++];
            if (!c || IS_LOW_SURROGATE(c)) return false;
            if (IS_HIGH_SURROGATE(c)) {
                if (at == end || !IS_LOW_SURROGATE(s[at])) return false;
                at++;
            }
        }
    }
    return at == w->nchars;
}

/* The median of positive center advances. Searching the 16-bit value range
 * bounds the work even on a long, nearly sorted terminal line. */
static int median_step(const float *x, int n)
{
    int count = 0;
    for (int i = 1; i < n; i++) count += x[i] > x[i-1];
    if (!count) return 0;
    int lo = 1, hi = 65535;
    while (lo < hi) {
        int mid = (lo + hi) / 2, below = 0;
        for (int i = 1; i < n; i++) {
            float step = x[i] - x[i-1];
            below += step > 0 && step <= mid;
        }
        if (below * 2 >= count) hi = mid;
        else lo = mid + 1;
    }
    return lo;
}

static void make_cuts(TextLine *l, const WCHAR *s, const WORD *type, const uint16_t *centers)
{
    float *x = l->cut;
    int n = l->box.len;
    for (int i = 0; i < n;) {
        int j = i + 1;
        while (j < n && (IS_LOW_SURROGATE(s[j]) || (type[j] & (C3_NONSPACING | C3_DIACRITIC)))) j++;
        float center = (centers[i] + centers[j-1]) * .5f;
        if (i && center < x[i-1]) center = x[i-1];
        while (i < j) x[i++] = center;
    }
    float half = median_step(x, n) * .5f;
    x[n] = half ? MINI(65535.f, x[n-1] + half) : 65535.f;
    /* Walk backwards so the two centers are still available at each gap. */
    for (int i = n - 1; i > 0; i--) x[i] = (x[i-1] + x[i]) * .5f;
    x[0] = half ? MAXI(0.f, x[0] - half) : 0;
    for (int i = 1; i < n; i++)
        if (IS_LOW_SURROGATE(s[i]) || (type[i] & (C3_NONSPACING | C3_DIACRITIC))) x[i] = x[i-1];
}

/* Input already has OCR row order. Stable X partitions preserve it within each
 * column. A wide heading or footer can mask every gutter in the projection. */
static void columns(TextLine *lines, int n, TextLine *tmp, int *idx, int depth)
{
    if (n < 2 || depth >= 16) return;
    int64_t height = 0;
    for (int i = 0; i < n; i++) {
        RECT r = lines[i].box.rc;
        height += r.bottom - r.top;
        int j = i;
        while (j && lines[idx[j-1]].box.rc.left > r.left) {
            idx[j] = idx[j-1];
            j--;
        }
        idx[j] = i;
    }
    int left = lines[idx[0]].box.rc.left, right = left;
    int gap = (int)(height * 3 / (2 * n)), split = 0;
    for (int i = 0; i < n; i++) {
        RECT r = lines[idx[i]].box.rc;
        if (r.left - right > gap) {
            gap = r.left - right;
            split = i;
        }
        right = MAXI(right, r.right);
    }
    if (split) {
        /* Disjoint vertical ranges (e.g. a right-aligned heading above
         * a left-aligned paragraph) do not establish separate columns. */
        RECT first = {0}, second = {0};
        for (int i = 0; i < n; i++) {
            RECT *span = i < split ? &first : &second;
            *span = rect_union(*span, lines[idx[i]].box.rc);
        }
        if (first.bottom <= second.top || second.bottom <= first.top) return;
        int x = lines[idx[split]].box.rc.left, a = 0, b = split;
        for (int i = 0; i < n; i++) {
            int dst = lines[i].box.rc.left < x ? a++ : b++;
            tmp[dst] = lines[i];
        }
        memcpy(lines, tmp, n * sizeof *lines);
        columns(lines, split, tmp, idx, depth + 1);
        columns(lines + split, n - split, tmp, idx, depth + 1);
    } else {
        int start = 0;
        for (int i = 0; i < n; i++) {
            RECT r = lines[i].box.rc;
            if ((r.right - r.left) * 5 < (right - left) * 3) continue;
            columns(lines + start, i - start, tmp, idx, depth + 1);
            start = i + 1;
        }
        if (start) columns(lines + start, n - start, tmp, idx, depth + 1);
    }
}

static int separator(const PinOcrLine *a, const PinOcrLine *b, const WCHAR *s)
{
    RECT r = a->rc, t = b->rc;
    int h = MINI(r.bottom - r.top, t.bottom - t.top);
    int overlap = MINI(r.bottom, t.bottom) - MAXI(r.top, t.top);
    if (a->direction || b->direction || overlap * 2 < h || t.left < r.left ||
        (t.left - r.right) * 2 > 3 * h) return SEP_CRLF;
    WCHAR last = s[a->text + a->len - 1], first = s[b->text];
    return last == ' ' || first == ' ' || (ocr_cjk_letter(last) && ocr_cjk_letter(first)) ? SEP_NONE : SEP_SPACE;
}

void pin_text_free(PinText *t)
{
    if (!t) return;
    mem_free(t->chars);
    mem_free(t->cuts);
    mem_free(t->quads);
    mem_free(t);
}

PinText *pin_text_from_wire(const void *data, size_t size)
{
    const PinOcrWire *w = data;
    if (!valid_wire(w, size)) return NULL;
    int n = w->nlines, len = w->nchars;
    PinText *t = mem_alloc(sizeof *t + n * sizeof(TextLine));
    if (!t) return NULL;
    t->n = n;
    t->chars = wcs_dup((const WCHAR *)(w->lines + n), len);
    t->cuts = mem_alloc((len + n) * sizeof *t->cuts);
    t->quads = mem_alloc(n * sizeof *t->quads);
    WORD *type = mem_alloc(len * sizeof *type);
    TextLine *tmp = mem_alloc(n * (sizeof *tmp + sizeof(int)));
    if (!t->chars || !t->cuts || !t->quads || !type || !tmp ||
        !GetStringTypeW(CT_CTYPE3, t->chars, len, type)) {
        mem_free(type);
        mem_free(tmp);
        pin_text_free(t);
        return NULL;
    }
    const uint16_t *centers = (const uint16_t *)(w->lines + n) + len;
    for (int i = 0; i < n; i++) {
        TextLine *l = &t->lines[i];
        l->box = w->lines[i];
        int off = l->box.text;
        l->cut = t->cuts + off + i;
        make_cuts(l, t->chars + off, type + off, centers + off);
    }
    mem_free(type);
    for (int i = 0; i < n;) {
        int j = i;
        while (j < n && t->lines[j].box.direction == OCR_HORIZONTAL) j++;
        columns(t->lines + i, j - i, tmp, (int *)(tmp + n), 0);
        i = j + 1;
    }
    mem_free(tmp);
    for (int i = 0; i + 1 < n; i++)
        t->lines[i].sep = separator(&t->lines[i].box, &t->lines[i+1].box, t->chars);
    return t;
}

/* Invert the local reading and normal axes. Compare distances in image
 * pixels, not fractions of lines of potentially very different lengths. */
static int locate_line_pad(const PinText *t, float x, float y, float pad_x, float pad_y, bool snap, float *along)
{
    int found = -1;
    float best = 0;
    bool in_strip = false, in_pad = false;
    bool allow_pad = pad_x > 0.f || pad_y > 0.f;
    for (int i = 0; i < t->n; i++) {
        const TextLine *l = &t->lines[i];
        const POINT *q = l->box.quad;
        float ax = q[1].x-q[0].x, ay = q[1].y-q[0].y, bx = q[3].x-q[0].x, by = q[3].y-q[0].y;
        float dx = x-q[0].x, dy = y-q[0].y, det = ax*by - ay*bx;
        float u = (dx*by - dy*bx) / det * 65535.f, v = (ax*dy - ay*dx) / det;
        float a = l->cut[0], b = l->cut[l->box.len];
        bool strip = v >= 0 && v <= 1;
        bool inside = u >= a && u <= b && strip;
        float du = (u - CLAMPI(u, a, b)) / 65535.f;
        float dv = v - CLAMPI(v, 0.f, 1.f);
        /* Prefer the row under the pointer even far beyond its ends.
         * In a gutter, distance along that row decides between columns. */
        float la2 = ax*ax + ay*ay, lb2 = bx*bx + by*by;
        float dist = du*du*la2 + dv*dv*lb2;
        bool padded = false;
        if (!inside && allow_pad) {
            float py = MINI(pad_y, __builtin_sqrtf(lb2) * 0.4f);
            padded = du*du*la2 <= pad_x*pad_x && dv*dv*lb2 <= py*py;
        }
        if (!inside && !padded && !snap) continue;
        bool take = inside || found < 0;
        if (!take) {
            if (padded != in_pad) take = padded;
            else if (strip != in_strip) take = strip;
            else take = dist < best;
        }
        if (take) {
            in_pad = padded;
            in_strip = strip;
            found = i;
            best = dist;
            *along = u;
            if (inside) break;
        }
    }
    return found;
}

static int locate_line(const PinText *t, float x, float y, bool snap, float *along)
{
    return locate_line_pad(t, x, y, 0.f, 0.f, snap, along);
}

bool pin_text_hit(const PinText *t, float x, float y)
{
    float u;
    return locate_line(t, x, y, false, &u) >= 0;
}

static int previous(const TextLine *l, int ch)
{
    --ch;
    while (ch && l->cut[ch] == l->cut[ch-1]) ch--;
    return ch;
}

static int next_gap(const TextLine *l, int ch)
{
    int j = ch + 1;
    while (j < l->box.len && l->cut[j] == l->cut[ch]) j++;
    return j;
}

static int glyph_at(const TextLine *l, float u)
{
    int lo = 0, hi = l->box.len;
    while (lo + 1 < hi) {
        int mid = (lo + hi) / 2;
        if (u < l->cut[mid]) hi = mid;
        else lo = mid;
    }
    return previous(l, lo + 1);
}

bool pin_text_locate_pad(const PinText *t, float x, float y, float pad_x, float pad_y, bool snap, PinPos *pos)
{
    float u;
    int i = locate_line_pad(t, x, y, pad_x, pad_y, snap, &u);
    if (i < 0) return false;
    const TextLine *l = &t->lines[i];
    int a = glyph_at(l, u), b = next_gap(l, a);
    *pos = (PinPos){i, 2*u < l->cut[a] + l->cut[b] ? a : b};
    return true;
}

bool pin_text_locate(const PinText *t, float x, float y, bool snap, PinPos *pos)
{
    return pin_text_locate_pad(t, x, y, 0.f, 0.f, snap, pos);
}

static bool word_char(WCHAR c)
{
    return c == '_' || (!ocr_cjk_letter(c) && IsCharAlphaNumericW(c));
}

bool pin_text_word_range(const PinText *t, float x, float y, PinPos *start, PinPos *end)
{
    float u;
    int i = locate_line(t, x, y, false, &u);
    if (i < 0) return false;
    const TextLine *l = &t->lines[i];
    const WCHAR *s = t->chars + l->box.text;
    int a = glyph_at(l, u), b = next_gap(l, a);
    WORD type;
    if (GetStringTypeW(CT_CTYPE1, s + a, 1, &type) && (type & C1_SPACE)) return false;
    if (word_char(s[a])) {
        while (a && word_char(s[previous(l, a)])) a = previous(l, a);
        while (b < l->box.len && word_char(s[b])) b = next_gap(l, b);
    }
    *start = (PinPos){i, a};
    *end = (PinPos){i, b};
    return true;
}

static POINT between(POINT a, POINT b, float u)
{
    return (POINT){lroundf(a.x + (b.x - a.x) * u), lroundf(a.y + (b.y - a.y) * u)};
}

void pin_text_select(PinText *t, PinPos anchor, PinPos focus)
{
    t->anchor = anchor;
    bool forward = anchor.line < focus.line || (anchor.line == focus.line && anchor.ch <= focus.ch);
    PinPos a = forward ? anchor : focus, b = forward ? focus : anchor;
    if (a.line < b.line && a.ch == t->lines[a.line].box.len) a = (PinPos){a.line + 1, 0};
    if (a.line < b.line && !b.ch) {
        b.line--;
        b.ch = t->lines[b.line].box.len;
    }
    t->first = a;
    t->last = b;
    t->bounds = (RECT){0};
    t->nquads = 0;
    for (int i = a.line; i <= b.line; i++) {
        const TextLine *l = &t->lines[i];
        int from = i == a.line ? a.ch : 0, to = i == b.line ? b.ch : l->box.len;
        if (from == to) continue;
        const POINT *q = l->box.quad;
        float u = l->cut[from] / 65535.f, v = l->cut[to] / 65535.f;
        POINT *p = t->quads[t->nquads++];
        p[0] = between(q[0], q[1], u);
        p[1] = between(q[0], q[1], v);
        p[2] = between(q[3], q[2], v);
        p[3] = between(q[3], q[2], u);
        RECT r = {p[0].x, p[0].y, p[0].x, p[0].y};
        for (int j = 1; j < 4; j++) {
            r.left = MINI(r.left, p[j].x);
            r.top = MINI(r.top, p[j].y);
            r.right = MAXI(r.right, p[j].x);
            r.bottom = MAXI(r.bottom, p[j].y);
        }
        t->bounds = rect_union(t->bounds, r);
    }
}

void pin_text_extend(PinText *t, PinPos focus)
{
    pin_text_select(t, t->anchor, focus);
}

void pin_text_select_all(PinText *t)
{
    int last = t->n - 1;
    pin_text_select(t, (PinPos){0}, (PinPos){last, t->lines[last].box.len});
}

void pin_text_clear_sel(PinText *t)
{
    t->nquads = 0;
    t->bounds = (RECT){0};
}

bool pin_text_has_sel(const PinText *t) { return t && t->nquads; }
RECT pin_text_sel_bounds(const PinText *t) { return t->bounds; }

int pin_text_sel_quads(const PinText *t, const POINT (**quads)[4])
{
    *quads = t->quads;
    return t->nquads;
}

int pin_text_range_quads(const PinText *t, PinPos anchor, PinPos focus, POINT (*out)[4], int max_quads,
                         float pad_x, float pad_y)
{
    if (!t || t->n <= 0 || !out || max_quads <= 0)
        return 0;
    if (anchor.line < 0 || anchor.line >= t->n || focus.line < 0 || focus.line >= t->n)
        return 0;
    anchor.ch = CLAMPI(anchor.ch, 0, t->lines[anchor.line].box.len);
    focus.ch = CLAMPI(focus.ch, 0, t->lines[focus.line].box.len);
    bool forward = anchor.line < focus.line || (anchor.line == focus.line && anchor.ch <= focus.ch);
    PinPos a = forward ? anchor : focus, b = forward ? focus : anchor;
    if (a.line < b.line && a.ch == t->lines[a.line].box.len)
        a = (PinPos){a.line + 1, 0};
    if (a.line < b.line && !b.ch) {
        b.line--;
        b.ch = t->lines[b.line].box.len;
    }
    if (a.line > b.line || (a.line == b.line && a.ch == b.ch))
        return 0;
    int nq = 0;
    for (int i = a.line; i <= b.line && nq < max_quads; i++) {
        const TextLine *l = &t->lines[i];
        int from = i == a.line ? a.ch : 0, to = i == b.line ? b.ch : l->box.len;
        if (from == to)
            continue;
        const POINT *q = l->box.quad;
        float u = l->cut[from] / 65535.f, v = l->cut[to] / 65535.f;
        POINT *p = out[nq++];
        p[0] = between(q[0], q[1], u);
        p[1] = between(q[0], q[1], v);
        p[2] = between(q[3], q[2], v);
        p[3] = between(q[3], q[2], u);
        if (pad_x != 0.f || pad_y != 0.f) {
            float ax = (float)(q[1].x - q[0].x), ay = (float)(q[1].y - q[0].y);
            float bx = (float)(q[3].x - q[0].x), by = (float)(q[3].y - q[0].y);
            float la = __builtin_sqrtf(ax * ax + ay * ay);
            float lb = __builtin_sqrtf(bx * bx + by * by);
            float ux = la > 0.f ? ax / la : 0.f, uy = la > 0.f ? ay / la : 0.f;
            float vx = lb > 0.f ? bx / lb : 0.f, vy = lb > 0.f ? by / lb : 0.f;
            int px0 = (int)lroundf(ux * pad_x), py0 = (int)lroundf(uy * pad_x);
            int px1 = (int)lroundf(vx * pad_y), py1 = (int)lroundf(vy * pad_y);
            p[0].x += -px0 - px1; p[0].y += -py0 - py1;
            p[1].x +=  px0 - px1; p[1].y +=  py0 - py1;
            p[2].x +=  px0 + px1; p[2].y +=  py0 + py1;
            p[3].x += -px0 + px1; p[3].y += -py0 + py1;
        }
    }
    for (int k = 1; k < nq; k++) {
        POINT *prev = out[k - 1], *cur = out[k];
        bool pa = prev[0].y == prev[1].y && prev[2].y == prev[3].y && prev[0].x == prev[3].x && prev[1].x == prev[2].x;
        bool ca = cur[0].y == cur[1].y && cur[2].y == cur[3].y && cur[0].x == cur[3].x && cur[1].x == cur[2].x;
        if (!pa || !ca)
            continue;
        int pl = MINI(prev[0].x, prev[1].x), pr = MAXI(prev[0].x, prev[1].x);
        int cl = MINI(cur[0].x, cur[1].x), cr = MAXI(cur[0].x, cur[1].x);
        if (pr <= cl || cr <= pl)
            continue;
        int pt = MINI(prev[0].y, prev[2].y), pb = MAXI(prev[0].y, prev[2].y);
        int ct = MINI(cur[0].y, cur[2].y), cb = MAXI(cur[0].y, cur[2].y);
        if (pt < ct && pb > ct && pb < cb) {
            int mid = (pb + ct) / 2;
            if (prev[2].y > prev[0].y) prev[2].y = prev[3].y = mid;
            else prev[0].y = prev[1].y = mid;
            if (cur[2].y > cur[0].y) cur[0].y = cur[1].y = mid;
            else cur[2].y = cur[3].y = mid;
        }
    }
    return nq;
}

bool pin_text_copy_sel(const PinText *t, Str *out)
{
    if (!pin_text_has_sel(t)) return false;
    int expected = out->n;
    for (int i = t->first.line; i <= t->last.line; i++) {
        const TextLine *l = &t->lines[i];
        int from = i == t->first.line ? t->first.ch : 0;
        int to = i == t->last.line ? t->last.ch : l->box.len;
        str_addn(out, t->chars + l->box.text + from, to - from);
        expected += to - from;
        if (i < t->last.line && l->sep) {
            if (l->sep == SEP_SPACE) {
                str_addn(out, L" ", 1);
                expected++;
            } else {
                str_addn(out, L"\r\n", 2);
                expected += 2;
            }
        }
    }
    return out->n == expected;
}
