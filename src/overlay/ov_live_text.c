/* In-place OCR text selection inside the capture selection (PH_EDIT, T_NONE). */
#include "overlay/ov_internal.h"
#include "overlay/overlay.h"
#include "overlay/ov_more.h"
#include "capture/shot.h"
#include "core/lang.h"
#include "image/image.h"
#include "ocr/ocr.h"
#include "pin/pin.h"
#include "shared/ocr/pin_text.h"
#include "shared/draw/draw.h"
#include "ui/notice.h"

#define OV_LIVE_TEXT_DEBOUNCE_MS 180
#define OV_LIVE_TEXT_MAX_PIXELS 16000000ull

uint8_t ov_live_text_sel;

static struct {
    bool enabled;
    bool timer_on;
    int next_serial;
    int pending_serial;
    RECT pending_sel;
    RECT sel;
    PinText *text;
    PinPos focus;
} lt = {.enabled = true, .next_serial = 1};

static void sync_sel_flag(void)
{
    ov_live_text_sel = (uint8_t)(lt.text && pin_text_has_sel(lt.text));
}

static void stop_timer(void)
{
    if (!lt.timer_on)
        return;
    HWND h = ov_get_hwnd(OV_HWND);
    if (h)
        KillTimer(h, TIMER_LIVE_OCR);
    lt.timer_on = false;
}

static void clear_text_data(void)
{
    bool had_sel = ov_live_text_sel != 0;
    if (lt.text) {
        pin_text_free(lt.text);
        lt.text = NULL;
    }
    SetRectEmpty(&lt.sel);
    sync_sel_flag();
    if (had_sel)
        ov_put_int(OV_ACT_VER, ov_get_int(OV_ACT_VER) + 1);
}

static bool capture_eligible(void)
{
    return lt.enabled && ocr_there && ov_active() && ov_get_int(OV_PHASE) == PH_EDIT &&
           ov_get_int(OV_TOOL) == T_NONE && !O[OV_RULER] && !O[OV_PICKER] && !O[OV_RECORD] &&
           !ocr_panel_on;
}

static bool marker_snap_eligible(void)
{
    return ocr_there && ov_active() && ov_get_int(OV_PHASE) == PH_EDIT &&
           ov_get_int(OV_TOOL) == T_MARKER && ov_marker_smart_active() && !O[OV_RULER] &&
           !O[OV_PICKER] && !O[OV_RECORD] && !ocr_panel_on;
}

static bool ocr_scan_eligible_state(void)
{
    return capture_eligible() || marker_snap_eligible();
}

static bool scan_eligible(void)
{
    return ocr_scan_eligible_state() && O[OV_PIXELS] && ov_get_int(OV_DRAG) == DR_NONE &&
           !O[OV_TE_ON] && !O[OV_STYLE_PICK];
}

static bool interactive_now(void)
{
    if (!capture_eligible() || !lt.text || O[OV_TE_ON] || O[OV_STYLE_PICK] ||
        ov_get_int(OV_PICK) >= 0 || ov_more_visible() || ov_style_popup_visible() ||
        GetKeyState(VK_MENU) < 0)
        return false;
    RECT cur = ov_get_rc(OV_SEL);
    return rect_eq(&cur, &lt.sel);
}

static void schedule_scan(void)
{
    if (!scan_eligible()) {
        stop_timer();
        return;
    }
    RECT cur = ov_get_rc(OV_SEL);
    int w = cur.right - cur.left, hgt = cur.bottom - cur.top;
    if (w < 8 || hgt < 8 || (uint64_t)w * (uint64_t)hgt > OV_LIVE_TEXT_MAX_PIXELS) {
        stop_timer();
        return;
    }
    if (lt.text && rect_eq(&cur, &lt.sel)) {
        stop_timer();
        return;
    }
    if ((lt.timer_on || lt.pending_serial > 0) && rect_eq(&cur, &lt.pending_sel))
        return;
    HWND h = ov_get_hwnd(OV_HWND);
    if (!h)
        return;
    if (lt.pending_serial > 0) {
        lt.pending_serial = 0;
        ocr_ov_cancel();
    }
    lt.pending_sel = cur;
    SetTimer(h, TIMER_LIVE_OCR, OV_LIVE_TEXT_DEBOUNCE_MS, NULL);
    lt.timer_on = true;
}

void ov_live_text_set_enabled(bool on)
{
    if (lt.enabled == on)
        return;
    lt.enabled = on;
    if (!on) {
        ov_live_text_reset();
        if (ov_active())
            refresh();
    } else {
        ov_live_text_on_state_change();
    }
}

