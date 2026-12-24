/* Real capture toolbar and HMENU construction with synthetic module/pin/ruler/recorder state. */
#include "core/common.h"
#include "pin/pin.h"
#include "shared/ocr/pin_text.h"
#include "translate/translate_picture.h"
static HWND fixture_recorder;
static HWND fixture_find(const WCHAR *cls, const WCHAR *title) { return fixture_recorder; }
int fixture_pin_count(void);
bool fixture_pin_visible(void);
bool fixture_pin_through(void);
bool fixture_edge_visible(void);
bool fixture_cross_visible(void);
#define FindWindowW fixture_find
#define pin_count fixture_pin_count
#define pin_any_visible fixture_pin_visible
#define pin_any_through fixture_pin_through
#define edge_ruler_visible fixture_edge_visible
#define edge_ruler_cross_visible fixture_cross_visible
#include "app/daemon_tray.c"
#undef FindWindowW
#undef pin_count
#undef pin_any_visible
#undef pin_any_through
#undef edge_ruler_visible
#undef edge_ruler_cross_visible
#define wWinMain production_main
#include "app/main.c"
#undef wWinMain

static int fixture_pins, fixture_record_state;
static bool fixture_visible, fixture_through, fixture_edge, fixture_cross;
int fixture_pin_count(void) { return fixture_pins; }
bool fixture_pin_visible(void) { return fixture_visible; }
bool fixture_pin_through(void) { return fixture_through; }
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
void check_phase2_overlay(void);
void check_phase3_quick_mark(HWND fixture_hwnd);
void check_marker_modes(HWND fixture_hwnd);
void check_overlay_live_text(HWND fixture_hwnd);
void check_overlay_and_pin_qr(HWND fixture_hwnd);
void check_scheme_a_reedit(void);
void check_handles_and_chrome(void);
void check_auto_update(HWND window);
void check_pin_edit(void);
void check_history(void);

