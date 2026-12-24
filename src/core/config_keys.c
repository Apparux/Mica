/* Hotkey parsing/formatting and toolbar layout/shortcut INI serialization. */
#include "core/config_internal.h"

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

/* The INI stores stable names in display order; a minus sign disables that tool.
 * Ignore unknown/repeated names. Tools absent from an older list follow in default order. */
const WCHAR *const kConfigToolNames[T_COUNT] = {
    [T_RECT] = L"rect", [T_ELLIPSE] = L"ellipse", [T_LINE] = L"line", [T_ARROW] = L"arrow",
    [T_PEN] = L"pen", [T_MARKER] = L"marker", [T_MOSAIC] = L"mosaic", [T_TEXT] = L"text",
    [T_NUMBER] = L"number", [T_SPOT] = L"spotlight", [T_LENS] = L"magnifier"
};
_Static_assert(COUNTOF(kConfigToolNames) == T_COUNT, "toolbar names");

const WCHAR *const kConfigActionNames[TB_ACT_COUNT] = {
    [TB_ACT_PIN] = L"pin",         [TB_ACT_SAVE] = L"save",       [TB_ACT_TRANSLATE] = L"translate",
    [TB_ACT_OCR] = L"ocr",         [TB_ACT_OCRCOPY] = L"ocrcopy", [TB_ACT_LONG] = L"long",
    [TB_ACT_REC] = L"rec",         [TB_ACT_GIF] = L"gif",         [TB_ACT_PRIVACY] = L"privacy",
    [TB_ACT_BEAUTIFY] = L"beautify", [TB_ACT_CLOSE] = L"close",   [TB_ACT_COPY] = L"copy",
};

const uint8_t kConfigDefaultActionOrder[TB_ACT_COUNT] = {
    TB_ACT_TRANSLATE, TB_ACT_OCR, TB_ACT_OCRCOPY, TB_ACT_LONG, TB_ACT_REC,
    TB_ACT_GIF, TB_ACT_PRIVACY, TB_ACT_BEAUTIFY, TB_ACT_PIN, TB_ACT_SAVE,
    TB_ACT_CLOSE, TB_ACT_COPY,
};

WCHAR *config_trim_ws(WCHAR *s)
{
    while (*s == L' ' || *s == L'\t')
        s++;
    int n = lstrlenW(s);
    while (n > 0 && (s[n - 1] == L' ' || s[n - 1] == L'\t'))
        s[--n] = 0;
    return s;
}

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

static bool key_listed(const WCHAR *list, const WCHAR *key)
{
    int len = lstrlenW(key);
    for (const WCHAR *p = list; *p;) {
        const WCHAR *end = wcschr(p, L',');
        int n = end ? (int)(end - p) : lstrlenW(p);
        if (n == len && CompareStringOrdinal(p, n, key, len, TRUE) == CSTR_EQUAL)
            return true;
        p += n + (end != NULL);
    }
    return false;
}

