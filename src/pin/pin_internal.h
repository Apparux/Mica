/* Shared only by the pin window, its commands, transforms and renderer. */
#pragma once
#include "pin/pin_text.h"
#include "image/qr.h"

#define PIN_COL_ACCENT  0x2563EBu
#define PIN_COL_THROUGH 0xF59E0Bu
#define WM_PIN_ZOOM_FRAME (WM_APP + 79)
#define PIN_TIMER_LABEL  1
#define PIN_TIMER_REST   2
#define PIN_TIMER_RESCAN 3

typedef enum {
    PIN_XFORM_CW90,
    PIN_XFORM_CCW90,
    PIN_XFORM_FLIP_H,
    PIN_XFORM_FLIP_V
} PinXform;

typedef struct {
    HANDLE clock;
    PTP_WAIT wait;
    double last_ms, end_ms, frame_ms;
    POINT anchor;
    float fx, fy, target;
} PinWheel;

typedef struct {
    uint32_t *px;
    int w, h;
} PinMip;

typedef struct Pin {
    int id;
    int ocr_token; /* monotonic scan token matching PinOcrWire.pin_id; 0 while stale/debouncing */
    HWND hwnd; /* NULL: the window is gone, a save still holds the picture */
    Img img;
    PinMip mip[3]; /* lazily built 1/2, 1/4, 1/8 box-filtered mipmaps for fast smooth downscaling */
    PinText *text;
    QrResult qr;
    bool qr_scanned;
    uint32_t qr_gen;
    void *qr_job;
    bool selecting;
    bool rescan_pending;
    PinPos focus;
    Img scaled_cache;
    Img zoom_buf; /* reused layered surface during interactive wheel/edge zoom */
    const Img *resize_frame; /* borrowed during synchronous resize only */
    bool zoom_layer; /* UpdateLayeredWindow owns presentation until zoom settles */
    bool cache_rough;
    float zoom;
    PinWheel wheel;
    int alpha; /* percent, 10..100 */
    bool top;  /* this pin above other windows, whatever the setting for all of them says */
    bool click_through;
    bool drag;
    int resize_edge; /* bitmask of PIN_EDGE_* during edge/corner resize */
    POINT drag_pt, win_pt;
    RECT win_rc;
    bool esc_down;
    bool rough;    /* fast preview while resizing a large pin */
    bool shelf_over;
    bool hovered;
    bool win11_round;
    bool win11_border;
    DWORD corner_pref;
    uint32_t border_rgb;
    int saving;    /* save dialogs open for this pin */
    RECT label_rc; /* what the label covers; empty: none shows */
    float label_s; /* the scale label_rc was measured at */
    WCHAR label[32];
    struct Pin *next;
} Pin;

typedef struct {
    HINSTANCE inst;
    HWND daemon;
    Pin *list;
    int count;
    int through_count;
    int next_id;
    int next_scan_id;
    bool top_all; /* the setting: every pin above other windows */
    bool live_text, ocr_ready;
    bool frame;   /* the setting: show drop shadow and border */
    bool shelf_enabled;
    int shelf_max;
    int shelf_theme;
    PinText *seed_text;
    int seed_w, seed_h;
    bool qr_enabled;
    QrResult seed_qr;
    bool seed_qr_valid;
    int seed_qr_w, seed_qr_h;
} PinState;

extern PinState g_pin;

/* pin.c */
bool pin_is_active(const Pin *p);
uint32_t pin_border_rgb(const Pin *p);
void pin_layer(Pin *p);
void pin_sync_chrome(Pin *p, bool repaint_outline);
void pin_scan(Pin *p);
void pin_clear_selection(Pin *p);
void pin_stop_wheel(Pin *p);
void pin_set_alpha(Pin *p, int pct);
void pin_layout_label(Pin *p, const WCHAR *text, int cw, int ch);
void pin_flash_label(Pin *p, const WCHAR *text);
void pin_free(Pin *p);

/* pin_ops.c */
void pin_copy(Pin *p);
void pin_copy_selection(Pin *p);
void pin_save(Pin *p);
void pin_reset_view(Pin *p);
void pin_apply_xform(Pin *p, PinXform op);
bool pin_set_through(Pin *p, bool on);
void pin_menu(Pin *p, POINT at);

/* pin_qr.c */
void pin_qr_init(Pin *p, bool allow_seed);
void pin_qr_free(Pin *p);
void pin_qr_on_transform(Pin *p, bool mirrored);
void pin_qr_seed_clear(void);
void pin_qr_shutdown(void);
void pin_qr_menu_append(const Pin *p, HMENU m, int base_cmd);
bool pin_qr_menu_exec(Pin *p, int cmd, int base_cmd);

/* pin_xform.c */
bool pin_img_rotate_90(const Img *src, Img *dst, bool cw);
void pin_img_flip_h(Img *img);
void pin_img_flip_v(Img *img);
RECT pin_rotate_rect(RECT cur, int nw, int nh, RECT work, bool single_mon);

/* pin_paint.c / pin_scale.c / pin_zoom.c */
HFONT pin_label_font(float s, const WCHAR *text);
bool pin_scale_preview(const Img *src, int w, int h);
bool pin_scale_filtered(const Img *src, int w, int h);
bool pin_resample(const Img *src, int w, int h, Img *dst, int left, int top);
void pin_mip_free(Pin *p);
bool pin_resample_fast(Pin *p, int w, int h, uint32_t *dst_px, int dst_stride, int left, int top, int slice_w,
                       int slice_h);
void pin_wheel_input(Pin *p, int delta, POINT anchor);
void pin_wheel_tick(Pin *p);
void pin_wheel_cancel(Pin *p);
void pin_zoom_reset(Pin *p);
void pin_resize_zoom(Pin *p, float z, int x, int y, int w, int h);
void pin_resize(Pin *p, int x, int y, int w, int h, bool frame);
void pin_apply_resize_now(Pin *p, int x, int y, int w, int h, bool frame);
void pin_finish_resize(Pin *p, bool frame);
void pin_apply_alpha(Pin *p);
void pin_clear_stale_rgn(Pin *p);
void pin_paint(Pin *p, bool frame);
