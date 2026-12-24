/* Hotkey field, folder/option pickers, and scrolling viewport for preferences. */
#include "settings/settings_internal.h"
#include "image/image.h"
#include <shlobj.h>
#include <shobjidl.h>
#include <windowsx.h>

/* ---- hotkey field ------------------------------------------------------------------
 * A flat field showing the key combination. Click (or Space) to record; while
 * recording it shows the modifiers being held and takes the next real key.
 * Esc cancels, Backspace clears. */

bool pref_is_modifier(UINT vk)
{
    return vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || vk == VK_LSHIFT || vk == VK_RSHIFT ||
           vk == VK_LCONTROL || vk == VK_RCONTROL || vk == VK_LMENU || vk == VK_RMENU || vk == VK_LWIN || vk == VK_RWIN;
}

bool pref_ok_without_modifier(UINT vk)
{
    return (vk >= VK_F1 && vk <= VK_F24) || vk == VK_SNAPSHOT || vk == VK_PAUSE || vk == VK_SCROLL ||
           vk == VK_INSERT || vk == VK_DELETE || vk == VK_HOME || vk == VK_END || vk == VK_PRIOR || vk == VK_NEXT ||
           (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9);
}

UINT pref_held_mods(void)
{
    UINT m = 0;
    if (GetKeyState(VK_CONTROL) < 0) m |= MOD_CONTROL;
    if (GetKeyState(VK_MENU) < 0) m |= MOD_ALT;
    if (GetKeyState(VK_SHIFT) < 0) m |= MOD_SHIFT;
    if (GetKeyState(VK_LWIN) < 0 || GetKeyState(VK_RWIN) < 0) m |= MOD_WIN; /* no one key code covers both, as VK_SHIFT does */
    return m;
}

static void hk_notify(HWND h, int code)
{
    SendMessageW(GetParent(h), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(h), code), (LPARAM)h);
}

void pref_hk_record(HWND h, HkField *f, bool on)
{
    if (f->rec == on)
        return;
    f->rec = on;
    InvalidateRect(h, NULL, FALSE);
    hk_notify(h, on ? HKN_BEGIN : HKN_DONE);
}

static void draw_key_field(HWND h, HDC dc)
{
    HkField *f = (HkField *)GetWindowLongPtrW(h, GWLP_USERDATA);
    RECT r;
    GetClientRect(h, &r);
    bool focus = GetFocus() == h;
    COLORREF bg = pref_ground(h);
    COLORREF face = (!g_pref_style.dark && !g_pref_style.high) ? g_pref_style.card
                    : (bg == g_pref_style.card ? g_pref_style.field : g_pref_style.card);
    SetDCBrushColor(dc, bg);
    FillRect(dc, &r, GetStockObject(DC_BRUSH));
    float rad = (float)pref_dip(h, 8), ring = focus || f->rec ? MAXI(2.f, pref_dip(h, 2)) : 1.f;
    pref_px_round(0.f, 0.f, (float)r.right, (float)r.bottom, rad,
                  focus || f->rec ? g_pref_style.accent : g_pref_style.high ? g_pref_style.ink : g_pref_style.line);
    pref_px_round(ring, ring, r.right - ring, r.bottom - ring, rad - ring, face);
    pref_ink_wave(h, dc, r, face);
    WCHAR t[64];
    COLORREF tc = g_pref_style.ink;
    if (f->rec) {
        UINT m = pref_held_mods();
        t[0] = 0;
        if (m) { /* in the order hotkey_format writes them */
            if (m & MOD_WIN) lstrcatW(t, L"Win+");
            if (m & MOD_CONTROL) lstrcatW(t, L"Ctrl+");
            if (m & MOD_ALT) lstrcatW(t, L"Alt+");
            if (m & MOD_SHIFT) lstrcatW(t, L"Shift+");
        } else {
            lstrcpynW(t, T(HKF_PRESS), COUNTOF(t));
        }
        tc = g_pref_style.high ? g_pref_style.ink : g_pref_style.accent;
    } else if (f->vk) {
        hotkey_format(f->mod, f->vk, t);
    } else {
        lstrcpynW(t, T(UNSET), COUNTOF(t));
        tc = g_pref_style.muted;
    }
    int hk = GetDlgCtrlID(h) - IDC_HK_FIELD1 + 1;
    if (!f->rec && hk > 0 && hk < HK_COUNT && f->vk && g_pref.state[hk] == 0) {
        lstrcatW(t, L"  !");
        tc = g_pref_style.high ? g_pref_style.ink : g_pref_style.danger;
    }
    HGDIOBJ of = SelectObject(dc, f->font ? (HGDIOBJ)f->font : GetStockObject(DEFAULT_GUI_FONT));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, tc);
    DrawTextW(dc, t, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, of);
}

