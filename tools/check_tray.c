/* Real capture toolbar and HMENU construction with synthetic module/pin/ruler/recorder state. */
#include "../src/common.h"
static HWND fixture_recorder;
static HWND fixture_find(const WCHAR *cls, const WCHAR *title) { return fixture_recorder; }
#define FindWindowW fixture_find
#define pin_count fixture_pin_count
#define pin_any_visible fixture_pin_visible
#define edge_ruler_visible fixture_edge_visible
#define edge_ruler_cross_visible fixture_cross_visible
#define wWinMain production_main
#include "../src/main.c"
#include "../src/ov_cursor.h"
#include "../src/snap.h"
#include "../src/ui_chrome.h"
#undef wWinMain

static int fixture_pins, fixture_record_state;
static bool fixture_visible, fixture_edge, fixture_cross;
int fixture_pin_count(void) { return fixture_pins; }
bool fixture_pin_visible(void) { return fixture_visible; }
bool fixture_edge_visible(void) { return fixture_edge; }
bool fixture_cross_visible(void) { return fixture_cross; }

static int checks, failures;
void tray_check(bool ok, const char *message)
{
    checks++;
    if (!ok) {
        DWORD n;
        failures++;
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), message, lstrlenA(message), &n, NULL);
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), "\r\n", 2, &n, NULL);
    }
}

static LRESULT CALLBACK fixture_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    return m == REC_WM_STATE ? fixture_record_state : DefWindowProcW(h, m, w, l);
}
void check_record_controls(void);

typedef struct { int id; RECT rc; } ToolbarItem;
extern int tb_items(const void *visual, ToolbarItem *items);
extern int tb_hit(POINT p);
extern const WCHAR *tip_text(int id, int tool);
extern void paint_band(HDC hdc, RECT B);
extern uint8_t ovp_pass;
extern void quick_mark_commit(const RECT *rc);
extern void annos_reset(void);
extern void canvas_free(void);
extern int grab_target(POINT p);
extern HCURSOR cursor_for(POINT p);

static void check_toolbar_hits(void)
{
    uint8_t saved_visual[VIS_BYTES], visual[VIS_BYTES] = {0};
    float saved_scale;
    memcpy(saved_visual, O + OV_VIS, sizeof saved_visual);
    memcpy(&saved_scale, O + OV_S, sizeof saved_scale);
    RECT bar = {0, 0, 2000, 100};
    memcpy(visual + VIS_TB, &bar, sizeof bar);
    memcpy(O + OV_VIS, visual, sizeof visual);
    for (int dpi = 0; dpi < 3; dpi++) {
        float scale = 1.f + .5f * dpi;
        memcpy(O + OV_S, &scale, sizeof scale);
        ToolbarItem items[TB_ITEMS + 24];
        int n = tb_items(visual, items), at = 0;
        bool matches = true;
        for (int i = 0; i < tb_count; i++) {
            if (tb_order[i] < 0)
                continue;
            if (at >= n) {
                matches = false;
                break;
            }
            RECT r = items[at].rc;
            POINT center = {(r.left + r.right) / 2, (r.top + r.bottom) / 2};
            matches = matches && items[at].id == tb_order[i] && tb_hit(center) == tb_order[i] &&
                      tb_hit((POINT){r.right - 1, r.bottom - 1}) == tb_order[i] &&
                      tb_hit((POINT){r.right, center.y}) != tb_order[i];
            at++;
        }
        tray_check(matches && at == n, "Toolbar drawing and hit testing disagree at 100/150/200% scale");
    }
    memcpy(O + OV_VIS, saved_visual, sizeof saved_visual);
    memcpy(O + OV_S, &saved_scale, sizeof saved_scale);
}

static int toolbar_index(int id)
{
    for (int i = 0; i < tb_count; i++)
        if (tb_order[i] == id)
            return i;
    return -1;
}

static void check_capture_toolbar(void)
{
    Config saved = D.cfg;
    bool saved_ocr = ocr_there;
    static const int expected[] = {
        T_RECT, T_ELLIPSE, T_LINE, T_ARROW, T_PEN, T_MARKER, T_MOSAIC, T_TEXT,
        -1, B_UNDO, -1, B_OCR, B_LONG, B_REC, B_PRIVACY, B_MORE, B_PIN, B_SAVE, B_CLOSE, B_OK
    };
    for (int ocr = 0; ocr < 2; ocr++) {
        ocr_there = ocr != 0;
        config_defaults(&D.cfg);
        ov_toolbar_begin();
        int at = 0;
        bool matches = true;
        for (int i = 0; i < COUNTOF(expected); i++) {
            if (!ocr && expected[i] == B_OCR)
                continue;
            matches = matches && at < tb_count && tb_order[at] == expected[i];
            at++;
        }
        tray_check(matches && at == tb_count, "Default capture toolbar order is incorrect");
        tray_check(tb_more_tools_count == 3 && tb_more_tools[0] == T_NUMBER &&
                   tb_more_tools[1] == T_SPOT && tb_more_tools[2] == T_LENS,
                   "Default More menu hides a common annotation tool");
        tray_check(toolbar_index(B_REDO) < 0 && tb_more_actions[0] == B_REDO,
                   "Redo must be in More while Undo stays on the toolbar");
        check_toolbar_hits();

        D.cfg.toolbar.folded = 0;
        D.cfg.toolbar.action_folded = 0;
        ov_toolbar_begin();
        tray_check(tb_count <= TB_ITEMS && toolbar_index(B_MORE) == tb_count - 5 &&
                   tb_more_actions_count == 1 && tb_more_actions[0] == B_REDO,
                   "More must still expose Redo when all configured items are unfolded");

        D.cfg.toolbar.action_folded = 1u << TB_ACT_PIN;
        ov_toolbar_begin();
        tray_check(toolbar_index(B_PIN) < 0 && tb_more_actions_count == 2 &&
                   tb_more_actions[1] == B_PIN, "Folding Pin lost its More-menu entry");

        D.cfg.toolbar.action_enabled &= ~(1u << TB_ACT_PIN);
        ov_toolbar_begin();
        tray_check(toolbar_index(B_PIN) < 0 && tb_more_actions_count == 1,
                   "Disabling Pin left a toolbar or More-menu entry");

        D.cfg.toolbar.action_enabled |= 1u << TB_ACT_PIN;
        D.cfg.toolbar.action_folded = 1u << TB_ACT_SAVE;
        ov_toolbar_begin();
        tray_check(toolbar_index(B_SAVE) < 0 && tb_more_actions_count == 2 &&
                   tb_more_actions[1] == B_SAVE, "Folding Save lost its More-menu entry");

        D.cfg.toolbar.action_enabled &= ~(1u << TB_ACT_SAVE);
        ov_toolbar_begin();
        tray_check(toolbar_index(B_SAVE) < 0 && tb_more_actions_count == 1,
                   "Disabling Save left a toolbar or More-menu entry");

        config_defaults(&D.cfg);
        D.cfg.toolbar.fold = false;
        ov_toolbar_begin();
        tray_check(tb_count <= TB_ITEMS && toolbar_index(B_MORE) < 0 && toolbar_index(B_REDO) >= 0 &&
                   toolbar_index(B_PIN) == tb_count - 4 && toolbar_index(B_SAVE) == tb_count - 3 &&
                   tb_more_tools_count == 0 && tb_more_actions_count == 0,
                   "Expanded toolbar lost Redo or the Pin/Save/Cancel/Copy ending");
        check_toolbar_hits();

        D.cfg.toolbar.enabled = 0;
        D.cfg.toolbar.action_enabled = 0;
        D.cfg.toolbar.fold = true;
        ov_toolbar_begin();
        static const int empty[] = {B_UNDO, -1, B_MORE, B_CLOSE, B_OK};
        tray_check(tb_count == COUNTOF(empty) && !memcmp(tb_order, empty, sizeof empty),
                   "Disabling configurable items lost history or completion commands");
    }
    D.cfg = saved;
    ocr_there = saved_ocr;
    for (int i = 0; i < 8; i++)
        tray_check(tip_text(B_COLOR + i, T_RECT) == g_tr[S_COLOR_RED + i],
                   "Color swatch tooltip does not match palette index");
    tray_check(!lstrcmpW(tip_text(B_COLOR + 2, T_RECT), T(COLOR_GREEN)) &&
               !lstrcmpW(tip_text(B_COLOR + 7, T_RECT), T(COLOR_CYAN)),
               "Color swatch 3/8 tooltips must be Green and Cyan");
}

