/* Secondary dialogs, hover/timed tips, and themed modal alerts for preferences. */
#include "settings/settings_internal.h"
#include "ui/ui_chrome.h"
#include <dwmapi.h>
#include <limits.h>
#include <windowsx.h>

/* ---- the programs the hotkeys step aside for: a list like the one Windows has for a path ---- */

typedef BOOL(WINAPI *PFN_SetWindowTheme)(HWND, LPCWSTR, LPCWSTR);

/* a list view as Explorer draws one, the whole row selected */
static void list_look(HWND list, DWORD more)
{
    HMODULE ux = GetModuleHandleW(L"uxtheme.dll");
    PFN_SetWindowTheme set_theme = ux ? (PFN_SetWindowTheme)(void *)GetProcAddress(ux, "SetWindowTheme") : NULL;
    if (set_theme)
        set_theme(list, L"Explorer", NULL);
    SendMessageW(list, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | more);
}

static WCHAR *apps_text; /* what the text window edits */

static int apps_sel(HWND list) { return (int)SendMessageW(list, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED); }

static void apps_select(HWND list, int i)
{
    LVITEMW it = {0};
    it.stateMask = it.state = LVIS_SELECTED | LVIS_FOCUSED;
    SendMessageW(list, LVM_SETITEMSTATE, (WPARAM)i, (LPARAM)&it);
    SendMessageW(list, LVM_ENSUREVISIBLE, (WPARAM)i, FALSE);
}

static int apps_add(HWND list, const WCHAR *name)
{
    LVITEMW it = {0};
    it.mask = LVIF_TEXT;
    it.iItem = INT_MAX;
    it.pszText = (WCHAR *)name;
    return (int)SendMessageW(list, LVM_INSERTITEMW, 0, (LPARAM)&it);
}

/* s, names with | between them, as the rows of the list */
static void apps_fill(HWND list, const WCHAR *s)
{
    SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
    for (const WCHAR *e; *s; s = *e ? e + 1 : e) {
        while (*s == L' ')
            s++;
        for (e = s; *e && *e != L'|'; e++) {
        }
        int n = (int)(e - s);
        while (n && s[n - 1] == L' ')
            n--;
        WCHAR name[MAX_PATH];
        if (n && n < MAX_PATH) {
            lstrcpynW(name, s, n + 1);
            apps_add(list, name);
        }
    }
}

/* the rows back as one text; false when they do not fit */
static bool apps_join(HWND list, WCHAR *out, int cap)
{
    int n = 0, rows = (int)SendMessageW(list, LVM_GETITEMCOUNT, 0, 0);
    out[0] = 0;
    for (int i = 0; i < rows; i++) {
        WCHAR name[MAX_PATH];
        LVITEMW it = {0};
        it.pszText = name;
        it.cchTextMax = MAX_PATH;
        int len = (int)SendMessageW(list, LVM_GETITEMTEXTW, (WPARAM)i, (LPARAM)&it);
        if (!len)
            continue;
        if (n + !!n + len >= cap)
            return false;
        if (n)
            out[n++] = L'|';
        lstrcpyW(out + n, name);
        n += len;
    }
    return true;
}

static void apps_edit_row(HWND list, int i)
{
    if (i < 0)
        return;
    SetFocus(list);
    SendMessageW(list, LVM_EDITLABELW, (WPARAM)i, 0);
}

/* row i goes; the one that takes its place, or the last, is selected */
static void apps_delete(HWND list, int i)
{
    if (i < 0)
        return;
    SendMessageW(list, LVM_DELETEITEM, (WPARAM)i, 0);
    int rows = (int)SendMessageW(list, LVM_GETITEMCOUNT, 0, 0);
    if (rows)
        apps_select(list, i < rows ? i : rows - 1);
}

/* a program picked in Windows' file window: its file name, once */
static void apps_browse(HWND h, HWND list)
{
    WCHAR path[MAX_PATH];
    if (!pref_pick_path(h, path, MAX_PATH, true, NULL, NULL))
        return;
    const WCHAR *name = wcsrchr(path, L'\\');
    LVFINDINFOW find = {LVFI_STRING, name ? name + 1 : path};
    int i = (int)SendMessageW(list, LVM_FINDITEMW, (WPARAM)-1, (LPARAM)&find);
    apps_select(list, i >= 0 ? i : apps_add(list, find.psz));
}

static INT_PTR CALLBACK apps_text_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    (void)lp;
    if (m == WM_INITDIALOG) {
        SetWindowTextW(h, T(APPS_TITLE));
        SetDlgItemTextW(h, IDC_APPS_TEXT_LABEL, T(APPS_TEXT_LABEL));
        SetDlgItemTextW(h, IDOK, T(OK_BTN));
        SetDlgItemTextW(h, IDCANCEL, T(O_CANCEL_BTN));
        SendDlgItemMessageW(h, IDC_APPS_TEXT_EDIT, EM_LIMITTEXT, COUNTOF(g_pref.cfg.block_apps) - 1, 0);
        SetDlgItemTextW(h, IDC_APPS_TEXT_EDIT, apps_text);
        return TRUE;
    }
    if (m == WM_COMMAND && (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL)) {
        if (LOWORD(wp) == IDOK)
            GetDlgItemTextW(h, IDC_APPS_TEXT_EDIT, apps_text, COUNTOF(g_pref.cfg.block_apps));
        EndDialog(h, LOWORD(wp));
        return TRUE;
    }
    return FALSE;
}

