/* Image translation: OCR boxes re-typeset in the target language, and the card that shows it beside the selection. */
#include "translate/translate_picture_internal.h"
#include "translate/translate_offline.h"
#include "image/image.h"
#include "pin/pin.h"
#include "core/config.h"
#include <dwmapi.h>
#include <windowsx.h>

/* ---- the capture's translation: the picture over the selection, a card beside it ----
 *
 * Both windows belong to the capture window, so they stay above it and go with it. The
 * layer shows the translated picture exactly where the selection is and lets the mouse
 * through to the capture; the card holds the text, the languages, the service and what
 * can be done with the result. Translation runs on a thread; its result comes back to a
 * message-only window that outlives the card. */

TrCardState g_tr_card;
#define C g_tr_card

/* The service and the languages, as the translation window last left them. */
static void prefs_load(void)
{
    tr_preferences(&C.service_id, C.source, C.target, false);
    TrService *s = mem_alloc(sizeof *s);
    C.service[0] = 0;
    if (s && tr_load(C.service_id, s))
        lstrcpynW(C.service, s->name, COUNTOF(C.service));
    mem_free(s);
}

static void status_set(const WCHAR *text, bool ok, bool error)
{
    lstrcpynW(C.status, text ? text : L"", COUNTOF(C.status));
    C.ok = ok;
    C.error = error;
    if (C.card)
        InvalidateRect(C.card, NULL, FALSE);
}

/* ---- translating ---- */

static void job_free(CardJob *j)
{
    tr_picture_release(j->picture);
    img_destroy(&j->image);
    str_free(&j->result.text);
    if (j->cancel)
        CloseHandle(j->cancel);
    mem_free(j);
}

static DWORD WINAPI card_worker(void *arg)
{
    CardJob *j = arg;
    tr_picture_run(j->picture, &j->service, j->source, j->target, j->cancel, &j->result, &j->image);
    PostMessageW(C.hub, WM_CARD_DONE, 0, (LPARAM)j);
    return 0;
}

static void card_cancel(void)
{
    if (C.job)
        SetEvent(C.job->cancel);
    C.job = NULL;
}

static void spin(bool on)
{
    C.busy = on;
    if (!C.card)
        return;
    if (on)
        SetTimer(C.card, TIMER_SPIN, 80, NULL);
    else
        KillTimer(C.card, TIMER_SPIN);
}

static void card_translate(void)
{
    card_cancel();
    C.retry_id = -1;
    img_destroy(&C.image);
    str_free(&C.text);
    tr_card_set_edit_text(L"");
    tr_card_layer_show();
    CardJob *j = mem_alloc(sizeof *j);
    if (!j) {
        spin(false);
        status_set(T(NO_MEMORY), false, true);
        return;
    }
    if (!tr_load(C.service_id, &j->service)) {
        mem_free(j);
        spin(false);
        status_set(T(TR_CONFIG_ERROR), false, true);
        return;
    }
    lstrcpynW(j->source, C.source, COUNTOF(j->source));
    lstrcpynW(j->target, C.target, COUNTOF(j->target));
    j->cancel = CreateEventW(NULL, TRUE, FALSE, NULL);
    j->picture = C.picture;
    InterlockedIncrement(&C.picture->refs);
    HANDLE th = j->cancel ? CreateThread(NULL, 0, card_worker, j, 0, NULL) : NULL;
    if (!th) {
        job_free(j);
        spin(false);
        status_set(tr_error(TR_NETWORK), false, true);
        return;
    }
    CloseHandle(th);
    C.job = j;
    C.jobs++;
    spin(true);
    status_set(T(TR_WORKING), false, false);
    tr_card_fit(false);
}