void ov_live_text_ocr_available(void)
{
    if (lt.enabled && ocr_there)
        ov_live_text_on_state_change();
}

void ov_live_text_cancel_pending(void)
{
    stop_timer();
    if (lt.pending_serial > 0) {
        lt.pending_serial = 0;
        ocr_ov_cancel();
    }
    SetRectEmpty(&lt.pending_sel);
    ov_live_text_clear_sel();
}

void ov_live_text_reset(void)
{
    if (ov_active() && ov_get_int(OV_DRAG) == DR_LTEXT) {
        ov_put_int(OV_DRAG, DR_NONE);
        release_capture();
    }
    stop_timer();
    if (lt.pending_serial > 0) {
        lt.pending_serial = 0;
        ocr_ov_cancel();
    }
    SetRectEmpty(&lt.pending_sel);
    clear_text_data();
}

void ov_live_text_on_state_change(void)
{
    if (!ocr_scan_eligible_state()) {
        ov_live_text_cancel_pending();
        return;
    }
    RECT cur = ov_get_rc(OV_SEL);
    if (lt.text && !rect_eq(&cur, &lt.sel))
        clear_text_data();
    schedule_scan();
}

void ov_live_text_on_sel_changed(void)
{
    RECT cur = ov_get_rc(OV_SEL);
    if (lt.text && !rect_eq(&cur, &lt.sel))
        clear_text_data();
    if (lt.pending_serial > 0 && !rect_eq(&cur, &lt.pending_sel)) {
        lt.pending_serial = 0;
        SetRectEmpty(&lt.pending_sel);
        ocr_ov_cancel();
    }
    if (lt.timer_on && !rect_eq(&cur, &lt.pending_sel)) {
        stop_timer();
        SetRectEmpty(&lt.pending_sel);
    }
    schedule_scan();
}

void ov_live_text_on_tool_change(void)
{
    int tool = ov_get_int(OV_TOOL);
    if (tool == T_MARKER && ov_marker_smart_active()) {
        ov_live_text_clear_sel();
        ov_live_text_on_state_change();
        return;
    }
    if (tool != T_NONE) {
        ov_live_text_cancel_pending();
        return;
    }
    ov_live_text_on_state_change();
}

void ov_live_text_on_timer(void)
{
    stop_timer();
    if (!scan_eligible())
        return;
    RECT cur = ov_get_rc(OV_SEL);
    if (lt.text && rect_eq(&cur, &lt.sel))
        return;
    int w = cur.right - cur.left, h = cur.bottom - cur.top;
    if (w < 8 || h < 8 || (uint64_t)w * (uint64_t)h > OV_LIVE_TEXT_MAX_PIXELS) {
        SetRectEmpty(&lt.pending_sel);
        return;
    }
    int serial = lt.next_serial;
    if (serial <= 0 || serial == INT32_MAX)
        serial = 1;
    lt.next_serial = serial + 1;
    lt.pending_serial = serial;
    lt.pending_sel = cur;
    if (!ocr_ov_scan(serial, cur, ov_scale(), ov_get_hwnd(OV_DAEMON))) {
        lt.pending_serial = 0;
        SetRectEmpty(&lt.pending_sel);
    }
}

bool ov_live_text_apply(int serial, const void *wire, size_t size)
{
    if (!ocr_scan_eligible_state() || serial <= 0 || serial != lt.pending_serial)
        return false;
    RECT cur = ov_get_rc(OV_SEL);
    if (!rect_eq(&cur, &lt.pending_sel))
        return false;
    PinText *t = pin_text_from_wire(wire, size);
    if (!t)
        return false;
    clear_text_data();
    lt.text = t;
    lt.sel = cur;
    lt.pending_serial = 0;
    SetRectEmpty(&lt.pending_sel);
    sync_sel_flag();

    HWND h = ov_get_hwnd(OV_HWND);
    if (h && !ov_dialog_asking()) {
        POINT sp;
        if (GetCursorPos(&sp) && WindowFromPoint(sp) == h) {
            POINT pt = ov_get_pt(OV_CUR);
            if (ov_live_text_hit(pt) || ov_marker_hover_text(pt)) {
                SetCursor(cursor_for(pt));
                refresh();
            }
        }
    }
    return true;
}

void ov_live_text_clear_sel(void)
{
    if (!lt.text || !pin_text_has_sel(lt.text))
        return;
    pin_text_clear_sel(lt.text);
    sync_sel_flag();
    ov_put_int(OV_ACT_VER, ov_get_int(OV_ACT_VER) + 1);
}

