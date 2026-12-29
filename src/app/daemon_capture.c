/* Daemon capture helpers: clipboard pin, save-dialog bridge, quick capture, also-save,
 * capture completion/once lifecycle, auto-update coordination, and recording launcher. */
#include "app/daemon_internal.h"
#include "capture/delay.h"
#include "capture/shot.h"
#include "image/image.h"
#include "core/lang.h"
#include "net/update.h"
#include "overlay/overlay.h"
#include "pin/pin.h"
#include "record/rec.h"
#include "scroll/scroll.h"
#include "settings/settings.h"
#include "shelf/shelf.h"
#include "ui/notice.h"
#include "overlay/ov_layout.inc"
#include <dwmapi.h>
#include <emmintrin.h>
#include <shlobj.h>

extern uint8_t O[]; /* the capture's state, laid out as ov_layout.inc says */

CaptureCtx K;
PickCtx PK;
volatile LONG g_rec_busy; /* a recording is starting or running: its helper process, until it ends */

void pin_clipboard(void)
{
    Img im;
    if (clip_get_image(D.hwnd, &im, D.cfg.pin_text) == EXIT_OK)
        pin_add(&im, 0, 0, true);
    else
        MessageBeep(MB_ICONWARNING);
}

/* The file name of the program whose window the user saw at that point of the screen (path: MAX_PATH characters);
 * NULL for the desktop, the taskbar, or none. With title (MAX_PATH characters), that window's title instead, unless
 * nothing of it would be left in a file's name. What cannot be seen there (hidden, cloaked, click-through or wholly
 * transparent windows) is looked through, and so is Mica's own: a pin lies where its selection was, a capture
 * that has just ended may still be there. A Store app is a window of ApplicationFrameHost.exe with the app's own
 * window inside; its title is the frame's. Asked only when a file is named, so a capture never waits for it. */
static const WCHAR *app_at(POINT at, WCHAR *path, WCHAR *title)
{
    static const WCHAR *const shell[] = {L"Progman", L"WorkerW", L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd"};
    DWORD me = GetCurrentProcessId(), pid = 0;
    WCHAR cls[32] = L"";
    HWND w = GetTopWindow(NULL);
    for (; w; w = GetWindow(w, GW_HWNDNEXT)) {
        RECT r;
        BYTE alpha = 255;
        DWORD how = 0, cloaked = 0;
        LONG ex = GetWindowLongW(w, GWL_EXSTYLE);
        if (!IsWindowVisible(w) || (ex & WS_EX_TRANSPARENT) ||
            (FAILED(DwmGetWindowAttribute(w, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r)) && !GetWindowRect(w, &r)) ||
            !PtInRect(&r, at) || (SUCCEEDED(DwmGetWindowAttribute(w, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && cloaked))
            continue;
        if ((ex & WS_EX_LAYERED) && GetLayeredWindowAttributes(w, NULL, &alpha, &how) && (how & LWA_ALPHA) && !alpha)
            continue;
        if (GetWindowThreadProcessId(w, &pid) && pid != me) {
            GetClassNameW(w, cls, COUNTOF(cls));
            if (!wcsncmp(cls, L"Mica.shelf", 10))
                continue;
            break;
        }
    }
    if (!w)
        return NULL;
    GetClassNameW(w, cls, COUNTOF(cls));
    for (int i = 0; i < COUNTOF(shell); i++)
        if (!lstrcmpW(cls, shell[i]))
            return NULL;
    if (title && GetWindowTextW(w, title, MAX_PATH) && name_app(title, path)) /* not asked of another program */
        return title;
    HWND core = lstrcmpW(cls, L"ApplicationFrameWindow") ? NULL : FindWindowExW(w, NULL, L"Windows.UI.Core.CoreWindow", NULL);
    if (core)
        GetWindowThreadProcessId(core, &pid);
    DWORD n = MAX_PATH;
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    bool known = p && QueryFullProcessImageNameW(p, 0, path, &n);
    if (p)
        CloseHandle(p);
    const WCHAR *name = known ? wcsrchr(path, L'\\') : NULL;
    return !known ? NULL : name ? name + 1 : path;
}

/* A file's name for this moment, as the settings say, without its ending; when they say so, with the name of the
 * program whose window is at that point of the screen, or that window's title, in front. Returns its length. */
static int file_name(WCHAR *out, POINT at)
{
    SYSTEMTIME now;
    WCHAR path[MAX_PATH], title[MAX_PATH];
    GetLocalTime(&now);
    return name_format(D.cfg.name, &now, D.cfg.app_name ? app_at(at, path, D.cfg.app_title ? title : NULL) : NULL, out);
}

/* A folder of the user's (CSIDL_*), through shell32, which is loaded for it */
bool shell_folder(int csidl, WCHAR *dir)
{
    typedef HRESULT(WINAPI *PFN_SHGetFolderPathW)(HWND, int, HANDLE, DWORD, LPWSTR);
    HMODULE sh = LoadLibraryW(L"shell32.dll");
    PFN_SHGetFolderPathW get = sh ? (PFN_SHGetFolderPathW)(void *)GetProcAddress(sh, "SHGetFolderPathW") : NULL;
    return get && SUCCEEDED(get(NULL, csidl, NULL, 0, dir));
}

/* ---- the save dialog, in a process of its own (image.S) ---- */

/* What follows --save-dialog: the file it suggests, then the folders to open in, the one of the file last
 * saved through it and the default save location. Which of them is there is for the helper to find out: a
 * network folder that is gone can keep it waiting for seconds. x, y: the middle of the picture on the screen. */
void save_dialog_args(Str *cmd, int x, int y)
{
    WCHAR name[NAME_CAP + 4];
    lstrcpyW(name + file_name(name, (POINT){x, y}), L".png");
    str_add_quoted(cmd, name);
    str_add(cmd, L" ");
    str_add_quoted(cmd, D.cfg.last_dir);
    str_add(cmd, L" ");
    WCHAR dir[MAX_PATH];
    if (D.cfg.save_dir[0])
        lstrcpyW(dir, D.cfg.save_dir);
    else
        config_default_dir(false, true, dir); /* made, so that the dialog opens in it */
    str_add_quoted(cmd, dir);
}

/* path was chosen in the dialog: the next one opens in its folder, also after a restart. */
void save_dialog_done(const WCHAR *path)
{
    const WCHAR *sl = wcsrchr(path, L'\\');
    int n = !sl ? 0 : sl == path + 2 && path[1] == L':' ? 3 : (int)(sl - path); /* "C:\" keeps its backslash */
    WCHAR dir[MAX_PATH];
    if (!n || n >= MAX_PATH)
        return;
    lstrcpynW(dir, path, n + 1);
    if (lstrcmpiW(dir, D.cfg.last_dir)) {
        lstrcpyW(D.cfg.last_dir, dir);
        config_set_last_dir(dir);
    }
}

/* The helper: the file the dialog begins with (file: MAX_PATH * 2 characters), in the first of the folders
 * that is there, else in Pictures. The folder is part of the name: given apart, Windows opens where the
 * dialog was used last instead whenever it is the folder the dialog was first given. */
void save_dialog_file(int argc, WCHAR **argv, WCHAR *file)
{
    int n = 0;
    file[0] = 0;
    for (int i = 3; i < argc && !file[0]; i++) {
        DWORD a = GetFileAttributesW(argv[i]);
        if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY))
            lstrcpynW(file, argv[i], MAX_PATH);
    }
    if (file[0] || shell_folder(CSIDL_MYPICTURES, file))
        n = lstrlenW(file);
    if (n && file[n - 1] != L'\\')
        file[n++] = L'\\';
    lstrcpynW(file + n, argc > 2 ? argv[2] : L"Mica.png", 2 * MAX_PATH - n);
}

/* ---- the quick capture: the screen the mouse is on, into a file, at once and without a window ---- */

/* What the helper is given: this at the start of a file mapping, the pixels a page further. */
typedef struct {
    int32_t w, h;
    POINT at;             /* the mouse: the notice goes to its monitor */
    int32_t quiet;        /* say nothing unless it failed */
    int32_t rgba;         /* 32bpp straight-BGRA alpha when writing PNG */
    WCHAR name[NAME_CAP]; /* the file's name, without its ending */
    WCHAR dir[MAX_PATH];  /* the folder from the settings or the default one; empty: the desktop */
} Quick;
#define QUICK_PX 4096

/* The mapping for a picture w by h and the event "its pixels are in it", both for the helper to
 * inherit. Returns the mapping's view with all but the pixels filled in; NULL: no memory. mid: the
 * point of the screen whose window may name the file. */
static Quick *quick_open(int w, int h, POINT at, POINT mid, HANDLE give[2])
{
    uint64_t bytes = QUICK_PX + (uint64_t)w * h * 4;
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
    give[0] = CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE, (DWORD)(bytes >> 32), (DWORD)bytes, NULL);
    give[1] = CreateEventW(&sa, TRUE, FALSE, NULL);
    Quick *q = give[0] && give[1] ? MapViewOfFile(give[0], FILE_MAP_WRITE, 0, 0, 0) : NULL;
    if (q) {
        q->w = w, q->h = h, q->at = at, q->quiet = 0, q->rgba = 0;
        file_name(q->name, mid);
        lstrcpynW(q->dir, D.cfg.save_dir, MAX_PATH);
        if (!q->dir[0])
            config_default_dir(false, true, q->dir);
    }
    return q;
}

