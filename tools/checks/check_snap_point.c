/* Exercise the actual candidate and wheel-selection code. check_snap_tree.c has the search
 * through UI Automation. No desktop input, clipboard or running application is changed. */
#include "overlay/snap.c"

uint8_t O[OV_BYTES]; /* real overlay layout, without opening a capture window */

static Session session;
static int checks, failures;

extern void check_snap_tree(HINSTANCE inst);
extern void check_snap_controls(HINSTANCE inst);

void check(bool ok, const char *message)
{
    ++checks;
    if (!ok) {
        char text[256];
        DWORD n;
        int len = wsprintfA(text, "FAIL: %s\r\n", message);
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), text, len, &n, NULL);
        ++failures;
    }
}

static void reset(HWND overlay)
{
    if (session.tree)
        snap_tree_stop(session.tree);
    memset(&session, 0, sizeof session);
    session.tree = snap_tree_start(overlay);
    check(session.tree != NULL, "start the search thread");
}

static void remember(RECT r, bool container)
{
    session.cached[session.ncached++] = (SnapBox){.rc = r, .container = container};
}

static void overlay_chain(void)
{
    const POINT point = {-1700, 300};
    const RECT leaf = {-1710, 290, -1690, 310}, parent = {-1720, 280, -1680, 320}, side = {-1705, 200, -1600, 400};
    const RECT window = {-1920, 100, -900, 1000}, monitor = {-1920, 0, 0, 1080};
    RECT candidates[SNAP_INPUTS], chain[MAX_CHAIN];
    int n = 0;
    add_rect(candidates, &n, &window, &window, point);
    add_rect(candidates, &n, &parent, &window, point);
    add_rect(candidates, &n, &leaf, &window, point);
    add_rect(candidates, &n, &leaf, &window, point);
    add_rect(candidates, &n, &side, &window, point);
    check(n == 4, "repeated candidates are dropped");
    int count = merge_rects(chain, candidates, n, window, window, monitor, point);
    check(count == 4 && rect_eq(&chain[0], &leaf) && rect_eq(&chain[1], &parent) && rect_eq(&chain[2], &window) &&
              rect_eq(&chain[3], &monitor),
          "wheel chain orders leaf, ancestors, window and negative-origin monitor");
    session.manual = session.have_leaf = true;
    session.leaf = chain[0];
    session.selected = chain[1];
    check(session_level(&session, chain, count, 3) == 1,
          "new UIA results preserve the user's wheel-selected ancestor");
}

static void overlay_coordinates(void)
{
    const RECT leaf = {-1710, 290, -1690, 310}, parent = {-1720, 280, -1680, 320};
    memset(O, 0, sizeof O);
    reset(NULL);
    Shot *shot = (Shot *)(O + OV_SHOT);
    shot->vx = -1920;
    shot->vw = 3840;
    shot->vh = 1080;
    shot->ntile = 2;
    shot->tile[0].rc = (RECT){0, 0, 1920, 1080};
    shot->tile[1].rc = (RECT){1920, 0, 3840, 1080};
    shot->tile[0].scale = 2.f;
    shot->tile[1].scale = 1.25f;
    remember(session.leaf = leaf, false);
    remember(session.selected = parent, false);
    session.manual = session.have_leaf = true;
    snap_session = &session;
    STATE(int, OV_PHASE) = PH_SELECT;
    STATE(POINT, OV_CUR) = (POINT){220, 300};
    snap_update();
    RECT expected = moved(parent, 1920, 0);
    check(STATE(int, OV_LEVEL) == 1 && rect_eq(&STATE(RECT, OV_HL), &expected),
          "real overlay update preserves wheel selection and translates negative monitor coordinates");
    check(STATE(RECT, OV_HL).left == 200,
          "UIA physical pixels are not rescaled by the monitor's DPI");

    STATE(bool, OV_LDOWN) = true;
    STATE(POINT, OV_CUR) = (POINT){2100, 300};
    snap_update();
    check(rect_eq(&STATE(RECT, OV_HL), &expected), "dragging keeps its selection while UIA results arrive");
    STATE(bool, OV_LDOWN) = false;
    snap_update();
    check(rect_eq(&STATE(RECT, OV_HL), &shot->tile[1].rc) && STATE(int, OV_NCHAIN) == 1,
          "moving to another monitor falls back to that monitor without stale cached controls");
    snap_session = NULL;
}