LRESULT CALLBACK pref_hk_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    HkField *f = (HkField *)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (m == WM_NCCREATE) {
        f = mem_alloc(sizeof *f);
        if (!f)
            return FALSE;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)f);
    }
    if (!f)
        return DefWindowProcW(h, m, wp, lp);
    switch (m) {
    case WM_NCDESTROY:
        SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        mem_free(f);
        return 0;
    case WM_SETFONT:
        f->font = (HFONT)wp;
        return 0;
    case WM_GETFONT:
        return (LRESULT)f->font;
    case WM_GETDLGCODE: /* while recording, every key (Tab, Esc, Enter...) is ours */
        return f->rec ? DLGC_WANTALLKEYS : DLGC_WANTCHARS;
    case WM_LBUTTONDOWN:
        SetFocus(h);
        pref_hk_record(h, f, true);
        return 0;
    case WM_SETFOCUS:
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_KILLFOCUS:
        pref_hk_record(h, f, false); /* clicking elsewhere cancels */
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
        UINT vk = (UINT)wp, mods = pref_held_mods();
        if (!f->rec) {
            if (vk == VK_SPACE || vk == VK_RETURN) {
                pref_hk_record(h, f, true);
                return 0;
            }
            break;
        }
        if (pref_is_modifier(vk)) {
            InvalidateRect(h, NULL, FALSE);
            return 0;
        }
        if (!mods && vk == VK_ESCAPE) {
            pref_hk_record(h, f, false);
            return 0;
        }
        if (!mods && vk == VK_BACK) {
            f->mod = f->vk = 0;
            pref_hk_record(h, f, false);
            return 0;
        }
        WCHAR name[40];
        hotkey_format(0, vk, name); /* empty for a key the settings file has no name for */
        if ((!mods && !pref_ok_without_modifier(vk)) || !name[0]) { /* a lone letter would hijack typing */
            MessageBeep(MB_OK);
            return 0;
        }
        f->mod = mods;
        f->vk = vk;
        pref_hk_record(h, f, false);
        return 0;
    }
    case WM_KEYUP:
    case WM_SYSKEYUP:
        if (!f->rec)
            break;
        if (wp == VK_SNAPSHOT) { /* Print Screen only ever arrives as key-up */
            f->mod = pref_held_mods();
            f->vk = VK_SNAPSHOT;
            pref_hk_record(h, f, false);
        } else {
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_CHAR:
    case WM_SYSCHAR:
    case WM_DEADCHAR:
    case WM_SYSDEADCHAR:
        if (f->rec || m == WM_CHAR)
            return 0;
        break;
    case HKM_SETKEY:
        f->mod = (UINT)wp;
        f->vk = (UINT)lp;
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(h, &ps);
            pref_paint_control(h, dc, draw_key_field);
            EndPaint(h, &ps);
        }
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

void pref_resolve_save_dirs(bool make_save, bool make_rec, WCHAR *dir, WCHAR *rec)
{
    lstrcpynW(dir, g_pref.cfg.save_dir, MAX_PATH);
    lstrcpynW(rec, g_pref.cfg.save_dir, MAX_PATH);
    if (!dir[0]) { /* the default folders: shown, made when something is saved or opened */
        if (!config_default_dir(false, make_save, dir) || !config_default_dir(true, make_rec, rec))
            if (!g_pref.folder || FAILED(g_pref.folder(NULL, CSIDL_DESKTOPDIRECTORY, NULL, 0, dir)))
                dir[0] = 0;
        if (!rec[0])
            lstrcpyW(rec, dir);
    }
}

