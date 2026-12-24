/* The capture overlay as the editor of a given picture (a pin): the picture lies in the frozen screen as if it had been
 * captured there, and is the selection. What is drawn on it goes back to whoever gave it. */
#include "overlay/ov_internal.h"
#include "overlay/overlay.h"
#include "capture/shot.h"
#include "core/lang.h"
#include "image/image.h"

/* 0 (ACT_COPY) in a capture, ACT_PIN while a picture is edited: what Enter, a double click and the last button do. */
uint8_t ov_picture;
_Static_assert(ACT_COPY == 0 && ACT_PIN != 0, "ov_picture is a flag too");

static struct {
    const Img *src; /* borrowed while ov_begin runs */
    POINT at;       /* its top-left on the screen */
    void (*done)(Img *img);
} P;

static RECT picture_rc(const Shot *sh)
{
    int x = P.at.x - sh->vx, y = P.at.y - sh->vy;
    return (RECT){x, y, x + P.src->w, y + P.src->h};
}

/* The tile's pixels in memory of our own, to be written to. */
static bool tile_own(Tile *t)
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

/* ov_begin_ex: the picture into the frozen screen, before any of it is shown. On failure the shot is let go. */
bool ov_picture_put(void)
{
    Shot *sh = (Shot *)(O + OV_SHOT);
    RECT pic = picture_rc(sh);
    shot_map(sh);
    img_sync();
    for (int i = 0; i < sh->ntile; i++) {
        Tile *t = &sh->tile[i];
        RECT in = rect_isect(pic, t->rc);
        if (rect_empty(&in))
            continue;
        if (!tile_own(t)) {
            shot_free(sh);
            return false;
        }
        for (int y = in.top; y < in.bottom; y++) {
            const uint32_t *from = P.src->px + (size_t)(y - pic.top) * P.src->w + (in.left - pic.left);
            uint32_t *to = t->gdi.px + (size_t)(y - t->rc.top) * t->gdi.w + (in.left - t->rc.left);
            for (int x = 0; x < in.right - in.left; x++)
                to[x] = from[x] | 0xFF000000u;
        }
    }
    O[OV_PIXELS] = 1;
    return true;
}

/* ov_begin_ex: editing begins with the picture as the selection. */
void ov_picture_edit(void)
{
    RECT pic = picture_rc((const Shot *)(O + OV_SHOT));
    edit_state(&pic);
}

bool ov_begin_picture(const Img *im, int x, int y, void (*done)(Img *img))
{
    if (ov_active())
        return false;
    P.src = im;
    P.at = (POINT){x, y};
    P.done = done;
    ov_picture = ACT_PIN;
    bool ok = ov_begin();
    P.src = NULL;
    if (!ok) {
        P.done = NULL;
        ov_picture = 0;
        return false;
    }
    ov_assist_on_state_change();
    refresh();
    return true;
}

/* The picture into a file the user names. False: not saved, and editing goes on if the overlay is still there. */
static bool picture_save(const Img *img)
{
    WCHAR path[MAX_PATH * 2];
    if (!save_dialog(path, COUNTOF(path), P.at.x + img->w / 2, P.at.y + img->h / 2) || !ov_picture)
        return false;
    if (image_save(path, img->px, img->w, img->w, img->h))
        return true;
    MessageBoxW(NULL, T(OV_SAVE_FAILED), L"Mica", MB_OK | MB_ICONERROR | MB_TOPMOST);
    return false;
}

static void picture_give(Img *img)
{
    void (*done)(Img *) = P.done;
    P.done = NULL;
    if (done)
        done(img);
}

/* finish: out is the picture with what was drawn on it, and is taken. False: back to editing. */
bool ov_picture_finish(int act, Img *out)
{
    if (act == ACT_SAVE && !picture_save(out)) {
        img_destroy(out);
        return !ov_picture; /* quit while the dialog was open: nothing to go back to */
    }
    if (act == ACT_COPY)
        clip_put_image(ov_get_hwnd(OV_DAEMON), out->px, out->w, out->w, out->h);
    picture_give(out);
    ov_cancel();
    return true;
}

/* ov_cancel: unless it was given back already, the picture stays as it was. */
void ov_picture_leave(void)
{
    picture_give(NULL);
}
