/* Highlighter (T_MARKER) mode state, OCR text-snap dragging, smoothing, and button rendering. */
#include "overlay/ov_internal.h"
#include "overlay/ov_cursor.h"
#include "shared/ocr/pin_text.h"
#include <math.h>

enum { MK_DRAG_NONE, MK_DRAG_TEXT, MK_DRAG_FREE, MK_DRAG_LINE, MK_DRAG_AREA };

static int marker_mode = MARKER_SMART;
static int drag_kind = MK_DRAG_NONE;
static int anchor_line, anchor_ch, focus_line, focus_ch;
static bool shift_straight;
static POINT *raw_pts;
static int raw_n, raw_cap;

static bool push_raw(POINT p)
{
    if (raw_n >= raw_cap) {
        int next = raw_cap ? raw_cap * 2 : 64;
        POINT *buf = mem_grow(raw_pts, (size_t)next * sizeof *buf);
        if (!buf)
            return false;
        raw_pts = buf;
        raw_cap = next;
    }
    raw_pts[raw_n++] = p;
    return true;
}

static bool ensure_act_cap(OvAnno *act, int need)
{
    if (need <= 0)
        return true;
    if (act->cap >= need)
        return true;
    int next = act->cap ? act->cap : 16;
    while (next < need)
        next *= 2;
    POINT *buf = mem_grow(act->pt, (size_t)next * sizeof *buf);
    if (!buf)
        return false;
    act->pt = buf;
    act->cap = next;
    return true;
}

int ov_marker_mode(void)
{
    return CLAMPI(marker_mode, MARKER_SMART, MARKER_AREA);
}

void ov_marker_mode_load(int mode)
{
    marker_mode = CLAMPI(mode, MARKER_SMART, MARKER_AREA);
}

int ov_marker_active_mode(void)
{
    const OvAnno *a = ov_picked();
    if (a && a->tool == T_MARKER) {
        if (a->fill == MARKER_LINE || a->fill == MARKER_AREA)
            return a->fill;
        return MARKER_SMART;
    }
    return ov_marker_mode();
}

bool ov_marker_smart_active(void)
{
    return ov_marker_mode() == MARKER_SMART;
}

void ov_marker_set_mode(int mode)
{
    mode = CLAMPI(mode, MARKER_SMART, MARKER_AREA);
    OvAnno *a = ov_picked();
    if (a && a->tool == T_MARKER) {
        int cur = (a->fill == MARKER_LINE || a->fill == MARKER_AREA) ? a->fill : MARKER_SMART;
        if (cur != mode) {
            pick_clear();
            ov_put_int(OV_TOOL, T_MARKER);
        }
    }
    marker_mode = mode;
    ov_live_text_on_tool_change();
    if (O[OV_ACTIVE] && ov_get_int(OV_PHASE) == PH_EDIT) {
        HCURSOR c = cursor_for(ov_get_pt(OV_CUR));
        if (c)
            SetCursor(c);
    }
}

void ov_marker_reset(void)
{
    mem_free(raw_pts);
    raw_pts = NULL;
    raw_n = 0;
    raw_cap = 0;
    drag_kind = MK_DRAG_NONE;
    shift_straight = false;
    anchor_line = anchor_ch = focus_line = focus_ch = 0;
}

void ov_marker_cancel_draw(void)
{
    drag_kind = MK_DRAG_NONE;
    raw_n = 0;
    shift_straight = false;
}

void ov_marker_begin_draw(POINT p)
{
    OvAnno *act = (OvAnno *)(O + OV_ACT);
    anno_free(act);
    memset(act, 0, sizeof *act);
    act->tool = T_MARKER;
    act->color = ov_style_active_color();
    act->size = ov_style_tool_px(T_MARKER);
    drag_kind = MK_DRAG_NONE;
    raw_n = 0;
    shift_straight = false;

    int mode = ov_marker_mode();
    if (mode == MARKER_AREA) {
        act->fill = MARKER_AREA;
        act->radius = MAXI(1, (int)lroundf(4.f * ov_scale()));
        if (!anno_push(act, p) || !anno_push(act, p)) {
            anno_free(act);
            return;
        }
        drag_kind = MK_DRAG_AREA;
    } else if (mode == MARKER_LINE) {
        act->fill = MARKER_LINE;
        if (!anno_push(act, p) || !anno_push(act, p)) {
            anno_free(act);
            return;
        }
        drag_kind = MK_DRAG_LINE;
    } else {
        int al = 0, ac = 0;
        if (ov_live_text_marker_ready() && ov_live_text_marker_locate(p, false, &al, &ac)) {
            drag_kind = MK_DRAG_TEXT;
            anchor_line = focus_line = al;
            anchor_ch = focus_ch = ac;
            act->fill = MARKER_TEXT;
            act->radius = MAXI(1, (int)lroundf(3.f * ov_scale()));
        } else {
            if (!push_raw(p) || !anno_push(act, p)) {
                raw_n = 0;
                anno_free(act);
                return;
            }
            drag_kind = MK_DRAG_FREE;
            act->fill = MARKER_SMART;
            if (GetKeyState(VK_SHIFT) < 0) {
                if (!anno_push(act, p)) {
                    raw_n = 0;
                    anno_free(act);
                    drag_kind = MK_DRAG_NONE;
                    return;
                }
                shift_straight = true;
                act->fill = MARKER_LINE;
            }
        }
    }

    O[OV_HAS_ACT] = 1;
    ov_put_int(OV_DRAG, DR_DRAW);
    ov_put_int(OV_ACT_VER, ov_get_int(OV_ACT_VER) + 1);
}

