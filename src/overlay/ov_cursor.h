/* Cached dynamic HCURSOR generator for the pencil tool (shared by overlay and pin). */
#pragma once
#include "core/common.h"

/* Return a cached custom cursor for ANNO_CUR_CROSS_DOT / ANNO_CUR_DOT, or NULL for ANNO_CUR_CROSS. */
HCURSOR ov_pen_cursor_get(int mode, int phys_px, uint32_t rgb, float scale);

/* Release the cached HCURSOR (called when a capture/editor closes). */
void ov_pen_cursor_free(void);