/* Two neighbouring dark panes and a nested, outlined card. Vary alpha and
 * use a padded pitch so neither can accidentally become a screen boundary. */
enum { WIDTH = 800, HEIGHT = 480, STRIDE = WIDTH + 7 };
static uint32_t frame[HEIGHT][STRIDE];

static void paint_panel(RECT r, uint32_t rgb, int corner)
{
    for (int y = r.top; y < r.bottom; ++y) {
        int skip = MAXI(0, corner - MINI(y - r.top, r.bottom - 1 - y));
        for (int x = r.left + skip; x < r.right - skip; ++x)
            frame[y][x] = rgb | ((uint32_t)(x + y) << 24);
    }
}

static const PanelList *wait_panels(int index)
{
    DWORD start = GetTickCount();
    const PanelList *list = NULL;
    while (session.panels && !(list = snap_panels_get(session.panels, index)) && GetTickCount() - start < 3000)
        Sleep(1);
    return list;
}

static void panel_cancel(Shot *shot, HWND hwnd)
{
    /* Revoke access immediately, as DXGI may on Unmap. */
    shot->ntile = 1;
    Tile *tile = &shot->tile[0];
    tile->rc = (RECT){0, 0, 3840, 2160};
    tile->pitch = 3840 * 4;
    for (int i = 0; i < 8; i++) {
        void *pixels = VirtualAlloc(NULL, 2160 * tile->pitch, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        tile->bits = pixels;
        SnapPanels *panels = snap_panels_start(shot, (POINT){200, 100}, hwnd);
        check(panels && pixels, "create cancellable panel scan");
        if (i % 2)
            Sleep(1);
        if (panels)
            snap_panels_stop(panels);
        if (pixels)
            VirtualFree(pixels, 0, MEM_RELEASE);
    }
}

static void panel_selection(HINSTANCE inst)
{
    memset(O, 0, sizeof O);
    Shot *shot = (Shot *)(O + OV_SHOT);
    shot->vx = -1400;
    shot->vy = -200;
    shot->vw = 2000;
    shot->vh = 600;
    shot->ntile = 2;
    shot->tile[0].rc = (RECT){0, 0, 900, 600}; /* no mapped pixels */
    shot->tile[0].scale = 1.25f;
    Tile *tile = &shot->tile[1];
    tile->rc = (RECT){900, 70, 900 + WIDTH, 70 + HEIGHT};
    tile->scale = 2.f;
    tile->pitch = sizeof frame[0];
    tile->bits = (const uint8_t *)frame;
    RECT left = {40, 40, 270, 420}, right = {282, 40, 760, 420}, card = {340, 110, 700, 350};
    paint_panel((RECT){0, 0, WIDTH, HEIGHT}, 0x242424, 0);
    uint32_t random = 1;
    for (int y = 0; y < HEIGHT; ++y)
        for (int x = 0; x < 30; ++x)
            frame[y][x] = random = random * 1664525u + 1013904223u;
    paint_panel(left, 0x212121, 12);
    paint_panel(right, 0x212121, 12);
    paint_panel(card, 0x3b3b3b, 8);
    paint_panel(rect_inflate(card, -1), 0x1e1e1e, 7);
    paint_panel((RECT){341, 220, 699, 222}, 0x3b3b3b, 0);
    HWND hwnd = CreateWindowW(L"STATIC", NULL, 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, inst, NULL);
    check(hwnd != NULL, "isolated target for panel checks");
    if (!hwnd)
        return;
    Win target = {hwnd, {-490, -110, 280, 330}};
    STATE(Win *, OV_WIN) = &target;
    STATE(int, OV_NWIN) = 1;
    STATE(int, OV_PHASE) = PH_SELECT;
    STATE(uint8_t, OV_DETECT) = DETECT_ELEMENTS;
    STATE(POINT, OV_CUR) = (POINT){1300, 240};
    STATE(HWND, OV_HWND) = hwnd;
    reset(hwnd);
    snap_session = &session;
    STATE(bool, OV_RECORD) = true;
    snap_pixels_ready();
    check(!session.panels, "recording selection skips pixel analysis");
    STATE(bool, OV_RECORD) = false;
    snap_update();
    snap_remember();
    snap_pixels_ready();
    const PanelList *list = wait_panels(1), *empty = wait_panels(0);
    check(empty && !empty->count, "missing pixels leave native detection intact");
    check(list && list->count == 3, "low contrast, rounded panes, one-pixel outline and row divider");
    RECT *chain = (RECT *)(O + OV_CHAIN);
    RECT window = moved(target.rc, -shot->vx, -shot->vy);
    STATE(bool, OV_LDOWN) = true;
    snap_update();
    check(STATE(int, OV_NCHAIN) == 2, "completed panel detection leaves a drag untouched");
    STATE(bool, OV_LDOWN) = false;
    snap_update();
    check(STATE(int, OV_LEVEL) == 2 && rect_eq(&STATE(RECT, OV_HL), &window),
          "late panels preserve the manually chosen window");
    session.manual = false;
    snap_update();
    RECT outer = moved(right, 900, 70), inner = moved(card, 900, 70);
    check(STATE(int, OV_NCHAIN) == 4 && rect_eq(&chain[0], &inner) && rect_eq(&chain[1], &outer) &&
          rect_eq(&chain[2], &window) && rect_eq(&chain[3], &tile->rc),
          "card, pane, window and monitor are in physical pixels in wheel order");
    remember((RECT){-120, 20, -70, 60}, false);
    snap_update();
    check(STATE(int, OV_NCHAIN) == 5 && rect_eq(&chain[1], &inner),
          "native leaf remains selectable inside a custom card");
    STATE(POINT, OV_CUR) = (POINT){1080, 240};
    snap_update();
    RECT sibling = moved(left, 900, 70);
    check(rect_eq(&STATE(RECT, OV_HL), &sibling), "adjacent panel does not include the gutter");
    target.rc.left = -440;
    snap_update();
    check(STATE(int, OV_NCHAIN) == 2, "a panel crossing the target window is discarded, never clipped");
    if (session.panels)
        snap_panels_stop(session.panels);

    paint_panel((RECT){0, 0, WIDTH, HEIGHT}, 0xffffff, 0);
    paint_panel(left, 0xf6f6f6, 0);
    paint_panel((RECT){380, 150, 690, 151}, 0x3b3b3b, 0);
    paint_panel((RECT){380, 150, 381, 310}, 0x3b3b3b, 0);
    paint_panel((RECT){689, 150, 690, 310}, 0x3b3b3b, 0);
    session.panels = snap_panels_start(shot, STATE(POINT, OV_CUR), hwnd);
    list = wait_panels(1);
    check(list && list->count == 1 && list->boxes[0].left == -460, "light panel found, open frame rejected");
    if (session.panels)
        snap_panels_stop(session.panels);
    snap_session = NULL;
    panel_cancel(shot, hwnd);
    DestroyWindow(hwnd);
}

/* A toolbar's column over a third of an empty row begins in the middle of a round button as high
 * as itself; a row of the table and the window next to it are not to blame. */
static void container_borders(HINSTANCE inst)
{
    const RECT row = {40, 60, 760, 100}, column = {60, 60, 300, 100}, card = {30, 40, 770, 300};
    memset(O, 0, sizeof O);
    paint_panel((RECT){0, 0, WIDTH, HEIGHT}, 0xf3f4f7, 0);
    paint_panel((RECT){0, 0, WIDTH, 30}, 0x2c5aa4, 0);
    paint_panel(card, 0xfafcff, 0);
    for (int y = 0; y < 40; y++)
        for (int x = 0; x < 40; x++)
            if ((2 * x - 39) * (2 * x - 39) + (2 * y - 39) * (2 * y - 39) <= 1600)
                frame[60 + y][40 + x] = 0x1f6fe0;
    for (int y = 140; y < 300; y += 40)
        paint_panel((RECT){40, y, 760, y + 1}, 0x909399, 0);
    const PanelPixels px = {(const uint8_t *)frame, sizeof frame[0], WIDTH, HEIGHT};
    check(panel_cuts(&px, column, NULL, 0), "a border through a button as high as its container");
    check(panel_cuts(&px, (RECT){60, 50, 300, 120}, NULL, 0), "a border through a button inside its side");
    check(panel_cuts(&px, (RECT){0, 0, 600, 400}, NULL, 0), "a border through the page's header and body");
    check(!panel_cuts(&px, row, NULL, 0) && !panel_cuts(&px, card, NULL, 0), "borders that go around the button");
    check(!panel_cuts(&px, (RECT){200, 120, 400, 290}, NULL, 0), "thin lines across a column of a table");
    check(!panel_cuts(&px, (RECT){0, 0, WIDTH, HEIGHT}, NULL, 0), "the edges of the screen");
    check(!panel_cuts(&px, (RECT){-50, -50, WIDTH + 50, HEIGHT + 50}, NULL, 0), "borders outside the screen");
    const RECT cover = {30, 50, 90, 110};
    check(!panel_cuts(&px, column, &cover, 1), "what covers a window says nothing about its elements");

    HWND hwnd = CreateWindowW(L"STATIC", NULL, 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, inst, NULL);
    Win windows[2] = {{hwnd, {0, 0, WIDTH, HEIGHT}}, {NULL, {0}}};
    Shot *shot = (Shot *)(O + OV_SHOT);
    shot->vw = WIDTH;
    shot->vh = HEIGHT;
    shot->ntile = 1;
    shot->tile[0] = (Tile){.rc = {0, 0, WIDTH, HEIGHT}, .bits = px.bits, .pitch = px.pitch, .scale = 1.f};
    STATE(Win *, OV_WIN) = windows;
    STATE(int, OV_NWIN) = 1;
    STATE(int, OV_PHASE) = PH_SELECT;
    STATE(uint8_t, OV_DETECT) = DETECT_ELEMENTS;
    STATE(POINT, OV_CUR) = (POINT){200, 80};
    reset(hwnd);
    snap_session = &session;
    snap_update(); /* the window is new to the session: what it remembers begins here */
    remember(row, true);
    remember(column, true);
    snap_update();
    check(rect_eq(&STATE(RECT, OV_HL), &column) && session.cached[1].cut == CUT_UNKNOWN,
          "without pixels a container is taken as it is");
    STATE(bool, OV_PIXELS) = true;
    snap_update();
    check(rect_eq(&STATE(RECT, OV_HL), &row), "the row is selected, not the column that cuts its button");
    RECT marked;
    check(snap_query_rect((POINT){200, 80}, (RECT){0, 0, WIDTH, HEIGHT}, &marked) && rect_eq(&marked, &row),
          "the same holds for marking an element");
    session.cached[1] = (SnapBox){.rc = column};
    snap_update();
    check(rect_eq(&STATE(RECT, OV_HL), &column), "a control is never doubted");
    snap_session = NULL;
    snap_tree_stop(session.tree);
    session.tree = NULL;
    DestroyWindow(hwnd);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR command, int show)
{
    (void)prev; (void)command; (void)show;
    check_snap_tree(inst);
    overlay_chain();
    overlay_coordinates();
    panel_selection(inst);
    container_borders(inst);
    check_snap_controls(inst);

    char summary[128];
    DWORD written;
    int len = wsprintfA(summary, "%d checks, %d failures\r\n", checks, failures);
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), summary, len, &written, NULL);
    return failures ? 1 : 0;
}
