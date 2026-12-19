/* Pure C zero-CRT QR code detector and decoder (L1 image capability). */
#pragma once
#include "core/common.h"

enum {
    QR_MAX_ITEMS = 4,
    QR_PREVIEW_CAP = 96,
};

typedef enum {
    QR_KIND_TEXT = 0,
    QR_KIND_URL,  /* strictly validated http(s):// or allowlisted bare web domain */
    QR_KIND_WIFI, /* WIFI:S:... (display hint only; never mutates system network settings) */
} QrKind;

typedef struct {
    RECT bounds;                   /* bounding box in source pixel coordinates */
    QrKind kind;
    bool is_barcode;               /* false = QR code, true = 1D barcode */
    int payload_len;               /* UTF-16 length excluding NUL */
    WCHAR *payload;                /* decoded UTF-16 string (mem_alloc, freed by qr_result_free) */
    WCHAR preview[QR_PREVIEW_CAP]; /* sanitized single-line preview for UI/menu */
} QrItem;

typedef struct QrResult {
    QrItem *items;
    int count;
} QrResult;

/* Compact 1 byte/px grayscale snapshot prepared on the UI thread before handing off
 * to a worker thread. Owns its buffer; never aliases source Img/Shot pixels. */
typedef struct {
    uint8_t *gray;
    int w, h;         /* snapshot dimensions (may be pre-downsampled for >6M px inputs) */
    int src_w, src_h; /* original source dimensions for coordinate mapping */
} QrGraySnap;

typedef void (*QrBgraRowFn)(void *ctx, int y, uint32_t *row_buf, int w);

bool qr_gray_snap_bgra(const uint32_t *px, int stride, int w, int h, QrGraySnap *out);
bool qr_gray_snap_rows(int w, int h, QrBgraRowFn read_row, void *ctx, QrGraySnap *out);
void qr_gray_snap_free(QrGraySnap *snap);

/* Scans a compact grayscale snapshot (thread-safe, no shared mutable state).
 * cancel: optional pointer to volatile LONG; non-zero aborts early and returns false.
 * max_items: cap on returned items (clamped to 1..QR_MAX_ITEMS). */
bool qr_scan_gray(const QrGraySnap *snap, const volatile LONG *cancel, int max_items, QrResult *out);

/* Convenience wrapper for synchronous callers and unit tests. */
bool qr_scan_bgra(const uint32_t *px, int stride, int w, int h,
                  const volatile LONG *cancel, int max_items, QrResult *out);

void qr_result_free(QrResult *r);

/* Strict URL open allowlist: only http:// or https:// with valid host and no control chars,
 * spaces, quotes, backslashes, Bidi overrides, or authority '@' credentials. */
bool qr_is_safe_web_url(const WCHAR *s);

/* Formats a safe browser-openable URL into out (accepts explicit http(s):// or allowlisted
 * bare web domains by prepending https://). Pass out==NULL && out_cap==0 to validate only. */
bool qr_format_open_url(const WCHAR *raw, WCHAR *out, int out_cap);
