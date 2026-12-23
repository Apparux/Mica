/* Text recognition as the background program drives it.
 *
 * Everything the user sees of it lives in a helper process (Mica.exe --ocr): the
 * module's 20 MB, the text panel with its edit control, the notice. The background
 * program only hands over pictures, so nothing of this is ever loaded into it, and
 * all of it is gone when the helper leaves.
 *
 *   ocr_warm()      the mouse is over a text button: start the helper, so the module
 *                   is loaded by the click
 *   ocr_panel()     "recognize text": show the panel beside the selection, or hide it
 *   ocr_follow()    called by the capture's refresh while the panel shows: a selection
 *                   that changed is read again
 *   ocr_copy()      "copy text": the selection's text straight to the clipboard
 *   ocr_translate() "translate": the selection's picture translated where it is, with a
 *                   card beside it (translate_picture.c); it follows the selection like the panel
 *   ocr_hide()      the capture ends, or does something else
 * Each is a small message down the pipe to the helper's standard input; a picture
 * travels as a file mapping. */
#include "ocr/ocr_internal.h"
#include "pin/pin.h"
#include "ui/notice.h"
#include "shared/draw/draw.h"
#include "overlay/ov_style.h"
#include "core/lang.h"
#include "overlay/overlay.h"
#include "settings/settings.h"
#include "capture/shot.h"
#include "overlay/ov_layout.inc"
_Static_assert(IC_BEAUTIFY - IC_UNDO == B_BEAUTIFY - B_UNDO, "toolbar command icons stay in ID order");
_Static_assert(S_TIP_BEAUTIFY - S_TIP_UNDO == B_BEAUTIFY - B_UNDO, "toolbar command tips stay in ID order");

extern uint8_t O[]; /* the capture's state, laid out as ov_layout.inc says */
void enter_edit(const RECT *r);
void ov_cancel(void);
#define OV_I32(f) (*(int32_t *)(O + (f)))
#define OV_RC(f) ((RECT *)(O + (f)))

void finish(int act);
void refresh(void);
bool ov_begin(void);
bool ov_active(void);

uint8_t ocr_panel_on; /* read by refresh(): call ocr_follow() */
uint8_t ocr_there;

static struct {
    SRWLOCK lock;
    HANDLE proc, pipe; /* the helper and the pipe to its standard input */
    RECT sent;         /* the selection the panel was last given */
    bool seen;         /* the panel has been on the screen */
    bool paused;       /* the translated picture stepped aside while the selection is dragged */
    uint32_t mode;     /* OP_PANEL, OP_TRANSLATE or a pending OP_PRIVACY scan */
    uint32_t serial;   /* changes with every submitted privacy snapshot */
    volatile LONG ov_gen; /* active live-text scan generation for capture overlay */
    int then;          /* 1 show text, 2 copy, 3 translate, 4 redact */
} H;

/* Whether the module is installed decides what the toolbar offers. Looked up when it
 * can have changed, never on the way to a capture. */
static bool pp_available, system_available, probe_pending, using_small;
static const WCHAR *const *helper_tr;
static uint32_t helper_font_gen;
static void helper_drop(void);

