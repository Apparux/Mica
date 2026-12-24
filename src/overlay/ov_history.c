/* Past captures gone through again: "," shows the one before in the capture overlay, the whole frozen screen with its
 * selection and annotations, "." goes back towards the screen as it is now. A capture that was copied, pinned or saved
 * becomes a record (ov_history_file.c). Nothing here runs, and nothing is kept in memory, while the setting is off. */
#include "overlay/ov_history_internal.h"
#include "ocr/ocr.h"
#include "overlay/overlay.h"
#include "overlay/ov_internal.h"
#include "overlay/snap.h"
#include "ui/font_list.h"

extern void annos_reset(void);
extern void canvas_free(void);
extern void back_to_select(void);
extern bool pr_tile_cpu(int i, const Tile *t);
extern void pr_commit(void);
extern void *snap_session;

uint8_t ov_replaying; /* a past capture is in front: read by ov_show.S */

/* The annotations and their undo history as O holds them, moved away as one block. */
#define LISTS_AT OV_ANN
#define LISTS_BYTES (OV_OPS_CAP + 4 - OV_ANN)
_Static_assert(OV_OPS > OV_ANN && OV_NOPS > OV_ANN && OV_PICK == OV_OPS_CAP + 4, "the lists lie together");

static struct {
    uint64_t id[HISTORY_KEEP];
    int n, at;               /* id[at] is in front; -1: the screen as it is now */
    Blob meta;               /* what its file says */
    Img now[SHOT_MAX_TILES]; /* the rest is the capture that was left for it */
    uint8_t lists[LISTS_BYTES];
    RECT sel;
    int phase, tool, nwin;
    uint8_t auto_copy;
} H = {.at = -1};

static Shot *shot(void) { return (Shot *)(O + OV_SHOT); }

/* ---- the frozen frame ---- */

/* The tile's pixels in memory of our own, to be written to or taken away. */
bool ov_tile_own(Tile *t)
{
    Img im = {0};
    int w = t->rc.right - t->rc.left, h = t->rc.bottom - t->rc.top;
    if (t->gdi.px)
        return true;
    if (!img_create(&im, w, h))
        return false;
    if (t->bits)
        for (int y = 0; y < h; y++)
            memcpy(im.px + (size_t)y * w, t->bits + (size_t)y * t->pitch, (size_t)w * 4);
    shot_tile_drop(t);
    t->gdi = im;
    t->bits = (const uint8_t *)im.px;
    t->pitch = w * 4;
    return true;
}

static bool frame_own(void)
{
    for (int i = 0; i < shot()->ntile; i++)
        if (!ov_tile_own(&shot()->tile[i]))
            return false;
    return true;
}

/* The pictures in px become the frozen screen, and those that were it are in px. All of the screen changes with the
 * next paint: the composition gets its tiles here, and shows them together with it. */
static void frame_swap(Img *px)
{
    Shot *sh = shot();
    img_sync();
    for (int i = 0; i < sh->ntile; i++) {
        Tile *t = &sh->tile[i];
        Img was = t->gdi;
        t->gdi = px[i];
        t->bits = (const uint8_t *)t->gdi.px;
        t->pitch = t->gdi.w * 4;
        px[i] = was;
        if (O[OV_DC])
            pr_tile_cpu(i, t);
    }
}

static void imgs_free(Img *px)
{
    for (int i = 0; i < SHOT_MAX_TILES; i++)
        img_destroy(&px[i]);
}

/* ---- what a record says of its capture ---- */

/* The monitors: a record fits only the arrangement it was made on. */
static void add_layout(Blob *b)
{
    const Shot *sh = shot();
    blob_add(b, &sh->vx, 4 * sizeof(int));
    blob_add(b, &sh->ntile, sizeof(int));
    for (int i = 0; i < sh->ntile; i++) {
        blob_add(b, &sh->tile[i].rc, sizeof(RECT));
        blob_add(b, &sh->tile[i].scale, sizeof(float));
    }
}

/* The font of a text or a number is an id of this process: the file has its name. */
static bool has_font(const OvAnno *a) { return a->tool == T_TEXT || a->tool == T_NUMBER; }
#define FONT_BITS ((int)((unsigned)AN_FONT_MASK << AN_FONT_SHIFT))

static void add_scene(Blob *b)
{
    const OvAnno *ann;
    int n = ov_get_int(OV_NANN);
    memcpy(&ann, O + OV_ANN, sizeof ann);
    blob_add(b, O + OV_SEL, sizeof(RECT));
    blob_add(b, &n, sizeof n);
    for (int i = 0; i < n; i++) {
        OvAnno a = ann[i];
        WCHAR font[LF_FACESIZE] = {0};
        if (has_font(&a)) {
            lstrcpynW(font, annot_font_name((uint16_t)((unsigned)a.style >> AN_FONT_SHIFT & AN_FONT_MASK)), LF_FACESIZE);
            a.style &= ~FONT_BITS;
        }
        a.pt = NULL;
        a.text = NULL;
        a.cap = 0;
        blob_add(b, &a, sizeof a);
        blob_add(b, font, sizeof font);
        blob_add(b, ann[i].pt, (size_t)a.npt * sizeof(POINT));
        blob_add(b, ann[i].text, (size_t)a.ntext * sizeof(WCHAR));
    }
}

