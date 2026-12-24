/* Private shared state, constants, and cross-TU contracts for src/settings/. */
#pragma once
#include "settings/settings.h"
#include "translate/translate.h"
#include "core/config.h"
#include "shared/draw/draw.h"
#include "core/lang.h"
#include "resource.h"
#include "ui/ripple.h"
#include "ui/ui_dropdown.h"
#include "overlay/ov_history.h"
#include "overlay/ov_layout.inc"
#include <commctrl.h>

typedef BOOL(WINAPI *PFN_InitCommonControlsEx)(const INITCOMMONCONTROLSEX *);
typedef HRESULT(WINAPI *PFN_SHGetFolderPathW)(HWND, int, HANDLE, DWORD, LPWSTR);
typedef HINSTANCE(WINAPI *PFN_ShellExecuteW)(HWND, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, INT);
typedef BOOL(WINAPI *PFN_SetWindowSubclass)(HWND, SUBCLASSPROC, UINT_PTR, DWORD_PTR);
typedef LRESULT(WINAPI *PFN_DefSubclassProc)(HWND, UINT, WPARAM, LPARAM);

#define HKM_SETKEY (WM_USER + 10)
#define HKN_BEGIN 1
#define HKN_DONE 2
#define WM_APP_UPD_CHECKED (WM_APP + 20)
#define WM_APP_UPD_PROGRESS (WM_APP + 21)
#define WM_APP_UPD_FETCHED (WM_APP + 22)
#define WM_APP_UPD_DONE (WM_APP + 23)
#define WM_APP_SHOW_PAGE (WM_APP + 24)
#define WM_APP_OCR_PROGRESS (WM_APP + 25)
#define WM_APP_OCR_DONE (WM_APP + 26)
#define WM_APP_SAVE_FAILED (WM_APP + 27)
#define WM_APP_LAYOUT_PAGES (WM_APP + 28)
#define WM_APP_TR_TEST_DONE (WM_APP + 29)
#ifndef PREF_UI_FONT
#define PREF_UI_FONT 3199
#endif
#ifndef P_FONT_LABEL
#define P_FONT_LABEL 3947
#endif
#define PREF_COMBO_COVER 1
#define PREF_PREPARE_TIMER 8572
#define PREF_TIP_TIMER 8573
#define PREF_ALERT_CLASS L"Mica.preferences.alert"
#define PREF_PALETTE_CLASS L"Mica.preferences.palette"

enum { PG_GENERAL, PG_CAPTURE, PG_ANNOTATION, PG_TOOLBAR, PG_PIN, PG_RECORD, PG_PICKER, PG_OCR, PG_TRANSLATE, PG_AGENT, PG_HOTKEYS, PG_ABOUT, PG_COUNT };
enum { PREF_AGENT_SKILL_COUNT = 6 };

typedef struct { int id, type; WCHAR name[96], subtitle[160]; } TrListItem;
typedef struct { const WCHAR *name, *rel_dir; } PrefAgentSkill;
typedef struct { UINT mod, vk; bool rec; HFONT font; } HkField;
typedef struct {
    HINSTANCE inst;
    Config cfg, saved;
    HWND dlg, viewport, page[PG_COUNT], nav[PG_COUNT], scroll_bar;
    WCHAR ini_path[MAX_PATH], shared_path[MAX_PATH], history_path[MAX_PATH], ocr_state[160];
    WCHAR agent_cli_path[MAX_PATH], agent_cli_dir[MAX_PATH], agent_path_state[160], agent_skill_summary[64];
    bool agent_cli_exists, agent_in_path;
    int active_page, last_width, page_width[PG_COUNT], page_height[PG_COUNT];
    SIZE natural_window, page_size;
    UINT natural_dpi;
    int scroll[2], wheel[2], toolbar_tab;
    bool custom;
    PFN_SetWindowSubclass subclass;
    PFN_DefSubclassProc subclass_default;
    int state[HK_COUNT];
    PFN_SHGetFolderPathW folder;
    PFN_ShellExecuteW shell_exec;
    int start_page;
    bool busy, installing, relaunch, reopen, small_download, ocr_busy, ocr_auto, update_auto, update_install_auto, portable;
    WCHAR tag[32], setup[MAX_PATH];
    volatile LONG ocr_cancel;
    POINT at;
    bool tr_modal, tr_is_draft, tr_clear_key, tr_adv_open, tr_testing, tr_loading;
    int tr_default_id, tr_list_count, tr_list_sel, tr_list_hover, tr_list_hover_part;
    unsigned tr_test_gen;
    HANDLE tr_test_cancel;
    TrListItem tr_items[TR_LAST_ID + 2];
    TrService tr_cur;
    WCHAR tr_source[32], tr_target[32], tr_endpoint_preview[512], tr_status[256];
    WCHAR (*ui_font_items)[LF_FACESIZE];
    int ui_font_count, ui_font_rec_end;
} PrefState;

extern PrefState g_pref;
extern const WCHAR kPrefViewport[];
extern const int kPrefTabLabels[PG_COUNT];
extern const int kPrefRecFrameRates[3], kPrefGifFrameRates[2], kPrefShelfMaxPresets[4], kPrefCaptureDelayPresets[7];
extern const PrefAgentSkill kPrefAgentSkills[PREF_AGENT_SKILL_COUNT];

#include "settings/settings_ui_internal.h"

static inline uint8_t *pref_list_order(HWND h) { return pref_is_action_list(h) ? g_pref.cfg.toolbar.action_order : g_pref.cfg.toolbar.order; }
static inline unsigned *pref_list_enabled(HWND h) { return pref_is_action_list(h) ? &g_pref.cfg.toolbar.action_enabled : &g_pref.cfg.toolbar.enabled; }
static inline unsigned *pref_list_folded(HWND h) { return pref_is_action_list(h) ? &g_pref.cfg.toolbar.action_folded : &g_pref.cfg.toolbar.folded; }

