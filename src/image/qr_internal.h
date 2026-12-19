/* Private declarations shared only by src/image/qr_*.c.
 * Derived from Daniel Beer's quirc (ISC license; see res/qr-license.txt),
 * adapted for zero-CRT C11 with iterative flood-fill, cancel polling, and DoS budgets. */
#pragma once
#include "image/qr.h"
#include <emmintrin.h>

enum {
    QR_MIN_DIM = 21,
    QR_MAX_DIM = 4096,
    QR_FAST_MAX_SIDE = 1280,
    QR_FULL_MAX_PIXELS = 6000000,
    QR_SRC_MAX_DIM = 16384,
    QR_SRC_MAX_PIXELS = 64000000,
    QR_QUIET_PAD = 8,

    QR_MAX_VERSION = 40,
    QR_MAX_GRID_SIZE = 177,
    QR_MAX_BITMAP = 3917, /* (177 * 177 + 7) / 8 */
    QR_MAX_PAYLOAD = 4096,

    QR_PX_WHITE = 0,
    QR_PX_BLACK = 1,
    QR_PX_FIRST_REG = 2,
    QR_MAX_REGIONS = 65534,
    QR_PX_MARK = 65535,

    QR_MAX_CAPSTONES = 64,
    QR_MAX_GRIDS = 16,
    QR_FLOOD_STACK_CAP = 32768,
    QR_MAX_RS_POLY = 64,
};

enum {
    QR_THRESH_OTSU = 0,
    QR_THRESH_OTSU_INV = 1,
    QR_THRESH_ADAPTIVE = 2,
    QR_THRESH_ADAPTIVE_INV = 3,
};

typedef struct {
    int x, y;
} QrPoint;

typedef struct {
    QrPoint seed;
    int count;
    int capstone;
} QrRegion;

typedef struct {
    int ring;
    int stone;
    QrPoint corners[4];
    QrPoint center;
    double c[8];
    int qr_grid;
} QrCapstone;

typedef struct {
    int caps[3];
    QrPoint align;
    int grid_size;
    double c[8];
} QrGridSpec;

typedef struct {
    int y;
    int x0, x1;
} QrSpan;

typedef struct {
    int w, h;
    uint8_t *image;     /* padded grayscale buffer (w * h), owned by caller */
    uint16_t *pixels;   /* thresholded/labeled pixel map (w * h) */
    uint32_t *integral; /* lazy integral image for adaptive threshold ((w+1)*(h+1)) */

    QrRegion *regions;
    int num_regions;
    int cap_regions;

    QrCapstone capstones[QR_MAX_CAPSTONES];
    int num_capstones;

    QrGridSpec grids[QR_MAX_GRIDS];
    int num_grids;

    QrSpan *flood_stack;
    int flood_cap;

    int contrast_transitions;
    const volatile LONG *cancel;
} QrDetectCtx;

typedef struct {
    QrPoint corners[4];
    int size;
    uint8_t cell_bitmap[QR_MAX_BITMAP];
} QrCode;

typedef struct {
    int version;
    int ecc_level;
    int mask;
    int payload_len;
    uint32_t eci;
    bool has_kanji;
    uint8_t payload[QR_MAX_PAYLOAD];
} QrDecoded;

static inline bool qr_cancelled(const volatile LONG *cancel)
{
    return cancel && InterlockedCompareExchange((volatile LONG *)cancel, 0, 0) != 0;
}

static inline int qr_iabs(int x) { return x < 0 ? -x : x; }
static inline double qr_fabs(double x) { return x < 0.0 ? -x : x; }

static inline double qr_sqrt(double x)
{
    if (x <= 0.0)
        return 0.0;
    return _mm_cvtsd_f64(_mm_sqrt_sd(_mm_setzero_pd(), _mm_set_sd(x)));
}

static inline int qr_floor_int(double x)
{
    int i = (int)x;
    return (double)i > x ? i - 1 : i;
}

static inline int qr_round_int(double x)
{
    return x >= 0.0 ? (int)(x + 0.5) : (int)(x - 0.5);
}

/* qr_detect.c */
bool qr_detect_init(QrDetectCtx *ctx, int w, int h, const volatile LONG *cancel);
void qr_detect_free(QrDetectCtx *ctx);
void qr_detect_run(QrDetectCtx *ctx, uint8_t *gray_buf, int thresh_mode);
bool qr_detect_extract(const QrDetectCtx *ctx, int grid_idx, int override_size, QrCode *out);

/* qr_decode.c */
bool qr_decode_code(const QrCode *code, QrDecoded *out);

/* qr_scan.c (ISO/IEC 18004 version database and result helper shared across qr/barcode) */
int qr_version_total_codewords(int version);
int qr_version_align_coords(int version, int out[7]);
bool qr_version_rs_params(int version, int ecc_level, int *ec_per_block, int *num_blocks);
void qr_add_or_dedup_item(QrItem *buf, int *count, const QrDecoded *dec, RECT bounds, bool is_barcode);

/* barcode.c (1D Code 128 / EAN-13 / UPC-A / EAN-8 / Code 39 scanner) */
void qr_barcode_scan_gray(const QrGraySnap *snap, const volatile LONG *cancel,
                          QrItem *items, int *count);
