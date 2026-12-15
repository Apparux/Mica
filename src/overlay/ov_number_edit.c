/* Sequence number interactive drawing, inline callout text editing, and delete-renumber undo. */
#include "overlay/ov_number_internal.h"

bool ov_num_te_begin(int idx, bool fresh, const POINT *click_pt)
{
    int n = 0;
    OvAnno *ann = num_ann_list(&n);
    if (idx < 0 || idx >= n || !ann || ann[idx].tool != T_NUMBER)
        return false;
    OvAnno *a = &ann[idx];
    int need = a->ntext + 1;
    if (need > TEXT_MAX)
        return false;
    if (need > ov_get_int(OV_TE_CAP)) {
        void *buf;
        memcpy(&buf, O + OV_TE_BUF, sizeof buf);
        buf = mem_grow(buf, (size_t)need * sizeof(WCHAR));
        if (!buf)
            return false;
        memcpy(O + OV_TE_BUF, &buf, sizeof buf);
        ov_put_int(OV_TE_CAP, need);
    }

    pick_set(idx);
    ann = num_ann_list(&n);
    a = &ann[idx];

    g_ov_num.te_fresh = fresh;
    g_ov_num.te_radius = a->size;
    g_ov_num.te_val = num_val_of(a->num);
    g_ov_num.te_card = (a->ntext > 0 || fresh) ? num_meta_card(a) : (g_ov_num.style == NUM_STYLE_CARD);
    int te_style = (a->ntext > 0 || fresh) ? num_meta_style(a) : ov_text_style();
    uint16_t te_font = (a->ntext > 0 || fresh) ? num_font_of(a->num) : ov_text_font();
    if (a->ntext > 0 || fresh) {
        g_ov_num.te_tcolor_on = num_meta_has_tcolor(a);
        g_ov_num.te_tcolor = g_ov_num.te_tcolor_on ? num_meta_tcolor(a) : 0u;
    } else {
        g_ov_num.te_tcolor_on = (g_ov_num.text_color >= 0);
        g_ov_num.te_tcolor = g_ov_num.te_tcolor_on ? ((uint32_t)g_ov_num.text_color & 0xFFFFFFu) : 0u;
    }

    POINT pos = (a->npt >= 2) ? a->pt[1] : ov_num_default_callout_pos(a->pt[0], a->size);
    ov_put_pt(OV_TE_POS, pos);
    ov_put_int(OV_TE_PX, ov_num_font_px(g_ov_num.te_radius));
    ov_put_int(OV_TE_COLOR, (int)a->color);
    O[OV_TE_ON] = 1;
    O[OV_TE_STYLE] = (unsigned char)(te_style & TEXT_STYLE_MASK);
    num_te_font_put(te_font);
    ov_put_int(OV_TE_EDIT1, idx + 1);
    ov_put_int(OV_TE_LEN, a->ntext);
    uint32_t caret = ((uint32_t)a->ntext << 16) | (uint32_t)a->ntext;
    ov_put_int(OV_TE_CARET, (int)caret);

    WCHAR *tbuf;
    memcpy(&tbuf, O + OV_TE_BUF, sizeof tbuf);
    if (a->ntext > 0 && a->text)
        memcpy(tbuf, a->text, (size_t)a->ntext * sizeof(WCHAR));

    ImmAssociateContext(ov_get_hwnd(OV_HWND), ov_get_himc(OV_HIMC));
    text_caret_create();
    num_bump_act_ver();
    if (click_pt)
        text_caret_at(*click_pt, false);
    return true;
}

void ov_number_drag_update(POINT p)
{
    if (!O[OV_HAS_ACT])
        return;
    OvAnno *act = (OvAnno *)(O + OV_ACT);
    if (act->tool != T_NUMBER || act->npt <= 0)
        return;
    int thresh = MAXI(act->size, S(8));
    int dx = p.x - act->pt[0].x, dy = p.y - act->pt[0].y;
    if (act->npt < 2 && dx * dx + dy * dy <= thresh * thresh)
        return;
    POINT tpos = ov_num_drag_callout_pos(act->pt[0], p, act->size);
    if (act->npt < 2) {
        if (!anno_push(act, tpos))
            return;
        act->radius = num_meta_pack(g_ov_num.style == NUM_STYLE_CARD, ov_text_style(),
                                    g_ov_num.text_color >= 0,
                                    (uint32_t)(g_ov_num.text_color >= 0 ? g_ov_num.text_color : 0));
    } else {
        act->pt[1] = tpos;
    }
    num_bump_act_ver();
}

