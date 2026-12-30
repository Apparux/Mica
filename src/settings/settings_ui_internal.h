/* Private style, deck, toolbar, alert, and palette UI contracts for src/settings/. */
#pragma once

enum { LOOK_PLAIN, LOOK_LINK, LOOK_BOX, LOOK_MUTED, LOOK_PRIMARY, LOOK_DANGER, LOOK_DISCLOSE, LOOK_CHIP, LOOK_WELL_TEXT, LOOK_WELL_MUTED, LOOK_ICON };
enum { ROW_TITLE, ROW_HEAD, ROW_TEXT, ROW_ACTION, ROW_CHECK, ROW_RADIO, ROW_EDIT, ROW_EDIT_PASS, ROW_EDIT_MULTI, ROW_COMBO, ROW_KEY, ROW_PROGRESS, ROW_TOOL_LIST, ROW_TOOL_PREVIEW, ROW_TOOL_TABS, ROW_TR_LIST, ROW_BEAUTIFY_PREVIEW, ROW_BEAUTIFY_SWATCH };
enum { HIT_ROW = 0, HIT_UP = 1, HIT_DOWN = 2, HIT_SEG_BAR = 3, HIT_SEG_MORE = 4, HIT_SEG_OFF = 5, HIT_KEY = 6, HIT_STATE = 7, HIT_MORE = 8 };
enum { LIST_MAX = T_LAST > TB_ACT_COUNT ? T_LAST : TB_ACT_COUNT };
#define DECK_CARDS 12
#define DECK_LINES 40
#define DECK_WELLS 12

typedef struct { DWORD *px; int w, h, ox, oy; } Pix;
typedef struct { RECT r; int id, icon; bool readonly; } DeckWell;
typedef struct { int cards, lines, wells; RECT card[DECK_CARDS], line[DECK_LINES]; DeckWell well[DECK_WELLS]; RECT icon; } PrefDeck;
typedef struct {
    int focus_row, hover_row, hover_part, press_row, press_part, drag_src, drag_dst, drag_y, press_y, rec_row;
    bool keys_released, dragging;
    ToolbarLayout backup;
} ToolListState;
typedef struct {
    int hover_idx, nslots;
    struct { RECT rc; bool actions; uint8_t item; } slots[T_LAST + TB_ACT_COUNT];
} ToolPreviewState;
typedef struct { HFONT title, heading, body, strong, small; } PrefPopupFonts;
typedef struct {
    bool ask, keys, border, standalone;
    int theme, result, focus, hot, down, sep_y;
    UINT beep;
    HWND owner;
    UINT dpi;
    PrefPopupFonts fonts;
    RECT button[2], title_rc, body;
    const WCHAR *title, *text, *ok_label, *cancel_label;
    const WCHAR (*conflicts)[40];
    RECT list;
    int row_height;
} PrefAlertState;
typedef struct {
    AnnoPrefs draft;
    HWND owner;
    UINT dpi;
    PrefPopupFonts fonts;
    int result, sel_group, sel_idx, focus_area;
    bool keys;
    int hover_kind, hover_group, hover_idx, down_kind, down_group, down_idx;
    bool dragging, drag_trash;
    int drag_dst;
    POINT press_pt, drag_pt;
    RECT card[2], hdr_lbl[2], btn_add[2], btn_del[2], swatch[2][ANNO_PALETTE_MAX], hint_rc, btn_reset, btn_cancel, btn_ok;
    int width, height;
} PrefPalState;
typedef struct {
    COLORREF paper, rail, ink, slate, muted, field, well, selected, card, line, hairline, accent, sel_accent, on_accent, off, danger, nav_icon, chip_done_bg, chip_done_fg;
    HBRUSH paper_brush, rail_brush, field_brush, card_brush, well_brush;
    HDC button_dc;
    HBITMAP button_bitmap;
    DWORD *button_bits;
    int button_w, button_h;
    Pix pix;
    bool painting;
    HFONT title, brand, heading, body, nav_sel, small, small_sel, mono;
    HWND wave, hover, flip, well_hover, well_error;
    Ripple ripple;
    double last_ink, flip_from;
    bool motion, high, dark, key_focus;
} PrefStyle;

extern PrefStyle g_pref_style;
extern PrefDeck g_pref_deck[PG_COUNT];
extern PrefAlertState g_pref_alert;
extern PrefPalState g_pref_pal;
extern HWND g_pref_tip, g_pref_tip_anchor;
extern const WCHAR kPrefTextWidth[], kPrefRowIcon[], kPrefExpanded[];
extern const int kPrefPageIcon[PG_COUNT];
extern const int kPrefGlobalLabels[HK_COUNT];
extern const uint8_t kPrefActionBtns[TB_ACT_COUNT];

/* Inline geometry & color helpers. */
static inline int pref_dip_for(UINT dpi, int value) { return MulDiv(value, dpi ? dpi : 96, 96); }
static inline int pref_dip(HWND h, int value) { return pref_dip_for(GetDpiForWindow(h), value); }
static inline COLORREF pref_tone(COLORREF a, COLORREF b, int alpha)
{
    return RGB((GetRValue(a) * (255 - alpha) + GetRValue(b) * alpha) / 255,
               (GetGValue(a) * (255 - alpha) + GetGValue(b) * alpha) / 255,
               (GetBValue(a) * (255 - alpha) + GetBValue(b) * alpha) / 255);
}
static inline DWORD pref_dib_color(COLORREF c) { return (DWORD)GetRValue(c) << 16 | (DWORD)GetGValue(c) << 8 | GetBValue(c); }
static inline int pref_swatch_rows(HWND h, int width) { return width < pref_dip(h, 400) ? 2 : 1; }
static inline bool pref_is_action_list(HWND h) { return GetDlgCtrlID(h) == PREF_ACTION_LIST; }
static inline int pref_list_count(HWND h) { return pref_is_action_list(h) ? TB_ACT_COUNT : T_LAST; }
static inline int pref_toollist_row_height(HWND h) { return MAXI(1, pref_dip(h, 40)); }

