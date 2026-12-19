/* Corner notices, centered helper toasts, and interactive corner cards. */
#pragma once
#include "core/common.h"

enum { UPD_ACT_INSTALL = 1, UPD_ACT_SKIP = 2 };

void notice_set_center(POINT at);
void notice_show(const WCHAR *line, const WCHAR *more, int stay_ms);
void notice_hide(void);
bool notice_visible(void);

void notice_corner(const WCHAR *line, const WCHAR *path, POINT on_monitor, int stay_ms);
void notice_corner_text(const WCHAR *line, const WCHAR *more, POINT on_monitor, int stay_ms);
void notice_record_saved(const WCHAR *path, int duration_ms, POINT on_monitor, bool copied);
void notice_update(const WCHAR *tag, HWND daemon);
void notice_update_hide(void);
void notice_wait(void);
