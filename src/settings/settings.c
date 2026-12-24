/* Preferences window shell, daemon IPC/save-apply, autostart, navigation, and entrypoints.
 *
 * Every change is written to Mica.ini and the background process is told to
 * apply it. Switch clicks send their saved value without waiting for the daemon.
 * Its reply reports whether each hotkey could be registered. While a hotkey field is
 * recording, the background process releases its hotkeys so the keys reach the field.
 * Runs as its own process; nothing here loads into the background process. */
#include "settings/settings_internal.h"
#include "image/image.h"
#include "ui/font_list.h"
#include "net/update.h"
#include "ocr/ocr.h"
#include <shlobj.h>
#include <shobjidl.h>

_Static_assert(S_P_ANNO_REEDIT_TEXT - S_P_ANNO_REEDIT_ON == ANNO_REEDIT_COUNT - 1, "reedit option strings");
_Static_assert(S_P_ANNO_QUICK_OFF - S_P_ANNO_QUICK_ON == ANNO_QUICK_COUNT - 1, "quick mark option strings");
_Static_assert(S_P_ANNO_CUR_DOT - S_P_ANNO_CUR_CROSS_DOT == ANNO_CUR_COUNT - 1, "pencil cursor option strings");

PrefState g_pref;
const WCHAR kPrefViewport[] = L"Mica.settings.viewport";
const int kPrefTabLabels[PG_COUNT] = {
    S_TAB_GENERAL, S_TAB_CAPTURE, S_TAB_ANNOTATION, S_TAB_TOOLBAR, S_G_PINS_GROUP,
    S_P_RECORD, S_P_PICKER, S_TAB_OCR, S_TR_TRANSLATE, S_TAB_AGENT, S_TAB_HOTKEYS,
    S_TAB_ABOUT
};

/* ---- talking to the background process ------------------------------------ */

/* Sent on the preferences thread when the daemon finishes. Each hotkey uses two bits. */
static void CALLBACK hotkeys_updated(HWND daemon, UINT message, ULONG_PTR data, LRESULT states)
{
    for (int id = 1; id < HK_COUNT; id++, states >>= 2) {
        g_pref.state[id] = (int)(states & 3);
        if (g_pref.page[PG_HOTKEYS])
            InvalidateRect(GetDlgItem(g_pref.page[PG_HOTKEYS], IDC_HK_FIELD1 + id - 1), NULL, FALSE);
    }
}

void pref_notify_daemon(UINT action, LPARAM value)
{
    HWND daemon = pref_ipc_find();
    if (!daemon)
        return;
    if (action == SETTINGS_RELEASE_KEYS || action == SETTINGS_RELOAD) {
        DWORD_PTR state;
        if (SendMessageTimeoutW(daemon, WM_APP_PREFERENCES, action, 0, SMTO_ABORTIFHUNG, 60000, &state) &&
            action == SETTINGS_RELOAD)
            hotkeys_updated(daemon, WM_APP_PREFERENCES, 0, (LRESULT)state);
    } else {
        SendMessageCallbackW(daemon, WM_APP_PREFERENCES, action, value, hotkeys_updated, 0);
    }
}

/* The pictures folder is another one: past captures do not stay behind in the old. */
static void history_leave_dir(const WCHAR *old, const WCHAR *now)
{
    WCHAR a[MAX_PATH], b[MAX_PATH];
    if (lstrcmpW(old, now) && config_keep_dir(old, HISTORY_DIR, false, a) &&
        (!config_keep_dir(now, HISTORY_DIR, false, b) || lstrcmpiW(a, b)))
        ov_history_clear(old);
}

bool pref_save_settings(void)
{
    Config f;
    config_load(&f); /* the save dialog's folder is the background process's to change: keep what the file has */
    lstrcpyW(g_pref.cfg.last_dir, f.last_dir);
    lstrcpyW(g_pref.cfg.hk_warned, f.hk_warned);
    g_pref.cfg.anno = f.anno;
    /* These values can also change in a pin, picker or recording helper while preferences is open. */
#define KEEP_EXTERNAL(member) if (g_pref.cfg.member == g_pref.saved.member) g_pref.cfg.member = f.member
    KEEP_EXTERNAL(pin_top);
    KEEP_EXTERNAL(pin_frame);
    KEEP_EXTERNAL(pin_live_text);
    KEEP_EXTERNAL(exit_ask);
    KEEP_EXTERNAL(color_hex);
    KEEP_EXTERNAL(rec_fps);
    KEEP_EXTERNAL(rec_gif_fps);
    KEEP_EXTERNAL(rec_countdown);
    KEEP_EXTERNAL(rec_cursor);
    KEEP_EXTERNAL(rec_click_fx);
    KEEP_EXTERNAL(rec_audio);
#undef KEEP_EXTERNAL
    bool saved = config_save(&g_pref.cfg);
    if (!saved) { /* report after a hotkey field's focus callback has returned */
        g_pref.cfg = g_pref.saved;
        PostMessageW(g_pref.dlg, WM_APP_SAVE_FAILED, 0, 0);
    } else {
        history_leave_dir(g_pref.saved.save_dir, g_pref.cfg.save_dir);
        g_pref.saved = g_pref.cfg;
    }
    return saved;
}

bool pref_apply(void)
{
    bool saved = pref_save_settings();
    pref_notify_daemon(SETTINGS_RELOAD, false); /* also reclaim hotkeys if an edit failed */
    return saved;
}

/* ---- startup shortcut ----------------------------------------------------- */

static bool startup_link(WCHAR *path)
{
    if (!g_pref.folder || FAILED(g_pref.folder(NULL, CSIDL_STARTUP, NULL, 0, path)))
        return false;
    lstrcatW(path, L"\\Mica.lnk");
    return true;
}

