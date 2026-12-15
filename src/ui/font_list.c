/* Filtered TrueType/OpenType system font catalog and annotation font intern table. */
#include "ui/font_list.h"
#include "core/lang.h"

enum { ANNOT_FONT_MAX = 4095, RANK_NONE = 0x7FFF };

static FontEntry *g_entries;
static int g_count, g_cap;
static bool g_loaded;
static int g_tagged_lang = -1;
static uint32_t g_catalog_gen = 1;

typedef struct {
    WCHAR face[LF_FACESIZE];
    uint32_t probe_gen;
    bool installed;
} InternEntry;

static InternEntry *g_intern;
static int g_intern_count, g_intern_cap;

static bool face_eq_ci(const WCHAR *a, const WCHAR *b)
{
    return CompareStringOrdinal(a, -1, b, -1, TRUE) == CSTR_EQUAL;
}

static bool face_starts_ci(const WCHAR *s, const WCHAR *prefix)
{
    int plen = lstrlenW(prefix);
    int slen = lstrlenW(s);
    if (slen < plen)
        return false;
    return CompareStringOrdinal(s, plen, prefix, plen, TRUE) == CSTR_EQUAL;
}

static bool face_ends_ci(const WCHAR *s, const WCHAR *suffix)
{
    int xlen = lstrlenW(suffix);
    int slen = lstrlenW(s);
    if (slen < xlen)
        return false;
    return CompareStringOrdinal(s + slen - xlen, xlen, suffix, xlen, TRUE) == CSTR_EQUAL;
}

static bool face_denied(const WCHAR *face)
{
    static const WCHAR *const kDenyExact[] = {
        L"Segoe Fluent Icons",
        L"Segoe MDL2 Assets",
        L"HoloLens MDL2 Assets",
        L"Segoe UI Emoji",
        L"Segoe UI Symbol",
        L"Marlett",
        L"Webdings",
        L"Symbol",
    };
    for (int i = 0; i < COUNTOF(kDenyExact); i++)
        if (face_eq_ci(face, kDenyExact[i]))
            return true;
    if (face_starts_ci(face, L"Wingdings") || face_starts_ci(face, L"Symbols Nerd Font"))
        return true;
    if (face_ends_ci(face, L"-ExtB") || face_ends_ci(face, L"-ExtG"))
        return true;
    return false;
}

bool font_face_sanitize(const WCHAR *in, WCHAR out[LF_FACESIZE])
{
    if (out)
        out[0] = 0;
    if (!in || !out)
        return false;
    while (*in == L' ' || *in == L'\t')
        in++;
    int len = lstrlenW(in);
    while (len > 0 && (in[len - 1] == L' ' || in[len - 1] == L'\t'))
        len--;
    if (len <= 0 || len >= LF_FACESIZE || in[0] == L'@')
        return false;
    for (int i = 0; i < len; i++) {
        WCHAR c = in[i];
        if (c < 0x20 || c == 0x7F)
            return false;
    }
    memcpy(out, in, (size_t)len * sizeof(WCHAR));
    out[len] = 0;
    return true;
}

static int active_lang(void)
{
    int c = lang_choice();
    return (c >= 0 && c < LG_COUNT) ? c : lang_system();
}

uint32_t font_lang_script_cap(void)
{
    switch (active_lang()) {
    case LG_ZH_CN: return FONT_CAP_CJK_SC;
    case LG_ZH_TW: return FONT_CAP_CJK_TC;
    case LG_JA:    return FONT_CAP_JP;
    case LG_KO:    return FONT_CAP_KR;
    default:       return FONT_CAP_LATIN;
    }
}

static uint32_t charset_to_cap(BYTE cs)
{
    switch (cs) {
    case GB2312_CHARSET:      return FONT_CAP_CJK_SC;
    case CHINESEBIG5_CHARSET: return FONT_CAP_CJK_TC;
    case SHIFTJIS_CHARSET:    return FONT_CAP_JP;
    case HANGEUL_CHARSET:
    case JOHAB_CHARSET:       return FONT_CAP_KR;
    case ANSI_CHARSET:
    case EASTEUROPE_CHARSET:
    case BALTIC_CHARSET:
    case TURKISH_CHARSET:
    case VIETNAMESE_CHARSET:  return FONT_CAP_LATIN;
    default:                  return 0;
    }
}