static DWORD WINAPI probe_thread(void *arg)
{
    WCHAR exe[MAX_PATH * 2];
    bool found = false;
    if (GetModuleFileNameW(NULL, exe, COUNTOF(exe))) {
        Str cmd = {0}; str_add_quoted(&cmd, exe); str_add(&cmd, L" --ocr-probe");
        STARTUPINFOW si = {.cb = sizeof si}; PROCESS_INFORMATION pi;
        if (cmd.p && CreateProcessW(exe, cmd.p, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
            DWORD status = EXIT_FAIL;
            if (WaitForSingleObject(pi.hProcess, 15000) == WAIT_OBJECT_0)
                found = GetExitCodeProcess(pi.hProcess, &status) && status == EXIT_OK;
            else TerminateProcess(pi.hProcess, EXIT_FAIL);
            CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
        }
        str_free(&cmd);
    }
    PostMessageW((HWND)arg, WM_APP_OCR_AVAILABLE, found, 0);
    return 0;
}

void ocr_refresh(HWND daemon)
{
    bool small = ocr_small_selected() && ocr_small_installed();
    bool ui_changed = (helper_tr && helper_tr != g_tr) || (helper_font_gen && helper_font_gen != g_ui_font_gen);
    if (small != using_small || ui_changed) {
        AcquireSRWLockExclusive(&H.lock);
        helper_drop();
        ReleaseSRWLockExclusive(&H.lock);
        using_small = small;
        helper_tr = g_tr;
        helper_font_gen = g_ui_font_gen;
    }
    pp_available = ocr_installed() || ocr_packed();
    ocr_there = pp_available || system_available;
    if (!pp_available && !probe_pending) {
        HANDLE th = CreateThread(NULL, 0, probe_thread, daemon, 0, NULL);
        if (th) { probe_pending = true; CloseHandle(th); }
    }
}

bool ocr_probe_done(bool available)
{
    probe_pending = false;
    system_available = available;
    bool previous = ocr_there;
    ocr_there = pp_available || system_available;
    return previous != ocr_there;
}

static void helper_drop(void)
{
    if (H.proc) {
        CloseHandle(H.proc);
        CloseHandle(H.pipe);
        H.proc = H.pipe = NULL;
    }
}

static bool helper_start(void)
{
    if (H.proc && WaitForSingleObject(H.proc, 0) == WAIT_TIMEOUT)
        return true;
    helper_drop();
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
    HANDLE rd = NULL, wr = NULL;
    WCHAR exe[MAX_PATH * 2];
    if (!helper_exe(L"--ocr", exe, COUNTOF(exe)) || !CreatePipe(&rd, &wr, &sa, 0))
        return false;
    Str cmd = {0};
    str_add_quoted(&cmd, exe);
    str_add(&cmd, L" --ocr");
    STARTUPINFOW si = {sizeof si};
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_FORCEOFFFEEDBACK;
    si.hStdInput = rd;
    PROCESS_INFORMATION pi;
    AllowSetForegroundWindow(ASFW_ANY);
    bool ok = cmd.p && spawn_inheriting(exe, cmd.p, &si, &rd, 1, &pi);
    str_free(&cmd);
    CloseHandle(rd);
    if (!ok) {
        CloseHandle(wr);
        return false;
    }
    CloseHandle(pi.hThread);
    H.proc = pi.hProcess;
    H.pipe = wr;
    helper_tr = g_tr;
    helper_font_gen = g_ui_font_gen;
    return true;
}

static DWORD WINAPI warm_thread(void *arg)
{
    (void)arg;
    AcquireSRWLockExclusive(&H.lock);
    bool running = H.proc && WaitForSingleObject(H.proc, 0) == WAIT_TIMEOUT;
    if (ocr_there && helper_start() && running) { /* it may have let go of its models; a new one loads them itself */
        Wire wire = {.op = OP_WARM};
        DWORD wrote;
        if (!WriteFile(H.pipe, &wire, sizeof wire, &wrote, NULL) || wrote != sizeof wire) {
            helper_drop();
            helper_start();
        }
    }
    ReleaseSRWLockExclusive(&H.lock);
    return 0;
}

/* On a thread of its own: starting a process takes a few milliseconds, and the
 * caller is drawing a screenshot. */
void ocr_warm(void)
{
    HANDLE th = CreateThread(NULL, 0, warm_thread, NULL, 0, NULL);
    if (th)
        CloseHandle(th);
}

/* A picture for the helper: part of a screenshot, or pixels. */
typedef struct {
    const Shot *sh;
    RECT r; /* in the screenshot */
    const uint32_t *px;
    int w, h;
} Pic;

static bool send_wire(Wire wire, const Pic *pic)
{
    uint32_t op = wire.op;
    HANDLE map = NULL;
    if (op == OP_PRIVACY) {
        wire.serial = ++H.serial;
        wire.whole_line = capture_privacy_whole_line();
        wire.reply = *(HWND *)(O + OV_DAEMON);
    }
    if (pic) {
        wire.w = pic->px ? pic->w : pic->r.right - pic->r.left;
        wire.h = pic->px ? pic->h : pic->r.bottom - pic->r.top;
        if (wire.w <= 0 || wire.h <= 0)
            return false;
        size_t bytes = (size_t)wire.w * wire.h * 4;
        map = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, (DWORD)((uint64_t)bytes >> 32), (DWORD)bytes, NULL);
        void *view = map ? MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, bytes) : NULL;
        if (!view) {
            if (map)
                CloseHandle(map);
            return false;
        }
        if (pic->px)
            memcpy(view, pic->px, bytes);
        else
            shot_copy(pic->sh, pic->r, view, wire.w);
        UnmapViewOfFile(view);
    }
    bool ok = false;
    AcquireSRWLockExclusive(&H.lock);
    for (int attempt = 0; attempt < 2 && !ok; attempt++) {
        bool existing = op == OP_HIDE || op == OP_PAUSE || op == OP_RESUME || op == OP_PIN_CANCEL;
        if (existing ? !H.proc || WaitForSingleObject(H.proc, 0) != WAIT_TIMEOUT : !helper_start())
            break; /* nobody to tell, or no helper to be had */
        HANDLE theirs = NULL;
        DWORD wrote;
        if (map && !DuplicateHandle(GetCurrentProcess(), map, H.proc, &theirs, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
            helper_drop();
            continue;
        }
        wire.map = (uint64_t)(UINT_PTR)theirs;
        ok = WriteFile(H.pipe, &wire, sizeof wire, &wrote, NULL) && wrote == sizeof wire;
        if (!ok)
            helper_drop(); /* it had left: once more, with a new one */
    }
    ReleaseSRWLockExclusive(&H.lock);
    if (map)
        CloseHandle(map);
    return ok;
}

