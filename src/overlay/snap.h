/* The elements under the mouse while an area is chosen (DETECT_ELEMENTS). Called by the
 * capture (ov_*.S), on its thread. */
#pragma once
#include "core/common.h"

void snap_begin(void);                       /* choosing begins, the overlay is on the screen: a session and its thread */
void snap_end(void);                         /* choosing is over: the session ends, nothing waits for its thread */
void snap_update(void);                      /* O.chain, O.level and O.hl for where the mouse is */
void snap_remember(void);                    /* the wheel chose O.hl */
void snap_edit_follow(POINT cur);            /* warm UIA cache while hovering in PH_EDIT (never touches O.hl/O.chain) */
bool snap_query_rect(POINT cur, RECT clip, RECT *out); /* smallest detected rect enclosing cur, clipped to clip (>= 2x2) */