static void clamp_dialog_to_monitor(HWND h)
{
    RECT wr;
    if (!GetWindowRect(h, &wr))
        return;
    MONITORINFO mi = {sizeof mi};
    if (!GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTOPRIMARY), &mi))
        return;
    int w = wr.right - wr.left, ht = wr.bottom - wr.top;
    int x = CLAMPI(wr.left, mi.rcWork.left, MAXI(mi.rcWork.left, mi.rcWork.right - w));
    int y = CLAMPI(wr.top, mi.rcWork.top, MAXI(mi.rcWork.top, mi.rcWork.bottom - ht));
    if (x != wr.left || y != wr.top)
        SetWindowPos(h, NULL, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

INT_PTR CALLBACK pref_apps_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    static const struct {
        unsigned short id, s;
    } kButtons[] = {{IDC_APPS_NEW, S_APPS_NEW},       {IDC_APPS_EDIT, S_APPS_EDIT}, {IDC_APPS_BROWSE, S_APPS_BROWSE},
                    {IDC_APPS_DELETE, S_APPS_DELETE}, {IDC_APPS_TEXT, S_APPS_TEXT}, {IDOK, S_OK_BTN},
                    {IDCANCEL, S_O_CANCEL_BTN}};
    HWND list = GetDlgItem(h, IDC_LIST);
    switch (m) {
    case WM_INITDIALOG: {
        SetWindowTextW(h, T(APPS_TITLE));
        for (int i = 0; i < COUNTOF(kButtons); i++)
            SetDlgItemTextW(h, kButtons[i].id, g_tr[kButtons[i].s]);
        list_look(list, LVS_EX_GRIDLINES);
        LVCOLUMNW col = {0};
        col.mask = LVCF_WIDTH;
        SendMessageW(list, LVM_INSERTCOLUMNW, 0, (LPARAM)&col);
        SendMessageW(list, LVM_SETCOLUMNWIDTH, 0, LVSCW_AUTOSIZE_USEHEADER);
        apps_fill(list, g_pref.cfg.block_apps);
        if (SendMessageW(list, LVM_GETITEMCOUNT, 0, 0))
            apps_select(list, 0);
        return TRUE;
    }
    case WM_SIZE:
        if (list)
            SendMessageW(list, LVM_SETCOLUMNWIDTH, 0, LVSCW_AUTOSIZE_USEHEADER);
        return FALSE;
    case WM_DISPLAYCHANGE:
        clamp_dialog_to_monitor(h);
        if (list)
            SendMessageW(list, LVM_SETCOLUMNWIDTH, 0, LVSCW_AUTOSIZE_USEHEADER);
        return FALSE;
    case WM_NOTIFY: {
        const NMHDR *n = (const NMHDR *)lp;
        if (n->idFrom != IDC_LIST)
            break;
        if (n->code == NM_DBLCLK)
            apps_edit_row(list, ((const NMITEMACTIVATE *)lp)->iItem);
        else if (n->code == LVN_KEYDOWN && ((const NMLVKEYDOWN *)lp)->wVKey == VK_DELETE)
            apps_delete(list, apps_sel(list));
        else if (n->code == LVN_KEYDOWN && ((const NMLVKEYDOWN *)lp)->wVKey == VK_F2)
            apps_edit_row(list, apps_sel(list));
        else if (n->code == LVN_BEGINLABELEDITW)
            SendMessageW((HWND)SendMessageW(list, LVM_GETEDITCONTROL, 0, 0), EM_LIMITTEXT, MAX_PATH - 1, 0);
        else if (n->code == LVN_ENDLABELEDITW) { /* the row keeps what was typed, trimmed; an empty row goes */
            const NMLVDISPINFOW *d = (const NMLVDISPINFOW *)lp;
            WCHAR name[MAX_PATH], *t = name;
            LVITEMW it = {0};
            it.pszText = name;
            it.cchTextMax = MAX_PATH;
            if (d->item.pszText)
                lstrcpynW(name, d->item.pszText, MAX_PATH);
            else
                SendMessageW(list, LVM_GETITEMTEXTW, (WPARAM)d->item.iItem, (LPARAM)&it);
            while (*t == L' ')
                t++;
            for (int k = lstrlenW(t); k && t[k - 1] == L' ';)
                t[--k] = 0;
            it.pszText = t;
            if (*t)
                SendMessageW(list, LVM_SETITEMTEXTW, (WPARAM)d->item.iItem, (LPARAM)&it);
            else
                apps_delete(list, d->item.iItem);
        }
        SetWindowLongPtrW(h, DWLP_MSGRESULT, FALSE);
        return TRUE;
    }
    case WM_COMMAND:
        if (HIWORD(wp) != BN_CLICKED)
            break;
        if (SendMessageW(list, LVM_GETEDITCONTROL, 0, 0)) { /* Enter or Esc ends the editing of a row */
            if (LOWORD(wp) == IDCANCEL)
                SendMessageW(list, LVM_CANCELEDITLABEL, 0, 0);
            else
                SetFocus(list);
            if (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL)
                return TRUE;
        }
        switch (LOWORD(wp)) {
        case IDC_APPS_NEW: {
            int i = apps_add(list, L"");
            apps_select(list, i);
            apps_edit_row(list, i);
            break;
        }
        case IDC_APPS_EDIT:
            apps_edit_row(list, apps_sel(list));
            break;
        case IDC_APPS_BROWSE:
            apps_browse(h, list);
            break;
        case IDC_APPS_DELETE:
            apps_delete(list, apps_sel(list));
            break;
        case IDC_APPS_TEXT: {
            WCHAR t[COUNTOF(g_pref.cfg.block_apps)];
            apps_join(list, t, COUNTOF(t));
            apps_text = t;
            if (lang_dialog_box(g_pref.inst, IDD_APPS_TEXT, h, apps_text_proc) == IDOK)
                apps_fill(list, t);
            break;
        }
        case IDOK: {
            WCHAR t[COUNTOF(g_pref.cfg.block_apps)];
            if (!apps_join(list, t, COUNTOF(t))) {
                MessageBeep(MB_ICONWARNING);
                break;
            }
            if (lstrcmpW(t, g_pref.cfg.block_apps)) {
                lstrcpyW(g_pref.cfg.block_apps, t);
                pref_apply();
            }
            EndDialog(h, IDOK);
            break;
        }
        case IDCANCEL:
            EndDialog(h, IDCANCEL);
            break;
        }
        return TRUE;
    case WM_CLOSE:
        EndDialog(h, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}

/* ---- shortcut list: short and plain, the few keys people actually use ------------- */

/* One row: what it does, and its keys. The keys are a toolbar action shortcut (`tb_act >= 0`),
 * a fixed name (the same in every language), else a text, else the global hotkey `hk` as it is set. */
typedef struct {
    int group; /* 0..2: S_SC_G_CAPTURE + group */
    int what;  /* S_... */
    const WCHAR *keys;
    int keys_s; /* S_..., 0: none */
    int hk;
    int tb_act; /* TB_ACT_*, or -1 */
} Shortcut;

static const Shortcut kShortcuts[] = {
    {0, S_SC_START, NULL, 0, HK_CAPTURE, -1},
    {0, S_SC_COPY_HK, NULL, 0, HK_COPY, -1},
    {0, S_SC_QUICK, NULL, 0, HK_QUICK, -1},
    {0, S_SC_PICKER, NULL, 0, HK_PICK, -1},
    {0, S_SC_WINDOW, NULL, S_K_CLICK, 0, -1},
    {0, S_SC_COPY, NULL, S_K_ENTER_DBL, 0, -1},
    {0, S_SC_SAVE, NULL, 0, 0, TB_ACT_SAVE},
    {0, S_SC_PIN, NULL, 0, 0, TB_ACT_PIN},
    {0, S_SC_OCR, NULL, 0, 0, TB_ACT_OCR},
    {0, S_PRIVACY_CAPTURE, NULL, 0, 0, TB_ACT_PRIVACY},
    {0, S_SC_BEAUTIFY, NULL, 0, 0, TB_ACT_BEAUTIFY},
    {0, S_PM_OCR, NULL, 0, 0, TB_ACT_OCRCOPY},
    {0, S_SC_LONG, NULL, 0, 0, TB_ACT_LONG},
    {0, S_SC_SIZE, L"Ctrl+R", 0, 0, -1},
    {0, S_SC_GIF, NULL, 0, 0, TB_ACT_GIF},
    {0, S_SC_REC, NULL, 0, 0, TB_ACT_REC},
    {0, S_SC_HISTORY, L",  /  .", 0, 0, -1},
    {0, S_SC_UNDO, L"Ctrl+Z", 0, 0, -1},
    {0, S_SC_CANCEL, L"Esc", 0, 0, -1},
    {1, S_SC_PIN_CLIP, NULL, 0, HK_PIN, -1},
    {1, S_SC_ZOOM, NULL, S_K_WHEEL, 0, -1},
    {1, S_SC_OPACITY, NULL, S_K_CTRL_WHEEL, 0, -1},
    {1, S_SC_PIN_ROTATE, L"Ctrl+R / Ctrl+Shift+R", 0, 0, -1},
    {1, S_SC_PIN_FLIP, L"Ctrl+Shift+H / V", 0, 0, -1},
    {1, S_SC_PIN_THROUGH, NULL, 0, HK_PIN_THROUGH, -1},
    {1, S_SC_CLOSE, NULL, S_K_DBL_ESC, 0, -1},
    {2, S_SC_GROW, NULL, S_K_WHEEL_CAP, 0, -1},
    {2, S_SC_NUDGE, NULL, S_K_ARROWS, 0, -1},
    {2, S_SC_NUDGE10, NULL, S_K_SHIFT_SAME, 0, -1},
    {2, S_SC_COLOR, NULL, S_K_C_CAP, 0, -1},
};

static void shortcuts_size_columns(HWND h, HWND list)
{
    if (!list)
        return;
    RECT rc;
    GetClientRect(list, &rc);
    int cw = rc.right - rc.left;
    int w0 = cw * 11 / 20;
    int sb = GetSystemMetricsForDpi(SM_CXVSCROLL, GetDpiForWindow(h));
    SendMessageW(list, LVM_SETCOLUMNWIDTH, 0, w0);
    SendMessageW(list, LVM_SETCOLUMNWIDTH, 1, MAXI(1, cw - w0 - sb));
}

static void fill_shortcuts(HWND h, HWND list)
{
    list_look(list, 0);
    LVCOLUMNW col = {0};
    col.mask = LVCF_TEXT | LVCF_WIDTH;
    col.cx = 100;
    col.pszText = L"";
    SendMessageW(list, LVM_INSERTCOLUMNW, 0, (LPARAM)&col);
    col.pszText = L"";
    SendMessageW(list, LVM_INSERTCOLUMNW, 1, (LPARAM)&col);
    SendMessageW(list, LVM_ENABLEGROUPVIEW, TRUE, 0);
    for (int g = 0; g < 3; g++) {
        LVGROUP lg = {0};
        lg.cbSize = sizeof lg;
        lg.mask = LVGF_HEADER | LVGF_GROUPID;
        lg.pszHeader = (WCHAR *)g_tr[S_SC_G_CAPTURE + g];
        lg.iGroupId = g;
        SendMessageW(list, LVM_INSERTGROUP, (WPARAM)-1, (LPARAM)&lg);
    }
    for (int i = 0; i < COUNTOF(kShortcuts); i++) {
        const Shortcut *s = &kShortcuts[i];
        WCHAR keys[40];
        if (s->tb_act >= 0) {
            TbKey tk = g_pref.cfg.toolbar.action_key[s->tb_act];
            if (tk.vk)
                hotkey_format(tk.mod, tk.vk, keys);
            else
                lstrcpynW(keys, T(SC_UNSET), COUNTOF(keys));
        } else if (s->keys || s->keys_s)
            lstrcpynW(keys, s->keys ? s->keys : g_tr[s->keys_s], COUNTOF(keys));
        else if (g_pref.cfg.vk[s->hk])
            hotkey_format(g_pref.cfg.mod[s->hk], g_pref.cfg.vk[s->hk], keys);
        else
            lstrcpynW(keys, T(SC_UNSET), COUNTOF(keys));
        LVITEMW it = {0};
        it.mask = LVIF_TEXT | LVIF_GROUPID;
        it.iItem = i;
        it.iGroupId = s->group;
        it.pszText = (WCHAR *)g_tr[s->what];
        int row = (int)SendMessageW(list, LVM_INSERTITEMW, 0, (LPARAM)&it);
        it.mask = LVIF_TEXT;
        it.iItem = row;
        it.iSubItem = 1;
        it.pszText = keys;
        SendMessageW(list, LVM_SETITEMTEXTW, (WPARAM)row, (LPARAM)&it);
    }
    shortcuts_size_columns(h, list);
}

INT_PTR CALLBACK pref_shortcuts_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    (void)lp;
    if (m == WM_INITDIALOG) {
        UINT dpi = GetDpiForWindow(h);
        int smx = GetSystemMetricsForDpi(SM_CXSMICON, dpi), smy = GetSystemMetricsForDpi(SM_CYSMICON, dpi);
        HICON small = LoadImageW(g_pref.inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, smx, smy, 0);
        SendMessageW(h, WM_SETICON, ICON_SMALL, (LPARAM)small);
        SetPropW(h, SHORTCUTS_MARK, (HANDLE)1);
        SetWindowTextW(h, T(SHORTCUTS_TITLE));
        SetDlgItemTextW(h, IDOK, T(OK_BTN));
        fill_shortcuts(h, GetDlgItem(h, IDC_LIST));
        SetForegroundWindow(h);
        return TRUE;
    }
    if (m == WM_SIZE) {
        shortcuts_size_columns(h, GetDlgItem(h, IDC_LIST));
        return FALSE;
    }
    if (m == WM_DISPLAYCHANGE) {
        clamp_dialog_to_monitor(h);
        shortcuts_size_columns(h, GetDlgItem(h, IDC_LIST));
        return FALSE;
    }
    if (m == WM_DESTROY)
        RemovePropW(h, SHORTCUTS_MARK);
    if ((m == WM_COMMAND && (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL)) || m == WM_CLOSE) {
        EndDialog(h, 0);
        return TRUE;
    }
    return FALSE;
}

void pref_show_help(HWND owner)
{
    lang_dialog_box(g_pref.inst, IDD_SHORTCUTS, owner, pref_shortcuts_proc);
}

/* A single tip serves all pages: a small rounded card under its anchor, in the
 * preferences' colors. It never takes activation or the mouse. */
#define PREF_TIP_CLASS L"Mica.preferences.tip"
HWND g_pref_tip, g_pref_tip_anchor;
static WCHAR tip_text[1024];

static LRESULT CALLBACK tip_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_NCHITTEST)
        return HTTRANSPARENT;
    if (m == WM_MOUSEACTIVATE)
        return MA_NOACTIVATE;
    if (m == WM_ERASEBKGND)
        return 1;
    if (m == WM_PAINT || m == WM_PRINTCLIENT) {
        PAINTSTRUCT ps;
        HDC dc = m == WM_PAINT ? BeginPaint(h, &ps) : (HDC)w;
        RECT r;
        GetClientRect(h, &r);
        SetDCBrushColor(dc, g_pref_style.dark ? g_pref_style.field : g_pref_style.card);
        FillRect(dc, &r, GetStockObject(DC_BRUSH));
        HGDIOBJ old = SelectObject(dc, g_pref_style.body);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, g_pref_style.ink);
        InflateRect(&r, -pref_dip(h, 12), -pref_dip(h, 8));
        DrawTextW(dc, tip_text, -1, &r, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
        SelectObject(dc, old);
        if (m == WM_PAINT)
            EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static bool ensure_tip(void)
{
    if (!g_pref_tip) {
        WNDCLASSW wc = {CS_DROPSHADOW, tip_proc, 0, 0, g_pref.inst, NULL, LoadCursorW(NULL, IDC_ARROW), NULL, NULL,
                        PREF_TIP_CLASS};
        RegisterClassW(&wc); /* again after a language change reopened the window: already there */
        g_pref_tip = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT, PREF_TIP_CLASS, NULL,
                                     WS_POPUP, 0, 0, 0, 0, g_pref.dlg, NULL, g_pref.inst, NULL);
        if (g_pref_tip) {
            DWORD round = 3; /* DWMWA_WINDOW_CORNER_PREFERENCE: DWMWCP_ROUNDSMALL */
            DwmSetWindowAttribute(g_pref_tip, 33, &round, sizeof round);
        }
    }
    return g_pref_tip != NULL;
}