void pref_show_save_dir(void)
{
    WCHAR dir[MAX_PATH], rec[MAX_PATH];
    pref_resolve_save_dirs(false, false, dir, rec);
    lstrcpynW(g_pref.shared_path, rec, COUNTOF(g_pref.shared_path));
    int n = lstrlenW(dir);
    g_pref.history_path[0] = 0;
    if (n && n + 1 + COUNTOF(HISTORY_DIR) <= MAX_PATH)
        wsprintfW(g_pref.history_path, dir[n - 1] == L'\\' ? L"%s%s" : L"%s\\%s", dir, HISTORY_DIR);
    if (g_pref.page[PG_CAPTURE]) {
        SetDlgItemTextW(g_pref.page[PG_CAPTURE], IDC_SAVE_DIR, dir);
        SetDlgItemTextW(g_pref.page[PG_CAPTURE], PREF_HISTORY_DIR, g_pref.history_path);
    }
    if (g_pref.page[PG_RECORD]) {
        SetDlgItemTextW(g_pref.page[PG_RECORD], IDC_SAVE_LABEL, rec);
        if (g_pref.custom && !g_pref.cfg.rec_dir[0])
            SetDlgItemTextW(g_pref.page[PG_RECORD], IDC_REC_DIR, rec);
    }
}

/* Past captures are only deleted when the answer is yes. */
void pref_history_ask_clear(void)
{
    int n = ov_history_count(g_pref.cfg.save_dir);
    WCHAR ask[192];
    wsprintfW(ask, T(C_HISTORY_ASK), n);
    if (n && pref_alert(ask, true) == IDOK)
        ov_history_clear(g_pref.cfg.save_dir);
}

/* the recording location: its own folder, or a note that it follows the one above */
void pref_show_rec_dir(void)
{
    HWND p = g_pref.page[PG_RECORD];
    if (!p)
        return;
    CheckRadioButton(p, PREF_FOLLOW, PREF_CUSTOM, g_pref.custom ? PREF_CUSTOM : PREF_FOLLOW);
    SetDlgItemTextW(p, IDC_SAVE_LABEL, g_pref.shared_path);
    SetDlgItemTextW(p, IDC_REC_DIR, g_pref.cfg.rec_dir[0] ? g_pref.cfg.rec_dir : g_pref.shared_path);
    ShowWindow(GetDlgItem(p, IDC_SAVE_LABEL), g_pref.custom ? SW_HIDE : SW_SHOW);
    ShowWindow(GetDlgItem(p, IDC_REC_DIR), g_pref.custom ? SW_SHOW : SW_HIDE);
    if (g_pref_style.well_error == GetDlgItem(p, IDC_REC_DIR))
        g_pref_style.well_error = NULL;
    g_pref.page_width[PG_RECORD] = 0;
    pref_layout_pages();
    InvalidateRect(p, NULL, TRUE);
}

void pref_location_expected_text(bool record, WCHAR *out, int cap)
{
    if (record) {
        lstrcpynW(out, g_pref.cfg.rec_dir[0] ? g_pref.cfg.rec_dir : g_pref.shared_path, cap);
        return;
    }
    WCHAR dir[MAX_PATH], rec[MAX_PATH];
    pref_resolve_save_dirs(false, false, dir, rec);
    lstrcpynW(out, dir, cap);
}