static void card_done(CardJob *j)
{
    C.jobs--;
    if (j != C.job || !tr_card_shown()) { /* cancelled, or the card has gone meanwhile */
        job_free(j);
        return;
    }
    C.job = NULL;
    C.retry_id = -1;
    spin(false);
    int code = j->result.code;
    Str line = {0};
    if (code == TR_OK || code == TR_LAYOUT) {
        C.text = j->result.text;
        memset(&j->result.text, 0, sizeof j->result.text);
        tr_card_set_edit_text(C.text.p ? C.text.p : L"");
        C.image = j->image; /* none for TR_LAYOUT: a picture with text cut off is never shown or given */
        memset(&j->image, 0, sizeof j->image);
        if (code == TR_LAYOUT) {
            str_add(&line, T(TR_PIC_LAYOUT));
        } else {
            str_add(&line, T(TR_SUCCESS));
            if (j->result.detected[0]) {
                const WCHAR *dst_code = j->result.target[0] ? j->result.target : j->target;
                str_addf(&line, L" \x00B7 %s \x2192 %s",
                         tr_code_name(tr_code_index(j->result.detected)),
                         tr_code_name(tr_code_index(dst_code)));
            }
            str_add(&line, L" \x00B7 ");
            str_add_ms(&line, j->result.ms);
            str_add(&line, L" ms");
        }
        C.original = false;
        status_set(line.p, code == TR_OK && C.image.px != NULL, false);
        tr_card_layer_show();
    } else {
        str_add(&line, tr_error(code));
        if (j->result.status)
            str_addf(&line, L" (HTTP %u)", j->result.status);
        else if (j->result.error)
            str_addf(&line, L" (%u)", j->result.error);
        if (tr_can_switch_retry(j->service.id, code))
            C.retry_id = tr_fallback_service(j->service.id);
        status_set(line.p, false, code != TR_CANCEL);
    }
    str_free(&line);
    job_free(j);
    tr_card_fit(false);
}

static LRESULT CALLBACK card_hub_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_CARD_DONE) {
        card_done((CardJob *)lp);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

/* ---- what the card does ---- */

static void card_close(bool by_user)
{
    card_cancel();
    C.retry_id = -1;
    spin(false);
    C.sb_drag = C.sb_on = false;
    C.sb_wheel = 0;
    if (C.card && GetCapture() == C.card)
        ReleaseCapture();
    bool focused = C.card && GetForegroundWindow() == C.card;
    if (C.layer)
        ShowWindow(C.layer, SW_HIDE);
    if (C.card)
        ShowWindow(C.card, SW_HIDE);
    tr_picture_release(C.picture);
    C.picture = NULL;
    img_destroy(&C.image);
    str_free(&C.text);
    if (by_user && focused && IsWindow(C.owner))
        SetForegroundWindow(C.owner); /* the keyboard back to the capture */
}

/* A result taken: the capture is done, and a short notice says so where it was. */
static void card_finish(const WCHAR *line, const WCHAR *more)
{
    RECT at = C.at;
    Str keep = {0};
    if (more)
        str_add(&keep, more); /* the card's text goes with it */
    card_close(false);
    ocr_end_capture();
    if (line)
        ocr_notice(line, keep.p, at);
    str_free(&keep);
}

static void retranslate(void)
{
    int id = C.service_id;
    if (!tr_preferences(&id, C.source, C.target, true))
        status_set(T(SETTINGS_SAVE_FAILED), false, true);
    prefs_load();
    if (C.picture)
        card_translate();
    tr_card_fit(false);
}

static int card_menu(HMENU m, int k)
{
    POINT p = {C.hit[k].left, C.hit[k].bottom + tr_card_cp(4)};
    ClientToScreen(C.card, &p);
    SetForegroundWindow(C.card); /* a menu closes on a click elsewhere only for the foreground window */
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_NONOTIFY | TPM_LEFTALIGN | TPM_TOPALIGN, p.x, p.y, 0, C.card, NULL);
    PostMessageW(C.card, WM_NULL, 0, 0);
    if (IsWindow(C.owner))
        SetForegroundWindow(C.owner);
    return cmd;
}