static bool take(const Blob *b, size_t *at, void *to, size_t n)
{
    if (b->n - *at < n)
        return false;
    memcpy(to, b->p + *at, n);
    *at += n;
    return true;
}

static bool take_anno(const Blob *b, size_t *at, OvAnno *a)
{
    WCHAR font[LF_FACESIZE];
    if (!take(b, at, a, sizeof *a) || !take(b, at, font, sizeof font)) {
        *a = (OvAnno){0};
        return false;
    }
    a->pt = NULL;
    a->text = NULL;
    a->cap = 0;
    font[LF_FACESIZE - 1] = 0;
    if (a->tool < T_RECT || a->tool > T_HIGHLIGHT || a->npt < 1 || a->npt > (1 << 20) || a->ntext < 0 || a->ntext > TEXT_MAX)
        return false;
    if (has_font(a))
        a->style = (a->style & ~FONT_BITS) | (annot_font_intern(font) & AN_FONT_MASK) << AN_FONT_SHIFT;
    a->pt = mem_alloc((size_t)a->npt * sizeof(POINT));
    a->cap = a->pt ? a->npt : 0;
    if (!a->pt || !take(b, at, a->pt, (size_t)a->npt * sizeof(POINT)))
        return false;
    if (!a->ntext)
        return true;
    a->text = mem_alloc(((size_t)a->ntext + 1) * sizeof(WCHAR));
    return a->text && take(b, at, a->text, (size_t)a->ntext * sizeof(WCHAR));
}

/* The annotations of the record, each a step that can be undone. */
static void put_scene(const Blob *b, size_t at, RECT *sel)
{
    int n = 0;
    if (!take(b, &at, sel, sizeof *sel) || !take(b, &at, &n, sizeof n))
        return;
    for (int i = 0; i < n; i++) {
        OvAnno a = {0};
        if (!take_anno(b, &at, &a) || !list_insert(i, &a)) {
            anno_free(&a);
            return;
        }
        op_push(OP_ADD, i, NULL);
    }
}

/* ---- keeping one ---- */

/* finish: the capture was copied, pinned or saved, is off the screen, and ov_cancel comes next. */
void ov_history_note(void)
{
    const WCHAR *save_dir;
    if (ov_picture || !ov_host_history(true, &save_dir))
        return;
    Blob meta = {0};
    HistoryPx px[SHOT_MAX_TILES] = {0};
    const Shot *sh = shot();
    add_layout(&meta);
    add_scene(&meta);
    bool ok = !meta.bad;
    if (ok && ov_replaying && meta.n == H.meta.n && !memcmp(meta.p, H.meta.p, meta.n))
        ok = false; /* taken from a record as it was: there already */
    for (int i = 0; ok && i < sh->ntile; i++) {
        const Tile *t = &sh->tile[i];
        px[i].w = t->rc.right - t->rc.left;
        px[i].h = t->rc.bottom - t->rc.top;
        size_t row = (size_t)px[i].w * 4;
        px[i].px = mem_alloc(row * (size_t)px[i].h);
        ok = px[i].px != NULL;
        if (!ok || !t->bits)
            continue;
        if ((size_t)t->pitch == row)
            memcpy(px[i].px, t->bits, row * (size_t)px[i].h);
        else
            for (int y = 0; y < px[i].h; y++)
                memcpy(px[i].px + (size_t)y * px[i].w, t->bits + (size_t)y * t->pitch, row);
    }
    if (ok) {
        history_write(save_dir, &meta, px, sh->ntile);
        return;
    }
    blob_free(&meta);
    for (int i = 0; i < SHOT_MAX_TILES; i++)
        mem_free(px[i].px);
}

/* ---- going through them ---- */

/* Everything open over the frame closes, as when choosing begins again. */
static void scene_close(void)
{
    ov_popup_hide_all();
    ov_preview_hide();
    ov_quick_mark_cancel();
    ocr_hide();
    pick_clear();
    ov_assist_reset();
    if (snap_session)
        snap_end();
    canvas_free();
    KillTimer(ov_get_hwnd(OV_HWND), TIMER_TIP);
    ov_put_int(OV_HOVER, 0);
    ov_put_int(OV_TIP, 0);
}

static void replaying(bool on)
{
    ov_replaying = on;
    O[OV_DETECT] = on ? DETECT_WINDOWS : (uint8_t)ov_host_detect(); /* the windows of now are not those in the picture */
    ov_put_int(OV_NWIN, on ? 0 : H.nwin);
    ov_toolbar_begin(); /* without what needs the screen itself */
}

/* The new frame and all over it, in one paint. */
static void scene_show(void)
{
    refresh();
    InvalidateRect(ov_get_hwnd(OV_HWND), NULL, FALSE);
    UpdateWindow(ov_get_hwnd(OV_HWND));
    if (O[OV_DC])
        pr_commit();
}