static void quick_close(HANDLE give[2])
{
    for (int i = 0; i < 2; i++)
        if (give[i])
            CloseHandle(give[i]);
}

/* Mica.exe --quick-save <mapping>,<event>, with those two handles inherited and no
 * other. A thread: it takes some milliseconds, and the pixels are copied meanwhile. */
static DWORD WINAPI quick_helper(void *give)
{
    WCHAR exe[MAX_PATH], cmd[MAX_PATH + 60];
    HANDLE *h = give;
    STARTUPINFOW si = {sizeof si};
    PROCESS_INFORMATION pi;
    if (!GetModuleFileNameW(NULL, exe, MAX_PATH))
        return 0;
    wsprintfW(cmd, L"\"%s\" --quick-save %d,%d", exe, (int)(INT_PTR)h[0], (int)(INT_PTR)h[1]);
    si.dwFlags = STARTF_FORCEOFFFEEDBACK;
    bool ok = spawn_inheriting(exe, cmd, &si, h, 2, &pi);
    if (ok) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    return (DWORD)ok;
}

/* A part of the mapping's pixels, read one byte a page so that its pages are there when the pixels come. */
typedef struct {
    const volatile uint8_t *p;
    size_t n;
} Touch;

static DWORD WINAPI quick_touch(void *part)
{
    const Touch *t = part;
    uint8_t s = 0;
    for (size_t k = 0; k < t->n; k += 4096)
        s += t->p[k];
    return s;
}

/* The quick capture's copy when one monitor holds all of r and the rows are whole 16-byte units: streaming
 * stores, which pass the cache by (the helper reads the pixels in another process, later). False: not so. */
static bool quick_stream(const Shot *sh, RECT r, uint8_t *px)
{
    int w = r.right - r.left;
    if ((w & 3) || ((uintptr_t)px & 15))
        return false;
    for (int i = 0; i < sh->ntile; i++) {
        const Tile *t = &sh->tile[i];
        if (!t->bits || t->rc.left > r.left || t->rc.top > r.top || t->rc.right < r.right || t->rc.bottom < r.bottom)
            continue;
        for (int y = r.top; y < r.bottom; y++, px += (size_t)w * 4) {
            const __m128i *s = (const __m128i *)tile_row(t, r.left, y);
            __m128i *d = (__m128i *)px;
            for (int k = 0; k < w / 4; k++)
                _mm_stream_si128(d + k, _mm_loadu_si128(s + k));
        }
        _mm_sfence();
        return true;
    }
    return false;
}

/* A quick capture's helper and view, handed to quick_run. */
typedef struct {
    HANDLE give[2]; /* the mapping, and an event: the pixels are in it */
    Quick *q;
} QuickRun;

/* Starts the helper, and lets the view go once the pixels are in it (unmapping a filled view takes
 * milliseconds): the capture waits for neither. Beeps when the helper could not be started. */
