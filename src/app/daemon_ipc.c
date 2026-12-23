/* Daemon IPC command handlers (cmd_start/capture/clipboard/pin/run) and WM_COPYDATA dispatch. */
#include "app/daemon_internal.h"
#include "capture/delay.h"
#include "capture/shot.h"
#include "image/image.h"
#include "shared/beautify/beautify.h"
#include "core/lang.h"
#include "ocr/ocr.h"
#include "overlay/overlay.h"
#include "pin/pin.h"
#include "ruler/ruler_win.h"
#include "scroll/scroll.h"
#include "settings/settings.h"
#include "translate/translate.h"
#include "ui/notice.h"

HeadlessDelayCtx HD;

bool img_scale_max_width(Img *im, int max_w)
{
    if (max_w <= 0 || im->w <= max_w)
        return true;
    int nw = max_w;
    int nh = MAXI(1, (int)(((long long)im->h * nw + im->w / 2) / im->w));
    Img dst;
    if (!img_create(&dst, nw, nh))
        return false;
    SetStretchBltMode(dst.dc, HALFTONE);
    SetBrushOrgEx(dst.dc, 0, 0, NULL);
    BOOL ok = StretchBlt(dst.dc, 0, 0, nw, nh, im->dc, 0, 0, im->w, im->h, SRCCOPY);
    GdiFlush();
    if (!ok) {
        img_destroy(&dst);
        return false;
    }
    size_t total = (size_t)nw * (size_t)nh;
    for (size_t i = 0; i < total; i++)
        dst.px[i] |= 0xFF000000u;
    img_destroy(im);
    *im = dst;
    return true;
}

static int cmd_start(int argc, WCHAR **argv, bool json, Str *out)
{
    static const WCHAR *flags[] = {L"--json", L"--gdi", L"--dxgi", NULL};
    StartOpts so;
    if (!args_valid(argc, argv, flags, kHkOpts + 1, 0, out) || !start_opts_parse(argc, argv, &so, out))
        return EXIT_USAGE;
    apply_start(&so);
    if (json)
        status_json(out);
    else
        status_text(out);
    return hotkeys_ok() ? EXIT_OK : EXIT_HOTKEY;
}

static int capture_now(RECT sr, WCHAR *path, bool folder, bool clip, bool pin, int max_width,
                       const BeautifyPrefs *bp, bool json, Str *out)
{
    Shot sh;
    if (!shot_take_in(&sh, &sr)) { /* only the monitors that meet sr */
        str_add(out, T(CAP_FAILED));
        return EXIT_FAIL;
    }
    RECT vs = {sh.vx, sh.vy, sh.vx + sh.vw, sh.vy + sh.vh};
    RECT r = rect_isect(sr, vs);
    if (rect_empty(&r)) {
        shot_free(&sh);
        str_add(out, T(CAP_OUTSIDE));
        return EXIT_USAGE;
    }
    RECT cr = {r.left - sh.vx, r.top - sh.vy, r.right - sh.vx, r.bottom - sh.vy};
    int w = r.right - r.left, h = r.bottom - r.top;
    double grab = sh.grab_ms;
    Img im;
    if (!img_create(&im, w, h)) {
        shot_free(&sh);
        str_add(out, T(NO_MEMORY));
        return EXIT_FAIL;
    }
    shot_copy(&sh, cr, im.px, w);
    shot_free(&sh);
    if (!img_scale_max_width(&im, max_width)) {
        img_destroy(&im);
        str_add(out, T(NO_MEMORY));
        return EXIT_FAIL;
    }
    bool has_alpha = false;
    if (bp && bp->enabled) {
        Img bout = {0};
        if (!beautify_apply(im.px, im.w, im.w, im.h, bp, &bout, &has_alpha)) {
            img_destroy(&im);
            str_add(out, T(NO_MEMORY));
            return EXIT_FAIL;
        }
        img_destroy(&im);
        im = bout;
    }
    w = im.w;
    h = im.h;
    bool saved = false, copied = false, pinned = false;
    if (path) /* a folder: the file's name is made for the middle of what was taken */
        saved = (!folder || folder_file(path, (POINT){(r.left + r.right) / 2, (r.top + r.bottom) / 2})) &&
                (has_alpha ? image_save_rgba : image_save)(path, im.px, w, w, h);
    if (clip)
        copied = (has_alpha ? clip_put_image_rgba : clip_put_image)(D.hwnd, im.px, w, w, h);
    if (pin) {
        if (has_alpha)
            image_flatten_matte(im.px, w, w, h, 0xFFFFFFu);
        pinned = pin_add(&im, r.left, r.top, false);
    } else {
        img_destroy(&im);
    }
    bool ok = (!path || saved) && (!clip || copied) && (!pin || pinned);
    if (json) {
        str_addf(out, L"{\"ok\":%s,\"x\":%d,\"y\":%d,\"width\":%d,\"height\":%d,\"grab_ms\":", ok ? L"true" : L"false",
                 (int)r.left, (int)r.top, w, h);
        str_add_ms(out, grab);
        str_add(out, L",\"file\":");
        if (path)
            str_add_json(out, path);
        else
            str_add(out, L"null");
        str_addf(out, L",\"saved\":%s,\"clipboard\":%s,\"pinned\":%s}\n", saved ? L"true" : L"false",
                 copied ? L"true" : L"false", pinned ? L"true" : L"false");
    } else {
        str_addf(out, T(CAP_DONE_1), w, h);
        str_add_ms(out, grab);
        str_add(out, T(CAP_DONE_2));
        if (path)
            str_addf(out, saved ? T(SAVED) : T(SAVE_FAILED), path);
        if (clip)
            str_add(out, copied ? T(COPIED) : T(COPY_FAILED));
        if (pin)
            str_add(out, pinned ? T(PINNED) : T(PIN_FAILED));
    }
    return ok ? EXIT_OK : EXIT_FAIL;
}

