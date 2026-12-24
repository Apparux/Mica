/* The records of past captures: their bytes, there and back. */
#include "history.h"
#include "../platform.h"

HOT_FILE

#define REC_MAGIC 0x5248434Du
#define REC_VERSION 2u
#define META_MAX (64u << 20)

typedef struct {
    uint32_t magic, version, meta, npx;
    uint64_t sum; /* of all that follows */
} HeadFile;
_Static_assert(sizeof(HeadFile) == 24, "the head as it lies in the file");
_Static_assert(sizeof(HistoryScreen) == 20 && sizeof(OvAnno) == 48 && offsetof(OvAnno, pt) == 16 &&
               offsetof(OvAnno, text) == 32 && offsetof(OvAnno, style) == 44, "these are written as they are");

/* ---- bytes ---- */

static bool room(Blob *b, size_t n)
{
    if (b->bad)
        return false;
    if (b->n + n > b->cap) {
        size_t cap = MAXI(b->cap * 2, b->n + n + 256);
        uint8_t *p = mem_grow(b->p, cap);
        if (!p) {
            b->bad = true;
            return false;
        }
        b->p = p;
        b->cap = cap;
    }
    return true;
}

void blob_add(Blob *b, const void *from, size_t n)
{
    if (!n || !room(b, n))
        return;
    memcpy(b->p + b->n, from, n);
    b->n += n;
}

void blob_free(Blob *b)
{
    mem_free(b->p);
    *b = (Blob){0};
}

static bool take(const Blob *b, size_t *at, void *to, size_t n)
{
    if (b->n - *at < n)
        return false;
    memcpy(to, b->p + *at, n);
    *at += n;
    return true;
}

/* ---- what was captured ---- */

void history_add_layout(Blob *b, const int area[4], const HistoryScreen *screen, int n)
{
    blob_add(b, area, 4 * sizeof *area);
    blob_add(b, &n, sizeof n);
    blob_add(b, screen, (size_t)n * sizeof *screen);
}

void history_add_scene(Blob *b, const RECT *sel, int nann)
{
    blob_add(b, sel, sizeof *sel);
    blob_add(b, &nann, sizeof nann);
}

void history_add_anno(Blob *b, const OvAnno *a, const WCHAR *font)
{
    OvAnno plain = *a;
    WCHAR name[HISTORY_FONT] = {0};
    u16_copy(name, font, HISTORY_FONT);
    plain.pt = NULL;
    plain.text = NULL;
    plain.cap = 0;
    blob_add(b, &plain, sizeof plain);
    blob_add(b, name, sizeof name);
    blob_add(b, a->pt, (size_t)a->npt * sizeof *a->pt);
    blob_add(b, a->text, (size_t)a->ntext * sizeof *a->text);
}

bool history_take_scene(const Blob *b, size_t *at, RECT *sel, int *nann)
{
    return take(b, at, sel, sizeof *sel) && take(b, at, nann, sizeof *nann) && *nann >= 0;
}

bool history_take_anno(const Blob *b, size_t *at, OvAnno *a, WCHAR font[HISTORY_FONT], int text_max)
{
    OvAnno got;
    bool ok = take(b, at, &got, sizeof got) && take(b, at, font, HISTORY_FONT * sizeof *font) && got.tool >= T_RECT &&
              got.tool <= T_HIGHLIGHT && got.npt >= 1 && got.npt <= (1 << 20) && got.ntext >= 0 && got.ntext <= text_max;
    *a = (OvAnno){0};
    if (!ok)
        return false;
    font[HISTORY_FONT - 1] = 0;
    got.pt = mem_alloc((size_t)got.npt * sizeof *got.pt);
    got.text = got.ntext ? mem_alloc(((size_t)got.ntext + 1) * sizeof *got.text) : NULL;
    got.cap = got.npt;
    ok = got.pt && take(b, at, got.pt, (size_t)got.npt * sizeof *got.pt) &&
         (!got.ntext || (got.text && take(b, at, got.text, (size_t)got.ntext * sizeof *got.text)));
    if (!ok) {
        mem_free(got.pt);
        mem_free(got.text);
        return false;
    }
    *a = got;
    return true;
}

/* ---- pixels ---- */

/* What a screen packs best as: green, red, blue and alpha apart, each as the difference to the pixel above, red and
 * blue less that of green. Every value is modulo 256, so nothing is lost. */
static void split(const uint32_t *px, int w, int h, uint8_t *to)
{
    size_t n = (size_t)w * (size_t)h;
    for (size_t i = 0; i < n; i++) {
        uint32_t a = px[i], b = i >= (size_t)w ? px[i - (size_t)w] : 0, g = (a >> 8) - (b >> 8);
        to[i] = (uint8_t)g;
        to[n + i] = (uint8_t)((a >> 16) - (b >> 16) - g);
        to[2 * n + i] = (uint8_t)(a - b - g);
        to[3 * n + i] = (uint8_t)((a >> 24) - (b >> 24));
    }
}

static void join(const uint8_t *from, int w, int h, uint32_t *px)
{
    size_t n = (size_t)w * (size_t)h;
    for (size_t i = 0; i < n; i++) {
        uint32_t b = i >= (size_t)w ? px[i - (size_t)w] : 0, g = from[i];
        px[i] = (uint32_t)(uint8_t)(b + from[2 * n + i] + g) | (uint32_t)(uint8_t)((b >> 8) + g) << 8 |
                (uint32_t)(uint8_t)((b >> 16) + from[n + i] + g) << 16 | ((b >> 24) + from[3 * n + i]) << 24;
    }
}

/* ---- the file ---- */

