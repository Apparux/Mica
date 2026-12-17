/* Lightweight screenshot beautification presets: padding, rounded corners, soft shadow, and backdrop. */
#pragma once
#include "core/config.h"
#include "image/image.h"

bool beautify_apply(const uint32_t *px, int stride, int w, int h, const BeautifyPrefs *prefs,
                    Img *out, bool *has_alpha);
/* Renders miniature preview into an already allocated BGRX buffer for Settings UI. */
void beautify_render_preview(uint32_t *px, int stride, int w, int h, const BeautifyPrefs *prefs, bool dark);