static void check_phase2_overlay(void)
{
    uint8_t saved_o[OV_BYTES];
    memcpy(saved_o, O, sizeof saved_o);
    AnnoPrefs saved_prefs = *ov_style_prefs();
    unsigned saved_tb_enabled = tb_enabled;
    int zero_pick = -1;
    memcpy(O + OV_PICK, &zero_pick, sizeof zero_pick);
    O[OV_TE_ON] = 0;
    O[OV_HIGHLIGHT] = 0;

    /* Item 1: dual palettes (12 common + 6 marker), single-row PB hit-test parity, per-tool & highlighter color */
    AnnoPrefs pr = saved_prefs;
    pr.same_color = false;
    pr.palette_count = ANNO_PALETTE_MAX;
    for (int i = 0; i < ANNO_PALETTE_MAX; i++)
        pr.palette[i] = (uint32_t)(0x102030u + (uint32_t)i * 0x050709u);
    pr.palette[0] = 0xEF4444u; /* default red: should keep localized name */
    pr.marker_palette_count = 6;
    pr.marker_palette[0] = 0xFFFF00u;
    pr.marker_palette[1] = 0x55FF7Fu;
    pr.marker_palette[2] = 0xFFAA00u;
    pr.marker_palette[3] = 0x55FFFFu;
    pr.marker_palette[4] = 0xAAAAFFu;
    pr.marker_palette[5] = 0xFFAAFFu;
    ov_style_apply_prefs(&pr);

    int tool = T_RECT;
    memcpy(O + OV_TOOL, &tool, sizeof tool);
    tray_check(ov_style_palette_count() == ANNO_PALETTE_MAX, "Common tool must use 12-swatch common palette");
    tray_check(ov_style_swatch_color(0) == 0xEF4444u && ov_style_swatch_color(11) == pr.palette[11],
               "Common swatch colors must match configured palette");
    tray_check(lstrcmpW(tip_text(B_COLOR + 0, T_RECT), g_tr[S_COLOR_RED]) == 0,
               "Default swatch RGB must keep localized color tooltip");
    tray_check(lstrcmpW(tip_text(B_COLOR + 11, T_RECT), L"#476D93") == 0,
               "Custom swatch RGB must format #RRGGBB tooltip");

    /* Property bar tb_items <-> tb_hit parity with 12 swatches + B_CUSTOM + B_SAMPLE at 100/150/200% DPI */
    {
        uint8_t vis[VIS_BYTES] = {0};
        RECT tb = {0, 0, 2400, 100}, pb = {0, 120, 2400, 220};
        int runs = 1 | 2 | 4 | 8; /* PB_SIZES | PB_COLORS | PB_ORDER | PB_FILL */
        memcpy(vis + VIS_TB, &tb, sizeof tb);
        memcpy(vis + VIS_PB, &pb, sizeof pb);
        memcpy(vis + VIS_PB_RUNS, &runs, sizeof runs);
        memcpy(O + OV_VIS, vis, sizeof vis);
        for (int dpi = 0; dpi < 3; dpi++) {
            float sc = 1.f + 0.5f * (float)dpi;
            memcpy(O + OV_S, &sc, sizeof sc);
            ToolbarItem items[TB_ITEMS + 24];
            int n = tb_items(vis, items);
            bool found_sw0 = false, found_sw11 = false, found_custom = false, found_sample = false, all_match = true;
            for (int i = 0; i < n; i++) {
                RECT r = items[i].rc;
                POINT c = {(r.left + r.right) / 2, (r.top + r.bottom) / 2};
                if (tb_hit(c) != items[i].id)
                    all_match = false;
                if (items[i].id == B_COLOR) found_sw0 = true;
                if (items[i].id == B_COLOR + 11) found_sw11 = true;
                if (items[i].id == B_CUSTOM) found_custom = true;
                if (items[i].id == B_SAMPLE) found_sample = true;
            }
            tray_check(all_match && found_sw0 && found_sw11 && found_custom && found_sample,
                       "Property bar 12-swatch + B_CUSTOM + B_SAMPLE hit-testing must match layout at 100/150/200% DPI");
        }
    }

    /* Per-tool color memory when same_color == false */
    tool = T_RECT;
    memcpy(O + OV_TOOL, &tool, sizeof tool);
    tray_check(ov_style_command(B_COLOR + 2), "Clicking common swatch 2 must succeed");
    uint32_t rect_c = ov_style_active_color();
    tool = T_PEN;
    memcpy(O + OV_TOOL, &tool, sizeof tool);
    ov_style_on_tool_change(tool);
    tray_check(ov_style_command(B_COLOR + 5), "Clicking common swatch 5 for pen must succeed");
    uint32_t pen_c = ov_style_active_color();
    tool = T_RECT;
    memcpy(O + OV_TOOL, &tool, sizeof tool);
    ov_style_on_tool_change(tool);
    tray_check(rect_c == pr.palette[2] && pen_c == pr.palette[5] && ov_style_active_color() == rect_c,
               "Per-tool color memory must preserve distinct colors across tools when same_color is off");

    /* Highlighter (T_MARKER & T_HIGHLIGHT) independent palette & color even when same_color == true */
    pr.same_color = true;
    ov_style_apply_prefs(&pr);
    tool = T_RECT;
    memcpy(O + OV_TOOL, &tool, sizeof tool);
    ov_style_command(B_COLOR + 0);
    tool = T_MARKER;
    memcpy(O + OV_TOOL, &tool, sizeof tool);
    ov_style_on_tool_change(tool);
    tray_check(ov_style_palette_count() == 6 && ov_style_swatch_color(0) == 0xFFFF00u,
               "T_MARKER must switch to 6-swatch highlighter palette");
    ov_style_command(B_COLOR + 1);
    tray_check(ov_style_active_color() == 0x55FF7Fu && ov_style_prop_color_idx() == 1,
               "T_MARKER swatch selection must update independent marker color");
    tool = T_SPOT;
    O[OV_HIGHLIGHT] = 1;
    memcpy(O + OV_TOOL, &tool, sizeof tool);
    tray_check(ov_style_palette_count() == 6 && ov_style_active_color() == 0x55FF7Fu,
               "T_HIGHLIGHT (T_SPOT + OV_HIGHLIGHT) must share independent highlighter palette and color");
    O[OV_HIGHLIGHT] = 0;
    tool = T_PEN;
    memcpy(O + OV_TOOL, &tool, sizeof tool);
    tray_check(ov_style_active_color() == 0xEF4444u,
               "Common tools must stay unaffected by highlighter color changes");

    /* Item 2: secondary edit 4 modes + Ctrl+E runtime toggle */
    pr.reedit = ANNO_REEDIT_ON;
    ov_style_apply_prefs(&pr);
    ov_reedit_reset();
    tray_check(ov_reedit_mode() == ANNO_REEDIT_ON, "Reedit default ON");
    tray_check(!ov_reedit_toggle() && ov_reedit_mode() == ANNO_REEDIT_NEVER, "Ctrl+E ON -> NEVER");
    tray_check(ov_reedit_toggle() && ov_reedit_mode() == ANNO_REEDIT_ON, "Ctrl+E NEVER -> ON");
    pr.reedit = ANNO_REEDIT_TEXT_ONLY;
    ov_style_apply_prefs(&pr);
    ov_reedit_reset();
    tray_check(ov_reedit_mode() == ANNO_REEDIT_TEXT_ONLY && !ov_reedit_toggle() &&
               ov_reedit_mode() == ANNO_REEDIT_NEVER,
               "Reedit TEXT_ONLY toggles off to NEVER");
    pr.reedit = ANNO_REEDIT_OFF;
    ov_style_apply_prefs(&pr);
    ov_reedit_reset();
    tray_check(ov_reedit_mode() == ANNO_REEDIT_OFF && ov_reedit_toggle() &&
               ov_reedit_mode() == ANNO_REEDIT_ON,
               "Reedit OFF toggles on to ON");
    ov_reedit_reset();

    /* Item 4: pencil cursor cache & modes */
    tray_check(ov_pen_cursor_get(ANNO_CUR_CROSS, 6, 0xEF4444u, 1.f) == NULL,
               "ANNO_CUR_CROSS must return NULL (system crosshair)");
    HCURSOR c1 = ov_pen_cursor_get(ANNO_CUR_CROSS_DOT, 8, 0xEF4444u, 1.f);
    HCURSOR c2 = ov_pen_cursor_get(ANNO_CUR_CROSS_DOT, 8, 0xEF4444u, 1.f);
    HCURSOR c3 = ov_pen_cursor_get(ANNO_CUR_DOT, 16, 0x2563EBu, 1.5f);
    tray_check(c1 != NULL && c1 == c2 && c3 != NULL && c3 != c1,
               "Pencil cursor must create, cache identical keys, and rebuild on key change");
    ov_pen_cursor_free();

    /* Item 7: remember last tool + tb_enabled validation */
    ov_style_set_last_tool(T_ARROW);
    pr.capture_remember_tool = false;
    ov_style_apply_prefs(&pr);
    tray_check(ov_style_restore_last_tool() == T_NONE, "Disabled capture_remember_tool must return T_NONE");
    pr.capture_remember_tool = true;
    ov_style_apply_prefs(&pr);
    tb_enabled = (1u << T_ARROW) | (1u << T_RECT);
    tray_check(ov_style_restore_last_tool() == T_ARROW, "Enabled capture_remember_tool must restore enabled tool");
    tb_enabled = (1u << T_RECT);
    tray_check(ov_style_restore_last_tool() == T_NONE, "Disabled toolbar tool must not be restored");

    /* Item 8: O.sel clamping helpers */
    RECT sel = {100, 200, 300, 400};
    memcpy(O + OV_SEL, &sel, sizeof sel);
    pr.clip_selection = true;
    ov_style_apply_prefs(&pr);
    POINT cp = ov_clamp_sel_pt((POINT){50, 450});
    tray_check(cp.x == 100 && cp.y == 399, "ov_clamp_sel_pt must clamp to [sel.left..right-1, top..bottom-1]");
    RECT box = {90, 190, 320, 420};
    ov_clamp_sel_box(&box);
    tray_check(box.left == 100 && box.top == 200 && box.right == 300 && box.bottom == 400,
               "ov_clamp_sel_box must clamp box inside O.sel");
    POINT pts[2] = {{120, 220}, {160, 260}};
    OvAnno an = {.tool = T_RECT, .pt = pts, .npt = 2, .cap = 2};
    POINT d1 = ov_clamp_sel_delta(&an, (POINT){-50, 200});
    tray_check(d1.x == -20 && d1.y == 139, "ov_clamp_sel_delta must keep annotation geometry inside O.sel");
    pr.clip_selection = false;
    ov_style_apply_prefs(&pr);
    POINT up = ov_clamp_sel_pt((POINT){50, 450});
    tray_check(up.x == 50 && up.y == 450, "clip_selection=false must not clamp coordinates");

    /* Regression: DirectComposition PASS_TOP (D_PICK without D_ANNOS) with clip_selection=true/false */
    {
        Img band = {0};
        if (img_create(&band, 80, 80)) {
            uint8_t saved_pass = ovp_pass;
            POINT rpts[2] = {{16, 16}, {63, 63}};
            OvAnno pick_ann = {.tool = T_RECT, .color = 0xEF4444u, .size = 2, .pt = rpts, .npt = 2, .cap = 2};
            OvAnno *ann_ptr = &pick_ann;
            int nann = 1, pick_idx = 0, phase = PH_EDIT, te_edit1 = 0;
            float sc = 1.f;
            RECT psel = {16, 16, 64, 64};
            memcpy(O + OV_BAND, &band, sizeof band);
            memcpy(O + OV_ANN, &ann_ptr, sizeof ann_ptr);
            memcpy(O + OV_NANN, &nann, sizeof nann);
            memcpy(O + OV_PICK, &pick_idx, sizeof pick_idx);
            memcpy(O + OV_PHASE, &phase, sizeof phase);
            memcpy(O + OV_TE_EDIT1, &te_edit1, sizeof te_edit1);
            memcpy(O + OV_SEL, &psel, sizeof psel);
            memcpy(O + OV_S, &sc, sizeof sc);
            O[OV_DC] = 1;
            ovp_pass = 1; /* PASS_TOP: D_PICK only, no D_ANNOS */

            pr.clip_selection = true;
            ov_style_apply_prefs(&pr);
            paint_band(NULL, (RECT){0, 0, 80, 80});
            uint32_t out_px = band.px[14 * 80 + 14];
            uint32_t in_px = band.px[16 * 80 + 16];
            tray_check(out_px == 0 && in_px != 0,
                       "PASS_TOP draw_pick with clip_selection=true must clip handles to O.sel without uninitialized PB_SC");

            /* Band completely outside O.sel must skip draw_pick safely */
            paint_band(NULL, (RECT){0, 0, 12, 80});
            bool outside_clean = true;
            for (int y = 0; y < 80 && outside_clean; y++)
                for (int x = 0; x < 12; x++)
                    if (band.px[y * 80 + x] != 0)
                        outside_clean = false;
            tray_check(outside_clean, "PASS_TOP draw_pick outside O.sel must stay empty when clipped");

            /* Unclipped mode allows handles to extend outside O.sel */
            pr.clip_selection = false;
            ov_style_apply_prefs(&pr);
            paint_band(NULL, (RECT){0, 0, 80, 80});
            tray_check(band.px[14 * 80 + 14] != 0,
                       "PASS_TOP draw_pick with clip_selection=false must allow unclipped handles");

            ovp_pass = saved_pass;
            img_destroy(&band);
        } else {
            tray_check(false, "Failed to allocate band buffer for PASS_TOP regression test");
        }
    }

    tb_enabled = saved_tb_enabled;
    ov_style_apply_prefs(&saved_prefs);
    memcpy(O, saved_o, sizeof saved_o);
}

