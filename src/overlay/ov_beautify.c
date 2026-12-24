/* Per-capture screenshot beautification toggle and export hook. */
#include "overlay/ov_internal.h"
#include "overlay/overlay.h"
#include "shared/beautify/beautify.h"

static BeautifyPrefs B;
static bool b_alpha;

void ov_beautify_begin(void)
{
    ov_host_beautify(&B);
    if (ov_picture) /* it goes back as it was given */
        B.enabled = false;
    b_alpha = false;
}

void ov_beautify_toggle(void)
{
    if (!ov_picture)
        B.enabled = !B.enabled;
}

bool ov_beautify_active(void)
{
    return B.enabled;
}

bool ov_beautify_alpha(void)
{
    return b_alpha;
}

void ov_beautify_finish(Img *img)
{
    b_alpha = false;
    if (!B.enabled || !img || !img->px || img->w <= 0 || img->h <= 0)
        return;
    Img out = {0};
    bool alpha = false;
    if (!beautify_apply(img->px, img->w, img->w, img->h, &B, &out, &alpha))
        return;
    img_destroy(img);
    *img = out;
    b_alpha = alpha;
}
