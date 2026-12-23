/* Silent background QR detection and non-intrusive action capsule for the capture overlay. */
#include "overlay/ov_internal.h"
#include "overlay/overlay.h"
#include "overlay/ov_more.h"
#include "capture/shot.h"
#include "core/lang.h"
#include "image/image.h"
#include "shared/qr/qr.h"
#include "ocr/ocr.h"
#include "pin/pin.h"
#include "shared/draw/draw.h"
#include "ui/ui_chrome.h"
#include <math.h>
#include <windowsx.h>

#define QR_BAR_CLASS       L"Mica.qrbar"
#define QR_DEBOUNCE_MS     150
#define QR_COPIED_FLASH_MS 850
#define QR_MIN_SEL_PX      24
#define QR_MAX_SEL_PIXELS  36000000ull

enum {
    TIMER_QR_SCAN = 1,
    TIMER_QR_COPIED = 2,
};

enum {
    QR_HIT_NONE = -1,
    QR_HIT_CYCLE = 0,
    QR_HIT_COPY = 1,
    QR_HIT_OPEN = 2,
    QR_HIT_CLOSE = 3,
    QR_HIT_COUNT = 4,
};

typedef struct {
    volatile LONG refs;
    volatile LONG cancel;
    LONG gen;
    RECT sel;
    QrGraySnap snap;
    HWND daemon;
} QrOvJob;

typedef struct {
    const Shot *sh;
    RECT sel;
} OvShotCtx;

static struct {
    bool enabled;
    bool timer_on;
    bool pending;
    bool scanned;
    bool copied_flash;
    bool layout_pending;
    HWND hwnd, owner;
    Img canvas;
    float s;
    int w, h;
    int hover, down;
    int cur_idx;
    int sep_x;
    RECT icon_rc, text_rc;
    RECT hit_rc[QR_HIT_COUNT];
    RECT sel;
    RECT pending_sel;
    RECT dismissed_sel;
    QrResult res;
    volatile LONG gen;
    QrOvJob *active_job;
    SRWLOCK slot_lock;
    bool slot_ready;
    LONG slot_gen;
    RECT slot_sel;
    QrResult slot_res;
} Q = {.enabled = true, .hover = QR_HIT_NONE, .down = QR_HIT_NONE};

static int qs(int v) { return MAXI(1, (int)lroundf((float)v * Q.s)); }

static void job_release(QrOvJob *j)
{
    if (!j)
        return;
    if (InterlockedDecrement(&j->refs) == 0) {
        qr_gray_snap_free(&j->snap);
        mem_free(j);
    }
}

static void cancel_active_job(void)
{
    InterlockedIncrement(&Q.gen);
    if (Q.active_job) {
        InterlockedExchange(&Q.active_job->cancel, 1);
        job_release(Q.active_job);
        Q.active_job = NULL;
    }
    Q.pending = false;
    SetRectEmpty(&Q.pending_sel);
    AcquireSRWLockExclusive(&Q.slot_lock);
    qr_result_free(&Q.slot_res);
    Q.slot_ready = false;
    ReleaseSRWLockExclusive(&Q.slot_lock);
}

static void stop_scan_timer(void)
{
    if (!Q.timer_on)
        return;
    if (Q.hwnd)
        KillTimer(Q.hwnd, TIMER_QR_SCAN);
    Q.timer_on = false;
}

static void hide_bar(void)
{
    Q.layout_pending = false;
    Q.hover = Q.down = QR_HIT_NONE;
    Q.copied_flash = false;
    if (!Q.hwnd)
        return;
    KillTimer(Q.hwnd, TIMER_QR_COPIED);
    if (GetCapture() == Q.hwnd)
        ReleaseCapture();
    if (IsWindowVisible(Q.hwnd))
        ShowWindow(Q.hwnd, SW_HIDE);
}

