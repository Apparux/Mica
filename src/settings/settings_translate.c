/* Preferences translation services list, form editing, and async connection tester. */
#include "settings/settings_layout_internal.h"
#include <windowsx.h>

void pref_tr_apply_theme_edits(void)
{
    typedef HRESULT(WINAPI *PFN_SetWindowTheme)(HWND, LPCWSTR, LPCWSTR);
    HWND p = g_pref.page[PG_TRANSLATE];
    HWND ed = p ? GetDlgItem(p, TR_OPTIONS) : NULL;
    if (!ed)
        return;
    HMODULE ux = GetModuleHandleW(L"uxtheme.dll");
    PFN_SetWindowTheme set_theme = ux ? (PFN_SetWindowTheme)(void *)GetProcAddress(ux, "SetWindowTheme") : NULL;
    if (set_theme)
        set_theme(ed, g_pref_style.dark && !g_pref_style.high ? L"DarkMode_Explorer" : L"Explorer", NULL);
}

void pref_tr_test_cancel_now(void)
{
    if (g_pref.tr_test_cancel) {
        SetEvent(g_pref.tr_test_cancel);
        CloseHandle(g_pref.tr_test_cancel);
        g_pref.tr_test_cancel = NULL;
    }
    g_pref.tr_testing = false;
    g_pref.tr_test_gen++;
}

static void tr_make_subtitle(const TrService *s, WCHAR *out, int cap)
{
    if (s->type == TR_GOOGLE)
        lstrcpynW(out, T(TR_GOOGLE_SUB), cap);
    else if (s->type == TR_OFFLINE)
        lstrcpynW(out, T(TR_OFFLINE_SUB), cap);
    else if (s->type == TR_CHAT) {
        if (s->model[0]) {
            lstrcpynW(out, L"Chat Completions \x00B7 ", cap);
            int n = lstrlenW(out);
            if (n < cap - 1)
                lstrcpynW(out + n, s->model, cap - n);
        } else {
            lstrcpynW(out, L"Chat Completions", cap);
        }
    } else {
        lstrcpynW(out, tr_provider_name(s->type), cap);
    }
}

static void tr_update_endpoint_preview(const TrService *s)
{
    g_pref.tr_endpoint_preview[0] = 0;
    if (s->type != TR_CHAT || !s->url[0])
        return;
    Str url = {0};
    tr_endpoint(s, &url);
    if (url.p && url.n) {
        const WCHAR *fmt = T(TR_ENDPOINT_PREFIX);
        const WCHAR *pct = fmt ? wcsstr(fmt, L"%s") : NULL;
        if (pct) {
            int pre = (int)(pct - fmt);
            int n = MINI(pre, COUNTOF(g_pref.tr_endpoint_preview) - 1);
            memcpy(g_pref.tr_endpoint_preview, fmt, (size_t)n * sizeof(WCHAR));
            g_pref.tr_endpoint_preview[n] = 0;
            int rem = COUNTOF(g_pref.tr_endpoint_preview) - 1 - n;
            if (rem > 0)
                lstrcpynW(g_pref.tr_endpoint_preview + n, url.p, rem + 1);
            int cur = lstrlenW(g_pref.tr_endpoint_preview);
            int post_rem = COUNTOF(g_pref.tr_endpoint_preview) - 1 - cur;
            if (post_rem > 0)
                lstrcpynW(g_pref.tr_endpoint_preview + cur, pct + 2, post_rem + 1);
        } else {
            lstrcpynW(g_pref.tr_endpoint_preview, url.p, COUNTOF(g_pref.tr_endpoint_preview));
        }
    }
    str_free(&url);
}

static void tr_reload_list(int prefer_id, bool keep_draft)
{
    tr_preferences(&g_pref.tr_default_id, g_pref.tr_source, g_pref.tr_target, false);
    g_pref.tr_list_count = 0;
    g_pref.tr_list_sel = 0;
    TrService *tmp = mem_alloc(sizeof *tmp);
    if (tmp) {
        const int builtins[] = {0, TR_INDEX_ID, TR_YOUDAO_ID, TR_BAIDU_ID, TR_MICROSOFT_ID, TR_OFFLINE_ID};
        for (int b = 0; b < COUNTOF(builtins); b++) {
            if (tr_load(builtins[b], tmp) && g_pref.tr_list_count < COUNTOF(g_pref.tr_items)) {
                TrListItem *it = &g_pref.tr_items[g_pref.tr_list_count++];
                it->id = tmp->id;
                it->type = tmp->type;
                lstrcpynW(it->name, tmp->name, COUNTOF(it->name));
                tr_make_subtitle(tmp, it->subtitle, COUNTOF(it->subtitle));
            }
        }
        for (int k = 1; k <= TR_SERVICES; k++) {
            if (tr_load(k, tmp) && g_pref.tr_list_count < COUNTOF(g_pref.tr_items)) {
                TrListItem *it = &g_pref.tr_items[g_pref.tr_list_count++];
                it->id = tmp->id;
                it->type = tmp->type;
                lstrcpynW(it->name, tmp->name, COUNTOF(it->name));
                tr_make_subtitle(tmp, it->subtitle, COUNTOF(it->subtitle));
            }
        }
        mem_free(tmp);
    }
    if (keep_draft && g_pref.tr_is_draft && g_pref.tr_list_count < COUNTOF(g_pref.tr_items)) {
        TrListItem *it = &g_pref.tr_items[g_pref.tr_list_count];
        it->id = -1;
        it->type = g_pref.tr_cur.type;
        lstrcpynW(it->name,
                  g_pref.tr_cur.name[0] ? g_pref.tr_cur.name : tr_provider_name(g_pref.tr_cur.type),
                  COUNTOF(it->name));
        tr_make_subtitle(&g_pref.tr_cur, it->subtitle, COUNTOF(it->subtitle));
        g_pref.tr_list_sel = g_pref.tr_list_count++;
    } else {
        int found = -1;
        for (int i = 0; i < g_pref.tr_list_count; i++)
            if (g_pref.tr_items[i].id == prefer_id) {
                found = i;
                break;
            }
        g_pref.tr_list_sel = found >= 0 ? found : 0;
        if (g_pref.tr_list_count > 0)
            tr_load(g_pref.tr_items[g_pref.tr_list_sel].id, &g_pref.tr_cur);
        else
            tr_defaults(&g_pref.tr_cur, TR_GOOGLE);
        g_pref.tr_is_draft = false;
        g_pref.tr_clear_key = false;
    }
    tr_update_endpoint_preview(&g_pref.tr_cur);
    HWND page = g_pref.page[PG_TRANSLATE];
    if (page) {
        HWND list = GetDlgItem(page, PREF_TR_LIST);
        if (list)
            InvalidateRect(list, NULL, FALSE);
    }
}

