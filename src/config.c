/* Settings file and hotkey names.
 * Mica.ini lives next to the exe and is only written from the preferences window;
 * without it everything uses the defaults. */
#include "config.h"
#include "lang.h"
#include "ov_layout.inc"

static const struct {
    const WCHAR *name;
    UINT vk;
} kKeys[] = {
    {L"PrtSc", VK_SNAPSHOT}, {L"PrintScreen", VK_SNAPSHOT}, {L"Print", VK_SNAPSHOT}, {L"Insert", VK_INSERT},
    {L"Ins", VK_INSERT},     {L"Delete", VK_DELETE},       {L"Del", VK_DELETE},     {L"Home", VK_HOME},
    {L"End", VK_END},        {L"PgUp", VK_PRIOR},          {L"PageUp", VK_PRIOR},   {L"PgDn", VK_NEXT},
    {L"PageDown", VK_NEXT},  {L"Pause", VK_PAUSE},         {L"ScrollLock", VK_SCROLL}, {L"Space", VK_SPACE},
    {L"Tab", VK_TAB},        {L"`", VK_OEM_3},             {L"Up", VK_UP},          {L"Down", VK_DOWN},
    {L"Left", VK_LEFT},      {L"Right", VK_RIGHT},
};

bool hotkey_parse(const WCHAR *s, UINT *mod, UINT *vk)
{
    *mod = *vk = 0;
    if (!*s || arg_eq(s, L"none") || arg_eq(s, L"off"))
        return true;
    WCHAR buf[64];
    lstrcpynW(buf, s, COUNTOF(buf));
    for (WCHAR *tok = buf, *next; tok; tok = next) {
        next = wcschr(tok, L'+');
        if (next)
            *next++ = 0;
        if (!*tok)
            return false;
        if (arg_eq(tok, L"ctrl") || arg_eq(tok, L"control"))
            *mod |= MOD_CONTROL;
        else if (arg_eq(tok, L"alt"))
            *mod |= MOD_ALT;
        else if (arg_eq(tok, L"shift"))
            *mod |= MOD_SHIFT;
        else if (arg_eq(tok, L"win"))
            *mod |= MOD_WIN;
        else if (*vk)
            return false; /* two keys */
        else if (!tok[1] && ((tok[0] >= L'a' && tok[0] <= L'z') || (tok[0] >= L'A' && tok[0] <= L'Z') ||
                             (tok[0] >= L'0' && tok[0] <= L'9')))
            *vk = (UINT)(tok[0] >= L'a' ? tok[0] - 32 : tok[0]);
        else if ((tok[0] == L'f' || tok[0] == L'F') && tok[1] >= L'1' && tok[1] <= L'9') {
            int n = 0;
            for (WCHAR *p = tok + 1; *p; p++) {
                if (*p < L'0' || *p > L'9')
                    return false;
                n = n * 10 + (*p - L'0');
            }
            if (n < 1 || n > 24)
                return false;
            *vk = VK_F1 + (UINT)n - 1;
        } else if ((tok[0] == L'n' || tok[0] == L'N') && !wcsncmp(tok + 1, L"um", 2) && tok[3] >= L'0' &&
                   tok[3] <= L'9' && !tok[4]) {
            *vk = VK_NUMPAD0 + (UINT)(tok[3] - L'0');
        } else {
            for (int i = 0; i < COUNTOF(kKeys) && !*vk; i++)
                if (arg_eq(tok, kKeys[i].name))
                    *vk = kKeys[i].vk;
            if (!*vk)
                return false;
        }
    }
    return *vk != 0;
}

void hotkey_format(UINT mod, UINT vk, WCHAR *out)
{
    out[0] = 0;
    if (!vk) {
        lstrcpyW(out, L"none");
        return;
    }
    if (mod & MOD_WIN) lstrcatW(out, L"Win+"); /* first, as Windows writes its own keys (Win+Shift+S) */
    if (mod & MOD_CONTROL) lstrcatW(out, L"Ctrl+");
    if (mod & MOD_ALT) lstrcatW(out, L"Alt+");
    if (mod & MOD_SHIFT) lstrcatW(out, L"Shift+");
    WCHAR k[16] = {0};
    if (vk >= VK_F1 && vk <= VK_F24)
        wsprintfW(k, L"F%u", vk - VK_F1 + 1);
    else if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9'))
        k[0] = (WCHAR)vk;
    else if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9)
        wsprintfW(k, L"Num%u", vk - VK_NUMPAD0);
    else
        for (int i = 0; i < COUNTOF(kKeys); i++)
            if (kKeys[i].vk == vk) {
                lstrcpyW(k, kKeys[i].name);
                break;
            }
    lstrcatW(out, k);
}

TbKey toolbar_action_default_key(int act)
{
    switch (act) {
    case TB_ACT_PIN:       return (TbKey){MOD_CONTROL, 'T'};
    case TB_ACT_SAVE:      return (TbKey){MOD_CONTROL, 'S'};
    case TB_ACT_TRANSLATE: return (TbKey){0, 0};
    case TB_ACT_OCR:       return (TbKey){MOD_CONTROL, 'O'};
    case TB_ACT_OCRCOPY:   return (TbKey){MOD_CONTROL | MOD_SHIFT, 'C'};
    case TB_ACT_LONG:      return (TbKey){MOD_CONTROL, 'L'};
    case TB_ACT_REC:       return (TbKey){MOD_CONTROL | MOD_SHIFT, 'R'};
    case TB_ACT_GIF:       return (TbKey){MOD_CONTROL | MOD_SHIFT, 'G'};
    case TB_ACT_PRIVACY:   return (TbKey){MOD_CONTROL | MOD_SHIFT, 'O'};
    default:               return (TbKey){0, 0};
    }
}

void toolbar_resolve_keys(const ToolbarLayout *layout, ToolbarKeys *out)
{
    memset(out, 0, sizeof *out);
    unsigned used_digits = 0; /* bit (digit - 1) for claimed Ctrl+1..9 */
    for (int act = 0; act < TB_ACT_COUNT; act++) {
        TbKey k = layout->action_key[act];
        out->action[act] = k;
        if (k.mod == MOD_CONTROL && k.vk >= '1' && k.vk <= '9')
            used_digits |= 1u << (k.vk - '1');
    }
    for (int tool = T_RECT; tool <= T_LAST; tool++) {
        unsigned bit = 1u << tool;
        if (layout->tool_key_custom & bit) {
            TbKey k = layout->tool_key[tool];
            out->tool[tool] = k;
            if ((layout->enabled & bit) && k.mod == MOD_CONTROL && k.vk >= '1' && k.vk <= '9')
                used_digits |= 1u << (k.vk - '1');
        }
    }
    int next_digit = 0;
    for (int i = 0; i < T_LAST; i++) {
        int tool = layout->order[i];
        if (tool < T_RECT || tool > T_LAST)
            continue;
        unsigned bit = 1u << tool;
        if (!(layout->enabled & bit) || (layout->tool_key_custom & bit))
            continue;
        while (next_digit < 9 && (used_digits & (1u << next_digit)))
            next_digit++;
        if (next_digit >= 9)
            break;
        out->tool[tool] = (TbKey){MOD_CONTROL, (uint8_t)('1' + next_digit)};
        out->tool_auto |= bit;
        used_digits |= 1u << next_digit;
        next_digit++;
    }
}

uint64_t toolbar_pack_key(bool actions, int item, bool custom, TbKey key)
{
    return (actions ? 1ULL : 0ULL) | (((uint64_t)(item & 31)) << 1) | (custom ? (1ULL << 6) : 0ULL) |
           (((uint64_t)(key.mod & 15)) << 7) | (((uint64_t)key.vk) << 11);
}

