/* Shared harness and suite declarations for modular preferences regression checks. */
#pragma once
#include "settings/settings_internal.h"
#include "image/image.h"

extern HWND g_test_daemon;
extern bool g_mock_translation;
extern bool g_mock_color_ok;
extern uint32_t g_mock_color_val;
extern const WCHAR *g_alert_file;
extern const WCHAR *g_pal_render_file;
extern int g_pal_script_mode;
extern int g_pal_driven;

void pt_check(bool ok, const char *message);
void pt_pump(void);
void pt_choose(int page, int id, int value);
void pt_click(int page, int id);
bool pt_ctrl_visible(HWND page, int id);
void pt_render_window(HWND window, const WCHAR *name);
void CALLBACK pt_render_alert(HWND window, UINT message, UINT_PTR id, DWORD time);
void CALLBACK pt_drive_palette(HWND window, UINT message, UINT_PTR id, DWORD time);

/* Toolbar row interaction helpers (pref_toolbar.c). */
int pt_action_row(int act);
void pt_tool_tab_click(HWND page, int tab);
void pt_tool_row_set_seg(HWND list, int row, int part);
void pt_tool_row_move_btn(HWND list, int row, bool down);
void pt_tool_row_toggle(HWND list, int row);
void pt_tool_row_fold_toggle(HWND list, int row);
void pt_tool_row_drag(HWND list, int from, int to);
void pt_tool_key(HWND list, UINT vk, bool alt);

/* Modular test suites. */
void pt_check_toolbar(void);
void pt_check_switch_latency(void);
void pt_check_annotation(void);
void pt_check_dropdown(void);
void pt_check_layout(int page, int width);
void pt_check_translate(HWND window);
void pt_check_pages(HWND window, const WCHAR *ini);