typedef struct { int id; RECT rc; } ToolbarItem;
extern int tb_items(const void *visual, ToolbarItem *items);
extern int tb_hit(POINT p);
extern const WCHAR *tip_text(int id, int tool);
extern uint8_t ov_picture;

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
        -1, B_UNDO, -1, B_OCR, B_LONG, B_REC, B_GIF, B_PRIVACY, B_PIN, B_SAVE, B_MORE, B_CLOSE, B_OK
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
        tray_check(toolbar_index(B_REDO) < 0 && toolbar_index(B_BEAUTIFY) < 0 &&
                   tb_more_actions[0] == B_REDO && tb_more_actions_count == (ocr ? 4 : 3) &&
                   tb_more_actions[tb_more_actions_count - 1] == B_BEAUTIFY,
                   "Redo and Beautify must be in More by default");
        check_toolbar_hits();

        D.cfg.toolbar.folded = 0;
        D.cfg.toolbar.action_folded = 0;
        ov_toolbar_begin();
        tray_check(tb_count <= TB_ITEMS && toolbar_index(B_MORE) == tb_count - 3 &&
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

        /* Reordering right-side actions (including Pin and Save) must take effect in both modes. */
        config_defaults(&D.cfg);
        static const uint8_t reordered[TB_ACT_COUNT] = {
            TB_ACT_PIN, TB_ACT_LONG, TB_ACT_SAVE, TB_ACT_OCR, TB_ACT_REC,
            TB_ACT_GIF, TB_ACT_PRIVACY, TB_ACT_TRANSLATE, TB_ACT_OCRCOPY, TB_ACT_BEAUTIFY,
            TB_ACT_CLOSE, TB_ACT_COPY
        };
        memcpy(D.cfg.toolbar.action_order, reordered, sizeof reordered);
        ov_toolbar_begin();
        tray_check(toolbar_index(B_PIN) >= 0 && toolbar_index(B_LONG) == toolbar_index(B_PIN) + 1 &&
                   toolbar_index(B_SAVE) == toolbar_index(B_LONG) + 1 &&
                   (!ocr || toolbar_index(B_OCR) == toolbar_index(B_SAVE) + 1) &&
                   toolbar_index(B_MORE) == tb_count - 3,
                   "Reordered right-side actions failed to apply in folded toolbar");
        check_toolbar_hits();

        D.cfg.toolbar.fold = false;
        ov_toolbar_begin();
        tray_check(toolbar_index(B_PIN) >= 0 && toolbar_index(B_LONG) == toolbar_index(B_PIN) + 1 &&
                   toolbar_index(B_SAVE) == toolbar_index(B_LONG) + 1 &&
                   toolbar_index(B_BEAUTIFY) == tb_count - 3 && toolbar_index(B_CLOSE) == tb_count - 2,
                   "Reordered right-side actions failed to apply in expanded toolbar");
        check_toolbar_hits();

        /* Folding and disabling Close/Copy. */
        config_defaults(&D.cfg);
        D.cfg.toolbar.action_folded |= (1u << TB_ACT_CLOSE) | (1u << TB_ACT_COPY);
        ov_toolbar_begin();
        tray_check(toolbar_index(B_CLOSE) < 0 && toolbar_index(B_OK) < 0 &&
                   toolbar_index(B_MORE) == tb_count - 1 &&
                   tb_more_actions_count >= 3 &&
                   tb_more_actions[tb_more_actions_count - 2] == B_CLOSE &&
                   tb_more_actions[tb_more_actions_count - 1] == B_OK,
                   "Folding Close/Copy did not move them into More menu with B_MORE at the right end");
        check_toolbar_hits();

        D.cfg.toolbar.action_enabled &= ~((1u << TB_ACT_CLOSE) | (1u << TB_ACT_COPY));
        ov_toolbar_begin();
        bool more_has_end = false;
        for (int i = 0; i < tb_more_actions_count; i++)
            if (tb_more_actions[i] == B_CLOSE || tb_more_actions[i] == B_OK)
                more_has_end = true;
        tray_check(toolbar_index(B_CLOSE) < 0 && toolbar_index(B_OK) < 0 && !more_has_end &&
                   toolbar_index(B_MORE) == tb_count - 1,
                   "Disabling Close/Copy left a toolbar or More-menu entry");
        check_toolbar_hits();

        /* Reordering Copy before Close and before Save keeps layout and 46px Copy hit parity. */
        config_defaults(&D.cfg);
        static const uint8_t copy_before_close[TB_ACT_COUNT] = {
            TB_ACT_TRANSLATE, TB_ACT_OCR, TB_ACT_OCRCOPY, TB_ACT_LONG, TB_ACT_REC,
            TB_ACT_GIF, TB_ACT_PRIVACY, TB_ACT_BEAUTIFY, TB_ACT_PIN, TB_ACT_SAVE,
            TB_ACT_COPY, TB_ACT_CLOSE
        };
        memcpy(D.cfg.toolbar.action_order, copy_before_close, sizeof copy_before_close);
        ov_toolbar_begin();
        tray_check(toolbar_index(B_MORE) == tb_count - 3 && toolbar_index(B_OK) == tb_count - 2 &&
                   toolbar_index(B_CLOSE) == tb_count - 1,
                   "Swapping Copy before Close did not place B_MORE before [Copy, Close]");
        check_toolbar_hits();

        static const uint8_t copy_before_save[TB_ACT_COUNT] = {
            TB_ACT_TRANSLATE, TB_ACT_OCR, TB_ACT_OCRCOPY, TB_ACT_LONG, TB_ACT_REC,
            TB_ACT_GIF, TB_ACT_PRIVACY, TB_ACT_BEAUTIFY, TB_ACT_PIN, TB_ACT_COPY,
            TB_ACT_SAVE, TB_ACT_CLOSE
        };
        memcpy(D.cfg.toolbar.action_order, copy_before_save, sizeof copy_before_save);
        ov_toolbar_begin();
        tray_check(toolbar_index(B_OK) >= 0 && toolbar_index(B_SAVE) == toolbar_index(B_OK) + 1 &&
                   toolbar_index(B_MORE) == tb_count - 2 && toolbar_index(B_CLOSE) == tb_count - 1,
                   "Moving Copy before Save did not place B_MORE before trailing Close");
        check_toolbar_hits();

        /* Pin-edit safeguard: Close and Update-pin remain enabled and unfolded on the main bar. */
        ov_picture = 1;
        config_defaults(&D.cfg);
        D.cfg.toolbar.action_enabled = 0;
        D.cfg.toolbar.action_folded = ~0u;
        ov_toolbar_begin();
        tray_check(toolbar_index(B_CLOSE) >= 0 && toolbar_index(B_OK) >= 0 &&
                   !lstrcmpW(ov_toolbar_tip(B_OK), T(PIN_EDIT_DONE)),
                   "Pin-edit safeguard must keep Close and Update-pin buttons on the main bar");
        check_toolbar_hits();
        ov_picture = 0;

        D.cfg.toolbar.enabled = 0;
        D.cfg.toolbar.action_enabled = 0;
        D.cfg.toolbar.fold = true;
        ov_toolbar_begin();
        static const int empty[] = {B_UNDO, -1, B_MORE};
        tray_check(tb_count == COUNTOF(empty) && !memcmp(tb_order, empty, sizeof empty),
                   "Disabling configurable items lost history or More command (folded)");

        D.cfg.toolbar.fold = false;
        ov_toolbar_begin();
        static const int empty_expanded[] = {B_UNDO, B_REDO};
        tray_check(tb_count == COUNTOF(empty_expanded) && !memcmp(tb_order, empty_expanded, sizeof empty_expanded),
                   "Disabling configurable items left a dangling separator or lost history (expanded)");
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

static bool check_pin_double_click(HWND h, int id)
{
    OcrLine line = {.rc = {40, 60, 120, 80}, .len = 4};
    ocr_horizontal_quad(&line);
    OcrOut out = {.line = &line, .n = 1, .chars = {.p = L"Mica", .n = 4},
                  .centers = {.p = L"\x2000\x6000\xA000\xE000", .n = 4}};
    size_t size = 0;
    PinOcrWire *wire = pin_text_pack(id, &out, &size);
    bool applied = wire && pin_text_apply(id, wire, size);
    mem_free(wire);
    if (!applied) return false;

    SendMessageW(h, WM_LBUTTONDBLCLK, MK_LBUTTON, MAKELPARAM(70, 70));
    if (!IsWindow(h)) return false;
    /* With a real selection, the first Escape clears it rather than closing. */
    SendMessageW(h, WM_KEYDOWN, VK_ESCAPE, 0);
    SendMessageW(h, WM_KEYUP, VK_ESCAPE, 0);
    if (!IsWindow(h)) return false;
    SendMessageW(h, WM_LBUTTONDBLCLK, MK_LBUTTON, MAKELPARAM(70, 140));
    return !IsWindow(h);
}

/* Dispatch real frame messages until the rest timer, not just WM_PAINT.
 * Every frame must keep the image point under the cursor within one pixel. */
static bool zoom_settled(HWND h, int target)
{
    double deadline = now_ms() + 1500.;
    while (now_ms() < deadline) {
        MSG msg;
        if (!PeekMessageW(&msg, h, 0, 0, PM_REMOVE)) {
            MsgWaitForMultipleObjectsEx(0, NULL, 100, QS_POSTMESSAGE | QS_TIMER, MWMO_INPUTAVAILABLE);
            continue;
        }
        DispatchMessageW(&msg);
        RECT r;
        GetWindowRect(h, &r);
        int w = r.right - r.left, ht = r.bottom - r.top;
        int dx = r.left + MulDiv(150, w, 307) - 310, dy = r.top + MulDiv(120, ht, 251) - 260;
        if (dx < -1 || dx > 1 || dy < -1 || dy > 1) return false;
        if (msg.message == WM_TIMER && msg.wParam == 2) return w == target;
    }
    return false;
}

/* Stand in for the region UxTheme leaves at the size the pin had when it became layered. */
static bool stale_region_goes(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    RECT box;
    SetWindowRgn(h, CreateRectRgn(0, 0, 60, 60), FALSE);
    if (GetWindowRgnBox(h, &box) == ERROR) return false;
    SendMessageW(h, msg, wp, lp);
    return GetWindowRgnBox(h, &box) == ERROR;
}

static bool check_zoom_layer(HWND h)
{
    const LPARAM point = MAKELPARAM(310, 260);
    if (GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_LAYERED) return false;

    SendMessageW(h, WM_MOUSEWHEEL, MAKEWPARAM(MK_CONTROL, -WHEEL_DELTA), point);
    SendMessageW(h, WM_MOUSEWHEEL, MAKEWPARAM(0, -WHEEL_DELTA), point);
    SendMessageW(h, WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA), point);
    BYTE alpha = 0;
    DWORD flags = 0;
    if (!(GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_LAYERED) ||
        GetLayeredWindowAttributes(h, NULL, &alpha, &flags)) return false;
    if (!zoom_settled(h, 307)) return false;
    if (!stale_region_goes(h, WM_DWMNCRENDERINGCHANGED, FALSE, 0) ||
        !stale_region_goes(h, WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA), point)) return false;
    SendMessageW(h, WM_MOUSEWHEEL, MAKEWPARAM(0, -WHEEL_DELTA), point);
    if (!zoom_settled(h, 307)) return false;
    if (!GetLayeredWindowAttributes(h, NULL, &alpha, &flags) || !(flags & LWA_ALPHA) ||
        alpha != 90 * 255 / 100) return false;
    SendMessageW(h, WM_MOUSEWHEEL, MAKEWPARAM(MK_CONTROL, WHEEL_DELTA), point);
    return !(GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_LAYERED);
}

