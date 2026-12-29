/* Test actual recorder message handling without capturing the desktop. */
#include "record/rec.c"
extern void tray_check(bool ok, const char *message);

static void check_rec_affinity_and_place(void)
{
    HINSTANCE inst = GetModuleHandleW(NULL);
    const WCHAR *cls = L"Mica.check.rec.bar";
    WNDCLASSW wc = {0};
    wc.hInstance = inst;
    wc.lpfnWndProc = bar_proc;
    wc.lpszClassName = cls;
    RegisterClassW(&wc);

    memset(&g_rec, 0, sizeof g_rec);
    g_rec.s = 1.f;
    g_rec.frame_t = 3;
    g_rec.mon_rc = (RECT){0, 0, 1920, 1080};
    g_rec.work_rc = (RECT){0, 0, 1920, 1032};
    g_rec.rc = (RECT){200, 200, 800, 600};
    g_rec.state = ST_READY;

    int bw = 360, bh = 42;
    HWND bar = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED,
                               cls, L"", WS_POPUP, 300, 300, bw, bh, NULL, NULL, inst, NULL);
    tray_check(bar != NULL, "Test recording bar window creation failed");
    if (!bar) {
        UnregisterClassW(cls, inst);
        memset(&g_rec, 0, sizeof g_rec);
        return;
    }
    g_rec.bar = bar;

    DWORD aff = 0xFFFFFFFFu;
    tray_check(GetWindowDisplayAffinity(bar, &aff) && aff == 0,
               "bar_proc WM_CREATE must not exclude bar from capture");
    tray_check(!rec_sync_bar_affinity(NULL) && !g_rec.bar_excluded,
               "Ready bar overlapping region must not be excluded");
    tray_check(GetWindowDisplayAffinity(bar, &aff) && aff == 0,
               "Ready bar affinity must remain WDA_NONE");

    /* Normal region: places strictly below without intersecting g_rec.rc. */
    g_rec.state = ST_RECORDING;
    RECT wr = {0}, common = {0};
    rec_bar_place(bw, bh, true);
    GetWindowRect(bar, &wr);
    tray_check(!IntersectRect(&common, &wr, &g_rec.rc) && wr.top > g_rec.rc.bottom,
               "Normal recording bar should sit below region");
    tray_check(!g_rec.bar_excluded && GetWindowDisplayAffinity(bar, &aff) && aff == 0,
               "Non-overlapping recording bar must remain visible");

    /* Tall region touching top/bottom of work area: places beside g_rec.rc. */
    g_rec.rc = (RECT){100, 0, 1000, 1032};
    rec_bar_place(bw, bh, true);
    GetWindowRect(bar, &wr);
    tray_check(!IntersectRect(&common, &wr, &g_rec.rc) && wr.left > g_rec.rc.right,
               "Tall recording bar should sit beside region");
    tray_check(!g_rec.bar_excluded && GetWindowDisplayAffinity(bar, &aff) && aff == 0,
               "Side-placed recording bar must remain visible");

    /* Maximized region filling work area with 48px taskbar: places in taskbar band outside g_rec.rc. */
    g_rec.rc = (RECT){0, 0, 1920, 1032};
    bh = 40;
    rec_bar_place(bw, bh, true);
    GetWindowRect(bar, &wr);
    tray_check(!IntersectRect(&common, &wr, &g_rec.rc) && wr.top >= g_rec.rc.bottom,
               "Maximized recording bar should use taskbar band outside region");
    tray_check(!g_rec.bar_excluded && GetWindowDisplayAffinity(bar, &aff) && aff == 0,
               "Taskbar-band recording bar must remain visible");

    /* Local session overlap, WM_MOVING early exclusion, and WM_WINDOWPOSCHANGED restoration. */
    if (!GetSystemMetrics(SM_REMOTESESSION)) {
        g_rec.rc = (RECT){200, 200, 800, 600};
        SetWindowPos(bar, NULL, 300, 300, bw, bh, SWP_NOZORDER | SWP_NOACTIVATE);
        if (g_rec.bar_excluded) {
            tray_check(GetWindowDisplayAffinity(bar, &aff) && aff == 0x11u,
                       "Overlapping live recording bar must set WDA_EXCLUDEFROMCAPTURE");
            SetWindowPos(bar, NULL, 200, 620, bw, bh, SWP_NOZORDER | SWP_NOACTIVATE);
            tray_check(!g_rec.bar_excluded && GetWindowDisplayAffinity(bar, &aff) && aff == 0,
                       "Moving bar outside region must restore WDA_NONE");
            RECT drag_in = {300, 300, 300 + bw, 300 + bh};
            bar_proc(bar, WM_MOVING, 0, (LPARAM)&drag_in);
            tray_check(g_rec.bar_excluded && GetWindowDisplayAffinity(bar, &aff) && aff == 0x11u,
                       "WM_MOVING into region must pre-exclude bar");
            WINDOWPOS wp = {bar, NULL, 200, 620, bw, bh, SWP_NOZORDER | SWP_NOACTIVATE};
            bar_proc(bar, WM_WINDOWPOSCHANGED, 0, (LPARAM)&wp);
            tray_check(!g_rec.bar_excluded && GetWindowDisplayAffinity(bar, &aff) && aff == 0,
                       "WM_WINDOWPOSCHANGED outside region must restore WDA_NONE");
        }
    }

    g_rec.bar = NULL;
    DestroyWindow(bar);
    MSG qm;
    while (PeekMessageW(&qm, NULL, WM_QUIT, WM_QUIT, PM_REMOVE))
        ;
    UnregisterClassW(cls, inst);
    memset(&g_rec, 0, sizeof g_rec);
}

