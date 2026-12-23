/* Helper-side OCR process: pipe/worker hub (Mica.exe --ocr), --ocr-file, and --privacy-file. */
#include "ocr/ocr_internal.h"
#include "ui/notice.h"
#include "shared/draw/draw.h"
#include "image/image.h"
#include "core/lang.h"

OcrHelper U;

void ocr_job_drop(Wire *w)
{
    if (w && w->map)
        CloseHandle((HANDLE)(UINT_PTR)w->map);
    mem_free(w);
}

/* A result was taken on the helper's side: the capture (or the long screenshot) is done. */
void ocr_end_capture(void)
{
    HWND d = ipc_find();
    if (d) {
        WCHAR *argv[1] = {L"_cancel"};
        Str reply = {0};
        ipc_call(d, 1, argv, &reply);
        str_free(&reply);
    }
}

void ocr_notice(const WCHAR *line, const WCHAR *more, RECT at)
{
    notice_set_center((POINT){(at.left + at.right) / 2, (at.top + at.bottom) / 2});
    notice_show(line, more, more ? 1500 : 1300);
}

/* ---- jobs ---- */

static DWORD WINAPI read_thread(void *arg)
{
    Result *r = arg;
    const Wire *w = &r->wire;
    bool pin = w->op == OP_PIN_OCR;
    bool live = pin || w->op == OP_OV_OCR;
    if (live) SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    HANDLE map = (HANDLE)(UINT_PTR)w->map;
    const uint32_t *pic = MapViewOfFile(map, FILE_MAP_READ, 0, 0, (SIZE_T)w->w * w->h * 4);
    OcrOut out;
    POINT mid = {(w->at.left + w->at.right) / 2, (w->at.top + w->at.bottom) / 2};
    bool system = w->op != OP_PRIVACY && !ocr_installed() && !ocr_packed();
    bool locate = live || (w->op == OP_PRIVACY && !w->whole_line);
    r->good = pic && (system ? ocr_system_read(pic, w->w, w->w, w->h, &out) :
                      ocr_run(pic, w->w, w->w, w->h, live ? w->screen : dpi_scale_at(mid), locate, &out));
    if (r->good && live) {
        r->pin = pin_text_pack(w->op == OP_OV_OCR ? (int)w->serial : w->pin_id, &out, &r->pin_size);
        r->good = r->pin != NULL;
        ocr_free(&out);
    } else if (r->good && w->op == OP_PRIVACY) {
        Img im = {.px = (uint32_t *)pic, .w = w->w, .h = w->h};
        r->masks = mem_alloc(sizeof *r->masks);
        r->mask_count = r->masks ? privacy_detect(&im, &out, w->whole_line, r->masks) : -1;
        r->good = r->mask_count >= 0;
        ocr_free(&out);
    } else if (r->good) {
        ocr_text(&out, L' ', &r->plain);
        r->table = ocr_table(&out, pic, w->w, w->w, w->h, &r->tab);
        if ((w->op == OP_TRANSLATE || w->op == OP_PANEL) && img_create(&r->image, w->w, w->h)) {
            memcpy(r->image.px, pic, (size_t)w->w * w->h * 4); r->layout = out; memset(&out, 0, sizeof out);
        }
        ocr_free(&out);
    } else {
        lstrcpynW(r->why, system ? T(O_SYSTEM_ERROR) : pic ? ocr_error() : L"", COUNTOF(r->why));
    }
    if (pic)
        UnmapViewOfFile(pic);
    CloseHandle(map);
    PostMessageW(U.hub, WM_APP_DONE, 0, (LPARAM)r);
    return 0;
}

