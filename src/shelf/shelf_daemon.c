/* Daemon-side Pin Shelf IPC client and helper lifecycle helpers. The helper runs while the shelf holds pictures
 * (it watches the top edge for them) or is open, and leaves by itself when it has been empty and closed for a while. */
#include "shelf/shelf_internal.h"
#include <math.h>

static bool shelf_spawn_helper(const WCHAR *arg)
{
    WCHAR exe[MAX_PATH];
    if (!helper_exe(L"--shelf", exe, COUNTOF(exe)))
        return false;
    Str cmd = {0};
    str_add_quoted(&cmd, exe);
    str_add(&cmd, L" --shelf");
    if (arg && arg[0]) {
        str_add(&cmd, L" ");
        str_add(&cmd, arg);
    }
    STARTUPINFOW si = {sizeof si};
    si.dwFlags = STARTF_FORCEOFFFEEDBACK;
    PROCESS_INFORMATION pi;
    bool ok = cmd.p && CreateProcessW(exe, cmd.p, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi);
    str_free(&cmd);
    if (ok) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    return ok;
}

/* False when the helper was leaving: its window is gone by now, and a new one can be started (it lets go of its
 * mutex before the window goes). True when it took the message, was too slow to answer or could not do it. */
static bool shelf_send(HWND hw, ULONG_PTR id, void *data, DWORD size, UINT timeout)
{
    COPYDATASTRUCT cd = {id, size, data};
    DWORD_PTR res = 0;
    SetLastError(0);
    if (SendMessageTimeoutW(hw, WM_COPYDATA, 0, (LPARAM)&cd, SMTO_ABORTIFHUNG, timeout, &res) && res)
        return true;
    if (GetLastError() == ERROR_TIMEOUT) /* busy: a pin being dragged must not wait any longer */
        return IsWindow(hw);
    for (int i = 0; i < 20; i++) { /* a window on its way out is still one for a moment */
        if (!IsWindow(hw))
            return false;
        Sleep(10);
    }
    return true;
}

void shelf_sync_config(bool enabled, const WCHAR *save_dir, int max_items, int theme, bool once)
{
    HWND hw = FindWindowW(SHELF_CLASS, NULL);
    if (!enabled || once) {
        if (hw)
            PostMessageW(hw, WM_CLOSE, 0, 0);
        return;
    }
    if (hw) {
        ShelfConfigWire cfg = {CLAMPI(max_items, 5, 100), theme};
        COPYDATASTRUCT cd = {IPC_SHELF_CONFIG, sizeof cfg, &cfg};
        DWORD_PTR res = 0;
        SendMessageTimeoutW(hw, WM_COPYDATA, 0, (LPARAM)&cd, SMTO_ABORTIFHUNG, 300, &res);
    } else if (shelf_cache_any(save_dir)) {
        shelf_spawn_helper(NULL);
    }
}

void shelf_shutdown(void)
{
    HWND hw = FindWindowW(SHELF_CLASS, NULL);
    if (hw)
        PostMessageW(hw, WM_CLOSE, 0, 0);
}

void shelf_toggle(bool enabled, int max_items, int theme)
{
    (void)max_items;
    (void)theme;
    if (!enabled)
        return;
    HWND hw = FindWindowW(SHELF_CLASS, NULL);
    if (!hw || !shelf_send(hw, IPC_SHELF_TOGGLE, NULL, 0, 500))
        shelf_spawn_helper(L"--toggle");
}

typedef struct {
    DWORD size;
    int max_items;
    int theme;
    ShelfPixWire *wire;
} ShelfAddJob;

static SRWLOCK g_add_lock = SRWLOCK_INIT;

/* False: no helper took the picture, and trying again can help. */
static bool shelf_add_once(ShelfAddJob *job)
{
    HWND hw = FindWindowW(SHELF_CLASS, NULL);
    if (!hw) {
        HANDLE ev = CreateEventW(NULL, TRUE, FALSE, SHELF_READY_EVENT);
        if (shelf_spawn_helper(NULL) && ev) {
            for (int i = 0; i < 40 && !(hw = FindWindowW(SHELF_CLASS, NULL)); i++)
                WaitForSingleObject(ev, 50);
        }
        if (ev)
            CloseHandle(ev);
    }
    ShelfConfigWire cfg = {CLAMPI(job->max_items, 5, 100), job->theme};
    return hw && shelf_send(hw, IPC_SHELF_CONFIG, &cfg, sizeof cfg, 500) &&
           shelf_send(hw, IPC_SHELF_ADD_PIXELS, job->wire, job->size, 5000);
}

