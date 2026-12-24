/* Secondary dialogs, hover/timed tips, and themed modal alerts for preferences. */
#include "settings/settings_internal.h"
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

/* ---- an alert in the same look: the message beside the program's icon, then OK, and Cancel
 * when it asks. Modal to the preferences; returns IDOK or IDCANCEL. ---- */
PrefAlertState g_pref_alert;

static int alert_dip(HWND h, int value)
{
    return pref_dip_for(g_pref_alert.dpi ? g_pref_alert.dpi : GetDpiForWindow(h), value);
}

static const WCHAR *alert_label(int index)
{
    if (g_pref_alert.conflicts)
        return index ? T(TR_CLOSE) : T(HK_WARN_EDIT);
    return index ? T(TR_CANCEL) : T(OK_BTN);
}

static void alert_layout(HWND o, UINT dpi, const RECT *suggested)
{
    if (!dpi)
        dpi = GetDpiForWindow(o);
    if (!dpi)
        dpi = 96;
    if (g_pref_alert.dpi != dpi) {
        g_pref_alert.dpi = dpi;
        pref_popup_fonts(&g_pref_alert.fonts, dpi);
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
    int pad = alert_dip(o, 24), side = alert_dip(o, 40), gap = alert_dip(o, 16);
    int bh = alert_dip(o, 32), bgap = alert_dip(o, 10);
    int work_w = MAXI(1, work.right - work.left), work_h = MAXI(1, work.bottom - work.top);
    int width = MINI(alert_dip(o, conflicts ? 444 : 420), MAXI(alert_dip(o, 260), work_w - alert_dip(o, 32)));
    HDC dc = GetDC(o);
    HGDIOBJ old = SelectObject(dc, g_pref_alert.fonts.strong);
    int button[2] = {0, 0}, need = 2 * pad + (ask ? bgap : 0);
    for (int i = 0; i <= (int)ask; i++) {
        RECT t = {0};
        DrawTextW(dc, alert_label(i), -1, &t, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
        button[i] = MAXI(alert_dip(o, 88), t.right + alert_dip(o, 32));
        need += button[i];
    }
    if (need > width)
        width = MINI(need, work_w);
    RECT body = {0, 0, MAXI(1, width - 2 * pad - side - gap), 0};
    SelectObject(dc, g_pref_alert.fonts.body);
    DrawTextW(dc, g_pref_alert.text, -1, &body, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(dc, old);
    ReleaseDC(o, dc);

    int heading = conflicts ? alert_dip(o, 28) : 0;
    int text_h = MAXI(body.bottom, alert_dip(o, 18)), block = MAXI(side, heading + text_h);
    int height = pad + block + alert_dip(o, 24) + bh + pad;
    g_pref_alert.icon = (RECT){pad, pad, pad + side, pad + side};
    int body_top = pad + (conflicts ? heading : (block - text_h) / 2);
    g_pref_alert.body = (RECT){pad + side + gap, body_top, width - pad, body_top + text_h};
    if (conflicts) {
        int count = 0;
        for (int id = 1; id < HK_COUNT; id++)
            count += !!g_pref_alert.conflicts[id][0];
        if (count > 0) {
            int available = work_h - height - 2 * gap;
            int row = CLAMPI(available / count, alert_dip(o, 20), alert_dip(o, 40));
            int start = pad + block + gap;
            g_pref_alert.row_height = row;
            g_pref_alert.list = (RECT){pad, start, width - pad, start + row * count};
            height += gap + row * count;
        }
    }
    int top = height - pad - bh, right = width - pad;
    for (int i = 0; i <= (int)ask; i++) {
        g_pref_alert.button[i] = (RECT){right - button[i], top, right, top + bh};
        right -= button[i] + bgap;
    }
    int x = CLAMPI((anchor.left + anchor.right - width) / 2, work.left, MAXI(work.left, work.right - width));
    int y = CLAMPI((anchor.top + anchor.bottom - height) / 2, work.top, MAXI(work.top, work.bottom - height));
    SetWindowPos(o, NULL, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    InvalidateRect(o, NULL, FALSE);
}

static void alert_conflicts(HWND window, HDC dc)
{
    RECT list = g_pref_alert.list;
    int inset = alert_dip(window, 12), row_height = g_pref_alert.row_height;
    pref_px_round(list.left, list.top, list.right, list.bottom, alert_dip(window, 8), g_pref_style.field);
    for (int id = 1; id < HK_COUNT; id++) {
        const WCHAR *key = g_pref_alert.conflicts[id];
        if (!*key)
            continue;
        RECT row = {list.left + inset, list.top, list.right - inset, list.top + row_height};
        SelectObject(dc, g_pref_alert.fonts.strong);
        SIZE size = {0};
        GetTextExtentPoint32W(dc, key, lstrlenW(key), &size);
        SetTextColor(dc, g_pref_style.ink);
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
    BITMAPINFO bi = {.bmiHeader = {sizeof(BITMAPINFOHEADER), r.right, -r.bottom, 1, 32, BI_RGB}};
    DWORD *bits = NULL;
    HDC dc = CreateCompatibleDC(target);
    HBITMAP bmp = dc ? CreateDIBSection(target, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0) : NULL;
    if (!bmp) {
        if (dc)
            DeleteDC(dc);
        return;
    }
    HGDIOBJ old_bmp = SelectObject(dc, bmp), old_font = SelectObject(dc, g_pref_alert.fonts.body);
    Pix saved = g_pref_style.pix;
    g_pref_style.pix = (Pix){bits, r.right, r.bottom, 0, 0};
    COLORREF bg = g_pref_style.card;
    SetDCBrushColor(dc, bg);
    FillRect(dc, &r, GetStockObject(DC_BRUSH));
    int side = g_pref_alert.icon.right - g_pref_alert.icon.left;
    HICON icon = (HICON)LoadImageW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, side, side, 0);
    if (icon) {
        DrawIconEx(dc, g_pref_alert.icon.left, g_pref_alert.icon.top, icon, side, side, 0, NULL, DI_NORMAL);
        DestroyIcon(icon);
    }
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, g_pref_style.ink);
    RECT body = g_pref_alert.body;
    if (g_pref_alert.conflicts) {
        RECT title = {body.left, g_pref_alert.icon.top, body.right, body.top};
        SelectObject(dc, g_pref_alert.fonts.title);
        DrawTextW(dc, T(HK_WARN_TITLE), -1, &title, DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, g_pref_alert.fonts.body);
        SetTextColor(dc, g_pref_style.high ? g_pref_style.ink : g_pref_style.muted);
    }
    DrawTextW(dc, g_pref_alert.text, -1, &body, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
    if (g_pref_alert.conflicts)
        alert_conflicts(h, dc);
    for (int i = 0; i <= (int)g_pref_alert.ask; i++) {
        RECT b = g_pref_alert.button[i];
        bool primary = i == 0, lit = g_pref_alert.hot == i, pressed = lit && g_pref_alert.down == i;
        COLORREF face = primary ? g_pref_style.accent : g_pref_style.field;
        if (pressed)
            face = pref_tone(face, g_pref_style.ink, primary ? 60 : 30);
        else if (lit)
            face = primary ? pref_tone(face, RGB(255, 255, 255), 30) : pref_tone(face, g_pref_style.ink, 14);
        float rad = (float)alert_dip(h, 7);
        pref_px_round((float)b.left, (float)b.top, (float)b.right, (float)b.bottom, rad, face);
        if (g_pref_style.high && !primary)
            pref_px_shape((float)b.left, (float)b.top, (float)b.right, (float)b.bottom, rad, 1.f, g_pref_style.ink);
        if (g_pref_alert.keys && g_pref_alert.focus == i) {
            float g = (float)alert_dip(h, 3);
            pref_px_shape(b.left - g, b.top - g, b.right + g, b.bottom + g, rad + g, MAXI(1.5f, alert_dip(h, 15) / 10.f),
                          g_pref_style.high ? g_pref_style.ink : pref_tone(bg, g_pref_style.accent, 150));
        }
        SelectObject(dc, primary ? g_pref_alert.fonts.strong : g_pref_alert.fonts.body);
        SetTextColor(dc, primary ? g_pref_style.on_accent : g_pref_style.ink);
        DrawTextW(dc, alert_label(i), -1, &b, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    GdiFlush();
    BitBlt(target, 0, 0, r.right, r.bottom, dc, 0, 0, SRCCOPY);
    g_pref_style.pix = saved;
    SelectObject(dc, old_font);
    SelectObject(dc, old_bmp);
    DeleteObject(bmp);
    DeleteDC(dc);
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
    case WM_LBUTTONDOWN:
        g_pref_alert.down = alert_hit(l);
        g_pref_alert.keys = false;
        if (g_pref_alert.down >= 0) {
            g_pref_alert.focus = g_pref_alert.down;
            SetCapture(h);
        }
        InvalidateRect(h, NULL, FALSE);
        return 0;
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

static HWND alert_create(HWND owner, RECT anchor, const WCHAR *text, bool ask)
{
    HINSTANCE inst = GetModuleHandleW(NULL);
    WNDCLASSW wc = {CS_DROPSHADOW, alert_proc, 0, 0, inst, NULL, LoadCursorW(NULL, IDC_ARROW), NULL, NULL,
                    PREF_ALERT_CLASS};
    RegisterClassW(&wc);
    memset(&g_pref_alert, 0, sizeof g_pref_alert);
    g_pref_alert.owner = owner;
    g_pref_alert.ask = ask;
    g_pref_alert.hot = g_pref_alert.down = -1;
    g_pref_alert.text = text;
    return CreateWindowExW(0, PREF_ALERT_CLASS, T(SETTINGS_TITLE), WS_POPUP, (anchor.left + anchor.right) / 2,
                           (anchor.top + anchor.bottom) / 2, 1, 1, owner, NULL, inst, NULL);
}

static int alert_run(HWND o, HWND owner)
{
    bool ask = g_pref_alert.ask;
    bool conflicts = g_pref_alert.conflicts != NULL;
    alert_layout(o, 0, NULL);
    DWORD round = 2; /* DWMWCP_ROUND */
    DwmSetWindowAttribute(o, 33, &round, sizeof round);
    BOOL dark = g_pref_style.dark;
    DwmSetWindowAttribute(o, 20, &dark, sizeof dark);
    if (owner)
        EnableWindow(owner, FALSE);
    ShowWindow(o, SW_SHOW);
    MessageBeep(ask && !conflicts ? MB_ICONQUESTION : MB_ICONWARNING);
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
    pref_popup_fonts_free(&g_pref_alert.fonts);
    return g_pref_alert.result;
}

int pref_alert(const WCHAR *text, bool ask)
{
    pref_hide_tip();
    RECT anchor;
    GetWindowRect(g_pref.dlg, &anchor);
    HWND window = alert_create(g_pref.dlg, anchor, text, ask);
    if (!window)
        return MessageBoxW(g_pref.dlg, text, T(SETTINGS_TITLE), ask ? MB_OKCANCEL | MB_ICONQUESTION : MB_OK | MB_ICONWARNING);
    return alert_run(window, g_pref.dlg);
}

bool settings_hotkey_alert(int theme, const WCHAR keys[HK_COUNT][40])
{
    POINT cursor = {0};
    GetCursorPos(&cursor);
    MONITORINFO monitor = {sizeof monitor};
    if (!GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST), &monitor))
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &monitor.rcWork, 0);
    HWND window = alert_create(NULL, monitor.rcWork, T(HK_WARN_HINT), true);
    if (!window) {
        Str message = {0};
        str_add(&message, T(HK_WARN_HINT));
        for (int id = 1; id < HK_COUNT; id++)
            if (keys[id][0])
                str_addf(&message, L"\n%s  %s", g_tr[kPrefGlobalLabels[id]], keys[id]);
        MessageBoxW(NULL, message.p, T(HK_WARN_TITLE), MB_OK | MB_ICONWARNING);
        str_free(&message);
        return false;
    }
    pref_colors(theme);
    g_pref_alert.conflicts = keys;
    int result = alert_run(window, NULL);
    g_pref_alert.conflicts = NULL;
    memset(&g_pref_style, 0, sizeof g_pref_style);
    return result == IDOK;
}
