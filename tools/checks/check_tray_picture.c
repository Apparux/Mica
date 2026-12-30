/* A pin edited in the capture overlay and in the long screenshot editor. Runs on the private desktop of check_tray.c. */
#include "core/common.h"
#include "capture/shot.h"
#include "overlay/overlay.h"
#include "overlay/ov_internal.h"
#include "overlay/ov_style.h"
#include "pin/pin.h"
#include "pin/pin_internal.h"
#include "scroll/scroll.h"

extern void tray_check(bool ok, const char *message);
extern void set_tool(int tool);
extern void quick_mark_commit(const RECT *rc);
extern int hit_edges(POINT p);

#define GRAY 0xFF808080u
#define EW 200
#define EH 120

static Pin *gray_pin(int w, int h, int x, int y)
{
    Img img;
    if (!img_create(&img, w, h))
        return NULL;
    for (int i = 0; i < w * h; i++)
        img.px[i] = GRAY;
    int id = pin_add_id(&img, x, y, false, NULL);
    Pin *p = g_pin.list;
    while (p && p->id != id)
        p = p->next;
    return id ? p : NULL;
}

static int changed(const Img *im)
{
    int n = 0;
    for (int i = 0; i < im->w * im->h; i++)
        n += im->px[i] != GRAY;
    return n;
}

static void key(HWND h, WPARAM vk)
{
    SendMessageW(h, WM_KEYDOWN, vk, 1);
    SendMessageW(h, WM_KEYUP, vk, (LPARAM)0xC0000001u);
}

static RECT sel_on_screen(void)
{
    const Shot *sh = (const Shot *)(O + OV_SHOT);
    RECT r = ov_get_rc(OV_SEL);
    OffsetRect(&r, sh->vx, sh->vy);
    return r;
}

/* A rectangle well inside the picture, drawn as a click with quick marking commits one. */
static void draw_rect(void)
{
    RECT s = ov_get_rc(OV_SEL);
    set_tool(T_RECT);
    quick_mark_commit(&(RECT){s.left + 40, s.top + 30, s.left + 140, s.top + 90});
}

