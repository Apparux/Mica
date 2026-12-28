/* A long screenshot that scrolls by itself, for real: a window on the desktop, Mica's own bar and
 * frame around it, the screen read as always. The mouse is left alone, no hotkey is registered and
 * nothing is copied: the picture is compared with the page instead.
 *
 * With a window title as argument it does the same to that window: a look at how a program
 * answers; the picture goes to build/scroll-auto-check/app.bmp. */
#include "core/common.h"
#include <stdio.h>
#include <stdlib.h>

static BOOL no_hotkey(HWND w, int id, UINT mod, UINT vk) { (void)w, (void)id, (void)mod, (void)vk; return TRUE; }
#define RegisterHotKey no_hotkey
#include "scroll/scroll_ui.c"
#undef RegisterHotKey
#include "scroll/scroll_render.c"
/* A mouse of its own, for windows that only take the real wheel. Without one: the user's, to look at. */
static bool s_has_mouse, s_ctrl;
static POINT s_mouse;
static UINT mouse_input(UINT n, INPUT *in, int size);
static BOOL mouse_at(POINT *p) { *p = s_mouse; return s_has_mouse; }
static SHORT key_state(int vk) { return s_ctrl && vk == VK_CONTROL ? (SHORT)0x8000 : 0; }
#define SendInput mouse_input
#define GetCursorPos mouse_at
#define GetAsyncKeyState key_state
#include "scroll/scroll_drive.c"
#undef SendInput
#undef GetCursorPos
#undef GetAsyncKeyState

enum { PAGE_W = 520, VIEW = 420, PAGE_LEN = 3300, HEAD = 36 };
typedef struct {
    const char *name;
    int notch;
    bool smooth, turned, deaf, head;
    int move_at, back_at; /* the window moves, someone scrolls back, once it stood there */
    int esc_at;
    bool shift;
    ScrollStop stop;
} Case;

/* ---- what the long screenshot wants from the rest of Mica ---- */

_Alignas(16) uint8_t O[8192];
const uint32_t kPalLight[P_COUNT] = {PAL_LIGHT}, kPalDark[P_COUNT] = {PAL_DARK}; /* ov_base.S, read by the .ps1 */
const uint32_t *ui_pal = kPalLight;
uint8_t ocr_there = 1;
static uint32_t *s_got;
static int s_got_w, s_got_h, s_asked, s_ended;

bool ov_active(void) { return false; }
bool leave_ok(HWND owner) { (void)owner; s_asked++; return true; }
void capture_note(int how, const WCHAR *file, bool ok) { (void)file, (void)ok; s_ended += how == END_LONG_DONE; }
bool capture_copy(HWND owner, const uint32_t *px, int stride, int w, int h)
{
    (void)owner, (void)stride;
    free(s_got);
    s_got = malloc((size_t)w * h * 4);
    memcpy(s_got, px, (size_t)w * h * 4);
    s_got_w = w, s_got_h = h;
    return true;
}
void also_save(const uint32_t *px, int w, int h, int x, int y) { (void)px, (void)w, (void)h, (void)x, (void)y; }
bool capture_pin(Img *im, int x, int y, bool c) { (void)im, (void)x, (void)y, (void)c; return false; }
bool capture_saved(const WCHAR *p, const uint32_t *px, int s, int w, int h) { (void)p, (void)px, (void)s, (void)w, (void)h; return false; }
bool save_dialog(WCHAR *p, int n, int x, int y) { (void)p, (void)n, (void)x, (void)y; return false; }
bool ocr_picture(const uint32_t *px, int w, int h, RECT r, HWND o) { (void)px, (void)w, (void)h, (void)r, (void)o; return false; }
bool ocr_picture_shown(void) { return false; }
void ocr_picture_hide(void) {}
bool scroll_edit_open(uint32_t *c, int w, int h, POINT p, HWND d, void (*f)(Img *)) { (void)c, (void)w, (void)h, (void)p, (void)d, (void)f; return false; }

/* ---- the page ---- */

static const Case *s_case;
static Img s_page;
static int s_at, s_to, s_wheels;
static HWND s_window;
static bool s_real; /* what comes now is the real wheel */