static bool capture_eligible(void)
{
    return Q.enabled && ov_active() && ov_get_int(OV_PHASE) == PH_EDIT &&
           ov_get_int(OV_TOOL) == T_NONE && !O[OV_RULER] && !O[OV_PICKER] && !O[OV_RECORD] &&
           !ocr_panel_on;
}

static bool scan_eligible(void)
{
    return capture_eligible() && O[OV_PIXELS] && ov_get_int(OV_DRAG) == DR_NONE &&
           !O[OV_TE_ON] && !O[OV_STYLE_PICK] && !ov_dialog_asking();
}

static bool can_show_now(void)
{
    if (!scan_eligible() || ov_get_int(OV_PICK) >= 0 ||
        ov_more_visible() || ov_style_popup_visible() || !Q.scanned || Q.res.count <= 0)
        return false;
    RECT cur = ov_get_rc(OV_SEL);
    return rect_eq(&cur, &Q.sel) && !rect_eq(&cur, &Q.dismissed_sel);
}

static const QrItem *current_item(void)
{
    if (Q.res.count <= 0 || !Q.res.items)
        return NULL;
    if (Q.cur_idx < 0 || Q.cur_idx >= Q.res.count)
        Q.cur_idx = 0;
    return &Q.res.items[Q.cur_idx];
}

static bool item_can_open(const QrItem *it)
{
    return it && it->kind == QR_KIND_URL && it->payload && qr_format_open_url(it->payload, NULL, 0);
}

static const WCHAR *copied_text(const QrItem *it)
{
    return (it && it->is_barcode) ? T(PIN_COPIED) : T(QR_COPIED);
}

static int hit_test(POINT p)
{
    for (int i = 0; i < QR_HIT_COUNT; i++) {
        if (!IsRectEmpty(&Q.hit_rc[i]) && PtInRect(&Q.hit_rc[i], p))
            return i;
    }
    return QR_HIT_NONE;
}

static void show_bar(void);