void pref_tr_init_state(void)
{
    g_pref.tr_list_hover = -1;
    g_pref.tr_list_hover_part = 0;
    g_pref.tr_is_draft = false;
    g_pref.tr_clear_key = false;
    tr_preferences(&g_pref.tr_default_id, g_pref.tr_source, g_pref.tr_target, false);
    tr_reload_list(g_pref.tr_default_id, false);
    g_pref.tr_adv_open = (g_pref.tr_cur.type == TR_HTTP);
    lstrcpynW(g_pref.tr_status, (g_pref.tr_cur.type == TR_CHAT || g_pref.tr_cur.type == TR_HTTP) ? T(TR_TEST_HINT) : L"",
              COUNTOF(g_pref.tr_status));
}

static void tr_refresh_layout(HWND page)
{
    if (!page)
        return;
    SetDlgItemTextW(page, PREF_TR_STATUS, g_pref.tr_status);
    g_pref.page_width[PG_TRANSLATE] = 0;
    pref_layout_pages();
    InvalidateRect(page, NULL, TRUE);
}

static void tr_set_status(HWND page, const WCHAR *msg)
{
    lstrcpynW(g_pref.tr_status, msg ? msg : L"", COUNTOF(g_pref.tr_status));
    if (page)
        SetDlgItemTextW(page, PREF_TR_STATUS, g_pref.tr_status);
}

void pref_tr_test_feedback(HWND page, const WCHAR *msg)
{
    tr_set_status(page, msg);
    if (!page)
        return;
    SetDlgItemTextW(page, TR_TEST, g_pref.tr_testing ? T(TR_CANCEL) : T(TR_TEST_LABEL));

    /* Normally only these two captions change. Reflow only if a wrapped
     * result needs more room than the status control already has. */
    RECT rc;
    if (GetClientRect(GetDlgItem(page, PREF_TR_STATUS), &rc)) {
        Flow flow = {.page = page};
        if (pref_flow_measured(&flow, g_pref.tr_status, rc.right, g_pref_style.body) + 1 > rc.bottom)
            tr_refresh_layout(page);
    }
}

static void tr_attach_tip_once(HWND page, int id, const WCHAR *text)
{
    HWND c = GetDlgItem(page, id);
    if (c && !GetPropW(c, L"Mica.tip.bound")) {
        SetPropW(c, L"Mica.tip.bound", (HANDLE)1);
        pref_add_tip(page, id, text);
    }
}

void pref_tr_fill_form(HWND page)
{
    if (!page)
        return;
    g_pref.tr_loading = true;
    HWND auth_cb = GetDlgItem(page, TR_AUTH);
    if (auth_cb && SendMessageW(auth_cb, CB_GETCOUNT, 0, 0) == 0) {
        const WCHAR *auth[] = {T(TR_NO_AUTH), L"Bearer", L"Header API Key"};
        for (int i = 0; i < 3; i++)
            SendMessageW(auth_cb, CB_ADDSTRING, 0, (LPARAM)auth[i]);
    }
    HWND src = GetDlgItem(page, PREF_TR_SRC), dst = GetDlgItem(page, PREF_TR_DST);
    if (src && dst && SendMessageW(src, CB_GETCOUNT, 0, 0) == 0) {
        for (int k = 0; k < TR_CODES; k++) {
            const WCHAR *name = tr_code_name(k);
            SendMessageW(src, CB_ADDSTRING, 0, (LPARAM)name);
            if (k)
                SendMessageW(dst, CB_ADDSTRING, 0, (LPARAM)name);
        }
        SendMessageW(src, CB_SETCURSEL, 0, 0);
        SendMessageW(dst, CB_SETCURSEL, 0, 0);
        for (int k = 0; k < TR_CODES; k++) {
            if (arg_eq(tr_codes[k], g_pref.tr_source))
                SendMessageW(src, CB_SETCURSEL, k, 0);
            if (k && arg_eq(tr_codes[k], g_pref.tr_target))
                SendMessageW(dst, CB_SETCURSEL, k - 1, 0);
        }
    }
    if (g_pref.tr_cur.type != TR_GOOGLE && g_pref.tr_cur.type != TR_OFFLINE) {
        SetDlgItemTextW(page, TR_NAME, g_pref.tr_cur.name);
        SetDlgItemTextW(page, TR_URL, g_pref.tr_cur.url);
        SetDlgItemTextW(page, TR_MODEL, g_pref.tr_cur.type >= TR_AZURE ? g_pref.tr_cur.account : g_pref.tr_cur.model);
        SetDlgItemTextW(page, TR_HEADER, g_pref.tr_cur.header);
        SetDlgItemTextW(page, TR_KEY, L"");
        WCHAR num[16];
        wsprintfW(num, L"%d", g_pref.tr_cur.timeout);
        SetDlgItemTextW(page, TR_TIMEOUT, num);
        SetDlgItemTextW(page, TR_OPTIONS, g_pref.tr_cur.options);
        if (auth_cb)
            SendMessageW(auth_cb, CB_SETCURSEL, g_pref.tr_cur.auth, 0);
        SetDlgItemTextW(page, PREF_TR_ENDPOINT, g_pref.tr_endpoint_preview);
        pref_tr_apply_theme_edits();
    }
    HWND def_btn = GetDlgItem(page, TR_DEFAULT);
    if (def_btn)
        EnableWindow(def_btn, !g_pref.tr_is_draft && g_pref.tr_cur.id >= 0 && g_pref.tr_cur.id != g_pref.tr_default_id);
    SetDlgItemTextW(page, PREF_TR_STATUS, g_pref.tr_status);
    tr_attach_tip_once(page, PREF_TR_URL_RO, g_pref.tr_cur.url);
    tr_attach_tip_once(page, PREF_TR_ENDPOINT, g_pref.tr_endpoint_preview);
    g_pref.tr_loading = false;
}