bool ov_live_text_cancel_sel(void)
{
    bool dragging = ov_get_int(OV_DRAG) == DR_LTEXT;
    bool had_sel = ov_live_text_sel != 0;
    if (dragging) {
        ov_put_int(OV_DRAG, DR_NONE);
        release_capture();
    }
    if (!dragging && !had_sel)
        return false;
    ov_live_text_clear_sel();
    if (dragging)
        SetCursor(cursor_for(ov_get_pt(OV_CUR)));
    return true;
}

bool ov_live_text_hit(POINT p)
{
    if (!interactive_now() || !rect_has(&lt.sel, p.x, p.y))
        return false;
    return pin_text_hit(lt.text, (float)(p.x - lt.sel.left), (float)(p.y - lt.sel.top));
}

bool ov_live_text_suppress_picker(void)
{
    if (!interactive_now())
        return false;
    if (pin_text_has_sel(lt.text))
        return true;
    return ov_live_text_hit(ov_get_pt(OV_CUR));
}

bool ov_live_text_down(POINT p)
{
    if (!interactive_now() || !rect_has(&lt.sel, p.x, p.y))
        return false;
    PinPos pos;
    if (!pin_text_locate(lt.text, (float)(p.x - lt.sel.left), (float)(p.y - lt.sel.top), false, &pos))
        return false;
    lt.focus = pos;
    pin_text_select(lt.text, pos, pos);
    sync_sel_flag();
    ov_put_int(OV_ACT_VER, ov_get_int(OV_ACT_VER) + 1);
    return true;
}

void ov_live_text_move(POINT p)
{
    if (!lt.text)
        return;
    PinPos focus;
    if (!pin_text_locate(lt.text, (float)(p.x - lt.sel.left), (float)(p.y - lt.sel.top), true, &focus))
        return;
    if (focus.line == lt.focus.line && focus.ch == lt.focus.ch)
        return;
    lt.focus = focus;
    pin_text_extend(lt.text, focus);
    sync_sel_flag();
    ov_put_int(OV_ACT_VER, ov_get_int(OV_ACT_VER) + 1);
}

bool ov_live_text_select_all(void)
{
    if (!capture_eligible() || !lt.text || ov_get_int(OV_DRAG) != DR_NONE || !ov_live_text_sel)
        return false;
    RECT cur = ov_get_rc(OV_SEL);
    if (!rect_eq(&cur, &lt.sel))
        return false;
    pin_text_select_all(lt.text);
    sync_sel_flag();
    ov_put_int(OV_ACT_VER, ov_get_int(OV_ACT_VER) + 1);
    return true;
}

bool ov_live_text_get_sel(Str *out)
{
    if (!out || !lt.text || !pin_text_has_sel(lt.text))
        return false;
    return pin_text_copy_sel(lt.text, out);
}

bool ov_live_text_copy(void)
{
    Str text = {0};
    if (!ov_live_text_get_sel(&text)) {
        str_free(&text);
        return false;
    }
    bool ok = clip_put_text(ov_get_hwnd(OV_DAEMON), text.p);
    str_free(&text);
    const Shot *sh = (const Shot *)(O + OV_SHOT);
    RECT sel = ov_get_rc(OV_SEL);
    POINT mid = {sh->vx + (sel.left + sel.right) / 2, sh->vy + (sel.top + sel.bottom) / 2};
    notice_set_center(mid);
    notice_show(ok ? T(PIN_TEXT_COPIED) : T(COPY_FAILED), NULL, 1100);
    return true;
}

void ov_live_text_bounds(RECT *out)
{
    if (!out)
        return;
    if (!lt.text || !pin_text_has_sel(lt.text)) {
        SetRectEmpty(out);
        return;
    }
    RECT r = pin_text_sel_bounds(lt.text);
    if (rect_empty(&r)) {
        SetRectEmpty(out);
        return;
    }
    OffsetRect(&r, lt.sel.left, lt.sel.top);
    InflateRect(&r, 2, 2);
    *out = rect_isect(r, lt.sel);
}

void ov_live_text_draw(const Surf *s)
{
    if (!s || !lt.text || !pin_text_has_sel(lt.text))
        return;
    const POINT (*quads)[4];
    int n = pin_text_sel_quads(lt.text, &quads);
    int ox = lt.sel.left, oy = lt.sel.top;
    for (int i = 0; i < n; i++) {
        const POINT *q = quads[i];
        if (q[0].y == q[1].y && q[2].y == q[3].y && q[0].x == q[3].x && q[1].x == q[2].x) {
            RECT r = {q[0].x + ox, q[0].y + oy, q[2].x + ox, q[2].y + oy};
            d_fill_alpha(s, r, ACCENT, 88);
        } else {
            float xy[8];
            for (int j = 0; j < 4; j++) {
                xy[2 * j] = (float)(q[j].x + ox);
                xy[2 * j + 1] = (float)(q[j].y + oy);
            }
            d_convex(s, xy, 4, ACCENT, 88);
        }
    }
}

