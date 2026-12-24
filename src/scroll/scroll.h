/* Long screenshot capture and post-capture scrollable annotation editor. */
#pragma once
#include "core/common.h"

/* scroll_ui.c / scroll_cli.c: long_begin is called by the capture overlay, which closes right after:
 * its selection becomes the region that grows as the user scrolls. */
void long_begin(void);
void long_cancel(void);
bool long_active(void);
int scroll_cli_main(int argc, WCHAR **argv);

/* scroll_edit.c: scrollable annotation window for a finished long screenshot. */
/* canvas (VirtualAlloc) is taken when it opens. done NULL: a long screenshot. Else a picture of someone who wants it back:
 * done gets it with what was drawn on it and takes it, or NULL when it is to stay as it was. */
bool scroll_edit_open(uint32_t *canvas, int w, int h, POINT center, HWND daemon, void (*done)(Img *img));
bool scroll_edit_active(void);
void scroll_edit_close(void);