static bool check_pin_xform_and_through(void)
{
    pin_set_live_text(true);
    Img img;
    if (!img_create(&img, 160, 100)) return false;
    for (int i = 0; i < img.w * img.h; i++) img.px[i] = 0xFFFFFFFFu;
    int id = pin_add_id(&img, 160, 140, false, NULL);
    if (!id) return false;
    HWND h = FindWindowW(L"Mica.pin", NULL);
    if (!h || GetWindowThreadProcessId(h, NULL) != GetCurrentThreadId()) return false;

    BYTE ks[256] = {0};
    ks[VK_CONTROL] = 0x80;
    SetKeyboardState(ks);
    SendMessageW(h, WM_KEYDOWN, 'R', 0);
    RECT wr = {0};
    GetWindowRect(h, &wr);
    bool ok = (wr.right - wr.left) == 100 && (wr.bottom - wr.top) == 160 && wr.left == 190 && wr.top == 110;

    /* Stale OCR payload keyed by pre-transform id must be rejected. */
    OcrLine line = {.rc = {10, 10, 80, 30}, .len = 2};
    ocr_horizontal_quad(&line);
    OcrOut out = {.line = &line, .n = 1, .chars = {.p = L"ok", .n = 2}, .centers = {.p = L"\x4000\xC000", .n = 2}};
    size_t size = 0;
    PinOcrWire *wire = pin_text_pack(id, &out, &size);
    if (ok && (!wire || pin_text_apply(id, wire, size))) ok = false;
    mem_free(wire);

    ks[VK_SHIFT] = 0x80;
    SetKeyboardState(ks);
    SendMessageW(h, WM_KEYDOWN, 'R', 0);
    GetWindowRect(h, &wr);
    if (ok && ((wr.right - wr.left) != 160 || (wr.bottom - wr.top) != 100 || wr.left != 160 || wr.top != 140))
        ok = false;

    /* Opaque click-through: must add WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE with alpha=255. */
    ks[VK_SHIFT] = 0;
    SetKeyboardState(ks);
    SendMessageW(h, WM_KEYDOWN, 'T', 0);
    LONG ex = GetWindowLongW(h, GWL_EXSTYLE);
    BYTE alpha = 0;
    DWORD flags = 0;
    if (ok && (!pin_any_through() ||
               (ex & (WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE)) !=
                   (WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE) ||
               !GetLayeredWindowAttributes(h, NULL, &alpha, &flags) || !(flags & LWA_ALPHA) || alpha != 255 ||
               SendMessageW(h, WM_NCHITTEST, 0, MAKELPARAM(200, 180)) != HTTRANSPARENT))
        ok = false;

    /* Escape must not close a click-through pin. */
    ks[VK_CONTROL] = 0;
    SetKeyboardState(ks);
    SendMessageW(h, WM_KEYDOWN, VK_ESCAPE, 0);
    SendMessageW(h, WM_KEYUP, VK_ESCAPE, 0);
    if (ok && !IsWindow(h)) ok = false;

    /* Fullscreen bypass (D.aside=2) must NOT unregister HK_PIN_THROUGH while a pin is click-through,
     * and must step aside again once all pins unlock. */
    if (ok) {
        HWND dh = CreateWindowW(L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, NULL, NULL);
        HWND probe = CreateWindowW(L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, NULL, NULL);
        if (dh && probe) {
            HWND saved_hw = D.hwnd;
            int saved_aside = D.aside;
            bool saved_dis = D.hk_disabled;
            Hotkey saved_hk = D.hk[HK_PIN_THROUGH];
            UINT mod = MOD_CONTROL | MOD_ALT | MOD_SHIFT;
            D.hwnd = dh;
            D.aside = 2;
            D.hk_disabled = false;
            hotkey_apply(HK_PIN_THROUGH, mod, VK_F23);
            if (!D.hk[HK_PIN_THROUGH].ok || RegisterHotKey(probe, 99, mod | MOD_NOREPEAT, VK_F23))
                ok = false;
            pin_unthrough_all();
            hotkey_apply(HK_PIN_THROUGH, mod, VK_F23);
            if (!RegisterHotKey(probe, 99, mod | MOD_NOREPEAT, VK_F23))
                ok = false;
            else
                UnregisterHotKey(probe, 99);
            UnregisterHotKey(dh, HK_PIN_THROUGH);
            D.hwnd = saved_hw;
            D.aside = saved_aside;
            D.hk_disabled = saved_dis;
            D.hk[HK_PIN_THROUGH] = saved_hk;
        } else {
            ok = false;
        }
        if (dh) DestroyWindow(dh);
        if (probe) DestroyWindow(probe);
    } else {
        pin_unthrough_all();
    }
    ex = GetWindowLongW(h, GWL_EXSTYLE);
    if (ok && (pin_any_through() || (ex & (WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE)) != 0 ||
               SendMessageW(h, WM_NCHITTEST, 0, MAKELPARAM(200, 180)) != HTCLIENT))
        ok = false;

    /* Translucent pin preserves WS_EX_LAYERED and its 90% alpha after click-through unlock. */
    SendMessageW(h, WM_MOUSEWHEEL, MAKEWPARAM(MK_CONTROL, -WHEEL_DELTA), MAKELPARAM(200, 180));
    ks[VK_CONTROL] = 0x80;
    SetKeyboardState(ks);
    SendMessageW(h, WM_KEYDOWN, 'T', 0);
    ks[VK_CONTROL] = 0;
    SetKeyboardState(ks);
    pin_unthrough_all();
    ex = GetWindowLongW(h, GWL_EXSTYLE);
    if (ok && (!(ex & WS_EX_LAYERED) || (ex & (WS_EX_TRANSPARENT | WS_EX_NOACTIVATE)) != 0 ||
               !GetLayeredWindowAttributes(h, NULL, &alpha, &flags) || !(flags & LWA_ALPHA) ||
               alpha != 90 * 255 / 100))
        ok = false;

    DestroyWindow(h);
    return ok;
}

