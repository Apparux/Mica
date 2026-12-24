/* Private to ov_history.c and ov_history_file.c. */
#pragma once
#include "capture/shot.h"
#include "overlay/ov_history.h"
#include "shared/history/history.h"

/* The records' names, newest first; the number of them, cap at most. */
int history_list(const WCHAR *save_dir, uint64_t *id, int cap);
/* Writes a record on a thread of its own. Takes what meta and px hold. */
void history_write(const WCHAR *save_dir, Blob *meta, HistoryPx *px, int n);
/* Reads one made on that layout, as history_unpack does. */
bool history_read(const WCHAR *save_dir, uint64_t id, const Blob *layout, Blob *meta, Img *px, int n);
