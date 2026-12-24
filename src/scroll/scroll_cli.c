/* Headless CLI auto-scroll helper (`Mica.exe --scroll-cli`). */
#include "scroll/scroll_internal.h"
#include "shared/platform.h"
#include "image/image.h"
#include "core/lang.h"

static void scroll_write_utf8(const WCHAR *p, int len)
{
    if (!p || len <= 0)
        return;
    int n = WideCharToMultiByte(CP_UTF8, 0, p, len, NULL, 0, NULL, NULL);
    char *u = n > 0 ? mem_alloc((size_t)n + 1) : NULL;
    DWORD wr;
    if (u) {
        WideCharToMultiByte(CP_UTF8, 0, p, len, u, n, NULL, NULL);
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), u, (DWORD)n, &wr, NULL);
        mem_free(u);
    }
}

static void scroll_cli_err(bool json, int code, const WCHAR *kind, const WCHAR *msg)
{
    if (!json) {
        if (msg && *msg)
            scroll_write_utf8(msg, lstrlenW(msg));
        return;
    }
    Str clean = {0}, j = {0};
    int mlen = msg ? lstrlenW(msg) : 0;
    while (mlen > 0 && (msg[mlen - 1] == L'\n' || msg[mlen - 1] == L'\r'))
        mlen--;
    if (mlen > 0)
        str_addn(&clean, msg, mlen);
    str_addf(&j, L"{\"ok\":false,\"code\":%d,\"error\":", code);
    str_add_json(&j, kind);
    str_add(&j, L",\"message\":");
    str_add_json(&j, clean.p ? clean.p : L"");
    str_add(&j, L"}\n");
    scroll_write_utf8(j.p, j.n);
    str_free(&clean);
    str_free(&j);
}

static int scroll_parse_int(const WCHAR *s, bool *ok_out)
{
    if (!s || !*s) {
        if (ok_out) *ok_out = false;
        return 0;
    }
    int sign = 1;
    if (*s == L'-') {
        sign = -1;
        s++;
    }
    if (!*s) {
        if (ok_out) *ok_out = false;
        return 0;
    }
    long long v = 0;
    while (*s) {
        if (*s < L'0' || *s > L'9' || v > 10000000LL) {
            if (ok_out) *ok_out = false;
            return 0;
        }
        v = v * 10 + (*s++ - L'0');
    }
    if (ok_out) *ok_out = true;
    return (int)(v * sign);
}

/* The helper receives the resolved root as fixed-width hexadecimal (%p), including NULL. */
static bool scroll_parse_target(const WCHAR *s, HWND *out)
{
    uintptr_t v = 0;
    if (lstrlenW(s) != 2 * sizeof(uintptr_t))
        return false;
    for (; *s; s++) {
        unsigned d = *s >= L'0' && *s <= L'9' ? (unsigned)(*s - L'0') :
                     *s >= L'A' && *s <= L'F' ? (unsigned)(*s - L'A' + 10) : 16;
        if (d >= 16)
            return false;
        v = (v << 4) | d;
    }
    *out = (HWND)v;
    return true;
}

#ifndef PW_RENDERFULLCONTENT
#define PW_RENDERFULLCONTENT 0x00000002u
#endif

typedef struct {
    bool window_mode;
    HWND root;
    RECT bounds; /* of root */
    Img buf;     /* all of it, when that is more than is read */
} ScrollGrab;

/* Find the deepest visible, enabled child at screen_pt inside root without relying on screen Z-order. */
static HWND scroll_child_at(HWND root, POINT screen_pt)
{
    HWND cur = root;
    for (int depth = 0; depth < 64; depth++) {
        POINT cpt = screen_pt;
        if (!ScreenToClient(cur, &cpt))
            break;
        HWND child = ChildWindowFromPointEx(cur, cpt, CWP_SKIPINVISIBLE | CWP_SKIPDISABLED | CWP_SKIPTRANSPARENT);
        if (!child || child == cur)
            break;
        cur = child;
    }
    return cur;
}

/* Keep the target stationary and unminimized without requiring foreground focus; screen mode also checks occlusion. */
static bool scroll_target_ready(bool window_mode, HWND target, HWND root, POINT pt, const RECT *bounds)
{
    RECT now;
    if (!IsWindow(target) || !IsWindow(root) || !IsWindowVisible(root) || IsIconic(root) ||
        !GetWindowRect(root, &now) || !EqualRect(&now, bounds))
        return false;
    return window_mode || GetAncestor(WindowFromPoint(pt), GA_ROOT) == root;
}

