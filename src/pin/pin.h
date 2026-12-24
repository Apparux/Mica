/* Pinned images: borderless topmost windows. */
#pragma once
#include "core/common.h"

struct PinText;
struct QrResult;

bool pin_init(HINSTANCE inst, HWND daemon);
/* Takes ownership of img. at_cursor: center on the cursor and shrink to fit the monitor;
 * otherwise the top-left goes to (x, y) at 100%. */
bool pin_add(Img *img, int x, int y, bool at_cursor);
int pin_add_id(Img *img, int x, int y, bool at_cursor, RECT *out_rc);
bool pin_close_id(int id);
void pin_list(bool json, Str *out);
/* helper -> daemon; does not change the clipboard or write a file. at: the pin's top-left, or NULL for the cursor */
bool pin_send(const Img *img, const POINT *at);
bool pin_receive(const COPYDATASTRUCT *data); /* daemon side, validates the image before pin_add */
void pin_also_save(int x, int y); /* right after pin_add pinned a capture at (x, y): also_save for its picture */
void pin_toggle_all(void);
void pin_top_all(bool on); /* the setting: every pin above other windows; off, only those switched on by themselves */
void pin_set_frame(bool on); /* the setting: show drop shadow and border on pinned windows */
void pin_set_live_text(bool on);
void pin_ocr_available(void);
bool pin_text_apply(int pin_id, const void *wire, size_t size);
void pin_seed_next_text(struct PinText *text, int w, int h);
void pin_qr_set_enabled(bool on);
void pin_qr_drain(void);
void pin_seed_next_qr(struct QrResult *res, bool scanned, int w, int h);
/* keep_closed: what the user closes goes to the shelf, as copied and saved captures do */
void pin_set_shelf(bool enabled, bool keep_closed, int max_items, int theme);
bool pin_any_visible(void);
bool pin_any_through(void);
void pin_unthrough_all(void);
void pin_through_hotkey(void);
void pin_close_all(void);
void pin_dismiss_all(void); /* the user closes them: see pin_set_shelf */
int pin_count(void);