bool pref_autostart_set(bool on)
{
    WCHAR link[MAX_PATH + 20];
    if (!startup_link(link))
        return false;
    if (!on)
        return DeleteFileW(link) || GetLastError() == ERROR_FILE_NOT_FOUND;
    WCHAR exe[MAX_PATH], dir[MAX_PATH];
    if (!app_exe(exe, MAX_PATH))
        return false;
    lstrcpyW(dir, exe);
    WCHAR *sl = wcsrchr(dir, L'\\');
    if (sl)
        *sl = 0;
    IShellLinkW *sh = NULL;
    IPersistFile *pf = NULL;
    bool ok = false;
    if (SUCCEEDED(com_create(&CLSID_ShellLink, &IID_IShellLinkW, (void **)&sh))) {
        IShellLinkW_SetPath(sh, exe);
        IShellLinkW_SetWorkingDirectory(sh, dir);
        IShellLinkW_SetDescription(sh, L"Mica");
        if (SUCCEEDED(IShellLinkW_QueryInterface(sh, &IID_IPersistFile, (void **)&pf))) {
            ok = SUCCEEDED(IPersistFile_Save(pf, link, TRUE));
            IPersistFile_Release(pf);
        }
        IShellLinkW_Release(sh);
    }
    return ok;
}

/* On when the Startup folder's shortcut opens this very program: a portable copy that was moved, or
 * another copy's shortcut, shows off, and turning it on points the shortcut here. */
bool pref_autostart_on(void)
{
    WCHAR link[MAX_PATH + 20], exe[MAX_PATH], target[MAX_PATH];
    if (!startup_link(link) || GetFileAttributesW(link) == INVALID_FILE_ATTRIBUTES)
        return false;
    if (!app_exe(exe, MAX_PATH))
        return true;
    IShellLinkW *sh = NULL;
    IPersistFile *pf = NULL;
    bool same = true; /* a shortcut that cannot be read is taken as it was made */
    if (SUCCEEDED(com_create(&CLSID_ShellLink, &IID_IShellLinkW, (void **)&sh))) {
        if (SUCCEEDED(IShellLinkW_QueryInterface(sh, &IID_IPersistFile, (void **)&pf))) {
            if (SUCCEEDED(IPersistFile_Load(pf, link, STGM_READ)) &&
                IShellLinkW_GetPath(sh, target, MAX_PATH, NULL, SLGP_RAWPATH) == S_OK)
                same = !lstrcmpiW(target, exe);
            IPersistFile_Release(pf);
        }
        IShellLinkW_Release(sh);
    }
    return same;
}

/* ---- UI font & language switching ----------------------------------------- */

void pref_select_ui_font_combo(HWND page)
{
    if (!page || !g_pref.ui_font_items || g_pref.ui_font_count <= 0)
        return;
    int sel = 0;
    if (g_pref.cfg.ui_font[0]) {
        for (int i = 1; i < g_pref.ui_font_count; i++) {
            if (CompareStringOrdinal(g_pref.ui_font_items[i], -1, g_pref.cfg.ui_font, -1, TRUE) == CSTR_EQUAL) {
                sel = i;
                break;
            }
        }
    }
    SendDlgItemMessageW(page, PREF_UI_FONT, CB_SETCURSEL, (WPARAM)sel, 0);
}

void pref_populate_ui_font(HWND page)
{
    HWND cb = page ? GetDlgItem(page, PREF_UI_FONT) : NULL;
    if (!cb)
        return;
    SendMessageW(cb, CB_RESETCONTENT, 0, 0);
    mem_free(g_pref.ui_font_items);
    g_pref.ui_font_items = NULL;
    g_pref.ui_font_count = 0;
    g_pref.ui_font_rec_end = 0;

    int cat_n = 0;
    const FontEntry *cat = font_list_get(&cat_n);
    int *ord = cat_n > 0 ? mem_alloc((size_t)cat_n * sizeof *ord) : NULL;
    int rec_n = 0;
    int ord_n = ord ? font_list_order(true, 2, ord, cat_n, &rec_n) : 0;

    bool have_cur = g_pref.cfg.ui_font[0] != 0;
    bool cur_found = !have_cur;
    for (int i = 0; i < ord_n && !cur_found; i++)
        if (CompareStringOrdinal(cat[ord[i]].face, -1, g_pref.cfg.ui_font, -1, TRUE) == CSTR_EQUAL)
            cur_found = true;

    int total = 1 + ord_n + (cur_found ? 0 : 1);
    g_pref.ui_font_items = mem_alloc((size_t)total * sizeof *g_pref.ui_font_items);
    if (g_pref.ui_font_items) {
        g_pref.ui_font_count = total;
        g_pref.ui_font_items[0][0] = 0;
        WCHAR auto_lbl[128];
        wsprintfW(auto_lbl, T(G_FONT_AUTO), T(FONT));
        SendMessageW(cb, CB_ADDSTRING, 0, (LPARAM)auto_lbl);
        for (int i = 0; i < ord_n; i++) {
            lstrcpynW(g_pref.ui_font_items[1 + i], cat[ord[i]].face, LF_FACESIZE);
            SendMessageW(cb, CB_ADDSTRING, 0, (LPARAM)g_pref.ui_font_items[1 + i]);
        }
        if (rec_n > 0 && ord_n > rec_n)
            g_pref.ui_font_rec_end = rec_n;
        if (!cur_found) {
            lstrcpynW(g_pref.ui_font_items[1 + ord_n], g_pref.cfg.ui_font, LF_FACESIZE);
            SendMessageW(cb, CB_ADDSTRING, 0, (LPARAM)g_pref.ui_font_items[1 + ord_n]);
        }
        pref_select_ui_font_combo(page);
    }
    mem_free(ord);
}

void pref_apply_ui_font_live(void)
{
    ui_font_choose(g_pref.cfg.ui_font);
    if (!g_pref.dlg)
        return;
    pref_hide_tip();
    pref_fonts(g_pref.dlg);
    memset(g_pref.page_width, 0, sizeof g_pref.page_width);
    pref_layout_pages();
    RedrawWindow(g_pref.dlg, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE);
}

