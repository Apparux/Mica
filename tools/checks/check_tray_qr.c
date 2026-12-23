/* Integration checks for overlay QR capsule lifecycle, pin handoff, flip rescan, and dynamic menu. */
#include "core/common.h"
#include "core/lang.h"
#include "capture/shot.h"
#include "shared/qr/qr.h"
#include "overlay/overlay.h"
#include "overlay/ov_internal.h"
#include "pin/pin.h"
#include "pin/pin_internal.h"

enum {
    QRG_EC_L = 0,
    QRG_EC_M = 1,
    QRG_EC_Q = 2,
    QRG_EC_H = 3,
    QRG_MAX_SIZE = 57,
};

typedef struct {
    int version;
    int size;
    uint8_t mod[QRG_MAX_SIZE * QRG_MAX_SIZE];
} QrGenMat;

bool qr_gen_encode_bytes(const uint8_t *data, int len, int ecl, int min_ver, int mask,
                         bool emit_utf8_eci, QrGenMat *out);
void qr_gen_fill_bgra(uint32_t *px, int w, int h, uint32_t color);
void qr_gen_blit_mat(const QrGenMat *m, int mod_px, int quiet_px, bool invert,
                     uint32_t *dst, int dst_w, int dst_h, int ox, int oy);
void qr_gen_flip_h(uint32_t *px, int w, int h);
int bc_gen_c128_b(const char *s, bool corrupt_chk, uint8_t *mods, int cap);
int bc_gen_ean13(const char *d13, bool corrupt_chk, uint8_t *mods, int cap);
void bc_gen_blit(const uint8_t *mods, int nmods, int mod_px, int quiet_px, int bar_h,
                 bool invert, uint32_t *dst, int dst_w, int dst_h, int ox, int oy);

extern void tray_check(bool ok, const char *message);
extern void set_tool(int tool);
extern uint8_t ocr_panel_on;

static bool wait_qr_msg(HWND h, WPARAM want_wp, int timeout_ms)
{
    double deadline = now_ms() + (double)timeout_ms;
    for (;;) {
        MSG msg;
        while (PeekMessageW(&msg, h, WM_APP_QR_READY, WM_APP_QR_READY, PM_REMOVE)) {
            if (msg.wParam == QR_DRAIN_OV)
                ov_qr_drain();
            else if (msg.wParam == QR_DRAIN_PIN)
                pin_qr_drain();
            else if (msg.wParam == QR_DRAIN_OV_LAYOUT)
                ov_qr_layout_flush();
            if (msg.wParam == want_wp)
                return true;
        }
        double left = deadline - now_ms();
        if (left <= 0.0)
            return false;
        DWORD wait = (DWORD)(left > 50.0 ? 50.0 : left);
        MsgWaitForMultipleObjects(0, NULL, FALSE, wait, QS_POSTMESSAGE);
    }
}

static bool make_qr_img(Img *im, int w, int h, const char *text, int ox, int oy, int mod_px)
{
    QrGenMat mat;
    if (!qr_gen_encode_bytes((const uint8_t *)text, lstrlenA(text), QRG_EC_M, 1, 2, false, &mat))
        return false;
    if (!img_create(im, w, h))
        return false;
    qr_gen_fill_bgra(im->px, w, h, 0x00FFFFFFu);
    qr_gen_blit_mat(&mat, mod_px, mod_px * 4, false, im->px, w, h, ox, oy);
    return true;
}

