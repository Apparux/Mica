/* Private to ov_history.c and ov_history_file.c. */
#pragma once
#include "capture/shot.h"
#include "overlay/ov_history.h"

/* Bytes that grow. bad: memory ran out, and what is in it is not complete. */
typedef struct {
    uint8_t *p;
    size_t n, cap;
    bool bad;
} Blob;
void blob_add(Blob *b, const void *from, size_t n);
void blob_free(Blob *b);

/* One monitor's pixels, packed in memory of their own. */
typedef struct {
    uint32_t *px;
    int w, h;
} HistoryPx;

/* The records' names, newest first; the number of them, cap at most. */
int history_list(const WCHAR *save_dir, uint64_t *id, int cap);
/* Writes a record on a thread of its own. Takes what meta and px hold. */
void history_write(const WCHAR *save_dir, Blob *meta, HistoryPx *px, int n);
/* Reads one whose meta begins with the nlayout bytes at layout, and whose n pictures have the sizes w, h of px, which
 * are created. False, with nothing left behind, when it is damaged, of another version or of another screen layout. */
bool history_read(const WCHAR *save_dir, uint64_t id, const void *layout, size_t nlayout, Blob *meta, Img *px, int n);