static void cli_delay_done(bool cancelled, void *ctx)
{
    (void)ctx;
    if (K.phase != CAP_DELAY) {
        once_check();
        return;
    }
    if (cancelled) {
        capture_end(END_CANCEL, NULL, 0, 0);
        once_check();
        return;
    }
    K.phase = CAP_OPEN;
    notice_update_hide();
    if (!ov_begin()) {
        K.phase = CAP_NONE;
        if (K.waiter) {
            Str err = {0};
            str_add(&err, T(CAP_CANNOT));
            if (K.json)
                wrap_json_err(EXIT_FAIL, &err);
            send_ipc_done(K.waiter, EXIT_FAIL, err.p, err.n);
            K.waiter = NULL;
            str_free(&err);
        }
    }
    once_check();
}

static void headless_delay_done(bool cancelled, void *ctx)
{
    (void)ctx;
    HWND waiter = HD.waiter;
    bool json = HD.json;
    Str out = {0};
    int code = EXIT_OK;
    HD.waiter = NULL;
    HD.pending = false;
    if (cancelled) {
        code = EXIT_CANCELLED;
        str_add(&out, T(CAP_CANCELLED));
    } else {
        RECT sr = HD.sr;
        if (HD.has_rect) {
            code = EXIT_OK;
        } else if (HD.win_spec[0]) {
            code = resolve_window(HD.win_spec, json, &out, &sr);
        } else if (HD.mon_idx > 0) {
            if (!monitor_rect(HD.mon_idx, &sr)) {
                str_addf(&out, T(ERR_MONITOR_RANGE), HD.mon_spec);
                code = EXIT_FAIL;
            }
        } else {
            int x = GetSystemMetrics(SM_XVIRTUALSCREEN), y = GetSystemMetrics(SM_YVIRTUALSCREEN);
            SetRect(&sr, x, y, x + GetSystemMetrics(SM_CXVIRTUALSCREEN), y + GetSystemMetrics(SM_CYVIRTUALSCREEN));
        }
        if (code == EXIT_OK)
            code = capture_now(sr, HD.has_out ? HD.out : NULL, HD.folder, HD.clip, HD.pin, HD.max_width,
                               HD.has_beautify ? &HD.beautify : NULL, json, &out);
    }
    if (json && code != EXIT_OK)
        wrap_json_err(code, &out);
    send_ipc_done(waiter, code, out.p, out.n);
    str_free(&out);
    memset(&HD, 0, sizeof HD);
    once_check();
}