void pref_set_language(int lang)
{
    int previous = lang_choice();
    lang_choose(lang);
    if (!pref_apply()) {
        lang_choose(previous);
        return;
    }
    RECT rc;
    GetWindowRect(g_pref.dlg, &rc);
    g_pref.at.x = rc.left;
    g_pref.at.y = rc.top;
    g_pref.reopen = true;
    ui_dropdown_close();
    EndDialog(g_pref.dlg, 0);
}

/* ---- sidebar rail, viewport layout & page navigation ---------------------- */

static int rail_width(HWND h, int width)
{
    return MINI(pref_dip(h, 190), MAXI(pref_dip(h, 84), width * 28 / 100));
}

static void pref_brand_title(WCHAR *out, int cap)
{
    WCHAR s[64];
    lstrcpynW(s, T(M_SETTINGS), COUNTOF(s));
    int n = lstrlenW(s);
    while (n > 0 && (s[n - 1] == L'.' || s[n - 1] == L'\x2026' || s[n - 1] == L' '))
        s[--n] = 0;
    lstrcpynW(out, L"Mica ", cap);
    int len = lstrlenW(out);
    if (len < cap - 1)
        lstrcpynW(out + len, s, cap - len);
}

static void paint_rail(HWND h, HDC dc)
{
    RECT r;
    GetClientRect(h, &r);
    int nav = rail_width(h, r.right);
    if (nav <= 0)
        return;
    FillRect(dc, &(RECT){0, 0, nav, r.bottom}, g_pref_style.rail_brush);
    if (nav > 1) {
        SetDCBrushColor(dc, g_pref_style.high ? g_pref_style.ink : g_pref_style.line);
        FillRect(dc, &(RECT){nav - 1, 0, nav, r.bottom}, GetStockObject(DC_BRUSH));
    }
    if (r.bottom >= pref_dip(h, 240) && nav > pref_dip(h, 40)) {
        int side = pref_dip(h, 20);
        int bx = nav >= pref_dip(h, 106) ? pref_dip(h, 18) : MAXI(pref_dip(h, 8), (nav - side) / 2);
        int by = pref_dip(h, 16);
        HICON app = (HICON)LoadImageW(g_pref.inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, side, side, LR_DEFAULTCOLOR);
        if (app) {
            DrawIconEx(dc, bx, by, app, side, side, 0, NULL, DI_NORMAL);
            DestroyIcon(app);
        }
        if (nav >= pref_dip(h, 106)) {
            WCHAR title[96];
            pref_brand_title(title, COUNTOF(title));
            RECT tr = {bx + side + pref_dip(h, 8), by - pref_dip(h, 2), nav - pref_dip(h, 12), by + side + pref_dip(h, 2)};
            HGDIOBJ old = SelectObject(dc, g_pref_style.brand ? g_pref_style.brand : g_pref_style.heading);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, g_pref_style.high ? g_pref_style.ink : g_pref_style.slate);
            DrawTextW(dc, title, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
            SelectObject(dc, old);
        }
    }
}

void pref_layout_pages(void)
{
    if (!g_pref.viewport || g_pref.active_page < 0)
        return;
    RECT r;
    GetClientRect(g_pref.dlg, &r);
    int w = r.right, ht = r.bottom, nav = g_pref.tr_modal ? 0 : rail_width(g_pref.dlg, w);
    if (!g_pref.tr_modal) {
        int brand_h = ht >= pref_dip(g_pref.dlg, 240) ? pref_dip(g_pref.dlg, 38) : 0;
        int top = pref_dip(g_pref.dlg, 10) + brand_h;
        int row = MINI(pref_dip(g_pref.dlg, 34), MAXI(1, (ht - top - pref_dip(g_pref.dlg, 10)) / PG_COUNT));
        for (int i = 0; i < PG_COUNT; i++)
            SetWindowPos(g_pref.nav[i], NULL, pref_dip(g_pref.dlg, 10), top + i * row, nav - pref_dip(g_pref.dlg, 20), row,
                         SWP_NOZORDER | SWP_NOACTIVATE);
    }
    int body = MAXI(1, w - nav);
    int gutter = GetSystemMetricsForDpi(SM_CXVSCROLL, GetDpiForWindow(g_pref.dlg));
    SetWindowPos(g_pref.viewport, NULL, nav, 0, MAXI(1, body - gutter), ht, SWP_NOZORDER | SWP_NOACTIVATE);
    SetWindowPos(g_pref.scroll_bar, NULL, w - gutter, 0, gutter, ht, SWP_NOZORDER | SWP_NOACTIVATE);
    int i = g_pref.active_page;
    /* Always reserve the scrollbar gutter. Switching pages leaves the columns in place. */
    if (g_pref.last_width != w) {
        memset(g_pref.page_width, 0, sizeof g_pref.page_width);
        g_pref.last_width = w;
    }
    int cols = MAXI(1, body - GetSystemMetricsForDpi(SM_CXVSCROLL, GetDpiForWindow(g_pref.dlg)));
    if (g_pref.page_width[i] != cols) {
        g_pref.page_width[i] = cols;
        g_pref.page_height[i] = pref_compose_page(i, cols, false);
        if (g_pref.page[i])
            InvalidateRect(g_pref.page[i], NULL, TRUE);
    }
    SCROLLINFO info = {sizeof info, SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL, 0,
                       MAXI(0, g_pref.page_height[i] - 1), (UINT)MAXI(1, ht)};
    g_pref.scroll[SB_VERT] = CLAMPI(g_pref.scroll[SB_VERT], 0, MAXI(0, g_pref.page_height[i] - ht));
    info.nPos = g_pref.scroll[SB_VERT];
    SetScrollInfo(g_pref.scroll_bar, SB_CTL, &info, FALSE);
    InvalidateRect(g_pref.scroll_bar, NULL, FALSE);
    g_pref.page_size = (SIZE){cols, MAXI(ht, g_pref.page_height[i])};
    pref_move_page();
}