static DWORD WINAPI shelf_add_thread(void *param)
{
    ShelfAddJob *job = param;
    AcquireSRWLockExclusive(&g_add_lock);
    if (!shelf_add_once(job)) /* the empty shelf's helper was leaving */
        shelf_add_once(job);
    ReleaseSRWLockExclusive(&g_add_lock);
    mem_free(job->wire);
    mem_free(job);
    return 0;
}

bool shelf_add_pixels(const uint32_t *px, int stride, int w, int h, bool auto_peek,
                      bool enabled, int max_items, int theme)
{
    if (!enabled || !px || w <= 0 || h <= 0 || stride < w)
        return false;
    uint64_t bytes = sizeof(ShelfPixWire) + (uint64_t)w * (uint64_t)h * 4;
    if (bytes > SHELF_WIRE_LIMIT)
        return false;
    ShelfAddJob *job = mem_alloc(sizeof *job);
    ShelfPixWire *wire = mem_alloc((size_t)bytes);
    if (!job || !wire) {
        mem_free(wire);
        mem_free(job);
        return false;
    }
    wire->w = w;
    wire->h = h;
    wire->auto_peek = auto_peek ? 1 : 0;
    for (int y = 0; y < h; y++)
        memcpy(wire->pixels + (size_t)y * (size_t)w, px + (size_t)y * (size_t)stride, (size_t)w * 4);
    job->size = (DWORD)bytes;
    job->max_items = max_items;
    job->theme = theme;
    job->wire = wire;

    HANDLE th = CreateThread(NULL, 0, shelf_add_thread, job, 0, NULL);
    if (!th) {
        mem_free(wire);
        mem_free(job);
        return false;
    }
    CloseHandle(th);
    return true;
}

bool shelf_pin_drag_check(POINT screen_pt, const RECT *pin_rc, bool dragging, bool enabled)
{
    static bool was_in;
    static HMONITOR last_mon;
    static bool drop_spawned;

    if (!dragging || !enabled) {
        drop_spawned = false;
        if (was_in) {
            was_in = false;
            last_mon = NULL;
            HWND hw = FindWindowW(SHELF_CLASS, NULL);
            if (hw) {
                ShelfDragWire dw = {0, 0, 0};
                COPYDATASTRUCT cd = {IPC_SHELF_PIN_DRAG, sizeof dw, &dw};
                DWORD_PTR res = 0;
                SendMessageTimeoutW(hw, WM_COPYDATA, 0, (LPARAM)&cd, SMTO_ABORTIFHUNG, 80, &res);
            }
        }
        return false;
    }

    HMONITOR mon = MonitorFromPoint(screen_pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = {sizeof mi};
    bool in_zone = false;
    if (mon && GetMonitorInfoW(mon, &mi) && !shelf_point_has_top_neighbor(mon, &mi.rcMonitor)) {
        float sc = dpi_scale_of(mon);
        if (sc < 1.f)
            sc = 1.f;
        int w = mi.rcWork.right - mi.rcWork.left;
        int margin = w * 20 / 100;
        int check_x = pin_rc ? (pin_rc->left + pin_rc->right) / 2 : screen_pt.x;
        bool in_x = check_x >= mi.rcWork.left + margin && check_x < mi.rcWork.right - margin;
        bool by_cursor = screen_pt.y <= mi.rcWork.top + (int)lroundf(36.f * sc);
        bool by_pin = pin_rc && pin_rc->top <= mi.rcWork.top + 2 &&
                      screen_pt.y <= mi.rcWork.top + (int)lroundf(120.f * sc);
        in_zone = in_x && (by_cursor || by_pin);
    }

    if (in_zone != was_in || (in_zone && mon != last_mon)) {
        was_in = in_zone;
        last_mon = mon;
        HWND hw = FindWindowW(SHELF_CLASS, NULL);
        ShelfDragWire dw = {in_zone ? 1 : 0, screen_pt.x, screen_pt.y};
        if ((!hw || !shelf_send(hw, IPC_SHELF_PIN_DRAG, &dw, sizeof dw, 80)) && in_zone && !drop_spawned) {
            drop_spawned = true;
            shelf_spawn_helper(L"--drop");
        }
    }
    return in_zone;
}