void check_record_controls(void)
{
    memset(&g_rec, 0, sizeof g_rec);
    g_rec.pause_ev = CreateEventW(NULL, TRUE, FALSE, NULL);
    g_rec.stop_ev = CreateEventW(NULL, TRUE, FALSE, NULL);
    g_rec.state = ST_READY;
    tray_check(bar_proc(NULL, REC_WM_STATE, 0, 0) == REC_IDLE, "Ready recorder must not offer live controls");
    bar_proc(NULL, REC_WM_CONTROL, REC_CTL_END, 0);
    tray_check(g_rec.state == ST_READY, "A stale tray stop must not cancel a new selection");
    g_rec.state = ST_RECORDING;
    tray_check(bar_proc(NULL, REC_WM_STATE, 0, 0) == REC_IDLE, "Starting recorder must not offer live controls");
    g_rec.started_set = true;
    g_rec.started_at = now_ms();
    tray_check(bar_proc(NULL, REC_WM_STATE, 0, 0) == REC_ON, "Active recording state is missing");
    bar_proc(NULL, REC_WM_CONTROL, REC_CTL_PAUSE, 0);
    tray_check(g_rec.paused && WaitForSingleObject(g_rec.pause_ev, 0) == WAIT_OBJECT_0,
               "Tray pause did not pause the encoding event");
    tray_check(bar_proc(NULL, REC_WM_STATE, 0, 0) == REC_ON_PAUSE, "Paused state was not reported");
    bar_proc(NULL, REC_WM_CONTROL, REC_CTL_PAUSE, 0);
    tray_check(g_rec.paused, "A repeated pause toggled recording back on");
    bar_proc(NULL, REC_WM_CONTROL, REC_CTL_RESUME, 0);
    tray_check(!g_rec.paused && WaitForSingleObject(g_rec.pause_ev, 0) == WAIT_TIMEOUT,
               "Tray resume did not resume the encoding event");
    bar_proc(NULL, REC_WM_CONTROL, REC_CTL_RESUME, 0);
    tray_check(!g_rec.paused, "A repeated resume paused recording");
    bar_proc(NULL, REC_WM_CONTROL, REC_CTL_END, 0);
    tray_check(g_rec.state == ST_SAVING && WaitForSingleObject(g_rec.stop_ev, 0) == WAIT_OBJECT_0,
               "Tray stop did not use the existing save path");
    tray_check(bar_proc(NULL, REC_WM_STATE, 0, 0) == REC_IDLE, "Saving recorder still offers live controls");
    CloseHandle(g_rec.stop_ev);
    CloseHandle(g_rec.pause_ev);
    check_rec_affinity_and_place();
}
