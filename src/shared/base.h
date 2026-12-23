/* Bottom layer of the code Windows and macOS share: types, geometry, strings, pixels.
 * Nothing under src/shared may include a system UI header or anything outside src/shared, and what
 * is inside is included by relative path: the Swift package has no include path to offer.
 * Text is UTF-16 on every platform: write u"..." and u16_*, never L"..." or wcs*. */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

/* MICA_PORTABLE builds the shared code on Windows the way another system sees it. */
#if defined(_WIN32) && !defined(MICA_PORTABLE)
#define MICA_WIN 1
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef COBJMACROS
#define COBJMACROS
#endif
#include <windows.h>
#else
#define MICA_WIN 0
typedef __CHAR16_TYPE__ WCHAR; /* wchar_t has 32 bits on macOS */
typedef int32_t LONG;
typedef struct {
    LONG x, y;
} POINT;
typedef struct {
    LONG left, top, right, bottom; /* half-open: right and bottom are outside */
} RECT;
#endif

#define MINI(a, b) ((a) < (b) ? (a) : (b))
#define MAXI(a, b) ((a) > (b) ? (a) : (b))
#define CLAMPI(v, lo, hi) ((v) < (lo) ? (lo) : (v) > (hi) ? (hi) : (v))
#define COUNTOF(a) ((int)(sizeof(a) / sizeof((a)[0])))

/* At the top of a file whose loops touch every pixel: Windows builds the rest for size. */
#if defined(__GNUC__) && !defined(__clang__)
#define HOT_FILE _Pragma("GCC optimize(\"O2\")")
#else
#define HOT_FILE
#endif

/* The same pixels on every processor: no fused multiply-add, which rounds once instead of twice.
 * It holds for the whole file that includes this. */
#ifdef __clang__
#pragma STDC FP_CONTRACT OFF
#endif

/* ---- memory and time: core/util.c on Windows, shared/platform_posix.c elsewhere ---- */
void *mem_alloc(size_t n);         /* zero-filled, NULL on failure */
void *mem_grow(void *p, size_t n); /* realloc, new tail zero-filled */
void mem_free(void *p);
double now_ms(void);

/* A flag another thread sets to stop work early; NULL: never. */
static inline bool flag_set(const volatile LONG *flag)
{
    return flag && __atomic_load_n(flag, __ATOMIC_ACQUIRE) != 0;
}

/* ---- geometry (base.c) ---- */
static inline bool rect_empty(const RECT *r) { return r->right <= r->left || r->bottom <= r->top; }
static inline bool rect_eq(const RECT *a, const RECT *b)
{
    return a->left == b->left && a->top == b->top && a->right == b->right && a->bottom == b->bottom;
}
static inline bool rect_has(const RECT *r, int x, int y)
{
    return x >= r->left && x < r->right && y >= r->top && y < r->bottom;
}
RECT rect_isect(RECT a, RECT b);
RECT rect_union(RECT a, RECT b);      /* empty inputs are ignored */
RECT rect_inflate(RECT r, int d);
RECT rect_corners(POINT a, POINT b);  /* two inclusive corner pixels -> half-open rect */

/* ---- UTF-16 text (base.c) ---- */
#if MICA_WIN
#define u16_len wcslen
#define u16_chr wcschr
#define u16_ncmp wcsncmp
#define u16_str wcsstr
#else
size_t u16_len(const WCHAR *s);
WCHAR *u16_chr(const WCHAR *s, WCHAR c);
int u16_ncmp(const WCHAR *a, const WCHAR *b, size_t n);
WCHAR *u16_str(const WCHAR *s, const WCHAR *find);
#endif
int u16_cmp(const WCHAR *a, const WCHAR *b);
WCHAR *u16_dup(const WCHAR *s, int n);                     /* n < 0: up to the 0; mem_free it */
void u16_copy(WCHAR *to, const WCHAR *from, int cap);      /* cut to fit, always ended with a 0 */
bool u16_ascii_ieq(const WCHAR *a, const WCHAR *b, int n); /* the first n equal, A-Z as a-z */
bool u16_name_is(const WCHAR *s, const WCHAR *name);       /* the whole text equal, A-Z as a-z */

/* Strict UTF-8 as UTF-16; out has room for n units. The number of units, -1 when it is not UTF-8. */
int u16_from_utf8(const uint8_t *s, int n, WCHAR *out);

static inline bool u16_is_high(WCHAR c) { return c >= 0xD800 && c < 0xDC00; }
static inline bool u16_is_low(WCHAR c) { return c >= 0xDC00 && c < 0xE000; }

/* Growable UTF-16 string. */
typedef struct {
    WCHAR *p;
    int n, cap;
} Str;
void str_add(Str *s, const WCHAR *t);
void str_addn(Str *s, const WCHAR *t, int n);
void str_add_int(Str *s, int v);
void str_add_json(Str *s, const WCHAR *t); /* quoted JSON string, non-ASCII as \uXXXX */
void str_free(Str *s);

/* ---- Img: top-down 32bpp 0xAARRGGBB picture, stride == w ----
 * On Windows a DIB section selected into its own memory DC, so that GDI can draw on it. */
typedef struct {
#if MICA_WIN
    HBITMAP bmp;
    HDC dc;
    HGDIOBJ old;
#endif
    uint32_t *px;
    int w, h;
#if !MICA_WIN
    void *owner; /* for the platform's img_create */
#endif
} Img;
bool img_create(Img *im, int w, int h); /* zero-filled */
void img_destroy(Img *im);

/* Call before touching the pixels of a picture the system may still be drawing on. */
#if MICA_WIN
#define img_sync() ((void)GdiFlush())
#else
#define img_sync() ((void)0)
#endif
