/* Delayed screenshot countdown timer and top-center circular HUD. */
#pragma once
#include "core/common.h"

typedef void (*DelayCallback)(bool cancelled, void *ctx);

bool delay_start(HWND daemon, int seconds, bool show_ui, DelayCallback cb, void *ctx);
void delay_cancel(void);
void delay_trigger_now(void);
bool delay_active(void);
bool delay_is_ui(void);
int delay_remaining_sec(void);