static bool scroll_cli_grab(const ScrollGrab *sg)
{
    if (!sg->window_mode)
        return scroll_grab();
    RECT at;
    Img *im = scroll_frame(&at);
    HDC dst = sg->buf.px ? sg->buf.dc : im->dc;
    BOOL ok = PrintWindow(sg->root, dst, PW_RENDERFULLCONTENT);
    if (!ok)
        ok = PrintWindow(sg->root, dst, 0);
    if (!ok)
        return false;
    GdiFlush();
    const Img *from = sg->buf.px ? &sg->buf : im;
    int left = sg->buf.px ? at.left - sg->bounds.left : 0, top = sg->buf.px ? at.top - sg->bounds.top : 0;
    for (int y = 0; y < im->h; y++) {
        const uint32_t *src = from->px + (size_t)(top + y) * from->w + left;
        uint32_t *out = im->px + (size_t)y * im->w;
        for (int x = 0; x < im->w; x++)
            out[x] = src[x] | 0xFF000000u;
    }
    scroll_frame_done();
    return true;
}

/* Get ready to stitch L.rc. Sideways the page around it helps, which only a window read by itself
 * shows for certain: on the screen something else may stand there. */
static bool scroll_cli_open(ScrollGrab *sg, bool across)
{
    if (!scroll_stitch_start(L.rc.right - L.rc.left, L.rc.bottom - L.rc.top))
        return false;
    if (across) {
        scroll_track_open(sg->window_mode ? rect_isect(scroll_track_area(), sg->bounds) : L.rc);
        if (!scroll_stitch_across())
            return false;
    }
    RECT at;
    scroll_frame(&at);
    return !sg->window_mode || rect_eq(&at, &sg->bounds) ||
           img_create(&sg->buf, sg->bounds.right - sg->bounds.left, sg->bounds.bottom - sg->bounds.top);
}

static void scroll_cli_cleanup(ScrollGrab *sg)
{
    img_destroy(&sg->buf);
    scroll_stitch_free();
}

