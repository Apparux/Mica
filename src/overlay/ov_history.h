/* Past captures, gone through again in the capture overlay (ov_history.c) and kept as files (ov_history_file.c). */
#pragma once
#include "core/common.h"

#define HISTORY_DIR L"History" /* in the folder pictures are saved in */
#define HISTORY_KEEP 10        /* the newest that many are kept */

/* How many records there are; save_dir as in Config. */
int ov_history_count(const WCHAR *save_dir);
/* Deletes the records, and their folder when nothing else is in it. Files of any other name are left alone. */
void ov_history_clear(const WCHAR *save_dir);
/* Waits that long for the record being written (the thread that captures only). */
void ov_history_wait(DWORD ms);

/* Host hook (src/app/main.c). False: past captures are off, or, with keep, this one is not to be kept. */
bool ov_host_history(bool keep, const WCHAR **save_dir);
int ov_host_detect(void); /* DETECT_*: the setting */
