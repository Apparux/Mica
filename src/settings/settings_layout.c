/* Every page is a column laid out as System Settings arranges a pane: a title, small
 * headings on the canvas, and rounded cards whose rows hold a label on the left and
 * its control on the right, a hairline between rows. Children and their input state
 * survive navigation. Coordinates are 96-DPI units apart from measured text. */
#include "settings/settings_layout_internal.h"

_Static_assert(P_GLOBAL_LABEL + HK_COUNT < P_SAVE_LABEL, "global shortcut label IDs");
const int kPrefGlobalLabels[HK_COUNT] = {
    [HK_CAPTURE] = S_H_CAPTURE, [HK_COPY] = S_H_COPY,    [HK_QUICK] = S_H_QUICK,   [HK_DELAY] = S_H_DELAY,
    [HK_PIN] = S_H_PIN,         [HK_TOGGLE] = S_H_TOGGLE, [HK_PIN_THROUGH] = S_H_PIN_THROUGH,
    [HK_PICK] = S_H_PICK,       [HK_RECORD] = S_H_RECORD,
    [HK_OCR] = S_H_OCR,         [HK_OCRCOPY] = S_H_OCRCOPY, [HK_TRANSLATE] = S_TR_TRANSLATE,
    [HK_TRANSLATE_CLIP] = S_TR_CLIPBOARD, [HK_TRANSLATE_CAPTURE] = S_TR_CAPTURE,
    [HK_SHELF_TOGGLE] = S_H_SHELF_TOGGLE, [HK_SHELF_ADD] = S_H_SHELF_ADD};

/* What a page paints beneath its controls, in page coordinates: made again with its layout. */
PrefDeck g_pref_deck[PG_COUNT];

HWND pref_flow_widget(Flow *f, int id, int kind, const WCHAR *text, int x, int y, int width, int height)
{
    HWND h = GetDlgItem(f->page, id);
    bool fresh = !h && (f->create || f->which == PG_TRANSLATE);
    int outer_height = height + (kind == ROW_COMBO ? pref_dip(f->page, 220) : 0);
    if (fresh) {
        const WCHAR *cls = L"Static";
        DWORD flags = WS_CHILD | WS_VISIBLE;
        switch (kind) {
        case ROW_ACTION:
        case ROW_CHECK:
        case ROW_RADIO:
            cls = L"Button";
            flags |= WS_TABSTOP | (kind == ROW_ACTION  ? BS_OWNERDRAW
                                   : kind == ROW_RADIO ? BS_AUTORADIOBUTTON
                                                       : BS_AUTOCHECKBOX | WS_CLIPSIBLINGS);
            break;
        case ROW_EDIT:
            cls = L"Edit";
            flags |= WS_TABSTOP | ES_AUTOHSCROLL;
            break;
        case ROW_EDIT_PASS:
            cls = L"Edit";
            flags |= WS_TABSTOP | ES_AUTOHSCROLL | ES_PASSWORD;
            break;
        case ROW_EDIT_MULTI:
            cls = L"Edit";
            flags |= WS_TABSTOP | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL;
            break;
        case ROW_COMBO:
            cls = L"ComboBox";
            flags |= WS_TABSTOP | WS_CLIPCHILDREN | CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL;
            break;
        case ROW_KEY:
            cls = L"Mica.hotkey";
            flags |= WS_TABSTOP;
            break;
        case ROW_PROGRESS:
            cls = PROGRESS_CLASSW;
            break;
        case ROW_TOOL_LIST:
            cls = L"Mica.toollist";
            flags |= WS_TABSTOP;
            break;
        case ROW_TOOL_PREVIEW:
            cls = L"Mica.toolpreview";
            break;
        case ROW_BEAUTIFY_PREVIEW:
            cls = L"Mica.beautifypreview";
            break;
        case ROW_BEAUTIFY_SWATCH:
            cls = L"Mica.beautifyswatch";
            flags |= WS_TABSTOP;
            break;
        case ROW_TOOL_TABS:
            cls = L"Mica.tooltabs";
            flags |= WS_TABSTOP;
            break;
        case ROW_TR_LIST:
            cls = L"Mica.trlist";
            flags |= WS_TABSTOP;
            break;
        default:
            flags |= SS_NOPREFIX | (f->center ? SS_CENTER : 0);
            if (id == IDC_INI_PATH || id == IDC_SAVE_LABEL || id == PREF_AGENT_PATH || id == PREF_TR_URL_RO ||
                id == PREF_TR_ENDPOINT || id == PREF_HISTORY_DIR)
                flags |= SS_PATHELLIPSIS | SS_NOTIFY;
            break;
        }
        h = CreateWindowExW(0, cls, text, flags, x, y, MAXI(1, width), outer_height, f->page, (HMENU)(INT_PTR)id,
                            g_pref.inst, NULL);
        if (h && g_pref.subclass) {
            g_pref.subclass(h, pref_scroll_control, 1,
                            kind != ROW_COMBO && kind != ROW_PROGRESS && kind != ROW_EDIT_MULTI);
            if (kind == ROW_COMBO) {
                g_pref.subclass(h, pref_combo_proc, 3, 0);
                HWND cover = CreateWindowW(L"Static", NULL, WS_CHILD | WS_VISIBLE | WS_DISABLED,
                                           0, 0, 0, 0, h, (HMENU)PREF_COMBO_COVER, g_pref.inst, NULL);
                if (cover) {
                    if (g_pref.subclass(cover, pref_combo_cover_proc, 4, 0))
                        pref_fit_combo_cover(h, cover);
                    else
                        DestroyWindow(cover);
                }
            }
            if (kind == ROW_CHECK || kind == ROW_RADIO || kind == ROW_ACTION)
                g_pref.subclass(h, pref_button_proc, 2, 0);
            if (kind == ROW_PROGRESS)
                g_pref.subclass(h, pref_progress_proc, 5, 0);
            if (kind == ROW_EDIT || kind == ROW_EDIT_PASS || kind == ROW_EDIT_MULTI)
                g_pref.subclass(h, pref_edit_proc, 6, (id == IDC_SAVE_DIR || id == IDC_REC_DIR) ? 1 : 0);
        }
        if (kind == ROW_EDIT || kind == ROW_EDIT_PASS || kind == ROW_EDIT_MULTI) {
            int limit = id == PREF_APPS_EDIT ? 255
                      : id == TR_NAME        ? 95
                      : id == TR_URL         ? 2047
                      : id == TR_MODEL       ? 127
                      : id == TR_HEADER      ? 127
                      : id == TR_KEY         ? 511
                      : id == TR_TIMEOUT     ? 3
                      : id == TR_OPTIONS     ? 8191
                                             : MAX_PATH - 1;
            SendMessageW(h, EM_SETLIMITTEXT, limit, 0);
            if (kind == ROW_EDIT_PASS)
                SendMessageW(h, EM_SETPASSWORDCHAR, 0x25CF, 0);
        }
    }
    if (!h)
        return NULL;
    SendMessageW(h, WM_SETFONT,
                 (WPARAM)(kind == ROW_TITLE                             ? g_pref_style.title
                          : kind == ROW_HEAD                            ? g_pref_style.heading
                          : (kind == ROW_EDIT_MULTI && g_pref_style.mono) ? g_pref_style.mono
                                                                          : g_pref_style.body),
                 FALSE);
    if (kind == ROW_EDIT || kind == ROW_EDIT_PASS || kind == ROW_EDIT_MULTI)
        SendMessageW(h, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(0, 0));
    if (kind == ROW_COMBO) {
        SendMessageW(h, CB_SETITEMHEIGHT, 0, pref_dip(h, 28));
        SendMessageW(h, CB_SETITEMHEIGHT, (WPARAM)-1, MAXI(pref_dip(h, 20), height - 6));
    }
    if (!fresh)
        SetWindowPos(h, NULL, x, y, MAXI(1, width), outer_height, SWP_NOZORDER | SWP_NOACTIVATE);
    return h;
}

