/* Feed update helper replies into an isolated daemon. Never download or install anything. */
#include "app/daemon_internal.h"
#include "ui/notice.h"

void tray_check(bool ok, const char *message);

static UINT check_delay;
static int attempts, cards;
static bool fail_launch, recent_input, fullscreen_active;

static UINT_PTR fixture_timer(HWND h, UINT_PTR id, UINT ms, TIMERPROC proc)
{
    if (id == TIMER_UPDATE)
        check_delay = ms;
    return SetTimer(h, id, ms, proc);
}

static bool fixture_launch(const WCHAR *args, bool quiet)
{
    WCHAR expected[64];
    wsprintfW(expected, L" --update-auto %s", D.update_avail);
    tray_check(quiet && !lstrcmpW(args, expected), "Silent update launched with wrong arguments");
    attempts++;
    return !fail_launch;
}

static BOOL fixture_input(LASTINPUTINFO *li)
{
    li->dwTime = GetTickCount() - (recent_input ? 0 : 20000);
    return TRUE;
}

static bool fixture_fullscreen_active(void)
{
    return fullscreen_active;
}

#define UPDATE_FULLSCREEN_ACTIVE fixture_fullscreen_active
#define SetTimer fixture_timer
#define run_helper fixture_launch
#define GetLastInputInfo fixture_input
#define FindWindowW(cls, title) NULL
#define notice_update(tag, daemon) ((void)++cards)
#include "app/daemon_capture.c"
#undef notice_update
#undef FindWindowW
#undef GetLastInputInfo
#undef run_helper
#undef SetTimer

static int reply(WCHAR *command, WCHAR *tag)
{
    WCHAR *args[] = {command, tag};
    Str out = {0};
    int code = cmd_run(tag ? 2 : 1, args, L"", &out);
    str_free(&out);
    return code;
}

void check_auto_update(HWND window)
{
    Daemon saved = D;
    WCHAR tag[] = L"v999.0.1";
    D.hwnd = window;
    config_defaults(&D.cfg);
    D.once = true;
    update_schedule(&D.cfg);
    tray_check(!D.update_timer, "Single-capture mode must not schedule checks");
    D.once = false;
    update_schedule(&D.cfg);
    tray_check(D.update_timer && check_delay == UPDATE_FIRST_MS, "Resident mode must schedule automatic checks");

    D.settings = (HANDLE)1;
    reply(L"_update", L"v0.0.1");
    tray_check(!D.update_avail[0], "Older releases must not be queued");
    reply(L"_update", tag);
    tray_check(D.update_auto_pending && !D.update_auto_running, "Busy daemon must queue a new release");
    D.settings = NULL;
    recent_input = true;
    update_idle_tick();
    tray_check(!attempts && D.update_auto_pending, "Recent input must postpone the download");
    recent_input = false;
    update_idle_tick();
    tray_check(attempts == 1 && D.update_auto_running, "Idle timer must start a download");
    reply(L"_update_auto_fail", tag);
    tray_check(!D.update_auto_running && !D.update_auto_pending, "Failed update must not loop immediately");
    tray_check(check_delay == UPDATE_RETRY_MS && cards == 1, "First failure must prompt and schedule an early check");
    update_schedule(&D.cfg);
    tray_check(!D.update_auto_pending, "Reload must not bypass the retry interval");
    D.settings = (HANDLE)1;
    reply(L"_update", tag);
    tray_check(D.update_auto_pending, "Fresh check must retry the same version after a download failure");
    update_idle_tick();
    tray_check(D.update_auto_pending, "Busy tick must not discard a retry");

    D.settings = NULL;
    check_delay = UPDATE_EVERY_MS;
    update_idle_tick();
    tray_check(attempts == 2 && D.update_auto_running, "Retry must actually launch when idle");
    reply(L"_update_auto_fail", tag);
    tray_check(check_delay == 3 * 60 * 60 * 1000 && cards == 1, "Repeated failure must keep the 3-hour interval without another card");
    reply(L"_update", tag);
    tray_check(attempts == 3 && reply(L"_update_can_apply", tag) == EXIT_OK, "Scheduled retry must allow installation");
    tray_check(reply(L"_update_can_apply", L"v998.0.0") != EXIT_OK, "Wrong release must not be applied");
    D.settings = (HANDLE)1;
    tray_check(reply(L"_update_can_apply", tag) != EXIT_OK, "Activity during download must defer installation");
    reply(L"_update_auto_defer", tag);
    D.settings = NULL;
    update_idle_tick();
    tray_check(attempts == 4 && D.update_auto_running, "Deferral must resume after busy state clears");
    D.cfg.auto_install = false;
    update_schedule(&D.cfg);
    tray_check(reply(L"_update_can_apply", tag) != EXIT_OK, "Turning off silent install must revoke permission");
    D.cfg.auto_install = true;
    lstrcpyW(D.cfg.skip_update, tag);
    update_schedule(&D.cfg);
    tray_check(reply(L"_update_can_apply", tag) != EXIT_OK, "A skipped release must not be installed");
    reply(L"_update_auto_defer", tag);
    tray_check(!D.update_auto_pending, "Skipped release must not restart after deferral");
    D.cfg.skip_update[0] = 0;
    fail_launch = true;
    reply(L"_update", L"v999.0.2");
    tray_check(attempts == 5 && !D.update_auto_running && !D.update_auto_pending && check_delay == UPDATE_RETRY_MS && cards == 2,
               "New release must get its own retry if the helper cannot start");
    D.cfg.auto_update = false;
    update_schedule(&D.cfg);
    D.settings = (HANDLE)1;
    reply(L"_update", tag);
    tray_check(!D.update_timer && !D.update_avail[0] && !D.update_auto_pending,
               "Late check result must be ignored after turning off updates");

    D.cfg.auto_update = true;
    D.cfg.auto_install = false;
    D.update_avail[0] = D.update_announced[0] = 0;
    WCHAR game_tag[] = L"v999.0.3";
    fullscreen_active = true;
    reply(L"_update", game_tag);
    tray_check(D.update_card_pending && cards == 2, "Full-screen foreground app must defer the update card");
    fullscreen_active = false;
    update_idle_tick();
    tray_check(!D.update_card_pending && cards == 3, "Deferred update card must appear after full-screen app exits");

    KillTimer(window, TIMER_UPDATE_IDLE);
    KillTimer(window, TIMER_UPDATE);
    D = saved;
}