static void page_make(bool turned)
{
    img_destroy(&s_page);
    img_create(&s_page, turned ? PAGE_LEN : PAGE_W, turned ? VIEW : PAGE_LEN);
    RECT all = {0, 0, s_page.w, s_page.h};
    FillRect(s_page.dc, &all, GetStockObject(WHITE_BRUSH));
    HFONT f = CreateFontW(-15, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    HGDIOBJ old = SelectObject(s_page.dc, f);
    uint32_t seed = 17;
    for (int y = 6; y < s_page.h - 20; y += 23)
        for (int x = 8; x < s_page.w - 60;) {
            WCHAR word[12];
            int n = 0;
            for (seed = seed * 1664525u + 1013904223u; n < 3 + (int)(seed >> 29); n++)
                word[n] = (WCHAR)(L'a' + ((seed >> n) * 2654435761u >> 27) % 26);
            TextOutW(s_page.dc, x, y, word, n);
            SIZE z;
            GetTextExtentPoint32W(s_page.dc, word, n, &z);
            x += z.cx + 7 + (int)(seed >> 8 & 15);
        }
    SelectObject(s_page.dc, old);
    DeleteObject(f);
    GdiFlush();
}

static int page_end(void) { return PAGE_LEN - (s_case->turned ? PAGE_W : VIEW); }

static LRESULT CALLBACK page_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        BitBlt(dc, 0, 0, PAGE_W, VIEW, s_page.dc, s_case->turned ? s_at : 0, s_case->turned ? 0 : s_at, SRCCOPY);
        if (s_case->head) {
            RECT r = {0, 0, PAGE_W, HEAD};
            FillRect(dc, &r, GetStockObject(DKGRAY_BRUSH));
            SetBkMode(dc, TRANSPARENT);
            TextOutW(dc, 12, 10, L"A header that stays", 19);
        }
        EndPaint(h, &ps);
        return 0;
    }
    if ((m == WM_MOUSEWHEEL || m == WM_MOUSEHWHEEL) && (!s_case->deaf || s_real) && (m == WM_MOUSEHWHEEL) == s_case->turned) {
        int d = (short)HIWORD(wp) * (m == WM_MOUSEHWHEEL ? 1 : -1);
        s_wheels++;
        s_to = CLAMPI(s_to + d * s_case->notch / 120, 0, page_end());
        if (!s_case->smooth)
            s_at = s_to, InvalidateRect(h, NULL, FALSE);
        else
            SetTimer(h, 1, 10, NULL);
        return 0;
    }
    if (m == WM_TIMER) {
        int left = s_to - s_at;
        s_at += abs(left) < 4 ? left : left / 4;
        if (s_at == s_to)
            KillTimer(h, 1);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

static UINT mouse_input(UINT n, INPUT *in, int size)
{
    (void)size;
    s_real = true;
    SendMessageW(s_window, in->mi.dwFlags == MOUSEEVENTF_HWHEEL ? WM_MOUSEHWHEEL : WM_MOUSEWHEEL,
                 MAKEWPARAM(0, (int)in->mi.mouseData), 0);
    s_real = false;
    return n;
}

/* ---- driving it ---- */

static int s_checks, s_failures;

static void check(bool ok, const char *what)
{
    s_checks++;
    if (!ok) {
        char on[64] = "";
        GetClassNameA(U.root, on, sizeof on);
        fprintf(stderr, "FAIL [%s]: %s (stop %d, at %d, pos %d, rows %d, way %d, scrolling a %s)\n", s_case ? s_case->name : "app",
                what, U.run.stop, s_at, L.pos, L.rows, U.run.way, on);
        s_failures++;
    }
}

static bool pump(int ms, bool (*until)(void))
{
    for (ULONGLONG end = GetTickCount64() + (ULONGLONG)ms; GetTickCount64() < end;) {
        MSG m;
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE))
            DispatchMessageW(&m);
        if (until && until())
            return true;
        MsgWaitForMultipleObjects(0, NULL, FALSE, 5, QS_ALLINPUT);
    }
    return false;
}
static bool is_off(void) { return !U.run.on; }
static bool has_frame(void) { return U.on && !L.first; }
static bool wants_mouse(void) { return U.want_mouse; }
static bool stands_there(void) { return !U.run.on || s_at >= MAXI(s_case->move_at, MAXI(s_case->back_at, s_case->esc_at)); }