void pref_look(HWND h, int value)
{
    if (h)
        SetWindowLongPtrW(h, GWLP_USERDATA, value);
}

int pref_flow_measured(Flow *f, const WCHAR *text, int width, HFONT font)
{
    if (!text || !*text)
        return pref_dip(f->page, 19);
    HDC dc = f->measure_dc ? f->measure_dc : GetDC(f->page);
    HGDIOBJ old = SelectObject(dc, font);
    RECT r = {0, 0, MAXI(1, width), 0};
    DrawTextW(dc, text, -1, &r, DT_WORDBREAK | DT_NOPREFIX | DT_CALCRECT);
    SelectObject(dc, old);
    if (!f->measure_dc)
        ReleaseDC(f->page, dc);
    return r.bottom;
}

static int text_width(Flow *f, const WCHAR *text, HFONT font)
{
    SIZE extent = {0};
    HGDIOBJ old = SelectObject(f->measure_dc, font);
    bool ok = GetTextExtentPoint32W(f->measure_dc, text, lstrlenW(text), &extent);
    SelectObject(f->measure_dc, old);
    return ok ? extent.cx : f->w;
}

int pref_flow_action_width(Flow *f, const WCHAR *label)
{
    int w = text_width(f, label, g_pref_style.body);
    if (g_pref_style.nav_sel)
        w = MAXI(w, text_width(f, label, g_pref_style.nav_sel));
    return MINI(f->w, MAXI(pref_dip(f->page, 72), w + pref_dip(f->page, 28)));
}

static void sync_text(HWND h, const WCHAR *text)
{
    if (!h || !text)
        return;
    WCHAR cur[256];
    int n = GetWindowTextW(h, cur, COUNTOF(cur));
    if (n < COUNTOF(cur) - 1 && !lstrcmpW(cur, text))
        return;
    SetWindowTextW(h, text);
}

/* ---- cards and their rows ---- */

void pref_flow_card_open(Flow *f)
{
    int inset = pref_dip(f->page, 16);
    f->card = true;
    f->rows = 0;
    f->top = f->y;
    f->y += 1; /* rows paint their own ground: keep them off the border */
    f->x = f->left + inset;
    f->w = MAXI(1, f->width - 2 * inset);
}

void pref_flow_card_close(Flow *f)
{
    f->y += 1;
    if (f->card && f->y > f->top + 2 && g_pref_deck[f->which].cards < DECK_CARDS)
        g_pref_deck[f->which].card[g_pref_deck[f->which].cards++] = (RECT){f->left, f->top, f->left + f->width, f->y};
    f->card = false;
    f->x = f->left;
    f->w = f->width;
    f->y += pref_dip(f->page, 14);
}

/* The top of the next row; a hairline above every row but a card's first. */
int pref_flow_row(Flow *f)
{
    if (f->card && f->rows++) {
        if (g_pref_deck[f->which].lines < DECK_LINES)
            g_pref_deck[f->which].line[g_pref_deck[f->which].lines++] = (RECT){f->x, f->y, f->x + f->w, f->y + 1};
        f->y += 1;
    }
    return f->y;
}

/* A static centered in a row of height h, with room below for a longer text later. */
HWND pref_flow_text_at(Flow *f, int id, int kind, const WCHAR *text, int x, int w, int y, int h, int lines)
{
    int pad = pref_dip(f->page, 9);
    int top = y + MAXI(pad, (h - lines) / 2);
    return pref_flow_widget(f, id, kind, text, x, top, w, MAXI(lines + 1, y + h - pad - top));
}

/* Measure the same localized label and font we paint. Keep a separate hit target for
 * the help icon so requesting help cannot change the setting. */
void pref_flow_line_text_help(Flow *f, int id, const WCHAR *text, int minimum, int hint)
{
    HWND p = f->page;
    int side = pref_dip(p, 22), gap = pref_dip(p, 4), y = pref_flow_row(f);
    int width = MAXI(1, MINI(text_width(f, text, g_pref_style.body) + 1, f->w - side - gap));
    int lines = pref_flow_measured(f, text, width, g_pref_style.body), h = MAXI(pref_dip(p, minimum), lines + pref_dip(p, 20));
    pref_flow_text_at(f, id, ROW_TEXT, text, f->x, width, y, h, lines);
    pref_flow_widget(f, PREF_HELP + hint, ROW_ACTION, g_tr[hint], f->x + width + gap, y + (h - side) / 2, side, side);
    f->y += h;
}