static DWORD WINAPI quick_run(void *run)
{
    QuickRun *k = run;
    bool started = quick_helper(k->give);
    WaitForSingleObject(k->give[1], INFINITE);
    UnmapViewOfFile(k->q);
    quick_close(k->give);
    mem_free(k);
    if (!started)
        MessageBeep(MB_ICONWARNING);
    return 0;
}

/* Only the screen is read here. Naming the file, encoding and writing it take far
 * longer, and a folder can be slow: all that, and the notice, is the helper's. The
 * mapping is made, the helper started and the mapping's pages touched before the
 * screen is read, while the capture waits for the GPU. */
void quick_capture(void)
{
    POINT at = {0, 0};
    MONITORINFO mi = {sizeof mi};
    Shot sh;
    if (ov_active() || ov_dialog_asking() || long_active())
        return;
    GetCursorPos(&at);
    if (!GetMonitorInfoW(MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST), &mi)) {
        MessageBeep(MB_ICONWARNING);
        return;
    }
    int vx = GetSystemMetrics(SM_XVIRTUALSCREEN), vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    RECT vs = {vx, vy, vx + GetSystemMetrics(SM_CXVIRTUALSCREEN), vy + GetSystemMetrics(SM_CYVIRTUALSCREEN)};
    RECT r = rect_isect(mi.rcMonitor, vs);
    int w = r.right - r.left, h = r.bottom - r.top;
    QuickRun *k = w > 0 && h > 0 ? mem_alloc(sizeof *k) : NULL;
    Quick *q = k ? quick_open(w, h, at, at, k->give) : NULL; /* the window under the mouse names it */
    HANDLE th = NULL, tt[2] = {NULL, NULL};
    bool ok = false;
    if (q) {
        k->q = q;
        th = CreateThread(NULL, 0, quick_run, k, 0, NULL);
    }
    if (th) { /* from here on the view and the handles are quick_run's once the event is set */
        uint8_t *px = (uint8_t *)q + QUICK_PX;
        size_t half = (size_t)w * h * 2;
        Touch t[2] = {{px, half}, {px + half, half}};
        for (int i = 0; i < 2; i++)
            tt[i] = CreateThread(NULL, 0, quick_touch, &t[i], 0, NULL);
        ok = shot_take_in(&sh, &r); /* only this monitor */
        if (ok) { /* the screen as it is now, should it have changed meanwhile: whatever no monitor covers stays black */
            OffsetRect(&r, -sh.vx, -sh.vy);
            if (!quick_stream(&sh, r, px))
                shot_copy(&sh, r, (uint32_t *)px, w);
            shot_free(&sh);
        } else {
            q->w = 0; /* the helper writes nothing */
        }
        for (int i = 0; i < 2; i++)
            if (tt[i]) {
                WaitForSingleObject(tt[i], INFINITE); /* done long ago as a rule; the view is theirs until then */
                CloseHandle(tt[i]);
            }
        SetEvent(k->give[1]);
        CloseHandle(th);
    } else {
        if (q)
            UnmapViewOfFile(q);
        if (k)
            quick_close(k->give);
        mem_free(k);
    }
    if (!ok)
        MessageBeep(MB_ICONWARNING);
}

/* ---- also save: a capture that was copied or pinned goes into a file as well ---- */

/* nothing was written, and no helper is there to say so */
void also_failed(void)
{
    POINT at = {0, 0};
    GetCursorPos(&at);
    notice_corner(T(OV_SAVE_FAILED), D.cfg.save_dir, at, 4000);
}

/* the helper is started: the two handles are done with */
static DWORD WINAPI also_helper(void *give)
{
    if (!quick_helper(give))
        PostMessageW(D.hwnd, WM_APP_ALSO_FAILED, 0, 0);
    quick_close(give);
    mem_free(give);
    InterlockedDecrement(&D.helpers);
    once_check();
    return 0;
}

/* Called when the copy or the pin is done and the capture is gone, so nothing here delays them.
 * The file is written like a quick capture's, by the same helper, which speaks only when that failed.
 * x, y: the middle of where the capture was on the screen. */
static void also_save_ex(const uint32_t *px, int w, int h, int x, int y, bool rgba)
{
    HANDLE *give = D.cfg.also_save ? mem_alloc(2 * sizeof *give) : NULL, th = NULL;
    if (!give)
        return;
    POINT at = {0, 0};
    GetCursorPos(&at);
    Quick *q = quick_open(w, h, at, (POINT){x, y}, give);
    if (q) {
        q->quiet = 1;
        q->rgba = rgba ? 1 : 0;
        memcpy((uint8_t *)q + QUICK_PX, px, (size_t)w * h * 4);
        UnmapViewOfFile(q);
        SetEvent(give[1]);
        InterlockedIncrement(&D.helpers);
        th = CreateThread(NULL, 0, also_helper, give, 0, NULL); /* starting a process takes some milliseconds */
    }
    if (th) {
        CloseHandle(th);
        return;
    }
    if (q)
        InterlockedDecrement(&D.helpers);
    quick_close(give);
    mem_free(give);
    also_failed();
}

void also_save(const uint32_t *px, int w, int h, int x, int y) { also_save_ex(px, w, h, x, y, false); }

/* By itself, after a capture: the shelf takes it without opening. */
static void shelf_add_maybe_rgba(const uint32_t *px, int stride, int w, int h, bool rgba)
{
    if (!rgba) {
        shelf_add_pixels(px, stride, w, h, false, true, D.cfg.shelf_max_items, D.cfg.theme);
        return;
    }
    uint32_t *flat = mem_alloc((size_t)w * (size_t)h * 4u);
    if (!flat)
        return;
    for (int y = 0; y < h; y++)
        memcpy(flat + (size_t)y * w, px + (size_t)y * stride, (size_t)w * 4u);
    image_flatten_matte(flat, w, w, h, 0xFFFFFFu);
    shelf_add_pixels(flat, w, w, h, false, true, D.cfg.shelf_max_items, D.cfg.theme);
    mem_free(flat);
}