static WCHAR *tr_alloc_ctrl_text(HWND h)
{
    int n = GetWindowTextLengthW(h);
    WCHAR *buf = mem_alloc(((size_t)n + 1) * sizeof(WCHAR));
    if (buf)
        GetWindowTextW(h, buf, n + 1);
    return buf;
}

bool pref_tr_read_form(HWND page, TrService *s)
{
    *s = g_pref.tr_cur;
    if (s->type == TR_GOOGLE || s->type == TR_OFFLINE || s->id == TR_INDEX_ID)
        return true;
    if (GetDlgItem(page, TR_NAME))
        GetDlgItemTextW(page, TR_NAME, s->name, COUNTOF(s->name));
    if (s->type < TR_AZURE && GetDlgItem(page, TR_URL))
        GetDlgItemTextW(page, TR_URL, s->url, COUNTOF(s->url));
    if (s->type >= TR_AZURE)
        GetDlgItemTextW(page, TR_MODEL, s->account, COUNTOF(s->account));
    else if (GetDlgItem(page, TR_MODEL))
        GetDlgItemTextW(page, TR_MODEL, s->model, COUNTOF(s->model));
    if (GetDlgItem(page, TR_HEADER))
        GetDlgItemTextW(page, TR_HEADER, s->header, COUNTOF(s->header));
    if (s->type < TR_AZURE && GetDlgItem(page, TR_OPTIONS))
        GetDlgItemTextW(page, TR_OPTIONS, s->options, COUNTOF(s->options));
    HWND auth_cb = GetDlgItem(page, TR_AUTH);
    if (auth_cb && s->type < TR_AZURE) {
        int a = (int)SendMessageW(auth_cb, CB_GETCURSEL, 0, 0);
        if (a >= 0)
            s->auth = a;
    }
    BOOL valid = TRUE;
    if (GetDlgItem(page, TR_TIMEOUT))
        s->timeout = (int)GetDlgItemInt(page, TR_TIMEOUT, &valid, FALSE);
    if (s->type >= TR_AZURE && s->type <= TR_BAIDU) {
        const WCHAR *field = valid ? tr_official_invalid_field(s) : T(TR_TIMEOUT);
        if (field) {
            Str message = {0};
            str_addf(&message, T(TR_CHECK_FIELD), field);
            pref_tr_test_feedback(page, message.p ? message.p : field);
            str_free(&message);
            return false;
        }
    } else if (!valid || !tr_validate(s)) {
        pref_tr_test_feedback(page, T(TR_CONFIG_ERROR));
        return false;
    }
    HWND key_ed = GetDlgItem(page, TR_KEY);
    if ((s->auth != TR_AUTH_NONE || s->type >= TR_AZURE) && key_ed) {
        WCHAR *key = tr_alloc_ctrl_text(key_ed);
        if (!key)
            return false;
        bool ok = true;
        if (*key)
            ok = tr_set_secret(s, key);
        else if (g_pref.tr_clear_key)
            ok = tr_set_secret(s, L"");
        SecureZeroMemory(key, (size_t)(lstrlenW(key) + 1) * sizeof(WCHAR));
        mem_free(key);
        if (!ok) {
            pref_tr_test_feedback(page, T(TR_KEY_ERROR));
            return false;
        }
    }
    return true;
}

typedef struct {
    HWND target;
    unsigned gen;
    HANDLE cancel;
    TrService service;
    TrResult result;
} TrTestJob;

static DWORD WINAPI tr_test_worker(void *arg)
{
    TrTestJob *j = arg;
    pref_tr_run(&j->service, L"Hello, world!", L"en", L"zh-CN", j->cancel, &j->result);
    if (!IsWindow(j->target) || !PostMessageW(j->target, WM_APP_TR_TEST_DONE, 0, (LPARAM)j)) {
        str_free(&j->result.text);
        CloseHandle(j->cancel);
        mem_free(j);
    }
    return 0;
}

static void tr_test_start(HWND page)
{
    if (g_pref.tr_testing) {
        pref_tr_test_cancel_now();
        pref_tr_test_feedback(page, T(TR_CANCELLED));
        return;
    }
    TrTestJob *j = mem_alloc(sizeof *j);
    if (!j)
        return;
    if (!pref_tr_read_form(page, &j->service)) {
        mem_free(j);
        return;
    }
    j->cancel = CreateEventW(NULL, TRUE, FALSE, NULL);
    HANDLE dup = NULL;
    if (!j->cancel || !DuplicateHandle(GetCurrentProcess(), j->cancel, GetCurrentProcess(), &dup, 0, FALSE,
                                       DUPLICATE_SAME_ACCESS)) {
        if (j->cancel)
            CloseHandle(j->cancel);
        mem_free(j);
        return;
    }
    j->target = g_pref.dlg;
    j->gen = ++g_pref.tr_test_gen;
    HANDLE t = CreateThread(NULL, 0, tr_test_worker, j, 0, NULL);
    if (!t) {
        CloseHandle(dup);
        CloseHandle(j->cancel);
        mem_free(j);
        pref_tr_test_feedback(page, T(TR_NETWORK));
        return;
    }
    CloseHandle(t);
    g_pref.tr_test_cancel = dup;
    g_pref.tr_testing = true;
    pref_tr_test_feedback(page, T(TR_WORKING));
}