static void check_phase3_quick_mark(void)
{
    uint8_t saved_o[OV_BYTES];
    memcpy(saved_o, O, sizeof saved_o);
    AnnoPrefs saved_prefs = *ov_style_prefs();

    /* Synthetic multi-monitor offset (-100, -50) + fake O.win list */
    typedef struct { HWND h; RECT rc; } TestWin;
    _Static_assert(sizeof(TestWin) == WIN_BYTES, "TestWin layout");
    TestWin wins[3] = {
        {NULL, {20, 30, 80, 90}},     /* screen: client [120, 80, 180, 140] */
        {NULL, {199, 30, 220, 90}},   /* screen: clips to 1px sliver [299, 80, 300, 140] -> must reject (<2px) */
        {NULL, {-100, -50, 400, 400}} /* large background window */
    };
    TestWin *win_ptr = wins;
    int nwin = 3, phase = PH_EDIT, pick = -1, drag = DR_NONE, tool = T_RECT;
    int vx = -100, vy = -50, vw = 600, vh = 500;
    float sc = 1.f;
    RECT sel = {100, 50, 300, 250};
    RECT sentinel_hl = {7, 8, 9, 10};
    int sentinel_nchain = 3, sentinel_level = 2;

    memset(O, 0, sizeof saved_o);
    memcpy(O + OV_HWND, &fixture_recorder, sizeof fixture_recorder);
    memcpy(O + OV_WIN, &win_ptr, sizeof win_ptr);
    memcpy(O + OV_NWIN, &nwin, sizeof nwin);
    memcpy(O + OV_PHASE, &phase, sizeof phase);
    memcpy(O + OV_PICK, &pick, sizeof pick);
    memcpy(O + OV_DRAG, &drag, sizeof drag);
    memcpy(O + OV_TOOL, &tool, sizeof tool);
    memcpy(O + OV_SHOT + SHOT_VX, &vx, sizeof vx);
    memcpy(O + OV_SHOT + SHOT_VY, &vy, sizeof vy);
    memcpy(O + OV_SHOT + SHOT_VW, &vw, sizeof vw);
    memcpy(O + OV_SHOT + SHOT_VH, &vh, sizeof vh);
    memcpy(O + OV_SEL, &sel, sizeof sel);
    memcpy(O + OV_S, &sc, sizeof sc);
    memcpy(O + OV_HL, &sentinel_hl, sizeof sentinel_hl);
    memcpy(O + OV_NCHAIN, &sentinel_nchain, sizeof sentinel_nchain);
    memcpy(O + OV_LEVEL, &sentinel_level, sizeof sentinel_level);
    O[OV_DETECT] = DETECT_WINDOWS;

    /* 1. snap_query_rect: multi-monitor coord transform, clipping to O.sel, <2x2 rejection, non-mutation */
    RECT qrc = {0};
    tray_check(snap_query_rect((POINT){150, 100}, sel, &qrc) &&
               qrc.left == 120 && qrc.top == 80 && qrc.right == 180 && qrc.bottom == 140,
               "snap_query_rect must return enclosing window in client coords");
    RECT tiny_clip = {120, 80, 121, 140};
    tray_check(!snap_query_rect((POINT){120, 100}, tiny_clip, &qrc),
               "snap_query_rect must reject <2x2 clipped rect");
    tray_check(!snap_query_rect((POINT){50, 100}, sel, &qrc),
               "snap_query_rect must reject point outside clip");
    RECT check_hl;
    int check_nc, check_lv;
    memcpy(&check_hl, O + OV_HL, sizeof check_hl);
    memcpy(&check_nc, O + OV_NCHAIN, sizeof check_nc);
    memcpy(&check_lv, O + OV_LEVEL, sizeof check_lv);
    tray_check(rect_eq(&check_hl, &sentinel_hl) && check_nc == sentinel_nchain && check_lv == sentinel_level,
               "snap_query_rect must never mutate O.hl, O.nchain, or O.level");

    /* 2. Quick-mark enable / tool filtering / state machine */
    AnnoPrefs pr = saved_prefs;
    pr.quick_mark = ANNO_QUICK_OFF;
    ov_style_apply_prefs(&pr);
    tray_check(!ov_quick_mark_enabled() && !ov_quick_mark_down((POINT){150, 100}),
               "Quick-mark must stay inactive when disabled");

    pr.quick_mark = ANNO_QUICK_ON;
    pr.reedit = ANNO_REEDIT_ON;
    ov_style_apply_prefs(&pr);
    ov_reedit_reset();

    tool = T_PEN;
    memcpy(O + OV_TOOL, &tool, sizeof tool);
    tray_check(!ov_quick_mark_tool_ok() && !ov_quick_mark_down((POINT){150, 100}),
               "Quick-mark must reject non-area tool T_PEN");
    tool = T_MOSAIC;
    memcpy(O + OV_TOOL, &tool, sizeof tool);
    ov_style_command(B_MOSAIC_BRUSH);
    tray_check(!ov_quick_mark_tool_ok(), "Quick-mark must reject MOSAIC_BRUSH");
    ov_style_command(B_PIXELATE);
    tray_check(ov_quick_mark_tool_ok(), "Quick-mark must allow rectangular T_MOSAIC");
    tool = T_RECT;
    memcpy(O + OV_TOOL, &tool, sizeof tool);
    tray_check(!ov_quick_mark_down((POINT){50, 100}), "Quick-mark must reject RMB outside O.sel");

    /* Down -> preview bounds/draw -> Up commit */
    tray_check(ov_quick_mark_down((POINT){150, 100}) && ov_quick_mark_active(),
               "Quick-mark down inside O.sel with T_RECT must activate preview");
    RECT pb = {0};
    ov_preview_bounds(&pb);
    tray_check(pb.left <= 120 && pb.top <= 80 && pb.right >= 180 && pb.bottom >= 140,
               "ov_preview_bounds must enclose active quick-mark preview rect");
    {
        Img pbuf = {0};
        if (img_create(&pbuf, 220, 180)) {
            Surf ps = surf_img(&pbuf, 0, 0);
            ov_preview_draw(&ps);
            bool drew = pbuf.px[80 * 220 + 120] != 0 && pbuf.px[100 * 220 + 150] != 0;
            tray_check(drew, "ov_preview_draw must render quick-mark preview frame and tint");
            img_destroy(&pbuf);
        } else {
            tray_check(false, "Failed to allocate preview buffer for quick-mark draw check");
        }
    }
    RECT commit_rc = {0};
    tray_check(ov_quick_mark_up((POINT){150, 100}, &commit_rc) && !ov_quick_mark_active() &&
               commit_rc.left == 120 && commit_rc.top == 80 && commit_rc.right == 180 && commit_rc.bottom == 140,
               "Quick-mark up inside O.sel must consume RMB and output snapped rect");

    /* Drag outside O.sel -> Up consumes RMB without committing */
    tray_check(ov_quick_mark_down((POINT){150, 100}), "Second quick-mark down must succeed");
    tray_check(ov_quick_mark_move((POINT){10, 10}), "Quick-mark move outside O.sel must remain handled");
    ov_preview_bounds(&pb);
    tray_check(rect_empty(&pb), "Dragging outside O.sel must hide quick-mark preview");
    commit_rc = (RECT){1, 1, 5, 5};
    tray_check(ov_quick_mark_up((POINT){10, 10}, &commit_rc) && !ov_quick_mark_active() && rect_empty(&commit_rc),
               "Releasing outside O.sel must consume RMB without committing or triggering back_to_select");

    /* Cancel via Esc / WM_CAPTURECHANGED */
    tray_check(ov_quick_mark_down((POINT){150, 100}) && ov_quick_mark_cancel() && !ov_quick_mark_active(),
               "ov_quick_mark_cancel must clear active quick-mark preview");
    ov_preview_bounds(&pb);
    tray_check(rect_empty(&pb), "ov_preview_bounds must be empty after cancel");

    /* 3. quick_mark_commit + ov_reedit_mode auto-pick / no-pick */
    RECT cr = {120, 80, 180, 140};
    quick_mark_commit(&cr);
    int nann = 0, cur_pick = -1;
    OvAnno *ann = NULL;
    memcpy(&nann, O + OV_NANN, sizeof nann);
    memcpy(&cur_pick, O + OV_PICK, sizeof cur_pick);
    memcpy(&ann, O + OV_ANN, sizeof ann);
    tray_check(nann == 1 && cur_pick == 0 && ann && ann[0].tool == T_RECT && ann[0].npt == 2 &&
               ann[0].pt[0].x == 120 && ann[0].pt[0].y == 80 && ann[0].pt[1].x == 179 && ann[0].pt[1].y == 139,
               "quick_mark_commit in REEDIT_ON must commit exact 2-point rect and auto-pick it");

    pr.reedit = ANNO_REEDIT_NEVER;
    ov_style_apply_prefs(&pr);
    ov_reedit_reset();
    quick_mark_commit(&cr);
    memcpy(&nann, O + OV_NANN, sizeof nann);
    memcpy(&cur_pick, O + OV_PICK, sizeof cur_pick);
    tray_check(nann == 2 && cur_pick == -1,
               "quick_mark_commit in REEDIT_NEVER must commit without auto-picking");

    annos_reset();
    canvas_free();
    ov_style_apply_prefs(&saved_prefs);
    ov_reedit_reset();
    memcpy(O, saved_o, sizeof saved_o);
}