bool toolbar_unpack_key(ToolbarLayout *layout, uint64_t packed)
{
    bool actions = (packed & 1ULL) != 0;
    int item = (int)((packed >> 1) & 31ULL);
    bool custom = ((packed >> 6) & 1ULL) != 0;
    TbKey key = {(uint8_t)((packed >> 7) & 15ULL), (uint8_t)((packed >> 11) & 255ULL)};
    if (actions) {
        if (item < 0 || item >= TB_ACT_COUNT)
            return false;
        if (custom) {
            layout->action_key[item] = key;
            layout->action_key_custom |= 1u << item;
        } else {
            layout->action_key[item] = toolbar_action_default_key(item);
            layout->action_key_custom &= ~(1u << item);
        }
        return true;
    }
    if (item < T_RECT || item > T_LAST)
        return false;
    if (custom) {
        layout->tool_key[item] = key;
        layout->tool_key_custom |= 1u << item;
    } else {
        layout->tool_key[item] = (TbKey){0, 0};
        layout->tool_key_custom &= ~(1u << item);
    }
    return true;
}

static const struct {
    int min, max, def;
} kAnnoSizes[ANNO_SZ_COUNT] = {
    [ANNO_SZ_STROKE] = {1, 30, 4},
    [ANNO_SZ_MARKER] = {4, 60, 16},
    [ANNO_SZ_MOSAIC] = {3, 40, 10},
    [ANNO_SZ_TEXT]   = {10, 72, 24},
    [ANNO_SZ_NUMBER] = {8, 32, 13},
    [ANNO_SZ_LENS]   = {2, 6, 3},
};
_Static_assert(COUNTOF(kAnnoSizes) == ANNO_SZ_COUNT, "annotation size specs");

static void sanitize_font_face(WCHAR face[LF_FACESIZE])
{
    const WCHAR *in = face;
    while (*in == L' ' || *in == L'\t')
        in++;
    int len = lstrlenW(in);
    while (len > 0 && (in[len - 1] == L' ' || in[len - 1] == L'\t'))
        len--;
    if (len <= 0 || len >= LF_FACESIZE || in[0] == L'@') {
        face[0] = 0;
        return;
    }
    for (int i = 0; i < len; i++) {
        if (in[i] < 0x20 || in[i] == 0x7F) {
            face[0] = 0;
            return;
        }
    }
    if (in != face)
        memmove(face, in, (size_t)len * sizeof(WCHAR));
    face[len] = 0;
}

static const uint32_t kDefaultPalette[ANNO_PALETTE_DEF] = {
    0xEF4444u, 0xF59E0Bu, 0x16A34Au, 0x2563EBu, 0x7C3AEDu, 0x0F172Au, 0xFFFFFFu, 0x06B6D4u,
};
static const uint32_t kDefaultMarkerPalette[ANNO_PALETTE_MARKER_DEF] = {
    0xFFFF00u, 0x55FF7Fu, 0xFFAA00u, 0x55FFFFu, 0xAAAAFFu, 0xFFAAFFu,
};

void config_anno_palette_defaults(AnnoPrefs *p)
{
    if (!p)
        return;
    memset(p->palette, 0, sizeof p->palette);
    memcpy(p->palette, kDefaultPalette, sizeof kDefaultPalette);
    p->palette_count = ANNO_PALETTE_DEF;
    memset(p->marker_palette, 0, sizeof p->marker_palette);
    memcpy(p->marker_palette, kDefaultMarkerPalette, sizeof kDefaultMarkerPalette);
    p->marker_palette_count = ANNO_PALETTE_MARKER_DEF;
}

static void sanitize_anno_prefs(AnnoPrefs *p)
{
    p->same_color = !!p->same_color;
    p->reedit = CLAMPI(p->reedit, 0, ANNO_REEDIT_COUNT - 1);
    p->quick_mark = CLAMPI(p->quick_mark, 0, ANNO_QUICK_COUNT - 1);
    p->pen_cursor = CLAMPI(p->pen_cursor, 0, ANNO_CUR_COUNT - 1);
    p->pin_remember_tool = !!p->pin_remember_tool;
    p->capture_remember_tool = !!p->capture_remember_tool;
    p->clip_selection = !!p->clip_selection;
    if (p->palette_count < ANNO_PALETTE_MIN || p->palette_count > ANNO_PALETTE_MAX) {
        memset(p->palette, 0, sizeof p->palette);
        memcpy(p->palette, kDefaultPalette, sizeof kDefaultPalette);
        p->palette_count = ANNO_PALETTE_DEF;
    } else {
        for (int i = 0; i < p->palette_count; i++)
            p->palette[i] &= 0xFFFFFFu;
        for (int i = p->palette_count; i < ANNO_PALETTE_MAX; i++)
            p->palette[i] = 0;
    }
    if (p->marker_palette_count < ANNO_PALETTE_MIN || p->marker_palette_count > ANNO_PALETTE_MAX) {
        memset(p->marker_palette, 0, sizeof p->marker_palette);
        memcpy(p->marker_palette, kDefaultMarkerPalette, sizeof kDefaultMarkerPalette);
        p->marker_palette_count = ANNO_PALETTE_MARKER_DEF;
    } else {
        for (int i = 0; i < p->marker_palette_count; i++)
            p->marker_palette[i] &= 0xFFFFFFu;
        for (int i = p->marker_palette_count; i < ANNO_PALETTE_MAX; i++)
            p->marker_palette[i] = 0;
    }
}

static void sanitize_anno_style(AnnoStyle *a, int palette_count)
{
    if (palette_count < ANNO_PALETTE_MIN || palette_count > ANNO_PALETTE_MAX)
        palette_count = ANNO_PALETTE_DEF;
    for (int i = 0; i < ANNO_SZ_COUNT; i++)
        a->size[i] = CLAMPI(a->size[i], kAnnoSizes[i].min, kAnnoSizes[i].max);
    if (a->color_idx < 0 || a->color_idx >= palette_count)
        a->color_idx = -1;
    a->custom_color &= 0xFFFFFFu;
    a->fill = CLAMPI(a->fill, 0, SHAPE_GRADIENT);
    a->mosaic = CLAMPI(a->mosaic, 0, MOSAIC_BRUSH);
    int head = (a->stroke & STROKE_HEAD_MASK) >> STROKE_HEAD_SHIFT;
    if (head < 0 || head >= ARROW_HEAD_COUNT)
        head = ARROW_HEAD_TRIANGLE;
    a->stroke = (a->stroke & (STROKE_DASHED | STROKE_GRADIENT)) | (head << STROKE_HEAD_SHIFT);
    a->highlight = !!a->highlight;
    a->number_style = CLAMPI(a->number_style, NUM_STYLE_PLAIN, NUM_STYLE_CARD);
    a->text_style &= TEXT_STYLE_MASK;
    if (a->number_text_color < 0 || a->number_text_color > 0xFFFFFF)
        a->number_text_color = -1;
    sanitize_font_face(a->text_font);
    a->tool_color_set &= ((1u << T_COUNT) - 2u);
    for (int t = 0; t < T_COUNT; t++) {
        if (a->tool_color_set & (1u << t))
            a->tool_color[t] &= 0xFFFFFFu;
        else
            a->tool_color[t] = 0;
    }
    a->marker_color &= 0xFFFFFFu;
    if (a->last_tool < T_RECT || a->last_tool > T_LAST)
        a->last_tool = T_NONE;
}

static WCHAR *trim_ws(WCHAR *s)
{
    while (*s == L' ' || *s == L'\t')
        s++;
    int n = lstrlenW(s);
    while (n > 0 && (s[n - 1] == L' ' || s[n - 1] == L'\t'))
        s[--n] = 0;
    return s;
}

