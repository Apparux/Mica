#pragma once
#include "core/common.h"

typedef struct {
    COLORREF bg, border, ink, muted;
    COLORREF hover_bg, hover_fg;
    COLORREF sel_bg, sel_fg, check_fg;
    COLORREF sep, thumb;
    HFONT font;
    int sep_after; /* >= 0: draw divider below this item index, else -1 */
    bool dark, high, topmost;
} UiDropdownTheme;

bool ui_dropdown_open(HWND combo, const UiDropdownTheme *theme);
void ui_dropdown_close(void);
bool ui_dropdown_is_open(HWND combo);
HWND ui_dropdown_create_preview(HWND combo, const UiDropdownTheme *theme, int hot_idx);
void ui_dropdown_destroy_preview(HWND popup);