static bool job_send(uint32_t op, const Pic *pic, const RECT *at, HWND owner)
{
    Wire wire = {.op = op, .owner = (uint64_t)(UINT_PTR)owner};
    if (at) wire.at = *at;
    return send_wire(wire, pic);
}

void ocr_pin_scan(int pin_id, const uint32_t *px, int w, int h, float screen, HWND daemon)
{
    if (!ocr_there || w < 8 || h < 8) return;
    Pic pic = {.px = px, .w = w, .h = h};
    send_wire((Wire){.op = OP_PIN_OCR, .pin_id = pin_id, .screen = screen, .reply = daemon}, &pic);
}

void ocr_pin_cancel(int pin_id)
{
    send_wire((Wire){.op = OP_PIN_CANCEL, .pin_id = pin_id}, NULL);
}

static bool helper_sender(HWND sender)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(sender, &pid);
    AcquireSRWLockShared(&H.lock);
    bool ours = H.proc && pid && pid == GetProcessId(H.proc) && WaitForSingleObject(H.proc, 0) == WAIT_TIMEOUT;
    ReleaseSRWLockShared(&H.lock);
    return ours;
}

bool ocr_pin_receive(HWND sender, const COPYDATASTRUCT *cd)
{
    if (!cd->lpData || cd->cbData < sizeof(PinOcrWire) || cd->cbData > PIN_OCR_WIRE_LIMIT ||
        !helper_sender(sender)) return false;
    const PinOcrWire *w = cd->lpData;
    return pin_text_apply(w->pin_id, w, cd->cbData);
}

typedef struct {
    Wire wire;
    HANDLE map;
} OvScanJob;