void pref_normalize_location_input(WCHAR *path)
{
    WCHAR *p = path;
    while (*p == L' ' || *p == L'\t')
        p++;
    int n = lstrlenW(p);
    while (n > 0 && (p[n - 1] == L' ' || p[n - 1] == L'\t'))
        p[--n] = 0;
    if (n >= 2 && p[0] == L'"' && p[n - 1] == L'"') {
        p[n - 1] = 0;
        p++;
        n -= 2;
        while (*p == L' ' || *p == L'\t') {
            p++;
            n--;
        }
        while (n > 0 && (p[n - 1] == L' ' || p[n - 1] == L'\t'))
            p[--n] = 0;
    }
    while (n > 3 && (p[n - 1] == L'\\' || p[n - 1] == L'/'))
        p[--n] = 0;
    if (p != path)
        memmove(path, p, (size_t)(n + 1) * sizeof(WCHAR));
}

bool pref_commit_location_dir(HWND page, HWND edit, bool revert_on_fail, bool show_error)
{
    if (!page || !edit)
        return false;
    bool record = GetDlgCtrlID(edit) == IDC_REC_DIR;
    WCHAR path[MAX_PATH], expected[MAX_PATH];
    GetDlgItemTextW(page, record ? IDC_REC_DIR : IDC_SAVE_DIR, path, COUNTOF(path));
    pref_normalize_location_input(path);
    pref_location_expected_text(record, expected, COUNTOF(expected));
    if (!lstrcmpW(path, expected)) {
        if (g_pref_style.well_error == edit) {
            g_pref_style.well_error = NULL;
            pref_invalidate_well(edit);
        }
        SetWindowTextW(edit, expected);
        return true;
    }
    DWORD attr = *path ? GetFileAttributesW(path) : 0;
    if (*path && (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY) ||
                  !((path[0] == L'\\' && path[1] == L'\\') ||
                    (path[1] == L':' && (path[2] == L'\\' || path[2] == L'/'))))) {
        if (revert_on_fail) {
            g_pref_style.well_error = NULL;
            SetWindowTextW(edit, expected);
        } else {
            g_pref_style.well_error = edit;
        }
        pref_invalidate_well(edit);
        if (show_error)
            pref_show_tip(edit, T(P_PATH_INVALID), true);
        return false;
    }
    g_pref_style.well_error = NULL;
    lstrcpynW(record ? g_pref.cfg.rec_dir : g_pref.cfg.save_dir, path, MAX_PATH);
    if (record)
        g_pref.custom = *path != 0;
    pref_apply();
    pref_show_save_dir();
    pref_show_rec_dir();
    pref_invalidate_well(edit);
    return true;
}

void pref_open_in_explorer(HWND anchor, const WCHAR *path, bool select_file)
{
    if (!path || !*path)
        return;
    DWORD attr = GetFileAttributesW(path);
    if (attr == INVALID_FILE_ATTRIBUTES || (!select_file && !(attr & FILE_ATTRIBUTE_DIRECTORY))) {
        pref_show_tip(anchor, T(P_PATH_INVALID), true);
        return;
    }
    WCHAR explorer[MAX_PATH + 16], arg[MAX_PATH + 16];
    UINT n = GetSystemWindowsDirectoryW(explorer, MAX_PATH);
    if (!g_pref.shell_exec || !n || n >= MAX_PATH)
        return;
    lstrcatW(explorer, L"\\explorer.exe");
    wsprintfW(arg, select_file ? L"/select,\"%s\"" : L"\"%s\"", path);
    g_pref.shell_exec(g_pref.dlg, NULL, explorer, arg, NULL, SW_SHOWNORMAL);
}

const int kPrefRecFrameRates[3] = {15, 30, 60};
const int kPrefGifFrameRates[2] = {10, 15};
const int kPrefShelfMaxPresets[4] = {12, 24, 36, 48};
const int kPrefCaptureDelayPresets[7] = {1, 2, 3, 5, 10, 15, 30};

void pref_show_capture_delay(void)
{
    HWND p = g_pref.page[PG_CAPTURE];
    if (!p)
        return;
    int idx = 2; /* 3s default */
    int best_diff = 1000;
    for (int i = 0; i < COUNTOF(kPrefCaptureDelayPresets); i++) {
        int d = kPrefCaptureDelayPresets[i] - g_pref.cfg.capture_delay;
        if (d < 0)
            d = -d;
        if (d < best_diff) {
            best_diff = d;
            idx = i;
        }
    }
    SendDlgItemMessageW(p, PREF_CAPTURE_DELAY, CB_SETCURSEL, (WPARAM)idx, 0);
}