static void privacy_reply(const Wire *wire, PrivacyMasks *masks, int count)
{
    uint32_t serial = wire->serial;
    COPYDATASTRUCT cd = {IPC_PRIVACY, sizeof serial, &serial};
    if (count > 0) {
        masks->selection = serial;
        cd.lpData = masks;
        cd.cbData += count * sizeof(RECT);
    }
    LRESULT rc = SendMessageW(wire->reply, WM_COPYDATA, (WPARAM)U.hub, (LPARAM)&cd);
    if (rc == IPC_BASE + EXIT_CANCELLED) {
        notice_hide();
        return;
    }
    const WCHAR *line = T(OCR_FAILED);
    if (count >= 0 && rc == IPC_BASE + EXIT_OK) line = T(PRIVACY_REVIEW);
    if (count == 0 && rc == IPC_BASE + EXIT_NOTHING) line = T(PRIVACY_NONE);
    notice_show(line, NULL, 2500);
}

static Wire *bg_pop(void)
{
    Wire *w = U.bg[U.bg_head];
    U.bg_head = (U.bg_head + 1) % COUNTOF(U.bg);
    U.bg_count--;
    return w;
}

static void bg_push(Wire *w)
{
    if (U.bg_count == COUNTOF(U.bg)) ocr_job_drop(bg_pop());
    U.bg[(U.bg_head + U.bg_count) % COUNTOF(U.bg)] = w;
    U.bg_count++;
}

static void job_pump(void)
{
    while (!U.running && (U.next || U.ov_bg || U.bg_count)) {
        Wire *w;
        if (U.next) {
            w = U.next;
            U.next = NULL;
        } else if (U.ov_bg) {
            w = U.ov_bg;
            U.ov_bg = NULL;
        } else {
            w = bg_pop();
        }
        Result *r = mem_alloc(sizeof *r);
        HANDLE th = NULL;
        if (r) {
            r->wire = *w;
            th = CreateThread(NULL, 0, read_thread, r, 0, NULL);
        }
        if (th) {
            CloseHandle(th);
            U.running = w->op;
            KillTimer(U.hub, TIMER_UNLOAD);
            if (w->op != OP_PIN_OCR && w->op != OP_OV_OCR) SetTimer(U.hub, TIMER_SLOW, 350, NULL);
            mem_free(w); /* the thread owns the mapping */
        } else {
            if (w->op == OP_PRIVACY) privacy_reply(w, NULL, -1);
            mem_free(r);
            ocr_job_drop(w);
        }
    }
}

/* Before anything is asked, on the hub's thread: no reading thread may be running. */
static void models_warm(void)
{
    SetTimer(U.hub, TIMER_UNLOAD, HELPER_IDLE_MS, NULL); /* nothing may come of it */
    if (ocr_installed() || ocr_packed())
        ocr_load(NULL, 0); /* a failure is told with the first job */
}

static void job_take(Wire *w)
{
    if (w->op == OP_WARM) {
        U.idle = GetTickCount();
        if (!U.running) models_warm();
        mem_free(w);
        return;
    }
    if (w->op == OP_PIN_OCR) {
        bg_push(w);
        job_pump();
        return;
    }
    if (w->op == OP_PIN_CANCEL) {
        for (int n = U.bg_count; n; n--) {
            Wire *pending = bg_pop();
            if (pending->pin_id == w->pin_id) ocr_job_drop(pending);
            else bg_push(pending);
        }
        mem_free(w);
        return;
    }
    if (w->op == OP_OV_OCR) {
        ocr_job_drop(U.ov_bg);
        U.ov_bg = w;
        job_pump();
        return;
    }
    if (w->op == OP_OV_CANCEL) {
        ocr_job_drop(U.ov_bg);
        U.ov_bg = NULL;
        mem_free(w);
        return;
    }
    if (w->op == OP_PAUSE || w->op == OP_RESUME) {
        tr_card_pause(w->op == OP_PAUSE);
        mem_free(w);
        return;
    }
    tr_picture_release(U.picture); U.picture = NULL;
    if (U.translate) EnableWindow(U.translate, FALSE);
    if (w->op == OP_HIDE) {
        if (U.next && (U.next->op == OP_TRANSLATE || U.next->op == OP_PRIVACY)) {
            ocr_job_drop(U.next);
            U.next = NULL;
        }
        ocr_panel_hide(false);
        tr_card_hide();
        mem_free(w);
        return;
    }
    if (w->op == OP_PANEL) {
        tr_card_hide();
        ocr_panel_place(w);
    } else if (w->op == OP_TRANSLATE) {
        ocr_panel_hide(false);
        tr_card_place((HWND)(UINT_PTR)w->owner, w->at);
    } else {
        if (w->op == OP_PRIVACY) {
            ocr_panel_hide(false);
            tr_card_hide();
        }
        notice_set_center((POINT){(w->at.left + w->at.right) / 2, (w->at.top + w->at.bottom) / 2});
    }
    ocr_job_drop(U.next);
    U.next = w;
    job_pump();
}

