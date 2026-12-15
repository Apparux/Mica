/* Filtered TrueType/OpenType system font catalog and annotation font intern table. */
#ifndef FONT_LIST_H
#define FONT_LIST_H
#include "core/common.h"

enum {
    FONT_CAP_CJK_SC = 1u << 0,
    FONT_CAP_CJK_TC = 1u << 1,
    FONT_CAP_JP     = 1u << 2,
    FONT_CAP_KR     = 1u << 3,
    FONT_CAP_LATIN  = 1u << 4,
    FONT_CAP_MONO   = 1u << 5,
    FONT_CAP_REC_UI = 1u << 6,
    FONT_CAP_REC_AN = 1u << 7,
};

typedef struct {
    WCHAR face[LF_FACESIZE];
    uint32_t caps;
    int rec_ui_rank; /* 0..N-1 if FONT_CAP_REC_UI, else 0x7FFF */
    int rec_an_rank; /* 0..N-1 if FONT_CAP_REC_AN, else 0x7FFF */
} FontEntry;

/* Lazy-cached filtered TrueType/OpenType system font catalog.
 * Strict filter:
 * - Require (FontType & TRUETYPE_FONTTYPE) != 0
 * - Reject lfFaceName[0] == L'@', SYMBOL_CHARSET, OEM-only fonts
 * - Denylist pseudo-ANSI icon/emoji/Ext-only faces
 * - Case-insensitive dedup by lfFaceName, accumulate charset/pitch caps
 * - Re-tag REC_UI / REC_AN ranks when active language changes
 * - Refresh when font_list_invalidate() is called (e.g. WM_FONTCHANGE) */
const FontEntry *font_list_get(int *count);
void font_list_invalidate(void);
bool font_list_installed(const WCHAR *face);
bool font_face_sanitize(const WCHAR *in, WCHAR out[LF_FACESIZE]);
uint32_t font_lang_script_cap(void); /* active lang: CJK_SC / CJK_TC / JP / KR / LATIN */

/* Build sorted index array into font_list_get() for pickers:
 * for_ui=true: Recommended UI fonts first (by rec_ui_rank), then remaining fonts
 *   (locale-script-capable first for CJK locales, then others, case-insensitive alpha).
 * for_ui=false: filter 0=Recommended only, 1=Current script (CJK), 2=All (Recommended pinned, then locale-script-capable, then rest).
 * Sets *rec_count to the number of pinned recommended entries at the start of out_idx (0 when filter==1).
 * Returns total indices written (up to cap). */
int font_list_order(bool for_ui, int filter, int *out_idx, int cap, int *rec_count);

/* Annotation font intern table (ID 0 = default -> follows ui_font_face()).
 * Max ID <= 4095 (fits in 12/13 bits). Case-insensitive dedup. */
uint16_t annot_font_intern(const WCHAR *face);
const WCHAR *annot_font_name(uint16_t id);     /* L"" for 0 or invalid */
const WCHAR *annot_font_resolve(uint16_t id);  /* installed face for id>0, else ui_font_face() */
#endif