static DWORD WINAPI ov_scan_thread(void *arg)
{
    OvScanJob *job = arg;
    LONG serial = (LONG)job->wire.serial;
    if (InterlockedCompareExchange(&H.ov_gen, 0, 0) != serial) {
        CloseHandle(job->map);
        mem_free(job);
        return 0;
    }
    bool ok = false;
    AcquireSRWLockExclusive(&H.lock);
    for (int attempt = 0; attempt < 2 && !ok; attempt++) {
        if (InterlockedCompareExchange(&H.ov_gen, 0, 0) != serial || !helper_start() ||
            InterlockedCompareExchange(&H.ov_gen, 0, 0) != serial)
            break;
        HANDLE theirs = NULL;
        DWORD wrote;
        if (!DuplicateHandle(GetCurrentProcess(), job->map, H.proc, &theirs, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
            helper_drop();
            continue;
        }
        job->wire.map = (uint64_t)(UINT_PTR)theirs;
        ok = WriteFile(H.pipe, &job->wire, sizeof job->wire, &wrote, NULL) && wrote == sizeof job->wire;
        if (!ok)
            helper_drop();
    }
    ReleaseSRWLockExclusive(&H.lock);
    CloseHandle(job->map);
    mem_free(job);
    return 0;
}

bool ocr_ov_scan(int serial, RECT sel, float screen, HWND daemon)
{
    if (!ocr_there || !O[OV_PIXELS] || serial <= 0 || !daemon)
        return false;
    const Shot *sh = (const Shot *)(O + OV_SHOT);
    if (sel.left < 0 || sel.top < 0 || sel.right > sh->vw || sel.bottom > sh->vh)
        return false;
    int w = sel.right - sel.left, h = sel.bottom - sel.top;
    if (w < 8 || h < 8 || (uint64_t)w * (uint64_t)h > 16000000ull)
        return false;
    size_t bytes = (size_t)w * (size_t)h * 4;
    HANDLE map = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE,
                                    (DWORD)((uint64_t)bytes >> 32), (DWORD)bytes, NULL);
    void *view = map ? MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, bytes) : NULL;
    if (!view) {
        if (map)
            CloseHandle(map);
        return false;
    }
    shot_copy(sh, sel, view, w);
    UnmapViewOfFile(view);
    OvScanJob *job = mem_alloc(sizeof *job);
    if (!job) {
        CloseHandle(map);
        return false;
    }
    job->map = map;
    job->wire = (Wire){.op = OP_OV_OCR, .w = w, .h = h, .serial = (uint32_t)serial, .screen = screen, .reply = daemon};
    InterlockedExchange(&H.ov_gen, (LONG)serial);
    HANDLE th = CreateThread(NULL, 0, ov_scan_thread, job, 0, NULL);
    if (!th) {
        InterlockedCompareExchange(&H.ov_gen, 0, (LONG)serial);
        CloseHandle(map);
        mem_free(job);
        return false;
    }
    CloseHandle(th);
    return true;
}

void ocr_ov_cancel(void)
{
    InterlockedExchange(&H.ov_gen, 0);
    if (TryAcquireSRWLockExclusive(&H.lock)) {
        if (H.proc && WaitForSingleObject(H.proc, 0) == WAIT_TIMEOUT) {
            Wire w = {.op = OP_OV_CANCEL};
            DWORD wrote;
            if (!WriteFile(H.pipe, &w, sizeof w, &wrote, NULL) || wrote != sizeof w)
                helper_drop();
        }
        ReleaseSRWLockExclusive(&H.lock);
    }
}

bool ocr_ov_receive(HWND sender, const COPYDATASTRUCT *cd)
{
    if (!cd->lpData || cd->cbData < sizeof(PinOcrWire) || cd->cbData > PIN_OCR_WIRE_LIMIT ||
        !helper_sender(sender))
        return false;
    const PinOcrWire *w = cd->lpData;
    return ov_live_text_apply(w->pin_id, w, cd->cbData);
}

/* false once the panel or the card was closed from its own side (Esc, a button) */
static bool panel_alive(void)
{
    HWND p = FindWindowW(PANEL_CLASS, NULL), c = FindWindowW(TR_CARD_CLASS, NULL);
    bool shown = (p && IsWindowVisible(p)) || (c && IsWindowVisible(c)); /* the panel may have become the card */
    if (shown)
        H.seen = true;
    return shown || !H.seen;
}

void ocr_hide(void)
{
    if (!ocr_panel_on)
        return;
    ocr_panel_on = 0;
    H.then = 0;
    H.paused = false;
    job_send(OP_HIDE, NULL, NULL, NULL);
    ov_qr_on_panel_closed();
}