static void check_translation_card(void)
{
    RECT at = {120, 100, 320, 240}, small = {0}, large = {0};
    tr_card_place(NULL, at);
    HWND card = FindWindowW(TR_CARD_CLASS, NULL);
    HWND edit = FindWindowExW(card, NULL, L"EDIT", NULL);
    UpdateWindow(card);
    GetClientRect(card, &small);
    tray_check(card && edit && IsWindowVisible(card) && !IsWindowVisible(edit) && small.right > 0 &&
               small.right == small.bottom && tr_card_busy(), "Translation must start as a visible square button");
    LPARAM center = MAKELPARAM(small.right / 2, small.bottom / 2);
    SendMessageW(card, WM_LBUTTONDOWN, MK_LBUTTON, center);
    SendMessageW(card, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(small.right + 30, small.bottom));
    SendMessageW(card, WM_LBUTTONUP, 0, center);
    tray_check(!IsWindowVisible(edit), "Dragging the translation button must not expand the panel");
    tr_card_status(L"Fixture", L"Test details");
    UpdateWindow(card);
    tray_check(!IsWindowVisible(edit), "Async status updates must preserve the collapsed state");
    SendMessageW(card, WM_LBUTTONDOWN, MK_LBUTTON, center);
    SendMessageW(card, WM_LBUTTONUP, 0, center);
    UpdateWindow(card);
    GetClientRect(card, &large);
    tray_check(IsWindowVisible(edit) && large.right > small.right && GetWindowTextLengthW(edit) == 12,
               "Expanding must reveal the existing translation details");
    LPARAM fold = MAKELPARAM(large.right - MulDiv(53, small.right, 36), MulDiv(26, small.bottom, 36));
    SendMessageW(card, WM_LBUTTONDOWN, MK_LBUTTON, fold);
    SendMessageW(card, WM_LBUTTONUP, 0, fold);
    GetClientRect(card, &large);
    tray_check(EqualRect(&small, &large) && !IsWindowVisible(edit) && tr_card_busy(),
               "Folding must restore the button without closing the card");
    tr_card_hide();
    tray_check(!IsWindowVisible(card) && !tr_card_busy(), "Closing a folded card must end the session");
}