/* Tells a damaged file from a whole one. */
static uint64_t sum_add(uint64_t h, const void *from, size_t n)
{
    const uint8_t *p = from;
    uint64_t w;
    for (; n >= 8; p += 8, n -= 8) {
        memcpy(&w, p, 8);
        h = (h ^ w) * 0x9E3779B97F4A7C15ull;
        h ^= h >> 29;
    }
    w = n;
    memcpy(&w, p, n);
    h = (h ^ w ^ (uint64_t)n << 56) * 0x9E3779B97F4A7C15ull;
    return h ^ h >> 29;
}

/* Bytes of the pixels, 0 when there are more than a record takes. */
static size_t raw_size(int w, int h)
{
    int64_t raw = w > 0 && h > 0 ? (int64_t)w * h * 4 : 0;
    return raw && raw <= (int64_t)1 << 30 ? (size_t)raw : 0;
}

/* Appends one picture: the size it packs to, then that. */
static bool put_picture(Blob *out, const HistoryPx *px, uint64_t *sum)
{
    size_t raw = raw_size(px->w, px->h), cap = raw + raw / 8 + 4096;
    uint8_t *apart = raw ? mem_raw(raw) : NULL;
    uint32_t used = 0;
    if (apart && room(out, sizeof used + cap)) {
        split(px->px, px->w, px->h, apart);
        uint8_t *to = out->p + out->n;
        used = (uint32_t)mem_pack(apart, raw, to + sizeof used, cap);
        memcpy(to, &used, sizeof used);
        *sum = sum_add(sum_add(*sum, to, sizeof used), to + sizeof used, used);
        out->n += sizeof used + used;
    }
    mem_free(apart);
    return used != 0;
}

bool history_pack(const Blob *meta, const HistoryPx *px, int n, Blob *out)
{
    if (meta->bad || meta->n > META_MAX)
        return false;
    size_t at = out->n;
    HeadFile head = {REC_MAGIC, REC_VERSION, (uint32_t)meta->n, (uint32_t)n, sum_add(0, meta->p, meta->n)};
    blob_add(out, &head, sizeof head);
    blob_add(out, meta->p, meta->n);
    for (int i = 0; i < n; i++)
        if (!put_picture(out, &px[i], &head.sum))
            return false;
    if (out->bad)
        return false;
    memcpy(out->p + at, &head, sizeof head);
    return true;
}

/* The pieces, summed up the way they were written, end where the file does. */
static bool whole(const HeadFile *head, const uint8_t *p, size_t size, int n)
{
    uint64_t sum = sum_add(0, p, head->meta);
    p += head->meta;
    size -= head->meta;
    for (int i = 0; i < n; i++) {
        uint32_t used;
        if (size < sizeof used)
            return false;
        memcpy(&used, p, sizeof used);
        size -= sizeof used;
        if (used > size)
            return false;
        sum = sum_add(sum_add(sum, p, sizeof used), p + sizeof used, used);
        p += sizeof used + used;
        size -= used;
    }
    return !size && sum == head->sum;
}

static bool take_pictures(const uint8_t *p, Img *px, int n)
{
    for (int i = 0; i < n; i++) {
        uint32_t used;
        size_t raw = raw_size(px[i].w, px[i].h);
        memcpy(&used, p, sizeof used);
        p += sizeof used;
        uint8_t *apart = raw ? mem_raw(raw) : NULL;
        bool ok = apart && mem_unpack(p, used, apart, raw) && img_create(&px[i], px[i].w, px[i].h);
        if (ok)
            join(apart, px[i].w, px[i].h, px[i].px);
        mem_free(apart);
        if (!ok)
            return false;
        p += used;
    }
    return true;
}

bool history_unpack(const uint8_t *file, size_t size, const void *layout, size_t nlayout, Blob *meta, Img *px, int n)
{
    HeadFile head;
    if (size < sizeof head)
        return false;
    memcpy(&head, file, sizeof head);
    const uint8_t *p = file + sizeof head;
    size -= sizeof head;
    if (head.magic != REC_MAGIC || head.version != REC_VERSION || head.npx != (uint32_t)n || head.meta > META_MAX ||
        head.meta > size || head.meta < nlayout || memcmp(p, layout, nlayout) || !whole(&head, p, size, n))
        return false;
    bool ok = take_pictures(p + head.meta, px, n);
    if (ok) {
        blob_add(meta, p, head.meta);
        ok = !meta->bad;
    }
    if (!ok) {
        blob_free(meta);
        for (int i = 0; i < n; i++)
            img_destroy(&px[i]);
    }
    return ok;
}

/* ---- names ---- */

void history_name(uint64_t id, WCHAR name[HISTORY_NAME])
{
    for (int i = 0; i < 16; i++) {
        int d = (int)(id >> (60 - 4 * i) & 15);
        name[i] = (WCHAR)(d < 10 ? u'0' + d : u'A' + d - 10);
    }
    name[16] = 0;
}

bool history_name_id(const WCHAR *name, uint64_t *id)
{
    uint64_t v = 0;
    for (int i = 0; i < 16; i++) {
        WCHAR c = name[i];
        int d = c >= u'0' && c <= u'9' ? c - u'0' : c >= u'A' && c <= u'F' ? c - u'A' + 10 : -1;
        if (d < 0)
            return false;
        v = v << 4 | (unsigned)d;
    }
    *id = v;
    return true;
}

int history_newest(uint64_t *id, int n, int cap, uint64_t v)
{
    int at = n < cap ? n++ : cap; /* the oldest falls out at the end */
    for (; at > 0 && id[at - 1] < v; at--)
        if (at < cap)
            id[at] = id[at - 1];
    if (at < cap)
        id[at] = v;
    return n;
}