static int cmd_capture(int argc, WCHAR **argv, const WCHAR *cwd, bool json, Str *out)
{
    static const WCHAR *flags[] = {L"--json", L"--full", L"--clip", L"--pin", L"--wait", L"--once", L"--temp", NULL};
    static const WCHAR *opts[] = {L"--rect", L"--out", L"--window", L"--monitor", L"--max-width", L"--timeout", L"--delay", L"--beautify", L"--beautify-pad", L"--beautify-frame", NULL};
    if (!args_valid(argc, argv, flags, opts, 0, out))
        return EXIT_USAGE;
    const WCHAR *rect = opt_val(argc, argv, L"--rect"), *file = opt_val(argc, argv, L"--out");
    const WCHAR *win_spec = opt_val(argc, argv, L"--window"), *mon_spec = opt_val(argc, argv, L"--monitor");
    const WCHAR *maxw_spec = opt_val(argc, argv, L"--max-width"), *to_spec = opt_val(argc, argv, L"--timeout");
    const WCHAR *delay_spec = opt_val(argc, argv, L"--delay");
    const WCHAR *bt_spec = opt_val(argc, argv, L"--beautify"), *bpad_spec = opt_val(argc, argv, L"--beautify-pad"),
                *bframe_spec = opt_val(argc, argv, L"--beautify-frame");
    bool full = opt_has(argc, argv, L"--full"), clip = opt_has(argc, argv, L"--clip"),
         pin = opt_has(argc, argv, L"--pin"), temp = opt_has(argc, argv, L"--temp"),
         wait = opt_has(argc, argv, L"--wait");

    if ((full ? 1 : 0) + (rect != NULL) + (win_spec != NULL) > 1 || (mon_spec && !full) || (temp && file) ||
        (to_spec && !wait) || ((bpad_spec || bframe_spec) && !bt_spec)) {
        str_add(out, T(ERR_OPT_CONFLICT));
        return EXIT_USAGE;
    }
    BeautifyPrefs bp = D.cfg.beautify;
    bool has_bt = bt_spec != NULL, has_bpad = bpad_spec != NULL, has_bframe = bframe_spec != NULL;
    if (has_bt) {
        if (!beautify_parse_preset(bt_spec, &bp.preset)) {
            str_add(out, T(ERR_BEAUTIFY));
            return EXIT_USAGE;
        }
        bp.enabled = true;
    }
    if (has_bpad && !beautify_parse_padding(bpad_spec, &bp.padding)) {
        str_add(out, T(ERR_BEAUTIFY));
        return EXIT_USAGE;
    }
    if (has_bframe && !beautify_parse_frame(bframe_spec, &bp.frame)) {
        str_add(out, T(ERR_BEAUTIFY));
        return EXIT_USAGE;
    }
    int tv = 0, max_w = 0, delay_sec = 0;
    if (to_spec && !parse_pos_int(to_spec, 1, 3600, &tv)) {
        str_add(out, T(ERR_TIMEOUT_VAL));
        return EXIT_USAGE;
    }
    if (maxw_spec && !parse_pos_int(maxw_spec, 16, 16384, &max_w)) {
        str_add(out, T(ERR_MAX_WIDTH));
        return EXIT_USAGE;
    }
    if (delay_spec && !parse_pos_int(delay_spec, 1, 60, &delay_sec)) {
        str_add(out, T(ERR_DELAY_VAL));
        return EXIT_USAGE;
    }
    if ((full || rect || win_spec) && !D.cfg.cli_capture) {
        str_add(out, T(ERR_CLI_CAPTURE_OFF));
        return EXIT_FORBIDDEN;
    }

    WCHAR path[MAX_PATH * 2];
    bool folder = false;
    bool has_out = temp || file != NULL;
    if (ov_active() || delay_active()) {
        str_add(out, T(CAPTURING));
        return EXIT_FAIL;
    }
    if (!rect && !full && !win_spec) { /* the capture F1 opens */
        if (temp && !make_temp_png(path, COUNTOF(path))) {
            str_add(out, T(CAP_FAILED));
            return EXIT_FAIL;
        }
        if (file && !out_path(cwd, file, path, COUNTOF(path), &folder)) {
            str_addf(out, T(SAVE_FAILED), path);
            return EXIT_FAIL;
        }
        if (K.phase == CAP_CLOSED || K.phase == CAP_LONG) /* the one before is told first */
            capture_end(K.how, NULL, 0, 0);
        memset(&K, 0, sizeof K);
        K.phase = delay_sec > 0 ? CAP_DELAY : CAP_OPEN;
        K.clip = clip, K.pin = pin, K.folder = folder, K.json = json, K.max_width = max_w;
        K.has_beautify = has_bt;
        K.has_beautify_pad = has_bpad;
        K.has_beautify_frame = has_bframe;
        K.beautify = bp;
        if (has_out)
            lstrcpyW(K.out, path);
        notice_update_hide();
        if (delay_sec > 0) {
            if (!delay_start(D.hwnd, delay_sec, true, cli_delay_done, NULL)) {
                K.phase = CAP_NONE;
                str_add(out, T(CAP_CANNOT));
                return EXIT_FAIL;
            }
            return wait ? EXIT_PENDING : EXIT_OK;
        }
        if (!ov_begin()) {
            K.phase = CAP_NONE;
            str_add(out, T(CAP_CANNOT));
            return EXIT_FAIL;
        }
        return wait ? EXIT_PENDING : EXIT_OK;
    }
    RECT sr = {0};
    int mon_idx = 0;
    if (rect) {
        int v[4];
        if (!parse_ints(rect, v, 4) || v[2] <= 0 || v[3] <= 0) {
            str_add(out, T(ERR_RECT));
            return EXIT_USAGE;
        }
        SetRect(&sr, v[0], v[1], v[0] + v[2], v[1] + v[3]);
    } else if (win_spec) {
        if (delay_sec > 0) {
            if (lstrlenW(win_spec) >= COUNTOF(HD.win_spec)) {
                str_addf(out, T(ERR_WINDOW_NOT_FOUND), win_spec);
                return EXIT_FAIL;
            }
        } else {
            int rc = resolve_window(win_spec, json, out, &sr);
            if (rc != EXIT_OK)
                return rc;
        }
    } else if (mon_spec) {
        if (!parse_pos_int(mon_spec, 1, 64, &mon_idx) || !monitor_rect(mon_idx, &sr)) {
            str_addf(out, T(ERR_MONITOR_RANGE), mon_spec);
            return EXIT_USAGE;
        }
    } else if (delay_sec == 0) {
        int x = GetSystemMetrics(SM_XVIRTUALSCREEN), y = GetSystemMetrics(SM_YVIRTUALSCREEN);
        SetRect(&sr, x, y, x + GetSystemMetrics(SM_CXVIRTUALSCREEN), y + GetSystemMetrics(SM_CYVIRTUALSCREEN));
    }
    if (temp && !make_temp_png(path, COUNTOF(path))) {
        str_add(out, T(CAP_FAILED));
        return EXIT_FAIL;
    }
    if (file && !out_path(cwd, file, path, COUNTOF(path), &folder)) {
        str_addf(out, T(SAVE_FAILED), path);
        return EXIT_FAIL;
    }
    if (!has_out && !pin)
        clip = true; /* the useful default */
    if (delay_sec > 0) {
        memset(&HD, 0, sizeof HD);
        HD.pending = true;
        HD.has_rect = rect != NULL;
        HD.has_out = has_out;
        HD.folder = folder;
        HD.clip = clip;
        HD.pin = pin;
        HD.json = json;
        HD.sr = sr;
        HD.mon_idx = mon_idx;
        HD.max_width = max_w;
        HD.has_beautify = has_bt;
        HD.has_beautify_pad = has_bpad;
        HD.has_beautify_frame = has_bframe;
        HD.beautify = bp;
        if (win_spec)
            lstrcpynW(HD.win_spec, win_spec, COUNTOF(HD.win_spec));
        if (mon_spec)
            lstrcpynW(HD.mon_spec, mon_spec, COUNTOF(HD.mon_spec));
        if (has_out)
            lstrcpynW(HD.out, path, COUNTOF(HD.out));
        if (!delay_start(D.hwnd, delay_sec, false, headless_delay_done, NULL)) {
            memset(&HD, 0, sizeof HD);
            str_add(out, T(CAP_CANNOT));
            return EXIT_FAIL;
        }
        return EXIT_PENDING;
    }
    return capture_now(sr, has_out ? path : NULL, folder, clip, pin, max_w, has_bt ? &bp : NULL, json, out);
}