void pref_tr_test_done(void *job_ptr)
{
    TrTestJob *j = job_ptr;
    if (j->gen == g_pref.tr_test_gen) {
        if (g_pref.tr_test_cancel) {
            CloseHandle(g_pref.tr_test_cancel);
            g_pref.tr_test_cancel = NULL;
        }
        g_pref.tr_testing = false;
        Str status = {0};
        if (j->result.code == TR_OK || j->result.code == TR_LAYOUT) {
            str_add(&status, j->result.code == TR_LAYOUT ? T(TR_PIC_LAYOUT) : T(TR_SUCCESS));
            str_add(&status, L" \x00B7 ");
            str_add_ms(&status, j->result.ms);
            str_add(&status, L" ms");
            if (j->result.text.p && j->result.text.n) {
                str_add(&status, L"\r\n");
                str_addn(&status, j->result.text.p, MINI(120, j->result.text.n));
            }
        } else {
            str_add(&status, tr_error(j->result.code));
            if (j->result.status)
                str_addf(&status, L" (HTTP %u)", j->result.status);
            else if (j->result.error)
                str_addf(&status, L" (%u)", j->result.error);
        }
        HWND page = g_pref.page[PG_TRANSLATE];
        pref_tr_test_feedback(page, status.p ? status.p : L"");
        str_free(&status);
    }
    str_free(&j->result.text);
    CloseHandle(j->cancel);
    mem_free(j);
}

void pref_tr_make_default(HWND page, int id)
{
    if (id < 0)
        return;
    WCHAR src[32], dst[32];
    int chosen = 0;
    tr_preferences(&chosen, src, dst, false);
    chosen = id;
    if (tr_preferences(&chosen, src, dst, true)) {
        g_pref.tr_default_id = id;
        tr_set_status(page, T(P_SAVED));
    } else {
        tr_set_status(page, T(SETTINGS_SAVE_FAILED));
    }
    if (page) {
        HWND list = GetDlgItem(page, PREF_TR_LIST);
        if (list)
            InvalidateRect(list, NULL, FALSE);
        HWND def_btn = GetDlgItem(page, TR_DEFAULT);
        if (def_btn)
            EnableWindow(def_btn, !g_pref.tr_is_draft && g_pref.tr_cur.id >= 0 && g_pref.tr_cur.id != g_pref.tr_default_id);
        tr_refresh_layout(page);
    }
}

void pref_tr_select_row(HWND page, int row)
{
    if (row < 0 || row >= g_pref.tr_list_count || row == g_pref.tr_list_sel)
        return;
    int id = g_pref.tr_items[row].id;
    if (id < 0)
        return;
    pref_tr_test_cancel_now();
    g_pref.tr_is_draft = false;
    g_pref.tr_clear_key = false;
    tr_reload_list(id, false);
    g_pref.tr_adv_open = (g_pref.tr_cur.type == TR_HTTP);
    tr_set_status(page, (g_pref.tr_cur.type == TR_CHAT || g_pref.tr_cur.type == TR_HTTP) ? T(TR_TEST_HINT) : L"");
    tr_refresh_layout(page);
    pref_tr_fill_form(page);
}