/* The helper: write the file under its name, and say so in the corner (when quiet, only a failure). */
int quick_save(const WCHAR *arg)
{
    int v[2];
    if (!parse_ints(arg, v, 2))
        return EXIT_USAGE;
    HANDLE map = (HANDLE)(INT_PTR)v[0], ready = (HANDLE)(INT_PTR)v[1];
    const Quick *q = WaitForSingleObject(ready, 10000) == WAIT_OBJECT_0 ? MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0) : NULL;
    if (!q || q->w <= 0) /* no pixels: the capture failed, and said so */
        return EXIT_FAIL;
    WCHAR dir[MAX_PATH], path[MAX_PATH + 80] = L"";
    lstrcpynW(dir, q->dir, MAX_PATH);
    bool ok = dir[0] || shell_folder(CSIDL_DESKTOPDIRECTORY, dir);
    if (ok) {
        CreateDirectoryW(dir, NULL); /* a chosen folder that is gone comes back */
        int n = wsprintfW(path, L"%s\\%s", dir, q->name);
        lstrcpyW(path + n, L".png"); /* named like one saved by hand; a second one in the same second gets a number */
        HANDLE f = INVALID_HANDLE_VALUE;
        for (int k = 2; k < 100; k++) { /* CREATE_NEW: two helpers at once never take the same name */
            f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
            if (f != INVALID_HANDLE_VALUE || GetLastError() != ERROR_FILE_EXISTS)
                break;
            wsprintfW(path + n, L"_%d.png", k);
        }
        ok = f != INVALID_HANDLE_VALUE;
        if (ok) {
            CloseHandle(f);
            const uint32_t *qpx = (const uint32_t *)((const uint8_t *)q + QUICK_PX);
            ok = (q->rgba ? image_save_rgba : image_save)(path, qpx, q->w, q->w, q->h);
            if (!ok)
                DeleteFileW(path);
        }
    }
    if (!ok || !q->quiet)
        notice_corner(ok ? T(QUICK_SAVED) : T(OV_SAVE_FAILED), path, q->at, ok ? 2000 : 4000);
    UnmapViewOfFile(q);
    CloseHandle(map);
    notice_wait();
    return ok ? EXIT_OK : EXIT_FAIL;
}

/* ---- GUI delayed capture & end of `capture` ------------------------------------------------ */

static void gui_delay_done(bool cancelled, void *ctx)
{
    (void)ctx;
    if (!cancelled && !ov_active() && !ov_dialog_asking()) {
        notice_update_hide();
        ov_begin();
    }
    once_check();
}

bool start_gui_delay(int seconds)
{
    if (ov_active() || ov_dialog_asking() || long_active())
        return false;
    if (delay_is_ui())
        delay_cancel();
    if (delay_active())
        return false;
    notice_update_hide();
    return delay_start(D.hwnd, CLAMPI(seconds, 1, 60), true, gui_delay_done, NULL);
}

/* A capture's file in the folder path (made when it is not there, with the folders above it): path becomes the file,
 * named as the settings say, with ".png"; one of the same name gets a number, as a quick capture's does. at: the
 * middle of the capture on the screen. False when the name does not fit in MAX_PATH * 2 characters. */
bool folder_file(WCHAR *path, POINT at)
{
    WCHAR name[NAME_CAP];
    int n = lstrlenW(path);
    if (n && path[n - 1] == L'\\')
        path[--n] = 0;
    for (WCHAR *p = path + 1; p <= path + n; p++) /* each folder in turn, the last one too */
        if (*p == L'\\' || !*p) {
            WCHAR c = *p;
            *p = 0;
            CreateDirectoryW(path, NULL);
            *p = c;
        }
    int k = file_name(name, at);
    if (n + k + 9 > MAX_PATH * 2) /* the backslash, the name, "_99.png" and the 0 */
        return false;
    n += wsprintfW(path + n, L"\\%s", name);
    lstrcpyW(path + n, L".png");
    for (int i = 2; i < 100 && GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES; i++)
        wsprintfW(path + n, L"_%d.png", i);
    return true;
}

/* Did `capture` ask for outputs in place of the copy? */
static bool capture_asked(void) { return K.out[0] || K.clip || K.pin; }

/* The one place where a capture of `capture` ends, once it is off the screen: how (END_*), with the picture when it
 * was confirmed the way that copies (px, w by h). What was asked for comes out in place of the copy, and the caller
 * of `capture --wait` is told what came out. */