static bool ensure_page(int i)
{
    if (!g_pref.page[i]) {
        if (i == PG_TRANSLATE)
            pref_tr_init_state();
        if (i == PG_AGENT) {
            pref_agent_sync_state();
            pref_agent_sync_summary();
        }
        g_pref.page[i] = lang_dialog_create(g_pref.inst, IDD_PAGE_GENERAL, g_pref.viewport, pref_page_proc);
        if (!g_pref.page[i])
            return false;
        RECT view;
        GetClientRect(g_pref.dlg, &view);
        int width = view.right - (g_pref.tr_modal ? 0 : rail_width(g_pref.dlg, view.right)) -
                    GetSystemMetricsForDpi(SM_CXVSCROLL, GetDpiForWindow(g_pref.dlg));
        g_pref.page_width[i] = MAXI(1, width);
        g_pref.page_height[i] = pref_compose_page(i, g_pref.page_width[i], true);
        pref_populate_page(i);
    }
    return true;
}

void pref_select_page(int i)
{
    if (i < 0 || i >= PG_COUNT || !g_pref.viewport)
        return;
    if (g_pref.active_page == i && g_pref.page[i])
        return;
    int old = g_pref.active_page;
    pref_hide_tip();
    if (old >= 0 && g_pref.nav[old])
        InvalidateRect(g_pref.nav[old], NULL, FALSE);
    g_pref.active_page = i;
    g_pref.scroll[SB_VERT] = 0;
    g_pref.wheel[SB_VERT] = 0;
    if (!ensure_page(i)) {
        g_pref.active_page = old;
        return;
    }
    if (i == PG_HOTKEYS)
        PostMessageW(g_pref.dlg, WM_APP + 30, 0, 0);
    if (old >= 0 && g_pref.page_width[i]) {
        RECT view;
        GetClientRect(g_pref.viewport, &view);
        SCROLLINFO info = {sizeof info,
                           SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL,
                           0,
                           MAXI(0, g_pref.page_height[i] - 1),
                           (UINT)view.bottom,
                           0};
        SetScrollInfo(g_pref.scroll_bar, SB_CTL, &info, FALSE);
        InvalidateRect(g_pref.scroll_bar, NULL, FALSE);
        g_pref.page_size = (SIZE){g_pref.page_width[i], MAXI(view.bottom, g_pref.page_height[i])};
        pref_move_page();
    } else {
        pref_layout_pages();
    }
    /* Keep inactive pages allocated but hidden: they cannot paint, take focus,
     * or receive accessibility hit tests while another page is in front. */
    if (old >= 0) {
        HWND prior = g_pref.page[old];
        if (IsChild(prior, GetFocus()) && g_pref.nav[i])
            SetFocus(g_pref.nav[i]);
        SetWindowPos(prior, NULL, 0, 0, 0, 0, SWP_HIDEWINDOW | SWP_NOMOVE | SWP_NOSIZE |
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW | SWP_NOSENDCHANGING);
    }
    HWND next = g_pref.page[i];
    UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOREDRAW | SWP_NOSENDCHANGING;
    if (!(GetWindowLongPtrW(next, GWL_STYLE) & WS_VISIBLE))
        flags |= SWP_SHOWWINDOW;
    SetWindowPos(next, HWND_TOP, 0, 0, 0, 0, flags);
    RECT visible;
    GetClientRect(g_pref.viewport, &visible);
    OffsetRect(&visible, g_pref.scroll[SB_HORZ], g_pref.scroll[SB_VERT]);
    RedrawWindow(next, &visible, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_NOFRAME);
    if (g_pref.nav[i])
        InvalidateRect(g_pref.nav[i], NULL, FALSE);
}

