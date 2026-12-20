/* Exercise real selection and wheel levels on a synthetic form. The message
 * window belongs to this process, so no external UIA targets are queried. */
#include "overlay/snap.h"
#include "overlay/ov_layout.inc"
#include "capture/shot.h"

extern uint8_t O[OV_BYTES];
extern void check(bool ok, const char *message);
#define STATE(type, offset) (*(type *)(O + (offset)))

enum { WIDTH = 800, HEIGHT = 360, STRIDE = WIDTH * 2 + 5 };
static uint32_t pixels[HEIGHT * 2][STRIDE];
static int scale;

static RECT scaled(RECT r)
{
    return (RECT){r.left * scale, r.top * scale, r.right * scale, r.bottom * scale};
}

static void fill(RECT r, int corner, uint32_t rgb)
{
    r = scaled(r);
    for (int y = r.top; y < r.bottom; y++) {
        int trim = MAXI(0, corner * scale - MINI(y - r.top, r.bottom - 1 - y));
        for (int x = r.left + trim; x < r.right - trim; x++)
            pixels[y][x] = rgb;
    }
}

static void input(RECT r)
{
    fill(r, 5, 0x565656);
    fill(rect_inflate(r, -1), 4, 0x282828);
    fill((RECT){r.left + 10, r.top + 12, r.left + 34, r.top + 18}, 0, 0xb0b0b0);
}

static bool level_is(int index, RECT expected)
{
    RECT *chain = (RECT *)(O + OV_CHAIN);
    expected = scaled(expected);
    return index < STATE(int, OV_NCHAIN) && rect_eq(&chain[index], &expected);
}

static void hover(int x, int y)
{
    STATE(POINT, OV_CUR) = (POINT){x * scale, y * scale};
    snap_update();
}

static void form(HWND hwnd)
{
    RECT panel = {20, 20, 380, 218}, card = {404, 20, 780, 168};
    RECT column = {190, 37, 356, 201}, mode = {562, 41, 698, 73};
    RECT test = {20, 300, 108, 332}, cancel = {572, 300, 660, 332}, create = {668, 300, 756, 332};
    RECT pair = rect_union(cancel, create);
    fill((RECT){0, 0, WIDTH, HEIGHT}, 0, 0x242424);
    fill(panel, 7, 0x212121);
    fill(card, 7, 0x212121);
    for (int y = 86; y <= 152; y += 66)
        fill((RECT){20, y, 380, y + 1}, 0, 0x3a3a3a);
    for (int y = 37; y <= 169; y += 66)
        input((RECT){190, y, 356, y + 32});
    fill((RECT){404, 94, 780, 95}, 0, 0x3a3a3a);
    input(mode);
    RECT first = {560, 115, 652, 147}, second = {660, 115, 752, 147};
    input(first);
    input(second);
    input(test);
    input(cancel);
    fill(create, 4, 0x37a563); /* a solid button without a stroke */
    fill((RECT){692, 312, 732, 320}, 0, 0xffffff);
    /* Two rules with no side walls should never become a control. */
    fill((RECT){398, 228, 558, 229}, 0, 0x565656);
    fill((RECT){398, 260, 558, 261}, 0, 0x565656);

    memset(O, 0, OV_BYTES);
    Shot *shot = (Shot *)(O + OV_SHOT);
    shot->vx = -1100;
    shot->vy = -120;
    shot->vw = WIDTH * scale;
    shot->vh = HEIGHT * scale;
    shot->ntile = 1;
    shot->tile[0].rc = (RECT){0, 0, shot->vw, shot->vh};
    shot->tile[0].bits = (const uint8_t *)pixels;
    shot->tile[0].pitch = sizeof pixels[0];
    shot->tile[0].scale = (float)scale;
    struct { HWND h; RECT rc; } window = {hwnd, shot->tile[0].rc};
    _Static_assert(sizeof window == WIN_BYTES, "capture window layout");
    OffsetRect(&window.rc, shot->vx, shot->vy);
    STATE(HWND, OV_HWND) = hwnd;
    STATE(void *, OV_WIN) = &window;
    STATE(int, OV_NWIN) = 1;
    STATE(int, OV_PHASE) = PH_SELECT;
    STATE(uint8_t, OV_DETECT) = DETECT_ELEMENTS;
    STATE(bool, OV_PIXELS) = scale == 1;
    hover(600, 60);
    snap_begin();
    if (!STATE(bool, OV_PIXELS)) {
        STATE(bool, OV_PIXELS) = true;
        snap_pixels_ready();
    }
    DWORD start = GetTickCount();
    MSG message;
    while (!PeekMessageW(&message, hwnd, WM_APP_SNAP_READY, WM_APP_SNAP_READY, PM_REMOVE) &&
           GetTickCount() - start < 3000)
        Sleep(1);
    hover(600, 60);
    RECT row = scaled((RECT){404, 20, 780, 94});
    row.bottom += scale / 2;
    RECT *chain = (RECT *)(O + OV_CHAIN);
    check(level_is(0, mode) && rect_eq(&chain[1], &row) && level_is(2, card),
          "field, row and parent card in wheel order");
    hover(450, 55);
    check(rect_eq(&STATE(RECT, OV_HL), &row) && level_is(1, card),
          "row label selects the full row before the card");
    hover(710, 125);
    check(level_is(0, second) && level_is(1, rect_union(first, second)) && level_is(2, card),
          "the group replaces the row over adjacent fields without an extra wheel step");
    for (int y = 37; y <= 169; y += 66) {
        RECT field = {190, y, 356, y + 32};
        hover(240, y + 14);
        check(level_is(0, field) && level_is(1, column) && level_is(2, panel),
              "each field selects individually, then its complete aligned column, then the panel");
    }
    hover(596, 315);
    check(level_is(0, cancel) && level_is(1, pair), "adjacent outlined and solid buttons form a pair");
    STATE(RECT, OV_HL) = chain[1];
    snap_remember();
    hover(602, 316);
    check(STATE(int, OV_LEVEL) == 1 && level_is(1, pair), "wheel choice survives motion inside a button");
    hover(710, 316);
    check(STATE(int, OV_LEVEL) == 0 && level_is(0, create) && level_is(1, pair),
          "crossing onto a sibling selects the solid button first");
    hover(664, 314);
    check(level_is(0, pair), "the inter-button gap selects the pair");
    hover(70, 310);
    check(level_is(0, test) && STATE(int, OV_NCHAIN) == 2, "distant button is not joined to the pair");
    hover(490, 245);
    check(STATE(int, OV_NCHAIN) == 1, "horizontal strokes without sides do not form a button");
    snap_end();
}

void check_snap_controls(HINSTANCE inst)
{
    HWND hwnd = CreateWindowW(L"STATIC", NULL, 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, inst, NULL);
    check(hwnd != NULL, "isolated form target");
    if (!hwnd)
        return;
    for (scale = 1; scale <= 2; scale++)
        form(hwnd);
    DestroyWindow(hwnd);
}
