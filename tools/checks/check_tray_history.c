/* Past captures kept as files and gone through again in the capture overlay. Runs on the private desktop of check_tray.c,
 * with pictures of its own in place of the frozen screen and its files under build/tray-check. */
#include "app/daemon_internal.h"
#include "capture/shot.h"
#include "overlay/ov_history.h"
#include "overlay/ov_internal.h"
#include "overlay/overlay.h"
#include "pin/pin.h"
#include "pin/pin_internal.h"
#include "shared/history/history.h"
#include "ui/font_list.h"

extern void tray_check(bool ok, const char *message);
extern void set_tool(int tool);
extern void undo(void);
extern void finish(int act);
extern void enter_edit(const RECT *r);

static WCHAR g_dir[MAX_PATH]; /* the "pictures folder": History is made in it */
static int g_steps;
static double g_step_max, g_step_sum, g_note_ms;

static void print(const char *fmt, ...)
{
    char s[256];
    DWORD n;
    va_list ap;
    va_start(ap, fmt);
    int len = wvsprintfA(s, fmt, ap);
    va_end(ap);
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, (DWORD)len, &n, NULL);
}

static HWND overlay(void) { return ov_get_hwnd(OV_HWND); }
static Shot *shot(void) { return (Shot *)(O + OV_SHOT); }

static void press(WPARAM vk)
{
    SendMessageW(overlay(), WM_KEYDOWN, vk, 1);
    SendMessageW(overlay(), WM_KEYUP, vk, (LPARAM)0xC0000001u);
}

static void timed_step(WPARAM vk)
{
    double t = now_ms();
    press(vk);
    t = now_ms() - t;
    g_steps++;
    g_step_sum += t;
    g_step_max = t > g_step_max ? t : g_step_max;
}

/* Every pixel tells which picture it is of and where it lies. */
static uint32_t pattern(int seed, int x, int y)
{
    uint32_t v = (uint32_t)(x * 7 + y * 13 + (x / 16 ^ y / 16) * 31) * 2654435761u >> 9;
    return 0xFF000000u | ((v & 0x3F3F3Fu) + (uint32_t)seed * 0x1D2B11u % 0xC0C0C0u);
}

static void paint_screen(int seed)
{
    Shot *sh = shot();
    for (int i = 0; i < sh->ntile; i++) {
        Tile *t = &sh->tile[i];
        if (!ov_tile_own(t))
            continue;
        for (int y = 0; y < t->gdi.h; y++)
            for (int x = 0; x < t->gdi.w; x++)
                t->gdi.px[(size_t)y * t->gdi.w + x] = pattern(seed, x, y + i * 5000);
    }
}

/* Is the whole frozen screen, on every monitor, the picture of that number? */
static bool screen_is(int seed)
{
    const Shot *sh = shot();
    for (int i = 0; i < sh->ntile; i++) {
        const Tile *t = &sh->tile[i];
        for (int y = t->rc.top; y < t->rc.bottom; y++) {
            const uint32_t *row = tile_row(t, t->rc.left, y);
            for (int x = 0; x < t->rc.right - t->rc.left; x++)
                if (row[x] != pattern(seed, x, y - t->rc.top + i * 5000))
                    return false;
        }
    }
    return sh->ntile > 0;
}

static bool begin(int seed)
{
    if (!ov_begin())
        return false;
    paint_screen(seed);
    return true;
}

static void add(int tool, int style, int size, int x0, int y0, int x1, int y1, const WCHAR *text)
{
    RECT s = ov_get_rc(OV_SEL);
    OvAnno a = {.tool = tool, .color = 0x2563EB, .size = size};
    a.style = style;
    anno_push(&a, (POINT){s.left + x0, s.top + y0});
    if (tool != T_TEXT && tool != T_NUMBER)
        anno_push(&a, (POINT){s.left + x1, s.top + y1});
    if (text) {
        a.text = wcs_dup(text, -1);
        a.ntext = lstrlenW(text);
    }
    commit_anno(&a, false);
}

