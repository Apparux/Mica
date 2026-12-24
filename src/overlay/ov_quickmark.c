/* Selection clamping, Quick-Mark smart-snap state machine, and privacy redaction boxes. */
#include "overlay/ov_internal.h"
#include "overlay/ov_more.h"
#include "overlay/snap.h"

static bool qm_active;
static bool qm_valid;
static RECT qm_rc;

/* Reserve everything before committing the first mask. Each mask then uses
 * the normal annotation undo, rendering and export paths. */
static bool reserve_list(int ptr, int cap, int needed, size_t stride)
{
    if (ov_get_int(cap) >= needed) return true;
    void *items;
    memcpy(&items, O + ptr, sizeof items);
    items = mem_grow(items, (size_t)needed * stride);
    if (!items) return false;
    memcpy(O + ptr, &items, sizeof items);
    ov_put_int(cap, needed);
    return true;
}

bool ov_privacy_add(const RECT *boxes, int count, RECT selection)
{
    if (!reserve_list(OV_ANN, OV_ANN_CAP, ov_get_int(OV_NANN) + count, AN_BYTES) ||
        !reserve_list(OV_OPS, OV_OPS_CAP, ov_get_int(OV_NOPS) + count, OPR_BYTES)) return false;
    OvAnno *ann = mem_alloc((size_t)count * sizeof *ann);
    if (!ann) return false;
    int n = 0;
    for (; n < count; ++n) {
        RECT box = boxes[n];
        POINT *pt = mem_alloc(2 * sizeof *pt);
        if (!pt) break;
        pt[0] = (POINT){selection.left + box.left, selection.top + box.top};
        pt[1] = (POINT){selection.left + box.right - 1, selection.top + box.bottom - 1};
        int block = CLAMPI((box.bottom - box.top) / 2, 10, 40);
        ann[n] = (OvAnno){.tool = T_MOSAIC, .size = block, .pt = pt, .cap = 2, .npt = 2};
    }
    if (n == count) canvas_cover_sel(1);
    bool ready = n == count && O[OV_CANVAS_OK];
    if (ready) {
        for (int i = 0; i < count; ++i) commit_anno(&ann[i], false);
    } else {
        for (int i = 0; i < n; ++i) mem_free(ann[i].pt);
    }
    mem_free(ann);
    return ready;
}

bool ov_clip_selection(void)
{
    return ov_picture || ov_style_prefs()->clip_selection;
}

POINT ov_clamp_sel_pt(POINT p)
{
    if (!ov_clip_selection())
        return p;
    RECT sel = ov_get_rc(OV_SEL);
    if (rect_empty(&sel))
        return p;
    return (POINT){CLAMPI(p.x, sel.left, sel.right - 1), CLAMPI(p.y, sel.top, sel.bottom - 1)};
}

POINT ov_clamp_sel_constrain(POINT a, POINT b, int tool)
{
    if (!ov_clip_selection())
        return b;
    RECT sel = ov_get_rc(OV_SEL);
    if (rect_empty(&sel) || rect_has(&sel, b.x, b.y))
        return b;
    if (GetKeyState(VK_SHIFT) < 0) {
        int dx = b.x - a.x, dy = b.y - a.y;
        int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
        if (ax > 0 && ay > 0 && ax == ay &&
            (tool == T_RECT || tool == T_ELLIPSE || tool == T_MOSAIC || tool == T_SPOT ||
             tool == T_LENS || tool == T_HIGHLIGHT || tool == T_LINE || tool == T_ARROW ||
             tool == T_MARKER)) {
            int mx = dx > 0 ? (sel.right - 1 - a.x) : (a.x - sel.left);
            int my = dy > 0 ? (sel.bottom - 1 - a.y) : (a.y - sel.top);
            int m = MINI(ax, MINI(MAXI(0, mx), MAXI(0, my)));
            return (POINT){a.x + (dx > 0 ? m : -m), a.y + (dy > 0 ? m : -m)};
        }
    }
    return ov_clamp_sel_pt(b);
}

