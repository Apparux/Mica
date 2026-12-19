/* Private state, timers, IPC structs, and cross-TU prototypes shared across Mica.exe (src/app/). */
#pragma once
#include "core/common.h"
#include "core/config.h"
#include <shellapi.h>

#define WM_APP_TRAY (WM_APP + 2)
#define WM_APP_SETTINGS_DONE (WM_APP + 3)
#define WM_APP_ALSO_FAILED (WM_APP + 6)
#define EXIT_PENDING (IPC_PENDING - IPC_BASE) /* cmd_run: the answer comes when the capture is over */
#define WM_APP_REC_DONE (WM_APP + 7) /* wParam 1: the helper could not be started; else lParam = RecDone* */
#define TIMER_MENU_CAPTURE 1
#define TIMER_MENU_PRIVACY 9
#define TIMER_UPDATE 2
#define TIMER_UPDATE_IDLE 10
#define TIMER_THEME 3 /* a theme that changed during a capture waits for its end */
#define TIMER_FRONT 4 /* the window in front, looked at again (front_check) */
#define TIMER_TRAY_RECORD 8
#define UPDATE_FIRST_MS (15 * 1000)           /* first check 15 s after start */
#define UPDATE_RETRY_MS (30 * 60 * 1000)      /* retry sooner when network check failed */
#define UPDATE_EVERY_MS (3 * 60 * 60 * 1000)  /* then every 3 hours */

typedef struct {
    UINT mod, vk;
    bool ok;
    WCHAR text[40];
} Hotkey;

typedef struct {
    UINT mod[HK_COUNT], vk[HK_COUNT];
    bool set[HK_COUNT];
    int backend; /* 0 keep, 1 dxgi, 2 gdi */
} StartOpts;

typedef BOOL(WINAPI *PFN_ShellNotify)(DWORD, PNOTIFYICONDATAW);

typedef struct {
    HINSTANCE inst;
    HWND hwnd;
    Hotkey hk[HK_COUNT];
    Config cfg;          /* effective settings (ini, then command-line overrides) */
    bool tray_on;
    NOTIFYICONDATAW nid;
    HICON icon;
    UINT wm_taskbar;     /* "TaskbarCreated": Explorer restarted */
    PFN_ShellNotify notify;
    HANDLE settings;     /* the preferences helper process while it is open */
    bool update_timer;        /* an automatic update check is scheduled */
    bool update_card_pending; /* wait for capture/recording to finish before showing card */
    bool update_auto_pending; /* wait for idle before silent auto-update */
    bool update_auto_running; /* `--update-auto` helper is active */
    WCHAR update_avail[32];      /* newer release available for tray tip/menu */
    WCHAR update_announced[32];  /* newer release already shown in the corner card */
    WCHAR update_auto_failed[32]; /* last failure: only a fresh check may queue this tag again */
    HWINEVENTHOOK watch[2]; /* the window in front changed (watch_apply) */
    HWND front;          /* that window, as last seen */
    int aside;           /* the hotkeys are released for it: 1 its program is listed, 2 it fills its screen */
    bool hk_disabled;    /* user paused all global hotkeys from the tray menu */
    bool once;           /* opened for one capture: no hotkeys, no tray icon, and it quits when all is done (once_check) */
    bool cli_once;       /* started with --once: always quits when done, regardless of config */
    bool opened_capture; /* started manually under open_capture (or Shift+open): D.once tracks open_capture && !open_capture_hotkeys */
    volatile LONG helpers; /* files of also_save whose helper process is not started yet */
} Daemon;

/* One capture opened by `capture` without --rect/--full/--window, from then until it and what it began
 * (a save dialog, a long screenshot) are over: phase is CAP_NONE again then. */
enum { CAP_NONE, CAP_DELAY, CAP_OPEN, CAP_CLOSED, CAP_LONG };

typedef struct {
    int phase;
    int how;                  /* END_*: what came of it so far */
    RECT r;                   /* the selection on the screen; empty when none was made */
    bool clip, pin, folder;   /* the outputs asked for in place of the copy: also out, a file or a folder */
    bool json, rgba;
    bool has_beautify, has_beautify_pad, has_beautify_frame;
    BeautifyPrefs beautify;
    bool saved, copied, pinned;
    int max_width;
    WCHAR out[MAX_PATH * 2];
    WCHAR file[MAX_PATH * 2]; /* the file written, or that could not be */
    HWND waiter;              /* the reply window of `capture --wait` */
} CaptureCtx;

