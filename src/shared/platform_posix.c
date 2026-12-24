/* macOS' answers to base.h and platform.h: memory, time, compression, pictures and code pages. */
#include "platform.h"
#include <compression.h>
#include <iconv.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <time.h>

/* The size stands in front of every block, for mem_grow; 16 bytes keep the block aligned. */
typedef struct {
    _Alignas(16) size_t n;
} Head;

static void *block(Head *h, size_t n)
{
    if (!h)
        return NULL;
    h->n = n;
    return h + 1;
}

void *mem_alloc(size_t n)
{
    return n > SIZE_MAX - sizeof(Head) ? NULL : block(calloc(1, sizeof(Head) + n), n);
}

void *mem_raw(size_t n)
{
    return n > SIZE_MAX - sizeof(Head) ? NULL : block(malloc(sizeof(Head) + n), n);
}

void *mem_grow(void *p, size_t n)
{
    if (!p)
        return mem_alloc(n);
    if (n > SIZE_MAX - sizeof(Head))
        return NULL;
    Head *h = (Head *)p - 1;
    size_t was = h->n;
    uint8_t *grown = block(realloc(h, sizeof(Head) + n), n);
    if (grown && n > was)
        memset(grown + was, 0, n - was);
    return grown;
}

void mem_free(void *p)
{
    if (p)
        free((Head *)p - 1);
}

/* The system gives a page its memory when it is first written. */
void *mem_reserve(size_t n)
{
    void *p = mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    return p == MAP_FAILED ? NULL : p;
}

bool mem_commit(void *p, size_t n)
{
    (void)n;
    return p != NULL;
}

void mem_release(void *p, size_t n)
{
    if (p)
        munmap(p, n);
}

size_t mem_pack(const void *from, size_t n, void *to, size_t cap)
{
    return compression_encode_buffer(to, cap, from, n, NULL, COMPRESSION_LZFSE);
}

bool mem_unpack(const void *from, size_t used, void *to, size_t n)
{
    return compression_decode_buffer(to, n, from, used, NULL, COMPRESSION_LZFSE) == n;
}

double now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}

bool img_create(Img *im, int w, int h)
{
    memset(im, 0, sizeof *im);
    if (w <= 0 || h <= 0 || (int64_t)w * h > ((int64_t)1 << 28))
        return false;
    im->px = mem_alloc((size_t)w * (size_t)h * 4);
    if (!im->px)
        return false;
    im->w = w;
    im->h = h;
    return true;
}

void img_destroy(Img *im)
{
    mem_free(im->px);
    memset(im, 0, sizeof *im);
}

int text_from_codepage(int codepage, const uint8_t *s, int n, WCHAR *out, int cap)
{
    const char *name = codepage == 932 ? "CP932" : codepage == 936 ? "CP936" : codepage == 949 ? "CP949" : NULL;
    iconv_t cd = name ? iconv_open("UTF-16LE", name) : (iconv_t)-1;
    if (cd == (iconv_t)-1)
        return -1;
    char *in = (char *)s, *to = (char *)out;
    size_t left = (size_t)n, room = (size_t)cap * sizeof(WCHAR);
    bool ok = iconv(cd, &in, &left, &to, &room) != (size_t)-1 && !left;
    iconv_close(cd);
    int got = (int)((WCHAR *)(void *)to - out);
    return ok && got > 0 ? got : -1;
}