static void card_click(int k)
{
    if (!tr_card_key_enabled(k))
        return;
    switch (k) {
    case K_SOURCE:
    case K_TARGET: {
        HMENU m = CreatePopupMenu();
        WCHAR *code = k == K_SOURCE ? C.source : C.target;
        int now = tr_card_code_index(code);
        for (int i = k == K_SOURCE ? 0 : 1; i < TR_CODES; i++)
            AppendMenuW(m, MF_STRING | (i == now ? MF_CHECKED : 0), (UINT_PTR)i + 1, tr_code_name(i));
        int cmd = card_menu(m, k);
        DestroyMenu(m);
        if (cmd > 0 && cmd - 1 != now) {
            lstrcpynW(code, tr_codes[cmd - 1], 32);
            retranslate();
        }
        break;
    }
    case K_SWAP: {
        WCHAR t[32];
        lstrcpyW(t, C.source);
        lstrcpyW(C.source, C.target);
        lstrcpyW(C.target, t);
        retranslate();
        break;
    }
    case K_SERVICE: {
        HMENU m = CreatePopupMenu();
        TrService *s = mem_alloc(sizeof *s);
        if (s) {
            int ids[TR_LAST_ID + 1];
            int n = tr_service_order(ids, COUNTOF(ids));
            for (int i = 0; i < n; i++)
                if (tr_load(ids[i], s))
                    AppendMenuW(m, MF_STRING | (ids[i] == C.service_id ? MF_CHECKED : 0),
                                (UINT_PTR)ids[i] + 2, s->name);
        }
        mem_free(s);
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        AppendMenuW(m, MF_STRING, 1, T(TR_SERVICES_LABEL));
        int cmd = card_menu(m, k);
        DestroyMenu(m);
        if (cmd == 1) {
            translate_manage(C.card); /* the services' editor, above the card */
            if (tr_card_shown())
                retranslate();
        } else if (cmd >= 2 && cmd - 2 != C.service_id) {
            C.service_id = cmd - 2;
            retranslate();
        }
        break;
    }
    case K_RETRY:
        if (C.retry_id >= 0) {
            C.service_id = C.retry_id;
            C.retry_id = -1;
            retranslate();
        }
        break;
    case K_FOLD:
        C.collapsed = !C.collapsed;
        C.hover = K_NONE;
        if (C.collapsed && GetForegroundWindow() == C.card && IsWindow(C.owner))
            SetForegroundWindow(C.owner);
        tr_card_fit(!C.moved);
        break;
    case K_CLOSE: card_close(true); break;
    case K_ORIGINAL:
    case K_RESULT:
        C.original = k == K_ORIGINAL;
        tr_card_layer_show();
        InvalidateRect(C.card, NULL, FALSE);
        break;
    case K_COPY_TEXT:
        if (clip_put_text(C.card, C.text.p))
            card_finish(T(PIN_COPIED), C.text.p);
        else
            status_set(T(COPY_FAILED), false, true);
        break;
    case K_COPY_IMAGE: {
        const Img *im = tr_card_shown_image();
        if (clip_put_image(C.card, im->px, im->w, im->w, im->h))
            card_finish(T(PIN_COPIED), NULL);
        else
            status_set(T(COPY_FAILED), false, true);
        break;
    }
    case K_PIN: {
        POINT at = {C.at.left, C.at.top}; /* where the selection was: the picture stays in its place */
        if (pin_send(tr_card_shown_image(), &at))
            card_finish(NULL, NULL);
        else
            status_set(T(PIN_FAILED), false, true);
        break;
    }
    case K_SAVE: {
        const Img *im = tr_card_shown_image();
        Img copy = {0};
        if (!img_create(&copy, im->w, im->h)) {
            status_set(T(TR_PIC_SAVE_ERROR), false, true);
            break;
        }
        memcpy(copy.px, im->px, (size_t)im->w * im->h * 4);
        RECT at = C.at;
        card_finish(NULL, NULL); /* the capture is gone before the dialog comes */
        WCHAR path[MAX_PATH * 2] = {0};
        if (save_dialog(path, COUNTOF(path), at.left, at.top) && !image_save(path, copy.px, copy.w, copy.w, copy.h))
            ocr_notice(T(TR_PIC_SAVE_ERROR), path, at);
        img_destroy(&copy);
        break;
    }
    }
}

static int card_hit(POINT p)
{
    for (int k = K_NONE + 1; k < K_COUNT; k++)
        if (PtInRect(&C.hit[k], p))
            return k;
    return K_NONE;
}

static LRESULT CALLBACK edit_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_MOUSEWHEEL && C.sb_on) {
        tr_card_scroll_wheel(wp);
        return 0;
    }
    WNDPROC base = C.edit_proc;
    bool track = base && C.sb_on &&
        (m == WM_VSCROLL || m == WM_KEYDOWN || m == WM_KEYUP || m == WM_LBUTTONUP ||
         (m == WM_MOUSEMOVE && (wp & MK_LBUTTON)) || m == EM_LINESCROLL || m == EM_SCROLL || m == EM_SETSEL ||
         m == EM_SCROLLCARET);
    int prev = track ? (int)CallWindowProcW(base, h, EM_GETFIRSTVISIBLELINE, 0, 0) : 0;
    LRESULT res = base ? CallWindowProcW(base, h, m, wp, lp) : DefWindowProcW(h, m, wp, lp);
    if (track && C.sb_on && C.edit_proc && (int)CallWindowProcW(base, h, EM_GETFIRSTVISIBLELINE, 0, 0) != prev) {
        tr_card_scroll_sync();
        if (C.card)
            InvalidateRect(C.card, &C.sb_track, FALSE);
    } else if (m == WM_NCDESTROY) {
        C.edit_proc = NULL;
    }
    return res;
}

