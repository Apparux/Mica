/* The picture of a portable build of check_shared on Windows; macOS has it in platform_posix.c. */
#include "shared/base.h"

bool img_create(Img *im, int w, int h)
{
    memset(im, 0, sizeof *im);
    if (w <= 0 || h <= 0 || (int64_t)w * h > ((int64_t)1 << 28))
        return false;
    im->px = mem_alloc((size_t)w * (size_t)h * 4);
    im->w = w;
    im->h = h;
    return im->px != NULL;
}

void img_destroy(Img *im)
{
    mem_free(im->px);
    memset(im, 0, sizeof *im);
}