/* the selection: its pixels as they were on the screen (no annotations), and where */
static Pic selection(RECT *at)
{
    const Shot *sh = (const Shot *)(O + OV_SHOT);
    Pic pic = {sh, *OV_RC(OV_SEL), NULL, 0, 0};
    at->left = sh->vx + pic.r.left, at->top = sh->vy + pic.r.top;
    at->right = sh->vx + pic.r.right, at->bottom = sh->vy + pic.r.bottom;
    return pic;
}

void ocr_follow(void)
{
    if (H.then) { /* a text capture: once the selection is made, from the message loop (this is inside a repaint) */
        if (OV_I32(OV_PHASE) != PH_EDIT || OV_I32(OV_DRAG) != DR_NONE)
            return;
        if (H.then != 4) {
            PostMessageW(*(HWND *)(O + OV_DAEMON), WM_APP_OCR_THEN, (WPARAM)H.then, 0);
            H.then = 0;
            ocr_panel_on = 0;
            return;
        }
        /* Keep export gated from mouse-up until this snapshot is applied. */
        H.mode = OP_PRIVACY;
        H.then = 0;
        SetRectEmpty(&H.sent);
    }
    if (OV_I32(OV_PHASE) != PH_EDIT) {
        ocr_hide(); /* back to choosing: there is no selection to read */
        return;
    }
    RECT sel = *OV_RC(OV_SEL);
    int drag = OV_I32(OV_DRAG);
    if (drag != DR_NONE) { /* still being dragged: a translated picture would be in the wrong place */
        if (H.mode == OP_TRANSLATE && !H.paused && (drag == DR_MOVE || drag == DR_RESIZE) &&
            job_send(OP_PAUSE, NULL, NULL, NULL))
            H.paused = true;
        return;
    }
    if (rect_eq(&sel, &H.sent)) { /* read already */
        if (H.paused && job_send(OP_RESUME, NULL, NULL, NULL))
            H.paused = false;
        return;
    }
    if (H.mode != OP_PRIVACY && !panel_alive()) {
        ocr_panel_on = 0;
        return;
    }
    RECT at;
    Pic pic = selection(&at);
    if (job_send(H.mode, &pic, &at, *(HWND *)(O + OV_HWND))) {
        H.sent = sel;
        H.paused = false;
    } else {
        ocr_panel_on = 0;
        if (H.mode == OP_PRIVACY)
            MessageBoxW(*(HWND *)(O + OV_HWND), T(OCR_FAILED), T(PRIVACY_CAPTURE), MB_ICONERROR);
    }
}

static bool module_there(bool privacy)
{
    if (privacy ? pp_available : (ocr_there || probe_pending))
        return true;
    settings_open(L"ocr"); /* where it can be downloaded */
    return false;
}

/* The panel (OP_PANEL) or the translation (OP_TRANSLATE) beside the selection, following it.
 * Asked again for what shows, it goes. */
static void follow_begin(uint32_t mode)
{
    if (mode != OP_PRIVACY && ocr_panel_on && H.mode == mode && panel_alive()) {
        ocr_hide();
        return;
    }
    if (OV_I32(OV_PHASE) == PH_SELECT) { /* choosing: take the highlighted window first */
        RECT hl = *OV_RC(OV_HL);
        if (O[OV_LDOWN] || rect_empty(&hl))
            return;
        enter_edit(&hl);
    }
    if (OV_I32(OV_PHASE) != PH_EDIT || OV_I32(OV_DRAG) != DR_NONE)
        return;
    if (!module_there(mode == OP_PRIVACY)) {
        ov_cancel();
        return;
    }
    memset(&H.sent, 0, sizeof H.sent);
    H.seen = H.paused = false;
    H.mode = mode;
    ocr_panel_on = 1;
    ocr_follow();
    if (mode != OP_PRIVACY) capture_note(END_TEXT, NULL, true);
}

void ocr_panel(void) { follow_begin(OP_PANEL); }
void ocr_translate(void) { follow_begin(OP_TRANSLATE); }
void ocr_privacy(void) { follow_begin(OP_PRIVACY); }

