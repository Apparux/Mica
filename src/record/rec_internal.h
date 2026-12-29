/* Private UI state, constants, and internal declarations for src/record/. */
#pragma once
#include "core/common.h"
#include "core/config.h"
#include "record/rec.h"

#define REC_FRAME_CLASS L"Mica.rec.frame"
#define REC_CD_CLASS    L"Mica.rec.cd"
#define REC_TIP_CLASS   L"Mica.rec.tip"

#define REC_WM_STARTED  (WM_APP + 20)
#define REC_WM_DONE     (WM_APP + 22)

#define TMR_TICK        1
#define TMR_CD          2

#define HK_READY_START  1
#define HK_READY_CANCEL 2
#define HK_LIVE_PAUSE   3

enum { ST_READY = 0, ST_COUNTDOWN, ST_RECORDING, ST_SAVING };
enum { EDGE_L = 1, EDGE_T = 2, EDGE_R = 4, EDGE_B = 8 };

enum {
    RB_NONE = 0,
    /* Ready bar items */
    RB_FMT, RB_FPS, RB_AUDIO, RB_CURSOR, RB_CLICKFX, RB_COUNTDOWN, RB_START, RB_CANCEL,
    /* Live bar items */
    RB_L_CURSOR, RB_L_MUTE, RB_L_PAUSE, RB_L_DISCARD, RB_L_STOP,
};

typedef struct {
    int id;
    RECT rc;
} RecBtn;

typedef struct {
    int state;
    RECT rc;          /* screen capture region */
    RECT mon_rc;      /* monitor bounds */
    RECT work_rc;     /* monitor work area */
    float s;          /* DPI scale */
    int frame_t;      /* current hollow frame thickness */

    /* options */
    int format;
    int fps_mp4, fps_gif;
    int countdown;
    int audio;
    bool click_fx;
    volatile LONG opt_cursor;
    volatile LONG opt_mute;
    bool audio_active;

    /* paths & stats */
    WCHAR base_path[2 * MAX_PATH];
    WCHAR out_path[2 * MAX_PATH];
    uint64_t file_bytes;
    double size_at;

    /* windows */
    HWND frame, bar, cd, tip;
    Img bar_img, frame_img, cd_img;
    bool bar_excluded, tip_excluded;
    HFONT font_ui, font_ui_sub, font_mono, font_mono_sub, font_cd;
    RecBtn btns[12];
    int nbtn;
    int seps[4];
    int nsep;
    int hover, down;
    WCHAR tip_text[96];
    int live_text_w, live_meta_w;
    int ready_size_w, ready_audio_w;

    /* frame drag in Ready state */
    int drag_edges; /* EDGE_L/T/R/B or 15 = move */
    POINT drag_pt;
    RECT drag_rc0;

    /* countdown & worker */
    int cd_val;
    HANDLE stop_ev, pause_ev;
    bool started_set, paused, discard, ok;
    double started_at, paused_at, paused_total;
    int final_ms;
} RecState;

extern RecState g_rec;

static inline int rec_active_fps(void)
{
    return g_rec.format == REC_FMT_GIF ? g_rec.fps_gif : g_rec.fps_mp4;
}

/* rec_ui.c */
int rec_px(float v);
LRESULT CALLBACK rec_tip_proc(HWND h, UINT m, WPARAM wp, LPARAM lp);
void rec_tip_hide(void);
void rec_tip_show(const WCHAR *text, RECT btn_client);
LRESULT CALLBACK rec_frame_proc(HWND h, UINT m, WPARAM wp, LPARAM lp);
void rec_frame_set_live_style(bool live);
void rec_cd_update(const POINT *pt_dst);
LRESULT CALLBACK rec_cd_proc(HWND h, UINT m, WPARAM wp, LPARAM lp);
const WCHAR *rec_bar_btn_tip(int id);
int rec_bar_hit(POINT p);
RECT rec_bar_btn_rc(int id);
void rec_bar_place(int bw, int bh, bool move_win);
void rec_bar_layout(void);
void rec_bar_update(const POINT *pt_dst);
void rec_bar_paint(HWND h);
bool rec_sync_bar_affinity(const RECT *proposed);