static void fit_settings(HWND window)
{
    if (IsZoomed(window) || IsIconic(window))
        return;
    RECT rect;
    if (!GetWindowRect(window, &rect))
        return;
    POINT at = {rect.left, rect.top};
    HMONITOR monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info = {sizeof info};
    UINT dpi = GetDpiForWindow(window);
    if (!GetMonitorInfoW(monitor, &info) || !dpi || !g_pref.natural_dpi)
        return;
    const RECT *work = &info.rcWork;
    int width = MulDiv(g_pref.natural_window.cx, dpi, g_pref.natural_dpi);
    int height = MulDiv(g_pref.natural_window.cy, dpi, g_pref.natural_dpi);
    /* Give a required vertical scrollbar room when the work area allows it,
     * so it does not force a horizontal scrollbar. */
    if (g_pref.viewport && height > work->bottom - work->top)
        width += GetSystemMetricsForDpi(SM_CXVSCROLL, dpi);
    int w = MINI(width, work->right - work->left);
    int h = MINI(height, work->bottom - work->top);
    at.x = CLAMPI(at.x, work->left, work->right - w);
    at.y = CLAMPI(at.y, work->top, work->bottom - h);
    if (w > 0 && h > 0 && (at.x != rect.left || at.y != rect.top || w != rect.right - rect.left || h != rect.bottom - rect.top))
        SetWindowPos(window, NULL, at.x, at.y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

INT_PTR CALLBACK pref_main_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_INITDIALOG: {
        g_pref.dlg = h;
        g_pref.active_page = -1;
        pref_palette();
        ui_font_choose(g_pref.cfg.ui_font);
        pref_fonts(h);
        if (g_pref.tr_modal) {
            HWND ownd = GetWindow(h, GW_OWNER);
            MONITORINFO mi = {sizeof mi};
            HMONITOR mon = MonitorFromWindow(ownd ? ownd : h, MONITOR_DEFAULTTONEAREST);
            UINT dpi = GetDpiForWindow(h);
            int mw = MulDiv(660, dpi, 96), mh = MulDiv(680, dpi, 96);
            if (GetMonitorInfoW(mon, &mi)) {
                mw = MINI(mw, mi.rcWork.right - mi.rcWork.left);
                mh = MINI(mh, mi.rcWork.bottom - mi.rcWork.top);
            }
            RECT ow;
            int x = mi.rcWork.left, y = mi.rcWork.top;
            if (GetWindowRect(ownd ? ownd : h, &ow)) {
                x = (ow.left + ow.right - mw) / 2;
                y = (ow.top + ow.bottom - mh) / 2;
            }
            if (mi.cbSize == sizeof mi) {
                x = CLAMPI(x, mi.rcWork.left, mi.rcWork.right - mw);
                y = CLAMPI(y, mi.rcWork.top, mi.rcWork.bottom - mh);
            }
            SetWindowPos(h, NULL, x, y, mw, mh, SWP_NOZORDER | SWP_NOACTIVATE);
        }
        RECT rect;
        GetWindowRect(h, &rect);
        g_pref.natural_window = (SIZE){rect.right - rect.left, rect.bottom - rect.top};
        g_pref.natural_dpi = GetDpiForWindow(h);
        fit_settings(h);
        g_pref.viewport = CreateWindowExW(WS_EX_CONTROLPARENT, kPrefViewport, NULL, WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0,
                                          0, 0, 0, h, NULL, g_pref.inst, NULL);
        g_pref.scroll_bar =
            CreateWindowW(L"ScrollBar", NULL, WS_CHILD | WS_VISIBLE | SBS_VERT, 0, 0, 0, 0, h, NULL, g_pref.inst, NULL);
        if (g_pref.subclass)
            g_pref.subclass(g_pref.scroll_bar, pref_scrollbar_style, 2, 0);
        if (!g_pref.tr_modal)
            SetPropW(h, SETTINGS_MARK, (HANDLE)1);
        SetWindowTextW(h, g_pref.tr_modal ? T(TR_SERVICES_LABEL) : T(SETTINGS_TITLE));
        SendMessageW(h, WM_SETICON, ICON_SMALL, (LPARAM)LoadIconW(g_pref.inst, MAKEINTRESOURCEW(IDI_APP)));
        g_pref.custom = *g_pref.cfg.rec_dir != 0;
        config_path(g_pref.ini_path, COUNTOF(g_pref.ini_path));
        if (!g_pref.tr_modal) {
            for (int i = 0; i < PG_COUNT; i++) {
                HWND b = CreateWindowW(L"Button", g_tr[kPrefTabLabels[i]], WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                       0, 0, 0, 0, h, (HMENU)(INT_PTR)(PREF_NAV + i), g_pref.inst, NULL);
                g_pref.nav[i] = b;
                if (g_pref.subclass)
                    g_pref.subclass(b, pref_button_proc, 2, 0);
            }
        }
        pref_select_page(g_pref.start_page);
        if (g_pref.tr_modal)
            SetFocus(GetDlgItem(g_pref.page[PG_TRANSLATE], PREF_TR_LIST));
        else
            SetFocus(g_pref.nav[g_pref.start_page]);
        g_pref_style.key_focus = false;
        SendMessageW(h, WM_CHANGEUISTATE, MAKEWPARAM(UIS_SET, UISF_HIDEFOCUS), 0);
        if (g_pref.reopen) {
            g_pref.reopen = false;
            SetWindowPos(h, NULL, g_pref.at.x, g_pref.at.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
            fit_settings(h);
        }
        if (!g_pref.tr_modal) {
            SetTimer(h, PREF_PREPARE_TIMER, 100, NULL);
            if (g_pref.start_page == PG_ABOUT && g_pref.update_auto)
                pref_upd_check();
            if (g_pref.start_page == PG_OCR && g_pref.ocr_auto)
                pref_ocr_install(false);
        }
        g_pref.ocr_auto = false;
        g_pref.update_auto = false;
        return FALSE;
    }
    case WM_PAINT:
        if (!g_pref.tr_modal) {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(h, &ps);
            paint_rail(h, dc);
            EndPaint(h, &ps);
            return TRUE;
        }
        break;
    case WM_PRINTCLIENT:
        if (!g_pref.tr_modal) {
            paint_rail(h, (HDC)wp);
            return TRUE;
        }
        break;
    case WM_DRAWITEM: {
        DRAWITEMSTRUCT *item = (DRAWITEMSTRUCT *)lp;
        if (item->CtlType == ODT_BUTTON && item->CtlID >= PREF_NAV && item->CtlID < PREF_NAV + PG_COUNT) {
            pref_paint_control(item->hwndItem, item->hDC, pref_draw_button);
            return TRUE;
        }
        break;
    }
    case WM_TIMER:
        if (wp == PREF_TIP_TIMER) {
            pref_hide_tip();
            return TRUE;
        }
        if (wp == PREF_PREPARE_TIMER) {
            /* These two pages create the most native controls. Prepare one per
             * idle interval after the dialog opens, outside pointer feedback. */
            if (g_pref_style.wave || GetCapture())
                return TRUE;
            if (!g_pref.page[PG_CAPTURE] && ensure_page(PG_CAPTURE))
                return TRUE;
            KillTimer(h, PREF_PREPARE_TIMER);
            ensure_page(PG_HOTKEYS);
            return TRUE;
        }
        if (wp == PREF_WAVE_TIMER) {
            HWND target = g_pref_style.wave;
            if (!target || now_ms() - g_pref_style.ripple.began >= RIPPLE_MS) {
                KillTimer(h, PREF_WAVE_TIMER);
                g_pref_style.wave = NULL;
            }
            if (target && IsWindowVisible(target))
                RedrawWindow(target, NULL, NULL, RDW_INVALIDATE | RDW_UPDATENOW | RDW_NOERASE);
            return TRUE;
        }
        break;
    case WM_CTLCOLORSCROLLBAR:
        return (INT_PTR)g_pref_style.paper_brush;
    case WM_CTLCOLORDLG:
        return (INT_PTR)(g_pref.tr_modal ? g_pref_style.paper_brush : g_pref_style.rail_brush);
    case WM_CTLCOLORSTATIC:
        SetBkColor((HDC)wp, g_pref.tr_modal ? g_pref_style.paper : g_pref_style.rail);
        SetTextColor((HDC)wp, g_pref_style.ink);
        return (INT_PTR)(g_pref.tr_modal ? g_pref_style.paper_brush : g_pref_style.rail_brush);
    case WM_DESTROY:
        ui_dropdown_close();
        if (!g_pref.tr_modal)
            RemovePropW(h, SETTINGS_MARK);
        pref_tr_test_cancel_now();
        g_pref.viewport = NULL;
        g_pref_tip_anchor = NULL;
        memset(g_pref.nav, 0, sizeof g_pref.nav);
        memset(g_pref.page, 0, sizeof g_pref.page);
        memset(g_pref.page_width, 0, sizeof g_pref.page_width);
        mem_free(g_pref.ui_font_items);
        g_pref.ui_font_items = NULL;
        g_pref.ui_font_count = 0;
        g_pref.ui_font_rec_end = 0;
        if (g_pref_style.body) DeleteObject(g_pref_style.body);
        if (g_pref_style.nav_sel) DeleteObject(g_pref_style.nav_sel);
        if (g_pref_style.heading) DeleteObject(g_pref_style.heading);
        if (g_pref_style.brand) DeleteObject(g_pref_style.brand);
        if (g_pref_style.title) DeleteObject(g_pref_style.title);
        if (g_pref_style.small) DeleteObject(g_pref_style.small);
        if (g_pref_style.small_sel) DeleteObject(g_pref_style.small_sel);
        if (g_pref_style.mono) DeleteObject(g_pref_style.mono);
        g_pref_tip = NULL; /* Windows destroys the owned tip with this dialog. */
        if (g_pref_style.button_dc) DeleteDC(g_pref_style.button_dc);
        if (g_pref_style.button_bitmap) DeleteObject(g_pref_style.button_bitmap);
        g_pref_style.button_dc = NULL;
        g_pref_style.button_bitmap = NULL;
        g_pref_style.button_bits = NULL;
        g_pref_style.button_w = g_pref_style.button_h = 0;
        draw_release();
        if (g_pref_style.field_brush) DeleteObject(g_pref_style.field_brush);
        if (g_pref_style.well_brush) DeleteObject(g_pref_style.well_brush);
        if (g_pref_style.paper_brush) DeleteObject(g_pref_style.paper_brush);
        if (g_pref_style.rail_brush) DeleteObject(g_pref_style.rail_brush);
        if (g_pref_style.card_brush) DeleteObject(g_pref_style.card_brush);
        memset(&g_pref_style, 0, sizeof g_pref_style);
        return FALSE;
    case WM_VSCROLL:
        if ((HWND)lp == g_pref.scroll_bar) {
            pref_scroll_request(SB_VERT, LOWORD(wp));
            return TRUE;
        }
        break;
    case WM_ENTERSIZEMOVE:
        pref_hide_tip();
        return FALSE;
    case WM_GETMINMAXINFO: {
        MINMAXINFO *mm = (MINMAXINFO *)lp;
        mm->ptMinTrackSize.x = pref_dip(h, 520);
        mm->ptMinTrackSize.y = pref_dip(h, 380);
        SetWindowLongPtrW(h, DWLP_MSGRESULT, 0);
        return TRUE;
    }
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED) {
            pref_hide_tip();
            pref_layout_pages();
            InvalidateRect(h, NULL, TRUE);
            if (g_pref.active_page >= 0 && g_pref.page[g_pref.active_page])
                InvalidateRect(g_pref.page[g_pref.active_page], NULL, TRUE);
        }
        return FALSE;
    case WM_SETTINGCHANGE:
    case WM_THEMECHANGED:
        pref_palette();
        pref_tr_apply_theme_edits();
        RedrawWindow(h, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE);
        return FALSE;
    case WM_FONTCHANGE:
        font_list_invalidate();
        if (g_pref.page[PG_GENERAL])
            pref_populate_ui_font(g_pref.page[PG_GENERAL]);
        pref_apply_ui_font_live();
        return FALSE;
    case WM_DPICHANGED:
    case WM_DISPLAYCHANGE:
        ui_dropdown_close();
        PostMessageW(h, WM_APP_LAYOUT_PAGES, 0, 0);
        return FALSE;
    case WM_APP_LAYOUT_PAGES:
        pref_hide_tip();
        pref_fonts(h);
        fit_settings(h);
        memset(g_pref.page_width, 0, sizeof g_pref.page_width);
        pref_layout_pages();
        RedrawWindow(h, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE);
        pref_reveal_control(GetFocus());
        return TRUE;
    case WM_APP + 30:
        pref_notify_daemon(SETTINGS_QUERY_KEYS, false);
        return TRUE;
    case WM_APP_UPD_CHECKED:
        pref_upd_checked((int)wp);
        return TRUE;
    case WM_APP_UPD_PROGRESS: {
        WCHAR t[48];
        if ((int)wp >= 0)
            wsprintfW(t, T(U_DOWNLOAD_PCT), (int)wp);
        else
            lstrcpynW(t, T(U_DOWNLOADING), COUNTOF(t));
        pref_upd_status(t);
        return TRUE;
    }
    case WM_APP_UPD_FETCHED:
        pref_upd_fetched(wp != 0);
        return TRUE;
    case WM_APP_UPD_DONE:
        pref_upd_done((DWORD)wp);
        return TRUE;
    case WM_ACTIVATE: /* back in front: a pin's menu and the exit question each change a switch of their own */
        if (LOWORD(wp) == WA_INACTIVE)
            pref_hide_tip();
        if (LOWORD(wp) != WA_INACTIVE) {
            Config f;
            if (config_load(&f)) {
                g_pref.saved.pin_top = g_pref.cfg.pin_top = f.pin_top;
                g_pref.saved.pin_frame = g_pref.cfg.pin_frame = f.pin_frame;
                g_pref.saved.pin_live_text = g_pref.cfg.pin_live_text = f.pin_live_text;
                g_pref.saved.shelf_enabled = g_pref.cfg.shelf_enabled = f.shelf_enabled;
                g_pref.saved.shelf_auto_capture = g_pref.cfg.shelf_auto_capture = f.shelf_auto_capture;
                g_pref.saved.shelf_max_items = g_pref.cfg.shelf_max_items = f.shelf_max_items;
                g_pref.saved.exit_ask = g_pref.cfg.exit_ask = f.exit_ask;
                g_pref.saved.color_hex = g_pref.cfg.color_hex = f.color_hex;
                lstrcpynW(g_pref.saved.skip_update, f.skip_update, COUNTOF(g_pref.saved.skip_update));
                lstrcpynW(g_pref.cfg.skip_update, f.skip_update, COUNTOF(g_pref.cfg.skip_update));
                g_pref.saved.rec_fps = g_pref.cfg.rec_fps = f.rec_fps;
                g_pref.saved.rec_gif_fps = g_pref.cfg.rec_gif_fps = f.rec_gif_fps;
                g_pref.saved.rec_audio = g_pref.cfg.rec_audio = f.rec_audio;
                g_pref.saved.rec_countdown = g_pref.cfg.rec_countdown = f.rec_countdown;
                g_pref.saved.rec_cursor = g_pref.cfg.rec_cursor = f.rec_cursor;
                g_pref.saved.rec_click_fx = g_pref.cfg.rec_click_fx = f.rec_click_fx;
                pref_show_record_options();
                CheckDlgButton(g_pref.page[PG_PICKER], PREF_PICK_FMT, f.color_hex);
                CheckDlgButton(g_pref.page[PG_PICKER], PREF_PICK_FMT + 60, !f.color_hex);
                CheckDlgButton(g_pref.page[PG_PIN], IDC_PIN_TOP, f.pin_top ? BST_CHECKED : BST_UNCHECKED);
                CheckDlgButton(g_pref.page[PG_PIN], IDC_PIN_FRAME, f.pin_frame ? BST_CHECKED : BST_UNCHECKED);
                CheckDlgButton(g_pref.page[PG_PIN], IDC_PIN_LIVE_TEXT, f.pin_live_text ? BST_CHECKED : BST_UNCHECKED);
                pref_show_shelf_options();
                CheckDlgButton(g_pref.page[PG_CAPTURE], IDC_EXIT_ASK, f.exit_ask ? BST_CHECKED : BST_UNCHECKED);
            }
        }
        break;
    case WM_APP_SHOW_PAGE:
        if (!g_pref.tr_modal && (int)wp >= 0 && (int)wp < PG_COUNT) {
            pref_select_page((int)wp);
            if ((int)wp == PG_ABOUT && (lp == 2 || lp == 3)) {
                g_pref.update_install_auto = (lp == 3);
                pref_upd_check();
            }
            if ((int)wp == PG_OCR) {
                pref_ocr_show(); /* it may have been installed or removed meanwhile */
                if (lp == 1 && !g_pref.ocr_busy)
                    pref_ocr_install(false);
            }
        }
        return TRUE;
    case WM_APP_TR_TEST_DONE:
        pref_tr_test_done((void *)lp);
        return TRUE;
    case WM_APP_OCR_PROGRESS: {
        WCHAR t[48];
        wsprintfW(t, T(U_DOWNLOAD_PCT), (int)wp);
        SetDlgItemTextW(g_pref.page[PG_OCR], IDC_O_STATUS, t);
        SendDlgItemMessageW(g_pref.page[PG_OCR], IDC_O_BAR, PBM_SETPOS, wp, 0);
        return TRUE;
    }
    case WM_APP_OCR_DONE:
        pref_ocr_done((int)wp);
        return TRUE;
    case WM_APP_SAVE_FAILED:
        if (g_pref.active_page >= 0) {
            int current = g_pref.active_page;
            g_pref.active_page = -1;
            DestroyWindow(g_pref.page[current]);
            g_pref.page[current] = NULL;
            g_pref.page_width[current] = 0;
            g_pref.custom = *g_pref.cfg.rec_dir != 0;
            pref_select_page(current);
        }
        if (g_pref.active_page >= 0 && g_pref.nav[g_pref.active_page])
            pref_show_tip(g_pref.nav[g_pref.active_page], T(SETTINGS_SAVE_FAILED), true);
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wp) >= PREF_NAV && LOWORD(wp) < PREF_NAV + PG_COUNT && HIWORD(wp) == BN_CLICKED) {
            pref_select_page(LOWORD(wp) - PREF_NAV);
            return TRUE;
        }
        if (LOWORD(wp) == IDCANCEL && !g_pref.installing) { /* not while the installer is swapping files */
            ui_dropdown_close();
            EndDialog(h, 0);
        }
        return TRUE;
    case WM_CLOSE:
        if (!g_pref.installing) {
            ui_dropdown_close();
            EndDialog(h, 0);
        }
        return TRUE;
    }
    return FALSE;
}