void pref_hide_tip(void)
{
    if (!g_pref_tip_anchor)
        return;
    ShowWindow(g_pref_tip, SW_HIDE);
    KillTimer(g_pref.dlg, PREF_TIP_TIMER);
    g_pref_tip_anchor = NULL;
}

void pref_show_tip(HWND anchor, const WCHAR *msg, bool timed)
{
    RECT r;
    if (!anchor || !IsWindowVisible(anchor) || !GetWindowRect(anchor, &r) || !ensure_tip())
        return;
    pref_hide_tip();
    lstrcpynW(tip_text, msg, COUNTOF(tip_text));
    int pad_x = pref_dip(anchor, 12), pad_y = pref_dip(anchor, 8);
    RECT window, text = {0, 0, pref_dip(anchor, 360), 0};
    HDC dc = GetDC(g_pref_tip);
    if (dc) {
        HGDIOBJ old = SelectObject(dc, g_pref_style.body);
        DrawTextW(dc, tip_text, -1, &text, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        SelectObject(dc, old);
        ReleaseDC(g_pref_tip, dc);
    }
    int w = text.right + 2 * pad_x, ht = text.bottom + 2 * pad_y;
    int x = r.left, y = r.bottom + pref_dip(anchor, 4);
    if (GetWindowRect(g_pref.dlg, &window)) {
        int gap = pref_dip(anchor, 12);
        x = MAXI(window.left + gap, MINI(x, window.right - w - gap));
    }
    MONITORINFO mi = {sizeof mi};
    if (GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &mi)) {
        if (y + ht > mi.rcWork.bottom) /* no room below the anchor: above it */
            y = r.top - pref_dip(anchor, 4) - ht;
        x = MAXI(mi.rcWork.left, MINI(x, mi.rcWork.right - w));
    }
    BOOL dark = g_pref_style.dark;
    DwmSetWindowAttribute(g_pref_tip, 20, &dark, sizeof dark);
    SetWindowPos(g_pref_tip, HWND_TOP, x, y, w, ht, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(g_pref_tip, NULL, FALSE);
    g_pref_tip_anchor = anchor;
    if (timed)
        SetTimer(g_pref.dlg, PREF_TIP_TIMER, 6000, NULL);
}

/* The text of a control that is cut short, or explained, shown when the mouse rests on it. text: read
 * each time, so a path that changes is shown as it is now. */
static LRESULT CALLBACK hover_tip_proc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR text)
{
    if (m == WM_MOUSEMOVE && g_pref_tip_anchor != h) {
        TRACKMOUSEEVENT t = {sizeof t, TME_HOVER | TME_LEAVE, h, HOVER_DEFAULT};
        TrackMouseEvent(&t);
    } else if (m == WM_MOUSEHOVER && *(const WCHAR *)text)
        pref_show_tip(h, (const WCHAR *)text, false);
    else if ((m == WM_MOUSELEAVE || m == WM_LBUTTONDOWN || m == WM_NCDESTROY) && g_pref_tip_anchor == h)
        pref_hide_tip();
    if (m == WM_NCDESTROY)
        RemovePropW(h, L"Mica.tip.bound");
    return g_pref.subclass_default(h, m, w, l);
}