static void load_anno_sizes(AnnoStyle *a, const WCHAR *path)
{
    WCHAR buf[128];
    DWORD n = GetPrivateProfileStringW(L"Mica", L"anno_sizes", L"", buf, COUNTOF(buf), path);
    if (!n || n == COUNTOF(buf) - 1)
        return;
    int i = 0;
    for (WCHAR *tok = buf, *next; tok && i < ANNO_SZ_COUNT; tok = next, i++) {
        next = wcschr(tok, L',');
        if (next)
            *next++ = 0;
        WCHAR *p = trim_ws(tok);
        if (!*p)
            continue;
        int val = 0;
        bool ok = true;
        for (; *p; p++) {
            if (*p < L'0' || *p > L'9') {
                ok = false;
                break;
            }
            val = val * 10 + (*p - L'0');
            if (val > 1000)
                val = 1000;
        }
        if (ok)
            a->size[i] = CLAMPI(val, kAnnoSizes[i].min, kAnnoSizes[i].max);
    }
}

void config_defaults(Config *c)
{
    memset(c, 0, sizeof *c);
    hotkey_parse(L"F1", &c->mod[HK_CAPTURE], &c->vk[HK_CAPTURE]);
    hotkey_parse(L"Shift+F1", &c->mod[HK_QUICK], &c->vk[HK_QUICK]);
    hotkey_parse(L"Alt+F1", &c->mod[HK_DELAY], &c->vk[HK_DELAY]);
    hotkey_parse(L"F3", &c->mod[HK_PIN], &c->vk[HK_PIN]);
    hotkey_parse(L"Shift+F3", &c->mod[HK_TOGGLE], &c->vk[HK_TOGGLE]);
    hotkey_parse(L"F4", &c->mod[HK_OCR], &c->vk[HK_OCR]);
    hotkey_parse(L"Shift+F4", &c->mod[HK_OCRCOPY], &c->vk[HK_OCRCOPY]);
    hotkey_parse(L"Alt+F3", &c->mod[HK_SHELF_TOGGLE], &c->vk[HK_SHELF_TOGGLE]);
    hotkey_parse(L"Alt+Shift+F3", &c->mod[HK_SHELF_ADD], &c->vk[HK_SHELF_ADD]);
    for (int tool = T_RECT; tool <= T_LAST; tool++) {
        c->toolbar.order[tool - T_RECT] = (uint8_t)tool;
        c->toolbar.enabled |= 1u << tool;
        if (tool >= T_NUMBER)
            c->toolbar.folded |= 1u << tool;
    }
    for (int act = 0; act < TB_ACT_COUNT; act++) {
        c->toolbar.action_order[act] = (uint8_t)act;
        c->toolbar.action_enabled |= 1u << act;
        c->toolbar.action_key[act] = toolbar_action_default_key(act);
    }
    c->toolbar.action_folded = (1u << TB_ACT_TRANSLATE) | (1u << TB_ACT_OCRCOPY) | (1u << TB_ACT_GIF);
    c->toolbar.fold = true;
    c->anno_prefs.same_color = true;
    c->anno_prefs.reedit = ANNO_REEDIT_ON;
    c->anno_prefs.quick_mark = ANNO_QUICK_ON;
    c->anno_prefs.pen_cursor = ANNO_CUR_CROSS_DOT;
    c->anno_prefs.pin_remember_tool = false;
    c->anno_prefs.capture_remember_tool = false;
    c->anno_prefs.clip_selection = true;
    config_anno_palette_defaults(&c->anno_prefs);
    for (int i = 0; i < ANNO_SZ_COUNT; i++)
        c->anno.size[i] = kAnnoSizes[i].def;
    c->anno.color_idx = 0;
    c->anno.custom_color = 0x2563EB;
    c->anno.fill = 0;
    c->anno.stroke = 0;
    c->anno.mosaic = 0;
    c->anno.highlight = false;
    c->anno.number_style = NUM_STYLE_OUTLINE;
    c->anno.text_style = 0;
    c->anno.number_text_color = -1;
    c->anno.text_font[0] = 0;
    c->anno.tool_color_set = 0;
    c->anno.marker_color = kDefaultMarkerPalette[0];
    c->anno.last_tool = T_NONE;
    c->ui_font[0] = 0;
    c->tray = true;
    c->pin_top = true;
    c->pin_frame = true;
    c->pin_text = true;
    c->shelf_enabled = true;
    c->shelf_auto_capture = false;
    c->shelf_max_items = 24;
    c->auto_update = true;
    c->auto_install = true;
    c->skip_update[0] = 0;
    c->exit_ask = true;
    c->cli_capture = true;
    c->open_capture_hotkeys = true;
    c->color_hex = true;
    c->cross_color = 0x00D6F5;
    c->detect = DETECT_ELEMENTS;
    c->capture_delay = 3;
    c->rec_format = REC_FMT_MP4;
    c->rec_fps = 30;
    c->rec_countdown = 3;
    c->rec_cursor = true;
    c->rec_click_fx = false;
    c->rec_audio = REC_AUD_OFF;
}

void config_path(WCHAR *out, int cap) { ini_path(out, cap); }

void config_log_path(WCHAR *out, int cap)
{
    if (!out || cap <= 0)
        return;
    out[0] = 0;
    config_path(out, cap);
    if (!out[0])
        return;
    WCHAR *sl = wcsrchr(out, L'\\');
    static const WCHAR kLogName[] = L"Mica.log";
    int base = sl ? (int)(sl - out + 1) : 0;
    if (base + COUNTOF(kLogName) > cap) {
        out[0] = 0;
        return;
    }
    lstrcpyW(out + base, kLogName);
}

bool config_default_dir(bool record, bool make, WCHAR *dir)
{
    typedef HRESULT(WINAPI * GetKnown)(REFGUID, DWORD, HANDLE, PWSTR *);
    typedef void(WINAPI * FreeTask)(void *);
    static const GUID downloads = {0x374de290, 0x123f, 0x4565, {0x91, 0x64, 0x39, 0xc4, 0x92, 0x5e, 0x46, 0x7b}};
    HMODULE shell = LoadLibraryW(L"shell32.dll"), ole = LoadLibraryW(L"ole32.dll");
    GetKnown get = shell ? (GetKnown)(void *)GetProcAddress(shell, "SHGetKnownFolderPath") : NULL;
    FreeTask free_task = ole ? (FreeTask)(void *)GetProcAddress(ole, "CoTaskMemFree") : NULL;
    PWSTR known = NULL;
    dir[0] = 0;
    if (!get || !free_task || FAILED(get(&downloads, 0, NULL, &known)) || !known)
        return false;
    int n = lstrlenW(known);
    bool ok = n + 32 < MAX_PATH;
    if (ok) {
        wsprintfW(dir, L"%s\\Mica", known);
        if (make)
            CreateDirectoryW(dir, NULL);
        lstrcatW(dir, record ? L"\\Recordings" : L"\\Screenshots");
        if (make)
            CreateDirectoryW(dir, NULL);
    }
    free_task(known);
    return ok;
}