static bool save_bmp32(const WCHAR *path, const Img *img)
{
    if (!img || !img->px || img->w <= 0 || img->h <= 0)
        return false;
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return false;
    uint32_t img_bytes = (uint32_t)img->w * (uint32_t)img->h * 4u;
    BITMAPFILEHEADER bfh = {0};
    bfh.bfType = 0x4D42u;
    bfh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
    bfh.bfSize = bfh.bfOffBits + img_bytes;
    BITMAPINFOHEADER bih = {0};
    bih.biSize = sizeof(BITMAPINFOHEADER);
    bih.biWidth = img->w;
    bih.biHeight = -img->h; /* top-down */
    bih.biPlanes = 1;
    bih.biBitCount = 32;
    bih.biCompression = BI_RGB;
    DWORD w = 0;
    bool ok = WriteFile(f, &bfh, sizeof bfh, &w, NULL) && w == sizeof bfh &&
              WriteFile(f, &bih, sizeof bih, &w, NULL) && w == sizeof bih &&
              WriteFile(f, img->px, img_bytes, &w, NULL) && w == img_bytes;
    CloseHandle(f);
    return ok;
}

static void check_scheme_a_reedit(void)
{
    uint8_t saved_o[OV_BYTES];
    memcpy(saved_o, O, sizeof saved_o);
    AnnoPrefs saved_prefs = *ov_style_prefs();

    POINT p_rect_out[2] = {{20, 20}, {100, 100}};
    POINT p_arrow[2]    = {{120, 40}, {220, 40}};
    POINT p_rect_sol[2] = {{20, 130}, {100, 210}};
    POINT p_mosaic[2]   = {{130, 130}, {210, 210}};
    POINT p_spot[2]     = {{240, 130}, {340, 210}};
    POINT p_pen[2]      = {{240, 40}, {340, 40}};
    POINT p_mbrush[2]   = {{240, 70}, {340, 70}};
    OvAnno anns[7] = {
        {.tool = T_RECT,   .color = 0xEF4444u, .size = 3,  .fill = 0,             .pt = p_rect_out, .npt = 2, .cap = 2},
        {.tool = T_ARROW,  .color = 0x2563EBu, .size = 3,  .pt = p_arrow,         .npt = 2, .cap = 2},
        {.tool = T_RECT,   .color = 0xEF4444u, .size = 3,  .fill = SHAPE_SOLID,   .pt = p_rect_sol, .npt = 2, .cap = 2},
        {.tool = T_MOSAIC, .size = 10,         .fill = 0,                         .pt = p_mosaic,   .npt = 2, .cap = 2},
        {.tool = T_SPOT,   .size = 2,                                             .pt = p_spot,     .npt = 2, .cap = 2},
        {.tool = T_PEN,    .color = 0x16A34Au, .size = 4,                         .pt = p_pen,      .npt = 2, .cap = 2},
        {.tool = T_MOSAIC, .size = 10,         .fill = MOSAIC_BRUSH,              .pt = p_mbrush,   .npt = 2, .cap = 2},
    };
    OvAnno *ann_ptr = anns;
    int nann = 7, pick = -1, phase = PH_EDIT, drag = DR_NONE, tool = T_RECT;
    float sc = 1.f;
    RECT sel = {0, 0, 400, 300};
    HCURSOR c_cross = (HCURSOR)(uintptr_t)0x1001;
    HCURSOR c_arrow = (HCURSOR)(uintptr_t)0x1002;
    HCURSOR c_move  = (HCURSOR)(uintptr_t)0x1003;
    HCURSOR c_ibeam = (HCURSOR)(uintptr_t)0x1004;

    memset(O, 0, sizeof saved_o);
    memcpy(O + OV_ANN, &ann_ptr, sizeof ann_ptr);
    memcpy(O + OV_NANN, &nann, sizeof nann);
    memcpy(O + OV_PICK, &pick, sizeof pick);
    memcpy(O + OV_PHASE, &phase, sizeof phase);
    memcpy(O + OV_DRAG, &drag, sizeof drag);
    memcpy(O + OV_TOOL, &tool, sizeof tool);
    memcpy(O + OV_SEL, &sel, sizeof sel);
    memcpy(O + OV_S, &sc, sizeof sc);
    memcpy(O + OV_C_CROSS, &c_cross, sizeof c_cross);
    memcpy(O + OV_C_ARROW, &c_arrow, sizeof c_arrow);
    memcpy(O + OV_C_MOVE,  &c_move,  sizeof c_move);
    memcpy(O + OV_C_IBEAM, &c_ibeam, sizeof c_ibeam);

    AnnoPrefs pr = saved_prefs;
    pr.reedit = ANNO_REEDIT_ON;
    ov_style_apply_prefs(&pr);
    ov_reedit_reset();

    /* Non-freehand active tool T_RECT with OV_PICK == -1: direct grab + anti-accidental rules */
    tray_check(grab_target((POINT){20, 60}) == 0, "Scheme A: T_RECT must grab existing T_RECT outline with OV_PICK==-1");
    tray_check(grab_target((POINT){170, 40}) == 1, "Scheme A: T_RECT must grab existing T_ARROW with OV_PICK==-1");
    tray_check(grab_target((POINT){60, 170}) == -1 && grab_target((POINT){20, 170}) == 2,
               "Scheme A: solid T_RECT must ignore interior and grab outline only");
    tray_check(grab_target((POINT){170, 170}) == -1 && grab_target((POINT){130, 170}) == 3,
               "Scheme A: T_MOSAIC must ignore interior and grab frame outline only");
    tray_check(grab_target((POINT){290, 170}) == -1 && grab_target((POINT){240, 170}) == 4,
               "Scheme A: T_SPOT must ignore spotlight interior and grab border only");
    tray_check(grab_target((POINT){290, 40}) == -1, "Scheme A: must skip existing T_PEN freehand strokes");
    tray_check(grab_target((POINT){290, 70}) == -1, "Scheme A: must skip existing MOSAIC_BRUSH freehand strokes");
    tray_check(cursor_for((POINT){170, 40}) == c_move && cursor_for((POINT){60, 170}) == c_cross,
               "Scheme A: cursor_for must show OV_C_MOVE over grab target when OV_PICK==-1 and OV_C_CROSS in solid interior");

    /* T_TEXT active tool under REEDIT_ON */
    tool = T_TEXT;
    memcpy(O + OV_TOOL, &tool, sizeof tool);
    tray_check(grab_target((POINT){170, 40}) == 1 && cursor_for((POINT){170, 40}) == c_move &&
               cursor_for((POINT){60, 170}) == c_ibeam,
               "Scheme A: T_TEXT must grab existing non-freehand marks and keep I-beam on blank/interior");

    /* Active freehand tools (T_PEN, T_MARKER, T_MOSAIC brush) must not steal clicks */
    tool = T_PEN;
    memcpy(O + OV_TOOL, &tool, sizeof tool);
    tray_check(ov_tool_is_freehand() && grab_target((POINT){20, 60}) == -1 && grab_target((POINT){170, 40}) == -1,
               "Scheme A: active T_PEN must not grab other annotations when OV_PICK==-1");
    tool = T_MARKER;
    memcpy(O + OV_TOOL, &tool, sizeof tool);
    tray_check(ov_tool_is_freehand() && grab_target((POINT){20, 60}) == -1,
               "Scheme A: active T_MARKER must not grab other annotations when OV_PICK==-1");
    tool = T_MOSAIC;
    memcpy(O + OV_TOOL, &tool, sizeof tool);
    ov_style_command(B_MOSAIC_BRUSH);
    tray_check(ov_tool_is_freehand() && grab_target((POINT){20, 60}) == -1,
               "Scheme A: active MOSAIC_BRUSH must not grab other annotations when OV_PICK==-1");
    ov_style_command(B_PIXELATE);
    tray_check(!ov_tool_is_freehand() && grab_target((POINT){20, 60}) == 0,
               "Scheme A: rectangular T_MOSAIC must allow Scheme A grabbing");

    /* REEDIT_OFF / REEDIT_NEVER preserve unchanged behavior */
    tool = T_RECT;
    memcpy(O + OV_TOOL, &tool, sizeof tool);
    pr.reedit = ANNO_REEDIT_OFF;
    ov_style_apply_prefs(&pr);
    ov_reedit_reset();
    tray_check(grab_target((POINT){20, 60}) == -1, "REEDIT_OFF with active tool must not grab unpicked marks");
    pr.reedit = ANNO_REEDIT_NEVER;
    ov_style_apply_prefs(&pr);
    ov_reedit_reset();
    tray_check(grab_target((POINT){20, 60}) == -1, "REEDIT_NEVER must never grab marks");

    ov_style_apply_prefs(&saved_prefs);
    ov_reedit_reset();
    memcpy(O, saved_o, sizeof saved_o);
}