void pref_add_tip(HWND page, int field, const WCHAR *text)
{
    HWND control = GetDlgItem(page, field);
    if (control && g_pref.subclass)
        g_pref.subclass(control, hover_tip_proc, 5, (DWORD_PTR)text);
}

/* ---- an alert in Mica's native card + footer look (light, dark, high contrast);
 * returns IDOK or IDCANCEL. ---- */
PrefAlertState g_pref_alert;

typedef struct {
    uint32_t card, footer, sep, line, ink, muted;
    uint32_t sec_bg, sec_hover, sec_down, sec_bdr, sec_bdr_hot;
    uint32_t pri_bg, pri_hover, pri_down, pri_bdr, pri_bdr_hot, on_pri;
    uint32_t focus_ring, sec_focus_ring;
} AlertColors;

static int alert_dip(HWND h, int value)
{
    return pref_dip_for(g_pref_alert.dpi ? g_pref_alert.dpi : GetDpiForWindow(h), value);
}

static HFONT alert_font(UINT dpi, int size, int weight)
{
    LOGFONTW lf = {0};
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfOutPrecision = OUT_DEFAULT_PRECIS;
    lf.lfClipPrecision = CLIP_DEFAULT_PRECIS;
    lf.lfQuality = CLEARTYPE_QUALITY;
    lf.lfPitchAndFamily = DEFAULT_PITCH;
    lstrcpynW(lf.lfFaceName, ui_font_face(), LF_FACESIZE);
    lf.lfHeight = -pref_dip_for(dpi, size);
    lf.lfWeight = weight;
    return CreateFontIndirectW(&lf);
}