void capture_end(int how, const uint32_t *px, int w, int h)
{
    static const WCHAR *const kHow[] = {L"cancel", L"copy", L"pin", L"save", L"text", L"long"};
    if (K.phase == CAP_NONE)
        return;
    K.phase = CAP_NONE;
    K.how = how;
    bool asked = how == END_COPY && capture_asked();
    if (asked && px) {
        Img scaled = {0};
        bool rgba = K.rgba;
        if (K.max_width > 0 && w > K.max_width && img_create(&scaled, w, h)) {
            memcpy(scaled.px, px, (size_t)w * h * 4);
            if (rgba) {
                image_flatten_matte(scaled.px, w, w, h, 0xFFFFFFu);
                rgba = false;
            }
            if (img_scale_max_width(&scaled, K.max_width)) {
                px = scaled.px;
                w = scaled.w;
                h = scaled.h;
            } else {
                img_destroy(&scaled);
                rgba = K.rgba;
            }
        }
        Img im;
        if (K.out[0]) {
            lstrcpyW(K.file, K.out);
            K.saved = (!K.folder || folder_file(K.file, (POINT){(K.r.left + K.r.right) / 2, (K.r.top + K.r.bottom) / 2})) &&
                      (rgba ? image_save_rgba : image_save)(K.file, px, w, w, h);
        }
        if (K.clip)
            K.copied = (rgba ? clip_put_image_rgba : clip_put_image)(D.hwnd, px, w, w, h);
        if (K.pin && img_create(&im, w, h)) {
            memcpy(im.px, px, (size_t)w * h * 4);
            if (rgba)
                image_flatten_matte(im.px, w, w, h, 0xFFFFFFu);
            K.pinned = pin_add(&im, K.r.left, K.r.top, false);
        }
        img_destroy(&scaled);
    }
    if (!K.waiter)
        return;
    /* what had to come out did: each output asked for, else what the button used gives */
    bool file = asked ? K.out[0] != 0 : how == END_SAVE, clip = asked ? K.clip : how == END_COPY, pin = asked ? K.pin : how == END_PIN;
    bool ok = (!file || K.saved) && (!clip || K.copied) && (!pin || K.pinned);
    int code = how == END_CANCEL || (how == END_LONG && !K.saved && !K.copied && !K.pinned) ? EXIT_CANCELLED
               : ok ? EXIT_OK : EXIT_FAIL;
    int rw = (asked && px && w > 0) ? w : (int)(K.r.right - K.r.left);
    int rh = (asked && px && h > 0) ? h : (int)(K.r.bottom - K.r.top);
    WCHAR c = (WCHAR)(L'0' + code);
    Str s = {0};
    str_addn(&s, &c, 1);
    if (K.json) {
        str_addf(&s, L"{\"ok\":%s,", code == EXIT_OK ? L"true" : L"false");
        if (code != EXIT_OK)
            str_addf(&s, L"\"code\":%d,\"error\":\"%s\",", code, code == EXIT_CANCELLED ? L"cancelled" : L"failed");
        str_addf(&s, L"\"action\":\"%s\",\"x\":%d,\"y\":%d,\"width\":%d,\"height\":%d,\"file\":",
                 kHow[how], (int)K.r.left, (int)K.r.top, rw, rh);
        if (K.file[0])
            str_add_json(&s, K.file);
        else
            str_add(&s, L"null");
        str_addf(&s, L",\"saved\":%s,\"clipboard\":%s,\"pinned\":%s}\n", K.saved ? L"true" : L"false",
                 K.copied ? L"true" : L"false", K.pinned ? L"true" : L"false");
    } else if (how == END_CANCEL) {
        str_add(&s, T(CAP_CANCELLED));
    } else {
        if (how == END_LONG)
            str_add(&s, T(CAP_LONG));
        else
            str_addf(&s, T(CAP_SEL), rw, rh);
        if (how == END_TEXT)
            str_add(&s, T(CAP_TEXT));
        if (K.file[0])
            str_addf(&s, K.saved ? T(SAVED) : T(SAVE_FAILED), K.file);
        if (clip || K.copied)
            str_add(&s, K.copied ? T(COPIED) : T(COPY_FAILED));
        if (pin || K.pinned)
            str_add(&s, K.pinned ? T(PINNED) : T(PIN_FAILED));
    }
    COPYDATASTRUCT cd = {IPC_DONE, (DWORD)((s.n + 1) * sizeof(WCHAR)), s.p};
    /* a caller that is gone (Ctrl+C, its window closed) fails at once, one that hangs is not waited for long */
    if (s.p && IsWindow(K.waiter))
        SendMessageTimeoutW(K.waiter, WM_COPYDATA, (WPARAM)D.hwnd, (LPARAM)&cd, SMTO_ABORTIFHUNG, 1000, NULL);
    K.waiter = NULL;
    str_free(&s);
}

void capture_note(int how, const WCHAR *file, bool ok)
{
    LOGF("cap", "note how=%d ok=%d K.phase=%d", how, ok, K.phase);
    if (K.phase == CAP_NONE)
        return;
    if (how == END_LONG_DONE) {
        if (K.phase == CAP_LONG)
            capture_end(END_LONG, NULL, 0, 0);
        once_check();
        return;
    }
    if (how == END_LONG)
        K.phase = CAP_LONG;
    if (K.how != END_LONG) /* what a long screenshot gives is told with it */
        K.how = how;
    if (how == END_SAVE) {
        K.saved = ok;
        lstrcpynW(K.file, file, COUNTOF(K.file));
    } else if (how == END_COPY) {
        K.copied = ok;
    } else if (how == END_PIN) {
        K.pinned = ok;
    }
}

int pick_picked(uint32_t rgb, int sx, int sy)
{
    if (!PK.waiter)
        return 0;
    HWND waiter = PK.waiter;
    bool json = PK.json;
    PK.waiter = NULL;
    int r = (int)((rgb >> 16) & 255), g = (int)((rgb >> 8) & 255), b = (int)(rgb & 255);
    WCHAR hex[16];
    wsprintfW(hex, L"#%06X", (unsigned)(rgb & 0xFFFFFFu));
    WCHAR dec[32];
    wsprintfW(dec, L"%d, %d, %d", r, g, b);
    Str s = {0};
    WCHAR c = (WCHAR)(L'0' + EXIT_OK);
    str_addn(&s, &c, 1);
    if (json)
        str_addf(&s, L"{\"ok\":true,\"hex\":\"%s\",\"r\":%d,\"g\":%d,\"b\":%d,\"rgb\":\"%s\",\"x\":%d,\"y\":%d}\n",
                 hex, r, g, b, dec, sx, sy);
    else
        str_addf(&s, T(PICK_DONE), D.cfg.color_hex ? hex : dec, sx, sy);
    COPYDATASTRUCT cd = {IPC_DONE, (DWORD)((s.n + 1) * sizeof(WCHAR)), s.p};
    if (s.p && IsWindow(waiter))
        SendMessageTimeoutW(waiter, WM_COPYDATA, (WPARAM)D.hwnd, (LPARAM)&cd, SMTO_ABORTIFHUNG, 1000, NULL);
    str_free(&s);
    once_check();
    return 1;
}

/* ov_cancel, while the selection is still there. The end is told from the message loop, so the copy or the pin the
 * same message goes on to make is part of it; a long screenshot tells its own end. */