static void check_overlay_qr(HWND fixture_hwnd)
{
    uint8_t saved_o[OV_BYTES];
    memcpy(saved_o, O, sizeof saved_o);
    uint8_t saved_panel = ocr_panel_on;

    Img shot_img = {0};
    if (!make_qr_img(&shot_img, 280, 280, "https://example.com/mica?a=1&b=2", 24, 24, 5)) {
        tray_check(false, "Failed to synthesize QR shot for overlay QR check");
        return;
    }

    Shot sh = {0};
    sh.vw = 280;
    sh.vh = 280;
    sh.ntile = 1;
    sh.tile[0].rc = (RECT){0, 0, 280, 280};
    sh.tile[0].bits = (const uint8_t *)shot_img.px;
    sh.tile[0].pitch = 280 * 4;
    sh.tile[0].scale = 1.f;

    memset(O, 0, sizeof saved_o);
    RECT sel = {10, 10, 210, 210};
    RECT tb = {10, 218, 220, 250};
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
    memcpy(O + OV_VIS + VIS_TB, &tb, sizeof tb);
    O[OV_ACTIVE] = 1;
    O[OV_PIXELS] = 1;
    ocr_panel_on = 0;

    ov_qr_reset();
    ov_qr_set_enabled(false);
    ov_qr_on_timer();
    tray_check(ov_qr_item_count() == 0 && !ov_qr_visible(),
               "Disabled qr_detect must not scan or show overlay QR bar");

    ov_qr_set_enabled(true);
    ov_qr_on_timer();
    tray_check(wait_qr_msg(fixture_hwnd, QR_DRAIN_OV, 3000) &&
               ov_qr_item_count() == 1 && ov_qr_visible(),
               "Overlay QR scan must decode QR and show action capsule");

    set_tool(T_RECT);
    tray_check(!ov_qr_visible(), "Selecting an annotation tool must hide overlay QR capsule");

    set_tool(T_RECT);
    tray_check(ov_get_int(OV_TOOL) == T_NONE &&
               wait_qr_msg(fixture_hwnd, QR_DRAIN_OV_LAYOUT, 1000) && ov_qr_visible(),
               "Returning to T_NONE with unchanged O.sel must restore QR capsule via layout flush");

    ov_qr_hide();
    tray_check(!ov_qr_visible(), "ov_qr_hide must hide capsule before modal dialogs");
    ov_qr_on_state_change();
    tray_check(wait_qr_msg(fixture_hwnd, QR_DRAIN_OV_LAYOUT, 1000) && ov_qr_visible(),
               "ov_qr_on_state_change must restore cached QR capsule when eligible");

    ov_put_int(OV_NANN, 0);
    bool saved_pin_qr = g_pin.qr_enabled;
    g_pin.qr_enabled = true;
    pin_qr_seed_clear();
    ov_qr_handoff_pin();
    tray_check(g_pin.seed_qr_valid && g_pin.seed_qr.count == 1 &&
               g_pin.seed_qr_w == 200 && g_pin.seed_qr_h == 200,
               "ov_qr_handoff_pin must transfer decoded QR seed for unannotated selection");

    RECT blank = {215, 215, 275, 275};
    memcpy(O + OV_SEL, &blank, sizeof blank);
    ov_qr_on_sel_changed();
    tray_check(!ov_qr_visible() && ov_qr_item_count() == 0,
               "Changing O.sel must hide QR capsule and invalidate cached result");

    ov_qr_reset();
    pin_qr_seed_clear();
    g_pin.qr_enabled = saved_pin_qr;
    img_destroy(&shot_img);
    ocr_panel_on = saved_panel;
    memcpy(O, saved_o, sizeof saved_o);
}