static void alert_fonts(PrefPopupFonts *f, UINT dpi)
{
    pref_popup_fonts_free(f);
    f->title = alert_font(dpi, 15, FW_SEMIBOLD);
    f->heading = alert_font(dpi, 13, FW_SEMIBOLD);
    f->body = alert_font(dpi, 13, FW_NORMAL);
    f->strong = alert_font(dpi, 13, FW_MEDIUM);
    f->small = alert_font(dpi, 12, FW_NORMAL);
}

static void alert_colors(AlertColors *c)
{
    if (g_pref_style.high) {
        c->card = c->footer = ui_sys_rgb(COLOR_WINDOW);
        c->ink = c->muted = c->sep = c->line = ui_sys_rgb(COLOR_WINDOWTEXT);
        c->sec_bg = c->sec_hover = c->sec_down = ui_sys_rgb(COLOR_BTNFACE);
        c->pri_bg = c->pri_hover = c->pri_down = ui_sys_rgb(COLOR_HIGHLIGHT);
        c->on_pri = ui_sys_rgb(COLOR_HIGHLIGHTTEXT);
        c->sec_bdr = c->sec_bdr_hot = c->pri_bdr = c->pri_bdr_hot = c->focus_ring = c->sec_focus_ring = c->ink;
    } else if (g_pref_style.dark) {
        c->card = 0x1E293Bu;
        c->footer = 0x151F30u;
        c->sep = 0x2B3A52u;
        c->line = 0x334155u;
        c->ink = 0xF1F5F9u;
        c->muted = 0x94A3B8u;
        c->sec_bg = 0x253348u;
        c->sec_hover = 0x2E3E56u;
        c->sec_down = 0x1C283Au;
        c->sec_bdr = 0x384963u;
        c->sec_bdr_hot = 0x4B5F7Eu;
        c->sec_focus_ring = 0x34D399u;
        c->on_pri = 0xFFFFFFu;
        c->pri_bg = 0x17A871u;
        c->pri_hover = 0x1EB97Eu;
        c->pri_down = 0x138B5Du;
        c->pri_bdr = 0x24BE84u;
        c->pri_bdr_hot = 0x34D399u;
        c->focus_ring = 0x34D399u;
    } else {
        c->card = 0xFFFFFFu;
        c->footer = 0xF8FAFCu;
        c->sep = 0xE2E8F0u;
        c->line = 0xCBD5E1u;
        c->ink = 0x0F172Au;
        c->muted = 0x64748Bu;
        c->sec_bg = 0xFFFFFFu;
        c->sec_hover = 0xF1F5F9u;
        c->sec_down = 0xE2E8F0u;
        c->sec_bdr = 0xCBD5E1u;
        c->sec_bdr_hot = 0x94A3B8u;
        c->sec_focus_ring = 0x15AC70u;
        c->on_pri = 0xFFFFFFu;
        c->pri_bg = 0x15AC70u;
        c->pri_hover = 0x129863u;
        c->pri_down = 0x0F8254u;
        c->pri_bdr = 0x11915Eu;
        c->pri_bdr_hot = 0x0E7D51u;
        c->focus_ring = 0x15AC70u;
    }
}

static const WCHAR *alert_label(int index)
{
    if (index)
        return g_pref_alert.cancel_label ? g_pref_alert.cancel_label : T(TR_CANCEL);
    return g_pref_alert.ok_label ? g_pref_alert.ok_label : T(OK_BTN);
}

static void alert_apply_chrome(HWND o)
{
    AlertColors c;
    alert_colors(&c);
    DWORD round = 2; /* DWMWCP_ROUND */
    bool rounded = SUCCEEDED(DwmSetWindowAttribute(o, 33, &round, sizeof round));
    g_pref_alert.border = !rounded || g_pref_style.high;
    BOOL dark = g_pref_style.dark;
    DwmSetWindowAttribute(o, 20, &dark, sizeof dark);
    COLORREF bcol = g_pref_style.high ? 0xFFFFFFFF : ui_cref(c.line);
    DwmSetWindowAttribute(o, 34, &bcol, sizeof bcol);
}