/* Mica opened by hand with the setting on: the capture of `capture`, unless one is on the screen */
void open_capture(void)
{
    WCHAR *argv[1] = {L"capture"};
    Str out = {0};
    if (!ov_active())
        cmd_capture(1, argv, L"", false, &out);
    str_free(&out);
}

static int cmd_clipboard(int argc, WCHAR **argv, const WCHAR *cwd, bool json, Str *out)
{
    static const WCHAR *flags[] = {L"--json", L"--temp", L"--text", L"--once", NULL};
    static const WCHAR *opts[] = {L"--save", NULL};
    if (!args_valid(argc, argv, flags, opts, 0, out))
        return EXIT_USAGE;
    const WCHAR *save = opt_val(argc, argv, L"--save");
    bool temp = opt_has(argc, argv, L"--temp"), text_mode = opt_has(argc, argv, L"--text");
    if ((save && temp) || (text_mode && (save || temp))) {
        str_add(out, T(ERR_OPT_CONFLICT));
        return EXIT_USAGE;
    }
    if (save || temp) {
        WCHAR path[MAX_PATH * 2];
        bool folder = false;
        if (temp && !make_temp_png(path, COUNTOF(path))) {
            str_add(out, T(CAP_FAILED));
            return EXIT_FAIL;
        }
        if (save && !out_path(cwd, save, path, COUNTOF(path), &folder)) {
            str_addf(out, T(SAVE_FAILED), path);
            return EXIT_FAIL;
        }
        Img im;
        int rc = clip_get_image(D.hwnd, &im, false);
        if (rc == EXIT_NOTHING) {
            if (json)
                json_err(out, EXIT_NOTHING, L"no_image", T(CLIP_NO_IMAGE));
            else
                str_add(out, T(CLIP_NO_IMAGE));
            return EXIT_NOTHING;
        }
        if (rc != EXIT_OK) {
            str_add(out, T(CLIP_FAILED));
            return EXIT_FAIL;
        }
        POINT mid = {0, 0};
        GetCursorPos(&mid);
        bool ok = (!folder || folder_file(path, mid)) && image_save(path, im.px, im.w, im.w, im.h);
        int w = im.w, h = im.h;
        img_destroy(&im);
        if (!ok) {
            str_addf(out, T(SAVE_FAILED), path);
            return EXIT_FAIL;
        }
        if (json) {
            str_add(out, L"{\"ok\":true,\"type\":\"image\",\"file\":");
            str_add_json(out, path);
            str_addf(out, L",\"width\":%d,\"height\":%d}\n", w, h);
        } else {
            str_addf(out, T(SAVED), path);
        }
        return EXIT_OK;
    }
    if (text_mode) {
        if (!OpenClipboard(D.hwnd)) {
            str_add(out, T(CLIP_FAILED));
            return EXIT_FAIL;
        }
        HANDLE h = GetClipboardData(CF_UNICODETEXT);
        const WCHAR *s = h ? GlobalLock(h) : NULL;
        Str txt = {0};
        if (s && *s)
            str_add(&txt, s);
        if (h && s)
            GlobalUnlock(h);
        CloseClipboard();
        if (!txt.n) {
            str_free(&txt);
            if (json)
                json_err(out, EXIT_NOTHING, L"no_text", T(CLIP_EMPTY_TEXT));
            else
                str_add(out, T(CLIP_EMPTY_TEXT));
            return EXIT_NOTHING;
        }
        if (json) {
            str_add(out, L"{\"ok\":true,\"type\":\"text\",\"text\":");
            str_add_json(out, txt.p);
            str_add(out, L"}\n");
        } else {
            str_add(out, txt.p);
            str_add(out, L"\n");
        }
        str_free(&txt);
        return EXIT_OK;
    }
    Img im;
    int rc = clip_get_image(D.hwnd, &im, false);
    if (rc == EXIT_OK) {
        int w = im.w, h = im.h;
        img_destroy(&im);
        if (json)
            str_addf(out, L"{\"ok\":true,\"type\":\"image\",\"width\":%d,\"height\":%d}\n", w, h);
        else
            str_addf(out, T(CLIP_TYPE_FMT), L"image");
        return EXIT_OK;
    }
    bool has_text = false;
    if (OpenClipboard(D.hwnd)) {
        HANDLE h = GetClipboardData(CF_UNICODETEXT);
        const WCHAR *s = h ? GlobalLock(h) : NULL;
        has_text = s && *s;
        if (h && s)
            GlobalUnlock(h);
        CloseClipboard();
    }
    const WCHAR *kind = has_text ? L"text" : L"empty";
    if (json)
        str_addf(out, L"{\"ok\":true,\"type\":\"%s\"}\n", kind);
    else
        str_addf(out, T(CLIP_TYPE_FMT), kind);
    return EXIT_OK;
}