bool config_hotkeys_to_warn(WCHAR keys[HK_COUNT][40])
{
    Config c;
    config_load(&c); /* what the file says, not what a command line changed for this run */
    /* Rebuilt from the hotkeys in use, so the list cannot outgrow them. One that registers this time stays on it:
     * which program starts first can change from day to day. */
    WCHAR list[COUNTOF(c.hk_warned)] = {0};
    _Static_assert(COUNTOF(list) > (HK_COUNT - 1) * 30, "the longest key, Win+Ctrl+Alt+Shift+ScrollLock, for each");
    bool any = false;
    for (int id = 1; id < HK_COUNT; id++) {
        WCHAR key[40];
        bool failed = keys[id][0] != 0;
        if (failed)
            lstrcpyW(key, keys[id]);
        else
            hotkey_format(c.mod[id], c.vk[id], key);
        bool told = key_listed(c.hk_warned, key);
        if (failed && told)
            keys[id][0] = 0;
        any |= failed && !told;
        if ((failed || told) && !key_listed(list, key)) {
            if (list[0])
                lstrcatW(list, L",");
            lstrcatW(list, key);
        }
    }
    if (any) {
        lstrcpyW(c.hk_warned, list);
        config_save(&c);
    }
    return any;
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
    case TB_ACT_BEAUTIFY:  return (TbKey){MOD_CONTROL | MOD_SHIFT, 'B'};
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
        if (item < 0 || item >= TB_ACT_COUNT || toolbar_action_key_readonly(item))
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
            if (!(seen & bit) && arg_eq(name + off, kConfigToolNames[tool])) {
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

static unsigned load_toolbar_actions(ToolbarLayout *layout, const WCHAR *path)
{
    WCHAR list[256];
    DWORD n = GetPrivateProfileStringW(L"Mica", L"toolbar_actions", L"", list, COUNTOF(list), path);
    if (!n || n == COUNTOF(list) - 1)
        return 0;
    unsigned seen = 0;
    int count = 0;
    for (WCHAR *name = list, *next; name; name = next) {
        next = wcschr(name, L',');
        if (next)
            *next++ = 0;
        bool off = *name == L'-';
        for (int act = 0; act < TB_ACT_COUNT; act++) {
            unsigned bit = 1u << act;
            if (!(seen & bit) && arg_eq(name + off, kConfigActionNames[act])) {
                seen |= bit;
                layout->action_order[count++] = (uint8_t)act;
                if (off)
                    layout->action_enabled &= ~bit;
                break;
            }
        }
    }
    for (int i = 0; i < TB_ACT_COUNT; i++) {
        uint8_t act = kConfigDefaultActionOrder[i];
        if (!(seen & (1u << act)))
            layout->action_order[count++] = act;
    }
    return seen;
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
        WCHAR *name = config_trim_ws(entry);
        WCHAR *val = config_trim_ws(eq);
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

void config_load_toolbar_layout(ToolbarLayout *layout, const WCHAR *path)
{
    load_toolbar(layout, path);
    unsigned act_seen = load_toolbar_actions(layout, path);
    load_toolbar_more(&layout->folded, L"toolbar_tools_more", kConfigToolNames, T_RECT, T_LAST, path);
    load_toolbar_more(&layout->action_folded, L"toolbar_actions_more", kConfigActionNames, 0, TB_ACT_COUNT - 1, path);
    if (act_seen && !(act_seen & (1u << TB_ACT_BEAUTIFY)))
        layout->action_folded |= 1u << TB_ACT_BEAUTIFY;
    int ver = (int)GetPrivateProfileIntW(L"Mica", L"toolbar_ver", 0, path);
    if (ver < 2)
        layout->action_folded &= ~(1u << TB_ACT_GIF);
    if (ver < 3 && act_seen && layout->action_order[0] == TB_ACT_PIN &&
        layout->action_order[1] == TB_ACT_SAVE) {
        uint8_t migrated[TB_ACT_COUNT];
        int n = 0;
        for (int i = 2; i < TB_ACT_COUNT; i++) {
            uint8_t a = layout->action_order[i];
            if (a != TB_ACT_CLOSE && a != TB_ACT_COPY)
                migrated[n++] = a;
        }
        migrated[n++] = TB_ACT_PIN;
        migrated[n++] = TB_ACT_SAVE;
        for (int i = 2; i < TB_ACT_COUNT; i++) {
            uint8_t a = layout->action_order[i];
            if (a == TB_ACT_CLOSE || a == TB_ACT_COPY)
                migrated[n++] = a;
        }
        memcpy(layout->action_order, migrated, sizeof migrated);
    }
    layout->fold = GetPrivateProfileIntW(L"Mica", L"toolbar_fold", 1, path) != 0;
    load_toolbar_keys(layout->tool_key, &layout->tool_key_custom, L"toolbar_tool_keys", kConfigToolNames,
                      T_RECT, T_LAST, path);
    load_toolbar_keys(layout->action_key, &layout->action_key_custom, L"toolbar_action_keys",
                      kConfigActionNames, 0, TB_ACT_COUNT - 1, path);
    layout->action_key_custom &= ~((1u << TB_ACT_CLOSE) | (1u << TB_ACT_COPY));
    layout->action_key[TB_ACT_CLOSE] = (TbKey){0, 0};
    layout->action_key[TB_ACT_COPY] = (TbKey){0, 0};
}

static const WCHAR *const kBeautifyPresets[BEAUTIFY_BG_COUNT] = {
    [BEAUTIFY_BG_TRANSPARENT] = L"transparent",
    [BEAUTIFY_BG_WHITE]       = L"white",
    [BEAUTIFY_BG_SLATE]       = L"slate",
    [BEAUTIFY_BG_OCEAN]       = L"ocean",
    [BEAUTIFY_BG_EMERALD]     = L"emerald",
    [BEAUTIFY_BG_SUNSET]      = L"sunset",
    [BEAUTIFY_BG_VIOLET]      = L"violet",
    [BEAUTIFY_BG_DAWN]        = L"dawn",
    [BEAUTIFY_BG_AURORA]      = L"aurora",
    [BEAUTIFY_BG_MIST]        = L"mist",
};

static const WCHAR *const kBeautifyFrames[BEAUTIFY_FRAME_COUNT] = {
    [BEAUTIFY_FRAME_NONE]       = L"none",
    [BEAUTIFY_FRAME_GLASS]      = L"glass",
    [BEAUTIFY_FRAME_MACOS]      = L"macos",
    [BEAUTIFY_FRAME_BROWSER]    = L"browser",
    [BEAUTIFY_FRAME_STACK]      = L"stack",
    [BEAUTIFY_FRAME_MBP_BLACK]  = L"mbp_black",
    [BEAUTIFY_FRAME_MBP_SILVER] = L"mbp_silver",
};

static const WCHAR *const kBeautifyPads[BEAUTIFY_PAD_COUNT] = {
    [BEAUTIFY_PAD_COMPACT]  = L"compact",
    [BEAUTIFY_PAD_STANDARD] = L"standard",
    [BEAUTIFY_PAD_WIDE]     = L"wide",
};

void config_beautify_defaults(BeautifyPrefs *b)
{
    b->enabled = false;
    b->preset = BEAUTIFY_BG_OCEAN;
    b->padding = BEAUTIFY_PAD_COMPACT;
    b->frame = BEAUTIFY_FRAME_NONE;
    b->shadow = true;
    b->round = true;
}

void config_load_beautify(BeautifyPrefs *b, const WCHAR *path)
{
    config_beautify_defaults(b);
    b->enabled = GetPrivateProfileIntW(L"Mica", L"beautify_enabled", 0, path) != 0;
    WCHAR v[32];
    GetPrivateProfileStringW(L"Mica", L"beautify_preset", L"", v, COUNTOF(v), path);
    beautify_parse_preset(v, &b->preset);
    GetPrivateProfileStringW(L"Mica", L"beautify_padding", L"", v, COUNTOF(v), path);
    beautify_parse_padding(v, &b->padding);
    GetPrivateProfileStringW(L"Mica", L"beautify_frame", L"", v, COUNTOF(v), path);
    beautify_parse_frame(v, &b->frame);
    b->shadow = GetPrivateProfileIntW(L"Mica", L"beautify_shadow", 1, path) != 0;
    b->round = GetPrivateProfileIntW(L"Mica", L"beautify_round", 1, path) != 0;
}

void config_save_beautify(Str *s, const BeautifyPrefs *b)
{
    int p = CLAMPI(b->preset, 0, BEAUTIFY_BG_COUNT - 1);
    int pad = CLAMPI(b->padding, 0, BEAUTIFY_PAD_COUNT - 1);
    int fr = CLAMPI(b->frame, 0, BEAUTIFY_FRAME_COUNT - 1);
    str_addf(s,
             L"beautify_enabled=%d\r\nbeautify_preset=%s\r\nbeautify_padding=%s\r\n"
             L"beautify_frame=%s\r\nbeautify_shadow=%d\r\nbeautify_round=%d\r\n",
             b->enabled ? 1 : 0, kBeautifyPresets[p], kBeautifyPads[pad], kBeautifyFrames[fr],
             b->shadow ? 1 : 0, b->round ? 1 : 0);
}

void config_save_toolbar_layout(Str *s, const ToolbarLayout *layout)
{
    str_add(s, L"toolbar_tools=");
    for (int i = 0; i < COUNTOF(layout->order); i++) {
        int tool = layout->order[i];
        if (i)
            str_add(s, L",");
        if (!(layout->enabled & (1u << tool)))
            str_add(s, L"-");
        str_add(s, kConfigToolNames[tool]);
    }
    str_add(s, L"\r\n");
    str_add(s, L"toolbar_actions=");
    for (int i = 0; i < COUNTOF(layout->action_order); i++) {
        int act = layout->action_order[i];
        if (i)
            str_add(s, L",");
        if (!(layout->action_enabled & (1u << act)))
            str_add(s, L"-");
        str_add(s, kConfigActionNames[act]);
    }
    str_add(s, L"\r\n");
    save_toolbar_more(s, L"toolbar_tools_more=", kConfigToolNames, T_RECT, T_LAST, layout->folded);
    save_toolbar_more(s, L"toolbar_actions_more=", kConfigActionNames, 0, TB_ACT_COUNT - 1, layout->action_folded);
    str_addf(s, L"toolbar_fold=%d\r\ntoolbar_ver=3\r\n", layout->fold ? 1 : 0);
    save_toolbar_keys(s, L"toolbar_tool_keys=", kConfigToolNames, T_RECT, T_LAST,
                      layout->tool_key, layout->tool_key_custom);
    save_toolbar_keys(s, L"toolbar_action_keys=", kConfigActionNames, 0, TB_ACT_COUNT - 1,
                      layout->action_key, layout->action_key_custom);
}