void pref_show_shelf_options(void)
{
    HWND page = g_pref.page[PG_PIN];
    if (!page)
        return;
    CheckDlgButton(page, IDC_SHELF_ENABLED, g_pref.cfg.shelf_enabled ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(page, IDC_SHELF_AUTO, g_pref.cfg.shelf_auto_capture ? BST_CHECKED : BST_UNCHECKED);
    int sel = 1;
    for (int i = 0; i < COUNTOF(kPrefShelfMaxPresets); i++)
        if (g_pref.cfg.shelf_max_items == kPrefShelfMaxPresets[i])
            sel = i;
    SendDlgItemMessageW(page, PREF_SHELF_MAX, CB_SETCURSEL, sel, 0);
    EnableWindow(GetDlgItem(page, IDC_SHELF_AUTO), g_pref.cfg.shelf_enabled);
    EnableWindow(GetDlgItem(page, PREF_SHELF_MAX), g_pref.cfg.shelf_enabled);
}

void pref_show_record_options(void)
{
    HWND page = g_pref.page[PG_RECORD];
    if (!page)
        return;
    int mp4_sel = 1;
    for (int i = 0; i < COUNTOF(kPrefRecFrameRates); i++)
        if (g_pref.cfg.rec_fps == kPrefRecFrameRates[i])
            mp4_sel = i;
    SendDlgItemMessageW(page, PREF_FPS, CB_SETCURSEL, mp4_sel, 0);
    int gif_sel = 1;
    for (int i = 0; i < COUNTOF(kPrefGifFrameRates); i++)
        if (g_pref.cfg.rec_gif_fps == kPrefGifFrameRates[i])
            gif_sel = i;
    SendDlgItemMessageW(page, PREF_GIF_FPS, CB_SETCURSEL, gif_sel, 0);
    SendDlgItemMessageW(page, PREF_AUDIO, CB_SETCURSEL, g_pref.cfg.rec_audio, 0);
    CheckDlgButton(page, PREF_COUNTDOWN, g_pref.cfg.rec_countdown != 0);
    CheckDlgButton(page, PREF_CURSOR, g_pref.cfg.rec_cursor);
    CheckDlgButton(page, PREF_CLICK_FX, g_pref.cfg.rec_click_fx);
}

/* the file names to choose from, each shown as the name it gives right now (without a program's name in front: the
 * longest would not fit the list) */
void pref_show_names(void)
{
    SYSTEMTIME now;
    GetLocalTime(&now);
    SendDlgItemMessageW(g_pref.page[PG_CAPTURE], IDC_NAME, CB_RESETCONTENT, 0, 0);
    for (int i = 0; i < NAME_COUNT; i++) {
        WCHAR t[NAME_CAP];
        name_format(i, &now, NULL, t);
        SendDlgItemMessageW(g_pref.page[PG_CAPTURE], IDC_NAME, CB_ADDSTRING, 0, (LPARAM)t);
    }
    SendDlgItemMessageW(g_pref.page[PG_CAPTURE], IDC_NAME, CB_SETCURSEL, (WPARAM)g_pref.cfg.name, 0);
}

/* Windows' picker of a folder, or of a program; false when nothing was picked */
typedef HRESULT(WINAPI *PFN_SHCreateItemFromParsingName)(PCWSTR, IBindCtx *, REFIID, void **);
bool pref_pick_path(HWND owner, WCHAR *out, int cap, bool program, const WCHAR *initial_dir, const WCHAR *title)
{
    IFileOpenDialog *d = NULL;
    IShellItem *item = NULL;
    WCHAR *path = NULL;
    bool ok = false;
    if (FAILED(com_create(&CLSID_FileOpenDialog, &IID_IFileOpenDialog, (void **)&d)))
        return false;
    DWORD opt = 0;
    IFileOpenDialog_GetOptions(d, &opt);
    if (program) {
        COMDLG_FILTERSPEC f = {T(APPS_FILTER), L"*.exe"};
        IFileOpenDialog_SetFileTypes(d, 1, &f);
    } else {
        opt |= FOS_PICKFOLDERS;
    }
    IFileOpenDialog_SetOptions(d, opt | FOS_FORCEFILESYSTEM);
    if (title && *title)
        IFileOpenDialog_SetTitle(d, title);
    if (!program && initial_dir && *initial_dir) {
        DWORD attr = GetFileAttributesW(initial_dir);
        if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) {
            HMODULE sh = GetModuleHandleW(L"shell32.dll");
            if (!sh)
                sh = LoadLibraryW(L"shell32.dll");
            PFN_SHCreateItemFromParsingName parse =
                sh ? (PFN_SHCreateItemFromParsingName)(void *)GetProcAddress(sh, "SHCreateItemFromParsingName") : NULL;
            IShellItem *init = NULL;
            if (parse && SUCCEEDED(parse(initial_dir, NULL, &IID_IShellItem, (void **)&init)) && init) {
                IFileOpenDialog_SetFolder(d, init);
                IShellItem_Release(init);
            }
        }
    }
    if (SUCCEEDED(IFileOpenDialog_Show(d, owner)) && SUCCEEDED(IFileOpenDialog_GetResult(d, &item))) {
        if (SUCCEEDED(IShellItem_GetDisplayName(item, SIGDN_FILESYSPATH, &path))) {
            ok = lstrlenW(path) < cap;
            if (ok)
                lstrcpyW(out, path);
            /* ole32 is here: com_create loaded it */
            void(WINAPI * release)(void *) = (void(WINAPI *)(void *))(void *)GetProcAddress(GetModuleHandleW(L"ole32.dll"), "CoTaskMemFree");
            if (release)
                release(path);
        }
        IShellItem_Release(item);
    }
    IFileOpenDialog_Release(d);
    return ok;
}