bool pref_tr_handle_command(HWND page, int id, int code, HWND ctl)
{
    if (g_pref.tr_loading)
        return true;
    if (code == EN_CHANGE && (id == TR_NAME || id == TR_URL || id == TR_MODEL || id == TR_HEADER ||
                              id == TR_KEY || id == TR_TIMEOUT || id == TR_OPTIONS)) {
        if (g_pref.tr_testing) {
            pref_tr_test_cancel_now();
            pref_tr_test_feedback(page, T(TR_TEST_HINT));
        }
        if (id == TR_NAME) {
            GetDlgItemTextW(page, TR_NAME, g_pref.tr_cur.name, COUNTOF(g_pref.tr_cur.name));
            if (g_pref.tr_list_sel >= 0 && g_pref.tr_list_sel < g_pref.tr_list_count) {
                lstrcpynW(g_pref.tr_items[g_pref.tr_list_sel].name,
                          g_pref.tr_cur.name[0] ? g_pref.tr_cur.name
                                                : tr_provider_name(g_pref.tr_cur.type),
                          COUNTOF(g_pref.tr_items[g_pref.tr_list_sel].name));
                InvalidateRect(GetDlgItem(page, PREF_TR_LIST), NULL, FALSE);
            }
        } else if (id == TR_URL) {
            bool had_ep = g_pref.tr_endpoint_preview[0] != 0;
            GetDlgItemTextW(page, TR_URL, g_pref.tr_cur.url, COUNTOF(g_pref.tr_cur.url));
            tr_update_endpoint_preview(&g_pref.tr_cur);
            bool has_ep = g_pref.tr_endpoint_preview[0] != 0;
            if (had_ep != has_ep) {
                tr_refresh_layout(page);
                tr_attach_tip_once(page, PREF_TR_ENDPOINT, g_pref.tr_endpoint_preview);
            } else {
                SetDlgItemTextW(page, PREF_TR_ENDPOINT, g_pref.tr_endpoint_preview);
            }
        } else if (id == TR_MODEL) {
            if (g_pref.tr_cur.type >= TR_AZURE)
                GetDlgItemTextW(page, TR_MODEL, g_pref.tr_cur.account, COUNTOF(g_pref.tr_cur.account));
            else
                GetDlgItemTextW(page, TR_MODEL, g_pref.tr_cur.model, COUNTOF(g_pref.tr_cur.model));
            if (g_pref.tr_list_sel >= 0 && g_pref.tr_list_sel < g_pref.tr_list_count) {
                tr_make_subtitle(&g_pref.tr_cur, g_pref.tr_items[g_pref.tr_list_sel].subtitle,
                                 COUNTOF(g_pref.tr_items[g_pref.tr_list_sel].subtitle));
                InvalidateRect(GetDlgItem(page, PREF_TR_LIST), NULL, FALSE);
            }
        } else if (id == TR_HEADER) {
            GetDlgItemTextW(page, TR_HEADER, g_pref.tr_cur.header, COUNTOF(g_pref.tr_cur.header));
        } else if (id == TR_TIMEOUT) {
            BOOL ok = FALSE;
            int v = (int)GetDlgItemInt(page, TR_TIMEOUT, &ok, FALSE);
            if (ok)
                g_pref.tr_cur.timeout = v;
        } else if (id == TR_OPTIONS) {
            GetDlgItemTextW(page, TR_OPTIONS, g_pref.tr_cur.options, COUNTOF(g_pref.tr_cur.options));
            if (g_pref.tr_cur.type == TR_CHAT) {
                tr_update_endpoint_preview(&g_pref.tr_cur);
                SetDlgItemTextW(page, PREF_TR_ENDPOINT, g_pref.tr_endpoint_preview);
            }
        }
        return true;
    }
    if (code == CBN_SELCHANGE && id == TR_AUTH) {
        int auth = (int)SendMessageW(ctl, CB_GETCURSEL, 0, 0);
        if (auth >= 0 && auth != g_pref.tr_cur.auth) {
            pref_tr_test_cancel_now();
            g_pref.tr_cur.auth = auth;
            bool had_hdr = GetDlgItem(page, TR_HEADER) != NULL;
            bool had_key = GetDlgItem(page, TR_KEY) != NULL;
            tr_refresh_layout(page);
            g_pref.tr_loading = true;
            if (!had_hdr && GetDlgItem(page, TR_HEADER))
                SetDlgItemTextW(page, TR_HEADER, g_pref.tr_cur.header);
            if (!had_key && GetDlgItem(page, TR_KEY))
                SetDlgItemTextW(page, TR_KEY, L"");
            g_pref.tr_loading = false;
        }
        return true;
    }
    if (code == CBN_SELCHANGE && (id == PREF_TR_SRC || id == PREF_TR_DST)) {
        int src = (int)SendDlgItemMessageW(page, PREF_TR_SRC, CB_GETCURSEL, 0, 0);
        int dst = (int)SendDlgItemMessageW(page, PREF_TR_DST, CB_GETCURSEL, 0, 0) + 1;
        if (src >= 0 && src < TR_CODES && dst >= 1 && dst < TR_CODES) {
            int chosen = 0;
            WCHAR old_s[32], old_d[32];
            tr_preferences(&chosen, old_s, old_d, false);
            lstrcpynW(g_pref.tr_source, tr_codes[src], COUNTOF(g_pref.tr_source));
            lstrcpynW(g_pref.tr_target, tr_codes[dst], COUNTOF(g_pref.tr_target));
            if (!tr_preferences(&chosen, g_pref.tr_source, g_pref.tr_target, true)) {
                tr_set_status(page, T(SETTINGS_SAVE_FAILED));
                tr_refresh_layout(page);
            }
        }
        return true;
    }
    if (code != BN_CLICKED)
        return false;
    switch (id) {
    case PREF_TR_ADD_CHAT:
    case PREF_TR_ADD_HTTP: {
        int type = TR_CHAT;
        if (id == PREF_TR_ADD_HTTP) {
            HMENU menu = CreatePopupMenu();
            if (!menu)
                return true;
            const int types[] = {TR_HTTP, TR_AZURE, TR_YOUDAO, TR_BAIDU};
            for (int i = 0; i < COUNTOF(types); ++i)
                AppendMenuW(menu, MF_STRING, types[i], tr_provider_name(types[i]));
            RECT rc;
            GetWindowRect(GetDlgItem(page, id), &rc);
            type = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, rc.left, rc.bottom, 0, page, NULL);
            DestroyMenu(menu);
            if (!type)
                return true;
        }
        pref_tr_test_cancel_now();
        tr_defaults(&g_pref.tr_cur, type);
        g_pref.tr_is_draft = true;
        g_pref.tr_clear_key = false;
        g_pref.tr_adv_open = (g_pref.tr_cur.type == TR_HTTP);
        tr_update_endpoint_preview(&g_pref.tr_cur);
        tr_set_status(page, T(TR_TEST_HINT));
        tr_reload_list(-1, true);
        tr_refresh_layout(page);
        pref_tr_fill_form(page);
        SetFocus(GetDlgItem(page, TR_NAME));
        return true;
    }
    case TR_DUPLICATE: {
        TrService *dup = mem_alloc(sizeof *dup);
        if (!dup)
            return true;
        if (pref_tr_read_form(page, dup)) {
            pref_tr_test_cancel_now();
            g_pref.tr_cur = *dup;
            g_pref.tr_cur.id = -1;
            g_pref.tr_cur.secret[0] = 0;
            g_pref.tr_is_draft = true;
            g_pref.tr_clear_key = false;
            g_pref.tr_adv_open = (g_pref.tr_cur.type == TR_HTTP);
            tr_update_endpoint_preview(&g_pref.tr_cur);
            tr_set_status(page, T(TR_TEST_HINT));
            tr_reload_list(-1, true);
            tr_refresh_layout(page);
            pref_tr_fill_form(page);
            SetFocus(GetDlgItem(page, TR_NAME));
        }
        mem_free(dup);
        return true;
    }
    case TR_SAVE: {
        TrService *s = mem_alloc(sizeof *s);
        if (!s)
            return true;
        if (pref_tr_read_form(page, s)) {
            if (tr_save(s)) {
                pref_tr_test_cancel_now();
                g_pref.tr_cur = *s;
                g_pref.tr_is_draft = false;
                g_pref.tr_clear_key = false;
                tr_update_endpoint_preview(&g_pref.tr_cur);
                tr_set_status(page, T(P_SAVED));
                tr_reload_list(s->id, false);
                tr_refresh_layout(page);
                pref_tr_fill_form(page);
            } else {
                tr_set_status(page, T(SETTINGS_SAVE_FAILED));
                tr_refresh_layout(page);
            }
        }
        mem_free(s);
        return true;
    }
    case TR_DELETE:
        if (!g_pref.tr_is_draft && g_pref.tr_cur.id > 0 && g_pref.tr_cur.id <= TR_SERVICES) {
            if (pref_alert(T(TR_DELETE_CONFIRM), true) != IDOK)
                return true;
            if (tr_delete(g_pref.tr_cur.id)) {
                pref_tr_test_cancel_now();
                g_pref.tr_is_draft = false;
                g_pref.tr_clear_key = false;
                tr_reload_list(0, false);
                g_pref.tr_adv_open = (g_pref.tr_cur.type == TR_HTTP);
                tr_set_status(page, (g_pref.tr_cur.type == TR_CHAT || g_pref.tr_cur.type == TR_HTTP)
                                        ? T(TR_TEST_HINT)
                                        : L"");
                tr_refresh_layout(page);
                pref_tr_fill_form(page);
            } else {
                tr_set_status(page, T(SETTINGS_SAVE_FAILED));
                tr_refresh_layout(page);
            }
        }
        return true;
    case TR_DEFAULT:
        if (!g_pref.tr_is_draft && g_pref.tr_cur.id >= 0)
            pref_tr_make_default(page, g_pref.tr_cur.id);
        return true;
    case TR_TEST:
        tr_test_start(page);
        return true;
    case TR_CLEAR_KEY:
        g_pref.tr_clear_key = !g_pref.tr_clear_key;
        tr_refresh_layout(page);
        return true;
    case PREF_TR_ADV_TOGGLE: {
        g_pref.tr_adv_open = !g_pref.tr_adv_open;
        bool had_opt = GetDlgItem(page, TR_OPTIONS) != NULL;
        bool had_mdl = GetDlgItem(page, TR_MODEL) != NULL;
        tr_refresh_layout(page);
        g_pref.tr_loading = true;
        if (!had_opt && GetDlgItem(page, TR_OPTIONS)) {
            SetDlgItemTextW(page, TR_OPTIONS, g_pref.tr_cur.options);
            pref_tr_apply_theme_edits();
        }
        if (!had_mdl && GetDlgItem(page, TR_MODEL))
            SetDlgItemTextW(page, TR_MODEL, g_pref.tr_cur.type >= TR_AZURE ? g_pref.tr_cur.account : g_pref.tr_cur.model);
        g_pref.tr_loading = false;
        return true;
    }
    case PREF_TR_KEYS:
        pref_select_page(PG_HOTKEYS);
        SetFocus(GetDlgItem(g_pref.page[PG_HOTKEYS], IDC_HK_FIELD1 + HK_TRANSLATE - 1));
        return true;
    }
    return false;
}