static void render_bar(const POINT *pos)
{
    const QrItem *it = current_item();
    if (!Q.hwnd || !it || Q.w <= 0 || Q.h <= 0)
        return;
    if (Q.canvas.w != Q.w || Q.canvas.h != Q.h) {
        img_destroy(&Q.canvas);
        img_create(&Q.canvas, Q.w, Q.h);
    }
    if (!Q.canvas.px)
        return;
    RECT rc = {0, 0, Q.w, Q.h};
    Surf s = surf_img(&Q.canvas, 0, 0);
    float card_rad = 9.f * Q.s, btn_rad = 6.f * Q.s;
    ui_round_panel(&s, rc, card_rad, ui_pal[P_BG], ui_pal[P_EDGE], true);

    HFONT font = ov_get_font(OV_FONT_UI);
    if (!font)
        font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    HGDIOBJ old_font = SelectObject(Q.canvas.dc, font);
    SetBkMode(Q.canvas.dc, TRANSPARENT);

    int qr_sz = qs(15);
    d_icon(&s, IC_QR, (float)Q.icon_rc.left,
           (float)Q.icon_rc.top + (float)(Q.icon_rc.bottom - Q.icon_rc.top - qr_sz) * 0.5f,
           (float)qr_sz, Q.copied_flash ? ui_pal[P_OK] : ui_pal[P_ACCENT]);

    if (!IsRectEmpty(&Q.hit_rc[QR_HIT_CYCLE])) {
        RECT r = Q.hit_rc[QR_HIT_CYCLE];
        uint32_t bg = (Q.down == QR_HIT_CYCLE && Q.hover == QR_HIT_CYCLE) ? ui_pal[P_DOWN]
                    : (Q.hover == QR_HIT_CYCLE) ? ui_pal[P_HOVER] : ui_pal[P_ON];
        ui_round_fill(&s, r, btn_rad, bg, 255);
        WCHAR badge[16];
        wsprintfW(badge, L"%d/%d", Q.cur_idx + 1, Q.res.count);
        SetTextColor(Q.canvas.dc, ui_cref(ui_pal[P_ICON_ON]));
        DrawTextW(Q.canvas.dc, badge, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }

    RECT tr = Q.text_rc;
    SetTextColor(Q.canvas.dc, ui_cref(Q.copied_flash ? ui_pal[P_OK] : ui_pal[P_ICON]));
    DrawTextW(Q.canvas.dc, Q.copied_flash ? copied_text(it) : it->preview, -1, &tr,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);

    int sep_pad = qs(7);
    d_fill(&s, (RECT){Q.sep_x, sep_pad, Q.sep_x + 1, Q.h - sep_pad}, ui_pal[P_SEP]);

    int act_ic = qs(13), pad_x = qs(7), gap = qs(4);
    for (int id = QR_HIT_COPY; id <= QR_HIT_CLOSE; id++) {
        RECT r = Q.hit_rc[id];
        if (IsRectEmpty(&r))
            continue;
        bool hov = Q.hover == id;
        bool prs = Q.down == id && hov;
        if (prs || hov || (id == QR_HIT_COPY && Q.copied_flash)) {
            uint32_t bg = prs ? ui_pal[P_DOWN] : hov ? ui_pal[P_HOVER] : ui_pal[P_ON];
            ui_round_fill(&s, r, btn_rad, bg, 255);
        }
        if (id == QR_HIT_CLOSE) {
            int xsz = qs(12);
            d_icon(&s, IC_CLOSE, (float)r.left + (float)(r.right - r.left - xsz) * 0.5f,
                   (float)r.top + (float)(r.bottom - r.top - xsz) * 0.5f,
                   (float)xsz, hov ? ui_pal[P_ICON] : ui_pal[P_ICON_OFF]);
        } else {
            bool is_copy = id == QR_HIT_COPY;
            int ic = is_copy ? (Q.copied_flash ? IC_OK : IC_COPY) : IC_EXTERNAL;
            uint32_t fg = (is_copy && Q.copied_flash) ? ui_pal[P_OK] : ui_pal[P_ICON];
            d_icon(&s, ic, (float)(r.left + pad_x),
                   (float)r.top + (float)(r.bottom - r.top - act_ic) * 0.5f, (float)act_ic, fg);
            RECT lr = {r.left + pad_x + act_ic + gap, r.top, r.right - pad_x, r.bottom};
            SetTextColor(Q.canvas.dc, ui_cref(fg));
            DrawTextW(Q.canvas.dc, is_copy ? T(QR_COPY) : T(QR_OPEN), -1, &lr,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
    }

    GdiFlush();
    SelectObject(Q.canvas.dc, old_font);
    ui_round_mask_alpha(&s, rc, card_rad, 255);
    ui_ulw_commit(Q.hwnd, &Q.canvas, pos, 255);
}

static bool build_layout(int max_bar_w)
{
    const QrItem *it = current_item();
    if (!it)
        return false;
    Q.s = ov_scale();
    ensure_ui_font();
    HDC dc = GetDC(NULL);
    HFONT font = ov_get_font(OV_FONT_UI);
    if (!font)
        font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    HGDIOBJ old = SelectObject(dc, font);

    SIZE sz_prev = {0}, sz_copied = {0}, sz_copy = {0}, sz_open = {0}, sz_cyc = {0};
    const WCHAR *copied_lbl = copied_text(it);
    GetTextExtentPoint32W(dc, it->preview, lstrlenW(it->preview), &sz_prev);
    GetTextExtentPoint32W(dc, copied_lbl, lstrlenW(copied_lbl), &sz_copied);
    GetTextExtentPoint32W(dc, T(QR_COPY), lstrlenW(T(QR_COPY)), &sz_copy);
    bool can_open = item_can_open(it);
    if (can_open)
        GetTextExtentPoint32W(dc, T(QR_OPEN), lstrlenW(T(QR_OPEN)), &sz_open);
    if (Q.res.count > 1) {
        WCHAR badge[16];
        wsprintfW(badge, L"%d/%d", Q.res.count, Q.res.count);
        GetTextExtentPoint32W(dc, badge, lstrlenW(badge), &sz_cyc);
    }
    SelectObject(dc, old);
    ReleaseDC(NULL, dc);

    int h = qs(32), pad_x = qs(8), pad_y = qs(4), gap = qs(6), btn_gap = qs(3);
    int qr_sz = qs(15), act_ic = qs(13), btn_px = qs(7), btn_igap = qs(4);
    int cyc_w = Q.res.count > 1 ? sz_cyc.cx + qs(12) : 0;
    int copy_w = btn_px * 2 + act_ic + btn_igap + sz_copy.cx;
    int open_w = can_open ? (btn_px * 2 + act_ic + btn_igap + sz_open.cx) : 0;
    int close_w = qs(24);
    int fixed_w = pad_x * 2 + qr_sz + gap + (cyc_w ? cyc_w + gap : 0) + gap + 1 + gap +
                  copy_w + (open_w ? btn_gap + open_w : 0) + btn_gap + close_w;
    int cap_w = MINI(qs(380), MAXI(qs(180), max_bar_w));
    int avail_text = cap_w - fixed_w;
    int want_text = MAXI(sz_prev.cx, sz_copied.cx);
    int text_w = CLAMPI(want_text, qs(48), MAXI(qs(48), MINI(qs(190), avail_text)));

    for (int i = 0; i < QR_HIT_COUNT; i++)
        SetRectEmpty(&Q.hit_rc[i]);

    int x = pad_x;
    Q.icon_rc = (RECT){x, pad_y, x + qr_sz, h - pad_y};
    x += qr_sz + gap;
    if (cyc_w > 0) {
        Q.hit_rc[QR_HIT_CYCLE] = (RECT){x, pad_y + qs(1), x + cyc_w, h - pad_y - qs(1)};
        x += cyc_w + gap;
    }
    Q.text_rc = (RECT){x, 0, x + text_w, h};
    x += text_w + gap;
    Q.sep_x = x;
    x += 1 + gap;
    Q.hit_rc[QR_HIT_COPY] = (RECT){x, pad_y, x + copy_w, h - pad_y};
    x += copy_w + btn_gap;
    if (open_w > 0) {
        Q.hit_rc[QR_HIT_OPEN] = (RECT){x, pad_y, x + open_w, h - pad_y};
        x += open_w + btn_gap;
    }
    Q.hit_rc[QR_HIT_CLOSE] = (RECT){x, pad_y, x + close_w, h - pad_y};
    Q.w = x + close_w + pad_x;
    Q.h = h;
    return true;
}

static bool rect_overlaps_any(RECT r, const RECT *obs, int n)
{
    RECT tmp;
    for (int i = 0; i < n; i++)
        if (!IsRectEmpty(&obs[i]) && IntersectRect(&tmp, &r, &obs[i]))
            return true;
    return false;
}

static POINT position_bar(RECT work)
{
    RECT sel = ov_get_rc(OV_SEL);
    RECT tb = {0}, pb = {0}, lbl = {0};
    memcpy(&tb, O + OV_VIS + VIS_TB, sizeof tb);
    memcpy(&pb, O + OV_VIS + VIS_PB, sizeof pb);
    memcpy(&lbl, O + OV_VIS + VIS_LABEL, sizeof lbl);
    int vx = ov_get_int(OV_SHOT + SHOT_VX), vy = ov_get_int(OV_SHOT + SHOT_VY);
    OffsetRect(&sel, vx, vy);
    if (!IsRectEmpty(&tb))
        OffsetRect(&tb, vx, vy);
    if (!IsRectEmpty(&pb))
        OffsetRect(&pb, vx, vy);
    if (!IsRectEmpty(&lbl))
        OffsetRect(&lbl, vx, vy);

    int gap = qs(6), mg = qs(6);
    int min_x = work.left + mg, max_x = MAXI(min_x, work.right - mg - Q.w);
    int min_y = work.top + mg, max_y = MAXI(min_y, work.bottom - mg - Q.h);

    POINT cands[6];
    int nc = 0;
    cands[nc++] = (POINT){CLAMPI(sel.right - Q.w, min_x, max_x), sel.top - gap - Q.h};
    cands[nc++] = (POINT){CLAMPI(sel.right - Q.w, min_x, max_x), sel.bottom + gap};
    if (!IsRectEmpty(&tb)) {
        cands[nc++] = (POINT){tb.left - gap - Q.w, tb.top + ((tb.bottom - tb.top) - Q.h) / 2};
        cands[nc++] = (POINT){tb.right + gap, tb.top + ((tb.bottom - tb.top) - Q.h) / 2};
    }
    cands[nc++] = (POINT){CLAMPI(sel.left, min_x, max_x), sel.top - gap - Q.h};
    cands[nc++] = (POINT){CLAMPI(sel.right - gap - Q.w, min_x, max_x), sel.top + gap};

    RECT ui_obs[3] = {tb, pb, lbl};
    for (int i = 0; i < nc; i++) {
        RECT r = {cands[i].x, cands[i].y, cands[i].x + Q.w, cands[i].y + Q.h};
        if (r.left < min_x || r.right > work.right - mg || r.top < min_y || r.bottom > work.bottom - mg)
            continue;
        if (rect_overlaps_any(r, ui_obs, 3))
            continue;
        if (i < nc - 1 && rect_overlaps_any(r, &sel, 1))
            continue;
        return cands[i];
    }
    return (POINT){
        CLAMPI(sel.right - gap - Q.w, min_x, max_x),
        CLAMPI(sel.top + gap, min_y, max_y),
    };
}

static void handle_click(int id)
{
    const QrItem *it = current_item();
    if (!it)
        return;
    if (id == QR_HIT_CYCLE && Q.res.count > 1) {
        Q.cur_idx = (Q.cur_idx + 1) % Q.res.count;
        Q.copied_flash = false;
        if (Q.hwnd)
            KillTimer(Q.hwnd, TIMER_QR_COPIED);
        show_bar();
    } else if (id == QR_HIT_COPY && it->payload) {
        if (clip_put_text(ov_get_hwnd(OV_DAEMON), it->payload)) {
            Q.copied_flash = true;
            if (Q.hwnd)
                SetTimer(Q.hwnd, TIMER_QR_COPIED, QR_COPIED_FLASH_MS, NULL);
            render_bar(NULL);
        }
    } else if (id == QR_HIT_OPEN && item_can_open(it)) {
        WCHAR *url = mem_alloc(2056 * sizeof(WCHAR));
        if (url && qr_format_open_url(it->payload, url, 2056)) {
            ov_cancel();
            shell_open(url, NULL);
        }
        mem_free(url);
    } else if (id == QR_HIT_CLOSE) {
        Q.dismissed_sel = Q.sel;
        hide_bar();
    }
}

static LRESULT CALLBACK qr_bar_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(h, &ps);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_TIMER:
        if (wp == TIMER_QR_SCAN) {
            ov_qr_on_timer();
        } else if (wp == TIMER_QR_COPIED) {
            KillTimer(h, TIMER_QR_COPIED);
            Q.copied_flash = false;
            if (IsWindowVisible(h))
                render_bar(NULL);
        }
        return 0;
    case WM_MOUSEMOVE: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        int at = hit_test(p);
        if (at != Q.hover) {
            Q.hover = at;
            render_bar(NULL);
        }
        TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (Q.hover != QR_HIT_NONE) {
            Q.hover = QR_HIT_NONE;
            render_bar(NULL);
        }
        return 0;
    case WM_LBUTTONDOWN: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        Q.down = hit_test(p);
        if (Q.down != QR_HIT_NONE) {
            SetCapture(h);
            render_bar(NULL);
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        int was = Q.down, at = hit_test(p);
        Q.down = QR_HIT_NONE;
        if (GetCapture() == h)
            ReleaseCapture();
        if (was != QR_HIT_NONE && was == at)
            handle_click(at);
        else if (IsWindowVisible(h))
            render_bar(NULL);
        return 0;
    }
    case WM_CAPTURECHANGED:
        Q.down = QR_HIT_NONE;
        if (IsWindowVisible(h))
            render_bar(NULL);
        return 0;
    case WM_DESTROY:
        Q.hwnd = NULL;
        Q.owner = NULL;
        Q.timer_on = false;
        img_destroy(&Q.canvas);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

static bool ensure_hwnd(void)
{
    HWND owner = ov_get_hwnd(OV_HWND);
    if (!owner)
        return false;
    if (Q.hwnd && Q.owner != owner)
        DestroyWindow(Q.hwnd);
    if (!Q.hwnd) {
        HINSTANCE inst = GetModuleHandleW(NULL);
        WNDCLASSW wc = {0};
        wc.lpfnWndProc = qr_bar_proc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
        wc.lpszClassName = QR_BAR_CLASS;
        RegisterClassW(&wc);
        Q.hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST,
                                 QR_BAR_CLASS, NULL, WS_POPUP, 0, 0, 0, 0, owner, NULL, inst, NULL);
        if (!Q.hwnd)
            return false;
        Q.owner = owner;
        SetWindowDisplayAffinity(Q.hwnd, 0x11); /* WDA_EXCLUDEFROMCAPTURE */
    }
    return true;
}

static void show_bar(void)
{
    if (!can_show_now() || !ensure_hwnd()) {
        hide_bar();
        return;
    }
    RECT sel = ov_get_rc(OV_SEL);
    OffsetRect(&sel, ov_get_int(OV_SHOT + SHOT_VX), ov_get_int(OV_SHOT + SHOT_VY));
    MONITORINFO mi = {sizeof mi};
    if (!GetMonitorInfoW(MonitorFromRect(&sel, MONITOR_DEFAULTTONEAREST), &mi))
        return;
    RECT work = mi.rcWork;
    if (!build_layout((int)(work.right - work.left) - qs(16))) {
        hide_bar();
        return;
    }
    POINT pos = position_bar(work);
    Q.hover = Q.down = QR_HIT_NONE;
    render_bar(&pos);
    SetWindowPos(Q.hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

static void ov_shot_row_cb(void *ctx, int y, uint32_t *row_buf, int w)
{
    const OvShotCtx *c = (const OvShotCtx *)ctx;
    RECT row = {c->sel.left, c->sel.top + y, c->sel.left + w, c->sel.top + y + 1};
    shot_copy(c->sh, row, row_buf, w);
}

static void CALLBACK qr_ov_worker(PTP_CALLBACK_INSTANCE inst, void *ctx)
{
    (void)inst;
    QrOvJob *j = (QrOvJob *)ctx;
    QrResult res = {0};
    if (!InterlockedCompareExchange(&j->cancel, 0, 0) &&
        InterlockedCompareExchange(&Q.gen, 0, 0) == j->gen) {
        qr_scan_gray(&j->snap, &j->cancel, QR_MAX_ITEMS, &res);
    }
    if (!InterlockedCompareExchange(&j->cancel, 0, 0) &&
        InterlockedCompareExchange(&Q.gen, 0, 0) == j->gen) {
        AcquireSRWLockExclusive(&Q.slot_lock);
        qr_result_free(&Q.slot_res);
        Q.slot_res = res;
        Q.slot_gen = j->gen;
        Q.slot_sel = j->sel;
        Q.slot_ready = true;
        res = (QrResult){0};
        ReleaseSRWLockExclusive(&Q.slot_lock);
        if (j->daemon)
            PostMessageW(j->daemon, WM_APP_QR_READY, QR_DRAIN_OV, 0);
    }
    qr_result_free(&res);
    job_release(j);
}

static void schedule_scan(void)
{
    if (!scan_eligible()) {
        stop_scan_timer();
        return;
    }
    RECT cur = ov_get_rc(OV_SEL);
    int w = cur.right - cur.left, h = cur.bottom - cur.top;
    if (w < QR_MIN_SEL_PX || h < QR_MIN_SEL_PX || (uint64_t)w * (uint64_t)h > QR_MAX_SEL_PIXELS) {
        stop_scan_timer();
        return;
    }
    if (Q.scanned && rect_eq(&cur, &Q.sel)) {
        stop_scan_timer();
        if (Q.res.count > 0 && !rect_eq(&cur, &Q.dismissed_sel))
            ov_qr_schedule_layout();
        return;
    }
    if ((Q.timer_on || Q.pending) && rect_eq(&cur, &Q.pending_sel))
        return;
    if (!ensure_hwnd())
        return;
    if (Q.pending)
        cancel_active_job();
    Q.pending_sel = cur;
    SetTimer(Q.hwnd, TIMER_QR_SCAN, QR_DEBOUNCE_MS, NULL);
    Q.timer_on = true;
}

void ov_qr_schedule_layout(void)
{
    if (Q.layout_pending)
        return;
    HWND daemon = ov_get_hwnd(OV_DAEMON);
    if (!daemon)
        return;
    Q.layout_pending = true;
    PostMessageW(daemon, WM_APP_QR_READY, QR_DRAIN_OV_LAYOUT, 0);
}

void ov_qr_layout_flush(void)
{
    if (!Q.layout_pending)
        return;
    Q.layout_pending = false;
    if (can_show_now())
        show_bar();
    else
        hide_bar();
}

void ov_qr_on_timer(void)
{
    stop_scan_timer();
    if (!scan_eligible())
        return;
    RECT cur = ov_get_rc(OV_SEL);
    if (Q.scanned && rect_eq(&cur, &Q.sel)) {
        if (Q.res.count > 0 && !rect_eq(&cur, &Q.dismissed_sel))
            show_bar();
        return;
    }
    int w = cur.right - cur.left, h = cur.bottom - cur.top;
    if (w < QR_MIN_SEL_PX || h < QR_MIN_SEL_PX || (uint64_t)w * (uint64_t)h > QR_MAX_SEL_PIXELS) {
        SetRectEmpty(&Q.pending_sel);
        return;
    }
    cancel_active_job();
    QrOvJob *j = mem_alloc(sizeof *j);
    if (!j)
        return;
    OvShotCtx rctx = {(const Shot *)(O + OV_SHOT), cur};
    if (!qr_gray_snap_rows(w, h, ov_shot_row_cb, &rctx, &j->snap)) {
        mem_free(j);
        return;
    }
    j->refs = 2;
    j->gen = InterlockedIncrement(&Q.gen);
    j->sel = cur;
    j->daemon = ov_get_hwnd(OV_DAEMON);
    Q.active_job = j;
    Q.pending = true;
    Q.pending_sel = cur;
    if (!TrySubmitThreadpoolCallback(qr_ov_worker, j, NULL)) {
        Q.active_job = NULL;
        Q.pending = false;
        SetRectEmpty(&Q.pending_sel);
        j->refs = 1;
        job_release(j);
    }
}

void ov_qr_drain(void)
{
    bool ready = false;
    LONG gen = 0;
    RECT sel = {0};
    QrResult res = {0};
    AcquireSRWLockExclusive(&Q.slot_lock);
    if (Q.slot_ready) {
        ready = true;
        gen = Q.slot_gen;
        sel = Q.slot_sel;
        res = Q.slot_res;
        Q.slot_res = (QrResult){0};
        Q.slot_ready = false;
    }
    ReleaseSRWLockExclusive(&Q.slot_lock);
    if (!ready)
        return;
    if (Q.active_job && Q.active_job->gen == gen) {
        job_release(Q.active_job);
        Q.active_job = NULL;
    }
    Q.pending = false;
    SetRectEmpty(&Q.pending_sel);
    RECT cur = ov_get_rc(OV_SEL);
    if (gen != InterlockedCompareExchange(&Q.gen, 0, 0) || !Q.enabled || !ov_active() ||
        ov_get_int(OV_PHASE) != PH_EDIT || !O[OV_PIXELS] || !rect_eq(&cur, &sel)) {
        qr_result_free(&res);
        return;
    }
    qr_result_free(&Q.res);
    Q.res = res;
    Q.sel = sel;
    Q.scanned = true;
    Q.cur_idx = 0;
    Q.copied_flash = false;
    if (can_show_now())
        show_bar();
    else
        hide_bar();
}

void ov_qr_set_enabled(bool on)
{
    if (Q.enabled == on)
        return;
    Q.enabled = on;
    if (!on)
        ov_qr_reset();
    else
        ov_qr_on_state_change();
}

void ov_qr_hide(void)
{
    hide_bar();
}

void ov_qr_cancel_pending(void)
{
    stop_scan_timer();
    cancel_active_job();
    hide_bar();
}

void ov_qr_reset(void)
{
    stop_scan_timer();
    cancel_active_job();
    hide_bar();
    qr_result_free(&Q.res);
    Q.scanned = false;
    Q.cur_idx = 0;
    SetRectEmpty(&Q.sel);
    SetRectEmpty(&Q.dismissed_sel);
}

void ov_qr_on_state_change(void)
{
    if (!capture_eligible()) {
        ov_qr_cancel_pending();
        return;
    }
    RECT cur = ov_get_rc(OV_SEL);
    if (Q.scanned && !rect_eq(&cur, &Q.sel)) {
        qr_result_free(&Q.res);
        Q.scanned = false;
        SetRectEmpty(&Q.sel);
        SetRectEmpty(&Q.dismissed_sel);
        hide_bar();
    }
    if (!scan_eligible() || ov_get_int(OV_PICK) >= 0 || ov_more_visible() || ov_style_popup_visible()) {
        hide_bar();
        if (!scan_eligible())
            stop_scan_timer();
        return;
    }
    schedule_scan();
}

void ov_qr_on_sel_changed(void)
{
    RECT cur = ov_get_rc(OV_SEL);
    if (Q.scanned && !rect_eq(&cur, &Q.sel)) {
        qr_result_free(&Q.res);
        Q.scanned = false;
        SetRectEmpty(&Q.sel);
        SetRectEmpty(&Q.dismissed_sel);
    }
    if ((Q.pending || Q.timer_on) && !rect_eq(&cur, &Q.pending_sel)) {
        stop_scan_timer();
        cancel_active_job();
    }
    hide_bar();
    schedule_scan();
}

void ov_qr_on_tool_change(void)
{
    if (ov_get_int(OV_TOOL) != T_NONE) {
        ov_qr_cancel_pending();
        return;
    }
    ov_qr_on_state_change();
}

void ov_qr_on_popup_change(void)
{
    if (!ov_active())
        return;
    if (ov_more_visible() || ov_style_popup_visible()) {
        hide_bar();
        return;
    }
    if (Q.scanned && Q.res.count > 0)
        ov_qr_schedule_layout();
    else
        ov_qr_on_state_change();
}

void ov_qr_on_panel_closed(void)
{
    if (ov_active())
        ov_qr_on_state_change();
}

void ov_qr_handoff_pin(void)
{
    if (!Q.enabled || !Q.scanned || ov_get_int(OV_NANN) != 0 || ov_beautify_active())
        return;
    RECT cur = ov_get_rc(OV_SEL);
    if (!rect_eq(&cur, &Q.sel))
        return;
    QrResult moved = Q.res;
    Q.res = (QrResult){0};
    Q.scanned = false;
    SetRectEmpty(&Q.sel);
    pin_seed_next_qr(&moved, true, cur.right - cur.left, cur.bottom - cur.top);
}

bool ov_qr_visible(void)
{
    return Q.hwnd && IsWindowVisible(Q.hwnd);
}

int ov_qr_item_count(void)
{
    return Q.scanned ? Q.res.count : 0;
}