static LRESULT CALLBACK card_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_PAINT: tr_card_paint(h); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_DPICHANGED:
    case WM_DISPLAYCHANGE: {
        UINT dpi = (m == WM_DPICHANGED) ? HIWORD(wp) : GetDpiForWindow(h);
        float s = (dpi ? dpi : 96) / 96.f;
        if (s != C.s) {
            C.s = s;
            tr_card_fonts_make();
            if (C.edit)
                SendMessageW(C.edit, WM_SETFONT, (WPARAM)C.body, TRUE);
        }
        if (IsWindowVisible(h))
            tr_card_fit(!C.moved);
        return 0;
    }
    case WM_EXITSIZEMOVE:
        C.moved = true;
        return 0;
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC:
        SetTextColor((HDC)wp, tr_card_cref(C.c->ink));
        SetBkColor((HDC)wp, tr_card_cref(C.c->well));
        return (LRESULT)C.well_brush;
    case WM_MOUSEACTIVATE: { /* the keyboard stays with the capture, unless the text is to be selected */
        DWORD pos = GetMessagePos();
        POINT p = {GET_X_LPARAM(pos), GET_Y_LPARAM(pos)};
        return WindowFromPoint(p) == C.edit ? MA_ACTIVATE : MA_NOACTIVATE;
    }
    case WM_NCHITTEST: { /* the bar at the top, where it is empty, moves the card */
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(h, &p);
        return p.y < tr_card_cp(HEAD_H) && card_hit(p) == K_NONE ? HTCAPTION : HTCLIENT;
    }
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT && (HWND)wp == h) {
            bool hand = C.hover != K_NONE && C.hover != K_SCROLL && tr_card_key_enabled(C.hover);
            SetCursor(LoadCursorW(NULL, hand ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_MOUSEWHEEL:
        if (C.sb_on) {
            tr_card_scroll_wheel(wp);
            return 0;
        }
        break;
    case WM_MOUSEMOVE: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (C.collapsed && C.down == K_FOLD) {
            int dx = GetSystemMetrics(SM_CXDRAG), dy = GetSystemMetrics(SM_CYDRAG);
            if (!C.dragging && p.x > C.press.x - dx && p.x < C.press.x + dx &&
                p.y > C.press.y - dy && p.y < C.press.y + dy)
                return 0;
            C.dragging = C.moved = true;
            ClientToScreen(h, &p);
            MONITORINFO mi = {sizeof mi};
            GetMonitorInfoW(MonitorFromRect(&C.at, MONITOR_DEFAULTTONEAREST), &mi);
            int gap = tr_card_cp(10);
            int x = CLAMPI(p.x - C.press.x, mi.rcWork.left + gap, mi.rcWork.right - gap - C.w);
            int y = CLAMPI(p.y - C.press.y, mi.rcWork.top + gap, mi.rcWork.bottom - gap - C.w);
            SetWindowPos(h, NULL, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        if (C.sb_drag && C.sb_on && C.edit) {
            int total = (int)SendMessageW(C.edit, EM_GETLINECOUNT, 0, 0);
            int first = (int)SendMessageW(C.edit, EM_GETFIRSTVISIBLELINE, 0, 0);
            RECT cr = {0};
            GetClientRect(C.edit, &cr);
            int vis = MAXI(1, (cr.bottom - cr.top) / MAXI(1, C.line_h));
            int max_first = MAXI(1, total - vis);
            int track_h = C.sb_track.bottom - C.sb_track.top;
            int th = C.sb_thumb.bottom - C.sb_thumb.top;
            int span = MAXI(1, track_h - th);
            int top = CLAMPI(p.y - C.sb_drag_off, C.sb_track.top, C.sb_track.bottom - th);
            int target = ((top - C.sb_track.top) * max_first + span / 2) / span;
            if (target != first)
                SendMessageW(C.edit, EM_LINESCROLL, 0, target - first);
            tr_card_scroll_sync();
            InvalidateRect(h, &C.sb_track, FALSE);
            return 0;
        }
        int at = card_hit(p);
        if (at != C.hover) {
            C.hover = at;
            InvalidateRect(h, NULL, FALSE);
            bool hand = at != K_NONE && at != K_SCROLL && tr_card_key_enabled(at);
            SetCursor(LoadCursorW(NULL, hand ? IDC_HAND : IDC_ARROW));
        }
        TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (!C.sb_drag && !(C.collapsed && C.down == K_FOLD)) {
            C.hover = C.down = K_NONE;
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_LBUTTONDOWN: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        C.down = card_hit(p);
        C.press = p;
        if (C.down == K_SCROLL && C.sb_on && C.edit) {
            if (PtInRect(&C.sb_thumb, p)) {
                C.sb_drag = true;
                C.sb_drag_off = p.y - C.sb_thumb.top;
                SetCapture(h);
                InvalidateRect(h, &C.sb_track, FALSE);
            } else {
                C.down = K_NONE;
                RECT cr = {0};
                GetClientRect(C.edit, &cr);
                int vis = MAXI(1, (cr.bottom - cr.top) / MAXI(1, C.line_h));
                SendMessageW(C.edit, EM_LINESCROLL, 0, p.y < C.sb_thumb.top ? -vis : vis);
                tr_card_scroll_sync();
                InvalidateRect(h, &C.sb_track, FALSE);
            }
            return 0;
        }
        SetCapture(h);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    case WM_LBUTTONUP: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        int at = card_hit(p), was = C.down;
        bool dragged = C.dragging || C.sb_drag || was == K_SCROLL;
        C.down = K_NONE;
        C.dragging = C.sb_drag = false;
        if (GetCapture() == h)
            ReleaseCapture();
        InvalidateRect(h, NULL, FALSE);
        if (!dragged && at != K_NONE && at == was)
            card_click(at);
        return 0;
    }
    case WM_CAPTURECHANGED:
        if (C.sb_drag || C.down != K_NONE) {
            C.dragging = C.sb_drag = false;
            C.down = K_NONE;
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_TIMER:
        if (wp == TIMER_SPIN) {
            C.spin = (C.spin + 1) % 8;
            InvalidateRect(h, &C.status_rc, FALSE);
        }
        return 0;
    case WM_DESTROY: /* the capture window took it along */
        card_cancel();
        C.busy = false;
        C.sb_on = C.sb_drag = false;
        C.sb_wheel = 0;
        C.sb_track = C.sb_thumb = (RECT){0};
        C.edit_proc = NULL;
        C.card = C.edit = NULL;
        img_destroy(&C.canvas);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

static LRESULT CALLBACK layer_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_NCHITTEST: return HTTRANSPARENT; /* the capture beneath gets the mouse */
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        if (tr_card_image_ready()) {
            const Img *im = tr_card_shown_image();
            BitBlt(dc, 0, 0, im->w, im->h, im->dc, 0, 0, SRCCOPY);
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_TIMER:
        C.alpha = MINI(255, C.alpha + 40);
        SetLayeredWindowAttributes(h, 0, (BYTE)C.alpha, LWA_ALPHA);
        if (C.alpha == 255)
            KillTimer(h, TIMER_FADE);
        return 0;
    case WM_DESTROY: C.layer = NULL; return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

static bool card_make(HWND owner, float s)
{
    HINSTANCE inst = GetModuleHandleW(NULL);
    WNDCLASSW wc = {0};
    wc.hInstance = inst;
    if (!C.hub) {
        wc.lpfnWndProc = card_hub_proc;
        wc.lpszClassName = L"Mica.trcard.hub";
        RegisterClassW(&wc);
        C.hub = CreateWindowExW(0, wc.lpszClassName, NULL, 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, inst, NULL);
        if (!C.hub)
            return false;
    }
    Config cfg;
    config_load(&cfg);
    HIGHCONTRASTW hc = {sizeof hc};
    C.high_contrast = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof hc, &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON) != 0;
    bool dark = !C.high_contrast && theme_is_dark(cfg.theme);
    tr_card_theme_init(dark);
    if (C.well_brush)
        DeleteObject(C.well_brush);
    C.well_brush = CreateSolidBrush(tr_card_cref(C.c->well));
    C.s = s;
    tr_card_fonts_make();
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpfnWndProc = layer_proc;
    wc.lpszClassName = LAYER_CLASS;
    RegisterClassW(&wc);
    wc.lpfnWndProc = card_proc;
    wc.lpszClassName = TR_CARD_CLASS;
    wc.style = CS_DROPSHADOW;
    RegisterClassW(&wc);
    if (!C.layer)
        C.layer = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST,
                                  LAYER_CLASS, L"Mica", WS_POPUP, 0, 0, 0, 0, owner, NULL, inst, NULL);
    C.card = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, TR_CARD_CLASS, L"Mica", WS_POPUP | WS_CLIPCHILDREN,
                             0, 0, 0, 0, owner, NULL, inst, NULL);
    if (!C.card)
        return false;
    int round = 2; /* DWMWCP_ROUND, Windows 11; ignored before */
    DwmSetWindowAttribute(C.card, 33, &round, sizeof round);
    BOOL use_dark = dark;
    DwmSetWindowAttribute(C.card, 20, &use_dark, sizeof use_dark);
    COLORREF bcol = C.high_contrast ? 0xFFFFFFFF : tr_card_cref(C.c->hair);
    DwmSetWindowAttribute(C.card, 34, &bcol, sizeof bcol);
    C.edit = CreateWindowExW(0, L"EDIT", NULL, WS_CHILD | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL |
                             ES_NOHIDESEL, 0, 0, 0, 0, C.card, NULL, inst, NULL);
    C.edit_proc = C.edit ? (WNDPROC)SetWindowLongPtrW(C.edit, GWLP_WNDPROC, (LONG_PTR)edit_proc) : NULL;
    SendMessageW(C.edit, WM_SETFONT, (WPARAM)C.body, 0);
    SendMessageW(C.edit, EM_SETLIMITTEXT, 0, 0);
    SendMessageW(C.edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
    return true;
}

/* ---- the OCR helper's side ---- */

void tr_card_place(HWND owner, RECT at)
{
    if (C.card && GetCapture() == C.card)
        ReleaseCapture();
    card_cancel();
    tr_picture_release(C.picture);
    C.picture = NULL;
    img_destroy(&C.image);
    str_free(&C.text);
    POINT mid = {(at.left + at.right) / 2, (at.top + at.bottom) / 2};
    float s = dpi_scale_at(mid);
    if (C.card && (C.owner != owner || s != C.s || !tr_card_shown())) {
        DestroyWindow(C.card); /* another capture window or scaling, or a new start: the theme may have changed */
        if (C.layer)
            DestroyWindow(C.layer);
    }
    C.owner = owner;
    C.at = at;
    C.collapsed = true;
    C.moved = C.dragging = false;
    C.paused = C.original = false;
    C.retry_id = -1;
    C.hover = C.down = K_NONE;
    if (!C.card && !card_make(owner, s))
        return;
    prefs_load();
    tr_card_set_edit_text(L"");
    tr_card_layer_show();
    spin(true);
    status_set(T(OCR_WORKING), false, false);
    tr_card_fit(true);
}

void tr_card_status(const WCHAR *line, const WCHAR *more)
{
    if (!tr_card_shown())
        return;
    C.retry_id = -1;
    spin(false);
    status_set(line, false, more != NULL);
    tr_card_set_edit_text(more ? more : L""); /* a reason, not a translation to copy */
    tr_card_fit(false);
}

void tr_card_start(const Img *image, const OcrOut *layout)
{
    if (!tr_card_shown())
        return;
    C.picture = tr_picture_create(image, layout);
    if (C.picture)
        card_translate();
    else
        tr_card_status(tr_error(TR_NETWORK), NULL);
}

void tr_card_picture(HWND owner, RECT at, TrPicture *picture)
{
    tr_card_place(owner, at);
    if (!tr_card_shown())
        return;
    InterlockedIncrement(&picture->refs);
    C.picture = picture;
    card_translate();
}

void tr_card_pause(bool pause)
{
    if (!tr_card_shown())
        return;
    C.paused = pause;
    tr_card_layer_show();
}

void tr_card_hide(void) { card_close(false); }

bool tr_card_busy(void) { return tr_card_shown() || C.jobs > 0; }

bool tr_card_message(MSG *m)
{
    if (!C.card || m->message != WM_KEYDOWN || (m->hwnd != C.card && !IsChild(C.card, m->hwnd)))
        return false;
    if (m->wParam == VK_ESCAPE) {
        card_close(true);
        return true;
    }
    if (m->wParam == 'A' && GetKeyState(VK_CONTROL) < 0 && m->hwnd == C.edit) {
        SendMessageW(C.edit, EM_SETSEL, 0, -1);
        return true;
    }
    return false;
}