static void alert_layout(HWND o, UINT dpi, const RECT *suggested)
{
    if (!dpi)
        dpi = GetDpiForWindow(o);
    if (!dpi)
        dpi = 96;
    if (g_pref_alert.dpi != dpi) {
        g_pref_alert.dpi = dpi;
        alert_fonts(&g_pref_alert.fonts, dpi);
    }

    MONITORINFO mi = {sizeof mi};
    HMONITOR mon = suggested            ? MonitorFromRect(suggested, MONITOR_DEFAULTTONEAREST)
                 : g_pref_alert.owner   ? MonitorFromWindow(g_pref_alert.owner, MONITOR_DEFAULTTOPRIMARY)
                                        : MonitorFromWindow(o, MONITOR_DEFAULTTOPRIMARY);
    if (!GetMonitorInfoW(mon, &mi))
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &mi.rcWork, 0);
    RECT work = mi.rcWork, anchor = work;
    if (suggested)
        anchor = *suggested;
    else if (g_pref_alert.owner)
        GetWindowRect(g_pref_alert.owner, &anchor);

    bool ask = g_pref_alert.ask;
    bool conflicts = g_pref_alert.conflicts != NULL;
    bool has_title = g_pref_alert.title && g_pref_alert.title[0];
    int pad_x = alert_dip(o, 20), body_top = alert_dip(o, 20), body_bot = alert_dip(o, 18);
    int foot_pad_y = alert_dip(o, 12), bh = alert_dip(o, 30), bgap = alert_dip(o, 8);
    int work_w = MAXI(1, work.right - work.left), work_h = MAXI(1, work.bottom - work.top);
    int button[2] = {alert_dip(o, 68), alert_dip(o, 68)};
    int title_1w = 0, body_1w = 0;
    HDC dc = GetDC(o);
    if (dc) {
        HGDIOBJ old = SelectObject(dc, g_pref_alert.fonts.strong);
        for (int i = 0; i <= (int)ask; i++) {
            SelectObject(dc, i == 0 ? g_pref_alert.fonts.strong : g_pref_alert.fonts.body);
            RECT t = {0};
            DrawTextW(dc, alert_label(i), -1, &t, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
            button[i] = MAXI(alert_dip(o, 68), t.right + alert_dip(o, 28));
        }
        if (has_title) {
            RECT t1 = {0};
            SelectObject(dc, g_pref_alert.fonts.title);
            DrawTextW(dc, g_pref_alert.title, -1, &t1, DT_CALCRECT | DT_NOPREFIX);
            title_1w = t1.right;
        }
        RECT b1 = {0};
        SelectObject(dc, g_pref_alert.fonts.body);
        DrawTextW(dc, g_pref_alert.text, -1, &b1, DT_CALCRECT | DT_NOPREFIX);
        body_1w = b1.right;
        SelectObject(dc, old);
    }

    int btn_row_w = pad_x * 2 + button[0] + (ask ? bgap + button[1] : 0);
    int max_w = MAXI(alert_dip(o, 240), work_w - alert_dip(o, 32));
    int width;
    if (conflicts) {
        width = MINI(MAXI(alert_dip(o, 400), btn_row_w), max_w);
    } else {
        int want_w = MINI(alert_dip(o, 380), pad_x * 2 + MAXI(title_1w, body_1w));
        width = MINI(MAXI(alert_dip(o, 308), MAXI(btn_row_w, want_w)), max_w);
    }

    int text_w = MAXI(1, width - pad_x * 2);
    int body_y = body_top;
    RECT body = {0, 0, text_w, alert_dip(o, 18)};
    g_pref_alert.title_rc = (RECT){0};
    if (dc) {
        HGDIOBJ old = SelectObject(dc, g_pref_alert.fonts.body);
        if (has_title) {
            RECT tr = {0, 0, text_w, 0};
            SelectObject(dc, g_pref_alert.fonts.title);
            DrawTextW(dc, g_pref_alert.title, -1, &tr, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
            int title_h = MAXI(tr.bottom, alert_dip(o, 20));
            g_pref_alert.title_rc = (RECT){pad_x, body_top, width - pad_x, body_top + title_h};
            body_y = body_top + title_h + alert_dip(o, 6);
        }
        SelectObject(dc, g_pref_alert.fonts.body);
        DrawTextW(dc, g_pref_alert.text, -1, &body, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        SelectObject(dc, old);
        ReleaseDC(o, dc);
    } else if (has_title) {
        int title_h = alert_dip(o, 20);
        g_pref_alert.title_rc = (RECT){pad_x, body_top, width - pad_x, body_top + title_h};
        body_y = body_top + title_h + alert_dip(o, 6);
    }

    int text_h = MAXI(body.bottom, alert_dip(o, 18));
    g_pref_alert.body = (RECT){pad_x, body_y, width - pad_x, body_y + text_h};
    int content_bottom = g_pref_alert.body.bottom;
    if (conflicts) {
        int count = 0;
        for (int id = 1; id < HK_COUNT; id++)
            count += !!g_pref_alert.conflicts[id][0];
        if (count > 0) {
            int list_gap = alert_dip(o, 12);
            int fixed_h = content_bottom + list_gap + body_bot + 1 + foot_pad_y * 2 + bh;
            int row = CLAMPI((work_h - fixed_h - alert_dip(o, 32)) / count, alert_dip(o, 22), alert_dip(o, 34));
            g_pref_alert.row_height = row;
            g_pref_alert.list = (RECT){pad_x, content_bottom + list_gap, width - pad_x,
                                       content_bottom + list_gap + row * count};
            content_bottom = g_pref_alert.list.bottom;
        }
    }
    g_pref_alert.sep_y = content_bottom + body_bot;
    int btn_y = g_pref_alert.sep_y + 1 + foot_pad_y;
    int right = width - pad_x;
    for (int i = 0; i <= (int)ask; i++) {
        g_pref_alert.button[i] = (RECT){right - button[i], btn_y, right, btn_y + bh};
        right -= button[i] + bgap;
    }
    int height = btn_y + bh + foot_pad_y;
    int x = CLAMPI((anchor.left + anchor.right - width) / 2, work.left, MAXI(work.left, work.right - width));
    int y = CLAMPI((anchor.top + anchor.bottom - height) / 2, work.top, MAXI(work.top, work.bottom - height));
    SetWindowPos(o, NULL, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    InvalidateRect(o, NULL, FALSE);
}

static void alert_conflicts(HWND window, HDC dc, const AlertColors *c)
{
    RECT list = g_pref_alert.list;
    int inset = alert_dip(window, 12), row_height = g_pref_alert.row_height;
    for (int id = 1; id < HK_COUNT; id++) {
        const WCHAR *key = g_pref_alert.conflicts[id];
        if (!*key)
            continue;
        RECT row = {list.left + inset, list.top, list.right - inset, list.top + row_height};
        SelectObject(dc, g_pref_alert.fonts.heading);
        SIZE size = {0};
        GetTextExtentPoint32W(dc, key, lstrlenW(key), &size);
        SetTextColor(dc, ui_cref(c->ink));
        DrawTextW(dc, key, -1, &row, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        row.right -= size.cx + inset;
        SelectObject(dc, g_pref_alert.fonts.body);
        DrawTextW(dc, g_tr[kPrefGlobalLabels[id]], -1, &row, DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        list.top += row_height;
    }
}

static int alert_hit(LPARAM l)
{
    POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    for (int i = 0; i <= (int)g_pref_alert.ask; i++)
        if (PtInRect(&g_pref_alert.button[i], p))
            return i;
    return -1;
}

static void alert_paint(HWND h, HDC target)
{
    RECT r;
    GetClientRect(h, &r);
    if (r.right <= 0 || r.bottom <= 0)
        return;
    Img im = {0};
    if (!img_create(&im, r.right, r.bottom))
        return;
    Surf s = surf_img(&im, 0, 0);
    AlertColors c;
    alert_colors(&c);

    d_fill(&s, (RECT){0, 0, r.right, g_pref_alert.sep_y}, c.card);
    d_fill(&s, (RECT){0, g_pref_alert.sep_y, r.right, g_pref_alert.sep_y + 1}, c.sep);
    d_fill(&s, (RECT){0, g_pref_alert.sep_y + 1, r.right, r.bottom}, c.footer);
    if (g_pref_alert.conflicts)
        ui_round_box(&s, g_pref_alert.list, (float)alert_dip(h, 6), 1.f, c.footer, c.sep);

    float rad = (float)alert_dip(h, 5);
    float scale = (float)(g_pref_alert.dpi ? g_pref_alert.dpi : 96) / 96.f;
    float ring_w = 1.5f * scale;
    if (ring_w < 1.5f)
        ring_w = 1.5f;
    for (int i = 0; i <= (int)g_pref_alert.ask; i++) {
        RECT b = g_pref_alert.button[i];
        bool primary = i == 0, lit = g_pref_alert.hot == i, pressed = lit && g_pref_alert.down == i;
        uint32_t face = primary ? (pressed ? c.pri_down : lit ? c.pri_hover : c.pri_bg)
                                : (pressed ? c.sec_down : lit ? c.sec_hover : c.sec_bg);
        uint32_t bdr = primary ? (pressed ? c.pri_bg : lit ? c.pri_bdr_hot : c.pri_bdr)
                               : (pressed ? c.sec_bdr : lit ? c.sec_bdr_hot : c.sec_bdr);
        ui_round_box(&s, b, rad, 1.f, face, bdr);
        if (g_pref_alert.keys && g_pref_alert.focus == i) {
            RECT fr = b;
            int pad_f = alert_dip(h, 2);
            InflateRect(&fr, pad_f, pad_f);
            ui_round_stroke(&s, fr, rad + (float)pad_f, ring_w, primary ? c.focus_ring : c.sec_focus_ring);
        }
    }
    if (g_pref_alert.border)
        d_frame(&s, r, 1, c.line);

    HGDIOBJ old_font = SelectObject(im.dc, g_pref_alert.fonts.body);
    SetBkMode(im.dc, TRANSPARENT);
    bool has_title = g_pref_alert.title && g_pref_alert.title[0];
    if (has_title) {
        RECT title = g_pref_alert.title_rc;
        SelectObject(im.dc, g_pref_alert.fonts.title);
        SetTextColor(im.dc, ui_cref(c.ink));
        DrawTextW(im.dc, g_pref_alert.title, -1, &title, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
    }
    SelectObject(im.dc, g_pref_alert.fonts.body);
    SetTextColor(im.dc, ui_cref((has_title && !g_pref_style.high) ? c.muted : c.ink));
    RECT body = g_pref_alert.body;
    DrawTextW(im.dc, g_pref_alert.text, -1, &body, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
    if (g_pref_alert.conflicts)
        alert_conflicts(h, im.dc, &c);
    for (int i = 0; i <= (int)g_pref_alert.ask; i++) {
        RECT b = g_pref_alert.button[i];
        bool primary = i == 0;
        SelectObject(im.dc, primary ? g_pref_alert.fonts.strong : g_pref_alert.fonts.body);
        SetTextColor(im.dc, ui_cref(primary ? c.on_pri : c.ink));
        DrawTextW(im.dc, alert_label(i), -1, &b, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }

    GdiFlush();
    BitBlt(target, 0, 0, r.right, r.bottom, im.dc, 0, 0, SRCCOPY);
    SelectObject(im.dc, old_font);
    img_destroy(&im);
}

static LRESULT CALLBACK alert_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_DPICHANGED:
        alert_layout(h, HIWORD(w), (const RECT *)l);
        return 0;
    case WM_DISPLAYCHANGE:
        alert_layout(h, 0, NULL);
        return 0;
    case WM_PAINT:
    case WM_PRINTCLIENT: {
        PAINTSTRUCT ps;
        HDC dc = m == WM_PAINT ? BeginPaint(h, &ps) : (HDC)w;
        alert_paint(h, dc);
        if (m == WM_PAINT)
            EndPaint(h, &ps);
        return 0;
    }
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT && (HWND)w == h) {
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(h, &p);
            SetCursor(LoadCursorW(NULL, alert_hit(MAKELPARAM(p.x, p.y)) >= 0 ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_SETTINGCHANGE:
        if (g_pref_alert.standalone && (!l || !lstrcmpW((const WCHAR *)l, L"ImmersiveColorSet"))) {
            pref_colors(g_pref_alert.theme);
            alert_apply_chrome(h);
            InvalidateRect(h, NULL, FALSE);
            return 0;
        }
        break;
    case WM_MOUSEMOVE: {
        int hot = alert_hit(l);
        if (hot != g_pref_alert.hot) {
            g_pref_alert.hot = hot;
            TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
            TrackMouseEvent(&t);
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        g_pref_alert.hot = -1;
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_LBUTTONDOWN: {
        bool had_keys = g_pref_alert.keys;
        g_pref_alert.down = alert_hit(l);
        g_pref_alert.keys = false;
        if (g_pref_alert.down >= 0) {
            g_pref_alert.focus = g_pref_alert.down;
            SetCapture(h);
            InvalidateRect(h, NULL, FALSE);
        } else {
            if (had_keys)
                InvalidateRect(h, NULL, FALSE);
            SendMessageW(h, WM_NCLBUTTONDOWN, HTCAPTION, 0);
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        int was = g_pref_alert.down;
        g_pref_alert.down = -1;
        if (GetCapture() == h)
            ReleaseCapture();
        if (was >= 0 && alert_hit(l) == was)
            g_pref_alert.result = was ? IDCANCEL : IDOK;
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    case WM_CAPTURECHANGED:
        g_pref_alert.down = -1;
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_KEYDOWN:
        if (w == VK_ESCAPE)
            g_pref_alert.result = g_pref_alert.ask ? IDCANCEL : IDOK;
        else if (w == VK_RETURN || w == VK_SPACE)
            g_pref_alert.result = g_pref_alert.focus ? IDCANCEL : IDOK;
        else if (w == VK_TAB || w == VK_LEFT || w == VK_RIGHT) {
            if (g_pref_alert.ask)
                g_pref_alert.focus ^= 1;
            g_pref_alert.keys = true;
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_CLOSE:
        g_pref_alert.result = g_pref_alert.ask ? IDCANCEL : IDOK;
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static HWND alert_create(HWND owner, RECT anchor, const WCHAR *caption, const WCHAR *text, bool ask, bool standalone)
{
    HINSTANCE inst = GetModuleHandleW(NULL);
    WNDCLASSW wc = {CS_DROPSHADOW, alert_proc, 0, 0, inst, NULL, LoadCursorW(NULL, IDC_ARROW), NULL, NULL,
                    PREF_ALERT_CLASS};
    RegisterClassW(&wc);
    memset(&g_pref_alert, 0, sizeof g_pref_alert);
    g_pref_alert.owner = owner;
    g_pref_alert.ask = ask;
    g_pref_alert.standalone = standalone;
    g_pref_alert.hot = g_pref_alert.down = -1;
    g_pref_alert.text = text;
    return CreateWindowExW(standalone ? WS_EX_APPWINDOW : 0, PREF_ALERT_CLASS, caption ? caption : T(SETTINGS_TITLE),
                           WS_POPUP, (anchor.left + anchor.right) / 2, (anchor.top + anchor.bottom) / 2, 1, 1, owner,
                           NULL, inst, NULL);
}

static int alert_run(HWND o, HWND owner)
{
    bool ask = g_pref_alert.ask;
    bool conflicts = g_pref_alert.conflicts != NULL;
    alert_layout(o, 0, NULL);
    alert_apply_chrome(o);
    HICON big_icon = NULL, small_icon = NULL;
    if (g_pref_alert.standalone) {
        HINSTANCE inst = GetModuleHandleW(NULL);
        UINT dpi = g_pref_alert.dpi ? g_pref_alert.dpi : GetDpiForWindow(o);
        if (!dpi)
            dpi = 96;
        big_icon = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON,
                                     GetSystemMetricsForDpi(SM_CXICON, dpi),
                                     GetSystemMetricsForDpi(SM_CYICON, dpi), 0);
        small_icon = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON,
                                       GetSystemMetricsForDpi(SM_CXSMICON, dpi),
                                       GetSystemMetricsForDpi(SM_CYSMICON, dpi), 0);
        if (big_icon)
            SendMessageW(o, WM_SETICON, ICON_BIG, (LPARAM)big_icon);
        if (small_icon)
            SendMessageW(o, WM_SETICON, ICON_SMALL, (LPARAM)small_icon);
    }
    if (owner)
        EnableWindow(owner, FALSE);
    ShowWindow(o, SW_SHOW);
    if (!owner)
        SetForegroundWindow(o);
    MessageBeep(g_pref_alert.beep ? g_pref_alert.beep : (ask && !conflicts ? MB_ICONQUESTION : MB_ICONWARNING));
    MSG msg;
    while (!g_pref_alert.result) {
        BOOL got = GetMessageW(&msg, NULL, 0, 0);
        if (got <= 0) {
            if (!got)
                PostQuitMessage((int)msg.wParam);
            g_pref_alert.result = IDCANCEL;
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (owner)
        EnableWindow(owner, TRUE);
    DestroyWindow(o);
    if (big_icon)
        DestroyIcon(big_icon);
    if (small_icon)
        DestroyIcon(small_icon);
    pref_popup_fonts_free(&g_pref_alert.fonts);
    return g_pref_alert.result;
}

int pref_alert(const WCHAR *text, bool ask)
{
    pref_hide_tip();
    RECT anchor;
    GetWindowRect(g_pref.dlg, &anchor);
    HWND window = alert_create(g_pref.dlg, anchor, NULL, text, ask, false);
    if (!window)
        return MessageBoxW(g_pref.dlg, text, T(SETTINGS_TITLE), ask ? MB_OKCANCEL | MB_ICONQUESTION : MB_OK | MB_ICONWARNING);
    return alert_run(window, g_pref.dlg);
}

static int alert_run_standalone(int theme, const WCHAR *caption, const WCHAR *title, const WCHAR *text,
                                const WCHAR *ok_label, const WCHAR *cancel_label, bool ask, UINT beep,
                                const WCHAR (*conflicts)[40])
{
    POINT cursor = {0};
    GetCursorPos(&cursor);
    MONITORINFO monitor = {sizeof monitor};
    if (!GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST), &monitor))
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &monitor.rcWork, 0);
    HWND window = alert_create(NULL, monitor.rcWork, caption, text, ask, true);
    if (!window)
        return 0;
    pref_colors(theme);
    g_pref_alert.theme = theme;
    g_pref_alert.title = title;
    g_pref_alert.ok_label = ok_label;
    g_pref_alert.cancel_label = cancel_label;
    g_pref_alert.beep = beep;
    g_pref_alert.conflicts = conflicts;
    int result = alert_run(window, NULL);
    g_pref_alert.conflicts = NULL;
    g_pref_alert.title = NULL;
    g_pref_alert.ok_label = NULL;
    g_pref_alert.cancel_label = NULL;
    g_pref_alert.standalone = false;
    memset(&g_pref_style, 0, sizeof g_pref_style);
    return result;
}

bool settings_hotkey_alert(int theme, const WCHAR keys[HK_COUNT][40])
{
    int result = alert_run_standalone(theme, T(HK_WARN_TITLE), T(HK_WARN_TITLE), T(HK_WARN_HINT),
                                      T(HK_WARN_EDIT), T(TR_CLOSE), true, MB_ICONWARNING, keys);
    if (!result) {
        Str message = {0};
        str_add(&message, T(HK_WARN_HINT));
        for (int id = 1; id < HK_COUNT; id++)
            if (keys[id][0])
                str_addf(&message, L"\n%s  %s", g_tr[kPrefGlobalLabels[id]], keys[id]);
        MessageBoxW(NULL, message.p, T(HK_WARN_TITLE), MB_OK | MB_ICONWARNING);
        str_free(&message);
        return false;
    }
    return result == IDOK;
}
