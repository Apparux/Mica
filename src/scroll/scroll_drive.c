/* The long screenshot scrolls the page by itself: finds the window under the region and turns the
 * wheel there. When to turn it, and how far, is up to shared/scroll/scroll_auto.c. */
#include "scroll/scroll_internal.h"

/* A message leaves the mouse alone, but some windows (UWP, some that draw everything themselves)
 * only listen to the real wheel. That one goes where the mouse is: the user is asked to put it on
 * the page, it is never moved. */
enum { WAY_MESSAGE, WAY_INPUT, WAYS };

static bool own(HWND w) { return w == U.frame || w == U.bar || w == U.view; }

static bool target_at(POINT pt)
{
    HWND w = PtInRect(&L.rc, pt) ? WindowFromPoint(pt) : NULL, root = w ? GetAncestor(w, GA_ROOT) : NULL;
    RECT bounds;
    if (!root || own(root) || !GetWindowRect(root, &bounds))
        return false;
    U.target = w, U.root = root, U.at = pt, U.bounds = bounds;
    return true;
}

/* Where the user scrolled by hand, else the middle, else what is next to it: Mica's bar or a
 * preview may stand on the region. */
static bool target_find(void)
{
    if (U.by_hand && target_at(U.hand))
        return true;
    int w = L.rc.right - L.rc.left, h = L.rc.bottom - L.rc.top;
    static const int8_t part[] = {4, 3, 5, 2, 6, 1, 7}; /* eighths */
    for (int j = 0; j < COUNTOF(part); j++)
        for (int i = 0; i < COUNTOF(part); i++)
            if (target_at((POINT){L.rc.left + w * part[i] / 8, L.rc.top + h * part[j] / 8}))
                return true;
    return false;
}

/* The page is still where it was. Something of Mica's may have come to stand on the point. */
static bool target_kept(void)
{
    HWND root = U.root;
    RECT bounds = U.bounds;
    return scroll_target_ready(false, U.target, U.root, U.at, &U.bounds) ||
           (target_find() && U.root == root && rect_eq(&U.bounds, &bounds));
}

static bool key_down(int vk) { return GetAsyncKeyState(vk) < 0; }

/* False: not now. */
static bool wheel_turn(ScrollTurn t)
{
    int delta = t.across ? t.delta : -t.delta; /* the two wheels count in opposite directions */
    if (t.way == WAY_MESSAGE) { /* posted: a page that hangs must not hold up the frames */
        PostMessageW(U.target, t.across ? WM_MOUSEHWHEEL : WM_MOUSEWHEEL, MAKEWPARAM(0, delta), MAKELPARAM(U.at.x, U.at.y));
        return true;
    }
    static const uint8_t held[] = {VK_CONTROL, VK_SHIFT, VK_MENU, VK_LBUTTON, VK_RBUTTON, VK_MBUTTON};
    for (int i = 0; i < COUNTOF(held); i++)
        if (key_down(held[i]))
            return false; /* it would zoom, or scroll the other way */
    POINT pt;
    HWND w = GetCursorPos(&pt) && PtInRect(&L.rc, pt) ? WindowFromPoint(pt) : NULL;
    if (!w || GetAncestor(w, GA_ROOT) != U.root)
        return false;
    INPUT in = {.type = INPUT_MOUSE};
    in.mi.dwFlags = t.across ? MOUSEEVENTF_HWHEEL : MOUSEEVENTF_WHEEL;
    in.mi.mouseData = (DWORD)delta;
    return SendInput(1, &in, sizeof in) == 1;
}

static void show_state(void)
{
    scroll_bar_update();
    scroll_view_update();
}

void scroll_drive_stop(void)
{
    if (!U.run.on)
        return;
    scroll_auto_stop(&U.run, SCROLL_STOP_ASKED);
    U.want_mouse = false;
    show_state();
}

bool scroll_drive_start(bool sideways)
{
    HWND before = U.root;
    if (!target_find())
        return false;
    if (U.root != before)
        U.run = (ScrollAuto){0}; /* what is known is of another window */
    scroll_auto_start(&U.run, WAYS, sideways);
    U.want_mouse = false;
    LOGF("scroll", "auto on known=%d way=%d across=%d rate=%d", U.run.known, U.run.way, U.run.across, U.run.rate);
    show_state();
    return true;
}

/* After every look at the screen. */
void scroll_drive_tick(bool changed)
{
    if (!U.run.on) {
        POINT pt;
        if (changed && !L.first && L.rows > L.h && GetCursorPos(&pt) && PtInRect(&L.rc, pt))
            U.hand = pt, U.by_hand = true;
        if (U.run.stop > SCROLL_STOP_BACK && L.pos != U.run.pos) { /* scrolled by hand since: that is old news */
            U.run.stop = SCROLL_STOP_NONE;
            scroll_bar_update();
        }
        return;
    }
    bool want = false;
    ScrollTurn t = scroll_auto_step(&U.run, GetTickCount(), changed);
    if (t.delta && !target_kept())
        scroll_auto_stop(&U.run, SCROLL_STOP_ASKED); /* moved, closed or covered */
    else if (t.delta && wheel_turn(t))
        scroll_auto_sent(&U.run, GetTickCount(), t);
    else
        want = t.delta != 0;
    if (!U.run.on)
        LOGF("scroll", "auto off why=%d pos=%d rows=%d way=%d across=%d rate=%d", U.run.stop, L.pos, L.rows, U.run.way,
             U.run.across, U.run.rate);
    if (want != U.want_mouse || !U.run.on) {
        U.want_mouse = want;
        show_state();
    }
}