/* The private desktop keeps the real pin and translation card off the user's desktop. */
static DWORD WINAPI check_pin_zoom(void *arg)
{
    if (!SetThreadDesktop((HDESK)arg) || !pin_init(GetModuleHandleW(NULL), NULL)) return 1;
    pin_set_live_text(false);
    Img img;
    if (!img_create(&img, 307, 251)) return 2;
    for (int i = 0; i < img.w * img.h; i++) img.px[i] = 0xFFFFFFFFu;
    int id = pin_add_id(&img, 160, 140, false, NULL);
    if (!id) return 3;
    HWND h = FindWindowW(L"Mica.pin", NULL);
    bool ok = h && GetWindowThreadProcessId(h, NULL) == GetCurrentThreadId();
    BOOL animate = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animate, 0);
    const LPARAM point = MAKELPARAM(310, 260);
    if (ok) {
        SendMessageW(h, WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA), point);
        RECT first;
        GetClientRect(h, &first);
        ok = (animate ? first.right > 307 && first.right < 338 : first.right == 338) &&
             (GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_LAYERED) && !GetUpdateRect(h, NULL, FALSE);
        for (int i = 1; i < 6; i++) SendMessageW(h, WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA), point);
        ok = ok && zoom_settled(h, 544);
        SendMessageW(h, WM_MOUSEWHEEL, MAKEWPARAM(0, -6 * WHEEL_DELTA), point);
        ok = ok && zoom_settled(h, 307);
        for (int i = 0; i < 4; i++) SendMessageW(h, WM_MOUSEWHEEL, MAKEWPARAM(0, 30), point);
        ok = ok && zoom_settled(h, 338);
        SendMessageW(h, WM_MOUSEWHEEL, MAKEWPARAM(0, -WHEEL_DELTA), point);
        ok = ok && zoom_settled(h, 307);
    }
    DWORD result = ok ? 0 : 4;
    if (ok && !check_zoom_layer(h)) result = 7;
    uint8_t saved_ocr = ocr_there;
    ocr_there = 0;
    pin_set_live_text(true);
    if (!result && !check_pin_double_click(h, id)) result = 5;
    for (int enabled = 1; !result && enabled >= 0; enabled--) {
        pin_set_live_text(enabled != 0);
        if (!img_create(&img, 160, 100) || !pin_add(&img, 160, 140, false)) {
            result = 3;
            break;
        }
        h = FindWindowW(L"Mica.pin", NULL);
        if (!h || GetWindowThreadProcessId(h, NULL) != GetCurrentThreadId()) {
            result = 3;
            break;
        }
        SendMessageW(h, WM_LBUTTONDBLCLK, MK_LBUTTON, MAKELPARAM(70, 70));
        if (IsWindow(h)) result = 6;
    }
    if (!result && !check_pin_xform_and_through()) result = 8;
    pin_close_all();
    if (!result) check_pin_edit();
    if (!result) check_history();
    ocr_there = saved_ocr;
    check_translation_card();
    return result;
}