/* settings_style.c */
void pref_palette(void);
void pref_colors(int theme);
HFONT pref_font(HWND window, int size, int weight);
void pref_fonts(HWND h);
void pref_popup_fonts(PrefPopupFonts *f, UINT dpi);
void pref_popup_fonts_free(PrefPopupFonts *f);
void pref_shape(HDC dc, RECT r, int radius, COLORREF color);
void pref_px_shape(float l, float t, float r, float b, float radius, float ring, COLORREF c);
void pref_px_round(float l, float t, float r, float b, float radius, COLORREF c);
void pref_focus_ring(HWND h, HDC dc, RECT box, int radius, COLORREF c);
void pref_px_check(RECT box, float w, COLORREF c);
void pref_px_chevrons(HWND h, int cx, int cy, COLORREF c, bool up);
void pref_ink_wave(HWND h, HDC dc, RECT box, COLORREF bg);
void pref_icon(RECT box, int icon, COLORREF fg);
void pref_skill_chip_labels(WCHAR *done, int done_cap, WCHAR *todo, int todo_cap);
bool pref_is_switch(HWND h);
double pref_switch_position(HWND h, bool on);
void pref_switch_feedback(HWND h, bool on);
void pref_track_key_focus(UINT m, WPARAM w);
bool pref_show_focus(HWND h);
void pref_draw_button(HWND h, HDC dc);
void pref_paint_control(HWND h, HDC target, void (*draw)(HWND, HDC));
LRESULT CALLBACK pref_button_proc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data);

/* settings_controls.c */
void pref_combo_row(HWND h, HDC dc, RECT r, int index, UINT state);
void pref_dropdown_theme(HWND combo, UiDropdownTheme *out);
LRESULT CALLBACK pref_combo_cover_proc(HWND cover, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data);
void pref_fit_combo_cover(HWND h, HWND cover);
LRESULT CALLBACK pref_combo_proc(HWND h, UINT msg, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data);
LRESULT CALLBACK pref_progress_proc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data);
void pref_invalidate_well(HWND eh);
bool pref_well_click_focus(HWND page, POINT pt);
LRESULT CALLBACK pref_edit_proc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data);
LRESULT CALLBACK pref_beautifypreview_proc(HWND h, UINT m, WPARAM wp, LPARAM lp);
LRESULT CALLBACK pref_beautifyswatch_proc(HWND h, UINT m, WPARAM wp, LPARAM lp);

/* settings_layout.c & settings_pages.c */
void pref_look(HWND h, int value);
COLORREF pref_ground(HWND h);
void pref_paint_deck(HWND page, HDC dc);
int pref_compose_page(int which, int width, bool create);

/* settings_palette.c */
bool pref_choose_color(HWND owner, uint32_t init, uint32_t *out);
bool pref_pal_add_color(AnnoPrefs *p, int group, uint32_t rgb);
bool pref_pal_move_color(AnnoPrefs *p, int group, int from, int to);
bool pref_pal_remove_color(AnnoPrefs *p, int group, int idx);
void pref_pal_reset_draft(AnnoPrefs *p);
void pref_pal_edit_swatch(HWND h, int group, int idx);
void pref_pal_add_interactive(HWND h, int group);
bool pref_palette_editor(AnnoPrefs *target);

/* settings_toolbar.c & settings_toolbar_ui.c */
bool pref_apply_toolbar(void);
bool pref_apply_toolbar_key(bool actions, int item, bool custom, TbKey key);
void pref_refresh_toolbar_ui(void);
void pref_toollist_cancel_all(void);
void pref_set_toolbar_tab(int tab);
void pref_toollist_split_tip(bool actions, int item, const WCHAR **name, int *nlen, const WCHAR **sc);
RECT pref_toollist_more_rect(HWND h, RECT row);
RECT pref_toollist_state_rect(HWND h, RECT row);
RECT pref_toollist_key_rect(HWND h, RECT row);
bool pref_toollist_commit_key(HWND h, ToolListState *st, int row, bool custom, TbKey key, bool keep_tip);
bool pref_toollist_try_bind(HWND h, ToolListState *st, int row, UINT mods, UINT vk);
int pref_toollist_hit_part(HWND h, int row, int x);
void pref_reveal_tool_row(HWND h, int row);
void pref_toollist_set_part(HWND h, int row, int part);
LRESULT CALLBACK pref_toollist_proc(HWND h, UINT m, WPARAM wp, LPARAM lp);
void pref_draw_tool_list(HWND h, HDC dc);
void pref_draw_tool_preview(HWND h, HDC dc);
LRESULT CALLBACK pref_toolpreview_proc(HWND h, UINT m, WPARAM wp, LPARAM lp);
LRESULT CALLBACK pref_tooltabs_proc(HWND h, UINT m, WPARAM wp, LPARAM lp);