bool privacy_waiting(void)
{
    return ocr_panel_on && (H.then == 4 || (!H.then && H.mode == OP_PRIVACY));
}

/* Only the current helper's result for this live selection can create annotations. */
int privacy_receive(HWND sender, const COPYDATASTRUCT *cd)
{
    if (!privacy_waiting() || H.then || !ov_active() || OV_I32(OV_PHASE) != PH_EDIT ||
        !cd->lpData || cd->cbData < sizeof(uint32_t) || cd->cbData > sizeof(PrivacyMasks) ||
        (cd->cbData - sizeof(uint32_t)) % sizeof(RECT)) return EXIT_CANCELLED;
    const PrivacyMasks *m = cd->lpData;
    if (!helper_sender(sender) || m->selection != H.serial) return EXIT_CANCELLED;
    if (OV_I32(OV_DRAG) != DR_NONE || !rect_eq(&H.sent, OV_RC(OV_SEL))) {
        SetRectEmpty(&H.sent); /* refresh resubmits once the drag ends */
        return EXIT_CANCELLED;
    }
    ocr_panel_on = 0;
    int count = (cd->cbData - sizeof(uint32_t)) / sizeof(RECT);
    RECT bounds = {0, 0, H.sent.right - H.sent.left, H.sent.bottom - H.sent.top};
    for (int i = 0; i < count; ++i) {
        RECT box = rect_isect(bounds, m->rect[i]);
        if (rect_empty(&box) || !rect_eq(&box, &m->rect[i])) return EXIT_FAIL;
    }
    if (!count) return EXIT_NOTHING;
    bool applied = ov_privacy_add(m->rect, count, H.sent);
    refresh();
    return applied ? EXIT_OK : EXIT_FAIL;
}

void ocr_copy(void)
{
    RECT at;
    Pic pic = selection(&at);
    if (module_there(false) && job_send(OP_COPY, &pic, &at, NULL))
        capture_note(END_TEXT, NULL, true);
}

void ocr_then(int mode)
{
    if (!ov_active() || OV_I32(OV_PHASE) != PH_EDIT)
        return;
    if (mode == 2) {
        finish(ACT_OCR);
    } else {
        follow_begin(mode == 4 ? OP_PRIVACY : mode == 3 ? OP_TRANSLATE : OP_PANEL);
        refresh();
    }
}

/* The text hotkeys and `Mica ocr`. While capturing they act on the selection
 * there is; otherwise a capture begins that reads its selection as soon as it is made. */
void ocr_capture(bool copy) { ocr_capture_mode(copy ? 2 : 1); }

bool ocr_capture_mode(int mode)
{
    if (!module_there(mode == 4))
        return false;
    if (ov_active() && OV_I32(OV_PHASE) == PH_EDIT && OV_I32(OV_DRAG) == DR_NONE) {
        ocr_then(mode);
        return true;
    }
    H.then = mode;
    if (mode == 4) ov_auto_copy = 0;
    ocr_panel_on = 1;
    ocr_warm(); /* the module loads while the selection is being made */
    notice_update_hide();
    if (!ov_active() && !ov_begin()) {
        H.then = 0;
        ocr_panel_on = 0;
        return false;
    }
    return true;
}

bool ocr_picture(const uint32_t *px, int w, int h, RECT beside, HWND owner)
{
    Pic pic = {NULL, {0, 0, 0, 0}, px, w, h};
    if (!module_there(false))
        return false;
    H.seen = false;
    H.mode = OP_PANEL;
    return job_send(owner ? OP_PANEL : OP_COPY, &pic, &beside, owner);
}

bool ocr_picture_shown(void)
{
    if (!panel_alive())
        return false;
    if (H.seen)
        return true;
    AcquireSRWLockShared(&H.lock); /* not on the screen yet: only as long as the helper that was asked is there */
    bool lives = H.proc && WaitForSingleObject(H.proc, 0) == WAIT_TIMEOUT;
    ReleaseSRWLockShared(&H.lock);
    return lives;
}

void ocr_picture_hide(void) { job_send(OP_HIDE, NULL, NULL, NULL); }
