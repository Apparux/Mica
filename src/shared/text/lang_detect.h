/* Which language a text is in, from its letters and most common words, without asking anyone. */
#pragma once
#include "../base.h"

/* zh-CN, zh-TW, en, ja, ko, fr, de, es or ru; NULL when it cannot be told. ui is the language of
 * the program, for Chinese that reads the same in both scripts. */
const WCHAR *lang_detect(const WCHAR *text, const WCHAR *ui);

/* The languages to translate between. A source of "auto" becomes the detected one; when that is
 * also the target and allow_flip is set, the target becomes English, or ui from English.
 * eff_source and eff_target hold 32 units. detected_out and flipped_out may be NULL. */
void lang_resolve(const WCHAR *text, const WCHAR *source, const WCHAR *target, bool allow_flip, const WCHAR *ui,
                  WCHAR *eff_source, WCHAR *eff_target, const WCHAR **detected_out, bool *flipped_out);