static void draw_zoom_4x(const Surf *dst, int dx, int dy, const Img *src)
{
    for (int y = 0; y < src->h; y++)
        for (int x = 0; x < src->w; x++)
            d_fill(dst, (RECT){dx + x * 4, dy + y * 4, dx + (x + 1) * 4, dy + (y + 1) * 4},
                   src->px[y * src->w + x] & 0xFFFFFFu);
}

static void check_handles_and_chrome(void)
{
    /* 1. round_panel_ex border fix: top and bottom borders must NOT be clobbered with fill */
    for (int pm = 0; pm < 2; pm++) {
        Img im = {0};
        if (img_create(&im, 40, 28)) {
            Surf s = surf_img(&im, 0, 0);
            if (!pm) d_fill(&s, (RECT){0, 0, 40, 28}, 0xE2E8F0u);
            ui_round_panel(&s, (RECT){4, 4, 36, 24}, 4.f, 0xFFFFFFu, 0x2563EBu, pm != 0);
            uint32_t top_px = im.px[4 * 40 + 20];
            uint32_t bot_px = im.px[23 * 40 + 20];
            uint32_t lft_px = im.px[14 * 40 + 4];
            uint32_t mid_px = im.px[14 * 40 + 20];
            bool ok = ((top_px & 0xFFFFFFu) == 0x2563EBu) && ((bot_px & 0xFFFFFFu) == 0x2563EBu) &&
                      ((lft_px & 0xFFFFFFu) == 0x2563EBu) && ((mid_px & 0xFFFFFFu) == 0xFFFFFFu);
            tray_check(ok, pm ? "ui_round_panel(dc_premul) must keep crisp top/bottom 1px borders"
                              : "ui_round_panel(GDI) must keep crisp top/bottom 1px borders");
            img_destroy(&im);
        } else {
            tray_check(false, "Failed to allocate panel test image");
        }
    }

    /* 2. Circular ui_handle_draw symmetry, premultiplied alpha invariant, and zero background punch-through */
    {
        Img pm = {0}, gdi = {0}, over = {0};
        if (img_create(&pm, 12, 12) && img_create(&gdi, 12, 12) && img_create(&over, 12, 12)) {
            Surf sp = surf_img(&pm, 0, 0), sg = surf_img(&gdi, 0, 0), so = surf_img(&over, 0, 0);
            d_fill(&sg, (RECT){0, 0, 12, 12}, 0xFFFFFFu);
            for (int i = 0; i < 144; i++) over.px[i] = 0xFFEF4444u;
            ui_handle_draw(&sp, (RECT){0, 0, 12, 12}, 6.f, 1.75f, 0xFFFFFFu, 0x2563EBu, true);
            ui_handle_draw(&sg, (RECT){0, 0, 12, 12}, 6.f, 1.75f, 0xFFFFFFu, 0x2563EBu, false);
            ui_handle_draw(&so, (RECT){0, 0, 12, 12}, 6.f, 1.75f, 0xFFFFFFu, 0x2563EBu, true);

            bool sym = true, premul_ok = true;
            for (int y = 0; y < 12; y++) {
                for (int x = 0; x < 12; x++) {
                    uint32_t p = pm.px[y * 12 + x];
                    if (p != pm.px[y * 12 + (11 - x)] || p != pm.px[(11 - y) * 12 + x] ||
                        p != pm.px[(11 - y) * 12 + (11 - x)])
                        sym = false;
                    uint32_t a = p >> 24, r = (p >> 16) & 255u, g = (p >> 8) & 255u, b = p & 255u;
                    if (r > a || g > a || b > a)
                        premul_ok = false;
                }
            }
            uint32_t center_p = pm.px[5 * 12 + 5];
            uint32_t ring_p = pm.px[2 * 12 + 5];
            uint32_t halo_p = pm.px[1 * 12 + 3];
            uint32_t corner_p = pm.px[0];
            uint32_t corner_g = gdi.px[0];
            uint32_t corner_o = over.px[0];
            bool ring_blue = ((ring_p & 255u) > (((ring_p >> 16) & 255u) + 80u)) && ((ring_p >> 24) == 255u);
            bool halo_soft = ((halo_p >> 24) > 0u) && ((halo_p >> 24) < 64u);
            tray_check(sym, "ui_handle_draw must be 4-quadrant symmetric");
            tray_check(premul_ok, "ui_handle_draw(dc_premul) must maintain premultiplied R/G/B <= A invariant");
            tray_check(center_p == 0xFFFFFFFFu && ring_blue && halo_soft && corner_p == 0u &&
                       corner_g == 0xFFFFFFFFu && corner_o == 0xFFEF4444u,
                       "ui_handle_draw must render white core, accent ring, soft outer halo, and preserve exterior pixels");
            img_destroy(&pm);
            img_destroy(&gdi);
            img_destroy(&over);
        } else {
            img_destroy(&pm);
            img_destroy(&gdi);
            img_destroy(&over);
            tray_check(false, "Failed to allocate handle test images");
        }
    }

    /* 3. Visual preview BMP: Light & Dark backdrops, 4x magnified handles, 1x/1.5x/2x mockups */
    {
        uint8_t saved_o[OV_BYTES];
        memcpy(saved_o, O, sizeof saved_o);
        Img prev = {0};
        if (img_create(&prev, 640, 460)) {
            Surf ps = surf_img(&prev, 0, 0);
            const uint32_t bgs[2] = {0xF8FAFCu, 0x1E293Bu};
            const uint32_t panels[2] = {0xFFFFFFu, 0x0F172Au};
            const uint32_t pbdrs[2] = {0xCBD5E1u, 0x475569u};
            for (int side = 0; side < 2; side++) {
                int ox = side * 320;
                d_fill(&ps, (RECT){ox, 0, ox + 320, 460}, bgs[side]);

                /* Row 1: 4x magnified handles (resize, arrow bend, radius knob) */
                const uint32_t fills[3] = {0xFFFFFFu, 0x2563EBu, 0xFFFFFFu};
                const uint32_t bdrs[3]  = {0x2563EBu, 0xFFFFFFu, 0x2563EBu};
                const int szs[3]        = {12, 12, 11};
                const float bws[3]      = {1.75f, 1.75f, 1.5f};
                for (int k = 0; k < 3; k++) {
                    Img z = {0};
                    if (img_create(&z, szs[k], szs[k])) {
                        Surf zs = surf_img(&z, 0, 0);
                        d_fill(&zs, (RECT){0, 0, szs[k], szs[k]}, bgs[side]);
                        ui_handle_draw(&zs, (RECT){0, 0, szs[k], szs[k]}, szs[k] * 0.5f, bws[k],
                                       fills[k], bdrs[k], false);
                        draw_zoom_4x(&ps, ox + 24 + k * 72, 18, &z);
                        img_destroy(&z);
                    }
                }
                /* Fixed ui_round_panel pill right of magnified handles */
                ui_round_panel(&ps, (RECT){ox + 236, 24, ox + 306, 62}, 8.f, panels[side], pbdrs[side], false);

                /* Rows 2-4: 1x, 1.5x, 2x selection frame + picked rounded red rect + curved arrow */
                const float scales[3] = {1.0f, 1.5f, 2.0f};
                const int ys[3] = {88, 200, 324};
                for (int r = 0; r < 3; r++) {
                    float sc = scales[r];
                    int hs = (int)lroundf(12.f * sc), h2 = hs / 2;
                    int y0 = ys[r], h = 84 + r * 14;
                    /* Left: selection frame with 8 circular handles */
                    RECT sf = {ox + 22, y0, ox + 132, y0 + h};
                    d_frame(&ps, sf, MAXI(1, (int)lroundf(1.5f * sc)), 0x2563EBu);
                    int xs[3] = {sf.left, (sf.left + sf.right) / 2, sf.right};
                    int ys3[3] = {sf.top, (sf.top + sf.bottom) / 2, sf.bottom};
                    for (int j = 0; j < 3; j++)
                        for (int i = 0; i < 3; i++)
                            if (!(i == 1 && j == 1))
                                ui_handle_draw(&ps, (RECT){xs[i] - h2, ys3[j] - h2, xs[i] - h2 + hs, ys3[j] - h2 + hs},
                                               6.f * sc, 1.75f * sc, 0xFFFFFFu, 0x2563EBu, false);

                    /* Right: red rounded rect + corner-radius handle (ov_radius_draw) + curved arrow handles */
                    POINT rp[2] = {{ox + 158, y0}, {ox + 288, y0 + h - 1}};
                    OvAnno ra = {.tool = T_RECT, .color = 0xEF4444u, .size = MAXI(2, (int)lroundf(2.f * sc)),
                                 .radius = (int)lroundf(10.f * sc), .pt = rp, .npt = 2, .cap = 2};
                    ov_style_region(&ra, &ps);
                    OvAnno *rap = &ra;
                    int n1 = 1, p0 = 0;
                    memset(O, 0, sizeof saved_o);
                    memcpy(O + OV_ANN, &rap, sizeof rap);
                    memcpy(O + OV_NANN, &n1, sizeof n1);
                    memcpy(O + OV_PICK, &p0, sizeof p0);
                    memcpy(O + OV_S, &sc, sizeof sc);
                    ov_radius_draw(&ps);
                    int rxs[2] = {rp[0].x, rp[1].x + 1}, rys[2] = {rp[0].y, rp[1].y + 1};
                    for (int j = 0; j < 2; j++)
                        for (int i = 0; i < 2; i++)
                            ui_handle_draw(&ps, (RECT){rxs[i] - h2, rys[j] - h2, rxs[i] - h2 + hs, rys[j] - h2 + hs},
                                           6.f * sc, 1.75f * sc, 0xFFFFFFu, 0x2563EBu, false);
                    /* Arrow with endpoint + solid accent curve handles */
                    float ax0 = (float)(ox + 178), ay0 = (float)(y0 + h - 22);
                    float ax1 = (float)(ox + 268), ay1 = (float)(y0 + 24);
                    d_arrow(&ps, ax0, ay0, ax1, ay1, 2.5f * sc, 0x2563EBu);
                    int cx1 = (int)lroundf(ax0 + (ax1 - ax0) * 0.35f), cy1 = (int)lroundf(ay0 + (ay1 - ay0) * 0.35f);
                    int cx2 = (int)lroundf(ax0 + (ax1 - ax0) * 0.65f), cy2 = (int)lroundf(ay0 + (ay1 - ay0) * 0.65f);
                    ui_handle_draw(&ps, (RECT){(int)ax0 - h2, (int)ay0 - h2, (int)ax0 - h2 + hs, (int)ay0 - h2 + hs},
                                   6.f * sc, 1.75f * sc, 0xFFFFFFu, 0x2563EBu, false);
                    ui_handle_draw(&ps, (RECT){cx1 - h2, cy1 - h2, cx1 - h2 + hs, cy1 - h2 + hs},
                                   6.f * sc, 1.75f * sc, 0x2563EBu, 0xFFFFFFu, false);
                    ui_handle_draw(&ps, (RECT){cx2 - h2, cy2 - h2, cx2 - h2 + hs, cy2 - h2 + hs},
                                   6.f * sc, 1.75f * sc, 0x2563EBu, 0xFFFFFFu, false);
                }
            }
            tray_check(save_bmp32(L"build\\tray-check\\handles-preview.bmp", &prev),
                       "Failed to write build/tray-check/handles-preview.bmp");
            img_destroy(&prev);
        } else {
            tray_check(false, "Failed to allocate handles preview image");
        }
        memcpy(O, saved_o, sizeof saved_o);
    }
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, WCHAR *cmd, int show)
{
    lang_choose(LG_ZH_CN);
    check_capture_toolbar();
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = fixture_proc;
    wc.hInstance = inst;
    wc.lpszClassName = L"Mica.test.recorder";
    RegisterClassW(&wc);
    fixture_recorder = CreateWindowW(wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, inst, NULL);
    D.hk[HK_CAPTURE].vk = VK_F1;
    lstrcpyW(D.hk[HK_CAPTURE].text, L"F1");
    D.hk[HK_DELAY].mod = MOD_ALT;
    D.hk[HK_DELAY].vk = VK_F1;
    lstrcpyW(D.hk[HK_DELAY].text, L"Alt+F1");
    D.cfg.capture_delay = 3;
    for (int pins = 0; pins < 3; pins++) {
        fixture_pins = pins != 0;
        fixture_visible = pins == 1;
        for (int state = REC_IDLE; state <= REC_ON_PAUSE; state++) {
            fixture_record_state = state;
            g_rec_busy = state != REC_IDLE;
            fixture_edge = state == REC_ON;
            fixture_cross = state == REC_ON_PAUSE;
            D.hk_disabled = pins == 2;
            HWND recorder = NULL;
            int actual = -1;
            HMENU menu = tray_build_menu(&recorder, &actual);
            tray_check(menu != NULL, "Tray menu could not be created");
            tray_check(actual == state, "Tray recorder state is incorrect");
            tray_check(GetMenuDefaultItem(menu, FALSE, 0) == TM_CAPTURE, "Capture is not the default command");
            WCHAR text[128];
            GetMenuStringW(menu, TM_CAPTURE, text, COUNTOF(text), MF_BYCOMMAND);
            tray_check(wcsstr(text, L"\tF1") != NULL, "Capture hotkey is missing");
            tray_check((GetMenuState(menu, TM_RECORD, MF_BYCOMMAND) & MF_GRAYED) == (state ? MF_GRAYED : 0),
                       "Recording entry enabled state is incorrect");
            tray_check((GetMenuState(menu, TM_REC_PAUSE, MF_BYCOMMAND) != (UINT)-1) == (state == REC_ON),
                       "Pause action does not match recorder state");
            tray_check((GetMenuState(menu, TM_REC_RESUME, MF_BYCOMMAND) != (UINT)-1) == (state == REC_ON_PAUSE),
                       "Resume action does not match recorder state");
            tray_check((GetMenuState(menu, TM_REC_END, MF_BYCOMMAND) != (UINT)-1) == (state != REC_IDLE),
                       "Stop action does not match recorder state");
            tray_check(GetMenuState(menu, TM_PRIVACY, MF_BYCOMMAND) != (UINT)-1, "Privacy capture is missing");
            HMENU delay_m = GetSubMenu(menu, 1);
            tray_check(delay_m && GetMenuItemCount(delay_m) == 3 &&
                       GetMenuState(delay_m, TM_DELAY_3, MF_BYCOMMAND) != (UINT)-1 &&
                       GetMenuState(delay_m, TM_DELAY_5, MF_BYCOMMAND) != (UINT)-1 &&
                       GetMenuState(delay_m, TM_DELAY_10, MF_BYCOMMAND) != (UINT)-1,
                       "Delay capture submenu items missing");
            if (delay_m) {
                GetMenuStringW(delay_m, TM_DELAY_3, text, COUNTOF(text), MF_BYCOMMAND);
                tray_check(wcsstr(text, L"\tAlt+F1") != NULL, "Default delay preset missing hotkey");
            }
            HMENU rulers = GetSubMenu(menu, state ? 8 : 6);
            tray_check(rulers && GetMenuItemCount(rulers) == 3, "Fork ruler submenu is missing");
            tray_check((GetMenuState(rulers, TM_EDGE_RULER, MF_BYCOMMAND) & MF_CHECKED) == (fixture_edge ? MF_CHECKED : 0),
                       "Edge ruler checkmark is incorrect");
            tray_check((GetMenuState(rulers, TM_EDGE_CROSS, MF_BYCOMMAND) & MF_CHECKED) == (fixture_cross ? MF_CHECKED : 0),
                       "Crosshair checkmark is incorrect");
            tray_check((GetMenuState(menu, TM_TOGGLE, MF_BYCOMMAND) != (UINT)-1) == (pins != 0),
                       "Pin submenu must only exist when pins exist");
            if (pins) {
                GetMenuStringW(menu, TM_TOGGLE, text, COUNTOF(text), MF_BYCOMMAND);
                tray_check(!lstrcmpW(text, fixture_visible ? T(M_HIDE_PINS) : T(M_SHOW_PINS)),
                           "Pin show/hide caption is incorrect");
            }
            tray_check((GetMenuState(menu, TM_DISABLE_HK, MF_BYCOMMAND) & MF_CHECKED) == (D.hk_disabled ? MF_CHECKED : 0),
                       "Disable-hotkeys checkmark is incorrect");
            DestroyMenu(menu);
        }
    }
    D.cfg.shelf_enabled = true;
    {
        HWND recorder = NULL;
        int actual = -1;
        HMENU menu = tray_build_menu(&recorder, &actual);
        tray_check(menu != NULL && GetMenuState(menu, TM_SHELF_TOGGLE, MF_BYCOMMAND) != (UINT)-1 &&
                   GetMenuState(menu, TM_SHELF_ADD, MF_BYCOMMAND) != (UINT)-1,
                   "Pin shelf submenu items missing when shelf_enabled is true");
        if (menu)
            DestroyMenu(menu);
    }
    D.cfg.shelf_enabled = false;
    {
        HWND recorder = NULL;
        int actual = -1;
        D.update_avail[0] = 0;
        HMENU menu0 = tray_build_menu(&recorder, &actual);
        tray_check(menu0 && GetMenuState(menu0, TM_UPDATE, MF_BYCOMMAND) == (UINT)-1,
                   "Tray update menu item should be hidden when no update is available");
        if (menu0)
            DestroyMenu(menu0);
        lstrcpyW(D.update_avail, L"v2.3.0");
        HMENU menu1 = tray_build_menu(&recorder, &actual);
        WCHAR utext[128] = L"", tip[128] = L"";
        if (menu1)
            GetMenuStringW(menu1, TM_UPDATE, utext, COUNTOF(utext), MF_BYCOMMAND);
        tray_tip(tip, COUNTOF(tip));
        tray_check(menu1 && GetMenuState(menu1, TM_UPDATE, MF_BYCOMMAND) != (UINT)-1 &&
                   wcsstr(utext, L"v2.3.0") != NULL && wcsstr(tip, L"v2.3.0") != NULL,
                   "Tray menu or tooltip missing available update entry");
        if (menu1)
            DestroyMenu(menu1);
        D.update_avail[0] = 0;
    }
    {
        D.cfg.capture_delay = 15;
        HWND recorder = NULL;
        int actual = -1;
        HMENU menu = tray_build_menu(&recorder, &actual);
        HMENU delay_m = menu ? GetSubMenu(menu, 1) : NULL;
        WCHAR text[128] = {0};
        if (delay_m)
            GetMenuStringW(delay_m, TM_DELAY_DEF, text, COUNTOF(text), MF_BYCOMMAND);
        tray_check(delay_m && GetMenuItemCount(delay_m) == 5 &&
                   GetMenuState(delay_m, TM_DELAY_DEF, MF_BYCOMMAND) != (UINT)-1 &&
                   wcsstr(text, L"\tAlt+F1") != NULL,
                   "Custom capture delay item missing from submenu");
        if (menu)
            DestroyMenu(menu);
        D.cfg.capture_delay = 3;
    }
    if (delay_start(NULL, 5, true, NULL, NULL)) {
        HWND recorder = NULL;
        int actual = -1;
        HMENU menu = tray_build_menu(&recorder, &actual);
        tray_check(menu && GetSubMenu(menu, 1) == NULL &&
                   GetMenuState(menu, TM_DELAY_CANCEL, MF_BYCOMMAND) != (UINT)-1 &&
                   GetSubMenu(menu, actual ? 8 : 6) != NULL,
                   "Active delayed capture did not replace submenu with cancel item");
        if (menu)
            DestroyMenu(menu);
        delay_cancel();
    } else {
        tray_check(false, "delay_start failed in tray check");
    }
    check_phase3_quick_mark();
    DestroyWindow(fixture_recorder);
    fixture_recorder = NULL;
    tray_check(tray_rec_state(NULL) == REC_IDLE, "Missing recorder must be idle");
    check_record_controls();
    check_phase2_overlay();
    check_scheme_a_reedit();
    check_handles_and_chrome();
    {
        bool saved_once = D.once;
        Config tc = D.cfg;
        D.once = false;
        tc.tray = true;
        tc.open_capture = false;
        tc.open_capture_hotkeys = true;
        tray_check(tray_wanted(&tc), "Tray icon should be wanted when open_capture is off");
        tc.open_capture = true;
        tc.open_capture_hotkeys = false;
        tray_check(tray_wanted(&tc), "Tray icon should be wanted when background hotkeys are off");
        tc.open_capture_hotkeys = true;
        tray_check(tray_wanted(&tc), "Background hotkeys must respect the enabled tray switch");
        tc.tray = false;
        tray_check(!tray_wanted(&tc), "Background hotkeys must respect the disabled tray switch");
        tc.open_capture = false;
        tray_check(!tray_wanted(&tc), "Tray icon must be hidden when tray switch is off");
        D.once = true;
        tc.tray = true;
        tc.open_capture_hotkeys = false;
        tray_check(!tray_wanted(&tc), "Tray icon must be hidden in single-capture mode");
        D.once = saved_once;
    }
    char result[96]; DWORD n;
    int length = wsprintfA(result, "%d checks, %d failures\r\n", checks, failures);
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), result, length, &n, NULL);
    return failures ? 1 : 0;
}
