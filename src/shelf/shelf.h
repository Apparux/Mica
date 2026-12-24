/* Top-edge Pin Shelf: temporary image storage bar with drag-out and unpin. */
#pragma once
#include "core/common.h"

#ifndef SHELF_CLASS
#define SHELF_CLASS         L"Mica.shelf"
#endif
#ifndef SHELF_EDGE_CLASS
#define SHELF_EDGE_CLASS    L"Mica.shelf.e"
#endif
#ifndef SHELF_PREVIEW_CLASS
#define SHELF_PREVIEW_CLASS L"Mica.shelf.p"
#endif
#ifndef SHELF_MUTEX
#define SHELF_MUTEX         L"Local\\Mica.shelf"
#endif
#ifndef SHELF_READY_EVENT
#define SHELF_READY_EVENT   L"Local\\Mica.shelf.ready"
#endif

/* Daemon -> --shelf IPC over WM_COPYDATA. */
#define IPC_SHELF_ADD_PIXELS 0x4C534E10u /* ShelfPixWire */
#define IPC_SHELF_CONFIG     0x4C534E11u /* ShelfConfigWire */
#define IPC_SHELF_TOGGLE     0x4C534E12u /* no payload */
#define IPC_SHELF_PIN_DRAG   0x4C534E13u /* ShelfDragWire */

#define SHELF_DIR L"Shelf" /* the pictures, in the folder pictures are saved in (config_keep_dir) */

void shelf_sync_config(bool enabled, const WCHAR *save_dir, int max_items, int theme, bool once);
void shelf_shutdown(void);
void shelf_toggle(bool enabled, int max_items, int theme);
bool shelf_add_pixels(const uint32_t *px, int stride, int w, int h, bool auto_peek,
                      bool enabled, int max_items, int theme);
bool shelf_pin_drag_check(POINT screen_pt, const RECT *pin_rc, bool dragging, bool enabled);
int shelf_main(HINSTANCE inst, int argc, WCHAR **argv);