POINT ov_clamp_sel_delta(const OvAnno *orig, POINT delta)
{
    if (!ov_clip_selection() || !orig || orig->npt <= 0)
        return delta;
    RECT sel = ov_get_rc(OV_SEL);
    if (rect_empty(&sel))
        return delta;

    RECT b;
    if (orig->tool == T_TEXT) {
        int px_packed = (orig->size & TEXT_PX_MASK) |
                        ((orig->style & TEXT_STYLE_MASK) << TEXT_STYLE_SHIFT) |
                        ((((unsigned)orig->style >> AN_FONT_SHIFT) & TEXT_FONT_MASK) << TEXT_FONT_SHIFT);
        b = text_box(orig->text ? orig->text : L"", orig->ntext, orig->pt[0], px_packed, NULL, NULL);
        if (rect_empty(&b))
            b = (RECT){orig->pt[0].x, orig->pt[0].y, orig->pt[0].x + 1, orig->pt[0].y + 1};
    } else if (orig->tool == T_NUMBER) {
        ov_number_bounds(&b, orig);
        if (b.right - b.left > 6 && b.bottom - b.top > 6)
            b = rect_inflate(b, -3);
    } else {
        int minx = orig->pt[0].x, maxx = minx;
        int miny = orig->pt[0].y, maxy = miny;
        for (int i = 1; i < orig->npt; ++i) {
            if (orig->pt[i].x < minx) minx = orig->pt[i].x;
            if (orig->pt[i].x > maxx) maxx = orig->pt[i].x;
            if (orig->pt[i].y < miny) miny = orig->pt[i].y;
            if (orig->pt[i].y > maxy) maxy = orig->pt[i].y;
        }
        b = (RECT){minx, miny, maxx + 1, maxy + 1};
    }

    int dx = delta.x, dy = delta.y;
    if (b.right - b.left <= sel.right - sel.left)
        dx = CLAMPI(dx, sel.left - b.left, sel.right - b.right);
    else
        dx = CLAMPI(dx, sel.left - orig->pt[0].x, sel.right - 1 - orig->pt[0].x);

    if (b.bottom - b.top <= sel.bottom - sel.top)
        dy = CLAMPI(dy, sel.top - b.top, sel.bottom - b.bottom);
    else
        dy = CLAMPI(dy, sel.top - orig->pt[0].y, sel.bottom - 1 - orig->pt[0].y);

    return (POINT){dx, dy};
}

POINT ov_clamp_sel_text_pos(POINT pos, int line_h)
{
    if (!ov_clip_selection())
        return pos;
    RECT sel = ov_get_rc(OV_SEL);
    if (rect_empty(&sel))
        return pos;
    int max_y = (line_h > 0 && sel.bottom - sel.top >= line_h) ? (sel.bottom - line_h) : (sel.bottom - 1);
    return (POINT){CLAMPI(pos.x, sel.left, sel.right - 1), CLAMPI(pos.y, sel.top, MAXI(sel.top, max_y))};
}

void ov_clamp_sel_box(RECT *r)
{
    if (!ov_clip_selection() || !r)
        return;
    RECT sel = ov_get_rc(OV_SEL);
    if (sel.right - sel.left < 2 || sel.bottom - sel.top < 2)
        return;
    r->left = CLAMPI(r->left, sel.left, sel.right - 2);
    r->right = CLAMPI(r->right, r->left + 2, sel.right);
    r->top = CLAMPI(r->top, sel.top, sel.bottom - 2);
    r->bottom = CLAMPI(r->bottom, r->top + 2, sel.bottom);
}

bool ov_tool_is_freehand(void)
{
    int tool = ov_get_int(OV_TOOL);
    return tool == T_PEN || (tool == T_MARKER && ov_marker_smart_active()) ||
           (tool == T_MOSAIC && ov_style_mosaic_mode() == MOSAIC_BRUSH);
}

bool ov_quick_mark_enabled(void)
{
    return !ov_picture && !ov_replaying && ov_style_prefs()->quick_mark == ANNO_QUICK_ON; /* no windows are in those */
}

