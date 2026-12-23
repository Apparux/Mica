/* Overlay live-text OCR selection, cursor/picker priority, rendering, and pin handoff checks. */
#include "core/common.h"
#include "capture/shot.h"
#include "overlay/overlay.h"
#include "overlay/ov_internal.h"
#include "pin/pin.h"
#include "shared/ocr/pin_text.h"

static int fixture_scan_count, fixture_cancel_count, fixture_last_serial;
static RECT fixture_last_sel;

#define ocr_ov_scan prod_ocr_ov_scan
#define ocr_ov_cancel prod_ocr_ov_cancel
#include "ocr/ocr_daemon.c"
#undef ocr_ov_scan
#undef ocr_ov_cancel

bool ocr_ov_scan(int serial, RECT sel, float screen, HWND daemon)
{
    (void)screen;
    (void)daemon;
    fixture_scan_count++;
    fixture_last_serial = serial;
    fixture_last_sel = sel;
    return true;
}

void ocr_ov_cancel(void)
{
    fixture_cancel_count++;
}

extern void tray_check(bool ok, const char *message);
extern void paint_band(HDC hdc, RECT B);
extern void set_tool(int tool);
extern uint8_t ovp_pass;
extern void ov_marker_begin_draw(POINT p);
extern void ov_marker_drag_update(POINT p);
extern void ov_marker_end_draw(void);
extern bool anno_hit(const OvAnno *a, POINT p);
extern void anno_render(const OvAnno *a, const Surf *s, HDC dc, const Surf *src);
extern void undo(void);
extern void annos_reset(void);
extern void canvas_free(void);

static PinOcrWire *make_test_wire(int id, const WCHAR *text, RECT rc, size_t *out_size)
{
    OcrLine line = {.rc = rc, .text = 0, .len = lstrlenW(text)};
    ocr_horizontal_quad(&line);
    Str chars = {0}, centers = {0};
    str_add(&chars, text);
    for (int i = 0; i < line.len; i++) {
        WCHAR pos = (WCHAR)((2 * i + 1) * 65535 / (2 * line.len));
        str_addn(&centers, &pos, 1);
    }
    OcrOut out = {.line = &line, .n = 1, .chars = chars, .centers = centers};
    PinOcrWire *w = pin_text_pack(id, &out, out_size);
    str_free(&chars);
    str_free(&centers);
    return w;
}