void ov_marker_drag_update(POINT p)
{
    if (!O[OV_HAS_ACT])
        return;
    OvAnno *act = (OvAnno *)(O + OV_ACT);
    p = ov_clamp_sel_pt(p);

    if (drag_kind == MK_DRAG_AREA) {
        act->pt[1] = ov_clamp_sel_constrain(act->pt[0], constrain(act->pt[0], p, T_HIGHLIGHT), T_HIGHLIGHT);
        ov_put_int(OV_ACT_VER, ov_get_int(OV_ACT_VER) + 1);
        return;
    }
    if (drag_kind == MK_DRAG_LINE) {
        act->pt[1] = ov_clamp_sel_constrain(act->pt[0], constrain(act->pt[0], p, T_LINE), T_LINE);
        ov_put_int(OV_ACT_VER, ov_get_int(OV_ACT_VER) + 1);
        return;
    }
    if (drag_kind == MK_DRAG_TEXT) {
        int fl = 0, fc = 0;
        if (!ov_live_text_marker_locate(p, true, &fl, &fc))
            return;
        if (fl == focus_line && fc == focus_ch)
            return;
        focus_line = fl;
        focus_ch = fc;

        POINT stack_quads[64][4];
        POINT (*quads)[4] = stack_quads;
        int maxq = COUNTOF(stack_quads);
        int span = (focus_line >= anchor_line ? focus_line - anchor_line : anchor_line - focus_line) + 1;
        if (span > maxq) {
            maxq = PIN_OCR_MAX_LINES;
            quads = mem_alloc((size_t)maxq * sizeof *quads);
            if (!quads)
                return;
        }
        int nq = ov_live_text_marker_quads(anchor_line, anchor_ch, focus_line, focus_ch, quads, maxq);
        if (nq > 0 && ensure_act_cap(act, nq * 4)) {
            memcpy(act->pt, quads, (size_t)nq * sizeof *quads);
            act->npt = nq * 4;
        } else if (nq <= 0) {
            act->npt = 0;
        }
        if (quads != stack_quads)
            mem_free(quads);
        ov_put_int(OV_ACT_VER, ov_get_int(OV_ACT_VER) + 1);
        return;
    }
    if (drag_kind == MK_DRAG_FREE) {
        bool shift = GetKeyState(VK_SHIFT) < 0;
        if (shift) {
            shift_straight = true;
            POINT p0 = raw_n > 0 ? raw_pts[0] : p;
            POINT b = ov_clamp_sel_constrain(p0, constrain(p0, p, T_LINE), T_LINE);
            if (ensure_act_cap(act, 2)) {
                act->pt[0] = p0;
                act->pt[1] = b;
                act->npt = 2;
                act->fill = MARKER_LINE;
                ov_put_int(OV_ACT_VER, ov_get_int(OV_ACT_VER) + 1);
            }
            return;
        }
        if (shift_straight) {
            shift_straight = false;
            act->fill = MARKER_SMART;
            raw_n = 0;
            if (act->npt >= 2) {
                push_raw(act->pt[0]);
                push_raw(act->pt[1]);
            }
        }
        int min_step = MAXI(1, (int)lroundf(2.f * ov_scale()));
        if (raw_n > 0) {
            POINT last = raw_pts[raw_n - 1];
            int dx = p.x - last.x, dy = p.y - last.y;
            if ((dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy) < min_step)
                return;
        }
        if (!push_raw(p) || !ensure_act_cap(act, raw_n))
            return;
        act->npt = ov_marker_smooth_points(raw_pts, raw_n, ov_scale(), act->pt);
        ov_put_int(OV_ACT_VER, ov_get_int(OV_ACT_VER) + 1);
    }
}