typedef struct {
    HWND waiter;
    bool pending;
    bool has_rect, has_out, folder, clip, pin, json;
    bool has_beautify, has_beautify_pad, has_beautify_frame;
    BeautifyPrefs beautify;
    RECT sr;
    int mon_idx, max_width;
    WCHAR win_spec[256];
    WCHAR mon_spec[16];
    WCHAR out[MAX_PATH * 2];
} HeadlessDelayCtx;

typedef struct {
    HWND waiter;
    bool json;
    bool pending;
} PickCtx;

enum {
    TM_CAPTURE = 1,
    TM_DELAY_DEF,
    TM_DELAY_3,
    TM_DELAY_5,
    TM_DELAY_10,
    TM_DELAY_CANCEL,
    TM_PIN,
    TM_PICK,
    TM_RECORD,
    TM_RULER,
    TM_EDGE_RULER,
    TM_EDGE_CROSS,
    TM_TOGGLE,
    TM_CLOSE_PINS,
    TM_UNTHROUGH_PINS,
    TM_DISABLE_HK,
    TM_UPDATE,
    TM_SETTINGS,
    TM_HELP,
    TM_EXIT,
    TM_REC_PAUSE,
    TM_REC_RESUME,
    TM_REC_END,
    TM_TRANSLATE,
    TM_TRANSLATE_CLIP,
    TM_TRANSLATE_CAPTURE,
    TM_PRIVACY,
    TM_SHELF_TOGGLE,
    TM_SHELF_ADD
};

extern Daemon D;
extern CaptureCtx K;
extern HeadlessDelayCtx HD;
extern PickCtx PK;
extern volatile LONG g_rec_busy;

/* main.c */
void hotkey_apply(int id, UINT mod, UINT vk);
bool hotkeys_ok(void);
void hotkeys_retry(void);
void watch_apply(void);
void apply_start(const StartOpts *so);
bool run_helper(const WCHAR *args, bool quiet);
void reload(void);
void release_hotkeys(void);
int hotkey_state(int id);
bool pin_through_hotkey_active(void);

/* daemon_tray.c */
bool tray_wanted(const Config *c);
void tray_add(void);
void tray_remove(void);
void tray_refresh_tip(void);
void tray_handle_event(WPARAM wp, LPARAM lp);
void tray_timer_record(void);

/* daemon_ipc_parse.c */
extern const WCHAR *kHkOpts[HK_COUNT + 1];
const WCHAR *opt_val(int argc, WCHAR **argv, const WCHAR *name);
bool opt_has(int argc, WCHAR **argv, const WCHAR *name);
bool args_valid(int argc, WCHAR **argv, const WCHAR *const *flags, const WCHAR *const *opts, int positional, Str *out);
bool parse_ints(const WCHAR *s, int *v, int n);
bool parse_pos_int(const WCHAR *s, int lo, int hi, int *out);
bool resolve_path(const WCHAR *cwd, const WCHAR *file, WCHAR *out, int cap);
bool out_path(const WCHAR *cwd, const WCHAR *file, WCHAR *out, int cap, bool *folder);
bool start_opts_parse(int argc, WCHAR **argv, StartOpts *so, Str *err);
bool make_temp_png(WCHAR *out, int cap);
bool monitor_rect(int idx, RECT *rc);
int resolve_window(const WCHAR *spec, bool json, Str *out, RECT *rc);
void status_text(Str *out);
void json_err(Str *out, int code, const WCHAR *kind, const WCHAR *msg);
void status_json(Str *out);
void wrap_json_err(int code, Str *out);
void send_ipc_done(HWND waiter, int code, const WCHAR *text, int len);

/* daemon_ipc.c */
bool img_scale_max_width(Img *im, int max_w);
void open_capture(void);
int cmd_run(int argc, WCHAR **argv, const WCHAR *cwd, Str *out);
LRESULT ipc_handle(HWND h, HWND reply, const COPYDATASTRUCT *cd);

/* daemon_capture.c */
void pin_clipboard(void);
bool shell_folder(int csidl, WCHAR *dir);
void quick_capture(void);
void also_failed(void);
int quick_save(const WCHAR *arg);
bool folder_file(WCHAR *path, POINT at);
void capture_end(int how, const uint32_t *px, int w, int h);
bool start_gui_delay(int seconds);
void once_check(void);
bool once_busy(void);
void update_schedule(const Config *c);
bool update_is_idle(bool check_input);
void update_notify(const WCHAR *tag);
void update_auto_failed(const WCHAR *tag);
void update_idle_tick(void);
void update_action(WPARAM wp);
void rec_message(WPARAM failed, LPARAM lp);
