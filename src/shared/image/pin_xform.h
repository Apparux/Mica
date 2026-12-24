/* Turning and mirroring a picture without loss, and where its window goes. */
#pragma once
#include "../base.h"

bool pin_img_rotate_90(const Img *src, Img *dst, bool cw);
void pin_img_flip_h(Img *img);
void pin_img_flip_v(Img *img);
/* cur: the window now; nw, nh: its turned size; work: the screen without its bars. */
RECT pin_rotate_rect(RECT cur, int nw, int nh, RECT work, bool single_mon);

/* Where a w x h picture is edited at 100% so that all of it shows: at itself when the n screens cover it there, else
 * moved into the screen it is mostly on, of those with room for it. False: none has. */
bool pin_edit_place(int w, int h, POINT at, const RECT *screens, int n, POINT *out);
