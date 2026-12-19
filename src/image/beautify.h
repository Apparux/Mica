/* Lightweight screenshot beautification presets: mesh backdrop, dual shadows, and frames. */
#pragma once
#include "core/config.h"
#include "image/image.h"

bool beautify_apply(const uint32_t *px, int stride, int w, int h, const BeautifyPrefs *prefs,
                    Img *out, bool *has_alpha);
/* Renders miniature live preview into an already allocated BGRX buffer for Settings UI. */
void beautify_render_preview(uint32_t *px, int stride, int w, int h, const BeautifyPrefs *prefs, bool dark);
/* Renders a backdrop swatch (mesh gradient or checkerboard for transparent). */
void beautify_render_swatch(uint32_t *px, int stride, int w, int h, int preset, bool dark);
