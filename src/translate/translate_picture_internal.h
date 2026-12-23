/* Private state and UI helpers shared by src/translate/translate_picture*.c. */
#pragma once
#include "translate/translate_picture.h"
#include "core/lang.h"
#include "shared/draw/draw.h"
#include <math.h>

#define LAYER_CLASS L"Mica.trlayer"
#define WM_CARD_DONE (WM_APP + 72)
#define TIMER_SPIN 1
#define TIMER_FADE 2
#define CARD_W 400.f /* sizes in 96-DPI units */
#define CARD_MAX_W 560.f
#define HEAD_H 52.f
#define SEG_H 44.f
#define STATUS_H 28.f
#define FOOT_H 58.f
#define BODY_MIN 84.f
#define BODY_MAX 300.f
#define PAD 16.f

enum {
    K_NONE, K_SOURCE, K_SWAP, K_TARGET, K_FOLD, K_CLOSE, K_SERVICE, K_ORIGINAL, K_RESULT,
    K_COPY_IMAGE, K_PIN, K_SAVE, K_COPY_TEXT, K_SCROLL, K_RETRY, K_COUNT
};

typedef struct {
    HANDLE cancel;
    TrService service;
    WCHAR source[32], target[32];
    TrPicture *picture;
    TrResult result;
    Img image;
} CardJob;

typedef struct {
    uint32_t bg, well, well_border, ink, muted, hair, fill, hover, down;
    uint32_t accent, accent_hover, accent_down, on_accent, pill, error, ok;
    uint32_t badge_bg, badge_fg, badge_border, sb;
} TrCardTone;

typedef struct {
    HWND hub, card, layer, edit, owner;
    WNDPROC edit_proc;
    RECT at; /* the selection on the screen */
    POINT press;
    bool collapsed, dragging, moved;
    float s;
    const TrCardTone *c;
    HBRUSH well_brush;
    HFONT body, label, strong, small;
    int line_h;
    Img canvas;
    RECT hit[K_COUNT];
    RECT seg_track, well_rc, status_rc;
    RECT sb_track, sb_thumb;
    int w, hover, down, spin, alpha, jobs, sb_drag_off, sb_wheel;
    bool original, paused, busy, ok, error, sb_on, sb_drag, high_contrast;
    TrPicture *picture;
    Img image; /* the translated picture: none while translating, or when it could not be laid out */
    Str text;
    CardJob *job;
    int service_id, retry_id;
    WCHAR source[32], target[32], service[96], status[256];
} TrCardState;

extern TrCardState g_tr_card;

static inline int tr_card_cp(float v) { return (int)lroundf(v * g_tr_card.s); }
static inline COLORREF tr_card_cref(uint32_t c) { return RGB(c >> 16 & 255, c >> 8 & 255, c & 255); }
static inline uint32_t tr_card_sys_rgb(int idx)
{
    COLORREF sc = GetSysColor(idx);
    return ((uint32_t)GetRValue(sc) << 16) | ((uint32_t)GetGValue(sc) << 8) | GetBValue(sc);
}
static inline bool tr_card_shown(void) { return g_tr_card.card && IsWindowVisible(g_tr_card.card); }
static inline bool tr_card_image_ready(void) { return g_tr_card.picture && g_tr_card.image.px && !g_tr_card.busy; }
static inline const Img *tr_card_shown_image(void)
{
    return g_tr_card.original ? &g_tr_card.picture->original : &g_tr_card.image;
}
static inline int tr_card_code_index(const WCHAR *code)
{
    return tr_code_index(code);
}
static inline bool tr_card_key_enabled(int k)
{
    switch (k) {
    case K_ORIGINAL:
    case K_RESULT:
    case K_COPY_IMAGE:
    case K_PIN:
    case K_SAVE: return tr_card_image_ready();
    case K_COPY_TEXT: return g_tr_card.text.n > 0 && !g_tr_card.busy;
    case K_SWAP: return tr_card_code_index(g_tr_card.source) > 0;
    case K_SCROLL: return g_tr_card.sb_on;
    case K_RETRY: return g_tr_card.retry_id >= 0 && !g_tr_card.busy;
    default: return k != K_NONE;
    }
}

void tr_card_theme_init(bool dark);
void tr_card_fonts_make(void);
void tr_card_scroll_sync(void);
void tr_card_scroll_wheel(WPARAM wp);
void tr_card_set_edit_text(const WCHAR *txt);
void tr_card_fit(bool beside);
void tr_card_layer_show(void);
void tr_card_paint(HWND h);