void capture_closing(void)
{
    if (PK.waiter) {
        HWND waiter = PK.waiter;
        bool json = PK.json;
        PK.waiter = NULL;
        Str s = {0};
        WCHAR c = (WCHAR)(L'0' + EXIT_CANCELLED);
        str_addn(&s, &c, 1);
        if (json)
            json_err(&s, EXIT_CANCELLED, L"cancelled", T(PICK_CANCELLED));
        else
            str_add(&s, T(PICK_CANCELLED));
        COPYDATASTRUCT cd = {IPC_DONE, (DWORD)((s.n + 1) * sizeof(WCHAR)), s.p};
        if (s.p && IsWindow(waiter))
            SendMessageTimeoutW(waiter, WM_COPYDATA, (WPARAM)D.hwnd, (LPARAM)&cd, SMTO_ABORTIFHUNG, 1000, NULL);
        str_free(&s);
        once_check();
    }
    const Shot *sh = (const Shot *)(O + OV_SHOT);
    const RECT *sel = (const RECT *)(O + OV_SEL);
    if (K.phase != CAP_OPEN && K.phase != CAP_LONG)
        return;
    SetRectEmpty(&K.r);
    if (*(int32_t *)(O + OV_PHASE) == PH_EDIT)
        SetRect(&K.r, sh->vx + sel->left, sh->vy + sel->top, sh->vx + sel->right, sh->vy + sel->bottom);
    if (K.phase == CAP_OPEN) {
        K.phase = CAP_CLOSED;
        PostMessageW(D.hwnd, WM_APP_CAPTURE_END, 0, 0);
    }
}

bool capture_copy(HWND owner, const uint32_t *px, int stride, int w, int h)
{
    bool rgba = ov_beautify_alpha();
    if (K.phase == CAP_OPEN && capture_asked()) {
        K.rgba = rgba;
        return true; /* capture_end, once the capture is gone */
    }
    bool ok = (rgba ? clip_put_image_rgba : clip_put_image)(owner, px, stride, w, h);
    capture_note(END_COPY, NULL, ok);
    return ok;
}

void capture_copied(const uint32_t *px, int w, int h, int x, int y)
{
    bool rgba = ov_beautify_alpha();
    if (K.phase != CAP_CLOSED || !capture_asked()) {
        also_save_ex(px, w, h, x, y, rgba);
        if (D.cfg.shelf_enabled && D.cfg.shelf_auto_capture && !D.once)
            shelf_add_maybe_rgba(px, w, w, h, rgba);
    }
    capture_end(END_COPY, px, w, h);
}

bool capture_pin(Img *img, int x, int y, bool at_cursor)
{
    if (img && img->px && ov_beautify_alpha())
        image_flatten_matte(img->px, img->w, img->w, img->h, 0xFFFFFFu);
    bool ok = pin_add(img, x, y, at_cursor);
    capture_note(END_PIN, NULL, ok);
    return ok;
}

bool capture_saved(const WCHAR *path, const uint32_t *px, int stride, int w, int h)
{
    bool rgba = ov_beautify_alpha();
    bool ok = (rgba ? image_save_rgba : image_save)(path, px, stride, w, h);
    if (ok && D.cfg.shelf_enabled && D.cfg.shelf_auto_capture && !D.once)
        shelf_add_maybe_rgba(px, stride, w, h, rgba);
    capture_note(END_SAVE, path, ok);
    return ok;
}

/* ---- a once process & auto-update coordination --------------------------------------------- */

/* Something a once process waited for may be over: the capture (with its save dialog or long screenshot), a pin, the
 * preferences window, the start of a helper that writes a file. Asked from the events that end each of them, and
 * answered from the message loop (WM_APP_CAPTURE_END), where nothing is half done. Nothing looks while it waits. */
void once_check(void)
{
    if (D.once)
        PostMessageW(D.hwnd, WM_APP_CAPTURE_END, 1, 0);
}

/* Is anything left? */
bool once_busy(void)
{
    return K.phase != CAP_NONE || ov_active() || delay_active() || scroll_edit_active() || pin_count() || D.settings || D.helpers || g_rec_busy;
}

void update_schedule(const Config *c)
{
    bool check = !D.once && c->auto_update;
    if (check && !D.update_timer) {
        D.update_timer = SetTimer(D.hwnd, TIMER_UPDATE, UPDATE_FIRST_MS, NULL) != 0;
    } else if (!check && D.update_timer) {
        KillTimer(D.hwnd, TIMER_UPDATE);
        D.update_timer = false;
    }
    if (D.update_avail[0] && (!check || !lstrcmpW(D.update_avail, c->skip_update))) {
        notice_update_hide();
        D.update_announced[0] = 0;
        D.update_avail[0] = 0;
        D.update_card_pending = false;
    }
    if (!c->auto_install || !D.update_avail[0] || D.update_auto_running) {
        D.update_auto_pending = false;
        if (!D.update_card_pending)
            KillTimer(D.hwnd, TIMER_UPDATE_IDLE);
    } else if (!D.update_auto_pending && lstrcmpW(D.update_avail, D.update_auto_failed)) {
        D.update_auto_pending = true;
        SetTimer(D.hwnd, TIMER_UPDATE_IDLE, 30000, NULL);
    }
}

#ifndef UPDATE_FULLSCREEN_ACTIVE
static bool update_fullscreen_active(void)
{
    HWND w = GetForegroundWindow();
    if (!w || !IsWindowVisible(w) || IsIconic(w))
        return false;
    RECT r;
    MONITORINFO mi = {sizeof mi};
    WCHAR cls[32];
    DWORD pid = 0, shell = 0;
    GetWindowThreadProcessId(w, &pid);
    GetWindowThreadProcessId(GetShellWindow(), &shell);
    if (pid == shell || (GetWindowLongW(w, GWL_STYLE) & WS_MAXIMIZE) ||
        (GetWindowLongW(w, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) || !GetClassNameW(w, cls, COUNTOF(cls)) ||
        !lstrcmpW(cls, L"Windows.UI.Core.CoreWindow") || !GetClientRect(w, &r) ||
        !GetMonitorInfoW(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), &mi))
        return false;
    MapWindowPoints(w, NULL, (POINT *)&r, 2);
    return r.left <= mi.rcMonitor.left && r.top <= mi.rcMonitor.top && r.right >= mi.rcMonitor.right &&
           r.bottom >= mi.rcMonitor.bottom;
}
#else
#define update_fullscreen_active() UPDATE_FULLSCREEN_ACTIVE()
#endif

bool update_is_idle(bool check_input)
{
    if (once_busy() || ov_dialog_asking() || FindWindowW(L"Mica.long", NULL))
        return false;
    if (check_input) {
        LASTINPUTINFO li = {sizeof li};
        if (GetLastInputInfo(&li) && (DWORD)(GetTickCount() - li.dwTime) < 10000)
            return false;
    }
    return true;
}