static void check_pin_resize(void)
{
    WCHAR name[64];
    wsprintfW(name, L"MicaPinCheck-%lu", GetCurrentProcessId());
    HDESK desk = CreateDesktopW(name, NULL, NULL, 0, GENERIC_ALL, NULL);
    HANDLE thread = desk ? CreateThread(NULL, 0, check_pin_zoom, desk, 0, NULL) : NULL;
    DWORD code = 1;
    if (thread) {
        WaitForSingleObject(thread, INFINITE);
        GetExitCodeThread(thread, &code);
        CloseHandle(thread);
    }
    if (desk) CloseDesktop(desk);
    tray_check(code == 0, code == 5 ? "Double click must select words and close on blank space" :
                          code == 6 ? "Double click must close a pin without OCR or with selection disabled" :
                          code == 7 ? "Pin zoom must drop stale window regions, restore the opacity and release its bitmap layer" :
                          code == 8 ? "Pin rotation, stale OCR rejection, or click-through style/unlock failed" :
                          "Wheel zoom must interpolate, preserve the cursor anchor and reach the requested size");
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
    check_auto_update(fixture_recorder);
    D.hk[HK_CAPTURE].vk = VK_F1;
    lstrcpyW(D.hk[HK_CAPTURE].text, L"F1");
    D.hk[HK_DELAY].mod = MOD_ALT;
    D.hk[HK_DELAY].vk = VK_F1;
    lstrcpyW(D.hk[HK_DELAY].text, L"Alt+F1");
    D.hk[HK_PIN_THROUGH].mod = MOD_CONTROL | MOD_ALT;
    D.hk[HK_PIN_THROUGH].vk = VK_F3;
    D.hk[HK_PIN_THROUGH].ok = true;
    lstrcpyW(D.hk[HK_PIN_THROUGH].text, L"Ctrl+Alt+F3");
    D.cfg.capture_delay = 3;
    for (int pins = 0; pins < 3; pins++) {
        fixture_pins = pins != 0;
        fixture_visible = pins == 1;
        fixture_through = pins == 2;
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
            tray_check((GetMenuState(menu, TM_UNTHROUGH_PINS, MF_BYCOMMAND) != (UINT)-1) == fixture_through,
                       "Click-through unlock entry must appear only when a pin is click-through");
            tray_check((GetMenuState(menu, TM_DISABLE_HK, MF_BYCOMMAND) & MF_CHECKED) == (D.hk_disabled ? MF_CHECKED : 0),
                       "Disable-hotkeys checkmark is incorrect");
            DestroyMenu(menu);
        }
    }
    fixture_through = false;
    D.hk_disabled = false;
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
    check_phase3_quick_mark(fixture_recorder);
    check_marker_modes(fixture_recorder);
    check_overlay_live_text(fixture_recorder);
    check_overlay_and_pin_qr(fixture_recorder);
    DestroyWindow(fixture_recorder);
    fixture_recorder = NULL;
    tray_check(tray_rec_state(NULL) == REC_IDLE, "Missing recorder must be idle");
    check_record_controls();
    check_phase2_overlay();
    check_scheme_a_reedit();
    check_handles_and_chrome();
    check_pin_resize();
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
        fixture_through = false;
        tray_check(!tray_wanted(&tc), "Tray icon must be hidden in single-capture mode");
        fixture_through = true;
        tray_check(tray_wanted(&tc), "Single-capture mode must summon safety-net tray icon while click-through is active");
        D.once = false;
        tc.tray = false;
        D.hk_disabled = false;
        D.hk[HK_PIN_THROUGH].vk = VK_F3;
        D.hk[HK_PIN_THROUGH].ok = true;
        tray_check(!tray_wanted(&tc), "No-tray mode with live unlock hotkey should stay trayless");
        D.hk[HK_PIN_THROUGH].ok = false;
        tray_check(tray_wanted(&tc), "No-tray mode with conflicted unlock hotkey must summon safety-net tray");
        D.hk[HK_PIN_THROUGH].ok = true;
        D.hk_disabled = true;
        tray_check(tray_wanted(&tc), "No-tray mode with disabled hotkeys must summon safety-net tray");
        D.hk_disabled = false;
        D.hk[HK_PIN_THROUGH].vk = 0;
        tray_check(tray_wanted(&tc), "No-tray mode with cleared unlock hotkey must summon safety-net tray");
        fixture_through = false;
        D.once = saved_once;
    }
    char result[96]; DWORD n;
    int length = wsprintfA(result, "%d checks, %d failures\r\n", checks, failures);
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), result, length, &n, NULL);
    return failures ? 1 : 0;
}
