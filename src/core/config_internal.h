/* Private configuration helpers shared between src/core/config.c and config_keys.c. */
#pragma once
#include "core/config.h"

extern const WCHAR *const kConfigToolNames[T_COUNT];
extern const WCHAR *const kConfigActionNames[TB_ACT_COUNT];
extern const uint8_t kConfigDefaultActionOrder[TB_ACT_COUNT];

WCHAR *config_trim_ws(WCHAR *s);
void config_beautify_defaults(BeautifyPrefs *b);
void config_load_beautify(BeautifyPrefs *b, const WCHAR *path);
void config_save_beautify(Str *s, const BeautifyPrefs *b);
void config_load_toolbar_layout(ToolbarLayout *layout, const WCHAR *path);
void config_save_toolbar_layout(Str *s, const ToolbarLayout *layout);