static void update_show_card(const WCHAR *tag)
{
    if (!lstrcmpW(tag, D.update_announced))
        return;
    if (ov_active() || delay_active() || g_rec_busy || ov_dialog_asking() || update_fullscreen_active()) {
        D.update_card_pending = true;
        SetTimer(D.hwnd, TIMER_UPDATE_IDLE, 5000, NULL);
        return;
    }
    D.update_card_pending = false;
    lstrcpyW(D.update_announced, tag);
    notice_update(tag, D.hwnd);
}

void update_auto_failed(const WCHAR *tag)
{
    D.update_auto_running = false;
    if (!D.update_avail[0] || lstrcmpW(tag, D.update_avail)) {
        update_schedule(&D.cfg);
        return;
    }
    D.update_auto_pending = false;
    /* One early recheck per release; persistent failures fall back to the regular interval. */
    bool first = lstrcmpW(D.update_avail, D.update_auto_failed) != 0;
    if (first && D.update_timer && D.cfg.auto_install)
        SetTimer(D.hwnd, TIMER_UPDATE, UPDATE_RETRY_MS, NULL);
    lstrcpyW(D.update_auto_failed, D.update_avail);
    LOGF("update", "auto failed tag=%S first=%d", D.update_avail, first);
    update_show_card(D.update_avail);
}

static void update_start_auto(void)
{
    WCHAR args[64];
    wsprintfW(args, L" --update-auto %s", D.update_avail);
    D.update_auto_pending = false;
    D.update_auto_running = run_helper(args, true);
    if (!D.update_auto_running)
        update_auto_failed(D.update_avail);
    else
        LOGF("update", "auto started tag=%S", D.update_avail);
}

void update_notify(const WCHAR *tag)
{
    if (D.once || !D.cfg.auto_update)
        return; /* disabled while the check was in flight */
    for (const WCHAR *p = tag; *p; p++)
        if (!((*p >= L'0' && *p <= L'9') || (*p >= L'a' && *p <= L'z') || (*p >= L'A' && *p <= L'Z') || *p == L'.' ||
              *p == L'-' || *p == L'_'))
            return;
    if (!*tag || lstrlenW(tag) >= COUNTOF(D.update_avail) || version_cmp(tag, MICA_VERSION) <= 0)
        return;
    if (!lstrcmpW(tag, D.cfg.skip_update))
        return;
    lstrcpyW(D.update_avail, tag);
    tray_refresh_tip();
    LOGF("update", "available tag=%S auto=%d", tag, D.cfg.auto_install);
    if (D.cfg.auto_install) {
        if (D.update_auto_running)
            return;
        if (update_is_idle(true)) {
            update_start_auto();
            return;
        }
        D.update_auto_pending = true;
        SetTimer(D.hwnd, TIMER_UPDATE_IDLE, 30000, NULL);
        if (!pin_count())
            return;
    }
    update_show_card(tag);
}

void update_idle_tick(void)
{
    if (D.update_auto_pending && !D.once && D.cfg.auto_install && D.cfg.auto_update && D.update_avail[0] &&
        !D.update_auto_running) {
        if (update_is_idle(true)) {
            D.update_card_pending = false;
            update_start_auto();
            if (!D.update_card_pending)
                KillTimer(D.hwnd, TIMER_UPDATE_IDLE);
            return;
        }
    } else {
        D.update_auto_pending = false;
    }
    if (D.update_card_pending && D.update_avail[0] && lstrcmpW(D.update_avail, D.cfg.skip_update) != 0 &&
        lstrcmpW(D.update_avail, D.update_announced) != 0) {
        if (!ov_active() && !delay_active() && !g_rec_busy && !ov_dialog_asking() && !update_fullscreen_active()) {
            D.update_card_pending = false;
            lstrcpyW(D.update_announced, D.update_avail);
            notice_update(D.update_avail, D.hwnd);
        }
    } else {
        D.update_card_pending = false;
    }
    if (!D.update_auto_pending && !D.update_card_pending)
        KillTimer(D.hwnd, TIMER_UPDATE_IDLE);
}

void update_action(WPARAM wp)
{
    if (wp == UPD_ACT_INSTALL) {
        notice_update_hide();
        settings_open(L"update-install");
    } else if (wp == UPD_ACT_SKIP && D.update_avail[0]) {
        lstrcpynW(D.cfg.skip_update, D.update_avail, COUNTOF(D.cfg.skip_update));
        config_set_skip_update(D.cfg.skip_update);
        D.update_avail[0] = 0;
        D.update_announced[0] = 0;
        D.update_card_pending = false;
        D.update_auto_pending = false;
        tray_refresh_tip();
    }
}

/* ---- recording: the selection, into an MP4 through a helper ---------------------------------- */

/* What the thread that starts the recorder is given. The name and the folder come from the
 * window thread, so that the settings are read where they are changed. */
typedef struct {
    int x, y, w, h;
    int format;
    POINT at;
    WCHAR name[NAME_CAP];
    WCHAR dir[MAX_PATH];
} RecStart;

/* What that thread tells the window thread when the helper has ended. */
typedef struct {
    int code;
    int duration_ms;
    bool copied;
    POINT at;
    WCHAR path[2 * MAX_PATH];
} RecDone;

/* The file's path: in the folder chosen for it, on the desktop when there is none; a second
 * recording in the same second gets a number. The folder is made when it is gone. */
static bool rec_path(const RecStart *rs, WCHAR *path, int cap)
{
    WCHAR dir[MAX_PATH];
    if (rs->dir[0])
        lstrcpynW(dir, rs->dir, COUNTOF(dir));
    else if (!shell_folder(CSIDL_DESKTOPDIRECTORY, dir))
        return false;
    CreateDirectoryW(dir, NULL);
    int n = wsprintfW(path, L"%s\\%s", dir, rs->name);
    if (n <= 0 || n + 10 >= cap)
        return false;
    lstrcpynW(path + n, L".mp4", cap - n);
    for (int k = 2; k < 100; k++) {
        if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES)
            return true;
        wsprintfW(path + n, L"_%d.mp4", k);
    }
    return false;
}