static int CALLBACK enum_catalog_cb(const LOGFONTW *lf, const TEXTMETRICW *tm, DWORD type, LPARAM lp)
{
    (void)tm;
    (void)lp;
    if (!(type & TRUETYPE_FONTTYPE))
        return 1;
    if (lf->lfCharSet == SYMBOL_CHARSET || lf->lfCharSet == OEM_CHARSET)
        return 1;
    WCHAR clean[LF_FACESIZE];
    if (!font_face_sanitize(lf->lfFaceName, clean) || face_denied(clean))
        return 1;

    uint32_t caps = charset_to_cap(lf->lfCharSet);
    if ((lf->lfPitchAndFamily & 0x03) == FIXED_PITCH)
        caps |= FONT_CAP_MONO;

    for (int i = 0; i < g_count; i++) {
        if (face_eq_ci(g_entries[i].face, clean)) {
            g_entries[i].caps |= caps;
            return 1;
        }
    }
    if (g_count == g_cap) {
        int ncap = g_cap ? g_cap * 2 : 128;
        FontEntry *ne = mem_grow(g_entries, (size_t)ncap * sizeof *ne);
        if (!ne)
            return 0;
        g_entries = ne;
        g_cap = ncap;
    }
    FontEntry *e = &g_entries[g_count++];
    lstrcpynW(e->face, clean, LF_FACESIZE);
    e->caps = caps;
    e->rec_ui_rank = RANK_NONE;
    e->rec_an_rank = RANK_NONE;
    return 1;
}

static const WCHAR *const kRecUiZhCn[] = {
    L"Microsoft YaHei UI", L"\x5FAE\x8F6F\x96C5\x9ED1", L"DengXian", L"\x7B49\x7EBF",
    L"SimHei", L"\x9ED1\x4F53", L"HarmonyOS Sans SC", L"PingFang SC",
    L"Source Han Sans SC", L"\x601D\x6E90\x9ED1\x4F53", L"Sarasa UI SC", L"Segoe UI",
};
static const WCHAR *const kRecUiZhTw[] = {
    L"Microsoft JhengHei UI", L"\x5FAE\x8EDF\x6B63\x9ED1\x9AD4", L"Noto Sans TC",
    L"Source Han Sans TC", L"PingFang TC", L"Segoe UI",
};
static const WCHAR *const kRecUiJa[] = {
    L"Yu Gothic UI", L"Meiryo UI", L"BIZ UDPGothic", L"Noto Sans JP", L"Segoe UI",
};
static const WCHAR *const kRecUiKo[] = {
    L"Malgun Gothic", L"\xB9D1\xC740 \xACE0\xB515", L"Noto Sans KR", L"Segoe UI",
};
static const WCHAR *const kRecUiLatin[] = {
    L"Segoe UI", L"Segoe UI Variable", L"Calibri", L"Arial", L"Inter", L"Tahoma", L"Verdana",
};

static const WCHAR *const kRecAnZhCn[] = {
    L"Microsoft YaHei UI", L"\x5FAE\x8F6F\x96C5\x9ED1", L"\x9ED1\x4F53", L"SimHei",
    L"\x5B8B\x4F53", L"SimSun", L"\x6977\x4F53", L"KaiTi", L"\x4EFF\x5B8B", L"FangSong",
    L"\x7B49\x7EBF", L"DengXian", L"\x971E\x9E5C\x6587\x6977", L"LXGW WenKai",
    L"Segoe UI", L"Georgia", L"Consolas", L"Cascadia Mono",
};
static const WCHAR *const kRecAnZhTw[] = {
    L"Microsoft JhengHei UI", L"\x5FAE\x8EDF\x6B63\x9ED1\x9AD4", L"\x6A19\x6977\x9AD4", L"DFKai-SB",
    L"\x65B0\x7D30\x660E\x9AD4", L"PMingLiU", L"Segoe UI", L"Georgia", L"Consolas",
};
static const WCHAR *const kRecAnJa[] = {
    L"Yu Gothic UI", L"Meiryo UI", L"Yu Mincho", L"MS Gothic", L"Segoe UI", L"Georgia", L"Consolas",
};
static const WCHAR *const kRecAnKo[] = {
    L"Malgun Gothic", L"\xB9D1\xC740 \xACE0\xB515", L"Batang", L"Gulim", L"Segoe UI", L"Georgia", L"Consolas",
};
static const WCHAR *const kRecAnLatin[] = {
    L"Segoe UI", L"Arial", L"Calibri", L"Georgia", L"Times New Roman", L"Verdana",
    L"Consolas", L"Cascadia Mono", L"Impact",
};

static void rec_list_for(int lang, bool for_ui, const WCHAR *const **list, int *len)
{
    if (for_ui) {
        switch (lang) {
        case LG_ZH_CN: *list = kRecUiZhCn; *len = COUNTOF(kRecUiZhCn); return;
        case LG_ZH_TW: *list = kRecUiZhTw; *len = COUNTOF(kRecUiZhTw); return;
        case LG_JA:    *list = kRecUiJa;   *len = COUNTOF(kRecUiJa);   return;
        case LG_KO:    *list = kRecUiKo;   *len = COUNTOF(kRecUiKo);   return;
        default:       *list = kRecUiLatin; *len = COUNTOF(kRecUiLatin); return;
        }
    }
    switch (lang) {
    case LG_ZH_CN: *list = kRecAnZhCn; *len = COUNTOF(kRecAnZhCn); return;
    case LG_ZH_TW: *list = kRecAnZhTw; *len = COUNTOF(kRecAnZhTw); return;
    case LG_JA:    *list = kRecAnJa;   *len = COUNTOF(kRecAnJa);   return;
    case LG_KO:    *list = kRecAnKo;   *len = COUNTOF(kRecAnKo);   return;
    default:       *list = kRecAnLatin; *len = COUNTOF(kRecAnLatin); return;
    }
}