void ov_number_end_draw(bool interactive)
{
    ov_put_int(OV_DRAG, DR_NONE);
    if (!O[OV_HAS_ACT])
        return;
    OvAnno *act = (OvAnno *)(O + OV_ACT);
    O[OV_HAS_ACT] = 0;
    num_bump_act_ver();
    act->num = num_pack(num_val_of(act->num), ov_text_font());
    if (g_ov_num.next_override > 0) {
        g_ov_num.next_override++;
        if (g_ov_num.next_override > 999)
            g_ov_num.next_override = 999;
    }
    bool want_callout = interactive && (act->npt >= 2 || g_ov_num.style != NUM_STYLE_PLAIN);
    if (want_callout) {
        if (act->npt < 2) {
            if (!anno_push(act, ov_num_default_callout_pos(act->pt[0], act->size))) {
                commit_anno(act, false);
                return;
            }
        }
        act->radius = num_meta_pack(g_ov_num.style == NUM_STYLE_CARD, ov_text_style(),
                                    g_ov_num.text_color >= 0,
                                    (uint32_t)(g_ov_num.text_color >= 0 ? g_ov_num.text_color : 0));
        commit_anno(act, true);
        int idx = ov_get_int(OV_NANN) - 1;
        if (!ov_num_te_begin(idx, true, NULL)) {
            int n = 0;
            OvAnno *ann = num_ann_list(&n);
            if (idx >= 0 && idx < n) {
                ann[idx].npt = 1;
                ann[idx].radius = 0;
            }
            pick_clear();
        }
    } else {
        if (act->npt > 1)
            act->npt = 1;
        act->radius = 0;
        commit_anno(act, false);
    }
}

void ov_number_dblclick(int idx, POINT p)
{
    int n = 0;
    const OvAnno *ann = num_ann_list(&n);
    if (idx < 0 || idx >= n || ann[idx].tool != T_NUMBER)
        return;
    bool in_box = false;
    if (ann[idx].npt >= 2 && ann[idx].ntext > 0) {
        RECT box = rect_inflate(ov_num_anno_box(&ann[idx]), S(2));
        in_box = rect_has(&box, p.x, p.y);
    }
    ov_num_te_begin(idx, false, in_box ? &p : NULL);
}

bool ov_number_te_active(void)
{
    if (!O[OV_TE_ON])
        return false;
    int e = ov_get_int(OV_TE_EDIT1) - 1, n = 0;
    const OvAnno *ann = num_ann_list(&n);
    return e >= 0 && e < n && ann && ann[e].tool == T_NUMBER;
}

int ov_number_te_radius(void)
{
    return g_ov_num.te_radius > 0 ? g_ov_num.te_radius : ov_style_tool_px(T_NUMBER);
}

void ov_number_te_set_radius(int px)
{
    if (!ov_number_te_active() || px <= 0 || px == g_ov_num.te_radius)
        return;
    g_ov_num.te_radius = px;
    ov_put_int(OV_TE_PX, ov_num_font_px(px));
    DestroyCaret();
    text_caret_create();
    num_bump_act_ver();
}

bool ov_number_te_box(RECT *out)
{
    if (!ov_number_te_active())
        return false;
    const WCHAR *tbuf;
    memcpy(&tbuf, O + OV_TE_BUF, sizeof tbuf);
    int len = ov_get_int(OV_TE_LEN);
    int tstyle = (int)(O[OV_TE_STYLE] & TEXT_STYLE_MASK);
    RECT box = ov_num_callout_box(tbuf, len, ov_get_pt(OV_TE_POS), ov_number_te_radius(),
                                  tstyle, num_te_font_get(), true);
    if (out)
        *out = box;
    return true;
}