/* Starting the helper takes some milliseconds, and a folder on a network can take more:
 * neither happens in the window thread. The helper is a process, so its DXGI and Media
 * Foundation DLLs never enter this one. */
static DWORD WINAPI rec_start_thread(void *arg)
{
    RecStart *rs = arg;
    WCHAR exe[MAX_PATH], path[2 * MAX_PATH] = L"", cmd[1024];
    bool ok = rec_path(rs, path, COUNTOF(path)) && helper_exe(L"--record", exe, COUNTOF(exe));
    if (ok) {
        wsprintfW(cmd, L"\"%s\" --record %d %d %d %d \"%s\" %s", exe, rs->x, rs->y, rs->w, rs->h, path,
                  rs->format == REC_FMT_GIF ? L"gif" : L"mp4");
        SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
        HANDLE rd = NULL, wr = NULL;
        bool has_pipe = CreatePipe(&rd, &wr, &sa, 0) != 0;
        if (has_pipe)
            SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
        STARTUPINFOW si = {sizeof si};
        PROCESS_INFORMATION pi;
        si.dwFlags = STARTF_FORCEOFFFEEDBACK | (has_pipe ? STARTF_USESTDHANDLES : 0);
        if (has_pipe)
            si.hStdOutput = wr;
        ok = has_pipe ? spawn_inheriting(exe, cmd, &si, &wr, 1, &pi)
                      : (CreateProcessW(exe, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi) != 0);
        if (wr)
            CloseHandle(wr);
        if (ok) {
            CloseHandle(pi.hThread);
            WCHAR out_buf[2 * MAX_PATH + 32] = L"";
            int dur_ms = 0;
            if (rd) {
                DWORD total = 0, got = 0;
                while (total + sizeof(WCHAR) < sizeof(out_buf) &&
                       ReadFile(rd, (uint8_t *)out_buf + total, (DWORD)(sizeof(out_buf) - sizeof(WCHAR) - total), &got, NULL) &&
                       got > 0)
                    total += got;
                out_buf[total / sizeof(WCHAR)] = 0;
                CloseHandle(rd);
                WCHAR *nl = wcschr(out_buf, L'\n');
                if (nl) *nl = 0;
                WCHAR *tab = wcschr(out_buf, L'\t');
                if (tab) {
                    *tab++ = 0;
                    while (*tab >= L'0' && *tab <= L'9')
                        dur_ms = dur_ms * 10 + (*tab++ - L'0');
                }
                if (out_buf[0])
                    lstrcpynW(path, out_buf, COUNTOF(path));
            }
            WaitForSingleObject(pi.hProcess, INFINITE);
            DWORD code = 1;
            GetExitCodeProcess(pi.hProcess, &code);
            CloseHandle(pi.hProcess);
            /* The helper can switch formats before recording. Copy only its confirmed output. */
            bool copied = code == EXIT_OK && out_buf[0] && clip_put_file(D.hwnd, path);
            LOGF("rec", "exit=%lu copied=%d", (unsigned long)code, copied);
            RecDone *d = mem_alloc(sizeof *d);
            if (d) {
                d->code = (int)code;
                d->duration_ms = dur_ms;
                d->copied = copied;
                d->at = rs->at;
                lstrcpynW(d->path, path, COUNTOF(d->path));
            }
            if (!PostMessageW(D.hwnd, WM_APP_REC_DONE, 0, (LPARAM)d) && d) /* without d too: the recording is over */
                mem_free(d);
            mem_free(rs);
            return 0;
        }
        if (rd)
            CloseHandle(rd);
    }
    mem_free(rs);
    PostMessageW(D.hwnd, WM_APP_REC_DONE, 1, 0);
    return 0;
}

/* Called by the capture overlay (ov_show.S) with the selection in screen coordinates. */
static void record_start(int x, int y, int w, int h, int format)
{
    POINT at = {x + w / 2, y + h / 2};
    if (w < 2 || h < 2)
        return;
    if (InterlockedExchange(&g_rec_busy, 1)) { /* one recording at a time */
        notice_corner(T(REC_BUSY), L"", at, 2000);
        return;
    }
    RecStart *rs = mem_alloc(sizeof *rs);
    if (!rs) {
        InterlockedExchange(&g_rec_busy, 0);
        notice_corner(T(REC_FAILED), L"", at, 4000);
        return;
    }
    rs->x = x, rs->y = y, rs->w = w, rs->h = h;
    rs->format = format;
    rs->at = at;
    file_name(rs->name, at);
    lstrcpynW(rs->dir, D.cfg.rec_dir[0] ? D.cfg.rec_dir : D.cfg.save_dir, COUNTOF(rs->dir));
    if (!rs->dir[0])
        config_default_dir(true, true, rs->dir);
    HANDLE th = CreateThread(NULL, 0, rec_start_thread, rs, 0, NULL);
    if (th) {
        CloseHandle(th);
        return;
    }
    mem_free(rs);
    InterlockedExchange(&g_rec_busy, 0);
    notice_corner(T(REC_FAILED), L"", at, 4000);
}

void record_begin(int x, int y, int w, int h) { record_start(x, y, w, h, REC_FMT_MP4); }

void record_begin_gif(int x, int y, int w, int h) { record_start(x, y, w, h, REC_FMT_GIF); }

/* WM_APP_REC_DONE: a recording is over (its file and where to say so in d), or it could not start (failed). */
void rec_message(WPARAM failed, LPARAM lp)
{
    RecDone *d = (RecDone *)lp;
    if (failed) {
        POINT at = {0, 0};
        GetCursorPos(&at);
        notice_corner(T(REC_FAILED), L"", at, 4000);
    } else if (d) {
        if (d->code == 0) {
            notice_record_saved(d->path, d->duration_ms, d->at, d->copied);
        } else if (d->code != EXIT_CANCELLED) {
            DeleteFileW(d->path); /* a helper that crashed can leave it half written */
            notice_corner(T(REC_FAILED), L"", d->at, 4000);
        }
        mem_free(d);
    }
    if (D.once && (failed || d)) /* a once process: the notice is seen before the process goes */
        notice_wait();
    InterlockedExchange(&g_rec_busy, 0);
    once_check();
}