void check_overlay_live_text(HWND fixture_hwnd)
{
    uint8_t saved_o[OV_BYTES];
    memcpy(saved_o, O, sizeof saved_o);
    AnnoPrefs saved_prefs = *ov_style_prefs();
    uint8_t saved_ocr_there = ocr_there;
    uint8_t saved_panel_on = ocr_panel_on;
    uint8_t saved_pass = ovp_pass;

    Img shot_img = {0}, band = {0};
    if (!img_create(&shot_img, 200, 220) || !img_create(&band, 200, 220)) {
        img_destroy(&shot_img);
        img_destroy(&band);
        tray_check(false, "Failed to allocate buffers for overlay live text check");
        return;
    }
    for (int i = 0; i < 200 * 220; i++)
        shot_img.px[i] = 0x00FFFFFFu;

    Shot sh = {0};
    sh.vw = 200;
    sh.vh = 220;
    sh.ntile = 1;
    sh.tile[0].rc = (RECT){0, 0, 200, 220};
    sh.tile[0].bits = (const uint8_t *)shot_img.px;
    sh.tile[0].pitch = 200 * 4;
    sh.tile[0].scale = 1.f;

    memset(O, 0, sizeof saved_o);
    HCURSOR c_cross = LoadCursorW(NULL, IDC_CROSS);
    HCURSOR c_arrow = LoadCursorW(NULL, IDC_ARROW);
    HCURSOR c_move = LoadCursorW(NULL, IDC_SIZEALL);
    HCURSOR c_ibeam = LoadCursorW(NULL, IDC_IBEAM);
    memcpy(O + OV_C_CROSS, &c_cross, sizeof c_cross);
    memcpy(O + OV_C_ARROW, &c_arrow, sizeof c_arrow);
    memcpy(O + OV_C_MOVE, &c_move, sizeof c_move);
    memcpy(O + OV_C_IBEAM, &c_ibeam, sizeof c_ibeam);

    RECT sel = {20, 20, 180, 100};
    float sc = 1.f;
    ov_put_int(OV_PHASE, PH_EDIT);
    ov_put_int(OV_PICK, -1);
    ov_put_int(OV_DRAG, DR_NONE);
    ov_put_int(OV_TOOL, T_NONE);
    memcpy(O + OV_HWND, &fixture_hwnd, sizeof fixture_hwnd);
    memcpy(O + OV_DAEMON, &fixture_hwnd, sizeof fixture_hwnd);
    memcpy(O + OV_SHOT, &sh, sizeof sh);
    memcpy(O + OV_SEL, &sel, sizeof sel);
    memcpy(O + OV_S, &sc, sizeof sc);
    memcpy(O + OV_BAND, &band, sizeof band);
    O[OV_ACTIVE] = 1;
    O[OV_PIXELS] = 1;
    ocr_there = 1;
    ocr_panel_on = 0;

    fixture_scan_count = 0;
    fixture_cancel_count = 0;
    fixture_last_serial = 0;
    ov_live_text_reset();
    ov_live_text_set_enabled(false);
    ov_live_text_on_timer();
    tray_check(fixture_scan_count == 0, "Disabled capture_live_text must not start OCR scans");

    size_t wire_sz = 0;
    PinOcrWire *w_bad = make_test_wire(1, L"Hello world", (RECT){10, 20, 110, 40}, &wire_sz);
    tray_check(w_bad && !ov_live_text_apply(1, w_bad, wire_sz),
               "ov_live_text_apply must reject payloads while disabled");
    mem_free(w_bad);

    ov_live_text_set_enabled(true);
    ov_live_text_on_timer();
    tray_check(fixture_scan_count == 1 && fixture_last_serial > 0 && rect_eq(&fixture_last_sel, &sel),
               "ov_live_text_on_timer must dispatch ocr_ov_scan for O.sel");

    PinOcrWire *w_good = make_test_wire(fixture_last_serial, L"Hello world", (RECT){10, 20, 110, 40}, &wire_sz);
    tray_check(w_good != NULL, "Failed to pack PinOcrWire for overlay live text test");
    if (w_good) {
        tray_check(!ov_live_text_apply(fixture_last_serial + 1, w_good, wire_sz),
                   "ov_live_text_apply must reject mismatched serial");

        RECT shifted = {22, 20, 182, 100};
        memcpy(O + OV_SEL, &shifted, sizeof shifted);
        tray_check(!ov_live_text_apply(fixture_last_serial, w_good, wire_sz),
                   "ov_live_text_apply must reject mismatched O.sel");
        memcpy(O + OV_SEL, &sel, sizeof sel);

        tray_check(ov_live_text_apply(fixture_last_serial, w_good, wire_sz) && ov_live_text_has_data(),
                   "ov_live_text_apply must accept matching serial and O.sel");
        mem_free(w_good);
    }

    /* Text is at selection-local [10,20)-(110,40) => overlay coords [30,40)-(130,60). */
    POINT on_text = {50, 50}, on_blank = {150, 80};
    ov_put_pt(OV_CUR, on_text);
    tray_check(ov_live_text_hit(on_text) && cursor_for(on_text) == c_ibeam && ov_live_text_suppress_picker(),
               "Hovering live text with no tool must show I-beam and suppress color picker");

    ov_put_pt(OV_CUR, on_blank);
    tray_check(!ov_live_text_hit(on_blank) && cursor_for(on_blank) == c_cross && !ov_live_text_suppress_picker(),
               "Hovering blank area with no selection must keep crosshair and color picker");

    ov_put_int(OV_TOOL, T_RECT);
    ov_put_pt(OV_CUR, on_text);
    tray_check(!ov_live_text_hit(on_text) && !ov_live_text_suppress_picker(),
               "Active annotation tool must disable live text hit and picker suppression");
    ov_put_int(OV_TOOL, T_NONE);

    ov_put_int(OV_PICK, 0);
    tray_check(!ov_live_text_hit(on_text) && !ov_live_text_suppress_picker(),
               "Picked annotation must disable live text hit and picker suppression");
    ov_put_int(OV_PICK, -1);

    /* Drag selection, picker suppression across blank margin, DR_LTEXT cancel, Select All. */
    tray_check(ov_live_text_down((POINT){30, 50}) && ov_live_text_sel == 0,
               "Mouse-down on text must start at zero-width selection");
    ov_put_int(OV_DRAG, DR_LTEXT);
    tray_check(cursor_for(on_blank) == c_ibeam, "DR_LTEXT must force I-beam cursor even outside text");
    ov_live_text_move((POINT){78, 50});
    Str got = {0};
    tray_check(ov_live_text_sel == 1 && ov_live_text_get_sel(&got) && got.p && !wcsncmp(got.p, L"Hello", 5),
               "Dragging across text must extract selected prefix");
    str_free(&got);
    ov_put_pt(OV_CUR, on_blank);
    tray_check(ov_live_text_suppress_picker(),
               "Active live text selection must keep color picker suppressed");

    tray_check(ov_live_text_cancel_sel() && ov_get_int(OV_DRAG) == DR_NONE && ov_live_text_sel == 0,
               "ov_live_text_cancel_sel must exit DR_LTEXT and clear selection");

    tray_check(ov_live_text_down((POINT){30, 50}), "Second text selection down must succeed");
    ov_live_text_move((POINT){78, 50});
    tray_check(ov_live_text_select_all(), "Ctrl+A with active text selection must select all recognized text");
    tray_check(ov_live_text_get_sel(&got) && got.p && !lstrcmpW(got.p, L"Hello world"),
               "Select all must yield full recognized line text");
    str_free(&got);

    RECT sel_b = {0};
    ov_live_text_bounds(&sel_b);
    tray_check(!rect_empty(&sel_b) && sel_b.left <= 30 && sel_b.top <= 40 && sel_b.right >= 130 && sel_b.bottom >= 60,
               "ov_live_text_bounds must cover selected quads within O.sel");

    /* DirectComposition PASS_UI rendering */
    memcpy(O + OV_VIS + VIS_BRIGHT, &sel, sizeof sel);
    memcpy(O + OV_VIS + VIS_ACT, &sel_b, sizeof sel_b);
    O[OV_DC] = 1;
    ovp_pass = 0; /* PASS_UI */
    paint_band(NULL, (RECT){0, 0, 200, 64});
    uint32_t dc_in = band.px[50 * 200 + 50];
    uint32_t dc_out = band.px[50 * 200 + 150];
    tray_check((dc_in >> 24) == 0xFFu && (dc_in & 255u) > ((dc_in >> 16) & 255u) && dc_out == 0u,
               "PASS_UI must render opaque accent highlight over selected text and leave exterior transparent");

    /* GDI rendering and clean clear */
    HDC mdc = CreateCompatibleDC(NULL);
    HBITMAP mbmp = mdc ? CreateCompatibleBitmap(mdc, 200, 220) : NULL;
    HGDIOBJ old = mbmp ? SelectObject(mdc, mbmp) : NULL;
    if (mbmp) {
        O[OV_DC] = 0;
        paint_band(mdc, (RECT){0, 0, 200, 64});
        uint32_t gdi_in = band.px[50 * 200 + 50];
        uint32_t gdi_out = band.px[50 * 200 + 150];
        tray_check((gdi_in & 255u) > ((gdi_in >> 16) & 255u) && (gdi_out & 0xFFFFFFu) == 0xFFFFFFu,
                   "GDI paint_band must tint selected text quads without affecting blank pixels");

        int ver_before = ov_get_int(OV_ACT_VER);
        ov_live_text_clear_sel();
        tray_check(ov_live_text_sel == 0 && ov_get_int(OV_ACT_VER) == ver_before + 1,
                   "ov_live_text_clear_sel must clear ov_live_text_sel and bump OV_ACT_VER");
        RECT empty_b = {0};
        memcpy(O + OV_VIS + VIS_ACT, &empty_b, sizeof empty_b);
        paint_band(mdc, (RECT){0, 0, 200, 64});
        uint32_t gdi_cleared = band.px[50 * 200 + 50];
        tray_check((gdi_cleared & 0xFFFFFFu) == 0xFFFFFFu,
                   "Clearing live text selection must restore clean background pixels");
        SelectObject(mdc, old);
        DeleteObject(mbmp);
    } else {
        tray_check(false, "Failed to create GDI test bitmap");
    }
    if (mdc)
        DeleteDC(mdc);
    tray_check(O[OV_CANVAS_OK] == 0 && ov_get_int(OV_NANN) == 0,
               "Live text selection must never write into OV_CANVAS or annotations");

    /* Tool change via set_tool & selection move & Pin handoff */
    ov_live_text_down((POINT){30, 50});
    ov_live_text_move((POINT){78, 50});
    set_tool(T_ARROW);
    tray_check(ov_get_int(OV_TOOL) == T_ARROW && ov_live_text_sel == 0 && !ov_live_text_has_data(),
               "Switching to an annotation tool must clear text selection");
    set_tool(T_ARROW);
    tray_check(ov_get_int(OV_TOOL) == T_NONE && ov_live_text_has_data(),
               "Toggling tool back to T_NONE with unchanged O.sel keeps scanned text");

    ov_put_int(OV_NANN, 1);
    ov_live_text_handoff_pin();
    tray_check(ov_live_text_has_data(), "Annotated capture must not hand off pre-scanned text to Pin");

    ov_put_int(OV_NANN, 0);
    ov_live_text_handoff_pin();
    tray_check(!ov_live_text_has_data(), "Unannotated capture must hand off PinText on Pin");
    pin_seed_next_text(NULL, 0, 0); /* clear test seed */

    int cancels_before = fixture_cancel_count;
    ov_live_text_on_timer();
    RECT moved = {25, 20, 185, 100};
    memcpy(O + OV_SEL, &moved, sizeof moved);
    ov_live_text_on_sel_changed();
    tray_check(fixture_cancel_count == cancels_before + 1,
               "Changing O.sel while OCR scan is pending must cancel pending scan");

    /* Smart Marker OCR text-snap integration */
    {
        memcpy(O + OV_SEL, &sel, sizeof sel);
        ov_live_text_reset();
        ov_marker_set_mode(MARKER_SMART);
        set_tool(T_MARKER);
        tray_check(ov_get_int(OV_TOOL) == T_MARKER && !ov_live_text_has_data(),
                   "Switching to T_MARKER must keep ov_live_text_has_data false for T_NONE");
        int scans_m = fixture_scan_count;
        ov_live_text_on_timer();
        tray_check(fixture_scan_count == scans_m + 1,
                   "Smart Marker must trigger OCR scan when no cached text exists");

        OcrLine lines[2] = {
            {.rc = {10, 20, 70, 38}, .text = 0, .len = 5},
            {.rc = {10, 42, 70, 60}, .text = 5, .len = 4},
        };
        ocr_horizontal_quad(&lines[0]);
        ocr_horizontal_quad(&lines[1]);
        Str ch = {0}, ct = {0};
        str_add(&ch, L"AlphaBeta");
        for (int li = 0; li < 2; li++)
            for (int ci = 0; ci < lines[li].len; ci++) {
                WCHAR cpos = (WCHAR)((2 * ci + 1) * 65535 / (2 * lines[li].len));
                str_addn(&ct, &cpos, 1);
            }
        OcrOut o2 = {.line = lines, .n = 2, .chars = ch, .centers = ct};
        size_t w2_sz = 0;
        PinOcrWire *w2 = pin_text_pack(fixture_last_serial, &o2, &w2_sz);
        str_free(&ch);
        str_free(&ct);
        tray_check(w2 && ov_live_text_apply(fixture_last_serial, w2, w2_sz),
                   "ov_live_text_apply must accept OCR result while T_MARKER + MARKER_SMART is active");
        mem_free(w2);

        /* Padded hover I-beam inside O.sel, off-text crosshair, and mode suppression */
        tray_check(cursor_for((POINT){50, 49}) == c_ibeam && cursor_for((POINT){27, 49}) == c_ibeam &&
                   cursor_for((POINT){150, 90}) == c_cross,
                   "Smart Marker must show I-beam on text (with margin) and crosshair on blank area");
        ov_marker_set_mode(MARKER_LINE);
        tray_check(cursor_for((POINT){50, 49}) == c_cross,
                   "MARKER_LINE must disable text-snap I-beam cursor");
        ov_marker_set_mode(MARKER_SMART);

        /* Zero-drag click on text leaves 0 annotations */
        ov_marker_begin_draw((POINT){50, 49});
        ov_marker_end_draw();
        tray_check(ov_get_int(OV_NANN) == 0, "Zero-drag click on text in MARKER_SMART must drop cleanly");

        /* Multi-line drag produces non-overlapping MARKER_TEXT quads, pure multiply, 1-step undo */
        ov_marker_begin_draw((POINT){35, 49});
        ov_marker_drag_update((POINT){75, 71});
        ov_marker_end_draw();
        OvAnno *ann = NULL;
        memcpy(&ann, O + OV_ANN, sizeof ann);
        int nann = ov_get_int(OV_NANN);
        bool quad_ok = nann == 1 && ann[0].tool == T_MARKER && ann[0].fill == MARKER_TEXT &&
                       ann[0].npt == 8 && ann[0].pt[2].y <= ann[0].pt[4].y &&
                       anno_hit(&ann[0], (POINT){50, 49}) && anno_hit(&ann[0], (POINT){50, 71});
        tray_check(quad_ok, "Smart Marker multi-line drag must commit single non-overlapping MARKER_TEXT anno");

        if (quad_ok) {
            Surf bs = surf_img(&band, 0, 0);
            d_fill(&bs, (RECT){0, 0, 100, 100}, 0xFFFFFFu);
            d_fill(&bs, (RECT){45, 60, 85, 85}, 0x1E293Bu);
            OvAnno mt = ann[0];
            mt.color = 0xFFFF00u;
            anno_render(&mt, &bs, band.dc, &bs);
            uint32_t wl = band.px[49 * 200 + 40], dk = band.px[71 * 200 + 60];
            tray_check((wl & 0xFFFF00u) == 0xFFFF00u && (wl & 255u) < 255u &&
                       ((dk >> 16) & 255u) <= 0x1Eu && ((dk >> 8) & 255u) <= 0x29u && (dk & 255u) < 0x3Bu,
                       "MARKER_TEXT must render pure multiply on light and dark backgrounds");
        }
        undo();
        tray_check(ov_get_int(OV_NANN) == 0, "undo() must remove multi-line MARKER_TEXT highlight in one step");
        annos_reset();
        canvas_free();
        set_tool(T_NONE);
    }

    ov_live_text_reset();
    ov_live_text_set_enabled(true);
    img_destroy(&band);
    img_destroy(&shot_img);
    ovp_pass = saved_pass;
    ocr_there = saved_ocr_there;
    ocr_panel_on = saved_panel_on;
    ov_style_apply_prefs(&saved_prefs);
    memcpy(O, saved_o, sizeof saved_o);
}