static void tag_recommended(int lang)
{
    for (int i = 0; i < g_count; i++) {
        g_entries[i].caps &= ~(FONT_CAP_REC_UI | FONT_CAP_REC_AN);
        g_entries[i].rec_ui_rank = RANK_NONE;
        g_entries[i].rec_an_rank = RANK_NONE;
    }
    const WCHAR *const *ui_list = NULL;
    const WCHAR *const *an_list = NULL;
    int ui_len = 0, an_len = 0;
    rec_list_for(lang, true, &ui_list, &ui_len);
    rec_list_for(lang, false, &an_list, &an_len);

    int rank = 0;
    for (int r = 0; r < ui_len; r++) {
        for (int i = 0; i < g_count; i++) {
            if (g_entries[i].rec_ui_rank == RANK_NONE && face_eq_ci(g_entries[i].face, ui_list[r])) {
                g_entries[i].caps |= FONT_CAP_REC_UI;
                g_entries[i].rec_ui_rank = rank++;
                break;
            }
        }
    }
    rank = 0;
    for (int r = 0; r < an_len; r++) {
        for (int i = 0; i < g_count; i++) {
            if (g_entries[i].rec_an_rank == RANK_NONE && face_eq_ci(g_entries[i].face, an_list[r])) {
                g_entries[i].caps |= FONT_CAP_REC_AN;
                g_entries[i].rec_an_rank = rank++;
                break;
            }
        }
    }
    g_tagged_lang = lang;
}

const FontEntry *font_list_get(int *count)
{
    if (!g_loaded) {
        g_count = 0;
        HDC dc = GetDC(NULL);
        if (dc) {
            LOGFONTW lf = {0};
            lf.lfCharSet = DEFAULT_CHARSET;
            EnumFontFamiliesExW(dc, &lf, enum_catalog_cb, 0, 0);
            ReleaseDC(NULL, dc);
        }
        g_loaded = true;
        g_tagged_lang = -1;
    }
    int lang = active_lang();
    if (g_tagged_lang != lang)
        tag_recommended(lang);
    if (count)
        *count = g_count;
    return g_entries;
}

void font_list_invalidate(void)
{
    g_loaded = false;
    g_count = 0;
    g_tagged_lang = -1;
    g_catalog_gen++;
    if (!g_catalog_gen)
        g_catalog_gen = 1;
}

static int CALLBACK probe_cb(const LOGFONTW *lf, const TEXTMETRICW *tm, DWORD type, LPARAM lp)
{
    (void)tm;
    if (!(type & TRUETYPE_FONTTYPE))
        return 1;
    if (lf->lfCharSet == SYMBOL_CHARSET || lf->lfCharSet == OEM_CHARSET)
        return 1;
    if (lf->lfFaceName[0] == L'@' || face_denied(lf->lfFaceName))
        return 1;
    *(bool *)lp = true;
    return 0;
}

bool font_list_installed(const WCHAR *face)
{
    WCHAR clean[LF_FACESIZE];
    if (!font_face_sanitize(face, clean) || face_denied(clean))
        return false;
    if (g_loaded) {
        for (int i = 0; i < g_count; i++)
            if (face_eq_ci(g_entries[i].face, clean))
                return true;
    }
    /* Catalog misses must fall through to GDI probe so cross-locale aliases (e.g. KaiTi / SimHei /
     * Microsoft YaHei on zh-CN Windows) resolve consistently before and after font_list_get(). */
    HDC dc = GetDC(NULL);
    if (!dc)
        return false;
    LOGFONTW lf = {0};
    lf.lfCharSet = DEFAULT_CHARSET;
    lstrcpynW(lf.lfFaceName, clean, LF_FACESIZE);
    bool found = false;
    EnumFontFamiliesExW(dc, &lf, probe_cb, (LPARAM)&found, 0);
    ReleaseDC(NULL, dc);
    return found;
}

static void sort_alpha_idx(int *idx, int n, const FontEntry *entries)
{
    /* Shell sort: compact, zero CRT, fast for 300-600 fonts. */
    for (int gap = n / 2; gap > 0; gap /= 2) {
        for (int i = gap; i < n; i++) {
            int cur = idx[i];
            int j = i;
            while (j >= gap && lstrcmpiW(entries[idx[j - gap]].face, entries[cur].face) > 0) {
                idx[j] = idx[j - gap];
                j -= gap;
            }
            idx[j] = cur;
        }
    }
}