#ifdef PREF_TEST
HWND pref_ipc_find(void);
HWND pref_ipc_find_dialog(const WCHAR *mark);
void pref_tr_run(const TrService *s, const WCHAR *text, const WCHAR *source, const WCHAR *target, HANDLE cancel, TrResult *result);
#else
static inline HWND pref_ipc_find(void) { return ipc_find(); }
static inline HWND pref_ipc_find_dialog(const WCHAR *mark) { return ipc_find_dialog(mark); }
static inline void pref_tr_run(const TrService *s, const WCHAR *text, const WCHAR *source, const WCHAR *target, HANDLE cancel, TrResult *result) { tr_run(s, text, source, target, cancel, result); }
#endif
bool pref_agent_home_dir(WCHAR *out, int cap);

/* settings.c */
void pref_notify_daemon(UINT action, LPARAM value);
bool pref_save_settings(void);
bool pref_apply(void);
bool pref_autostart_set(bool on);
bool pref_autostart_on(void);
void pref_select_ui_font_combo(HWND page);
void pref_populate_ui_font(HWND page);
void pref_apply_ui_font_live(void);
void pref_set_language(int lang);
void pref_layout_pages(void);
void pref_select_page(int i);
INT_PTR CALLBACK pref_main_proc(HWND h, UINT m, WPARAM wp, LPARAM lp);
void pref_helper_init(HINSTANCE inst);

/* settings_commands.c */
void pref_populate_page(int i);
void pref_page_command(HWND page, int id, int code, HWND ctl);
INT_PTR CALLBACK pref_page_proc(HWND h, UINT m, WPARAM wp, LPARAM lp);

/* settings_translate.c */
void pref_tr_apply_theme_edits(void);
void pref_tr_test_cancel_now(void);
void pref_tr_init_state(void);
void pref_tr_fill_form(HWND page);
bool pref_tr_read_form(HWND page, TrService *s);
void pref_tr_test_done(void *job_ptr);
void pref_tr_make_default(HWND page, int id);
void pref_tr_select_row(HWND page, int row);
bool pref_tr_handle_command(HWND page, int id, int code, HWND ctl);
LRESULT CALLBACK pref_trlist_proc(HWND h, UINT m, WPARAM wp, LPARAM lp);
void pref_tr_test_feedback(HWND page, const WCHAR *msg);

/* settings_fields.c */
bool pref_is_modifier(UINT vk);
bool pref_ok_without_modifier(UINT vk);
UINT pref_held_mods(void);
void pref_hk_record(HWND h, HkField *f, bool on);
LRESULT CALLBACK pref_hk_proc(HWND h, UINT m, WPARAM wp, LPARAM lp);
void pref_resolve_save_dirs(bool make_save, bool make_rec, WCHAR *dir, WCHAR *rec);
void pref_show_save_dir(void);
void pref_history_ask_clear(void);
void pref_show_rec_dir(void);
void pref_location_expected_text(bool record, WCHAR *out, int cap);
void pref_normalize_location_input(WCHAR *path);
bool pref_commit_location_dir(HWND page, HWND edit, bool revert_on_fail, bool show_error);
void pref_open_in_explorer(HWND anchor, const WCHAR *path, bool select_file);
void pref_show_capture_delay(void);
void pref_show_shelf_options(void);
void pref_show_record_options(void);
void pref_show_names(void);
bool pref_pick_path(HWND owner, WCHAR *out, int cap, bool program, const WCHAR *initial_dir, const WCHAR *title);
void pref_show_hotkeys(void);
void pref_move_page(void);
bool pref_scroll_info(int axis, SCROLLINFO *info);
void pref_scroll_to(int axis, const SCROLLINFO *info, int position);
bool pref_scroll_request(int axis, UINT command);
bool pref_scroll_wheel(UINT message, WPARAM wp);
void pref_reveal_control(HWND control);
LRESULT CALLBACK pref_viewport_proc(HWND h, UINT m, WPARAM wp, LPARAM lp);
LRESULT CALLBACK pref_scrollbar_style(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data);
LRESULT CALLBACK pref_scroll_control(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data);

/* settings_dialogs.c */
INT_PTR CALLBACK pref_apps_proc(HWND h, UINT m, WPARAM wp, LPARAM lp);
INT_PTR CALLBACK pref_shortcuts_proc(HWND h, UINT m, WPARAM wp, LPARAM lp);
void pref_show_help(HWND owner);
void pref_hide_tip(void);
void pref_show_tip(HWND anchor, const WCHAR *msg, bool timed);
void pref_add_tip(HWND page, int field, const WCHAR *text);
int pref_alert(const WCHAR *text, bool ask);

/* settings_workers.c */
void pref_upd_status(const WCHAR *t);
void pref_upd_check(void);
void pref_upd_checked(int state);
void pref_upd_install(void);
void pref_upd_fetched(bool ok);
void pref_upd_done(DWORD code);
void pref_ocr_show(void);
void pref_ocr_install(bool small);
void pref_ocr_done(int result);
void pref_ensure_ini(WCHAR *path);
bool pref_agent_skill_installed(int idx);
bool pref_agent_skill_set(int idx, bool install, WCHAR *file_out, int file_cap);
bool pref_agent_path_edit(bool write, bool add, bool *out_present);
void pref_agent_sync_state(void);
void pref_agent_sync_summary(void);
void pref_agent_refresh_ui(HWND page, bool reflow);