bool ov_number_te_bounds(RECT *out)
{
    if (!ov_number_te_active())
        return false;
    int e = ov_get_int(OV_TE_EDIT1) - 1, n = 0;
    const OvAnno *ann = num_ann_list(&n);
    if (e < 0 || e >= n)
        return false;
    int r = ov_number_te_radius();
    POINT c = ann[e].pt[0];
    int m = r + 3;
    RECT cr = {c.x - m, c.y - m, c.x + m + 1, c.y + m + 1};
    RECT box = {0};
    ov_number_te_box(&box);
    int fpx = ov_num_font_px(r);
    int bm = MAXI(4, fpx / 4 + 3);
    if (out)
        *out = rect_union(cr, rect_inflate(box, bm));
    return true;
}

bool ov_number_te_hit(POINT p)
{
    RECT box = {0};
    if (!ov_number_te_box(&box))
        return false;
    RECT hit = rect_inflate(box, S(2));
    return rect_has(&hit, p.x, p.y);
}

void ov_number_te_draw_chrome(const Surf *s, HDC dc)
{
    if (!ov_number_te_active() || !s)
        return;
    int e = ov_get_int(OV_TE_EDIT1) - 1, n = 0;
    const OvAnno *ann = num_ann_list(&n);
    if (e < 0 || e >= n)
        return;

    int r = ov_number_te_radius();
    uint32_t col = (uint32_t)ov_get_int(OV_TE_COLOR);
    POINT c = ann[e].pt[0];
    RECT box = {0};
    ov_number_te_box(&box);

    float sx, sy, qx, qy;
    if (ov_num_connector_endpoints(c, r, box, &sx, &sy, &qx, &qy))
        d_line(s, sx, sy, qx, qy, ov_num_line_w(r), col, 255);
    ov_num_draw_circle(s, dc, c, r, g_ov_num.te_val, col);
    ov_num_draw_box_chrome(s, box, r, col, ov_number_te_text_color(), g_ov_num.te_card);
}

void ov_number_te_end(bool keep)
{
    g_ov_num.te_was_blank_fresh = false;
    if (!O[OV_TE_ON])
        return;
    O[OV_TE_ON] = 0;
    DestroyCaret();
    KillTimer(ov_get_hwnd(OV_HWND), TIMER_CARET);
    ImmAssociateContext(ov_get_hwnd(OV_HWND), NULL);

    int e = ov_get_int(OV_TE_EDIT1) - 1;
    ov_put_int(OV_TE_EDIT1, 0);

    const WCHAR *tbuf;
    memcpy(&tbuf, O + OV_TE_BUF, sizeof tbuf);
    int len = ov_get_int(OV_TE_LEN);
    bool blank = true;
    for (int i = 0; i < len; i++) {
        if (tbuf[i] != L' ' && tbuf[i] != L'\n') {
            blank = false;
            break;
        }
    }

    int n = 0;
    OvAnno *ann = num_ann_list(&n);
    if (e >= 0 && e < n && ann && ann[e].tool == T_NUMBER) {
        OvAnno *a = &ann[e];
        uint32_t te_col = (uint32_t)ov_get_int(OV_TE_COLOR);
        int te_r = ov_number_te_radius();
        POINT te_pos = ov_get_pt(OV_TE_POS);
        int packed_num = num_pack(g_ov_num.te_val, num_te_font_get());
        int new_rad = num_meta_pack(g_ov_num.te_card, (int)(O[OV_TE_STYLE] & TEXT_STYLE_MASK),
                                    g_ov_num.te_tcolor_on, g_ov_num.te_tcolor);

        if (g_ov_num.te_fresh) {
            a->size = te_r;
            a->color = te_col;
            a->num = packed_num;
            if (!keep || blank) {
                if (keep && blank)
                    g_ov_num.te_was_blank_fresh = true;
                mem_free(a->text);
                a->text = NULL;
                a->ntext = 0;
                a->npt = 1;
                a->radius = 0;
            } else {
                WCHAR *dup = wcs_dup(tbuf, len);
                if (dup) {
                    mem_free(a->text);
                    a->text = dup;
                    a->ntext = len;
                    if (a->npt >= 2)
                        a->pt[1] = te_pos;
                    a->radius = new_rad;
                } else {
                    a->npt = 1;
                    a->radius = 0;
                }
            }
        } else if (keep) {
            if (blank) {
                bool had_box = a->ntext > 0 || a->npt >= 2 || a->radius != 0;
                bool meta_changed = a->size != te_r || a->color != te_col || a->num != packed_num;
                if (had_box || meta_changed) {
                    OvAnno old = {0};
                    if (anno_copy(&old, a) && op_push(OP_EDIT, e, &old)) {
                        mem_free(a->text);
                        a->text = NULL;
                        a->ntext = 0;
                        a->npt = 1;
                        a->radius = 0;
                        a->size = te_r;
                        a->color = te_col;
                        a->num = packed_num;
                    }
                }
            } else {
                bool changed = a->npt < 2 || a->pt[1].x != te_pos.x || a->pt[1].y != te_pos.y ||
                               a->ntext != len || a->size != te_r || a->color != te_col ||
                               a->num != packed_num || a->radius != new_rad ||
                               (a->text && memcmp(a->text, tbuf, (size_t)len * sizeof(WCHAR)) != 0);
                if (changed) {
                    WCHAR *dup = wcs_dup(tbuf, len);
                    OvAnno old = {0};
                    if (dup && anno_copy(&old, a)) {
                        if (a->cap < 2) {
                            POINT *pt = mem_grow(a->pt, 2 * sizeof *pt);
                            if (pt) {
                                a->pt = pt;
                                a->cap = 2;
                            }
                        }
                        if (a->cap >= 2 && op_push(OP_EDIT, e, &old)) {
                            mem_free(a->text);
                            a->text = dup;
                            a->ntext = len;
                            a->pt[1] = te_pos;
                            a->npt = 2;
                            a->size = te_r;
                            a->color = te_col;
                            a->num = packed_num;
                            a->radius = new_rad;
                            dup = NULL;
                        } else {
                            anno_free(&old);
                        }
                    }
                    mem_free(dup);
                }
            }
        }
    }

    g_ov_num.te_fresh = false;
    g_ov_num.te_tcolor_on = false;
    g_ov_num.te_tcolor = 0;
    if (ov_get_int(OV_PICK) == e)
        pick_clear();
    ov_put_int(OV_TE_LEN, 0);
    num_bump_act_ver();
}