/* One of each kind, so that nothing an annotation holds can be forgotten in the file. */
static void annotate(void)
{
    int mono = (annot_font_intern(L"Consolas") & AN_FONT_MASK) << AN_FONT_SHIFT;
    add(T_MOSAIC, 0, 12, 10, 10, 90, 60, NULL);
    add(T_MOSAIC, MOSAIC_BLUR, 8, 100, 10, 180, 60, NULL);
    add(T_RECT, SHAPE_GRADIENT, 4, 20, 70, 120, 120, NULL);
    add(T_ARROW, STROKE_DASHED | ARROW_HEAD_BARBED << STROKE_HEAD_SHIFT, 5, 140, 70, 260, 130, NULL);
    add(T_MARKER, MARKER_LINE, 14, 20, 140, 240, 140, NULL);
    add(T_TEXT, mono | TEXT_BOLD, 24, 20, 150, 0, 0, L"\x56DE\x653E, abc.");
    add(T_NUMBER, mono | 1, 16, 300, 40, 0, 0, L"\x7B2C\x4E00");
    add(T_LENS, 0, 3, 200, 150, 280, 210, NULL);
    add(T_HIGHLIGHT, 0, 4, 300, 100, 380, 180, NULL);
    add(T_PEN, 0, 6, 310, 190, 380, 230, NULL);
}

/* The capture pinned, as its picture would be copied or saved, without touching the clipboard. */
static Img take_result(void)
{
    double t = now_ms();
    Img im = {0};
    finish(ACT_PIN);
    g_note_ms = now_ms() - t;
    Pin *p = g_pin.list;
    if (p && img_create(&im, p->img.w, p->img.h))
        memcpy(im.px, p->img.px, (size_t)im.w * im.h * 4);
    pin_close_all();
    return im;
}

static bool same_picture(const Img *a, const Img *b)
{
    return a->px && b->px && a->w == b->w && a->h == b->h && !memcmp(a->px, b->px, (size_t)a->w * a->h * 4);
}

static int records(void)
{
    ov_history_wait(10000);
    return ov_history_count(g_dir);
}

/* A capture of the picture seed, copied away with annotations or without. */
static Img capture(int seed, bool marks)
{
    if (!begin(seed))
        return (Img){0};
    RECT r = {200 + seed * 10, 150, 640 + seed * 10, 410};
    enter_edit(&r);
    if (marks)
        annotate();
    return take_result();
}

static void check_same_again(void)
{
    ov_history_clear(g_dir);
    Img first = capture(1, true);
    tray_check(first.px && records() == 1, "A finished capture must become a record");
    if (!begin(2)) {
        tray_check(false, "The overlay could not start again");
        img_destroy(&first);
        return;
    }
    tray_check(ov_get_int(OV_PHASE) == PH_SELECT && screen_is(2), "A capture must begin with the screen as it is");
    press(VK_OEM_PERIOD);
    tray_check(!ov_replaying && screen_is(2), "There is nothing newer than the screen as it is");
    press(VK_OEM_COMMA);
    RECT sel = ov_get_rc(OV_SEL), want = {210, 150, 650, 410};
    tray_check(ov_replaying && screen_is(1) && ov_get_int(OV_PHASE) == PH_EDIT && rect_eq(&sel, &want) &&
               ov_get_int(OV_NANN) == 10, "\",\" must bring back the screen, the selection and every annotation");
    press(VK_OEM_COMMA);
    tray_check(ov_replaying && screen_is(1), "The oldest record must stay in front");
    finish(ACT_LONG);
    finish(ACT_RECORD);
    tray_check(ov_active(), "What needs the live screen must be off in a past capture");
    Img again = take_result();
    tray_check(!ov_active() && !ov_replaying && same_picture(&first, &again),
               "A past capture taken again as it was must give the very same pixels");
    tray_check(records() == 1, "A past capture taken again as it was must not be kept twice");

    begin(2);
    press(VK_OEM_COMMA);
    undo();
    undo();
    tray_check(ov_get_int(OV_NANN) == 8, "Annotations of a past capture can be undone");
    Img less = take_result();
    tray_check(less.px && !same_picture(&first, &less) && records() == 2, "A past capture that was changed is a new one");
    img_destroy(&less);
    img_destroy(&again);
    img_destroy(&first);
}

static void check_back_to_now(void)
{
    begin(3);
    press(VK_OEM_COMMA);
    press(VK_OEM_PERIOD);
    tray_check(!ov_replaying && screen_is(3) && ov_get_int(OV_PHASE) == PH_SELECT && O[OV_DETECT] == D.cfg.detect,
               "\".\" must lead back to choosing on the screen as it is");
    RECT r = {300, 200, 760, 470}, sel;
    enter_edit(&r);
    annotate();
    undo();
    Img img = {0};
    img_create(&img, r.right - r.left, r.bottom - r.top);
    press(VK_OEM_COMMA);
    undo();
    press(VK_OEM_COMMA);
    press(VK_OEM_PERIOD);
    press(VK_OEM_PERIOD);
    sel = ov_get_rc(OV_SEL);
    tray_check(!ov_replaying && screen_is(3) && rect_eq(&sel, &r) && ov_get_int(OV_NANN) == 9 &&
               ov_get_int(OV_NOPS_ALL) == 10, "The capture that was left must come back with its annotations and its undo history");
    img_destroy(&img);
    Img back = take_result();
    begin(3);
    enter_edit(&r);
    annotate();
    undo();
    Img plain = take_result();
    tray_check(same_picture(&back, &plain), "The capture that was left must give the same picture as one that was not");
    img_destroy(&back);
    img_destroy(&plain);

    begin(3);
    press(VK_OEM_COMMA);
    ov_cancel();
    tray_check(!ov_active() && !ov_replaying && O[OV_DETECT] == D.cfg.detect, "A capture left in a past one must end cleanly");
}