static const WCHAR *kHkKeys[HK_COUNT] = {
    [HK_CAPTURE] = L"hotkey",
    [HK_COPY] = L"copy_hotkey",
    [HK_QUICK] = L"quick_hotkey",
    [HK_DELAY] = L"delay_hotkey",
    [HK_PIN] = L"pin_hotkey",
    [HK_TOGGLE] = L"toggle_hotkey",
    [HK_PICK] = L"pick_hotkey",
    [HK_RECORD] = L"record_hotkey",
    [HK_OCR] = L"ocr_hotkey",
    [HK_OCRCOPY] = L"ocr_copy_hotkey",
    [HK_TRANSLATE] = L"translate_hotkey",
    [HK_TRANSLATE_CLIP] = L"translate_clipboard_hotkey",
    [HK_TRANSLATE_CAPTURE] = L"translate_capture_hotkey",
    [HK_SHELF_TOGGLE] = L"shelf_toggle_hotkey",
    [HK_SHELF_ADD] = L"shelf_add_hotkey",
};
static const WCHAR *kThemes[] = {L"auto", L"light", L"dark"}; /* by THEME_* */
static const WCHAR *kDetects[] = {L"controls", L"windows", L"elements"}; /* by DETECT_* */
static const WCHAR *kRecFormats[] = {L"mp4", L"gif"}; /* by REC_FMT_* */
static const WCHAR *kRecAudios[] = {L"off", L"system", L"mic", L"both"}; /* by REC_AUD_* */
static const WCHAR *kAnnoReedits[ANNO_REEDIT_COUNT] = {L"on", L"off", L"never", L"text_only"}; /* by ANNO_REEDIT_* */
static const WCHAR *kAnnoQuicks[ANNO_QUICK_COUNT] = {L"on", L"off"}; /* by ANNO_QUICK_* */
static const WCHAR *kAnnoCursors[ANNO_CUR_COUNT] = {L"cross_dot", L"cross", L"dot"}; /* by ANNO_CUR_* */
/* the file names: two or more of y M d H m s in a row stand for that part of the time */
static const WCHAR *kNames[NAME_COUNT] = {L"Mica_yyyy-MM-dd_HH-mm-ss",   L"Mica_yyyyMMdd_HHmmss",
                                          L"Screenshot_yyyy-MM-dd_HH-mm-ss", L"Screenshot_yyyyMMdd_HHmmss",
                                          L"yyyy-MM-dd_HH-mm-ss",            L"yyyyMMdd_HHmmss",
                                          L"yyyyMMddHHmmss"};

int name_app(const WCHAR *app, WCHAR *out)
{
    WCHAR *o = out;
    bool gap = false;
    int n = app ? lstrlenW(app) : 0;
    if (n > 4 && !lstrcmpiW(app + n - 4, L".exe"))
        n -= 4;
    for (int i = 0; i < n && o - out < APP_CAP; i++) {
        WCHAR c = app[i];
        if (c < L' ' || wcschr(L"<>:\"/\\|?*", c) || (o == out && c == L'.'))
            continue;
        if (c == L' ' || c == 0xa0 || c == 0x3000 || (c >= 0x2000 && c <= 0x200a)) { /* the spaces of Unicode */
            gap = o > out;
            continue;
        }
        if (gap)
            *o++ = L' ', gap = false;
        if (o - out < APP_CAP)
            *o++ = c;
    }
    if (o - out == APP_CAP && IS_HIGH_SURROGATE(o[-1])) /* half a character */
        o--;
    while (o > out && (o[-1] == L' ' || o[-1] == L'.'))
        o--;
    return (int)(o - out);
}

int name_format(int name, const SYSTEMTIME *t, const WCHAR *app, WCHAR *out)
{
    static const WCHAR letter[] = L"yMdHms";
    static const uint8_t part[] = {0, 1, 3, 4, 5, 6}; /* that WORD of a SYSTEMTIME */
    WCHAR *o = out + name_app(app, out);
    if (o > out)
        *o++ = L'_';
    for (const WCHAR *p = kNames[name]; *p;) {
        const WCHAR *l = wcschr(letter, *p);
        int n = 1;
        while (p[n] == *p)
            n++;
        if (!l || n < 2) {
            *o++ = *p++;
            continue;
        }
        unsigned v = ((const WORD *)t)[part[l - letter]];
        for (int d = n; d--; v /= 10)
            o[d] = (WCHAR)(L'0' + v % 10);
        o += n, p += n;
    }
    *o = 0;
    return (int)(o - out);
}

/* The file's text and a 0 after it (mem_alloc gives zeros); NULL or empty when it cannot be read. */
static char *ini_text(const WCHAR *path)
{
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return NULL;
    DWORD size = GetFileSize(f, NULL), n = 0;
    char *text = size < 1 << 20 ? mem_alloc(size + 1) : NULL;
    if (text && !ReadFile(f, text, size, &n, NULL))
        text[0] = 0;
    CloseHandle(f);
    return text;
}

/* A value that may be any text (a folder's name). The file is UTF-8, which the profile
 * functions read as the ANSI code page: fine for the keys and values in ASCII, not for this. */
static void ini_utf8(const char *text, const char *key, WCHAR *out, int cap)
{
    out[0] = 0;
    int klen = lstrlenA(key);
    for (const char *p = text; p && *p;) {
        const char *end = p;
        while (*end && *end != '\n')
            end++;
        const char *next = *end ? end + 1 : end, *v = p + klen;
        while (end > p && (end[-1] == '\r' || end[-1] == ' ' || end[-1] == '\t'))
            end--;
        if (end - p > klen && CompareStringA(LOCALE_INVARIANT, NORM_IGNORECASE, p, klen, key, klen) == CSTR_EQUAL) {
            while (v < end && (*v == ' ' || *v == '\t'))
                v++;
            if (v < end && *v == '=') {
                for (v++; v < end && (*v == ' ' || *v == '\t'); v++) {
                }
                int w = MultiByteToWideChar(CP_UTF8, 0, v, (int)(end - v), out, cap - 1);
                out[w > 0 ? w : 0] = 0;
            }
        }
        p = next;
    }
}

/* which of the n words of k the setting key holds: dflt when missing or unrecognized */
static int ini_pick(const WCHAR *path, const WCHAR *key, const WCHAR *const *k, int n, int dflt)
{
    WCHAR v[64];
    GetPrivateProfileStringW(L"Mica", key, k[dflt], v, COUNTOF(v), path);
    for (int i = 0; i < n; i++)
        if (arg_eq(v, k[i]))
            return i;
    return dflt;
}

static int hex_value(WCHAR c)
{
    if (c >= L'0' && c <= L'9')
        return c - L'0';
    if (c >= L'a' && c <= L'f')
        return c - L'a' + 10;
    if (c >= L'A' && c <= L'F')
        return c - L'A' + 10;
    return -1;
}

/* RRGGBB, with an optional # or 0x in front. Anything else keeps the default. */
static uint32_t color_value(const WCHAR *s, uint32_t dflt)
{
    while (*s == L' ' || *s == L'\t')
        s++;
    if (*s == L'#')
        s++;
    else if (s[0] == L'0' && (s[1] == L'x' || s[1] == L'X'))
        s += 2;
    uint32_t v = 0;
    int n = 0;
    for (; n < 6 && s[n]; n++) {
        int d = hex_value(s[n]);
        if (d < 0)
            return dflt;
        v = (v << 4) | (uint32_t)d;
    }
    if (n != 6 || (s[6] && s[6] != L' ' && s[6] != L'\t'))
        return dflt;
    return v;
}