static void job_done(Result *r)
{
    U.running = 0;
    SetTimer(U.hub, TIMER_UNLOAD, MODEL_IDLE_MS, NULL); /* the next job, if any, stops it */
    if (r->wire.op == OP_PIN_OCR || r->wire.op == OP_OV_OCR) {
        if (r->good) {
            COPYDATASTRUCT cd = {r->wire.op == OP_OV_OCR ? IPC_OV_OCR : IPC_PIN_OCR, (DWORD)r->pin_size, r->pin};
            DWORD_PTR result;
            SendMessageTimeoutW(r->wire.reply, WM_COPYDATA, (WPARAM)U.hub, (LPARAM)&cd,
                                SMTO_ABORTIFHUNG, 2000, &result);
        }
        mem_free(r->pin);
        mem_free(r);
        job_pump();
        return;
    }
    KillTimer(U.hub, TIMER_SLOW);
    if (r->wire.op == OP_PRIVACY) {
        privacy_reply(&r->wire, r->masks, r->good ? r->mask_count : -1);
        mem_free(r->masks);
    } else if (r->wire.op == OP_PANEL) {
        bool newer = U.next && U.next->op == OP_PANEL;
        if (!newer && U.panel && IsWindowVisible(U.panel))
            ocr_panel_fill(r);
    } else if (r->wire.op == OP_TRANSLATE) {
        bool newer = U.next && U.next->op == OP_TRANSLATE; /* another selection is on its way */
        if (newer)
            ;
        else if (!r->good)
            tr_card_status(T(OCR_FAILED), r->why);
        else if (!r->plain.n || !r->image.px)
            tr_card_status(T(OCR_NONE), NULL);
        else
            tr_card_start(&r->image, &r->layout);
    } else if (!r->good) {
        notice_show(T(OCR_FAILED), r->why, 3000);
    } else if (!r->plain.n) {
        notice_show(T(OCR_NONE), NULL, 1300);
    } else {
        const Str *t = r->table ? &r->tab : &r->plain;
        if (clip_put_text(U.hub, t->p))
            notice_show(T(OCR_COPIED), r->plain.p, 1500);
        else
            notice_show(T(COPY_FAILED), NULL, 3000);
    }
    img_destroy(&r->image); ocr_free(&r->layout);
    str_free(&r->plain);
    str_free(&r->tab);
    mem_free(r);
    job_pump();
}

/* Anything on the screen or being read. A job that has just arrived is no concern
 * here: the pipe's thread posts it, and posted messages come before timers. */
static bool at_work(void)
{
    return translate_busy() || tr_card_busy() || U.running || U.next || U.ov_bg || U.bg_count ||
           (U.panel && IsWindowVisible(U.panel)) || notice_visible();
}

static LRESULT CALLBACK hub_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_APP_JOB: job_take((Wire *)lp); return 0;
    case WM_APP_DONE: job_done((Result *)lp); return 0;
    case WM_APP_EOF: U.eof = true; return 0;
    case WM_TIMER:
        if (wp == TIMER_SLOW) { /* long enough to wonder: say that it is being read */
            KillTimer(h, TIMER_SLOW);
            if (!U.running || U.running == OP_PIN_OCR || U.running == OP_OV_OCR) return 0;
            if (U.panel && IsWindowVisible(U.panel))
                ocr_panel_status(T(OCR_WORKING));
            else if (U.running && !tr_card_busy()) /* the card says so itself */
                notice_show(T(OCR_WORKING), NULL, 60000);
        } else if (wp == TIMER_UNLOAD) { /* the panel or the translation may stay up for long */
            KillTimer(h, TIMER_UNLOAD);
            if (!U.running) ocr_unload();
        } else if (at_work()) {
            U.idle = GetTickCount();
        } else if (U.eof || GetTickCount() - U.idle > HELPER_IDLE_MS) {
            PostQuitMessage(0);
        }
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