bool ov_quick_mark_tool_ok(void)
{
    int tool = ov_get_int(OV_TOOL);
    if (tool == T_RECT || tool == T_ELLIPSE || tool == T_SPOT || tool == T_LENS)
        return true;
    if (tool == T_MARKER)
        return ov_marker_mode() == MARKER_AREA;
    if (tool == T_MOSAIC)
        return ov_style_mosaic_mode() != MOSAIC_BRUSH;
    return false;
}

bool ov_quick_mark_active(void)
{
    return qm_active;
}

bool ov_quick_mark_box(RECT *out)
{
    if (!qm_active || !qm_valid || rect_empty(&qm_rc))
        return false;
    if (out)
        *out = qm_rc;
    return true;
}

bool ov_quick_mark_down(POINT p)
{
    if (!ov_quick_mark_enabled() || !ov_quick_mark_tool_ok())
        return false;
    if (ov_get_int(OV_PHASE) != PH_EDIT || O[OV_TE_ON] || ov_get_int(OV_PICK) >= 0 ||
        ov_get_int(OV_DRAG) != DR_NONE || O[OV_STYLE_PICK] || O[OV_EXPANDING] ||
        O[OV_PICKER] || O[OV_RULER])
        return false;
    if (ov_style_popup_visible() || ov_more_visible())
        return false;
    RECT sel = ov_get_rc(OV_SEL);
    if (!rect_has(&sel, p.x, p.y) || tb_hit(p) != 0)
        return false;
    RECT rc = {0};
    if (!snap_query_rect(p, sel, &rc))
        return false;
    ov_preview_hide();
    qm_active = true;
    qm_valid = true;
    qm_rc = rc;
    ov_put_int(OV_ACT_VER, ov_get_int(OV_ACT_VER) + 1);
    return true;
}

bool ov_quick_mark_move(POINT p)
{
    if (!qm_active)
        return false;
    RECT sel = ov_get_rc(OV_SEL);
    RECT rc = {0};
    bool valid = rect_has(&sel, p.x, p.y) && snap_query_rect(p, sel, &rc);
    if (valid != qm_valid || (valid && !rect_eq(&rc, &qm_rc))) {
        qm_valid = valid;
        qm_rc = valid ? rc : (RECT){0};
        ov_put_int(OV_ACT_VER, ov_get_int(OV_ACT_VER) + 1);
    }
    return true;
}

bool ov_quick_mark_up(POINT p, RECT *out_commit)
{
    if (out_commit)
        *out_commit = (RECT){0};
    if (!qm_active)
        return false;
    RECT sel = ov_get_rc(OV_SEL);
    RECT rc = {0};
    bool ok = rect_has(&sel, p.x, p.y) && snap_query_rect(p, sel, &rc);
    if (!ok && qm_valid && rect_has(&sel, p.x, p.y)) {
        rc = qm_rc;
        ok = true;
    }
    qm_active = false;
    qm_valid = false;
    qm_rc = (RECT){0};
    ov_put_int(OV_ACT_VER, ov_get_int(OV_ACT_VER) + 1);
    if (ok && out_commit && rc.right - rc.left >= 2 && rc.bottom - rc.top >= 2)
        *out_commit = rc;
    return true;
}

bool ov_quick_mark_cancel(void)
{
    if (!qm_active)
        return false;
    qm_active = false;
    qm_valid = false;
    qm_rc = (RECT){0};
    ov_put_int(OV_ACT_VER, ov_get_int(OV_ACT_VER) + 1);
    return true;
}

bool ov_quick_mark_on_snap(void)
{
    if (ov_get_int(OV_PHASE) != PH_EDIT || !ov_quick_mark_enabled())
        return false;
    POINT cur = ov_get_pt(OV_CUR);
    snap_edit_follow(cur);
    if (!qm_active)
        return false;
    RECT old_rc = qm_rc;
    bool old_v = qm_valid;
    ov_quick_mark_move(cur);
    return qm_valid != old_v || (qm_valid && !rect_eq(&old_rc, &qm_rc));
}
