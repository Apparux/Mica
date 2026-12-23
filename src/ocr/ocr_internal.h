/* Private IPC, helper state, and panel declarations shared across src/ocr/. */
#pragma once
#include "ocr/ocr.h"
#include "shared/ocr/privacy.h"
#include "shared/ocr/pin_text.h"
#include "translate/translate_picture.h"

#define PANEL_CLASS L"Mica.text"
#define HUB_CLASS L"Mica.ocr"
#define HELPER_IDLE_MS 30000 /* how long a helper with nothing to do stays */
#define MODEL_IDLE_MS 3000    /* how long it keeps the models loaded after the last picture */

enum { OP_PANEL = 1, OP_COPY, OP_HIDE, OP_TRANSLATE, OP_PAUSE, OP_RESUME, OP_PRIVACY, OP_PIN_OCR, OP_PIN_CANCEL, OP_OV_OCR, OP_OV_CANCEL, OP_WARM };

typedef struct {
    uint32_t op;
    int32_t w, h;   /* the picture */
    uint64_t map;   /* its file mapping, a handle of the helper's own */
    RECT at;        /* what it shows, on the screen: the panel goes beside it, a notice into its middle */
    uint64_t owner; /* OP_PANEL, OP_TRANSLATE: the window the panel or the card belongs to */
    uint32_t serial;
    int32_t pin_id;
    float screen;
    bool whole_line;
    HWND reply;     /* daemon that owns this capture, including a --once instance */
} Wire;

#define WM_APP_JOB (WM_APP + 1)  /* lParam = Wire*, from the pipe */
#define WM_APP_DONE (WM_APP + 2) /* lParam = Result*, from the reading thread */
#define WM_APP_EOF (WM_APP + 3)  /* the background program closed the pipe, or is gone */
#define TIMER_IDLE 1
#define TIMER_SLOW 2 /* reading takes long enough to say so */
#define TIMER_UNLOAD 3
#define ID_COPY 10
#define ID_TABLE 11
#define ID_EDIT 12
#define ID_MD 13
#define ID_CLOSE 14
#define PANEL_HEAD_H 46.f
#define PANEL_FOOT_H 52.f
#define PANEL_PAD 14.f

typedef struct {
    uint32_t bg, border, hair, well, well_border, md_bg, md_ink, ink, muted;
    uint32_t accent, accent_hover, accent_down, on_accent;
    uint32_t pill_bg, pill_border, pill_fg, sec_bg, sec_hover, sec_down;
} OcrPal;

typedef struct {
    Wire wire;
    bool good, table;
    Str plain, tab; /* the text line by line, and as a table when it is one */
    Img image; OcrOut layout;
    PrivacyMasks *masks;
    int mask_count;
    PinOcrWire *pin;
    size_t pin_size;
    WCHAR why[160];
} Result;

typedef struct {
    HWND hub;
    HWND panel, edit, copy, table, translate, close_btn, hover_btn;
    WNDPROC btn_proc[5];
    HWND btn_hwnd[5];
    TrPicture *picture;
    HFONT font, font_bold, font_small, mono_font;
    HBRUSH bg_brush, well_brush, md_brush;
    OcrPal pal;
    bool dark, high_contrast;
    float s;
    HWND owner;
    RECT at;        /* the selection on the screen */
    RECT well_rc;
    Img canvas;
    Str plain, tab; /* what the panel shows, both ways */
    bool has_table;
    bool as_table;
    bool as_md;   /* the table written as Markdown: chosen by its button, and kept for the next table */
    HWND mark;    /* that button */
    Str md;
    int pw;       /* the width the panel wants: more for a table */
    int table_px; /* how wide the table's columns are together */
    const WCHAR *status; /* a line at the bottom left, or NULL */
    Wire *next;   /* the newest job not started; an older one waiting is dropped */
    Wire *ov_bg;  /* pending live capture selection scan, newest replaces older */
    Wire *bg[16]; /* pending pin scans, oldest first */
    int bg_head, bg_count;
    uint32_t running; /* the reading thread's operation, or 0 */
    bool eof;
    DWORD idle; /* tick of the last sign of work */
} OcrHelper;

extern OcrHelper U;

/* ocr_helper.c */
void ocr_job_drop(Wire *w);

/* ocr_panel.c */
void ocr_panel_status(const WCHAR *t);
void ocr_panel_hide(bool by_user);
void ocr_panel_copy(void);
void ocr_panel_place(const Wire *w);
void ocr_panel_fill(Result *r);