static DWORD WINAPI pipe_thread(void *arg)
{
    (void)arg;
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    for (;;) {
        Wire *w = mem_alloc(sizeof *w);
        DWORD got = 0;
        if (!w || !ReadFile(in, w, sizeof *w, &got, NULL) || got != sizeof *w) {
            mem_free(w);
            break;
        }
        if (!PostMessageW(U.hub, WM_APP_JOB, 0, (LPARAM)w)) ocr_job_drop(w);
    }
    PostMessageW(U.hub, WM_APP_EOF, 0, 0);
    return 0;
}

static void write_utf8_out(const WCHAR *p, int len)
{
    if (!p || len <= 0)
        return;
    int n = WideCharToMultiByte(CP_UTF8, 0, p, len, NULL, 0, NULL, NULL);
    char *u = n > 0 ? mem_alloc((size_t)n + 1) : NULL;
    DWORD wrote;
    if (u) {
        WideCharToMultiByte(CP_UTF8, 0, p, len, u, n, NULL, NULL);
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), u, (DWORD)n, &wrote, NULL);
        mem_free(u);
    }
}

static void ocr_file_err(bool json, int code, const WCHAR *kind, const WCHAR *msg)
{
    if (!json) {
        if (msg && *msg)
            write_utf8_out(msg, lstrlenW(msg));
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
    write_utf8_out(j.p, j.n);
    str_free(&clean);
    str_free(&j);
}

/* Mica.exe --ocr-file <picture> [--tab] [--json]: the text or JSON on standard output */
static int ocr_file(int argc, WCHAR **argv)
{
    bool tab = false, json = false, bad = argc < 3;
    for (int i = 3; i < argc; i++) {
        if (arg_eq(argv[i], L"--tab") && !tab)
            tab = true;
        else if (arg_eq(argv[i], L"--json") && !json)
            json = true;
        else
            bad = true;
    }
    if (bad) {
        ocr_file_err(json, EXIT_USAGE, L"usage", L"Invalid --ocr-file arguments\n");
        return EXIT_USAGE;
    }
    bool system = !ocr_installed() && !ocr_packed();
    if (system && !ocr_system_probe()) {
        ocr_file_err(json, EXIT_FAIL, L"ocr_missing", T(ERR_OCR_MISSING));
        return EXIT_FAIL;
    }
    Img img;
    if (!image_load(argv[2], &img)) {
        Str msg = {0};
        str_addf(&msg, T(ERR_READ_IMAGE), argv[2]);
        ocr_file_err(json, EXIT_FAIL, L"read_image", msg.p ? msg.p : L"");
        str_free(&msg);
        return EXIT_FAIL;
    }
    OcrOut out = {0};
    Str text = {0};
    int iw = img.w, ih = img.h;
    bool good = system ? ocr_system_read(img.px, img.w, img.w, img.h, &out)
                       : ocr_run(img.px, img.w, img.w, img.h, 1.0f, false, &out);
    if (good && !(tab && ocr_table(&out, img.px, img.w, img.w, img.h, &text)))
        ocr_text(&out, L' ', &text);
    img_destroy(&img);
    if (!good) {
        const WCHAR *err = ocr_error();
        ocr_file_err(json, EXIT_FAIL, L"ocr_failed", (err && *err) ? err : L"OCR failed\n");
        str_free(&text);
        return EXIT_FAIL;
    }
    if (json) {
        Str j = {0};
        str_add(&j, L"{\"ok\":true,\"text\":");
        str_add_json(&j, text.p ? text.p : L"");
        str_add(&j, L",\"blocks\":[");
        for (int i = 0; i < out.n; i++) {
            const OcrLine *l = &out.line[i];
            if (i)
                str_add(&j, L",");
            str_add(&j, L"{\"text\":");
            Str lt = {0};
            if (out.chars.p && l->len > 0)
                str_addn(&lt, out.chars.p + l->text, l->len);
            str_add_json(&j, lt.p ? lt.p : L"");
            str_free(&lt);
            int sc = CLAMPI((int)(l->score * 100.0f + 0.5f), 0, 100);
            str_addf(&j, L",\"score\":%d.%02d,\"row\":%d,\"x\":%d,\"y\":%d,\"width\":%d,\"height\":%d}",
                     sc / 100, sc % 100, l->row, (int)l->rc.left, (int)l->rc.top,
                     (int)(l->rc.right - l->rc.left), (int)(l->rc.bottom - l->rc.top));
        }
        str_addf(&j, L"],\"width\":%d,\"height\":%d,\"find_ms\":", iw, ih);
        str_add_ms(&j, out.ms_find);
        str_add(&j, L",\"read_ms\":");
        str_add_ms(&j, out.ms_read);
        str_add(&j, L"}\n");
        write_utf8_out(j.p, j.n);
        str_free(&j);
        str_free(&text);
        ocr_free(&out);
        return EXIT_OK;
    }
    str_add(&text, L"\r\n");
    write_utf8_out(text.p, text.n);
    int lines = out.n;
    str_free(&text);
    ocr_free(&out);
    return lines ? EXIT_OK : EXIT_NOTHING;
}

/* Mica.exe --privacy-file <in> <out> [--whole-line] [--blur] [--json]: mask sensitive text/avatars. */
static int privacy_file(int argc, WCHAR **argv)
{
    bool whole_line = false, blur = false, json = false, bad = argc < 4;
    for (int i = 4; i < argc; i++) {
        if (arg_eq(argv[i], L"--whole-line") && !whole_line)
            whole_line = true;
        else if (arg_eq(argv[i], L"--blur") && !blur)
            blur = true;
        else if (arg_eq(argv[i], L"--json") && !json)
            json = true;
        else
            bad = true;
    }
    if (bad) {
        ocr_file_err(json, EXIT_USAGE, L"usage", L"Invalid --privacy-file arguments\n");
        return EXIT_USAGE;
    }
    if (!ocr_installed() && !ocr_packed()) {
        ocr_file_err(json, EXIT_FAIL, L"ocr_missing", T(ERR_OCR_MISSING));
        return EXIT_FAIL;
    }
    Img img;
    if (!image_load(argv[2], &img)) {
        Str msg = {0};
        str_addf(&msg, T(ERR_READ_IMAGE), argv[2]);
        ocr_file_err(json, EXIT_FAIL, L"read_image", msg.p ? msg.p : L"");
        str_free(&msg);
        return EXIT_FAIL;
    }
    OcrOut out = {0};
    int iw = img.w, ih = img.h;
    bool good = ocr_run(img.px, img.w, img.w, img.h, 1.0f, !whole_line, &out);
    if (!good) {
        const WCHAR *err = ocr_error();
        img_destroy(&img);
        ocr_file_err(json, EXIT_FAIL, L"ocr_failed", (err && *err) ? err : L"OCR failed\n");
        return EXIT_FAIL;
    }
    PrivacyMasks *masks = mem_alloc(sizeof *masks);
    int nmasks = masks ? privacy_detect(&img, &out, whole_line, masks) : -1;
    ocr_free(&out);
    if (nmasks < 0) {
        mem_free(masks);
        img_destroy(&img);
        ocr_file_err(json, EXIT_FAIL, L"privacy_failed", L"Privacy detection failed\n");
        return EXIT_FAIL;
    }
    size_t npx = (size_t)iw * (size_t)ih;
    uint32_t *orig_px = mem_alloc(npx * 4);
    if (orig_px)
        memcpy(orig_px, img.px, npx * 4);
    Surf dst = surf_img(&img, 0, 0);
    Surf src = orig_px ? (Surf){orig_px, iw, 0, 0, {0, 0, iw, ih}} : dst;
    for (int i = 0; i < nmasks; i++) {
        RECT r = masks->rect[i];
        int blk = privacy_block(r);
        if (blur)
            d_gaussian_blur(&dst, &src, r, blk);
        else
            d_mosaic(&dst, &src, r, blk);
    }
    mem_free(orig_px);
    for (size_t i = 0; i < npx; i++)
        img.px[i] |= 0xFF000000u;
    bool saved = image_save(argv[3], img.px, iw, iw, ih);
    img_destroy(&img);
    if (!saved) {
        mem_free(masks);
        Str msg = {0};
        str_addf(&msg, T(SAVE_FAILED), argv[3]);
        ocr_file_err(json, EXIT_FAIL, L"save_failed", msg.p ? msg.p : L"");
        str_free(&msg);
        return EXIT_FAIL;
    }
    if (json) {
        Str j = {0};
        str_add(&j, L"{\"ok\":true,\"path\":");
        str_add_json(&j, argv[3]);
        str_addf(&j, L",\"masks\":%d,\"blur\":%s,\"whole_line\":%s,\"width\":%d,\"height\":%d,\"boxes\":[",
                 nmasks, blur ? L"true" : L"false", whole_line ? L"true" : L"false", iw, ih);
        for (int i = 0; i < nmasks; i++) {
            RECT r = masks->rect[i];
            if (i) str_add(&j, L",");
            str_addf(&j, L"{\"x\":%d,\"y\":%d,\"width\":%d,\"height\":%d}",
                     (int)r.left, (int)r.top, (int)(r.right - r.left), (int)(r.bottom - r.top));
        }
        str_add(&j, L"]}\n");
        write_utf8_out(j.p, j.n);
        str_free(&j);
    } else {
        Str m = {0};
        str_addf(&m, T(PRIVACY_DONE), nmasks, argv[3]);
        write_utf8_out(m.p, m.n);
        str_free(&m);
    }
    mem_free(masks);
    return EXIT_OK;
}

/* Mica.exe --ocr: load the module, then do what comes down the pipe */
int ocr_helper(int argc, WCHAR **argv)
{
    if (argc > 1 && arg_eq(argv[1], L"--ocr-check"))
        return (ocr_installed() || ocr_packed()) ? EXIT_OK : EXIT_FAIL;
    if (argc > 1 && arg_eq(argv[1], L"--ocr-file"))
        return ocr_file(argc, argv);
    if (argc > 1 && arg_eq(argv[1], L"--privacy-file"))
        return privacy_file(argc, argv);
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = hub_proc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = HUB_CLASS;
    RegisterClassW(&wc);
    U.hub = CreateWindowExW(0, HUB_CLASS, NULL, 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, wc.hInstance, NULL);
    if (!U.hub)
        return EXIT_FAIL;
    U.idle = GetTickCount();
    HANDLE th = CreateThread(NULL, 0, pipe_thread, NULL, 0, NULL);
    if (!th)
        return EXIT_FAIL;
    CloseHandle(th);
    models_warm(); /* jobs that came meanwhile wait in the queue */
    SetTimer(U.hub, TIMER_IDLE, 2000, NULL);
    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        if (translate_message(&m) || tr_card_message(&m)) continue;
        if (U.panel && (m.hwnd == U.panel || IsChild(U.panel, m.hwnd))) {
            if (m.message == WM_KEYDOWN && GetKeyState(VK_CONTROL) < 0 && m.wParam == VK_RETURN) {
                ocr_panel_copy(); /* Ctrl+Enter: like the copy button */
                continue;
            }
            if (m.message == WM_KEYDOWN && GetKeyState(VK_CONTROL) < 0 && m.wParam == 'A' && m.hwnd == U.edit) {
                SendMessageW(U.edit, EM_SETSEL, 0, -1);
                continue;
            }
            if (IsDialogMessageW(U.panel, &m)) /* Tab between the controls, Esc closes */
                continue;
        }
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    return EXIT_OK;
}