void pref_show_hotkeys(void)
{
    for (int id = 1; id < HK_COUNT; id++)
        SendDlgItemMessageW(g_pref.page[PG_HOTKEYS], IDC_HK_FIELD1 + id - 1, HKM_SETKEY, g_pref.cfg.mod[id], g_pref.cfg.vk[id]);
}

/* ---- scrolling viewport and child scroll helpers ----------------------------------- */

void pref_move_page(void)
{
    HWND page = g_pref.page[g_pref.active_page];
    RECT r;
    GetWindowRect(page, &r);
    MapWindowPoints(NULL, g_pref.viewport, (POINT *)&r, 2);
    if (r.left == -g_pref.scroll[SB_HORZ] && r.top == -g_pref.scroll[SB_VERT] && r.right - r.left == g_pref.page_size.cx &&
        r.bottom - r.top == g_pref.page_size.cy)
        return;
    SetWindowPos(page, NULL, -g_pref.scroll[SB_HORZ], -g_pref.scroll[SB_VERT], g_pref.page_size.cx, g_pref.page_size.cy,
                 SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOCOPYBITS);
}

bool pref_scroll_info(int axis, SCROLLINFO *info)
{
    *info = (SCROLLINFO){sizeof *info, SIF_ALL};
    return axis == SB_VERT && g_pref.scroll_bar && g_pref.active_page >= 0 && GetScrollInfo(g_pref.scroll_bar, SB_CTL, info) &&
           info->nPage > 0 && info->nMax + 1 > (int)info->nPage;
}

void pref_scroll_to(int axis, const SCROLLINFO *info, int position)
{
    int at = CLAMPI(position, 0, info->nMax + 1 - (int)info->nPage);
    if (at != g_pref.scroll[axis]) {
        pref_hide_tip();
        g_pref.scroll[axis] = at;
        SetScrollPos(g_pref.scroll_bar, SB_CTL, at, FALSE);
        InvalidateRect(g_pref.scroll_bar, NULL, FALSE);
        pref_move_page();
    }
}

