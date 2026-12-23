/* Mica - lightweight screenshot tool. Shared declarations. */
#pragma once

#include "shared/base.h"

#define MICA_VERSION L"2.3.0"

#ifndef DAEMON_CLASS
#define DAEMON_CLASS L"Mica.daemon"
#endif
#ifndef DAEMON_MUTEX
#define DAEMON_MUTEX L"Local\\Mica.daemon"
#endif

/* IPC over WM_COPYDATA. Request payload: cwd, then argv, separated by IPC_SEP. */
#define IPC_REQ   0x4C534E01u
#define IPC_REPLY 0x4C534E02u
#define IPC_DONE  0x4C534E03u /* the answer that was pending: '0' + the exit code, then the text */
#define IPC_PIN   0x4C534E04u /* bounded image payload, owned and validated by pin.c */
#define IPC_PRIVACY 0x4C534E05u /* snapshot serial followed by selection-relative rectangles */
#define IPC_PIN_OCR 0x4C534E06u /* character positions for a live pin */
#define IPC_OV_OCR  0x4C534E07u /* character positions for the live capture selection */
#define IPC_BASE  0x1000 /* WM_COPYDATA result = IPC_BASE + exit code */
#define IPC_PENDING (IPC_BASE + 256) /* WM_COPYDATA result: the answer comes later, as IPC_DONE to the reply window */
#define IPC_SEP   L'\x1F'

/* Exit codes shared by the CLI and the daemon. */
enum {
    EXIT_OK = 0,
    EXIT_FAIL = 1,
    EXIT_USAGE = 2,
    EXIT_NOT_RUNNING = 3,
    EXIT_NOTHING = 4,
    EXIT_HOTKEY = 5,
    EXIT_CANCELLED = 6, /* capture cancelled, or translation interrupted by Ctrl+C */
    EXIT_TIMEOUT = 7,   /* --wait --timeout expired */
    EXIT_FORBIDDEN = 8, /* headless CLI capture disabled in preferences */
};

/* Private window messages of the daemon window. */
#define WM_APP_GPU_READY (WM_APP + 1) /* lParam = GpuState* built on a worker thread */
#define WM_APP_OCR_THEN (WM_APP + 4)  /* a capture started for its text has its selection: wParam = 1 show it, 2 copy it, 3 translate it */
/* wParam 0: a capture of `capture` closed (capture_closing); 1: something a once process waits for ended (main.c) */
#define WM_APP_CAPTURE_END (WM_APP + 8)
#define WM_APP_UPDATE_ACTION (WM_APP + 10) /* wParam: UPD_ACT_INSTALL (1) or UPD_ACT_SKIP (2) */
#define WM_APP_PIN_THROUGH (WM_APP + 11)   /* wParam: 1 enter (lParam=WCHAR[40] hotkey out), 0 leave; returns PIN_UNLOCK_* */
enum { PIN_UNLOCK_HOTKEY = 1, PIN_UNLOCK_TRAY = 2 };
#define WM_APP_QR_READY (WM_APP + 12)      /* wParam: QR_DRAIN_OV, QR_DRAIN_PIN, or QR_DRAIN_OV_LAYOUT */
enum { QR_DRAIN_OV = 0, QR_DRAIN_PIN = 1, QR_DRAIN_OV_LAYOUT = 2 };

/* Memory, geometry, strings and pictures: shared/base.h. */

/* ---- util.c ---------------------------------------------------------- */
#define wcs_dup u16_dup
void str_addf(Str *s, const WCHAR *fmt, ...); /* wvsprintfW: no floats, <= 1024 chars */
void str_add_ms(Str *s, double ms);           /* "12.3" */
void str_add_quoted(Str *s, const WCHAR *a);  /* one command-line argument, MSVC quoting */
bool spawn_inheriting(const WCHAR *exe, WCHAR *cmd, const STARTUPINFOW *si, const HANDLE *h, int n,
                      PROCESS_INFORMATION *pi); /* util.c */