static int trlist_row_height(HWND h) { return MAXI(1, pref_dip(h, 50)); }

static RECT trlist_def_rect(HWND h, RECT row)
{
    int w = pref_dip(h, 64), bh = pref_dip(h, 24);
    HDC dc = GetDC(h);
    if (dc) {
        HGDIOBJ old = SelectObject(dc, g_pref_style.small_sel ? g_pref_style.small_sel : g_pref_style.body);
        SIZE sz = {0};
        const WCHAR *t = T(TR_DEFAULT);
        if (t && GetTextExtentPoint32W(dc, t, lstrlenW(t), &sz))
            w = MAXI(pref_dip(h, 54), sz.cx + pref_dip(h, 16));
        SelectObject(dc, old);
        ReleaseDC(h, dc);
    }
    w = MINI(w, MAXI(pref_dip(h, 40), (row.right - row.left) / 3));
    int right = row.right - pref_dip(h, 10);
    int top = row.top + (row.bottom - row.top - bh) / 2;
    return (RECT){right - w, top, right, top + bh};
}

static void draw_tr_list(HWND h, HDC dc)
{
    RECT rc;
    GetClientRect(h, &rc);
    SetDCBrushColor(dc, g_pref_style.card);
    FillRect(dc, &rc, GetStockObject(DC_BRUSH));
    int rh = trlist_row_height(h);
    bool show_key = pref_show_focus(h);
    HGDIOBJ old = SelectObject(dc, g_pref_style.body);
    SetBkMode(dc, TRANSPARENT);
    for (int i = 0; i < g_pref.tr_list_count; i++) {
        const TrListItem *it = &g_pref.tr_items[i];
        RECT row = {0, i * rh, rc.right, (i + 1) * rh};
        bool sel = i == g_pref.tr_list_sel;
        bool hot = !sel && i == g_pref.tr_list_hover;
        bool is_def = it->id >= 0 && it->id == g_pref.tr_default_id;
        bool is_draft = it->id < 0;
        bool skip_div = sel || hot || (i > 0 && (i - 1 == g_pref.tr_list_sel || i - 1 == g_pref.tr_list_hover));
        if (i > 0 && !skip_div) {
            SetDCBrushColor(dc, g_pref_style.hairline);
            FillRect(dc, &(RECT){pref_dip(h, 6), row.top, rc.right - pref_dip(h, 6), row.top + 1},
                     GetStockObject(DC_BRUSH));
        }
        COLORREF row_bg = g_pref_style.card;
        if (sel) {
            row_bg = g_pref_style.high ? g_pref_style.selected
                   : g_pref_style.dark ? pref_tone(g_pref_style.card, g_pref_style.accent, 34)
                                       : g_pref_style.selected;
            pref_px_round((float)row.left, (float)(row.top + pref_dip(h, 2)), (float)row.right,
                          (float)(row.bottom - pref_dip(h, 2)), (float)pref_dip(h, 8), row_bg);
            if (g_pref_style.high) {
                float iw = (float)MAXI(3, pref_dip(h, 3));
                float ih = (float)pref_dip(h, 20);
                float ix = (float)pref_dip(h, 2), iy = (row.top + row.bottom - ih) * 0.5f;
                pref_px_round(ix, iy, ix + iw, iy + ih, iw * 0.5f, g_pref_style.on_accent);
            } else if (g_pref_style.dark) {
                pref_px_shape((float)row.left, (float)(row.top + pref_dip(h, 2)), (float)row.right,
                              (float)(row.bottom - pref_dip(h, 2)), (float)pref_dip(h, 8), 1.f, g_pref_style.line);
            }
        } else if (hot) {
            row_bg = pref_tone(g_pref_style.card, g_pref_style.ink, g_pref_style.dark ? 12 : 7);
            pref_px_round((float)row.left, (float)(row.top + pref_dip(h, 2)), (float)row.right,
                          (float)(row.bottom - pref_dip(h, 2)), (float)pref_dip(h, 8), row_bg);
        }
        int well = pref_dip(h, 28), wx = row.left + pref_dip(h, 12), wy = row.top + (row.bottom - row.top - well) / 2;
        COLORREF wbg = g_pref_style.high
                           ? row_bg
                           : pref_tone(row_bg, sel ? g_pref_style.accent : g_pref_style.ink,
                                       g_pref_style.dark ? (sel ? 36 : 16) : (sel ? 22 : 7));
        pref_px_round((float)wx, (float)wy, (float)(wx + well), (float)(wy + well), (float)pref_dip(h, 7), wbg);
        int isz = pref_dip(h, 16), ix = wx + (well - isz) / 2;
        int icon;
        switch (it->type) {
        case TR_GOOGLE:  icon = IC_TR_GOOGLE; break;
        case TR_CHAT:    icon = it->id == TR_INDEX_ID ? IC_TR_BILIBILI : IC_AGENT; break;
        case TR_OFFLINE: icon = IC_TR_BERGAMOT; break;
        case TR_YOUDAO:  icon = IC_TR_YOUDAO; break;
        case TR_BAIDU:   icon = IC_TR_BAIDU; break;
        case TR_AZURE:   icon = IC_TR_MICROSOFT; break;
        default:         icon = IC_SLIDERS; break;
        }
        pref_icon((RECT){ix, row.top, ix + isz, row.bottom}, icon,
                  sel ? (g_pref_style.high ? g_pref_style.on_accent : g_pref_style.sel_accent) : g_pref_style.ink);

        int text_right = row.right - pref_dip(h, 10);
        if (is_def || is_draft) {
            const WCHAR *btxt = is_def ? T(TR_DEFAULT_BADGE) : T(TR_UNSAVED_BADGE);
            HFONT bf = g_pref_style.small_sel ? g_pref_style.small_sel : g_pref_style.body;
            SelectObject(dc, bf);
            SIZE bsz = {0};
            GetTextExtentPoint32W(dc, btxt, lstrlenW(btxt), &bsz);
            int bw = bsz.cx + pref_dip(h, 14), bh = pref_dip(h, 22);
            RECT br = {row.right - pref_dip(h, 10) - bw, row.top + (row.bottom - row.top - bh) / 2,
                       row.right - pref_dip(h, 10), row.top + (row.bottom - row.top + bh) / 2};
            COLORREF bbg = is_def ? g_pref_style.chip_done_bg
                                  : pref_tone(row_bg, g_pref_style.ink, g_pref_style.dark ? 28 : 12);
            pref_px_round((float)br.left, (float)br.top, (float)br.right, (float)br.bottom, (float)pref_dip(h, 6), bbg);
            if (is_def && g_pref_style.high)
                pref_px_shape((float)br.left, (float)br.top, (float)br.right, (float)br.bottom, (float)pref_dip(h, 6),
                              1.f, g_pref_style.ink);
            SetTextColor(dc, is_def ? g_pref_style.chip_done_fg : g_pref_style.muted);
            DrawTextW(dc, btxt, -1, &br, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            text_right = br.left - pref_dip(h, 10);
        } else if (i == g_pref.tr_list_hover) {
            RECT dr = trlist_def_rect(h, row);
            bool bhot = g_pref.tr_list_hover_part == 1;
            COLORREF base = (!g_pref_style.dark && !g_pref_style.high) ? g_pref_style.card : g_pref_style.field;
            COLORREF bbg = bhot ? pref_tone(base, g_pref_style.accent, g_pref_style.dark ? 40 : 18) : base;
            pref_px_round((float)dr.left, (float)dr.top, (float)dr.right, (float)dr.bottom, (float)pref_dip(h, 6),
                          g_pref_style.high ? g_pref_style.ink : bhot ? g_pref_style.sel_accent : g_pref_style.line);
            pref_px_round(dr.left + 1.f, dr.top + 1.f, dr.right - 1.f, dr.bottom - 1.f, (float)pref_dip(h, 5), bbg);
            SelectObject(dc, g_pref_style.small_sel ? g_pref_style.small_sel : g_pref_style.body);
            SetTextColor(dc, bhot ? g_pref_style.sel_accent : g_pref_style.ink);
            DrawTextW(dc, T(TR_DEFAULT), -1, &dr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            text_right = dr.left - pref_dip(h, 10);
        }

        int tx0 = wx + well + pref_dip(h, 12);
        if (text_right > tx0) {
            int mid = (row.top + row.bottom) / 2;
            RECT tr = {tx0, row.top + pref_dip(h, 7), text_right, mid + pref_dip(h, 1)};
            RECT sr = {tx0, mid - pref_dip(h, 1), text_right, row.bottom - pref_dip(h, 6)};
            SelectObject(dc, sel ? (g_pref_style.nav_sel ? g_pref_style.nav_sel : g_pref_style.body)
                                 : g_pref_style.body);
            SetTextColor(dc, sel && g_pref_style.high ? g_pref_style.on_accent : g_pref_style.ink);
            DrawTextW(dc, it->name, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            SelectObject(dc, g_pref_style.small ? g_pref_style.small : g_pref_style.body);
            SetTextColor(dc, sel && g_pref_style.high ? g_pref_style.on_accent : g_pref_style.muted);
            DrawTextW(dc, it->subtitle, -1, &sr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        }
        if (show_key && sel)
            pref_focus_ring(h, dc, (RECT){row.left + 1, row.top + 1, row.right - 1, row.bottom - 1}, pref_dip(h, 7),
                            g_pref_style.high ? g_pref_style.ink : g_pref_style.accent);
    }
    SelectObject(dc, old);
}

static void reveal_tr_row(HWND h, int row)
{
    if (!g_pref.viewport || g_pref.active_page < 0 || !IsChild(g_pref.page[g_pref.active_page], h))
        return;
    RECT view;
    if (!GetClientRect(g_pref.viewport, &view))
        return;
    int rh = trlist_row_height(h);
    RECT r = {0, row * rh, 1, (row + 1) * rh};
    MapWindowPoints(h, g_pref.viewport, (POINT *)&r, 2);
    SCROLLINFO info;
    if (pref_scroll_info(SB_VERT, &info)) {
        int delta = r.top < 0 ? r.top : MAXI(0, r.bottom - view.bottom);
        if (delta)
            pref_scroll_to(SB_VERT, &info, info.nPos + delta);
    }
}

LRESULT CALLBACK pref_trlist_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    int rh = trlist_row_height(h);
    pref_track_key_focus(m, wp);
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
    case WM_PRINTCLIENT: {
        PAINTSTRUCT ps;
        HDC dc = m == WM_PAINT ? BeginPaint(h, &ps) : (HDC)wp;
        pref_paint_control(h, dc, draw_tr_list);
        if (m == WM_PAINT)
            EndPaint(h, &ps);
        return 0;
    }
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT && (HWND)wp == h) {
            SetCursor(LoadCursorW(NULL, IDC_HAND));
            return TRUE;
        }
        break;
    case WM_SETFOCUS:
        if (g_pref_style.key_focus)
            reveal_tr_row(h, g_pref.tr_list_sel);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_KILLFOCUS:
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS;
    case WM_MOUSEMOVE: {
        RECT rc;
        GetClientRect(h, &rc);
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        int at = (p.y >= 0 && p.y < g_pref.tr_list_count * rh) ? p.y / rh : -1;
        int part = 0;
        if (at >= 0) {
            const TrListItem *it = &g_pref.tr_items[at];
            if (it->id >= 0 && it->id != g_pref.tr_default_id) {
                RECT dr = trlist_def_rect(h, (RECT){0, at * rh, rc.right, (at + 1) * rh});
                if (PtInRect(&dr, p))
                    part = 1;
            }
        }
        if (at != g_pref.tr_list_hover || part != g_pref.tr_list_hover_part) {
            g_pref.tr_list_hover = at;
            g_pref.tr_list_hover_part = part;
            InvalidateRect(h, NULL, FALSE);
        }
        TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (g_pref.tr_list_hover != -1 || g_pref.tr_list_hover_part != 0) {
            g_pref.tr_list_hover = -1;
            g_pref.tr_list_hover_part = 0;
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_LBUTTONDOWN: {
        if (g_pref_style.key_focus) {
            HWND prev = GetFocus();
            g_pref_style.key_focus = false;
            if (prev && prev != h)
                InvalidateRect(prev, NULL, FALSE);
        }
        if (!(SendMessageW(g_pref.dlg, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS))
            SendMessageW(g_pref.dlg, WM_CHANGEUISTATE, MAKEWPARAM(UIS_SET, UISF_HIDEFOCUS), 0);
        SetFocus(h);
        RECT rc;
        GetClientRect(h, &rc);
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        int at = (p.y >= 0 && p.y < g_pref.tr_list_count * rh) ? p.y / rh : -1;
        int part = 0;
        if (at >= 0) {
            const TrListItem *it = &g_pref.tr_items[at];
            if (it->id >= 0 && it->id != g_pref.tr_default_id) {
                RECT dr = trlist_def_rect(h, (RECT){0, at * rh, rc.right, (at + 1) * rh});
                if (PtInRect(&dr, p))
                    part = 1;
            }
        }
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)((at + 1) | (part << 16)));
        SetCapture(h);
        return 0;
    }
    case WM_LBUTTONUP: {
        LPARAM saved = (LPARAM)GetWindowLongPtrW(h, GWLP_USERDATA);
        SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        if (GetCapture() == h)
            ReleaseCapture();
        int down_at = (int)(saved & 0xFFFF) - 1;
        int down_part = (int)(saved >> 16);
        RECT rc;
        GetClientRect(h, &rc);
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        int up_at = (p.y >= 0 && p.y < g_pref.tr_list_count * rh) ? p.y / rh : -1;
        int up_part = 0;
        if (up_at >= 0) {
            const TrListItem *it = &g_pref.tr_items[up_at];
            if (it->id >= 0 && it->id != g_pref.tr_default_id) {
                RECT dr = trlist_def_rect(h, (RECT){0, up_at * rh, rc.right, (up_at + 1) * rh});
                if (PtInRect(&dr, p))
                    up_part = 1;
            }
        }
        if (down_at >= 0 && down_at == up_at && down_part == up_part) {
            if (up_part == 1)
                pref_tr_make_default(GetParent(h), g_pref.tr_items[up_at].id);
            else
                pref_tr_select_row(GetParent(h), up_at);
        }
        return 0;
    }
    case WM_CAPTURECHANGED:
        SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_UP || wp == VK_DOWN) {
            int next = CLAMPI(g_pref.tr_list_sel + (wp == VK_UP ? -1 : 1), 0, MAXI(0, g_pref.tr_list_count - 1));
            g_pref_style.key_focus = true;
            SendMessageW(g_pref.dlg, WM_CHANGEUISTATE, MAKEWPARAM(UIS_CLEAR, UISF_HIDEFOCUS), 0);
            pref_tr_select_row(GetParent(h), next);
            reveal_tr_row(h, g_pref.tr_list_sel);
            return 0;
        }
        break;
    }
    return DefWindowProcW(h, m, wp, lp);
}