static int scroll_line(int axis)
{
    RECT step = {0, 0, 13, 8};
    MapDialogRect(g_pref.page[g_pref.active_page], &step);
    return MAXI(1, axis == SB_HORZ ? step.right : step.bottom);
}

bool pref_scroll_request(int axis, UINT command)
{
    SCROLLINFO info;
    if (!pref_scroll_info(axis, &info))
        return false;
    int at = info.nPos;
    switch (command) {
    case SB_LINEUP: at -= scroll_line(axis); break;
    case SB_LINEDOWN: at += scroll_line(axis); break;
    case SB_PAGEUP: at -= (int)info.nPage; break;
    case SB_PAGEDOWN: at += (int)info.nPage; break;
    case SB_TOP: at = 0; break;
    case SB_BOTTOM: at = info.nMax; break;
    case SB_THUMBTRACK:
    case SB_THUMBPOSITION: at = info.nTrackPos; break;
    default: return false;
    }
    pref_scroll_to(axis, &info, at);
    return true;
}

bool pref_scroll_wheel(UINT message, WPARAM wp)
{
    bool horizontal = message == WM_MOUSEHWHEEL || (GET_KEYSTATE_WPARAM(wp) & MK_SHIFT);
    int axis = horizontal ? SB_HORZ : SB_VERT;
    SCROLLINFO info;
    if (!pref_scroll_info(axis, &info))
        return false;
    UINT lines = 3;
    SystemParametersInfoW(horizontal ? SPI_GETWHEELSCROLLCHARS : SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
    int delta = GET_WHEEL_DELTA_WPARAM(wp);
    g_pref.wheel[axis] += message == WM_MOUSEHWHEEL ? delta : -delta;
    int steps = g_pref.wheel[axis] / WHEEL_DELTA;
    g_pref.wheel[axis] %= WHEEL_DELTA;
    int step = lines >= info.nPage ? (int)info.nPage : (int)lines * scroll_line(axis);
    pref_scroll_to(axis, &info, info.nPos + steps * step);
    return true;
}

void pref_reveal_control(HWND control)
{
    if (!g_pref.viewport || g_pref.active_page < 0 || !IsChild(g_pref.page[g_pref.active_page], control))
        return;
    RECT bounds, view;
    if (!GetWindowRect(control, &bounds) || !GetClientRect(g_pref.viewport, &view))
        return;
    MapWindowPoints(NULL, g_pref.viewport, (POINT *)&bounds, 2);
    const LONG first[] = {bounds.left, bounds.top}, last[] = {bounds.right, bounds.bottom}, size[] = {view.right, view.bottom};
    for (int axis = SB_HORZ; axis <= SB_VERT; axis++) {
        SCROLLINFO info;
        if (pref_scroll_info(axis, &info)) {
            int delta = first[axis] < 0 || last[axis] - first[axis] > size[axis] ? first[axis]
                                                                              : MAXI(0, last[axis] - size[axis]);
            pref_scroll_to(axis, &info, info.nPos + delta);
        }
    }
}

LRESULT CALLBACK pref_viewport_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_VSCROLL || m == WM_HSCROLL) {
        pref_scroll_request(m == WM_VSCROLL ? SB_VERT : SB_HORZ, LOWORD(wp));
        return 0;
    }
    if ((m == WM_MOUSEWHEEL || m == WM_MOUSEHWHEEL) && pref_scroll_wheel(m, wp))
        return 0;
    if (m == WM_ERASEBKGND) {
        RECT r;
        GetClientRect(h, &r);
        FillRect((HDC)wp, &r, g_pref_style.paper_brush);
        return 1;
    }
    return DefWindowProcW(h, m, wp, lp);
}