void ov_marker_end_draw(void)
{
    ov_put_int(OV_DRAG, DR_NONE);
    if (!O[OV_HAS_ACT])
        return;

    OvAnno *act = (OvAnno *)(O + OV_ACT);
    O[OV_HAS_ACT] = 0;
    ov_put_int(OV_ACT_VER, ov_get_int(OV_ACT_VER) + 1);

    int kind = drag_kind;
    bool was_shift = shift_straight;
    drag_kind = MK_DRAG_NONE;
    shift_straight = false;

    if (kind == MK_DRAG_TEXT) {
        if (act->npt < 4)
            act_drop();
        else
            commit_anno(act, false);
        raw_n = 0;
        return;
    }

    if (act->npt < 1 || !act->pt) {
        raw_n = 0;
        act_drop();
        return;
    }

    POINT p0 = act->pt[0], p1 = act->pt[act->npt - 1];
    int dx = p1.x - p0.x, dy = p1.y - p0.y;
    int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;

    if (kind == MK_DRAG_AREA) {
        if (ax < 2 || ay < 2) {
            raw_n = 0;
            act_drop();
            return;
        }
        act->pt[0] = (POINT){MINI(p0.x, p1.x), MINI(p0.y, p1.y)};
        act->pt[1] = (POINT){MAXI(p0.x, p1.x), MAXI(p0.y, p1.y)};
        act->npt = 2;
        commit_anno(act, ov_reedit_mode() != OV_REEDIT_NEVER);
        raw_n = 0;
        return;
    }

    if (kind == MK_DRAG_LINE) {
        if (ax + ay < 3) {
            raw_n = 0;
            act_drop();
            return;
        }
        commit_anno(act, ov_reedit_mode() != OV_REEDIT_NEVER);
        raw_n = 0;
        return;
    }

    if (kind == MK_DRAG_FREE) {
        if (was_shift) {
            if (ax + ay < 3)
                act_drop();
            else
                commit_anno(act, false);
            raw_n = 0;
            return;
        }
        if (raw_n >= 2 && GetKeyState(VK_MENU) >= 0) {
            POINT sa = {0}, sb = {0};
            if (ov_marker_try_straighten(raw_pts, raw_n, act->size, ov_scale(), &sa, &sb) &&
                ensure_act_cap(act, 2)) {
                act->pt[0] = ov_clamp_sel_pt(sa);
                act->pt[1] = ov_clamp_sel_pt(sb);
                act->npt = 2;
                act->fill = MARKER_LINE;
            }
        }
        commit_anno(act, false);
        raw_n = 0;
        return;
    }

    raw_n = 0;
    act_drop();
}

bool ov_marker_on_shift(void)
{
    if (ov_get_int(OV_PHASE) != PH_EDIT || ov_get_int(OV_DRAG) != DR_DRAW || !O[OV_HAS_ACT])
        return false;
    const OvAnno *act = (const OvAnno *)(O + OV_ACT);
    if (act->tool != T_MARKER || drag_kind == MK_DRAG_TEXT)
        return false;
    ov_marker_drag_update(ov_get_pt(OV_CUR));
    return true;
}

bool ov_marker_hover_text(POINT p)
{
    return ov_get_int(OV_TOOL) == T_MARKER && ov_marker_mode() == MARKER_SMART &&
           ov_live_text_marker_ready() && ov_live_text_marker_hit(p);
}

bool ov_marker_draw_button(const Surf *s, int id, const RECT *button)
{
    if (!s || !button || id < B_FILL || id > B_FILL + SHAPE_GRADIENT)
        return false;
    int mode = id - B_FILL;
    float sc = ov_scale();
    uint32_t col = ui_pal[ov_style_active(id) ? P_ICON_ON : P_ICON];
    float cx = (float)(button->left + button->right) * 0.5f;
    float cy = (float)(button->top + button->bottom) * 0.5f;
    if (mode == MARKER_SMART) {
        int bl = (int)lroundf(cx - 7.5f * sc);
        int br = (int)lroundf(cx + 3.5f * sc);
        int bt = (int)lroundf(cy - 5.5f * sc);
        int bb = (int)lroundf(cy + 5.5f * sc);
        ui_round_fill(s, (RECT){bl, bt, br, bb}, 2.0f * sc, col, 68);
        float lw = MAXI(1.2f, 1.4f * sc);
        d_line(s, cx - 5.8f * sc, cy - 2.3f * sc, cx + 1.8f * sc, cy - 2.3f * sc, lw, col, 255);
        d_line(s, cx - 5.8f * sc, cy + 2.3f * sc, cx + 0.6f * sc, cy + 2.3f * sc, lw, col, 255);
        float ix = cx + 5.8f * sc, it = cy - 5.5f * sc, ib = cy + 5.5f * sc, sw = 1.9f * sc;
        d_line(s, ix, it, ix, ib, MAXI(1.1f, 1.3f * sc), col, 255);
        d_line(s, ix - sw, it, ix + sw, it, MAXI(1.0f, 1.1f * sc), col, 255);
        d_line(s, ix - sw, ib, ix + sw, ib, MAXI(1.0f, 1.1f * sc), col, 255);
    } else if (mode == MARKER_LINE) {
        d_line(s, cx - 6.8f * sc, cy, cx + 6.8f * sc, cy, MAXI(3.0f, 4.2f * sc), col, 230);
    } else {
        int pad = MAXI(3, (button->right - button->left) / 4);
        RECT r = rect_inflate(*button, -pad);
        ui_round_fill(s, r, 2.5f * sc, col, 75);
        ui_round_border(s, r, 2.5f * sc, MAXI(1.3f, 1.6f * sc), col, 255);
    }
    return true;
}