void pref_flow_line_switch(Flow *f, int id, const WCHAR *label, int hint)
{
    HWND p = f->page;
    int y = pref_flow_row(f), side = pref_dip(p, 22), avail = MAXI(1, f->w - pref_dip(p, 52));
    int width = hint ? MAXI(1, MINI(text_width(f, label, g_pref_style.body) + 1, avail - side - pref_dip(p, 4))) : avail;
    int h = MAXI(pref_dip(p, 44), pref_flow_measured(f, label, width, g_pref_style.body) + pref_dip(p, 18));
    HWND c = pref_flow_widget(f, id, ROW_CHECK, label, f->x, y, f->w + pref_dip(p, 3), h); /* past the edge: the focus ring's room */
    pref_look(c, LOOK_PLAIN);
    if (hint) {
        HWND help = pref_flow_widget(f, PREF_HELP + hint, ROW_ACTION, g_tr[hint], f->x + width + pref_dip(p, 4),
                                     y + (h - side) / 2, side, side);
        if (c) {
            SetPropW(c, kPrefTextWidth, (HANDLE)(INT_PTR)width);
            if (help) /* the help icon lies over the row: above it, so it gets its clicks */
                SetWindowPos(c, help, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
    }
    f->y += h;
}

void pref_flow_line_chip_icon(Flow *f, int id, int icon, const WCHAR *label)
{
    HWND p = f->page;
    WCHAR done_txt[48], todo_txt[48];
    pref_skill_chip_labels(done_txt, COUNTOF(done_txt), todo_txt, COUNTOF(todo_txt));
    HFONT cf = g_pref_style.small_sel ? g_pref_style.small_sel : g_pref_style.body;
    int dw = text_width(f, done_txt, cf) + pref_dip(p, 14) + pref_dip(p, 18);
    int tw = text_width(f, todo_txt, cf) + pref_dip(p, 18);
    int chip_reserve = MINI(MAXI(pref_dip(p, 64), MAXI(dw, tw)), f->w / 2) + pref_dip(p, 12);
    int y = pref_flow_row(f), side = pref_dip(p, 28), gap = pref_dip(p, 10), avail = MAXI(1, f->w - chip_reserve);
    int width = MAXI(1, avail - side - gap);
    int h = MAXI(pref_dip(p, 42), pref_flow_measured(f, label, width, g_pref_style.body) + pref_dip(p, 16));
    HWND c = pref_flow_widget(f, id, ROW_CHECK, label, f->x, y, f->w + pref_dip(p, 3), h);
    pref_look(c, LOOK_CHIP);
    if (c) {
        SetPropW(c, kPrefRowIcon, (HANDLE)(INT_PTR)(icon + 1));
        SetPropW(c, kPrefTextWidth, (HANDLE)(INT_PTR)(side + gap + width));
    }
    f->y += h;
}

/* Labels and controls use one grid. Long translations wrap without pushing the
 * value onto a different row. */
void pref_flow_line_pair(Flow *f, int label, int label_kind, const WCHAR *text, int id, int kind, const WCHAR *value)
{
    HWND p = f->page;
    int y = pref_flow_row(f), gap = pref_dip(p, 12);
    int field = MINI(f->w * 46 / 100, pref_dip(p, kind == ROW_KEY ? 200 : 240));
    int width = MAXI(1, f->w - field - gap), inset = label_kind == ROW_CHECK ? pref_dip(p, 24) : 0;
    int lines = pref_flow_measured(f, text, MAXI(1, width - inset), g_pref_style.body);
    int h = MAXI(pref_dip(p, 44), lines + pref_dip(p, 18)), control = pref_dip(p, 30);
    if (label_kind == ROW_CHECK)
        pref_look(pref_flow_widget(f, label, ROW_CHECK, text, f->x, y, width, h), LOOK_BOX);
    else
        pref_flow_widget(f, label, ROW_TEXT, text, f->x, y + (h - lines) / 2, width, lines + 1);
    pref_flow_widget(f, id, kind, value, f->x + f->w - field, y + (h - control) / 2, field, control);
    f->y += h;
}

void pref_flow_line_pair_text(Flow *f, int label, const WCHAR *text, int id, int kind)
{
    pref_flow_line_pair(f, label, ROW_TEXT, text, id, kind, NULL);
}

void pref_flow_line_pair_text_help(Flow *f, int label, const WCHAR *text, int id, int kind, int hint)
{
    if (!hint) {
        pref_flow_line_pair_text(f, label, text, id, kind);
        return;
    }
    HWND p = f->page;
    int y = pref_flow_row(f), gap = pref_dip(p, 12), side = pref_dip(p, 22), hgap = pref_dip(p, 4);
    int field = MINI(f->w * 46 / 100, pref_dip(p, kind == ROW_KEY ? 200 : 240));
    int avail = MAXI(1, f->w - field - gap);
    int text_w = MAXI(1, MINI(text_width(f, text, g_pref_style.body) + 1, avail - side - hgap));
    int lines = pref_flow_measured(f, text, text_w, g_pref_style.body);
    int h = MAXI(pref_dip(p, 44), lines + pref_dip(p, 18)), control = pref_dip(p, 30);
    pref_flow_widget(f, label, ROW_TEXT, text, f->x, y + (h - lines) / 2, text_w, lines + 1);
    pref_flow_widget(f, PREF_HELP + hint, ROW_ACTION, g_tr[hint], f->x + text_w + hgap, y + (h - side) / 2, side, side);
    pref_flow_widget(f, id, kind, NULL, f->x + f->w - field, y + (h - control) / 2, field, control);
    f->y += h;
}

void pref_flow_line_radio(Flow *f, int id, const WCHAR *text)
{
    HWND p = f->page;
    int y = pref_flow_row(f),
        h = MAXI(pref_dip(p, 42), pref_flow_measured(f, text, MAXI(1, f->w - pref_dip(p, 27)), g_pref_style.body) + pref_dip(p, 18));
    pref_flow_widget(f, id, ROW_RADIO, text, f->x, y, f->w, h);
    f->y += h;
}

/* A row that opens something: its text, and a chevron at the right. */
void pref_flow_line_link(Flow *f, int id, const WCHAR *text)
{
    HWND p = f->page;
    int y = pref_flow_row(f),
        h = MAXI(pref_dip(p, 44), pref_flow_measured(f, text, MAXI(1, f->w - pref_dip(p, 22)), g_pref_style.body) + pref_dip(p, 18));
    pref_look(pref_flow_widget(f, id, ROW_ACTION, text, f->x, y, f->w, h), LOOK_LINK);
    f->y += h;
}

int pref_flow_button_height(Flow *f, const WCHAR *text, int width)
{
    int avail = MAXI(1, width - pref_dip(f->page, 16));
    int th = pref_flow_measured(f, text, avail, g_pref_style.body);
    if (g_pref_style.nav_sel)
        th = MAXI(th, pref_flow_measured(f, text, avail, g_pref_style.nav_sel));
    return MAXI(pref_dip(f->page, 28), th + pref_dip(f->page, 8));
}

void pref_flow_line_check_action(Flow *f, int check_id, const WCHAR *label, int btn_id, const WCHAR *btn_label, int hint)
{
    HWND p = f->page;
    int gap = pref_dip(p, 12), inset = pref_dip(p, 24), side = pref_dip(p, 22), hgap = pref_dip(p, 4);
    int bw = pref_flow_action_width(f, btn_label), bh = pref_flow_button_height(f, btn_label, bw);
    bool stacked = f->w < bw + gap + pref_dip(p, hint ? 164 : 140);
    int y = pref_flow_row(f);
    if (stacked) {
        int text_w = hint ? MAXI(1, MINI(text_width(f, label, g_pref_style.body) + 1, f->w - inset - side - hgap))
                          : MAXI(1, f->w - inset);
        int lines = pref_flow_measured(f, label, text_w, g_pref_style.body);
        int ch = MAXI(pref_dip(p, 36), lines + pref_dip(p, 16));
        int cb_w = hint ? MAXI(1, MINI(f->w - side - hgap, inset + text_w)) : f->w;
        pref_look(pref_flow_widget(f, check_id, ROW_CHECK, label, f->x, y, cb_w, ch), LOOK_BOX);
        if (hint)
            pref_flow_widget(f, PREF_HELP + hint, ROW_ACTION, g_tr[hint], f->x + cb_w + hgap, y + (ch - side) / 2, side, side);
        int bx = f->x + inset;
        if (bx + bw > f->x + f->w)
            bx = f->x;
        int by = y + ch + pref_dip(p, 4);
        HWND bt = pref_flow_widget(f, btn_id, ROW_ACTION, btn_label, bx, by, MINI(bw, f->w), bh);
        pref_look(bt, LOOK_PLAIN);
        sync_text(bt, btn_label);
        f->y += ch + pref_dip(p, 4) + bh + pref_dip(p, 10);
    } else {
        int avail = MAXI(1, f->w - bw - gap);
        int text_w = hint ? MAXI(1, MINI(text_width(f, label, g_pref_style.body) + 1, avail - inset - side - hgap))
                          : MAXI(1, avail - inset);
        int lines = pref_flow_measured(f, label, text_w, g_pref_style.body);
        int h = MAXI(pref_dip(p, 44), MAXI(lines, bh) + pref_dip(p, 18));
        int cb_w = hint ? MAXI(1, MINI(avail - side - hgap, inset + text_w)) : avail;
        pref_look(pref_flow_widget(f, check_id, ROW_CHECK, label, f->x, y, cb_w, h), LOOK_BOX);
        if (hint)
            pref_flow_widget(f, PREF_HELP + hint, ROW_ACTION, g_tr[hint], f->x + cb_w + hgap, y + (h - side) / 2, side, side);
        HWND bt = pref_flow_widget(f, btn_id, ROW_ACTION, btn_label, f->x + f->w - bw, y + (h - bh) / 2, bw, bh);
        pref_look(bt, LOOK_PLAIN);
        sync_text(bt, btn_label);
        f->y += h;
    }
}

void pref_flow_line_buttons(Flow *f, int first, const WCHAR *one, int second, const WCHAR *two)
{
    int a = pref_flow_action_width(f, one), b = two ? pref_flow_action_width(f, two) : 0, gap = pref_dip(f->page, 8);
    if (two && a + b + gap > f->w) {
        pref_flow_line_buttons(f, first, one, 0, NULL);
        pref_flow_line_buttons(f, second, two, 0, NULL);
        return;
    }
    int bh = MAXI(pref_flow_button_height(f, one, a), two ? pref_flow_button_height(f, two, b) : 0);
    int y = pref_flow_row(f), h = bh + pref_dip(f->page, 18);
    sync_text(pref_flow_widget(f, first, ROW_ACTION, one, f->x, y + (h - bh) / 2, a, bh), one);
    if (two)
        sync_text(pref_flow_widget(f, second, ROW_ACTION, two, f->x + a + gap, y + (h - bh) / 2, b, bh), two);
    f->y += h;
}

/* Exact single-line height of g_pref_style.body for pixel-aligned centering in wells. */
static int body_line_height(Flow *f)
{
    TEXTMETRICW tm = {0};
    HGDIOBJ old = SelectObject(f->measure_dc, g_pref_style.body);
    bool ok = GetTextMetricsW(f->measure_dc, &tm);
    SelectObject(f->measure_dc, old);
    return ok && tm.tmHeight > 0 ? tm.tmHeight : pref_dip(f->page, 18);
}

/* Unified storage-location picker: recessed rounded path well with leading icon,
 * middle-ellipsized display / inline editing, primary action button and Open-Folder icon button. */
void pref_flow_line_location(Flow *f, const PrefLocation *loc)
{
    HWND p = f->page;
    int g = pref_dip(p, 8), bg = pref_dip(p, 6), ch = pref_dip(p, 34), h = pref_dip(p, 52), y = pref_flow_row(f);
    int pw = loc->primary_id ? pref_flow_action_width(f, loc->primary_label) : 0;
    int ow = loc->open_id ? ch : 0;
    int buttons = pw + (ow ? (pw ? bg : 0) + ow : 0);
    bool stacked = buttons > 0 && f->w < buttons + g + pref_dip(p, 160);
    int well_w = stacked ? f->w : MAXI(1, f->w - (buttons ? buttons + g : 0));
    int well_y = y + (h - ch) / 2;
    if (g_pref_deck[f->which].wells < DECK_WELLS)
        g_pref_deck[f->which].well[g_pref_deck[f->which].wells++] =
            (DeckWell){{f->x, well_y, f->x + well_w, well_y + ch}, loc->field_id, loc->icon + 1, !loc->editable};
    int icon_pad = pref_dip(p, 32), right_pad = pref_dip(p, 10);
    int inner_x = f->x + icon_pad, inner_w = MAXI(1, well_w - icon_pad - right_pad);
    int th = body_line_height(f);
    int edit_h = MINI(ch - pref_dip(p, 4), th + pref_dip(p, 2));
    int text_y = well_y + (ch - th) / 2, edit_y = well_y + (ch - edit_h) / 2;

    if (loc->editable) {
        HWND ed = pref_flow_widget(f, loc->field_id, ROW_EDIT, NULL, inner_x, edit_y, inner_w, edit_h);
        if (ed)
            ShowWindow(ed, SW_SHOW);
        if (loc->alt_id) {
            HWND ro = pref_flow_widget(f, loc->alt_id, ROW_TEXT, loc->text, inner_x, text_y, inner_w, th);
            pref_look(ro, LOOK_WELL_MUTED);
            if (ro)
                ShowWindow(ro, SW_HIDE);
        }
    } else {
        HWND ro = pref_flow_widget(f, loc->field_id, ROW_TEXT, loc->text, inner_x, text_y, inner_w, th);
        pref_look(ro, loc->alt_id ? LOOK_WELL_MUTED : LOOK_WELL_TEXT);
        if (ro)
            ShowWindow(ro, SW_SHOW);
        if (loc->alt_id) {
            HWND ed = pref_flow_widget(f, loc->alt_id, ROW_EDIT, NULL, inner_x, edit_y, inner_w, edit_h);
            if (ed)
                ShowWindow(ed, SW_HIDE);
        }
    }

    int bx = f->x + well_w + g, by = well_y;
    if (stacked) {
        by = well_y + ch + pref_dip(p, 8);
        bx = f->x;
        h = (by - y) + ch + pref_dip(p, 9);
    }
    if (loc->primary_id) {
        HWND pb = pref_flow_widget(f, loc->primary_id, ROW_ACTION, loc->primary_label, bx, by, pw, ch);
        pref_look(pb, LOOK_PLAIN);
        sync_text(pb, loc->primary_label);
        bx += pw + bg;
    }
    if (loc->open_id) {
        HWND ob = pref_flow_widget(f, loc->open_id, ROW_ACTION, T(G_OPEN_DIR), bx, by, ow, ch);
        pref_look(ob, LOOK_ICON);
        if (ob) {
            SetPropW(ob, kPrefRowIcon, (HANDLE)(INT_PTR)(IC_FOLDER + 1));
            sync_text(ob, T(G_OPEN_DIR));
        }
    }
    f->y += h;
}

/* A text field in a rounded well, with its Apply button beside it. */
void pref_flow_line_input_apply(Flow *f, int field, int apply)
{
    HWND p = f->page;
    int g = pref_dip(p, 8), ch = pref_dip(p, 34), h = pref_dip(p, 52), y = pref_flow_row(f);
    int a = pref_flow_action_width(f, T(P_APPLY));
    bool stacked = f->w < a + g + pref_dip(p, 140);
    int input = stacked ? f->w : MAXI(1, f->w - a - g);
    int well_y = y + (h - ch) / 2;
    int th = body_line_height(f), edit_h = MINI(ch - pref_dip(p, 4), th + pref_dip(p, 2));
    if (g_pref_deck[f->which].wells < DECK_WELLS)
        g_pref_deck[f->which].well[g_pref_deck[f->which].wells++] =
            (DeckWell){{f->x, well_y, f->x + input, well_y + ch}, field, 0, false};
    pref_flow_widget(f, field, ROW_EDIT, NULL, f->x + pref_dip(p, 10), well_y + (ch - edit_h) / 2,
                     MAXI(1, input - pref_dip(p, 20)), edit_h);
    int bx = f->x + input + g, by = well_y;
    if (stacked) {
        by = well_y + ch + pref_dip(p, 8);
        bx = f->x;
        h = (by - y) + ch + pref_dip(p, 9);
    }
    pref_flow_widget(f, apply, ROW_ACTION, T(P_APPLY), bx, by, a, ch);
    f->y += h;
}

void pref_flow_line_progress(Flow *f, int id)
{
    HWND p = f->page;
    int y = pref_flow_row(f), h = pref_dip(p, 30), bar = pref_dip(p, 6);
    pref_flow_widget(f, id, ROW_PROGRESS, NULL, f->x, y + (h - bar) / 2, f->w, bar);
    f->y += h;
}

void pref_flow_line_tool_list(Flow *f, int id, int count)
{
    HWND p = f->page;
    int y = pref_flow_row(f), h = count * pref_toollist_row_height(p);
    pref_flow_widget(f, id, ROW_TOOL_LIST, NULL, f->x, y, f->w, h);
    f->y += h;
}

void pref_flow_line_row_action(Flow *f, int text_id, const WCHAR *text, int tint, int btn_id, const WCHAR *btn_label,
                               int btn_look)
{
    HWND p = f->page;
    int gap = pref_dip(p, 12), bw = pref_flow_action_width(f, btn_label), bh = pref_flow_button_height(f, btn_label, bw);
    bool stacked = f->w < bw + gap + pref_dip(p, 110);
    int tw = stacked ? f->w : MAXI(1, f->w - bw - gap);
    int lines = text_id == PREF_AGENT_PATH ? pref_flow_measured(f, L"Ag", tw, g_pref_style.body)
                                           : pref_flow_measured(f, text, tw, g_pref_style.body);
    int y = pref_flow_row(f);
    if (stacked) {
        int th = lines + pref_dip(p, 16);
        HWND st = pref_flow_text_at(f, text_id, ROW_TEXT, text, f->x, tw, y, th, lines);
        pref_look(st, tint);
        if (st) {
            if (text)
                SetWindowTextW(st, text);
            ShowWindow(st, SW_SHOW);
        }
        int by = y + th + pref_dip(p, 4);
        HWND bt = pref_flow_widget(f, btn_id, ROW_ACTION, btn_label, f->x, by, bw, bh);
        pref_look(bt, btn_look);
        if (bt) {
            SetWindowTextW(bt, btn_label);
            ShowWindow(bt, SW_SHOW);
        }
        f->y += th + pref_dip(p, 4) + bh + pref_dip(p, 10);
    } else {
        int h = MAXI(pref_dip(p, 42), MAXI(lines, bh) + pref_dip(p, 18));
        HWND st = pref_flow_text_at(f, text_id, ROW_TEXT, text, f->x, tw, y, h, lines);
        pref_look(st, tint);
        if (st) {
            if (text)
                SetWindowTextW(st, text);
            ShowWindow(st, SW_SHOW);
        }
        HWND bt = pref_flow_widget(f, btn_id, ROW_ACTION, btn_label, f->x + f->w - bw, y + (h - bh) / 2, bw, bh);
        pref_look(bt, btn_look);
        if (bt) {
            SetWindowTextW(bt, btn_label);
            ShowWindow(bt, SW_SHOW);
        }
        f->y += h;
    }
}

void pref_flow_line_edit_well(Flow *f, int label_id, const WCHAR *label, int edit_id, int edit_kind)
{
    HWND p = f->page;
    int y = pref_flow_row(f), gap = pref_dip(p, 12);
    int max_field = edit_id == TR_TIMEOUT ? pref_dip(p, 96) : pref_dip(p, 320);
    int field = MINI(f->w * 56 / 100, max_field);
    int width = MAXI(1, f->w - field - gap);
    int lines = pref_flow_measured(f, label, width, g_pref_style.body);
    int h = MAXI(pref_dip(p, 44), lines + pref_dip(p, 18)), control = pref_dip(p, 30);
    int line = MINI(control - pref_dip(p, 4), body_line_height(f) + pref_dip(p, 2));
    HWND lbl = pref_flow_widget(f, label_id, ROW_TEXT, label, f->x, y + (h - lines) / 2, width, lines + 1);
    if (lbl) {
        SetWindowTextW(lbl, label);
        ShowWindow(lbl, SW_SHOW);
    }
    int wx = f->x + f->w - field, wy = y + (h - control) / 2;
    if (g_pref_deck[f->which].wells < DECK_WELLS)
        g_pref_deck[f->which].well[g_pref_deck[f->which].wells++] =
            (DeckWell){{wx, wy, wx + field, wy + control}, edit_id, 0, false};
    HWND ed = pref_flow_widget(f, edit_id, edit_kind, NULL, wx + pref_dip(p, 9), y + (h - line) / 2,
                               MAXI(1, field - pref_dip(p, 18)), line);
    if (ed)
        ShowWindow(ed, SW_SHOW);
    f->y += h;
}

void pref_flow_line_multi_well(Flow *f, int edit_id, int height_dip)
{
    HWND p = f->page;
    int y = pref_flow_row(f), pad = pref_dip(p, 8), wh = pref_dip(p, height_dip), h = wh + pref_dip(p, 16);
    int wy = y + pref_dip(p, 8);
    if (g_pref_deck[f->which].wells < DECK_WELLS)
        g_pref_deck[f->which].well[g_pref_deck[f->which].wells++] =
            (DeckWell){{f->x, wy, f->x + f->w, wy + wh}, edit_id, 0, false};
    HWND ed = pref_flow_widget(f, edit_id, ROW_EDIT_MULTI, NULL, f->x + pad, wy + pad, MAXI(1, f->w - 2 * pad),
                               MAXI(1, wh - 2 * pad));
    if (ed)
        ShowWindow(ed, SW_SHOW);
    f->y += h;
}

void pref_flow_line_kv_text(Flow *f, int label_id, const WCHAR *label, int val_id, const WCHAR *val, int val_tint)
{
    HWND p = f->page;
    int y = pref_flow_row(f), gap = pref_dip(p, 12);
    int val_w = MINI(f->w * 56 / 100, pref_dip(p, 320));
    int width = MAXI(1, f->w - val_w - gap);
    int lines = pref_flow_measured(f, label, width, g_pref_style.body);
    int vlines = val_id == PREF_TR_URL_RO ? pref_flow_measured(f, L"Ag", val_w, g_pref_style.body)
                                          : pref_flow_measured(f, val, val_w, g_pref_style.body);
    int h = MAXI(pref_dip(p, 42), MAXI(lines, vlines) + pref_dip(p, 18));
    HWND lbl = pref_flow_widget(f, label_id, ROW_TEXT, label, f->x, y + (h - lines) / 2, width, lines + 1);
    if (lbl)
        ShowWindow(lbl, SW_SHOW);
    HWND vh = pref_flow_widget(f, val_id, ROW_TEXT, val, f->x + f->w - val_w, y + (h - vlines) / 2, val_w, vlines + 1);
    pref_look(vh, val_tint);
    if (vh) {
        if (val)
            SetWindowTextW(vh, val);
        ShowWindow(vh, SW_SHOW);
    }
    f->y += h;
}

void pref_flow_line_buttons_row(Flow *f, const int *ids, const WCHAR *const *labels, const int *looks, int count,
                                int left_text_id, const WCHAR *left_text)
{
    HWND p = f->page;
    int gap = pref_dip(p, 8), y = pref_flow_row(f);
    int bw[8], bh[8], total_bw = 0, max_bh = 0;
    for (int i = 0; i < count; i++) {
        bw[i] = pref_flow_action_width(f, labels[i]);
        bh[i] = pref_flow_button_height(f, labels[i], bw[i]);
        if (ids[i] == TR_TEST) {
            int idle = pref_flow_action_width(f, T(TR_TEST_LABEL)), busy = pref_flow_action_width(f, T(TR_CANCEL));
            bw[i] = MAXI(idle, busy);
            int idle_h = pref_flow_button_height(f, T(TR_TEST_LABEL), bw[i]),
                busy_h = pref_flow_button_height(f, T(TR_CANCEL), bw[i]);
            bh[i] = MAXI(idle_h, busy_h);
        }
        total_bw += bw[i] + (i ? gap : 0);
        max_bh = MAXI(max_bh, bh[i]);
    }
    int cur_y = y + pref_dip(p, 9);
    if (left_text_id) {
        bool stacked = f->w < total_bw + gap + pref_dip(p, 110);
        int tw = stacked ? f->w : MAXI(1, f->w - total_bw - gap);
        int lines = pref_flow_measured(f, left_text, tw, g_pref_style.body);
        if (!stacked) {
            int h = MAXI(pref_dip(p, 44), MAXI(lines, max_bh) + pref_dip(p, 18));
            HWND st = pref_flow_text_at(f, left_text_id, ROW_TEXT, left_text, f->x, tw, y, h, lines);
            pref_look(st, LOOK_MUTED);
            if (st) {
                if (left_text)
                    SetWindowTextW(st, left_text);
                ShowWindow(st, SW_SHOW);
            }
            int x = f->x + f->w - total_bw;
            for (int i = 0; i < count; i++) {
                HWND bt = pref_flow_widget(f, ids[i], ROW_ACTION, labels[i], x, y + (h - bh[i]) / 2, bw[i], bh[i]);
                pref_look(bt, looks ? looks[i] : LOOK_PLAIN);
                if (bt) {
                    SetWindowTextW(bt, labels[i]);
                    ShowWindow(bt, SW_SHOW);
                }
                x += bw[i] + gap;
            }
            f->y += h;
            return;
        }
        int th = lines + pref_dip(p, 16);
        HWND st = pref_flow_text_at(f, left_text_id, ROW_TEXT, left_text, f->x, tw, y, th, lines);
        pref_look(st, LOOK_MUTED);
        if (st) {
            if (left_text)
                SetWindowTextW(st, left_text);
            ShowWindow(st, SW_SHOW);
        }
        cur_y = y + th;
    }
    int x = f->x, row_h = 0;
    for (int i = 0; i < count; i++) {
        if (x > f->x && x + bw[i] > f->x + f->w) {
            cur_y += row_h + gap;
            x = f->x;
            row_h = 0;
        }
        HWND bt = pref_flow_widget(f, ids[i], ROW_ACTION, labels[i], x, cur_y, bw[i], bh[i]);
        pref_look(bt, looks ? looks[i] : LOOK_PLAIN);
        if (bt) {
            SetWindowTextW(bt, labels[i]);
            ShowWindow(bt, SW_SHOW);
        }
        x += bw[i] + gap;
        row_h = MAXI(row_h, bh[i]);
    }
    f->y = cur_y + row_h + pref_dip(p, 9);
}

/* A quiet note under the card before it, on the canvas: status that comes and goes. */
void pref_flow_footnote(Flow *f, int id, int minimum)
{
    HWND p = f->page;
    int x = f->left + pref_dip(p, 16), w = MAXI(1, f->width - pref_dip(p, 32));
    WCHAR text[512];
    text[0] = 0;
    GetDlgItemTextW(p, id, text, COUNTOF(text));
    if (minimum == 0 && !*text) {
        HWND h = pref_flow_widget(f, id, ROW_TEXT, NULL, x, f->y, w, pref_dip(p, 18));
        pref_look(h, LOOK_MUTED);
        if (h)
            ShowWindow(h, SW_HIDE);
        return;
    }
    f->y -= pref_dip(p, 8);
    int h = MAXI(pref_dip(p, minimum), pref_flow_measured(f, text, w, g_pref_style.body) + 1);
    HWND fh = pref_flow_widget(f, id, ROW_TEXT, NULL, x, f->y, w, h);
    pref_look(fh, LOOK_MUTED);
    if (fh)
        ShowWindow(fh, SW_SHOW);
    f->y += h + pref_dip(p, 6);
}

/* A heading over a card, on the canvas: small, semibold and quiet. */
void pref_flow_head_help(Flow *f, const WCHAR *text, int hint)
{
    HWND p = f->page;
    int side = pref_dip(p, 20), x = f->left + pref_dip(p, 4),
        avail = MAXI(1, f->width - pref_dip(p, 4) - (hint ? side + pref_dip(p, 4) : 0));
    int width = hint ? MAXI(1, MINI(text_width(f, text, g_pref_style.heading) + 1, avail)) : avail;
    int lines = pref_flow_measured(f, text, width, g_pref_style.heading);
    f->y += pref_dip(p, 4);
    pref_look(pref_flow_widget(f, P_HEADING + f->serial++, ROW_HEAD, text, x, f->y, width, lines + 1), LOOK_MUTED);
    if (hint)
        pref_flow_widget(f, PREF_HELP + hint, ROW_ACTION, g_tr[hint], x + width + pref_dip(p, 4),
                         f->y + (lines - side) / 2, side, side);
    f->y += MAXI(lines, hint ? side : 0) + pref_dip(p, 7);
}

void pref_flow_head(Flow *f, const WCHAR *text)
{
    pref_flow_head_help(f, text, 0);
}

/* About: centered lines inside the card, below the icon. */
void pref_flow_about_line(Flow *f, int id, int kind, const WCHAR *text, int tint)
{
    HFONT font = kind == ROW_HEAD ? g_pref_style.heading : g_pref_style.body;
    int lines = pref_flow_measured(f, text, f->w, font);
    pref_look(pref_flow_widget(f, id, kind, text, f->x, f->y, f->w, lines + 1), tint);
    f->y += lines + pref_dip(f->page, 6);
}

/* Inside a card or on the canvas: what a control paints around itself. */
COLORREF pref_ground(HWND h)
{
    HWND parent = GetParent(h);
    for (int i = 0; parent && i < PG_COUNT; i++)
        if (g_pref.page[i] == parent) {
            RECT r;
            GetWindowRect(h, &r);
            MapWindowPoints(NULL, parent, (POINT *)&r, 2);
            POINT c = {(r.left + r.right) / 2, (r.top + r.bottom) / 2};
            for (int k = 0; k < g_pref_deck[i].cards; k++)
                if (PtInRect(&g_pref_deck[i].card[k], c))
                    return g_pref_style.card;
            return g_pref_style.paper;
        }
    return g_pref_style.rail;
}

/* The canvas, the cards with their hairlines and the wells of the text fields, composed
 * off screen for the part to be erased. */
void pref_paint_deck(HWND page, HDC dc)
{
    int which = -1;
    for (int i = 0; i < PG_COUNT; i++)
        if (g_pref.page[i] == page)
            which = i;
    RECT clip;
    int kind = GetClipBox(dc, &clip);
    if (kind == ERROR || kind == NULLREGION || IsRectEmpty(&clip))
        return;
    int w = clip.right - clip.left, h = clip.bottom - clip.top;
    BITMAPINFO bi = {.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB}};
    DWORD *bits = NULL;
    HDC mem = which >= 0 ? CreateCompatibleDC(dc) : NULL;
    HBITMAP bmp = mem ? CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0) : NULL;
    if (!bmp) {
        if (mem)
            DeleteDC(mem);
        FillRect(dc, &clip, g_pref_style.paper_brush);
        return;
    }
    HGDIOBJ old = SelectObject(mem, bmp);
    SetViewportOrgEx(mem, -clip.left, -clip.top, NULL);
    DWORD fill = pref_dib_color(g_pref_style.paper);
    for (size_t i = 0; i < (size_t)w * h; i++)
        bits[i] = fill;
    Pix saved = g_pref_style.pix;
    g_pref_style.pix = (Pix){bits, w, h, clip.left, clip.top};
    float radius = (float)pref_dip(page, 12), well = (float)pref_dip(page, 8);
    RECT r;
    for (int k = 0; k < g_pref_deck[which].cards; k++) {
        RECT c = g_pref_deck[which].card[k];
        if (!IntersectRect(&r, &c, &clip))
            continue;
        pref_px_round((float)c.left, (float)c.top, (float)c.right, (float)c.bottom, radius,
                      g_pref_style.high ? g_pref_style.ink : g_pref_style.line);
        pref_px_round(c.left + 1.f, c.top + 1.f, c.right - 1.f, c.bottom - 1.f, radius - 1.f, g_pref_style.card);
    }
    for (int k = 0; k < g_pref_deck[which].lines; k++) {
        RECT l = g_pref_deck[which].line[k];
        if (IntersectRect(&r, &l, &clip))
            pref_px_round((float)l.left, (float)l.top, (float)l.right, (float)l.bottom, 0.f, g_pref_style.hairline);
    }
    for (int k = 0; k < g_pref_deck[which].wells; k++) {
        const DeckWell *dw = &g_pref_deck[which].well[k];
        RECT l = dw->r;
        HWND eh = GetDlgItem(page, dw->id);
        if (!IntersectRect(&r, &l, &clip) || !eh || !IsWindowVisible(eh))
            continue;
        bool focused = !dw->readonly && GetFocus() == eh;
        bool err = !dw->readonly && g_pref_style.well_error == eh;
        bool hot = !dw->readonly && g_pref_style.well_hover == eh;
        COLORREF fill_c = g_pref_style.high ? g_pref_style.paper : g_pref_style.well;
        COLORREF border_c = g_pref_style.high ? g_pref_style.ink
                          : err               ? g_pref_style.danger
                          : focused           ? (g_pref_style.dark ? g_pref_style.sel_accent : g_pref_style.accent)
                          : hot ? pref_tone(g_pref_style.line, g_pref_style.ink, g_pref_style.dark ? 55 : 40)
                                : g_pref_style.line;
        pref_px_round((float)l.left, (float)l.top, (float)l.right, (float)l.bottom, well, border_c);
        float bw = (focused || err) && !g_pref_style.high ? MAXI(1.5f, pref_dip(page, 15) / 10.f) : 1.f;
        pref_px_round(l.left + bw, l.top + bw, l.right - bw, l.bottom - bw, MAXI(0.f, well - bw), fill_c);
        if (dw->icon > 0) {
            int side = pref_dip(page, 15);
            int ix = l.left + pref_dip(page, 10);
            RECT glyph = {ix, l.top, ix + side, l.bottom};
            COLORREF ic_c = g_pref_style.high ? g_pref_style.ink
                          : err               ? g_pref_style.danger
                          : focused           ? g_pref_style.sel_accent
                                              : g_pref_style.muted;
            pref_icon(glyph, dw->icon - 1, ic_c);
        }
    }
    RECT icon = g_pref_deck[which].icon;
    if (!IsRectEmpty(&icon) && IntersectRect(&r, &icon, &clip)) {
        int side = icon.right - icon.left;
        HICON app = (HICON)LoadImageW(g_pref.inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, side, side, LR_DEFAULTCOLOR);
        if (app) {
            GdiFlush();
            DrawIconEx(mem, icon.left, icon.top, app, side, side, 0, NULL, DI_NORMAL);
            DestroyIcon(app);
        }
    }
    GdiFlush();
    BitBlt(dc, clip.left, clip.top, w, h, mem, clip.left, clip.top, SRCCOPY);
    g_pref_style.pix = saved;
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
}