static void click(int button, bool shift)
{
    RECT b = scroll_bar_button(button);
    LPARAM at = MAKELPARAM((b.left + b.right) / 2, (b.top + b.bottom) / 2);
    SendMessageW(U.bar, WM_LBUTTONDOWN, MK_LBUTTON, at);
    SendMessageW(U.bar, WM_LBUTTONUP, shift ? MK_SHIFT : 0, at);
}

static void begin(RECT rc)
{
    Shot *sh = (Shot *)(O + OV_SHOT);
    sh->vx = sh->vy = 0;
    *(RECT *)(O + OV_SEL) = rc;
    s_ended = 0;
    long_begin();
    check(pump(3000, has_frame), "the first frame is read");
}

static void save_bmp(const char *path)
{
    BITMAPFILEHEADER fh = {0x4D42, 54 + s_got_w * s_got_h * 4, 0, 0, 54};
    BITMAPINFOHEADER bi = {sizeof bi, s_got_w, -s_got_h, 1, 32};
    FILE *f = fopen(path, "wb");
    fwrite(&fh, sizeof fh, 1, f), fwrite(&bi, sizeof bi, 1, f), fwrite(s_got, 4, (size_t)s_got_w * s_got_h, f);
    fclose(f);
}

/* What the bar says fits, in every language; the pictures are for looking at. */
static void check_bar(POINT pos)
{
    static const struct {
        ScrollStop stop;
        bool on, mouse, hover;
        int rows;
    } says[] = {{.hover = true, .rows = 300}, {.on = true, .rows = 300}, {.on = true, .mouse = true, .rows = 300}, {.on = true, .rows = 8200},
                {.stop = SCROLL_STOP_END, .rows = 20000}, {.stop = SCROLL_STOP_ASKED, .rows = 20000},
                {.stop = SCROLL_STOP_STILL, .rows = 300}, {.stop = SCROLL_STOP_LOST, .rows = 8200}};
    begin((RECT){pos.x, pos.y, pos.x + 1920, pos.y + 300});
    KillTimer(U.bar, TIMER_GRAB);
    int bw = U.barimg.w, bh = U.barimg.h;
    Img sheet;
    img_create(&sheet, bw * 2 + 30, (bh + 8) * COUNTOF(says) * LG_COUNT);
    for (int i = 0; i < sheet.w * sheet.h; i++)
        sheet.px[i] = 0x808080;
    for (int l = 0; l < LG_COUNT; l++)
        for (int i = 0; i < COUNTOF(says); i++) {
            lang_choose(l);
            L.rows = says[i].rows, L.lost = false;
            U.run.stop = says[i].stop, U.run.on = says[i].on, U.want_mouse = says[i].mouse, U.hover = says[i].hover ? BT_AUTO : -1;
            WCHAR t[96];
            int kind = 0;
            bar_text(t, COUNTOF(t), &kind);
            HFONT f = CreateFontW(-scroll_px(12), 0, 0, 0, kind ? FW_SEMIBOLD : FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                                  CLEARTYPE_QUALITY, 0, kind == 1 ? L"Consolas" : ui_font_face());
            HGDIOBJ old = SelectObject(U.barimg.dc, f);
            SIZE z;
            GetTextExtentPoint32W(U.barimg.dc, t, lstrlenW(t), &z);
            DeleteObject(SelectObject(U.barimg.dc, old));
            RECT room = bar_text_rect();
            if (z.cx > room.right - room.left - (kind ? scroll_px(16) : 0)) {
                fprintf(stderr, "language %d, line %d: %d of %d pixels\n", l, i, (int)z.cx, (int)(room.right - room.left));
                check(false, "the line fits");
            }
            for (int dark = 0; dark < 2; dark++) {
                ui_pal = dark ? kPalDark : kPalLight;
                bar_draw();
                BitBlt(sheet.dc, dark * (bw + 20) + 5, (l * COUNTOF(says) + i) * (bh + 8) + 4, bw, bh, U.barimg.dc, 0, 0, SRCCOPY);
            }
        }
    lang_choose(LG_ZH_CN), ui_pal = kPalLight;
    GdiFlush();
    s_got = realloc(s_got, (size_t)sheet.w * sheet.h * 4);
    memcpy(s_got, sheet.px, (size_t)sheet.w * sheet.h * 4);
    s_got_w = sheet.w, s_got_h = sheet.h;
    save_bmp("build/scroll-auto-check/bar.bmp");
    img_destroy(&sheet);
    L.rows = L.h;
    long_cancel();
}