void pref_helper_init(HINSTANCE inst)
{
    static bool initialized;
    g_pref.inst = inst;
    if (!initialized) {
        initialized = true;
        HMODULE cc = LoadLibraryW(L"comctl32.dll"), sh = LoadLibraryW(L"shell32.dll");
        PFN_InitCommonControlsEx icc = cc ? (PFN_InitCommonControlsEx)(void *)GetProcAddress(cc, "InitCommonControlsEx") : NULL;
        if (icc) {
            INITCOMMONCONTROLSEX ic = {sizeof ic,
                                       ICC_TAB_CLASSES | ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES | ICC_PROGRESS_CLASS};
            icc(&ic);
        }
        if (sh) {
            g_pref.folder = (PFN_SHGetFolderPathW)(void *)GetProcAddress(sh, "SHGetFolderPathW");
            g_pref.shell_exec = (PFN_ShellExecuteW)(void *)GetProcAddress(sh, "ShellExecuteW");
        }
        if (cc) {
            g_pref.subclass = (PFN_SetWindowSubclass)(void *)GetProcAddress(cc, "SetWindowSubclass");
            g_pref.subclass_default = (PFN_DefSubclassProc)(void *)GetProcAddress(cc, "DefSubclassProc");
        }
        WNDCLASSW wc = {0};
        wc.lpfnWndProc = pref_hk_proc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(NULL, IDC_HAND);
        wc.lpszClassName = L"Mica.hotkey";
        RegisterClassW(&wc);
        wc.lpfnWndProc = pref_viewport_proc;
        wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
        wc.lpszClassName = kPrefViewport;
        RegisterClassW(&wc);
        wc.lpfnWndProc = pref_toollist_proc;
        wc.lpszClassName = L"Mica.toollist";
        RegisterClassW(&wc);
        wc.lpfnWndProc = pref_toolpreview_proc;
        wc.lpszClassName = L"Mica.toolpreview";
        RegisterClassW(&wc);
        wc.lpfnWndProc = pref_beautifypreview_proc;
        wc.lpszClassName = L"Mica.beautifypreview";
        RegisterClassW(&wc);
        wc.lpfnWndProc = pref_beautifyswatch_proc;
        wc.lpszClassName = L"Mica.beautifyswatch";
        RegisterClassW(&wc);
        wc.lpfnWndProc = pref_tooltabs_proc;
        wc.lpszClassName = L"Mica.tooltabs";
        RegisterClassW(&wc);
        wc.lpfnWndProc = pref_trlist_proc;
        wc.lpszClassName = L"Mica.trlist";
        RegisterClassW(&wc);
    }
    g_pref.portable = !update_installed_copy();
    for (int id = 1; id < HK_COUNT; id++)
        g_pref.state[id] = 2;
    config_load(&g_pref.cfg);
    g_pref.saved = g_pref.cfg;
    ui_font_choose(g_pref.cfg.ui_font);
    pref_agent_sync_state();
}