static void check_in_overlay(void)
{
    Pin *p = gray_pin(EW, EH, 160, 140);
    if (!p) {
        tray_check(false, "Could not create the pin to edit");
        return;
    }
    HWND h = p->hwnd;
    RECT wr;
    GetWindowRect(h, &wr);
    key(h, VK_SPACE);
    HWND ov = ov_get_hwnd(OV_HWND);
    RECT sel = sel_on_screen();
    tray_check(ov_active() && ov_get_int(OV_PHASE) == PH_EDIT && EqualRect(&sel, &wr) && IsWindowVisible(h),
               "Space must edit a whole pin in place, as the selection");
    if (!ov_active()) {
        DestroyWindow(h);
        return;
    }
    RECT s = ov_get_rc(OV_SEL);
    key(ov, VK_RIGHT);
    tray_check(hit_edges((POINT){s.left, s.top}) == 0, "A given picture must have no resize handles");
    sel = sel_on_screen();
    tray_check(EqualRect(&sel, &wr), "Arrow keys must not move a given picture");
    tray_check(!ov_begin(), "A capture must not begin while a pin is edited");

    key(ov, VK_ESCAPE);
    tray_check(!ov_active() && !ov_picture && IsWindow(h) && changed(&p->img) == 0,
               "Escape without a mark must leave the pin as it was, without asking");

    key(h, VK_SPACE);
    draw_rect();
    key(ov_get_hwnd(OV_HWND), VK_RETURN);
    int n = changed(&p->img);
    tray_check(!ov_active() && !ov_picture && IsWindow(h) && pin_count() == 1 && p->img.w == EW && p->img.h == EH &&
               n > 0 && n < EW * EH / 2 && p->img.px[0] == GRAY && p->img.px[60 * EW + 90] == GRAY,
               "Enter must put the drawn marks, and nothing else, into the same pin");

    /* A translucent pin partly off the screen: moved in while it is edited, then back as it was. */
    pin_set_alpha(p, 70);
    SetWindowPos(h, NULL, GetSystemMetrics(SM_XVIRTUALSCREEN) - 50, 140, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    GetWindowRect(h, &wr);
    key(h, VK_SPACE);
    sel = sel_on_screen();
    tray_check(ov_active() && !IsWindowVisible(h) && sel.left == wr.left + 50 && sel.right - sel.left == EW,
               "A pin partly off the screen must be edited whole");
    draw_rect();
    ov_cancel();
    RECT back;
    GetWindowRect(h, &back);
    tray_check(IsWindowVisible(h) && p->alpha == 70 && EqualRect(&wr, &back) && changed(&p->img) == n,
               "An abandoned edit must restore the pin");

    /* Closed while it is edited: what was drawn becomes a pin of its own. */
    key(h, VK_SPACE);
    draw_rect();
    DestroyWindow(h);
    key(ov_get_hwnd(OV_HWND), VK_RETURN);
    tray_check(!ov_active() && pin_count() == 1 && g_pin.list && changed(&g_pin.list->img) >= n,
               "What was drawn on a pin closed meanwhile must not be lost");
    pin_close_all();
}

static void check_in_long_editor(void)
{
    int w = 300, h = GetSystemMetrics(SM_CYVIRTUALSCREEN) + 400;
    Pin *p = gray_pin(w, h, 100, 0);
    if (!p) {
        tray_check(false, "Could not create the large pin to edit");
        return;
    }
    HWND wnd = p->hwnd;
    for (int enter = 0; enter < 2; enter++) {
        key(wnd, VK_SPACE);
        tray_check(!ov_active() && scroll_edit_active() && !IsWindowVisible(wnd),
                   "A pin no monitor can show whole must open in the long screenshot editor");
        HWND ed = FindWindowW(L"Mica.scrolledit", NULL);
        if (enter && ed)
            key(ed, VK_RETURN);
        else
            scroll_edit_close();
        tray_check(!scroll_edit_active() && IsWindowVisible(wnd) && p->img.w == w && p->img.h == h &&
                   changed(&p->img) == 0, "The long screenshot editor must give the pin back");
    }
    pin_close_all();
}

static WNDPROC g_ov_orig_proc;
static bool g_ov_ncdestroy_seen;
static bool g_ov_nonrude_cleared;

static LRESULT CALLBACK nonrude_probe_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    LRESULT r = CallWindowProcW(g_ov_orig_proc, h, m, wp, lp);
    if (m == WM_NCDESTROY) {
        g_ov_ncdestroy_seen = true;
        g_ov_nonrude_cleared = GetPropW(h, L"NonRudeHWND") == NULL;
    }
    return r;
}

void check_pin_edit(void)
{
    AnnoPrefs saved = *ov_style_prefs(), pr = saved;
    pr.clip_selection = false; /* a given picture clips all the same */
    ov_style_apply_prefs(&pr);
    if (ov_init(GetModuleHandleW(NULL), NULL)) {
        tray_check(GetPropW(ov_get_hwnd(OV_HWND_GDI), L"NonRudeHWND") == (HANDLE)1,
                   "GDI overlay must carry NonRudeHWND property");
        HWND dc = ov_get_hwnd(OV_HWND_DC), none = NULL; /* once more as without a GPU */
        tray_check(!dc || GetPropW(dc, L"NonRudeHWND") == (HANDLE)1,
                   "DComp overlay must carry NonRudeHWND property");
        HWND tmp = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"Mica.overlay", L"Mica", WS_POPUP,
                                   0, 0, 1, 1, NULL, NULL, GetModuleHandleW(NULL), NULL);
        tray_check(tmp != NULL, "Probe overlay window must be created");
        if (tmp) {
            SetPropW(tmp, L"NonRudeHWND", (HANDLE)1);
            g_ov_ncdestroy_seen = false;
            g_ov_nonrude_cleared = false;
            g_ov_orig_proc = (WNDPROC)SetWindowLongPtrW(tmp, GWLP_WNDPROC, (LONG_PTR)nonrude_probe_proc);
            DestroyWindow(tmp);
            tray_check(g_ov_ncdestroy_seen && g_ov_nonrude_cleared,
                       "Overlay WM_NCDESTROY must remove NonRudeHWND property");
        }
        check_in_overlay();
        memcpy(O + OV_HWND_DC, &none, sizeof none);
        check_in_overlay();
        memcpy(O + OV_HWND_DC, &dc, sizeof dc);
        check_in_long_editor();
    } else {
        tray_check(false, "The overlay could not start");
    }
    ov_style_apply_prefs(&saved);
}
