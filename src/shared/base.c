/* Geometry and UTF-16 strings, the same on every platform. */
#include "base.h"

RECT rect_isect(RECT a, RECT b)
{
    RECT r = {MAXI(a.left, b.left), MAXI(a.top, b.top), MINI(a.right, b.right), MINI(a.bottom, b.bottom)};
    if (rect_empty(&r))
        r.left = r.top = r.right = r.bottom = 0;
    return r;
}

RECT rect_union(RECT a, RECT b)
{
    if (rect_empty(&a))
        return b;
    if (rect_empty(&b))
        return a;
    RECT r = {MINI(a.left, b.left), MINI(a.top, b.top), MAXI(a.right, b.right), MAXI(a.bottom, b.bottom)};
    return r;
}

RECT rect_inflate(RECT r, int d)
{
    if (rect_empty(&r))
        return r;
    RECT o = {r.left - d, r.top - d, r.right + d, r.bottom + d};
    return o;
}

RECT rect_corners(POINT a, POINT b)
{
    RECT r = {MINI(a.x, b.x), MINI(a.y, b.y), MAXI(a.x, b.x) + 1, MAXI(a.y, b.y) + 1};
    return r;
}

/* ---- UTF-16 -------------------------------------------------------------- */

#if !MICA_WIN
size_t u16_len(const WCHAR *s)
{
    size_t n = 0;
    while (s[n])
        n++;
    return n;
}

WCHAR *u16_chr(const WCHAR *s, WCHAR c)
{
    for (;; s++) {
        if (*s == c)
            return (WCHAR *)s;
        if (!*s)
            return NULL;
    }
}

int u16_ncmp(const WCHAR *a, const WCHAR *b, size_t n)
{
    for (; n; n--, a++, b++)
        if (*a != *b || !*a)
            return *a - *b;
    return 0;
}

WCHAR *u16_str(const WCHAR *s, const WCHAR *find)
{
    size_t n = u16_len(find);
    for (;; s++) {
        if (!u16_ncmp(s, find, n))
            return (WCHAR *)s;
        if (!*s)
            return NULL;
    }
}
#endif

int u16_cmp(const WCHAR *a, const WCHAR *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a - *b;
}

WCHAR *u16_dup(const WCHAR *s, int n)
{
    if (n < 0)
        n = (int)u16_len(s);
    WCHAR *d = mem_alloc(((size_t)n + 1) * sizeof(WCHAR));
    if (d)
        memcpy(d, s, (size_t)n * sizeof(WCHAR));
    return d;
}

void u16_copy(WCHAR *to, const WCHAR *from, int cap)
{
    if (cap <= 0)
        return;
    while (--cap && *from)
        *to++ = *from++;
    *to = 0;
}

bool u16_ascii_ieq(const WCHAR *a, const WCHAR *b, int n)
{
    for (int i = 0; i < n; i++) {
        WCHAR x = a[i], y = b[i];
        if (x >= u'A' && x <= u'Z')
            x += 32;
        if (y >= u'A' && y <= u'Z')
            y += 32;
        if (x != y)
            return false;
    }
    return true;
}

bool u16_name_is(const WCHAR *s, const WCHAR *name)
{
    size_t n = u16_len(name);
    return u16_len(s) == n && u16_ascii_ieq(s, name, (int)n);
}

int u16_from_utf8(const uint8_t *s, int n, WCHAR *out)
{
    int k = 0;
    for (int i = 0; i < n;) {
        uint32_t c = s[i++];
        int more = c < 0x80 ? 0 : c >= 0xC2 && c < 0xE0 ? 1 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xF0 && c < 0xF5 ? 3 : -1;
        if (more < 0 || more > n - i)
            return -1;
        c &= more ? 0x3Fu >> more : 0x7Fu;
        for (int j = 0; j < more; j++, i++) {
            if ((s[i] & 0xC0) != 0x80)
                return -1;
            c = c << 6 | (s[i] & 0x3Fu);
        }
        if ((more == 2 && c < 0x800) || (more == 3 && (c < 0x10000 || c > 0x10FFFF)) || (c >= 0xD800 && c < 0xE000))
            return -1; /* longer than needed, or no character */
        if (c >= 0x10000) {
            out[k++] = (WCHAR)(0xD7C0 + (c >> 10));
            c = 0xDC00 | (c & 0x3FF);
        }
        out[k++] = (WCHAR)c;
    }
    return k;
}

/* ---- Str ----------------------------------------------------------------- */

static bool str_reserve(Str *s, int extra)
{
    if (s->n + extra + 1 <= s->cap)
        return true;
    int cap = MAXI(64, s->cap * 2);
    while (cap < s->n + extra + 1)
        cap *= 2;
    WCHAR *p = mem_grow(s->p, (size_t)cap * sizeof(WCHAR));
    if (!p)
        return false;
    s->p = p;
    s->cap = cap;
    return true;
}

void str_addn(Str *s, const WCHAR *t, int n)
{
    if (n <= 0 || !str_reserve(s, n))
        return;
    memcpy(s->p + s->n, t, (size_t)n * sizeof(WCHAR));
    s->n += n;
    s->p[s->n] = 0;
}

void str_add(Str *s, const WCHAR *t)
{
    str_addn(s, t, (int)u16_len(t));
}

void str_add_int(Str *s, int v)
{
    WCHAR b[12];
    int at = COUNTOF(b);
    unsigned u = v < 0 ? 0u - (unsigned)v : (unsigned)v;
    do
        b[--at] = (WCHAR)(u'0' + u % 10);
    while (u /= 10);
    if (v < 0)
        b[--at] = u'-';
    str_addn(s, b + at, COUNTOF(b) - at);
}

void str_add_json(Str *s, const WCHAR *t)
{
    str_add(s, u"\"");
    for (; *t; t++) {
        WCHAR c = *t;
        if (c == u'"' || c == u'\\') {
            WCHAR e[2] = {u'\\', c};
            str_addn(s, e, 2);
        } else if (c == u'\n') {
            str_add(s, u"\\n");
        } else if (c == u'\r') {
            str_add(s, u"\\r");
        } else if (c == u'\t') {
            str_add(s, u"\\t");
        } else if (c < 0x20 || c > 0x7E) {
            static const char hex[] = "0123456789abcdef";
            WCHAR e[6] = {u'\\', u'u', (WCHAR)hex[c >> 12], (WCHAR)hex[c >> 8 & 15], (WCHAR)hex[c >> 4 & 15],
                          (WCHAR)hex[c & 15]};
            str_addn(s, e, 6);
        } else {
            str_addn(s, &c, 1);
        }
    }
    str_add(s, u"\"");
}

void str_free(Str *s)
{
    mem_free(s->p);
    s->p = NULL;
    s->n = s->cap = 0;
}