/* Mica.exe --scroll-cli x y w h sx sy steps wheel delay_ms max_h max_w timeout_s out root [--horizontal] [--json] */
int scroll_cli_main(int argc, WCHAR **argv)
{
    bool json = false, across = false, known = argc >= 16;
    for (int i = 16; i < argc; i++) {
        if (arg_eq(argv[i], L"--json"))
            json = true;
        else if (arg_eq(argv[i], L"--horizontal"))
            across = true;
        else
            known = false;
    }
    if (!known) {
        scroll_cli_err(json, EXIT_USAGE, L"usage", L"Invalid --scroll-cli arguments\n");
        return EXIT_USAGE;
    }
    bool okp = true;
    int x = scroll_parse_int(argv[2], &okp); if (!okp) goto bad_usage;
    int y = scroll_parse_int(argv[3], &okp); if (!okp) goto bad_usage;
    int w = scroll_parse_int(argv[4], &okp); if (!okp) goto bad_usage;
    int h = scroll_parse_int(argv[5], &okp); if (!okp) goto bad_usage;
    int sx = scroll_parse_int(argv[6], &okp); if (!okp) goto bad_usage;
    int sy = scroll_parse_int(argv[7], &okp); if (!okp) goto bad_usage;
    int max_steps = scroll_parse_int(argv[8], &okp); if (!okp) goto bad_usage;
    int wheel = scroll_parse_int(argv[9], &okp); if (!okp) goto bad_usage;
    int delay_ms = scroll_parse_int(argv[10], &okp); if (!okp) goto bad_usage;
    int max_height = scroll_parse_int(argv[11], &okp); if (!okp) goto bad_usage;
    int max_width = scroll_parse_int(argv[12], &okp); if (!okp) goto bad_usage;
    int timeout_s = scroll_parse_int(argv[13], &okp); if (!okp) goto bad_usage;
    const WCHAR *out_path = argv[14];
    HWND expected_root;
    if (!scroll_parse_target(argv[15], &expected_root))
        goto bad_usage;

    if (w < 32 || h < 32) {
        scroll_cli_err(json, EXIT_USAGE, L"scroll_small", T(ERR_SCROLL_SMALL));
        return EXIT_USAGE;
    }
    if (max_steps < 1 || max_steps > 500 || wheel == 0 || wheel < -50 || wheel > 50 ||
        delay_ms < 50 || delay_ms > 5000 || max_height < 0 || max_width < 0 ||
        timeout_s < 1 || timeout_s > 300 || !out_path || !*out_path) {
bad_usage:
        scroll_cli_err(json, EXIT_USAGE, L"usage", L"Invalid --scroll-cli parameters\n");
        return EXIT_USAGE;
    }

    bool window_mode = expected_root != NULL;
    RECT rc = {x, y, x + w, y + h};
    RECT bounds;
    HWND root = NULL, target = NULL;
    POINT pt = {sx, sy};
    if (window_mode) {
        root = GetAncestor(expected_root, GA_ROOT);
        if (!root)
            root = expected_root;
        if (!IsWindow(root) || !IsWindowVisible(root) || IsIconic(root) || !GetWindowRect(root, &bounds)) {
            scroll_cli_err(json, EXIT_FAIL, L"scroll_target_changed", T(ERR_SCROLL_TARGET));
            return EXIT_FAIL;
        }
        rc = rect_isect(rc, bounds);
        w = (int)(rc.right - rc.left);
        h = (int)(rc.bottom - rc.top);
        if (w < 32 || h < 32) {
            scroll_cli_err(json, EXIT_FAIL, L"scroll_target_changed", T(ERR_SCROLL_TARGET));
            return EXIT_FAIL;
        }
        if (!PtInRect(&rc, pt) || sx < -32768 || sx > 32767 || sy < -32768 || sy > 32767) {
            scroll_cli_err(json, EXIT_USAGE, L"scroll_point", T(ERR_SCROLL_POINT));
            return EXIT_USAGE;
        }
        target = scroll_child_at(root, pt);
        if (!target || !scroll_target_ready(true, target, root, pt, &bounds)) {
            scroll_cli_err(json, EXIT_FAIL, L"scroll_target_changed", T(ERR_SCROLL_TARGET));
            return EXIT_FAIL;
        }
    } else {
        MONITORINFO mi = {sizeof mi};
        GetMonitorInfoW(MonitorFromRect(&rc, MONITOR_DEFAULTTONEAREST), &mi);
        rc = rect_isect(rc, mi.rcMonitor);
        w = (int)(rc.right - rc.left);
        h = (int)(rc.bottom - rc.top);
        if (w < 32 || h < 32) {
            scroll_cli_err(json, EXIT_FAIL, L"off_screen", T(CAP_OUTSIDE));
            return EXIT_FAIL;
        }
        if (!PtInRect(&rc, pt) || sx < -32768 || sx > 32767 || sy < -32768 || sy > 32767) {
            scroll_cli_err(json, EXIT_USAGE, L"scroll_point", T(ERR_SCROLL_POINT));
            return EXIT_USAGE;
        }
        target = WindowFromPoint(pt);
        root = GetAncestor(target, GA_ROOT);
        if (!target || !root || !GetWindowRect(root, &bounds) ||
            !scroll_target_ready(false, target, root, pt, &bounds)) {
            scroll_cli_err(json, EXIT_FAIL, L"scroll_target_changed", T(ERR_SCROLL_TARGET));
            return EXIT_FAIL;
        }
    }

    ScrollGrab sg = {0};
    sg.window_mode = window_mode;
    sg.root = root;
    sg.bounds = bounds;
    memset(&L, 0, sizeof L);
    L.rc = rc;
    if (!scroll_cli_open(&sg, across)) {
        scroll_cli_cleanup(&sg);
        scroll_cli_err(json, EXIT_FAIL, L"no_memory", T(NO_MEMORY));
        return EXIT_FAIL;
    }
    /* One limit ends the scrolling, the other is what the finished picture is scaled down to. */
    int longest = across ? max_width : max_height, thickest = across ? max_height : max_width;
    const WCHAR *at_limit = across ? L"max_width" : L"max_height";
    if (longest > 0)
        L.max_rows = MAXI(L.h, MINI(L.max_rows, longest));
    /* A negative wheel goes on through the page either way; sideways the message counts the other way. */
    UINT wheel_msg = across ? WM_MOUSEHWHEEL : WM_MOUSEWHEEL;
    int notches = across ? -wheel : wheel;

    if (!scroll_cli_grab(&sg)) {
        scroll_cli_cleanup(&sg);
        scroll_cli_err(json, EXIT_FAIL, L"scroll_failed", T(CAP_FAILED));
        return EXIT_FAIL;
    }
    scroll_stitch_frame();

    ULONGLONG t0 = GetTickCount64();
    int steps_done = 0, unchanged = 0;
    const WCHAR *error = NULL, *message = NULL;
    const WCHAR *stop_reason = L"max_steps";

    for (int step = 0; step < max_steps; step++) {
        if (L.rows >= L.max_rows) {
            stop_reason = at_limit;
            break;
        }
        if ((GetTickCount64() - t0) >= (ULONGLONG)timeout_s * 1000ull) {
            stop_reason = L"timeout";
            break;
        }
        if (!scroll_target_ready(window_mode, target, root, pt, &bounds)) {
            error = L"scroll_target_changed";
            message = T(ERR_SCROLL_TARGET);
            break;
        }
        DWORD_PTR result;
        if (!SendMessageTimeoutW(target, wheel_msg, MAKEWPARAM(0, notches * WHEEL_DELTA),
                                 MAKELPARAM(sx, sy), SMTO_ABORTIFHUNG | SMTO_BLOCK, 200, &result)) {
            error = L"scroll_input_failed";
            message = T(ERR_SCROLL_INPUT);
            break;
        }
        steps_done++;
        Sleep((DWORD)delay_ms);
        if (!scroll_target_ready(window_mode, target, root, pt, &bounds)) {
            error = L"scroll_target_changed";
            message = T(ERR_SCROLL_TARGET);
            break;
        }
        if (!scroll_cli_grab(&sg)) {
            error = L"scroll_failed";
            message = T(CAP_FAILED);
            break;
        }
        int prev_pos = L.pos;
        scroll_stitch_frame();
        if (L.lost) {
            error = L"scroll_lost";
            message = T(ERR_SCROLL_LOST);
            break;
        }
        if (L.pos == prev_pos) {
            if (++unchanged >= 3) {
                stop_reason = across ? L"right_reached" : L"bottom_reached";
                break;
            }
        } else {
            unchanged = 0;
        }
        if (L.rows >= L.max_rows) {
            stop_reason = at_limit;
            break;
        }
        if ((GetTickCount64() - t0) >= (ULONGLONG)timeout_s * 1000ull) {
            stop_reason = L"timeout";
            break;
        }
    }
    if (error) {
        scroll_cli_cleanup(&sg);
        scroll_cli_err(json, EXIT_FAIL, error, message);
        return EXIT_FAIL;
    }

    scroll_stitch_finish();
    if (L.rows <= L.h) {
        scroll_cli_cleanup(&sg);
        scroll_cli_err(json, EXIT_FAIL, L"scroll_no_progress", T(ERR_SCROLL_PROGRESS));
        return EXIT_FAIL;
    }
    int out_w, out_h;
    uint32_t *px = scroll_picture(&out_w, &out_h);
    if (!px) {
        scroll_cli_cleanup(&sg);
        scroll_cli_err(json, EXIT_FAIL, L"no_memory", T(NO_MEMORY));
        return EXIT_FAIL;
    }

    size_t npx = (size_t)out_w * (size_t)out_h;
    for (size_t i = 0; i < npx; i++)
        px[i] |= 0xFF000000u;

    int save_w = out_w, save_h = out_h;
    bool saved = false;
    int thick = across ? out_h : out_w;
    if (thickest > 0 && thick > thickest) {
        int sw = across ? MAXI(1, (int)((int64_t)out_w * thickest / out_h)) : thickest;
        int sh = across ? thickest : MAXI(1, (int)((int64_t)out_h * thickest / out_w));
        Img scaled = {0};
        if (img_create(&scaled, sw, sh)) {
            BITMAPINFO bmi = {0};
            bmi.bmiHeader.biSize = sizeof bmi.bmiHeader;
            bmi.bmiHeader.biWidth = out_w;
            bmi.bmiHeader.biHeight = -out_h;
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;
            SetStretchBltMode(scaled.dc, HALFTONE);
            SetBrushOrgEx(scaled.dc, 0, 0, NULL);
            StretchDIBits(scaled.dc, 0, 0, sw, sh, 0, 0, out_w, out_h, px, &bmi, DIB_RGB_COLORS, SRCCOPY);
            GdiFlush();
            size_t snpx = (size_t)sw * (size_t)sh;
            for (size_t i = 0; i < snpx; i++)
                scaled.px[i] |= 0xFF000000u;
            saved = image_save(out_path, scaled.px, sw, sw, sh);
            img_destroy(&scaled);
            if (saved) {
                save_w = sw;
                save_h = sh;
            }
        }
    } else {
        saved = image_save(out_path, px, out_w, out_w, out_h);
    }
    if (px != L.canvas)
        mem_release(px, npx * 4);
    scroll_cli_cleanup(&sg);

    if (!saved) {
        Str msg = {0};
        str_addf(&msg, T(SAVE_FAILED), out_path);
        scroll_cli_err(json, EXIT_FAIL, L"save_failed", msg.p ? msg.p : L"");
        str_free(&msg);
        return EXIT_FAIL;
    }
    if (json) {
        Str j = {0};
        str_add(&j, L"{\"ok\":true,\"path\":");
        str_add_json(&j, out_path);
        str_addf(&j, L",\"width\":%d,\"height\":%d,\"steps\":%d,\"stop_reason\":", save_w, save_h, steps_done);
        str_add_json(&j, stop_reason);
        str_add(&j, L",\"lost\":false}\n");
        scroll_write_utf8(j.p, j.n);
        str_free(&j);
    } else {
        Str m = {0};
        str_addf(&m, T(SCROLL_DONE), save_w, save_h, steps_done, out_path);
        scroll_write_utf8(m.p, m.n);
        str_free(&m);
    }
    return EXIT_OK;
}