/* "," and "." belong to the text while one is typed, and to a tool the user gave them to. */
static void check_keys(void)
{
    RECT r = {300, 200, 760, 470};
    begin(4);
    enter_edit(&r);
    set_tool(T_TEXT);
    LPARAM at = MAKELPARAM(400, 300);
    SendMessageW(overlay(), WM_LBUTTONDOWN, MK_LBUTTON, at);
    SendMessageW(overlay(), WM_LBUTTONUP, 0, at);
    tray_check(O[OV_TE_ON], "A click with the text tool must begin a text");
    press(VK_OEM_COMMA);
    SendMessageW(overlay(), WM_CHAR, L',', 1);
    press(VK_OEM_PERIOD);
    SendMessageW(overlay(), WM_CHAR, L'.', 1);
    tray_check(!ov_replaying && O[OV_TE_ON] && ov_get_int(OV_TE_LEN) == 2, "\",\" and \".\" must be typed into a text");
    ov_cancel();

    ToolbarLayout *bar = &D.cfg.toolbar, was = *bar;
    bar->tool_key[T_ELLIPSE] = (TbKey){0, VK_OEM_COMMA};
    bar->tool_key_custom |= 1u << T_ELLIPSE;
    bar->enabled |= 1u << T_ELLIPSE;
    begin(4);
    enter_edit(&r);
    press(VK_OEM_COMMA);
    tray_check(!ov_replaying && ov_get_int(OV_TOOL) == T_ELLIPSE, "\",\" must stay with the tool it was given to");
    ov_cancel();
    *bar = was;

    D.cfg.history = false;
    begin(4);
    press(VK_OEM_COMMA);
    tray_check(!ov_replaying, "\",\" must do nothing while past captures are off");
    ov_cancel();
    int n = records();
    Img im = capture(5, false);
    img_destroy(&im);
    tray_check(records() == n, "Nothing must be kept while past captures are off");
    D.cfg.history = true;

    K.phase = CAP_OPEN; /* a program's `capture --pin`: not the user's */
    K.pin = true;
    const WCHAR *dir;
    tray_check(!ov_host_history(true, &dir) && ov_host_history(false, &dir), "A capture for a command line must not be kept");
    K.phase = CAP_NONE;
    K.pin = false;
    D.once = true;
    tray_check(!ov_host_history(true, &dir) && !ov_host_history(false, &dir), "A process for one capture must keep nothing");
    D.once = false;
}