void ov_live_text_handoff_pin(void)
{
    if (!lt.text || ov_get_int(OV_NANN) != 0 || ov_beautify_active())
        return;
    RECT cur = ov_get_rc(OV_SEL);
    if (!rect_eq(&cur, &lt.sel))
        return;
    pin_text_clear_sel(lt.text);
    sync_sel_flag();
    PinText *t = lt.text;
    lt.text = NULL;
    SetRectEmpty(&lt.sel);
    pin_seed_next_text(t, cur.right - cur.left, cur.bottom - cur.top);
}

bool ov_live_text_has_data(void)
{
    return lt.text != NULL && capture_eligible();
}

void ov_live_text_on_hover(int id)
{
    if (!ocr_there)
        return;
    if (id == B_TRANSLATE || id == B_PRIVACY || id == B_OCR || id == B_OCRCOPY || id == T_MARKER)
        ocr_warm();
}

bool ov_live_text_marker_ready(void)
{
    if (!marker_snap_eligible() || !lt.text || O[OV_TE_ON] || O[OV_STYLE_PICK] ||
        ov_get_int(OV_PICK) >= 0 || ov_more_visible() || ov_style_popup_visible() ||
        GetKeyState(VK_MENU) < 0)
        return false;
    RECT cur = ov_get_rc(OV_SEL);
    return rect_eq(&cur, &lt.sel);
}

bool ov_live_text_marker_locate(POINT p, bool snap, int *out_line, int *out_ch)
{
    if (snap) {
        if (!marker_snap_eligible() || !lt.text)
            return false;
        RECT cur = ov_get_rc(OV_SEL);
        if (!rect_eq(&cur, &lt.sel))
            return false;
    } else {
        if (!ov_live_text_marker_ready() || !rect_has(&lt.sel, p.x, p.y))
            return false;
    }
    float sc = ov_scale();
    float px = snap ? 0.f : 6.f * sc;
    float py = snap ? 0.f : 4.f * sc;
    PinPos pos = {0};
    if (!pin_text_locate_pad(lt.text, (float)(p.x - lt.sel.left), (float)(p.y - lt.sel.top),
                             px, py, snap, &pos))
        return false;
    if (out_line) *out_line = pos.line;
    if (out_ch) *out_ch = pos.ch;
    return true;
}

bool ov_live_text_marker_hit(POINT p)
{
    int line = 0, ch = 0;
    return ov_live_text_marker_locate(p, false, &line, &ch);
}

int ov_live_text_marker_quads(int a_line, int a_ch, int f_line, int f_ch, POINT (*out)[4], int max_quads)
{
    if (!lt.text || !out || max_quads <= 0)
        return 0;
    RECT cur = ov_get_rc(OV_SEL);
    if (!rect_eq(&cur, &lt.sel))
        return 0;
    float sc = ov_scale();
    int nq = pin_text_range_quads(lt.text, (PinPos){a_line, a_ch}, (PinPos){f_line, f_ch},
                                  out, max_quads, 2.f * sc, 1.5f * sc);
    int ox = lt.sel.left, oy = lt.sel.top;
    for (int i = 0; i < nq; i++) {
        for (int j = 0; j < 4; j++) {
            out[i][j].x = CLAMPI(out[i][j].x + ox, lt.sel.left, lt.sel.right);
            out[i][j].y = CLAMPI(out[i][j].y + oy, lt.sel.top, lt.sel.bottom);
        }
    }
    return nq;
}

void ov_assist_reset(void)
{
    ov_live_text_reset();
    ov_qr_reset();
}

void ov_assist_cancel_pending(void)
{
    ov_live_text_cancel_pending();
    ov_qr_cancel_pending();
}

void ov_assist_on_state_change(void)
{
    ov_live_text_on_state_change();
    ov_qr_on_state_change();
}

void ov_assist_on_sel_changed(void)
{
    ov_live_text_on_sel_changed();
    ov_qr_on_sel_changed();
}

void ov_assist_on_tool_change(void)
{
    ov_live_text_on_tool_change();
    ov_qr_on_tool_change();
}

void ov_assist_clear_sel(void)
{
    ov_live_text_clear_sel();
    ov_qr_hide();
    ov_qr_schedule_layout();
}

void ov_assist_handoff_pin(void)
{
    ov_live_text_handoff_pin();
    ov_qr_handoff_pin();
}
