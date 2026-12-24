/* A past capture as a file: the frozen screens, the selection and the annotations. What goes into the file and comes
 * out of it is here; folders, threads and the screen itself belong to the program (Windows: overlay/ov_history*.c).
 * The file is: a head, what was captured (a Blob made with history_add_*), then for every monitor the size of its
 * packed pixels and these. Compression is the system's own, so files do not travel between systems. */
#pragma once
#include "../annotate/anno.h"

#define HISTORY_KEEP 10 /* the newest that many are kept */
#define HISTORY_FONT 32 /* units of a font's name, with the 0 */
#define HISTORY_NAME 17 /* units of a file's name without its ending, with the 0 */

/* Bytes that grow. bad: memory ran out, and what is in it is not complete. */
typedef struct {
    uint8_t *p;
    size_t n, cap;
    bool bad;
} Blob;
void blob_add(Blob *b, const void *from, size_t n);
void blob_free(Blob *b);

/* ---- what a record says of its capture, written in this order ---- */

typedef struct {
    RECT rc; /* in pixels, relative to the area of all monitors */
    float scale;
} HistoryScreen;

/* The monitors come first: a record fits only the arrangement it was made on, which is told from these bytes.
 * area: x, y, width and height of all of them. */
void history_add_layout(Blob *b, const int area[4], const HistoryScreen *screen, int n);
void history_add_scene(Blob *b, const RECT *sel, int nann); /* then the annotations, one by one */
/* font: the name of a text's or a number's font, "" for none. Ids of fonts do not outlive the program: a->style must
 * come without one. */
void history_add_anno(Blob *b, const OvAnno *a, const WCHAR *font);

/* The same again, *at going on through b. False, with an empty *a, when the bytes make no sense. */
bool history_take_scene(const Blob *b, size_t *at, RECT *sel, int *nann);
bool history_take_anno(const Blob *b, size_t *at, OvAnno *a, WCHAR font[HISTORY_FONT], int text_max);

/* ---- the file ---- */

/* One monitor's pixels, without a gap between the rows. */
typedef struct {
    uint32_t *px;
    int w, h;
} HistoryPx;

/* Appends the whole file to out. False when it cannot be made; out is to be freed all the same. */
bool history_pack(const Blob *meta, const HistoryPx *px, int n, Blob *out);
/* Reads a file whose meta begins with the nlayout bytes at layout, and whose n pictures have the sizes w, h of px,
 * which are created. False, with nothing left behind, when it is damaged, of another version or of another layout. */
bool history_unpack(const uint8_t *file, size_t size, const void *layout, size_t nlayout, Blob *meta, Img *px, int n);

/* ---- names ---- */

/* A file is named by an id that grows with the time, as 16 hexadecimal digits. */
void history_name(uint64_t id, WCHAR name[HISTORY_NAME]);
bool history_name_id(const WCHAR *name, uint64_t *id); /* whatever follows the digits is for the caller to look at */
/* Puts v into the n ids, of which the newest cap are kept, newest first. The new n. */
int history_newest(uint64_t *id, int n, int cap, uint64_t v);
