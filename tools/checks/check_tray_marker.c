/* Highlighter (T_MARKER) mode switching, smoothing, straightening, handles, and multiply rendering checks. */
#include "core/common.h"
#include "core/lang.h"
#include "capture/shot_layout.inc"
#include "image/image.h"
#include "overlay/ov_internal.h"
#include "shared/draw/draw.h"

extern void tray_check(bool ok, const char *message);

extern void place_toolbar(void *vis);
extern void quick_mark_commit(const RECT *rc);
extern void annos_reset(void);
extern void canvas_free(void);
extern int grab_target(POINT p);
extern int pick_handles(POINT *hp, int *code);
extern int pick_grab_at(POINT p);
extern bool anno_hit(const OvAnno *a, POINT p);
extern void anno_render(const OvAnno *a, const Surf *s, HDC dc, const Surf *src);

void check_marker_modes(HWND fixture_hwnd)
{
    uint8_t saved_o[OV_BYTES];
    memcpy(saved_o, O, sizeof saved_o);
    AnnoPrefs saved_prefs = *ov_style_prefs();
    int saved_mode = ov_marker_mode();

    AnnoPrefs pr = saved_prefs;
    pr.reedit = ANNO_REEDIT_ON;
    pr.quick_mark = ANNO_QUICK_ON;
    ov_style_apply_prefs(&pr);
    ov_reedit_reset();

    memset(O, 0, sizeof saved_o);
    int phase = PH_EDIT, pick = -1, drag = DR_NONE, tool = T_MARKER, vw = 320, vh = 220;
    float sc = 1.f;
    RECT sel = {0, 0, 320, 220};
    memcpy(O + OV_HWND, &fixture_hwnd, sizeof fixture_hwnd);
    memcpy(O + OV_PHASE, &phase, sizeof phase);
    memcpy(O + OV_PICK, &pick, sizeof pick);
    memcpy(O + OV_DRAG, &drag, sizeof drag);
    memcpy(O + OV_TOOL, &tool, sizeof tool);
    memcpy(O + OV_SEL, &sel, sizeof sel);
    memcpy(O + OV_S, &sc, sizeof sc);
    memcpy(O + OV_SHOT + SHOT_VW, &vw, sizeof vw);
    memcpy(O + OV_SHOT + SHOT_VH, &vh, sizeof vh);
    ov_put_int(OV_FILL, SHAPE_GRADIENT); /* must never strip PB_COLORS on T_MARKER */
    ov_marker_set_mode(MARKER_SMART);

    uint8_t vis[VIS_BYTES] = {0};
    place_toolbar(vis);
    memcpy(O + OV_VIS, vis, sizeof vis);
    int pb_runs = 0;
    memcpy(&pb_runs, vis + VIS_PB_RUNS, sizeof pb_runs);
    OvItem items[TB_ITEMS + 24];
    int n = tb_items(vis, items), hits = 0;
    bool all_ok = (pb_runs & (1 | 2 | 8)) == (1 | 2 | 8);
    for (int i = 0; i < n; i++) {
        if (items[i].id >= B_FILL && items[i].id <= B_FILL + 2) hits++;
        POINT c = {(items[i].rc.left + items[i].rc.right) / 2, (items[i].rc.top + items[i].rc.bottom) / 2};
        if (tb_hit(c) != items[i].id) all_ok = false;
    }
    tray_check(all_ok && hits == 3 && !lstrcmpW(tip_text(B_FILL, T_MARKER), T(MARKER_MODE_SMART)) &&
               !lstrcmpW(tip_text(B_FILL + 1, T_MARKER), T(MARKER_MODE_LINE)) &&
               !lstrcmpW(tip_text(B_FILL + 2, T_MARKER), T(AREA_HIGHLIGHTER)),
               "T_MARKER property bar must expose 3 modes + colors and pass hit-testing");

    tray_check(ov_tool_is_freehand() && !ov_quick_mark_tool_ok(), "MARKER_SMART must be freehand and skip quick-mark");
    ov_style_command(B_FILL + MARKER_LINE);
    tray_check(ov_style_fill_mode() == MARKER_LINE && !ov_tool_is_freehand() && !ov_quick_mark_tool_ok(),
               "B_FILL+1 must switch to MARKER_LINE");
    ov_style_command(B_FILL + MARKER_AREA);
    place_toolbar(vis);
    memcpy(&pb_runs, vis + VIS_PB_RUNS, sizeof pb_runs);
    tray_check((pb_runs & 2) != 0 && ov_style_fill_mode() == MARKER_AREA && !ov_tool_is_freehand() && ov_quick_mark_tool_ok(),
               "MARKER_AREA must keep PB_COLORS and enable quick-mark");

    /* Smoothing & straightening */
    POINT jitter[6] = {{10,50},{30,52},{50,48},{70,51},{90,49},{110,50}};
    POINT vjit[5]   = {{50,10},{52,40},{49,70},{51,100},{50,130}};
    POINT arc[3]    = {{10,10},{50,40},{90,10}};
    POINT back[3]   = {{10,50},{90,50},{10,50}};
    POINT sm[6], sa = {0}, sb = {0};
    int sn = ov_marker_smooth_points(jitter, 6, 1.f, sm);
    tray_check(sn >= 3 && sm[0].x == 10 && sm[sn - 1].x == 110 && sm[2].y >= 49 && sm[2].y <= 51,
               "ov_marker_smooth_points must damp interior jitter while preserving endpoints");
    tray_check(ov_marker_try_straighten(jitter, 6, 16, 1.f, &sa, &sb) && sa.y == sb.y && sa.x == 10 && sb.x == 110,
               "Horizontal jittery marker stroke must auto-straighten");
    tray_check(ov_marker_try_straighten(vjit, 5, 16, 1.f, &sa, &sb) && sa.x == sb.x && sa.y == 10 && sb.y == 130,
               "Vertical jittery marker stroke must auto-straighten");
    tray_check(!ov_marker_try_straighten(arc, 3, 16, 1.f, &sa, &sb) && !ov_marker_try_straighten(back, 3, 16, 1.f, &sa, &sb),
               "Curved or backtracking marker strokes must stay freehand");

    /* MARKER_LINE: commit, 2 handles, horizontal grab, anno_hit */
    ov_style_command(B_FILL + MARKER_LINE);
    ov_marker_begin_draw((POINT){20, 60});
    ov_marker_drag_update((POINT){140, 60});
    ov_marker_end_draw();
    OvAnno *ann = NULL;
    int nann = 0;
    memcpy(&ann, O + OV_ANN, sizeof ann);
    memcpy(&nann, O + OV_NANN, sizeof nann);
    POINT hp[8];
    int hc[8];
    tray_check(nann == 1 && ann[0].tool == T_MARKER && ann[0].fill == MARKER_LINE && ann[0].npt == 2 &&
               pick_handles(hp, hc) == 2 && hc[0] == END_A && hc[1] == END_B &&
               pick_grab_at((POINT){20, 60}) == END_A && pick_grab_at((POINT){140, 60}) == END_B &&
               anno_hit(&ann[0], (POINT){80, 60}),
               "MARKER_LINE must commit 2-pt line with END_A/END_B handles and anno_hit");

    /* MARKER_AREA: 8 handles, radius handle, outline-only grab, pure multiply on light/dark, quick_mark */
    ov_style_command(B_FILL + MARKER_AREA);
    ov_marker_begin_draw((POINT){30, 90});
    ov_marker_drag_update((POINT){130, 150});
    ov_marker_end_draw();
    memcpy(&ann, O + OV_ANN, sizeof ann);
    memcpy(&nann, O + OV_NANN, sizeof nann);
    tray_check(nann == 2 && ann[1].fill == MARKER_AREA && pick_handles(hp, hc) == 8 &&
               ov_radius_hit((POINT){114, 102}) &&
               grab_target((POINT){80, 120}) == -1 && grab_target((POINT){30, 120}) == 1,
               "MARKER_AREA must expose 8 handles, radius handle, and grab outline only");
    Img rbuf = {0};
    if (img_create(&rbuf, 160, 170)) {
        Surf rs = surf_img(&rbuf, 0, 0);
        d_fill(&rs, (RECT){0, 0, 80, 170}, 0xFFFFFFu);
        d_fill(&rs, (RECT){80, 0, 160, 170}, 0x1E293Bu);
        OvAnno area_y = ann[1];
        area_y.color = 0xFFFF00u;
        anno_render(&area_y, &rs, rbuf.dc, &rs);
        uint32_t lpx = rbuf.px[120 * 160 + 50], dpx = rbuf.px[120 * 160 + 100];
        tray_check((lpx & 0xFFFF00u) == 0xFFFF00u && (lpx & 255u) < 255u &&
                   ((dpx >> 16) & 255u) <= 0x1Eu && ((dpx >> 8) & 255u) <= 0x29u && (dpx & 255u) < 0x3Bu,
                   "MARKER_AREA must pure-multiply on both light and dark screenshots");
        img_destroy(&rbuf);
    } else {
        tray_check(false, "Failed to allocate MARKER_AREA render buffer");
    }
    quick_mark_commit(&(RECT){150, 90, 210, 140});
    memcpy(&ann, O + OV_ANN, sizeof ann);
    memcpy(&nann, O + OV_NANN, sizeof nann);
    tray_check(nann == 3 && ann[2].tool == T_MARKER && ann[2].fill == MARKER_AREA,
               "quick_mark_commit under MARKER_AREA must commit T_MARKER with MARKER_AREA");

    annos_reset();
    canvas_free();
    ov_marker_set_mode(saved_mode);
    ov_style_apply_prefs(&saved_prefs);
    ov_reedit_reset();
    memcpy(O, saved_o, sizeof saved_o);
}
