/* Internal helpers and subcommand entry points shared across Mica.com (src/app/cli*.c). */
#pragma once
#include "core/common.h"

/* cli.c: console I/O, arg parsing, temp paths, helper/daemon runners */
void cli_print(const WCHAR *s, bool err);
void cli_print_fail(bool json, int code, const WCHAR *kind, const WCHAR *msg);
bool cli_parse_pos_int(const WCHAR *s, int lo, int hi, int *out);
bool cli_parse_signed_int(const WCHAR *s, int lo, int hi, int *out);
bool cli_parse_rect_arg(const WCHAR *s, RECT *out);
bool cli_parse_point_arg(const WCHAR *s, POINT *out);
bool cli_make_temp_file(const WCHAR *prefix, const WCHAR *ext, WCHAR *out, int cap);
bool cli_resolve_out(const WCHAR *out_arg, bool temp, const WCHAR *prefix, const WCHAR *ext, WCHAR *out, int cap);
bool cli_exe_path(WCHAR *exe, int cap);
bool cli_capture_allowed(void);
int cli_spawn_helper_pipe(const WCHAR *args, Str *stdout_text, DWORD wait_ms);
bool cli_ocr_ready(void);
int cli_run_daemon_cmd(int ac, WCHAR **av, bool is_start, bool once, bool json, Str *reply);
bool cli_extract_json_str(const WCHAR *json_text, const WCHAR *ptr, Str *out);

/* cli_inspect.c: monitors, windows, OCR, region resolution, privacy */
int cli_resolve_region(bool full, const WCHAR *monitor, const WCHAR *window, const WCHAR *rect_s, bool json,
                       RECT *out_rc, HWND *out_window);
int cli_cmd_monitors(int ac, WCHAR **av, bool json);
int cli_cmd_windows(int ac, WCHAR **av, bool json);
int cli_cmd_ocr(int ac, WCHAR **av, bool json);
int cli_cmd_privacy(int ac, WCHAR **av, bool json);
int cli_cmd_capture_privacy(int ac, WCHAR **av, bool json);

/* cli_ops.c: record, annotate, scroll, update */
int cli_cmd_record(int ac, WCHAR **av, bool json);
int cli_cmd_annotate(int ac, WCHAR **av, bool json);
int cli_cmd_scroll(int ac, WCHAR **av, bool json);
int cli_cmd_update(int ac, WCHAR **av, bool json);