bool ov_number_on_delete(const OvAnno *removed)
{
    if (!removed || removed->tool != T_NUMBER)
        return false;
    g_ov_num.next_override = 0;

    int d = num_val_of(removed->num), n = 0;
    OvAnno *ann = num_ann_list(&n);
    bool any_higher = false;
    for (int i = 0; i < n; i++) {
        if (ann[i].tool != T_NUMBER)
            continue;
        int v = num_val_of(ann[i].num);
        if (v == d)
            return false;
        if (v > d)
            any_higher = true;
    }
    if (!any_higher)
        return false;
    for (int i = 0; i < n; i++) {
        if (ann[i].tool == T_NUMBER) {
            int v = num_val_of(ann[i].num);
            if (v > d)
                ann[i].num = num_pack(v - 1, num_font_of(ann[i].num));
        }
    }
    return true;
}

void ov_number_apply_del_renum(void *op_raw, bool back)
{
    OvOp *op = (OvOp *)op_raw;
    if (!op)
        return;
    int n = 0;
    OvAnno *ann;
    if (back) {
        int d = num_val_of(op->a.num);
        if (!list_insert(op->idx, &op->a))
            return;
        ann = num_ann_list(&n);
        for (int i = 0; i < n; i++) {
            if (i != op->idx && ann[i].tool == T_NUMBER) {
                int v = num_val_of(ann[i].num);
                if (v >= d)
                    ann[i].num = num_pack(v + 1, num_font_of(ann[i].num));
            }
        }
    } else {
        list_remove(op->idx, &op->a);
        int d = num_val_of(op->a.num);
        ann = num_ann_list(&n);
        for (int i = 0; i < n; i++) {
            if (ann[i].tool == T_NUMBER) {
                int v = num_val_of(ann[i].num);
                if (v > d)
                    ann[i].num = num_pack(v - 1, num_font_of(ann[i].num));
            }
        }
    }
}