/* px: the record's pictures; the frame in front is given up, unless it is that of now. */
static void show_record(Img *px)
{
    RECT sel = {0};
    Blob layout = {0};
    scene_close();
    if (!ov_replaying) {
        memcpy(H.lists, O + LISTS_AT, LISTS_BYTES);
        memset(O + LISTS_AT, 0, LISTS_BYTES);
        H.sel = ov_get_rc(OV_SEL);
        H.phase = ov_get_int(OV_PHASE);
        H.tool = ov_get_int(OV_TOOL);
        H.nwin = ov_get_int(OV_NWIN);
        H.auto_copy = ov_auto_copy;
        frame_swap(px);
        memcpy(H.now, px, sizeof H.now);
        memset(px, 0, sizeof H.now);
        replaying(true);
    } else {
        frame_swap(px);
        imgs_free(px);
    }
    annos_reset();
    add_layout(&layout);
    put_scene(&H.meta, layout.n, &sel);
    blob_free(&layout);
    ov_put_int(OV_TOOL, T_NONE);
    if (!edit_state(&sel))
        ov_put_int(OV_PHASE, PH_SELECT);
    if (ov_get_int(OV_NANN))
        canvas_rebuild();
    ov_assist_on_state_change();
    scene_show();
}

static void show_now(void)
{
    scene_close();
    annos_reset();
    frame_swap(H.now);
    imgs_free(H.now);
    blob_free(&H.meta);
    replaying(false);
    void *none[2]; /* the empty lists annos_reset leaves */
    memcpy(&none[0], O + OV_ANN, sizeof none[0]);
    memcpy(&none[1], O + OV_OPS, sizeof none[1]);
    mem_free(none[0]);
    mem_free(none[1]);
    memcpy(O + LISTS_AT, H.lists, LISTS_BYTES);
    memset(H.lists, 0, sizeof H.lists);
    if (H.phase == PH_SELECT) {
        back_to_select();
        ov_auto_copy = H.auto_copy;
    } else {
        edit_state(&H.sel);
        ov_put_int(OV_TOOL, H.tool);
        ov_style_on_tool_change(H.tool);
        if (ov_get_int(OV_NANN))
            canvas_rebuild();
        ov_assist_on_state_change();
    }
    scene_show();
}

/* One step: older or, with dir -1, newer. A record that cannot be shown is passed over. */
static void step(int dir, const WCHAR *save_dir)
{
    if (H.at < 0) {
        ov_history_wait(3000); /* the capture just taken may still be on its way to the disk */
        H.n = history_list(save_dir, H.id, HISTORY_KEEP);
    }
    Blob layout = {0};
    add_layout(&layout);
    for (int at = H.at + dir; at < H.n && !layout.bad; at += dir) {
        if (at < 0) {
            H.at = -1;
            show_now();
            break;
        }
        const Shot *sh = shot();
        Img px[SHOT_MAX_TILES] = {0};
        Blob meta = {0};
        for (int i = 0; i < sh->ntile; i++) {
            px[i].w = sh->tile[i].rc.right - sh->tile[i].rc.left;
            px[i].h = sh->tile[i].rc.bottom - sh->tile[i].rc.top;
        }
        if (!history_read(save_dir, H.id[at], layout.p, layout.n, &meta, px, sh->ntile))
            continue;
        if (!frame_own()) {
            imgs_free(px);
            blob_free(&meta);
            break;
        }
        blob_free(&H.meta);
        H.meta = meta;
        H.at = at;
        show_record(px);
        break;
    }
    blob_free(&layout);
}

/* on_key, after the user's own keys: "," and "." without Ctrl, Alt or Shift. */
bool ov_history_key(UINT vk, UINT mods)
{
    const WCHAR *save_dir;
    if ((vk != VK_OEM_COMMA && vk != VK_OEM_PERIOD) || mods || ov_picture || O[OV_RECORD] || !O[OV_PIXELS] ||
        O[OV_LDOWN] || ov_get_int(OV_DRAG) != DR_NONE || privacy_waiting() || !ov_host_history(false, &save_dir))
        return false;
    if (vk == VK_OEM_COMMA || H.at >= 0)
        step(vk == VK_OEM_COMMA ? 1 : -1, save_dir);
    return true;
}

/* ov_cancel: the capture that was left for a record goes with it. */
void ov_history_leave(void)
{
    if (!ov_replaying)
        return;
    OvAnno *ann;
    OvOp *ops;
    int nann, nops;
    memcpy(&ann, H.lists, sizeof ann);
    memcpy(&nann, H.lists + (OV_NANN - LISTS_AT), sizeof nann);
    memcpy(&ops, H.lists + (OV_OPS - LISTS_AT), sizeof ops);
    memcpy(&nops, H.lists + (OV_NOPS_ALL - LISTS_AT), sizeof nops);
    for (int i = 0; i < nann; i++)
        anno_free(&ann[i]);
    for (int i = 0; i < nops; i++)
        anno_free(&ops[i].a);
    mem_free(ann);
    mem_free(ops);
    memset(H.lists, 0, sizeof H.lists);
    imgs_free(H.now);
    blob_free(&H.meta);
    H.at = -1;
    ov_replaying = 0;
    O[OV_DETECT] = (uint8_t)ov_host_detect();
}