/* The path of the i-th file in History, the oldest first. */
static bool file_at(int i, WCHAR *path)
{
    WCHAR find[MAX_PATH], names[16][40];
    int n = 0;
    wsprintfW(find, L"%s\\" HISTORY_DIR L"\\*.micarec", g_dir);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(find, &fd);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    do {
        int at = n < COUNTOF(names) ? n++ : n - 1;
        for (; at > 0 && lstrcmpW(names[at - 1], fd.cFileName) > 0; at--)
            lstrcpyW(names[at], names[at - 1]);
        lstrcpynW(names[at], fd.cFileName, 40);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    if (i >= n)
        return false;
    wsprintfW(path, L"%s\\" HISTORY_DIR L"\\%s", g_dir, names[i]);
    return true;
}

static void damage(int i, int how)
{
    WCHAR path[MAX_PATH];
    if (!file_at(i, path))
        return;
    HANDLE f = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    DWORD size = GetFileSize(f, NULL), n;
    uint8_t b = 0;
    if (how == 0) { /* cut short */
        SetFilePointer(f, (LONG)(size / 2), NULL, FILE_BEGIN);
        SetEndOfFile(f);
    } else if (how == 1) { /* one bit in the pixels */
        SetFilePointer(f, (LONG)(size - size / 3), NULL, FILE_BEGIN);
        ReadFile(f, &b, 1, &n, NULL);
        b ^= 4;
        SetFilePointer(f, -1, NULL, FILE_CURRENT);
        WriteFile(f, &b, 1, &n, NULL);
    } else if (how == 2) { /* nothing left */
        SetFilePointer(f, 0, NULL, FILE_BEGIN);
        SetEndOfFile(f);
    } else { /* another version */
        SetFilePointer(f, 4, NULL, FILE_BEGIN);
        b = 99;
        WriteFile(f, &b, 1, &n, NULL);
    }
    CloseHandle(f);
}

static void put_file(const WCHAR *name)
{
    WCHAR path[MAX_PATH];
    DWORD n;
    wsprintfW(path, L"%s\\" HISTORY_DIR L"\\%s", g_dir, name);
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    WriteFile(f, "mine", 4, &n, NULL);
    CloseHandle(f);
}

static bool file_there(const WCHAR *name)
{
    WCHAR path[MAX_PATH];
    wsprintfW(path, L"%s\\" HISTORY_DIR L"\\%s", g_dir, name);
    return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}

static void check_files(void)
{
    static const WCHAR *const kMine[] = {L"picture.png", L"notes.micarec", L"0123456789ABCDEF.micarec.bak", L"0123456789abcdeg.micarec"};
    ov_history_clear(g_dir);
    for (int i = 0; i < 6; i++) {
        Img im = capture(10 + i, i & 1);
        img_destroy(&im);
    }
    tray_check(records() == 6, "Captures taken one after another must all be kept");
    for (int i = 0; i < 4; i++)
        damage(1 + i, i);
    begin(2);
    press(VK_OEM_COMMA);
    bool newest = ov_replaying && screen_is(15);
    press(VK_OEM_COMMA);
    tray_check(newest && ov_replaying && screen_is(10), "Damaged records must be passed over");
    press(VK_OEM_PERIOD);
    tray_check(ov_replaying && screen_is(15), "Damaged records must be passed over on the way back");
    ov_cancel();

    for (int i = 0; i < COUNTOF(kMine); i++)
        put_file(kMine[i]);
    put_file(L"0000000000000001.micatmp"); /* left by a program that ended while it wrote */
    for (int i = 0; i < 6; i++) {
        Img im = capture(20 + i, false);
        img_destroy(&im);
    }
    tray_check(records() == HISTORY_KEEP, "Only the newest records are kept");
    tray_check(!file_there(L"0000000000000001.micatmp"), "A half-written record must be cleaned up");
    ov_history_clear(g_dir);
    bool mine = true;
    for (int i = 0; i < COUNTOF(kMine); i++)
        mine = mine && file_there(kMine[i]);
    tray_check(records() == 0 && mine, "Clearing must delete the records and nothing else");
    for (int i = 0; i < COUNTOF(kMine); i++) {
        WCHAR path[MAX_PATH];
        wsprintfW(path, L"%s\\" HISTORY_DIR L"\\%s", g_dir, kMine[i]);
        DeleteFileW(path);
    }
    ov_history_clear(g_dir);
    WCHAR sub[MAX_PATH];
    wsprintfW(sub, L"%s\\" HISTORY_DIR, g_dir);
    tray_check(GetFileAttributesW(sub) == INVALID_FILE_ATTRIBUTES, "The empty folder must go with its records");

    /* a drive that is away: the capture goes on, and nothing is kept */
    WCHAR away[] = L"?:\\Pictures";
    DWORD drives = GetLogicalDrives();
    for (int i = 25; i > 2; i--)
        if (!(drives >> i & 1)) {
            away[0] = (WCHAR)(L'A' + i);
            break;
        }
    lstrcpyW(D.cfg.save_dir, away);
    Img im = capture(1, false);
    ov_history_wait(10000);
    tray_check(away[0] != L'?' && im.px && ov_history_count(away) == 0, "A capture must not mind that its folder is away");
    img_destroy(&im);
    begin(2);
    press(VK_OEM_COMMA);
    tray_check(ov_active() && !ov_replaying, "\",\" must not mind that the folder is away");
    ov_cancel();
    lstrcpyW(D.cfg.save_dir, g_dir);
}

static DWORD private_kb(void)
{
    typedef struct { DWORD cb, faults; SIZE_T a[8], priv; } Counters;
    typedef BOOL(WINAPI *Fn)(HANDLE, void *, DWORD);
    Fn get = (Fn)(void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "K32GetProcessMemoryInfo");
    Counters c = {.cb = sizeof c};
    return get && get(GetCurrentProcess(), &c, sizeof c) ? (DWORD)(c.priv >> 10) : 0;
}

/* Back and forth many times: every frame is the right one, and nothing piles up. steps: a multiple of 6, so that the
 * end is where the counting began. */
static void check_many(int steps)
{
    ov_history_clear(g_dir);
    for (int i = 0; i < 3; i++) {
        Img im = capture(30 + i, true);
        img_destroy(&im);
    }
    records();
    DWORD kb0 = 0, kb1, gdi0 = 0, gdi1, h0 = 0, h1;
    bool right = true;
    begin(33);
    for (int i = 0; i < steps; i++) { /* now, 32, 31, 30, 31, 32, now, ... */
        int at = i % 6;
        timed_step(at < 3 ? VK_OEM_COMMA : VK_OEM_PERIOD);
        int seed = at < 3 ? 32 - at : 28 + at;
        if (i % 6 == 5 || i % 7 == 0)
            right = right && screen_is(seed) && ov_replaying == (at != 5);
        if (i == 11) {
            kb0 = private_kb();
            gdi0 = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
            GetProcessHandleCount(GetCurrentProcess(), &h0);
        }
    }
    kb1 = private_kb();
    gdi1 = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    GetProcessHandleCount(GetCurrentProcess(), &h1);
    ov_cancel();
    print("History: %d steps, private memory %d to %d KB, GDI objects %d to %d, handles %d to %d\r\n", steps, (int)kb0, (int)kb1,
          (int)gdi0, (int)gdi1, (int)h0, (int)h1);
    tray_check(right, "Every step must show its own picture");
    tray_check((int)gdi1 - (int)gdi0 <= 4 && (int)h1 - (int)h0 <= 8 && (int)kb1 - (int)kb0 < 32 * 1024,
               "Going through past captures must not pile up memory or handles");
}

static void check_mode(int steps)
{
    check_same_again();
    check_back_to_now();
    check_keys();
    check_files();
    check_many(steps);
    tray_check(!ov_active() && !ov_replaying, "The overlay must be closed at the end");
}

/* The daemon window's part in the GPU state: without it every capture is a GDI one. */
static LRESULT CALLBACK gpu_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_APP_GPU_READY) {
        gpu_ready((void *)lp);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

/* True when captures are shown by composition from now on. */
static bool gpu_up(HWND *notify)
{
    WNDCLASSW wc = {.lpfnWndProc = gpu_proc, .hInstance = GetModuleHandleW(NULL), .lpszClassName = L"Mica.test.gpu"};
    RegisterClassW(&wc);
    *notify = CreateWindowW(wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, wc.hInstance, NULL);
    gpu_start(*notify);
    for (int i = 0; i < 300 && !shot_gpu(&(void *){0}, &(void *){0}); i++) {
        MSG m;
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE))
            DispatchMessageW(&m);
        Sleep(10);
    }
    if (!ov_begin())
        return false;
    bool dc = O[OV_DC];
    ov_cancel();
    return dc;
}