static int cmd_pin(int argc, WCHAR **argv, const WCHAR *cwd, bool json, Str *out)
{
    static const WCHAR *flags[] = {L"--json", L"--list", L"--once", NULL};
    static const WCHAR *opts[] = {L"--pos", L"--close", NULL};
    if (!args_valid(argc, argv, flags, opts, 1, out))
        return EXIT_USAGE;
    bool list = opt_has(argc, argv, L"--list");
    const WCHAR *close_arg = opt_val(argc, argv, L"--close");
    const WCHAR *pos_arg = opt_val(argc, argv, L"--pos");
    const WCHAR *file = NULL;
    for (int i = 1; i < argc; i++) {
        if (arg_eq(argv[i], L"--pos") || arg_eq(argv[i], L"--close")) {
            i++;
            continue;
        }
        if (argv[i][0] != L'-')
            file = argv[i];
    }
    if ((list && close_arg) || ((list || close_arg) && (pos_arg || file))) {
        str_add(out, T(ERR_OPT_CONFLICT));
        return EXIT_USAGE;
    }
    if (list) {
        pin_list(json, out);
        return EXIT_OK;
    }
    if (close_arg) {
        if (arg_eq(close_arg, L"all")) {
            int n = pin_count();
            pin_close_all();
            if (json)
                str_addf(out, L"{\"ok\":true,\"closed\":%d}\n", n);
            else
                str_addf(out, T(PIN_CLOSED_ALL), n);
            return EXIT_OK;
        }
        int id = 0;
        if (!parse_pos_int(close_arg, 1, 1000000, &id)) {
            str_addf(out, T(ERR_PIN_NOT_FOUND), close_arg);
            return EXIT_USAGE;
        }
        if (!pin_close_id(id)) {
            Str msg = {0};
            str_addf(&msg, T(ERR_PIN_NOT_FOUND), close_arg);
            if (json)
                json_err(out, EXIT_NOTHING, L"pin_not_found", msg.p ? msg.p : L"");
            else if (msg.p)
                str_add(out, msg.p);
            str_free(&msg);
            return EXIT_NOTHING;
        }
        if (json)
            str_addf(out, L"{\"ok\":true,\"id\":%d,\"closed\":1}\n", id);
        else
            str_addf(out, T(PIN_CLOSED_ONE), id);
        return EXIT_OK;
    }
    int pos[2] = {0, 0};
    if (pos_arg && !parse_ints(pos_arg, pos, 2)) {
        str_add(out, T(ERR_PIN_POS));
        return EXIT_USAGE;
    }
    Img im;
    int rc;
    WCHAR path[MAX_PATH * 2];
    if (file) {
        rc = resolve_path(cwd, file, path, COUNTOF(path)) && image_load(path, &im) ? EXIT_OK : EXIT_FAIL;
        if (rc)
            str_addf(out, T(ERR_READ_IMAGE), path);
    } else {
        rc = clip_get_image(D.hwnd, &im, D.cfg.pin_text);
        if (rc == EXIT_NOTHING)
            str_add(out, D.cfg.pin_text ? T(CLIP_EMPTY) : T(CLIP_NO_IMAGE));
        else if (rc)
            str_add(out, T(CLIP_FAILED));
    }
    if (rc)
        return rc;
    int w = im.w, h = im.h;
    RECT prc = {0};
    int id = pin_add_id(&im, pos[0], pos[1], !pos_arg, &prc);
    if (!id) {
        str_add(out, T(PIN_FAILED));
        return EXIT_FAIL;
    }
    if (json)
        str_addf(out, L"{\"ok\":true,\"id\":%d,\"x\":%d,\"y\":%d,\"width\":%d,\"height\":%d}\n", id, (int)prc.left,
                 (int)prc.top, w, h);
    else
        str_addf(out, T(PIN_DONE), w, h);
    return EXIT_OK;
}