int settings_main(HINSTANCE inst, const WCHAR *page)
{
    g_pref.ocr_auto = page && arg_eq(page, L"ocr-install"); /* from the installer: download the module at once */
    g_pref.update_install_auto = page && arg_eq(page, L"update-install");
    g_pref.update_auto = page && (arg_eq(page, L"update") || g_pref.update_install_auto);
    g_pref.start_page = !page                                     ? PG_GENERAL
                        : g_pref.update_auto || arg_eq(page, L"about") ? PG_ABOUT
                        : arg_eq(page, L"translate")              ? PG_TRANSLATE
                        : arg_eq(page, L"agent")                  ? PG_AGENT
                        : arg_eq(page, L"ocr") || g_pref.ocr_auto ? PG_OCR
                        : arg_eq(page, L"capture")                ? PG_CAPTURE
                        : arg_eq(page, L"annotation") || arg_eq(page, L"annotate") ? PG_ANNOTATION
                        : arg_eq(page, L"toolbar")                ? PG_TOOLBAR
                        : arg_eq(page, L"pin")                    ? PG_PIN
                        : arg_eq(page, L"record")                 ? PG_RECORD
                        : arg_eq(page, L"picker")                 ? PG_PICKER
                        : arg_eq(page, L"hotkeys")                ? PG_HOTKEYS
                                                                  : PG_GENERAL;
    HWND open = pref_ipc_find_dialog(SETTINGS_MARK);
    if (open) {
        if (page)
            PostMessageW(open, WM_APP_SHOW_PAGE, (WPARAM)g_pref.start_page,
                         g_pref.ocr_auto ? 1 : g_pref.update_install_auto ? 3 : g_pref.update_auto ? 2 : 0);
        ShowWindow(open, SW_RESTORE);
        SetForegroundWindow(open);
        return 0;
    }
    pref_helper_init(inst);
    do { /* again after the language was changed */
        lang_dialog_box(inst, IDD_SETTINGS, NULL, pref_main_proc);
        g_pref.start_page = PG_GENERAL;
    } while (g_pref.reopen);
    if (g_pref.busy && !g_pref.installing && g_pref.setup[0]) /* closed right after a download */
        DeleteFileW(g_pref.setup);
    if (g_pref.relaunch) { /* show the new version: ask the new Mica to open this page */
        HWND d = NULL;
        for (int i = 0; i < 50 && !(d = pref_ipc_find()); i++)
            Sleep(100);
        WCHAR *argv[2] = {L"settings", L"update"};
        Str r = {0};
        AllowSetForegroundWindow(ASFW_ANY);
        bool asked = d && ipc_call(d, 2, argv, &r) == 0;
        str_free(&r);
        WCHAR exe[MAX_PATH]; /* this program's name: the new one has it now */
        if (!asked && helper_exe(L"--settings", exe, MAX_PATH)) {
            Str cmd = {0};
            str_add_quoted(&cmd, exe);
            str_add(&cmd, L" --settings update");
            STARTUPINFOW si = {sizeof si};
            PROCESS_INFORMATION pi;
            if (cmd.p && CreateProcessW(exe, cmd.p, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
            }
            str_free(&cmd);
        }
    }
    return 0;
}

void settings_translate_manage(HWND owner)
{
    pref_helper_init(GetModuleHandleW(NULL));
    g_pref.tr_modal = true;
    g_pref.start_page = PG_TRANSLATE;
    g_pref.reopen = false;
    g_pref.ocr_auto = false;
    g_pref.update_auto = false;
    g_pref.update_install_auto = false;
    lang_dialog_box(g_pref.inst, IDD_SETTINGS, owner, pref_main_proc);
    g_pref.tr_modal = false;
}

int shortcuts_main(HINSTANCE inst)
{
    HWND open = pref_ipc_find_dialog(SHORTCUTS_MARK);
    if (open) {
        SetForegroundWindow(open);
        return 0;
    }
    pref_helper_init(inst);
    pref_show_help(NULL);
    return 0;
}
