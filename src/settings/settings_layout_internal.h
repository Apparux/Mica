/* Flow layout primitives shared exclusively between settings_layout.c and settings_pages.c. */
#pragma once
#include "settings/settings_internal.h"

typedef struct {
    HWND page;
    int which;
    int left, width;
    int x, w;
    int y, serial, top, rows;
    bool create, card, center;
    HDC measure_dc;
} Flow;

typedef struct {
    int field_id;
    int alt_id;
    int icon;
    bool editable;
    const WCHAR *text;
    int primary_id;
    const WCHAR *primary_label;
    int open_id;
} PrefLocation;

extern const int kPrefGlobalLabels[HK_COUNT];

HWND pref_flow_widget(Flow *f, int id, int kind, const WCHAR *text, int x, int y, int width, int height);
int pref_flow_measured(Flow *f, const WCHAR *text, int width, HFONT font);
int pref_flow_action_width(Flow *f, const WCHAR *label);
void pref_flow_card_open(Flow *f);
void pref_flow_card_close(Flow *f);
int pref_flow_row(Flow *f);
HWND pref_flow_text_at(Flow *f, int id, int kind, const WCHAR *text, int x, int w, int y, int h, int lines);
void pref_flow_line_text_help(Flow *f, int id, const WCHAR *text, int minimum, int hint);
void pref_flow_line_switch(Flow *f, int id, const WCHAR *label, int hint);
void pref_flow_line_chip_icon(Flow *f, int id, int icon, const WCHAR *label);
void pref_flow_line_pair(Flow *f, int label, int label_kind, const WCHAR *text, int id, int kind, const WCHAR *value);
void pref_flow_line_pair_text(Flow *f, int label, const WCHAR *text, int id, int kind);
void pref_flow_line_pair_text_help(Flow *f, int label, const WCHAR *text, int id, int kind, int hint);
void pref_flow_line_radio(Flow *f, int id, const WCHAR *text);
void pref_flow_line_link(Flow *f, int id, const WCHAR *text);
int pref_flow_button_height(Flow *f, const WCHAR *text, int width);
void pref_flow_line_check_action(Flow *f, int check_id, const WCHAR *label, int btn_id, const WCHAR *btn_label, int hint);
void pref_flow_line_buttons(Flow *f, int first, const WCHAR *one, int second, const WCHAR *two);
void pref_flow_line_location(Flow *f, const PrefLocation *loc);
void pref_flow_line_input_apply(Flow *f, int field, int apply);
void pref_flow_line_progress(Flow *f, int id);
void pref_flow_line_tool_list(Flow *f, int id, int count);
void pref_flow_line_row_action(Flow *f, int text_id, const WCHAR *text, int tint, int btn_id, const WCHAR *btn_label, int btn_look);
void pref_flow_line_edit_well(Flow *f, int label_id, const WCHAR *label, int edit_id, int edit_kind);
void pref_flow_line_multi_well(Flow *f, int edit_id, int height_dip);
void pref_flow_line_kv_text(Flow *f, int label_id, const WCHAR *label, int val_id, const WCHAR *val, int val_tint);
void pref_flow_line_buttons_row(Flow *f, const int *ids, const WCHAR *const *labels, const int *looks, int count, int left_text_id, const WCHAR *left_text);
void pref_flow_footnote(Flow *f, int id, int minimum);
void pref_flow_head_help(Flow *f, const WCHAR *text, int hint);
void pref_flow_head(Flow *f, const WCHAR *text);
void pref_flow_about_line(Flow *f, int id, int kind, const WCHAR *text, int tint);
