/* Drawing on a pin: its picture goes into the capture overlay's editor, or into the long screenshot editor when no
 * monitor can show it whole, and comes back with what was drawn. */
#include "pin/pin.h"
#include "pin/pin_internal.h"
#include "capture/shot_layout.inc"
#include "overlay/overlay.h"
#include "scroll/scroll.h"
#include <dwmapi.h>

typedef struct {
    RECT rc[SHOT_MAX_TILES];
    int n;
} Screens;

static struct {
    int id;   /* the pin */
    POINT at; /* where its picture is edited */
} E;

static BOOL CALLBACK add_screen(HMONITOR mon, HDC dc, LPRECT rc, LPARAM lp)
{
    (void)mon, (void)dc;
    Screens *s = (Screens *)lp;
    s->rc[s->n++] = *rc;
    return s->n < SHOT_MAX_TILES;
}

static void show_again(Pin *p)
{
    pin_reveal(p, p->next);
    SetForegroundWindow(p->hwnd);
    pin_sync_chrome(p, true);
}

/* The editor is done: img is the picture with what was drawn on it, NULL when the pin stays as it was. The pin may be
 * closed or turned meanwhile; then what was drawn becomes a pin of its own. */
static void edited(Img *img)
{
    Pin *p = g_pin.list;
    while (p && p->id != E.id)
        p = p->next;
    bool fits = img && p && p->img.w == img->w && p->img.h == img->h;
    if (fits) {
        pin_stop_wheel(p);
        img_destroy(&p->scaled_cache);
        pin_mip_free(p->mip);
        img_destroy(&p->img);
        p->img = *img;
        pin_schedule_rescan(p);
        pin_qr_on_transform(p, true);
    }
    if (p)
        show_again(p);
    if (img && !fits)
        pin_add(img, E.at.x, E.at.y, false);
    PostMessageW(g_pin.daemon, WM_APP_CAPTURE_END, 1, 0); /* a once process may have waited for the editor */
}

static bool edit_large(const Img *img, POINT center)
{
    size_t bytes = (size_t)img->w * img->h * 4;
    uint32_t *canvas = VirtualAlloc(NULL, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!canvas)
        return false;
    memcpy(canvas, img->px, bytes);
    if (scroll_edit_open(canvas, img->w, img->h, center, g_pin.daemon, edited))
        return true;
    VirtualFree(canvas, 0, MEM_RELEASE);
    return false;
}

/* The picture is edited at 100%, centered where the pin is, moved only as far as it takes to have all of it on screen. */
void pin_edit(Pin *p)
{
    if (p->click_through || p->drag || p->selecting || p->saving > 0 || ov_active() || ov_dialog_asking() ||
        long_active() || scroll_edit_active()) {
        MessageBeep(MB_OK);
        return;
    }
    pin_stop_wheel(p);
    pin_clear_selection(p);
    int w = p->img.w, h = p->img.h;
    RECT wr;
    GetWindowRect(p->hwnd, &wr);
    POINT at = {wr.left + (wr.right - wr.left - w) / 2, wr.top + (wr.bottom - wr.top - h) / 2};
    Screens s = {0};
    EnumDisplayMonitors(NULL, NULL, add_screen, (LPARAM)&s);
    bool fits = pin_edit_place(w, h, at, s.rc, s.n, &at);
    RECT place = {at.x, at.y, at.x + w, at.y + h};
    E.id = p->id;
    E.at = at;
    if (!fits || p->alpha != 100 || !rect_eq(&place, &wr)) { /* else the picture covers the pin exactly */
        p->hovered = false;
        ShowWindow(p->hwnd, SW_HIDE);
        DwmFlush();
    }
    bool ok = fits ? ov_begin_picture(&p->img, at.x, at.y, edited)
                   : edit_large(&p->img, (POINT){(wr.left + wr.right) / 2, (wr.top + wr.bottom) / 2});
    if (!ok) {
        show_again(p);
        MessageBeep(MB_ICONWARNING);
    }
}