static void check_pin_qr(HWND fixture_hwnd)
{
    PinState saved_pin = g_pin;
    g_pin.daemon = fixture_hwnd;
    g_pin.list = NULL;
    g_pin.qr_enabled = true;
    pin_qr_seed_clear();

    /* 1. Seed handoff adopts QR without starting a duplicate background job. */
    Img qr_img = {0};
    if (!make_qr_img(&qr_img, 200, 200, "https://example.com/a?x=1&y=2", 16, 16, 5)) {
        tray_check(false, "Failed to build QR image for pin check");
        g_pin = saved_pin;
        return;
    }
    QrResult seed = {0};
    tray_check(qr_scan_bgra(qr_img.px, qr_img.w, qr_img.w, qr_img.h, NULL, QR_MAX_ITEMS, &seed) &&
               seed.count == 1,
               "Pre-scan for pin QR seed check must decode 1 item");
    pin_seed_next_qr(&seed, true, qr_img.w, qr_img.h);

    Pin p1 = {0};
    p1.id = 9001;
    p1.hwnd = fixture_hwnd;
    p1.img = qr_img;
    g_pin.list = &p1;
    pin_qr_init(&p1, true);
    tray_check(p1.qr_scanned && p1.qr.count == 1 && !p1.qr_job && !g_pin.seed_qr_valid,
               "pin_qr_init must adopt matching handoff seed without rescanning");

    /* 2. 90 deg rotation preserves decoded QR; no rescan triggered. */
    uint32_t gen_before = p1.qr_gen;
    pin_qr_on_transform(&p1, false);
    tray_check(p1.qr_gen == gen_before && p1.qr_scanned && p1.qr.count == 1 && !p1.qr_job,
               "90 deg pin rotation must keep existing QR result");

    /* 3. Dynamic menu: 1 safe URL -> Copy + Open; 0 QR -> no entries. */
    HMENU m1 = CreatePopupMenu();
    pin_qr_menu_append(&p1, m1, 100);
    tray_check(m1 && GetMenuItemCount(m1) == 2 &&
               GetMenuState(m1, 100, MF_BYCOMMAND) != (UINT)-1 &&
               GetMenuState(m1, 101, MF_BYCOMMAND) != (UINT)-1,
               "Pin menu with 1 safe URL QR must append Copy and Open items");
    if (m1)
        DestroyMenu(m1);

    /* 4. Mirrored QR: initial scan finds 0; horizontal flip rescans and finds 1. */
    Pin p2 = {0};
    p2.id = 9002;
    p2.hwnd = fixture_hwnd;
    if (make_qr_img(&p2.img, 200, 200, "javascript:alert(1)", 16, 16, 5)) {
        qr_gen_flip_h(p2.img.px, p2.img.w, p2.img.h);
        p2.next = &p1;
        g_pin.list = &p2;
        pin_qr_init(&p2, false);
        tray_check(wait_qr_msg(fixture_hwnd, QR_DRAIN_PIN, 3000) && p2.qr_scanned && p2.qr.count == 0,
                   "Mirrored QR pin must initially decode 0 items");

        pin_img_flip_h(&p2.img);
        pin_qr_on_transform(&p2, true);
        tray_check(wait_qr_msg(fixture_hwnd, QR_DRAIN_PIN, 3000) &&
                   p2.qr_scanned && p2.qr.count == 1 && p2.qr.items[0].kind == QR_KIND_TEXT,
                   "Horizontal flip on mirrored QR pin must trigger rescan and classify javascript: as text");

        HMENU m2 = CreatePopupMenu();
        pin_qr_menu_append(&p2, m2, 100);
        tray_check(m2 && GetMenuItemCount(m2) == 1 &&
                   GetMenuState(m2, 100, MF_BYCOMMAND) != (UINT)-1 &&
                   GetMenuState(m2, 101, MF_BYCOMMAND) == (UINT)-1,
                   "Non-URL / unsafe scheme QR pin menu must append Copy only, never Open");
        if (m2)
            DestroyMenu(m2);
    } else {
        tray_check(false, "Failed to build mirrored QR image for pin check");
    }

    /* 5. Multi-QR (2 items: 1 URL with '&' + 1 plain text) creates compact submenu with escaped '&'. */
    Pin p3 = {0};
    p3.id = 9003;
    p3.hwnd = fixture_hwnd;
    QrGenMat ma, mb;
    if (qr_gen_encode_bytes((const uint8_t *)"https://example.com/?a=1&b=2", 28, QRG_EC_M, 1, 2, false, &ma) &&
        qr_gen_encode_bytes((const uint8_t *)"Mica-Text-QR", 12, QRG_EC_M, 1, 2, false, &mb) &&
        img_create(&p3.img, 420, 200)) {
        qr_gen_fill_bgra(p3.img.px, 420, 200, 0x00FFFFFFu);
        qr_gen_blit_mat(&ma, 4, 16, false, p3.img.px, 420, 200, 16, 20);
        qr_gen_blit_mat(&mb, 4, 16, false, p3.img.px, 420, 200, 230, 20);
        p3.next = &p2;
        g_pin.list = &p3;
        pin_qr_init(&p3, false);
        tray_check(wait_qr_msg(fixture_hwnd, QR_DRAIN_PIN, 3000) && p3.qr_scanned && p3.qr.count == 2,
                   "Dual-QR pin must decode both QR codes");
        HMENU m3 = CreatePopupMenu();
        pin_qr_menu_append(&p3, m3, 100);
        HMENU sub = m3 ? GetSubMenu(m3, 0) : NULL;
        WCHAR cap[160] = L"";
        if (sub)
            GetMenuStringW(sub, 0, cap, COUNTOF(cap), MF_BYPOSITION);
        tray_check(m3 && GetMenuItemCount(m3) == 1 && sub && GetMenuItemCount(sub) == 4 &&
                   wcsstr(cap, L"&&") != NULL,
                   "Multi-QR pin menu must build 1 submenu with escaped '&&' and per-item actions");
        if (m3)
            DestroyMenu(m3);
    } else {
        tray_check(false, "Failed to build dual-QR image for pin check");
    }

    pin_qr_free(&p3);
    pin_qr_free(&p2);
    pin_qr_free(&p1);
    img_destroy(&p3.img);
    img_destroy(&p2.img);
    img_destroy(&p1.img);

    /* 6. Single 1D barcode with bare web URL (www.ecjson.com) -> PM_BAR_COPY + PM_BAR_OPEN, raw payload preserved. */
    uint8_t mods[1024];
    int nm = bc_gen_c128_b("www.ecjson.com", false, mods, COUNTOF(mods));
    Pin p4 = {0};
    p4.id = 9004;
    p4.hwnd = fixture_hwnd;
    if (nm > 0 && img_create(&p4.img, nm * 2 + 40, 120)) {
        qr_gen_fill_bgra(p4.img.px, p4.img.w, p4.img.h, 0x00FFFFFFu);
        bc_gen_blit(mods, nm, 2, 20, 80, false, p4.img.px, p4.img.w, p4.img.h, 0, 0);
        g_pin.list = &p4;
        pin_qr_init(&p4, false);
        WCHAR open_url[128] = L"";
        tray_check(wait_qr_msg(fixture_hwnd, QR_DRAIN_PIN, 3000) && p4.qr_scanned && p4.qr.count == 1 &&
                   p4.qr.items[0].is_barcode && p4.qr.items[0].kind == QR_KIND_URL &&
                   !lstrcmpW(p4.qr.items[0].payload, L"www.ecjson.com") &&
                   qr_format_open_url(p4.qr.items[0].payload, open_url, COUNTOF(open_url)) &&
                   !lstrcmpW(open_url, L"https://www.ecjson.com"),
                   "Barcode pin decodes bare URL preserving raw payload and formatting https:// open URL");
        HMENU m4 = CreatePopupMenu();
        pin_qr_menu_append(&p4, m4, 100);
        WCHAR c0[96] = L"", c1[96] = L"";
        if (m4) {
            GetMenuStringW(m4, 0, c0, COUNTOF(c0), MF_BYPOSITION);
            GetMenuStringW(m4, 1, c1, COUNTOF(c1), MF_BYPOSITION);
        }
        tray_check(m4 && GetMenuItemCount(m4) == 2 &&
                   !lstrcmpW(c0, T(PM_BAR_COPY)) && !lstrcmpW(c1, T(PM_BAR_OPEN)),
                   "Single bare-URL barcode pin menu uses PM_BAR_COPY and PM_BAR_OPEN");
        if (m4)
            DestroyMenu(m4);
    } else {
        tray_check(false, "Failed to build barcode image for pin check");
    }

    /* 7. Mixed QR + Barcode pin -> submenu uses PM_CODE_MENU title and per-type labels. */
    Pin p5 = {0};
    p5.id = 9005;
    p5.hwnd = fixture_hwnd;
    QrGenMat mq = {0};
    int ne = bc_gen_ean13("6901234567892", false, mods, COUNTOF(mods));
    if (ne > 0 && qr_gen_encode_bytes((const uint8_t *)"www.baidu.com", 13, QRG_EC_M, 1, 2, false, &mq) &&
        img_create(&p5.img, 520, 220)) {
        qr_gen_fill_bgra(p5.img.px, 520, 220, 0x00FFFFFFu);
        qr_gen_blit_mat(&mq, 4, 16, false, p5.img.px, 520, 220, 16, 40);
        bc_gen_blit(mods, ne, 2, 16, 90, false, p5.img.px, 520, 220, 200, 40);
        p5.next = &p4;
        g_pin.list = &p5;
        pin_qr_init(&p5, false);
        tray_check(wait_qr_msg(fixture_hwnd, QR_DRAIN_PIN, 3000) && p5.qr_scanned && p5.qr.count == 2 &&
                   (p5.qr.items[0].is_barcode != p5.qr.items[1].is_barcode),
                   "Mixed QR + barcode pin decodes both items");
        HMENU m5 = CreatePopupMenu();
        pin_qr_menu_append(&p5, m5, 100);
        WCHAR title[64] = L"", want[64] = L"";
        wsprintfW(want, T(PM_CODE_MENU), 2);
        if (m5)
            GetMenuStringW(m5, 0, title, COUNTOF(title), MF_BYPOSITION);
        tray_check(m5 && GetMenuItemCount(m5) == 1 && GetSubMenu(m5, 0) != NULL &&
                   !lstrcmpW(title, want),
                   "Mixed QR + barcode pin menu uses PM_CODE_MENU submenu title");
        if (m5)
            DestroyMenu(m5);
    } else {
        tray_check(false, "Failed to build mixed QR+barcode image for pin check");
    }

    pin_qr_free(&p5);
    pin_qr_free(&p4);
    img_destroy(&p5.img);
    img_destroy(&p4.img);
    pin_qr_shutdown();
    g_pin = saved_pin;
}

void check_overlay_and_pin_qr(HWND fixture_hwnd)
{
    check_overlay_qr(fixture_hwnd);
    check_pin_qr(fixture_hwnd);
}