static int cmd_run_body(int argc, WCHAR **argv, const WCHAR *cwd, bool json, Str *out)
{
    const WCHAR *c = argv[0];
    if (arg_eq(c, L"start"))
        return cmd_start(argc, argv, json, out);
    if (arg_eq(c, L"capture"))
        return cmd_capture(argc, argv, cwd, json, out);
    if (arg_eq(c, L"clipboard"))
        return cmd_clipboard(argc, argv, cwd, json, out);
    if (arg_eq(c, L"pin"))
        return cmd_pin(argc, argv, cwd, json, out);
    if (arg_eq(c, L"pick")) { /* the color picker: the capture overlay without a selection */
        static const WCHAR *flags[] = {L"--json", L"--wait", L"--once", NULL};
        static const WCHAR *opts[] = {L"--timeout", NULL};
        if (!args_valid(argc, argv, flags, opts, 0, out))
            return EXIT_USAGE;
        bool wait = opt_has(argc, argv, L"--wait");
        const WCHAR *to_spec = opt_val(argc, argv, L"--timeout");
        int tv = 0;
        if (to_spec && !wait) {
            str_add(out, T(ERR_OPT_CONFLICT));
            return EXIT_USAGE;
        }
        if (to_spec && !parse_pos_int(to_spec, 1, 3600, &tv)) {
            str_add(out, T(ERR_TIMEOUT_VAL));
            return EXIT_USAGE;
        }
        if (ov_active() || delay_active()) {
            str_add(out, T(CAPTURING));
            return EXIT_FAIL;
        }
        if (wait) {
            PK.json = json;
            PK.pending = true;
            PK.waiter = NULL;
        }
        notice_update_hide();
        if (!ov_begin_pick()) {
            PK.pending = false;
            str_add(out, T(CAP_CANNOT));
            return EXIT_FAIL;
        }
        if (!wait && json)
            str_add(out, L"{\"ok\":true}\n");
        return wait ? EXIT_PENDING : EXIT_OK;
    }
    if (arg_eq(c, L"ruler")) { /* the screen ruler: the capture overlay without a selection */
        static const WCHAR *flags[] = {L"--json", L"--edge", L"--hide", L"--cross", L"--cross-hide", NULL};
        static const WCHAR *opts[] = {NULL};
        if (!args_valid(argc, argv, flags, opts, 0, out))
            return EXIT_USAGE;
        if (opt_has(argc, argv, L"--cross") || opt_has(argc, argv, L"--cross-hide")) {
            edge_ruler_cross_set(!opt_has(argc, argv, L"--cross-hide"));
            return EXIT_OK;
        }
        if (opt_has(argc, argv, L"--edge") || opt_has(argc, argv, L"--hide")) {
            if (opt_has(argc, argv, L"--hide"))
                edge_ruler_hide();
            else if (!edge_ruler_show()) {
                str_add(out, T(CAP_CANNOT));
                return EXIT_FAIL;
            }
            return EXIT_OK;
        }
        if (ov_active() || delay_active()) {
            str_add(out, T(CAPTURING));
            return EXIT_FAIL;
        }
        notice_update_hide();
        if (!ov_begin_ruler()) {
            str_add(out, T(CAP_CANNOT));
            return EXIT_FAIL;
        }
        return EXIT_OK;
    }
    if (arg_eq(c, L"translate")) {
        static const WCHAR *flags[] = {L"--json", L"--capture", L"--window", NULL};
        static const WCHAR *opts[] = {NULL};
        if (!args_valid(argc, argv, flags, opts, 0, out) ||
            (opt_has(argc, argv, L"--capture") && opt_has(argc, argv, L"--window")))
            return EXIT_USAGE;
        bool capture = opt_has(argc, argv, L"--capture");
        if (capture && delay_is_ui())
            delay_cancel();
        bool ok = capture ? ocr_capture_mode(3) : translate_launch(false);
        if (json) str_addf(out, L"{\"ok\":%s,\"mode\":\"%s\"}\n", ok ? L"true" : L"false", capture ? L"capture" : L"window");
        return ok ? EXIT_OK : EXIT_FAIL;
    }
    if (arg_eq(c, L"ocr")) { /* a capture for its text: shown beside the selection, or with --copy copied at once */
        if (delay_is_ui())
            delay_cancel();
        ocr_capture(opt_has(argc, argv, L"--copy"));
        return EXIT_OK;
    }
    if (arg_eq(c, L"status")) {
        json ? status_json(out) : status_text(out);
        return EXIT_OK;
    }
    if (arg_eq(c, L"quit") || arg_eq(c, L"exit")) {
        PostMessageW(D.hwnd, WM_CLOSE, 0, 0);
        str_add(out, json ? L"{\"ok\":true}\n" : T(QUIT_DONE));
        return EXIT_OK;
    }
    if (arg_eq(c, L"_hotkeys")) { /* a hotkey field is recording: let the keys through */
        release_hotkeys();
        return EXIT_OK;
    }
    if (arg_eq(c, L"_reload") || arg_eq(c, L"_hkstate")) {
        if (arg_eq(c, L"_reload"))
            reload();
        for (int id = 1; id < HK_COUNT; id++) /* 1 registered or stepping aside, 0 failed, 2 none */
            str_addf(out, L"%d ", hotkey_state(id));
        return EXIT_OK;
    }
    if (arg_eq(c, L"_update")) { /* from `--update-check` */
        if (argc > 1)
            update_notify(argv[1]);
        return EXIT_OK;
    }
    if (arg_eq(c, L"_update_err")) {
        LOGF("update", "check failed");
        if (D.update_timer)
            SetTimer(D.hwnd, TIMER_UPDATE, UPDATE_RETRY_MS, NULL);
        return EXIT_OK;
    }
    if (arg_eq(c, L"_update_can_apply"))
        return argc == 2 && D.update_auto_running && !D.once && D.cfg.auto_update && D.cfg.auto_install &&
               D.update_avail[0] && !lstrcmpW(argv[1], D.update_avail) && lstrcmpW(argv[1], D.cfg.skip_update) &&
               update_is_idle(false) ? EXIT_OK : EXIT_FAIL;
    if (arg_eq(c, L"_update_auto_defer")) {
        if (!D.update_auto_running)
            return EXIT_OK;
        D.update_auto_running = false;
        if (!D.once && D.cfg.auto_install && D.cfg.auto_update && D.update_avail[0]) {
            D.update_auto_pending = true;
            SetTimer(D.hwnd, TIMER_UPDATE_IDLE, 30000, NULL);
        }
        return EXIT_OK;
    }
    if (arg_eq(c, L"_update_auto_fail")) {
        if (argc == 2 && D.update_auto_running)
            update_auto_failed(argv[1]);
        return EXIT_OK;
    }
    if (arg_eq(c, L"_open")) { /* Mica was opened by hand while it runs, with the setting on */
        open_capture();
        return EXIT_OK;
    }
    if (arg_eq(c, L"_cancel")) { /* from the text panel, or CLI wait timeout */
        delay_cancel();
        ov_cancel();
        long_cancel();
        once_check();
        return EXIT_OK;
    }
    /* Mica was started while it runs (_again), or `settings`; `settings update`, `settings ocr`,
     * `settings about`: on that tab */
    if (arg_eq(c, L"_again") || arg_eq(c, L"settings")) {
        static const WCHAR *pages[] = {L"update", L"update-install", L"ocr", L"about", L"hotkeys", L"capture", L"annotation", L"toolbar", L"pin", L"record", L"picker", L"translate", L"agent"};
        const WCHAR *page = NULL;
        for (int i = 0; argc > 1 && i < COUNTOF(pages); i++)
            if (arg_eq(argv[1], pages[i]))
                page = pages[i];
        if (!settings_open(page)) {
            str_add(out, T(ERR_SETTINGS));
            return EXIT_FAIL;
        }
        return EXIT_OK;
    }
    if (arg_eq(c, L"version") || arg_eq(c, L"--version")) {
        str_addf(out, L"Mica %s\n", MICA_VERSION);
        return EXIT_OK;
    }
    str_addf(out, T(ERR_UNKNOWN_CMD), c);
    return EXIT_USAGE;
}