LRESULT CALLBACK pref_scrollbar_style(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data)
{
    if (!g_pref_style.high && (m == WM_PAINT || m == WM_PRINTCLIENT || (m == WM_PRINT && (l & PRF_CLIENT)))) {
        PAINTSTRUCT ps;
        HDC dc = m == WM_PAINT ? BeginPaint(h, &ps) : (HDC)w;
        RECT r;
        GetClientRect(h, &r);
        FillRect(dc, &r, g_pref_style.paper_brush);
        SCROLLINFO info;
        SCROLLBARINFO thumb = {sizeof thumb};
        if (pref_scroll_info(SB_VERT, &info) && GetScrollBarInfo(h, OBJID_CLIENT, &thumb) &&
            thumb.xyThumbBottom > thumb.xyThumbTop) {
            int width = MAXI(2, pref_dip(h, 4));
            RECT track = {(r.right - width) / 2, thumb.xyThumbTop, (r.right + width) / 2, thumb.xyThumbBottom};
            pref_shape(dc, track, width, pref_tone(g_pref_style.paper, g_pref_style.ink, 70));
        }
        if (m == WM_PAINT)
            EndPaint(h, &ps);
        return 0;
    }
    return g_pref.subclass_default(h, m, w, l);
}

LRESULT CALLBACK pref_scroll_control(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data)
{
    /* WM_TIMER is delivered after pending paints. A long list of native
     * children can otherwise consume an entire animation before the next tick. */
    if ((m == WM_PAINT || m == WM_NCPAINT) && g_pref_style.wave && g_pref_style.wave != h && !g_pref_style.painting) {
        double t = now_ms();
        if (t - g_pref_style.last_ink >= 16 && t - g_pref_style.ripple.began < RIPPLE_MS && IsWindowVisible(g_pref_style.wave)) {
            g_pref_style.last_ink = t;
            RedrawWindow(g_pref_style.wave, NULL, NULL, RDW_INVALIDATE | RDW_UPDATENOW | RDW_NOERASE);
        }
    }
    /* These children have no frame or scrollbar. Letting DefWindowProc paint
     * an empty non-client area on every shortcut row stalls the next frame. */
    if (m == WM_NCPAINT && data)
        return 0;
    if ((m == WM_KEYDOWN || m == WM_GETDLGCODE) && wp == VK_RETURN) {
        int cid = GetDlgCtrlID(h);
        int submit = cid == PREF_APPS_EDIT ? PREF_APPS_APPLY
                     : cid == PREF_RATE    ? PREF_RATE_APPLY
                                           : 0;
        if (submit) {
            if (m == WM_GETDLGCODE)
                return g_pref.subclass_default(h, m, wp, lp) | DLGC_WANTMESSAGE;
            SendDlgItemMessageW(GetParent(h), submit, BM_CLICK, 0, 0);
            return 0;
        }
    }
    if (m == WM_KEYDOWN && wp == 'A' && GetKeyState(VK_CONTROL) < 0) {
        WCHAR cls[16];
        if (GetClassNameW(h, cls, COUNTOF(cls)) && arg_eq(cls, L"Edit")) {
            SendMessageW(h, EM_SETSEL, 0, -1);
            return 0;
        }
    }
    if (m == WM_SETFOCUS) {
        int cid = GetDlgCtrlID(h);
        if (cid != PREF_TOOL_LIST && cid != PREF_ACTION_LIST && cid != PREF_TOOL_TABS && cid != PREF_TOOL_PREVIEW &&
            cid != PREF_TR_LIST)
            pref_reveal_control(h);
    }
    if ((m == WM_MOUSEWHEEL || m == WM_MOUSEHWHEEL) && !SendMessageW(h, CB_GETDROPPEDSTATE, 0, 0) &&
        GetDlgCtrlID(h) != TR_OPTIONS && pref_scroll_wheel(m, wp))
        return 0;
    if (m == WM_KEYDOWN && (wp == VK_PRIOR || wp == VK_NEXT) &&
        !(SendMessageW(h, WM_GETDLGCODE, wp, 0) & (DLGC_WANTALLKEYS | DLGC_WANTARROWS | DLGC_WANTCHARS)) &&
        pref_scroll_request(SB_VERT, wp == VK_PRIOR ? SB_PAGEUP : SB_PAGEDOWN))
        return 0;
    return g_pref.subclass_default(h, m, wp, lp);
}