void check_history(void)
{
    Config saved = D.cfg;
    AnnoPrefs prefs = *ov_style_prefs(), pr = prefs;
    pr.capture_remember_tool = false;
    ov_style_apply_prefs(&pr);
    WCHAR cwd[MAX_PATH];
    GetCurrentDirectoryW(MAX_PATH - 40, cwd);
    wsprintfW(g_dir, L"%s\\build\\tray-check\\pictures", cwd);
    CreateDirectoryW(g_dir, NULL);
    D.cfg.history = true;
    D.cfg.also_save = false;
    D.cfg.exit_ask = false;
    D.cfg.detect = O[OV_DETECT];
    lstrcpyW(D.cfg.save_dir, g_dir);
    if (overlay() || ov_init(GetModuleHandleW(NULL), NULL)) { /* check_pin_edit started it already */
        HWND dc = ov_get_hwnd(OV_HWND_DC), none = NULL;
        HWND notify;
        double t = now_ms();
        if (gpu_up(&notify)) {
            check_mode(204);
            print("History: with composition %d ms\r\n", (int)(now_ms() - t));
        } else {
            print("History: no composition here, checked with GDI only\r\n");
        }
        gpu_stop();
        DestroyWindow(notify);
        t = now_ms();
        memcpy(O + OV_HWND_DC, &none, sizeof none); /* once more as without a GPU */
        check_mode(60);
        memcpy(O + OV_HWND_DC, &dc, sizeof dc);
        print("History: without %d ms; a step %d ms on average, %d at most\r\n", (int)(now_ms() - t),
              (int)(g_step_sum / g_steps), (int)g_step_max);
    } else {
        tray_check(false, "The overlay could not start");
    }
    ov_history_clear(g_dir);
    RemoveDirectoryW(g_dir);
    D.cfg = saved;
    ov_style_apply_prefs(&prefs);
}