int cmd_run(int argc, WCHAR **argv, const WCHAR *cwd, Str *out)
{
    WCHAR *tmp[66];
    if (argc == 0 || argv[0][0] == L'-') { /* no command or bare options mean "start" */
        int tc = 0;
        tmp[tc++] = L"start";
        for (int i = 0; i < argc && tc < COUNTOF(tmp); i++)
            tmp[tc++] = argv[i];
        argv = tmp;
        argc = tc;
    }
    bool json = opt_has(argc, argv, L"--json");
    int code = cmd_run_body(argc, argv, cwd, json, out);
    if (json && code != EXIT_OK && code != EXIT_PENDING)
        wrap_json_err(code, out);
    return code;
}

LRESULT ipc_handle(HWND h, HWND reply, const COPYDATASTRUCT *cd)
{
    if (cd && cd->dwData == IPC_PRIVACY) return IPC_BASE + privacy_receive(reply, cd);
    if (cd && cd->dwData == IPC_PIN_OCR) return IPC_BASE + (ocr_pin_receive(reply, cd) ? EXIT_OK : EXIT_CANCELLED);
    if (cd && cd->dwData == IPC_OV_OCR) return IPC_BASE + (ocr_ov_receive(reply, cd) ? EXIT_OK : EXIT_CANCELLED);
    if (cd && cd->dwData == IPC_PIN) return IPC_BASE + (pin_receive(cd) ? EXIT_OK : EXIT_FAIL);
    if (!cd || cd->dwData != IPC_REQ || cd->cbData < sizeof(WCHAR) || cd->cbData > 256 * 1024)
        return 0;
    int n = (int)(cd->cbData / sizeof(WCHAR));
    WCHAR *buf = mem_alloc(((size_t)n + 1) * sizeof(WCHAR));
    if (!buf)
        return 0;
    memcpy(buf, cd->lpData, (size_t)n * sizeof(WCHAR));
    buf[n] = 0;
    WCHAR *parts[64];
    int np = 0;
    parts[np++] = buf;
    for (WCHAR *p = buf; *p; p++)
        if (*p == IPC_SEP) {
            *p = 0;
            if (np < COUNTOF(parts))
                parts[np++] = p + 1;
        }
    Str out = {0};
    int code = cmd_run(np - 1, parts + 1, parts[0], &out);
    if (code == EXIT_PENDING) { /* `capture --wait`, `capture --delay`, or `pick --wait` */
        if (PK.pending) {
            PK.pending = false;
            PK.waiter = reply;
        } else if (HD.pending) {
            HD.pending = false;
            HD.waiter = reply;
        } else {
            K.waiter = reply;
        }
    } else if (reply && IsWindow(reply)) {
        COPYDATASTRUCT rc = {IPC_REPLY, (DWORD)((out.n + 1) * sizeof(WCHAR)), out.p ? out.p : (WCHAR *)L""};
        SendMessageTimeoutW(reply, WM_COPYDATA, (WPARAM)h, (LPARAM)&rc, SMTO_ABORTIFHUNG, 5000, NULL);
    }
    str_free(&out);
    mem_free(buf);
    once_check(); /* e.g. `capture --rect` done, or a command that failed */
    return IPC_BASE + code;
}