static void sanitize_tag(WCHAR *dst, int cap, const WCHAR *src)
{
    dst[0] = 0;
    if (!src || !*src)
        return;
    int len = lstrlenW(src);
    if (len >= cap)
        return;
    for (int i = 0; i < len; i++) {
        WCHAR c = src[i];
        bool ok = (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') ||
                  c == L'.' || c == L'-' || c == L'_';
        if (!ok)
            return;
    }
    lstrcpyW(dst, src);
}

/* The INI stores stable names in display order; a minus sign disables that tool.
 * Ignore unknown/repeated names. Tools absent from an older list follow in default order. */
static const WCHAR *const toolbar_names[] = {
    [T_RECT] = L"rect", [T_ELLIPSE] = L"ellipse", [T_LINE] = L"line", [T_ARROW] = L"arrow",
    [T_PEN] = L"pen", [T_MARKER] = L"marker", [T_MOSAIC] = L"mosaic", [T_TEXT] = L"text",
    [T_NUMBER] = L"number", [T_SPOT] = L"spotlight", [T_LENS] = L"magnifier"
};
_Static_assert(COUNTOF(toolbar_names) == T_COUNT, "toolbar names");

static void load_toolbar(ToolbarLayout *layout, const WCHAR *path)
{
    WCHAR list[256];
    DWORD n = GetPrivateProfileStringW(L"Mica", L"toolbar_tools", L"", list, COUNTOF(list), path);
    if (!n || n == COUNTOF(list) - 1)
        return;
    unsigned seen = 0;
    int count = 0;
    for (WCHAR *name = list, *next; name; name = next) {
        next = wcschr(name, L',');
        if (next)
            *next++ = 0;
        bool off = *name == L'-';
        for (int tool = T_RECT; tool <= T_LAST; tool++) {
            unsigned bit = 1u << tool;
            if (!(seen & bit) && arg_eq(name + off, toolbar_names[tool])) {
                seen |= bit;
                layout->order[count++] = (uint8_t)tool;
                if (off)
                    layout->enabled &= ~bit;
                break;
            }
        }
    }
    for (int tool = T_RECT; tool <= T_LAST; tool++)
        if (!(seen & (1u << tool)))
            layout->order[count++] = (uint8_t)tool;
}

static const WCHAR *const toolbar_action_names[TB_ACT_COUNT] = {
    [TB_ACT_PIN] = L"pin",         [TB_ACT_SAVE] = L"save",       [TB_ACT_TRANSLATE] = L"translate",
    [TB_ACT_OCR] = L"ocr",         [TB_ACT_OCRCOPY] = L"ocrcopy", [TB_ACT_LONG] = L"long",
    [TB_ACT_REC] = L"rec",         [TB_ACT_GIF] = L"gif",         [TB_ACT_PRIVACY] = L"privacy",
};

static void load_toolbar_actions(ToolbarLayout *layout, const WCHAR *path)
{
    WCHAR list[256];
    DWORD n = GetPrivateProfileStringW(L"Mica", L"toolbar_actions", L"", list, COUNTOF(list), path);
    if (!n || n == COUNTOF(list) - 1)
        return;
    unsigned seen = 0;
    int count = 0;
    for (WCHAR *name = list, *next; name; name = next) {
        next = wcschr(name, L',');
        if (next)
            *next++ = 0;
        bool off = *name == L'-';
        for (int act = 0; act < TB_ACT_COUNT; act++) {
            unsigned bit = 1u << act;
            if (!(seen & bit) && arg_eq(name + off, toolbar_action_names[act])) {
                seen |= bit;
                layout->action_order[count++] = (uint8_t)act;
                if (off)
                    layout->action_enabled &= ~bit;
                break;
            }
        }
    }
    for (int act = 0; act < TB_ACT_COUNT; act++)
        if (!(seen & (1u << act)))
            layout->action_order[count++] = (uint8_t)act;
}

static void load_toolbar_more(unsigned *mask, const WCHAR *key, const WCHAR *const *names, int first, int last,
                              const WCHAR *path)
{
    WCHAR list[256];
    DWORD n = GetPrivateProfileStringW(L"Mica", key, L"\x1F", list, COUNTOF(list), path);
    if (list[0] == 0x1F || n == COUNTOF(list) - 1)
        return;
    *mask = 0;
    for (WCHAR *name = list, *next; name; name = next) {
        next = wcschr(name, L',');
        if (next)
            *next++ = 0;
        for (int id = first; id <= last; id++) {
            if (arg_eq(name, names[id])) {
                *mask |= 1u << id;
                break;
            }
        }
    }
}

static void save_toolbar_more(Str *s, const WCHAR *prefix, const WCHAR *const *names, int first, int last,
                              unsigned mask)
{
    str_add(s, prefix);
    bool sep = false;
    for (int id = first; id <= last; id++) {
        if (!(mask & (1u << id)))
            continue;
        if (sep)
            str_add(s, L",");
        sep = true;
        str_add(s, names[id]);
    }
    str_add(s, L"\r\n");
}

static void load_toolbar_keys(TbKey *keys, unsigned *custom_mask, const WCHAR *key, const WCHAR *const *names,
                              int first, int last, const WCHAR *path)
{
    WCHAR list[512];
    DWORD n = GetPrivateProfileStringW(L"Mica", key, L"", list, COUNTOF(list), path);
    if (!n || n == COUNTOF(list) - 1)
        return;
    for (WCHAR *entry = list, *next; entry; entry = next) {
        next = wcschr(entry, L',');
        if (next)
            *next++ = 0;
        WCHAR *eq = wcschr(entry, L'=');
        if (!eq)
            continue;
        *eq++ = 0;
        WCHAR *name = trim_ws(entry);
        WCHAR *val = trim_ws(eq);
        UINT mod = 0, vk = 0;
        if (!hotkey_parse(val, &mod, &vk) || vk > 0xFFu || mod > 0x0Fu)
            continue;
        for (int id = first; id <= last; id++) {
            if (arg_eq(name, names[id])) {
                keys[id] = (TbKey){(uint8_t)mod, (uint8_t)vk};
                *custom_mask |= 1u << id;
                break;
            }
        }
    }
}

static void save_toolbar_keys(Str *s, const WCHAR *prefix, const WCHAR *const *names, int first, int last,
                              const TbKey *keys, unsigned custom_mask)
{
    if (!custom_mask)
        return;
    str_add(s, prefix);
    bool sep = false;
    for (int id = first; id <= last; id++) {
        if (!(custom_mask & (1u << id)))
            continue;
        WCHAR k[40];
        hotkey_format(keys[id].mod, keys[id].vk, k);
        if (sep)
            str_add(s, L",");
        sep = true;
        str_addf(s, L"%s=%s", names[id], k);
    }
    str_add(s, L"\r\n");
}

static bool load_anno_palette(const WCHAR *key, uint32_t *out, int *out_count, const WCHAR *path)
{
    WCHAR buf[256];
    GetPrivateProfileStringW(L"Mica", key, L"\x1F", buf, COUNTOF(buf), path);
    if (buf[0] == 0x1F)
        return false;
    uint32_t parsed[ANNO_PALETTE_MAX];
    int cnt = 0;
    for (WCHAR *tok = buf, *next; tok && cnt < ANNO_PALETTE_MAX; tok = next) {
        next = wcschr(tok, L',');
        if (next)
            *next++ = 0;
        WCHAR *p = trim_ws(tok);
        if (!*p)
            continue;
        uint32_t col = color_value(p, 0xFFFFFFFFu);
        if (col <= 0xFFFFFFu)
            parsed[cnt++] = col;
    }
    if (cnt < ANNO_PALETTE_MIN)
        return false;
    memset(out, 0, ANNO_PALETTE_MAX * sizeof *out);
    memcpy(out, parsed, (size_t)cnt * sizeof *out);
    *out_count = cnt;
    return true;
}

static void save_anno_palette(Str *s, const WCHAR *prefix, const uint32_t *colors, int count)
{
    str_add(s, prefix);
    for (int i = 0; i < count && i < ANNO_PALETTE_MAX; i++) {
        WCHAR hex[16];
        if (i)
            str_add(s, L",");
        wsprintfW(hex, L"%06X", (unsigned)(colors[i] & 0xFFFFFFu));
        str_add(s, hex);
    }
}

static void load_anno_tool_colors(AnnoStyle *a, const WCHAR *path)
{
    WCHAR list[256];
    DWORD n = GetPrivateProfileStringW(L"Mica", L"anno_tool_colors", L"", list, COUNTOF(list), path);
    if (!n || n == COUNTOF(list) - 1)
        return;
    for (WCHAR *entry = list, *next; entry; entry = next) {
        next = wcschr(entry, L',');
        if (next)
            *next++ = 0;
        WCHAR *eq = wcschr(entry, L'=');
        if (!eq)
            continue;
        *eq++ = 0;
        WCHAR *name = trim_ws(entry);
        WCHAR *val = trim_ws(eq);
        uint32_t col = color_value(val, 0xFFFFFFFFu);
        if (col > 0xFFFFFFu)
            continue;
        for (int tool = T_RECT; tool <= T_LAST; tool++) {
            if (arg_eq(name, toolbar_names[tool])) {
                a->tool_color[tool] = col;
                a->tool_color_set |= 1u << tool;
                break;
            }
        }
    }
}

static void save_anno_tool_colors(Str *s, const AnnoStyle *a)
{
    if (!a->tool_color_set)
        return;
    str_add(s, L"\r\nanno_tool_colors=");
    bool sep = false;
    for (int tool = T_RECT; tool <= T_LAST; tool++) {
        if (!(a->tool_color_set & (1u << tool)))
            continue;
        WCHAR hex[16];
        wsprintfW(hex, L"%06X", (unsigned)(a->tool_color[tool] & 0xFFFFFFu));
        if (sep)
            str_add(s, L",");
        sep = true;
        str_add(s, toolbar_names[tool]);
        str_add(s, L"=");
        str_add(s, hex);
    }
}

bool config_load(Config *c)
{
    config_defaults(c);
    WCHAR path[MAX_PATH];
    config_path(path, MAX_PATH);
    if (!path[0] || GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES)
        return false;
    WCHAR v[64];
    for (int id = 1; id < HK_COUNT; id++) {
        UINT mod, vk;
        GetPrivateProfileStringW(L"Mica", kHkKeys[id], L"\x1F", v, COUNTOF(v), path);
        if (v[0] != 0x1F && hotkey_parse(v, &mod, &vk)) { /* a bad value keeps the default */
            c->mod[id] = mod;
            c->vk[id] = vk;
        }
    }
    GetPrivateProfileStringW(L"Mica", L"capture", L"dxgi", v, COUNTOF(v), path);
    c->gdi = arg_eq(v, L"gdi");
    load_toolbar(&c->toolbar, path);
    load_toolbar_actions(&c->toolbar, path);
    load_toolbar_more(&c->toolbar.folded, L"toolbar_tools_more", toolbar_names, T_RECT, T_LAST, path);
    load_toolbar_more(&c->toolbar.action_folded, L"toolbar_actions_more", toolbar_action_names, 0, TB_ACT_COUNT - 1,
                      path);
    c->toolbar.fold = GetPrivateProfileIntW(L"Mica", L"toolbar_fold", 1, path) != 0;
    load_toolbar_keys(c->toolbar.tool_key, &c->toolbar.tool_key_custom, L"toolbar_tool_keys", toolbar_names,
                      T_RECT, T_LAST, path);
    load_toolbar_keys(c->toolbar.action_key, &c->toolbar.action_key_custom, L"toolbar_action_keys",
                      toolbar_action_names, 0, TB_ACT_COUNT - 1, path);
    c->ocr_small = GetPrivateProfileIntW(L"Mica", L"ocr_small", 0, path) == 1;
    c->privacy_whole_line = GetPrivateProfileIntW(L"Mica", L"privacy_whole_line", 0, path) == 1;
    c->tray = GetPrivateProfileIntW(L"Mica", L"tray", 1, path) != 0;
    c->pin_top = GetPrivateProfileIntW(L"Mica", L"pin_top", 1, path) != 0;
    c->pin_frame = GetPrivateProfileIntW(L"Mica", L"pin_frame", 1, path) != 0;
    c->pin_text = GetPrivateProfileIntW(L"Mica", L"pin_text", 1, path) != 0;
    c->shelf_enabled = GetPrivateProfileIntW(L"Mica", L"shelf_enabled", 1, path) != 0;
    c->shelf_auto_capture = GetPrivateProfileIntW(L"Mica", L"shelf_auto_capture", 0, path) != 0;
    int smax = (int)GetPrivateProfileIntW(L"Mica", L"shelf_max_items", 24, path);
    c->shelf_max_items = CLAMPI(smax, 5, 100);
    c->auto_update = GetPrivateProfileIntW(L"Mica", L"auto_update", 1, path) != 0;
    c->auto_install = GetPrivateProfileIntW(L"Mica", L"auto_install", 1, path) != 0;
    GetPrivateProfileStringW(L"Mica", L"skip_update", L"", v, COUNTOF(v), path);
    sanitize_tag(c->skip_update, COUNTOF(c->skip_update), v);
    c->exit_ask = GetPrivateProfileIntW(L"Mica", L"exit_ask", 1, path) != 0;
    c->cli_capture = GetPrivateProfileIntW(L"Mica", L"cli_capture", 1, path) != 0;
    c->also_save = GetPrivateProfileIntW(L"Mica", L"also_save", 0, path) != 0;
    c->color_hex = GetPrivateProfileIntW(L"Mica", L"color_hex", 1, path) != 0;
    GetPrivateProfileStringW(L"Mica", L"cross_color", L"00D6F5", v, COUNTOF(v), path);
    c->cross_color = color_value(v, 0x00D6F5);
    c->block_fullscreen = GetPrivateProfileIntW(L"Mica", L"block_fullscreen", 0, path) != 0;
    c->theme = ini_pick(path, L"theme", kThemes, COUNTOF(kThemes), THEME_AUTO);
    c->detect = ini_pick(path, L"detect", kDetects, COUNTOF(kDetects), DETECT_ELEMENTS);
    int cdelay = (int)GetPrivateProfileIntW(L"Mica", L"capture_delay", 3, path);
    c->capture_delay = CLAMPI(cdelay, 1, 60);
    c->name = ini_pick(path, L"file_name", kNames, NAME_COUNT, 0);
    c->app_name = GetPrivateProfileIntW(L"Mica", L"app_name", 0, path) != 0;
    c->app_title = GetPrivateProfileIntW(L"Mica", L"app_title", 0, path) != 0;
    c->open_capture = GetPrivateProfileIntW(L"Mica", L"open_capture", 0, path) != 0;
    c->open_capture_hotkeys = GetPrivateProfileIntW(L"Mica", L"open_capture_hotkeys", 1, path) != 0;
    c->debug_log = GetPrivateProfileIntW(L"Mica", L"debug_log", 0, path) != 0;
    c->rec_format = ini_pick(path, L"rec_format", kRecFormats, COUNTOF(kRecFormats), REC_FMT_MP4);
    int rfps = (int)GetPrivateProfileIntW(L"Mica", L"rec_fps", 30, path);
    c->rec_fps = (rfps == 10 || rfps == 15 || rfps == 30 || rfps == 60) ? rfps : 30;
    int rcd = (int)GetPrivateProfileIntW(L"Mica", L"rec_countdown", 3, path);
    c->rec_countdown = rcd > 0 ? 3 : 0;
    c->rec_cursor = GetPrivateProfileIntW(L"Mica", L"rec_cursor", 1, path) != 0;
    c->rec_click_fx = GetPrivateProfileIntW(L"Mica", L"rec_click_fx", 0, path) != 0;
    c->rec_audio = ini_pick(path, L"rec_audio", kRecAudios, COUNTOF(kRecAudios), REC_AUD_OFF);
    c->anno_prefs.same_color = GetPrivateProfileIntW(L"Mica", L"anno_same_color", 1, path) != 0;
    c->anno_prefs.reedit = ini_pick(path, L"anno_reedit", kAnnoReedits, COUNTOF(kAnnoReedits), ANNO_REEDIT_ON);
    c->anno_prefs.quick_mark = ini_pick(path, L"anno_quick_mark", kAnnoQuicks, COUNTOF(kAnnoQuicks), ANNO_QUICK_ON);
    c->anno_prefs.pen_cursor = ini_pick(path, L"anno_pen_cursor", kAnnoCursors, COUNTOF(kAnnoCursors), ANNO_CUR_CROSS_DOT);
    c->anno_prefs.pin_remember_tool = GetPrivateProfileIntW(L"Mica", L"anno_pin_remember_tool", 0, path) != 0;
    c->anno_prefs.capture_remember_tool = GetPrivateProfileIntW(L"Mica", L"anno_capture_remember_tool", 0, path) != 0;
    c->anno_prefs.clip_selection = GetPrivateProfileIntW(L"Mica", L"anno_clip_selection", 1, path) != 0;
    bool has_palette = load_anno_palette(L"anno_palette", c->anno_prefs.palette, &c->anno_prefs.palette_count, path);
    load_anno_palette(L"anno_marker_palette", c->anno_prefs.marker_palette, &c->anno_prefs.marker_palette_count, path);
    sanitize_anno_prefs(&c->anno_prefs);
    load_anno_sizes(&c->anno, path);
    int raw_cidx = (int)GetPrivateProfileIntW(L"Mica", L"anno_color_idx", c->anno.color_idx, path);
    if ((!has_palette && raw_cidx == 8) || raw_cidx < 0 || raw_cidx >= c->anno_prefs.palette_count)
        c->anno.color_idx = -1;
    else
        c->anno.color_idx = raw_cidx;
    GetPrivateProfileStringW(L"Mica", L"anno_custom_color", L"2563EB", v, COUNTOF(v), path);
    c->anno.custom_color = color_value(v, 0x2563EB);
    c->anno.fill = (int)GetPrivateProfileIntW(L"Mica", L"anno_fill", c->anno.fill, path);
    c->anno.stroke = (int)GetPrivateProfileIntW(L"Mica", L"anno_stroke", c->anno.stroke, path);
    c->anno.mosaic = (int)GetPrivateProfileIntW(L"Mica", L"anno_mosaic", c->anno.mosaic, path);
    c->anno.highlight = GetPrivateProfileIntW(L"Mica", L"anno_highlight", c->anno.highlight ? 1 : 0, path) != 0;
    c->anno.number_style = (int)GetPrivateProfileIntW(L"Mica", L"anno_number", c->anno.number_style, path);
    c->anno.text_style = (int)GetPrivateProfileIntW(L"Mica", L"anno_text_style", c->anno.text_style, path);
    GetPrivateProfileStringW(L"Mica", L"anno_number_text_color", L"auto", v, COUNTOF(v), path);
    uint32_t ntc = color_value(v, 0xFFFFFFFFu);
    c->anno.number_text_color = (ntc <= 0xFFFFFFu) ? (int)ntc : -1;
    GetPrivateProfileStringW(L"Mica", L"anno_marker_color", L"", v, COUNTOF(v), path);
    c->anno.marker_color = color_value(v, c->anno_prefs.marker_palette[0]);
    load_anno_tool_colors(&c->anno, path);
    GetPrivateProfileStringW(L"Mica", L"anno_last_tool", L"none", v, COUNTOF(v), path);
    c->anno.last_tool = T_NONE;
    for (int tool = T_RECT; tool <= T_LAST; tool++) {
        if (arg_eq(v, toolbar_names[tool])) {
            c->anno.last_tool = tool;
            break;
        }
    }
    sanitize_anno_style(&c->anno, c->anno_prefs.palette_count);
    char *text = ini_text(path);
    ini_utf8(text, "ui_font", c->ui_font, COUNTOF(c->ui_font));
    sanitize_font_face(c->ui_font);
    ini_utf8(text, "anno_font", c->anno.text_font, COUNTOF(c->anno.text_font));
    sanitize_font_face(c->anno.text_font);
    ini_utf8(text, "save_dir", c->save_dir, COUNTOF(c->save_dir));
    if (!c->save_dir[0]) /* as 1.4 called it */
        ini_utf8(text, "quick_dir", c->save_dir, COUNTOF(c->save_dir));
    ini_utf8(text, "rec_dir", c->rec_dir, COUNTOF(c->rec_dir));
    ini_utf8(text, "block_apps", c->block_apps, COUNTOF(c->block_apps));
    ini_utf8(text, "last_dir", c->last_dir, COUNTOF(c->last_dir));
    mem_free(text);
    return true;
}

bool config_save(const Config *c)
{
    WCHAR path[MAX_PATH];
    config_path(path, MAX_PATH);
    if (!path[0])
        return false;
    Str s = {0};
    str_add(&s, T(INI_1));
    str_add(&s, T(INI_2));
    str_add(&s, T(INI_3));
    str_add(&s, L"[Mica]\r\n");
    for (int id = 1; id < HK_COUNT; id++) {
        WCHAR k[40];
        hotkey_format(c->mod[id], c->vk[id], k);
        str_addf(&s, L"%s=%s\r\n", kHkKeys[id], k);
    }
    str_addf(&s, L"block_fullscreen=%d\r\nblock_apps=%s\r\n", c->block_fullscreen ? 1 : 0, c->block_apps);
    str_addf(&s, L"capture=%s\r\ntray=%d\r\nauto_update=%d\r\nauto_install=%d\r\nskip_update=%s\r\npin_top=%d\r\npin_frame=%d\r\npin_text=%d\r\n"
             L"shelf_enabled=%d\r\nshelf_auto_capture=%d\r\nshelf_max_items=%d\r\n",
             c->gdi ? L"gdi" : L"dxgi", c->tray ? 1 : 0, c->auto_update ? 1 : 0, c->auto_install ? 1 : 0,
             c->skip_update, c->pin_top ? 1 : 0,
             c->pin_frame ? 1 : 0, c->pin_text ? 1 : 0, c->shelf_enabled ? 1 : 0, c->shelf_auto_capture ? 1 : 0,
             CLAMPI(c->shelf_max_items, 5, 100));
    str_addf(&s, L"ocr_small=%d\r\n", c->ocr_small);
    str_addf(&s, L"privacy_whole_line=%d\r\n", c->privacy_whole_line);
    str_add(&s, L"toolbar_tools=");
    for (int i = 0; i < COUNTOF(c->toolbar.order); i++) {
        int tool = c->toolbar.order[i];
        if (i)
            str_add(&s, L",");
        if (!(c->toolbar.enabled & (1u << tool)))
            str_add(&s, L"-");
        str_add(&s, toolbar_names[tool]);
    }
    str_add(&s, L"\r\n");
    str_add(&s, L"toolbar_actions=");
    for (int i = 0; i < COUNTOF(c->toolbar.action_order); i++) {
        int act = c->toolbar.action_order[i];
        if (i)
            str_add(&s, L",");
        if (!(c->toolbar.action_enabled & (1u << act)))
            str_add(&s, L"-");
        str_add(&s, toolbar_action_names[act]);
    }
    str_add(&s, L"\r\n");
    save_toolbar_more(&s, L"toolbar_tools_more=", toolbar_names, T_RECT, T_LAST, c->toolbar.folded);
    save_toolbar_more(&s, L"toolbar_actions_more=", toolbar_action_names, 0, TB_ACT_COUNT - 1,
                      c->toolbar.action_folded);
    str_addf(&s, L"toolbar_fold=%d\r\n", c->toolbar.fold ? 1 : 0);
    save_toolbar_keys(&s, L"toolbar_tool_keys=", toolbar_names, T_RECT, T_LAST,
                      c->toolbar.tool_key, c->toolbar.tool_key_custom);
    save_toolbar_keys(&s, L"toolbar_action_keys=", toolbar_action_names, 0, TB_ACT_COUNT - 1,
                      c->toolbar.action_key, c->toolbar.action_key_custom);
    WCHAR cross[16];
    wsprintfW(cross, L"%06X", (unsigned)c->cross_color);
    str_addf(&s,
             L"exit_ask=%d\r\ncli_capture=%d\r\ntheme=%s\r\ndetect=%s\r\ncapture_delay=%d\r\nalso_save=%d\r\ncolor_hex=%d\r\ncross_color=%s\r\n"
             L"file_name=%s\r\napp_name=%d\r\napp_title=%d\r\nopen_capture=%d\r\nopen_capture_hotkeys=%d\r\ndebug_log=%d\r\nsave_dir=",
             c->exit_ask ? 1 : 0, c->cli_capture ? 1 : 0, kThemes[c->theme], kDetects[c->detect],
             CLAMPI(c->capture_delay, 1, 60), c->also_save ? 1 : 0, c->color_hex ? 1 : 0,
             cross, kNames[c->name], c->app_name ? 1 : 0, c->app_title ? 1 : 0, c->open_capture ? 1 : 0,
             c->open_capture_hotkeys ? 1 : 0, c->debug_log ? 1 : 0);
    str_add(&s, c->save_dir); /* by itself: str_addf stops at 1024 characters */
    str_add(&s, L"\r\nrec_dir=");
    str_add(&s, c->rec_dir);
    str_addf(&s, L"\r\nrec_format=%s\r\nrec_fps=%d\r\nrec_countdown=%d\r\nrec_cursor=%d\r\nrec_click_fx=%d\r\nrec_audio=%s",
             kRecFormats[CLAMPI(c->rec_format, 0, 1)], c->rec_fps, c->rec_countdown, c->rec_cursor ? 1 : 0,
             c->rec_click_fx ? 1 : 0, kRecAudios[CLAMPI(c->rec_audio, 0, 3)]);
    AnnoPrefs ap = c->anno_prefs;
    sanitize_anno_prefs(&ap);
    str_addf(&s,
             L"\r\nanno_same_color=%d\r\nanno_reedit=%s\r\nanno_quick_mark=%s\r\nanno_pen_cursor=%s\r\n"
             L"anno_pin_remember_tool=%d\r\nanno_capture_remember_tool=%d\r\nanno_clip_selection=%d",
             ap.same_color ? 1 : 0, kAnnoReedits[ap.reedit], kAnnoQuicks[ap.quick_mark],
             kAnnoCursors[ap.pen_cursor], ap.pin_remember_tool ? 1 : 0,
             ap.capture_remember_tool ? 1 : 0, ap.clip_selection ? 1 : 0);
    save_anno_palette(&s, L"\r\nanno_palette=", ap.palette, ap.palette_count);
    save_anno_palette(&s, L"\r\nanno_marker_palette=", ap.marker_palette, ap.marker_palette_count);
    AnnoStyle anno = c->anno;
    sanitize_anno_style(&anno, ap.palette_count);
    WCHAR anno_col[16], num_tcol[16], mkr_col[16];
    wsprintfW(anno_col, L"%06X", (unsigned)anno.custom_color);
    wsprintfW(mkr_col, L"%06X", (unsigned)anno.marker_color);
    if (anno.number_text_color >= 0)
        wsprintfW(num_tcol, L"%06X", (unsigned)anno.number_text_color);
    else
        lstrcpynW(num_tcol, L"auto", COUNTOF(num_tcol));
    str_addf(&s,
             L"\r\nanno_sizes=%d,%d,%d,%d,%d,%d\r\nanno_color_idx=%d\r\nanno_custom_color=%s\r\n"
             L"anno_fill=%d\r\nanno_stroke=%d\r\nanno_mosaic=%d\r\nanno_highlight=%d\r\nanno_number=%d\r\n"
             L"anno_text_style=%d\r\nanno_number_text_color=%s\r\nanno_marker_color=%s\r\nanno_last_tool=%s",
             anno.size[0], anno.size[1], anno.size[2], anno.size[3], anno.size[4], anno.size[5],
             anno.color_idx, anno_col, anno.fill, anno.stroke, anno.mosaic, anno.highlight ? 1 : 0,
             anno.number_style, anno.text_style, num_tcol, mkr_col,
             (anno.last_tool >= T_RECT && anno.last_tool <= T_LAST) ? toolbar_names[anno.last_tool] : L"none");
    save_anno_tool_colors(&s, &anno);
    str_add(&s, L"\r\nanno_font=");
    str_add(&s, anno.text_font);
    WCHAR ui_font_clean[LF_FACESIZE];
    lstrcpynW(ui_font_clean, c->ui_font, COUNTOF(ui_font_clean));
    sanitize_font_face(ui_font_clean);
    str_add(&s, L"\r\nui_font=");
    str_add(&s, ui_font_clean);
    str_add(&s, L"\r\nlast_dir=");
    str_add(&s, c->last_dir);
    str_add(&s, L"\r\n");
    if (lang_choice() != LG_AUTO) /* kept by lang.c; without the line the language follows Windows */
        str_addf(&s, L"lang=%s\r\n", lang_code(lang_choice()));
    /* UTF-8 without BOM: Notepad shows the comments, and the ASCII keys/values
     * read back fine through GetPrivateProfileString. */
    int n = WideCharToMultiByte(CP_UTF8, 0, s.p, s.n, NULL, 0, NULL, NULL);
    char *b = n > 0 ? mem_alloc((size_t)n) : NULL;
    bool ok = false;
    if (b) {
        WideCharToMultiByte(CP_UTF8, 0, s.p, s.n, b, n, NULL, NULL);
        /* Publish one complete INI; keep the existing file's permissions on replacement. */
        WCHAR temp[MAX_PATH];
        lstrcpyW(temp, path);
        WCHAR *name = wcsrchr(temp, L'\\') + 1; /* ini_path reserves room for this 8.3 temporary name */
        HANDLE f;
        static LONG serial;
        do {
            wsprintfW(name, L"%08lX.tmp", GetCurrentProcessId() ^ (DWORD)InterlockedIncrement(&serial));
            f = CreateFileW(temp, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        } while (f == INVALID_HANDLE_VALUE && GetLastError() == ERROR_FILE_EXISTS);
        DWORD w = 0;
        if (f != INVALID_HANDLE_VALUE) {
            ok = WriteFile(f, b, (DWORD)n, &w, NULL) && w == (DWORD)n;
            CloseHandle(f);
            if (ok) {
                ok = ReplaceFileW(path, temp, NULL, 0, NULL, NULL) != 0;
                if (!ok && GetLastError() == ERROR_FILE_NOT_FOUND)
                    ok = MoveFileExW(temp, path, 0) != 0;
            }
            if (!ok)
                DeleteFileW(temp);
        }
        mem_free(b);
    }
    str_free(&s);
    return ok;
}

void config_set_pin_top(bool on)
{
    Config c;
    config_load(&c); /* what the file says, not what a command line changed for this run */
    c.pin_top = on;
    config_save(&c);
}

void config_set_pin_frame(bool on)
{
    Config c;
    config_load(&c);
    c.pin_frame = on;
    config_save(&c);
}

void config_set_exit_ask(bool on)
{
    Config c;
    config_load(&c);
    c.exit_ask = on;
    config_save(&c);
}

void config_set_color_hex(bool on)
{
    Config c;
    config_load(&c);
    c.color_hex = on;
    config_save(&c);
}

void config_set_last_dir(const WCHAR *dir)
{
    Config c;
    config_load(&c);
    lstrcpynW(c.last_dir, dir, COUNTOF(c.last_dir));
    config_save(&c);
}

void config_set_rec(int format, int fps, int countdown, bool cursor, bool click_fx, int audio)
{
    Config c;
    config_load(&c);
    c.rec_format = CLAMPI(format, REC_FMT_MP4, REC_FMT_GIF);
    c.rec_fps = (fps == 10 || fps == 15 || fps == 30 || fps == 60) ? fps : 30;
    c.rec_countdown = countdown > 0 ? 3 : 0;
    c.rec_cursor = cursor;
    c.rec_click_fx = click_fx;
    c.rec_audio = CLAMPI(audio, REC_AUD_OFF, REC_AUD_BOTH);
    config_save(&c);
}

void config_set_anno_style(const AnnoStyle *a)
{
    Config c;
    config_load(&c);
    c.anno = *a;
    sanitize_anno_style(&c.anno, c.anno_prefs.palette_count);
    config_save(&c);
}

void config_set_skip_update(const WCHAR *tag)
{
    Config c;
    config_load(&c);
    sanitize_tag(c.skip_update, COUNTOF(c.skip_update), tag);
    config_save(&c);
}