/* ---- role_exe.c ------------------------------------------------------ */
bool app_exe(WCHAR *exe, int cap);    /* this program's file: Mica.exe in a helper too, whatever name it runs under */
/* The file to start a helper with that switch ("--ocr") from: Mica.exe, or a name of its own for the same file. */
bool helper_exe(const WCHAR *mode, WCHAR *exe, int cap);
const WCHAR *helper_exe_name(int i);  /* the i-th of those names (one can come twice), NULL after the last */

/* ---- ipc.c (client side, shared by Mica.exe and Mica.com) --------------- */
HWND ipc_find(void);
HWND ipc_find_dialog(const WCHAR *mark); /* the open dialog carrying that mark (settings.h), or NULL */
bool ipc_close(HWND w);                  /* tells a Mica window to close, with what is in front; false: it cannot be told */
/* Run a command in the daemon. Returns its exit code, -1 if it could not be reached, -2 if it quit before an
 * answer that was pending (`capture --wait`) came, or -3 if `--timeout` expired while waiting. */
int ipc_call(HWND daemon, int argc, WCHAR **argv, Str *reply);

#ifndef SETUP
typedef struct {
    HWND hwnd;
    DWORD pid;
    RECT rc;
    bool active;
    bool minimized;
    WCHAR title[256];
    WCHAR process[MAX_PATH];
} WinInfo;
int win_enum(WinInfo **out); /* visible top-level windows in Z-order; caller frees *out with mem_free */
bool win_rect(HWND w, RECT *rc);
bool wcs_icontains(const WCHAR *haystack, const WCHAR *needle);
#endif

/* Split a command line with the MSVC rules (no shell32 needed). */
WCHAR **cmdline_split(const WCHAR *cmd, int *argc);
bool arg_eq(const WCHAR *a, const WCHAR *b); /* case-insensitive */

/* DPI scale (1.0 = 96 dpi) of the monitor containing a screen point. */
float dpi_scale_at(POINT pt);
float dpi_scale_of(HMONITOR mon);
/* Shrink and move a window into its monitor's work area, less margin pixels on each side.
 * suggested: the rectangle of WM_DPICHANGED; NULL after a display change. */
void window_fit_work(HWND h, const RECT *suggested, int margin);
/* Advanced color (HDR, or Windows 11's color management of an SDR display) active on the
 * display with this GDI device name (\\.\DISPLAY1, up to 32 characters)? false if unknown. */
bool advanced_color_on(const WCHAR *device);

#if !defined(CONSOLE) && !defined(SETUP)
/* Hollow border window outside the target rect (scroll.c, rec.c). */
void win_set_hollow_rgn(HWND hwnd, int w, int h, int t);
HWND win_make_frame(const WCHAR *cls, RECT rc, int t, DWORD extra_ex);
void win_move_frame(HWND hwnd, RECT rc, int t);
/* Resolve THEME_AUTO / THEME_LIGHT / THEME_DARK against Windows dark mode. */
bool theme_is_dark(int theme_setting);
/* Clipboard CF_HDROP single-file copy & dynamic shell32 helpers. */
bool clip_put_file(HWND owner, const WCHAR *path);
bool shell_open(const WCHAR *file, const WCHAR *params);
bool shell_reveal_file(const WCHAR *path);
extern volatile LONG g_log_enabled;
void log_configure(const WCHAR *path, bool enabled);
void log_writef(const char *tag, const char *fmt, ...);
void log_ov_key(int vk, int ctrl, int shift, int phase_te);
void log_ov_btn(int id, int phase);
void log_ov_finish(int act, int phase, int waiting);
void log_ov_cancel(int phase);
#define LOGF(tag, fmt, ...) do { if (g_log_enabled) log_writef((tag), (fmt), ##__VA_ARGS__); } while (0)
#endif