static void run_case(const Case *c, POINT pos)
{
    s_case = c, s_at = s_to = s_wheels = 0;
    page_make(c->turned);
    HWND page = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"MicaCheckPage", L"", WS_POPUP, pos.x, pos.y,
                                PAGE_W, VIEW, NULL, NULL, GetModuleHandleW(NULL), NULL);
    s_window = page, s_has_mouse = s_ctrl = false;
    ShowWindow(page, SW_SHOWNOACTIVATE);
    UpdateWindow(page);
    pump(120, NULL);
    RECT rc = {pos.x, pos.y, pos.x + PAGE_W, pos.y + VIEW};
    begin(rc);
    ULONGLONG t0 = GetTickCount64();
    click(BT_AUTO, c->shift);
    check(U.run.on, "the button starts it");
    if (c->deaf) {
        check(pump(3000, wants_mouse), "it asks for the mouse where messages do nothing");
        s_ctrl = s_has_mouse = true, s_mouse = (POINT){pos.x + 50, pos.y + 60};
        pump(300, NULL);
        check(U.want_mouse && L.rows == VIEW && s_wheels == 0, "it does not turn the wheel while Ctrl is held");
        s_ctrl = false;
        pump(300, NULL);
        check(!U.want_mouse && s_wheels > 0, "it goes on with the mouse there");
        s_has_mouse = false;
        check(pump(3000, wants_mouse), "and waits when it leaves");
        s_has_mouse = true;
        check(pump(20000, is_off) && U.run.stop == c->stop, "to the end");
    } else {
        if (c->move_at || c->back_at || c->esc_at) {
            check(pump(8000, stands_there) && U.run.on, "it goes on until then");
            if (c->move_at)
                SetWindowPos(page, NULL, pos.x + 30, pos.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            if (c->esc_at)
                SendMessageW(U.bar, WM_HOTKEY, HK_CANCEL, 0);
            if (c->back_at)
                s_at = s_to = s_at - 260, InvalidateRect(page, NULL, FALSE);
        }
        check(pump(20000, is_off), "it comes to an end");
        check(U.run.stop == c->stop, "why it stopped");
    }
    printf("%-22s %5d ms, %2d turns, %d rows, stop %d\n", c->name, (int)(GetTickCount64() - t0), s_wheels, L.rows, U.run.stop);
    if (c->back_at || c->esc_at) { /* on from there */
        check(U.on, "only the scrolling stopped");
        pump(200, NULL);
        click(BT_AUTO, false);
        check(pump(20000, is_off) && U.run.stop == SCROLL_STOP_END, "and goes on to the end");
    }
    if (U.run.stop == SCROLL_STOP_END) {
        check(L.across == c->turned, "the way it grows");
        long_done(BT_OK);
        check(s_got_w == s_page.w && s_got_h == s_page.h, "all of the page");
        int bad = 0;
        if (s_got_w == s_page.w && s_got_h == s_page.h)
            for (int y = c->head ? HEAD : 0; y < s_got_h; y++)
                for (int x = 0; x < s_got_w; x++)
                    bad += (s_got[(size_t)y * s_got_w + x] ^ s_page.px[(size_t)y * s_page.w + x]) << 8 != 0;
        if (bad)
            fprintf(stderr, "%d pixels differ\n", bad);
        check(!bad, "pixel by pixel");
    } else {
        int asked = s_asked;
        SendMessageW(U.bar, WM_HOTKEY, HK_CANCEL, 0);
        check(s_asked == asked + 1, "leaving with a picture asks first");
    }
    check(!U.on && s_ended == 1, "Esc or the copy ends the long screenshot");
    DestroyWindow(page);
    pump(30, NULL);
}