static void sort_rank_idx(int *idx, int n, const FontEntry *entries, bool for_ui)
{
    for (int i = 1; i < n; i++) {
        int cur = idx[i];
        int rcur = for_ui ? entries[cur].rec_ui_rank : entries[cur].rec_an_rank;
        int j = i - 1;
        while (j >= 0 && (for_ui ? entries[idx[j]].rec_ui_rank : entries[idx[j]].rec_an_rank) > rcur) {
            idx[j + 1] = idx[j];
            j--;
        }
        idx[j + 1] = cur;
    }
}

int font_list_order(bool for_ui, int filter, int *out_idx, int cap, int *rec_count)
{
    if (rec_count)
        *rec_count = 0;
    if (!out_idx || cap <= 0)
        return 0;
    int n = 0;
    const FontEntry *entries = font_list_get(&n);
    if (!entries || n <= 0)
        return 0;

    int *tmp = mem_alloc((size_t)n * sizeof *tmp);
    if (!tmp)
        return 0;

    uint32_t script_cap = font_lang_script_cap();
    bool is_cjk = (script_cap != FONT_CAP_LATIN);
    uint32_t rec_bit = for_ui ? FONT_CAP_REC_UI : FONT_CAP_REC_AN;
    int pos = 0, pinned = 0;

    if (!for_ui && filter == 1) {
        /* Current script only, no pinned group. */
        for (int i = 0; i < n; i++)
            if (entries[i].caps & script_cap)
                tmp[pos++] = i;
        sort_alpha_idx(tmp, pos, entries);
    } else {
        /* Pinned recommended group first. */
        for (int i = 0; i < n; i++)
            if (entries[i].caps & rec_bit)
                tmp[pos++] = i;
        sort_rank_idx(tmp, pos, entries, for_ui);
        pinned = pos;

        if (for_ui || filter != 0) {
            if (is_cjk) {
                int s0 = pos;
                for (int i = 0; i < n; i++)
                    if (!(entries[i].caps & rec_bit) && (entries[i].caps & script_cap))
                        tmp[pos++] = i;
                sort_alpha_idx(tmp + s0, pos - s0, entries);

                int r0 = pos;
                for (int i = 0; i < n; i++)
                    if (!(entries[i].caps & rec_bit) && !(entries[i].caps & script_cap))
                        tmp[pos++] = i;
                sort_alpha_idx(tmp + r0, pos - r0, entries);
            } else {
                int r0 = pos;
                for (int i = 0; i < n; i++)
                    if (!(entries[i].caps & rec_bit))
                        tmp[pos++] = i;
                sort_alpha_idx(tmp + r0, pos - r0, entries);
            }
        }
    }

    int written = MINI(pos, cap);
    if (written > 0)
        memcpy(out_idx, tmp, (size_t)written * sizeof *out_idx);
    if (rec_count)
        *rec_count = MINI(pinned, written);
    mem_free(tmp);
    return written;
}

uint16_t annot_font_intern(const WCHAR *face)
{
    WCHAR clean[LF_FACESIZE];
    if (!font_face_sanitize(face, clean))
        return 0;
    for (int i = 0; i < g_intern_count; i++)
        if (face_eq_ci(g_intern[i].face, clean))
            return (uint16_t)(i + 1);
    if (g_intern_count >= ANNOT_FONT_MAX)
        return 0;
    if (g_intern_count == g_intern_cap) {
        int ncap = g_intern_cap ? g_intern_cap * 2 : 16;
        if (ncap > ANNOT_FONT_MAX)
            ncap = ANNOT_FONT_MAX;
        InternEntry *ni = mem_grow(g_intern, (size_t)ncap * sizeof *ni);
        if (!ni)
            return 0;
        g_intern = ni;
        g_intern_cap = ncap;
    }
    InternEntry *e = &g_intern[g_intern_count++];
    lstrcpynW(e->face, clean, LF_FACESIZE);
    e->probe_gen = 0;
    e->installed = false;
    return (uint16_t)g_intern_count;
}

const WCHAR *annot_font_name(uint16_t id)
{
    if (id == 0 || (int)id > g_intern_count)
        return L"";
    return g_intern[id - 1].face;
}

const WCHAR *annot_font_resolve(uint16_t id)
{
    if (id == 0 || (int)id > g_intern_count)
        return ui_font_face();
    InternEntry *e = &g_intern[id - 1];
    if (e->probe_gen != g_catalog_gen) {
        e->installed = font_list_installed(e->face);
        e->probe_gen = g_catalog_gen;
    }
    return e->installed ? e->face : ui_font_face();
}