/* Nothing but that window may be in the picture: what else is on the desktop is none of its business. */
static bool alone(HWND w, RECT rc)
{
    for (int i = 0; i <= 16; i++)
        for (int j = 0; j <= 16; j++) {
            POINT p = {rc.left + (rc.right - 1 - rc.left) * i / 16, rc.top + (rc.bottom - 1 - rc.top) * j / 16};
            HWND at = WindowFromPoint(p), root = at ? GetAncestor(at, GA_ROOT) : NULL;
            if (root != w && root != U.frame && root != U.bar && root != U.view)
                return false;
        }
    return true;
}

/* argv: title [left top right bottom, as parts of the window in percent] [shift] */
static int run_app(int argc, char **argv)
{
    WCHAR title[256];
    MultiByteToWideChar(CP_ACP, 0, argv[1], -1, title, COUNTOF(title));
    HWND w = FindWindowW(NULL, title);
    RECT b;
    if (!w || !GetWindowRect(w, &b)) {
        fprintf(stderr, "no window \"%s\"\n", argv[1]);
        return 2;
    }
    int p[4] = {5, 20, 90, 90}, bw = b.right - b.left, bh = b.bottom - b.top;
    for (int i = 0; i < 4 && argc >= 6; i++)
        p[i] = atoi(argv[2 + i]);
    RECT rc = {b.left + bw * p[0] / 100, b.top + bh * p[1] / 100, b.left + bw * p[2] / 100, b.top + bh * p[3] / 100};
    SetWindowPos(w, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    pump(300, NULL);
    if (!alone(w, rc)) {
        fprintf(stderr, "something stands on that window\n");
        return 2;
    }
    begin(rc);
    ULONGLONG t0 = GetTickCount64();
    click(BT_AUTO, argc > 6);
    for (int was = -1; !pump(500, is_off) && GetTickCount64() - t0 < 60000 && !U.want_mouse; was = L.rows)
        if (was != L.rows)
            printf("%5d ms: %d rows\n", (int)(GetTickCount64() - t0), L.rows);
    printf("stop %d%s after %d ms: %d rows, across %d, way %d, %d rows a notch, lost %d\n", U.run.stop,
           U.want_mouse ? " (wants the mouse)" : "", (int)(GetTickCount64() - t0), L.rows, L.across, U.run.way, U.run.rate, L.lost);
    bool clean = alone(w, rc);
    long_done(BT_OK);
    SetWindowPos(w, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    if (s_got && clean)
        save_bmp("build/scroll-auto-check/app.bmp");
    return 0;
}

int main(int argc, char **argv)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (argc > 1 && strcmp(argv[1], "--bar"))
        return run_app(argc, argv);
    WNDCLASSW wc = {.lpfnWndProc = page_proc, .hInstance = GetModuleHandleW(NULL), .lpszClassName = L"MicaCheckPage"};
    RegisterClassW(&wc);
    RECT work;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    POINT pos = {work.left + 60, work.top + 90};
    static const Case cases[] = {
        {.name = "plain", .notch = 100, .stop = SCROLL_STOP_END},
        {.name = "smooth, with a header", .notch = 100, .smooth = true, .head = true, .stop = SCROLL_STOP_END},
        {.name = "sideways", .notch = 90, .turned = true, .stop = SCROLL_STOP_END},
        {.name = "sideways, asked for", .notch = 90, .turned = true, .shift = true, .smooth = true, .stop = SCROLL_STOP_END},
        {.name = "large notches", .notch = 900, .stop = SCROLL_STOP_END},
        {.name = "deaf to messages", .notch = 100, .deaf = true, .stop = SCROLL_STOP_END},
        {.name = "the window moves", .notch = 100, .move_at = 600, .stop = SCROLL_STOP_ASKED},
        {.name = "someone scrolls back", .notch = 100, .back_at = 900, .stop = SCROLL_STOP_BACK},
        {.name = "Esc", .notch = 100, .smooth = true, .esc_at = 700, .stop = SCROLL_STOP_ASKED},
    };
    for (int i = 0; i < COUNTOF(cases); i++)
        if (argc < 2)
            run_case(&cases[i], pos);
    s_case = NULL;
    check_bar(pos);
    img_destroy(&s_page);
    printf("Scrolling by itself: %d checks, %d failures.\n", s_checks, s_failures);
    return s_failures != 0;
}
