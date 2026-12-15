/* The texts in every language, and the choice between them (lang.h).
 *
 * lang_text.h is included once per language, each time keeping one column. Chinese is
 * a table of strings, usable as it is. Every other language is one block, text after
 * text in the order of the numbers, each ending in 0: UTF-16 where the characters
 * need it, UTF-8 where that is half the size. A block becomes a table like the
 * Chinese one the first time its language is used, and stays. */
#include "core/lang.h"
#if !defined(CONSOLE) && !defined(SETUP)
#include "resource.h"
#endif

#define X(name, zh, tw, en, ja, ko, fr, de, es) L##zh,
static const WCHAR *const kChinese[S_COUNT] = {
#include "core/lang_text.h"
};
#undef X

/* a block in UTF-16 (W) or UTF-8 (A) */
#define W(text) L##text L"\0"
#define A(text) text "\0"

#define X(name, zh, tw, en, ja, ko, fr, de, es) W(tw)
static const WCHAR kTw[] =
#include "core/lang_text.h"
    ;
#undef X
#define X(name, zh, tw, en, ja, ko, fr, de, es) A(en)
static const char kEn[] =
#include "core/lang_text.h"
    ;
#undef X
#define X(name, zh, tw, en, ja, ko, fr, de, es) W(ja)
static const WCHAR kJa[] =
#include "core/lang_text.h"
    ;
#undef X
#define X(name, zh, tw, en, ja, ko, fr, de, es) W(ko)
static const WCHAR kKo[] =
#include "core/lang_text.h"
    ;
#undef X
#define X(name, zh, tw, en, ja, ko, fr, de, es) A(fr)
static const char kFr[] =
#include "core/lang_text.h"
    ;
#undef X
#define X(name, zh, tw, en, ja, ko, fr, de, es) A(de)
static const char kDe[] =
#include "core/lang_text.h"
    ;
#undef X
#define X(name, zh, tw, en, ja, ko, fr, de, es) A(es)
static const char kEs[] =
#include "core/lang_text.h"
    ;
#undef X

static const struct {
    const WCHAR *code, *name;
    const void *block; /* NULL: Chinese */
    int bytes;
    bool utf8;
} kLang[LG_COUNT] = {
    {L"zh-CN", L"简体中文", NULL, 0, false},
    {L"zh-TW", L"繁體中文", kTw, sizeof kTw, false},
    {L"en", L"English", kEn, sizeof kEn, true},
    {L"ja", L"日本語", kJa, sizeof kJa, false},
    {L"ko", L"한국어", kKo, sizeof kKo, false},
    {L"fr", L"Français", kFr, sizeof kFr, true},
    {L"de", L"Deutsch", kDe, sizeof kDe, true},
    {L"es", L"Español", kEs, sizeof kEs, true},
};

const WCHAR *const *g_tr = kChinese;
static int g_choice = LG_AUTO;

#if !defined(CONSOLE) && !defined(SETUP)
const WCHAR *g_ui_font = L"Microsoft YaHei UI";
uint32_t g_ui_font_gen = 1;
static WCHAR g_ui_font_buf[LF_FACESIZE];
static bool g_ui_font_custom;

static bool lang_face_eq_ci(const WCHAR *a, const WCHAR *b)
{
    return CompareStringOrdinal(a, -1, b, -1, TRUE) == CSTR_EQUAL;
}

static bool lang_face_starts_ci(const WCHAR *s, const WCHAR *prefix)
{
    int plen = lstrlenW(prefix), slen = lstrlenW(s);
    return slen >= plen && CompareStringOrdinal(s, plen, prefix, plen, TRUE) == CSTR_EQUAL;
}

static bool lang_face_ends_ci(const WCHAR *s, const WCHAR *suffix)
{
    int xlen = lstrlenW(suffix), slen = lstrlenW(s);
    return slen >= xlen && CompareStringOrdinal(s + slen - xlen, xlen, suffix, xlen, TRUE) == CSTR_EQUAL;
}

static bool lang_face_denied(const WCHAR *face)
{
    static const WCHAR *const kDeny[] = {
        L"Segoe Fluent Icons", L"Segoe MDL2 Assets", L"HoloLens MDL2 Assets",
        L"Segoe UI Emoji", L"Segoe UI Symbol", L"Marlett", L"Webdings", L"Symbol",
    };
    for (int i = 0; i < COUNTOF(kDeny); i++)
        if (lang_face_eq_ci(face, kDeny[i]))
            return true;
    return lang_face_starts_ci(face, L"Wingdings") || lang_face_starts_ci(face, L"Symbols Nerd Font") ||
           lang_face_ends_ci(face, L"-ExtB") || lang_face_ends_ci(face, L"-ExtG");
}

static bool lang_face_sanitize(const WCHAR *in, WCHAR out[LF_FACESIZE])
{
    out[0] = 0;
    if (!in)
        return false;
    while (*in == L' ' || *in == L'\t')
        in++;
    int len = lstrlenW(in);
    while (len > 0 && (in[len - 1] == L' ' || in[len - 1] == L'\t'))
        len--;
    if (len <= 0 || len >= LF_FACESIZE || in[0] == L'@')
        return false;
    for (int i = 0; i < len; i++)
        if (in[i] < 0x20 || in[i] == 0x7F)
            return false;
    memcpy(out, in, (size_t)len * sizeof(WCHAR));
    out[len] = 0;
    return true;
}

static int CALLBACK lang_font_probe_cb(const LOGFONTW *lf, const TEXTMETRICW *tm, DWORD type, LPARAM lp)
{
    (void)tm;
    if (!(type & TRUETYPE_FONTTYPE))
        return 1;
    if (lf->lfCharSet == SYMBOL_CHARSET || lf->lfCharSet == OEM_CHARSET ||
        lf->lfFaceName[0] == L'@' || lang_face_denied(lf->lfFaceName))
        return 1;
    *(bool *)lp = true;
    return 0;
}

static bool lang_font_installed(const WCHAR *face)
{
    if (lang_face_denied(face))
        return false;
    HDC dc = GetDC(NULL);
    if (!dc)
        return false;
    LOGFONTW lf = {0};
    lf.lfCharSet = DEFAULT_CHARSET;
    lstrcpynW(lf.lfFaceName, face, LF_FACESIZE);
    bool found = false;
    EnumFontFamiliesExW(dc, &lf, lang_font_probe_cb, (LPARAM)&found, 0);
    ReleaseDC(NULL, dc);
    return found;
}

void ui_font_choose(const WCHAR *face)
{
    WCHAR prev[LF_FACESIZE];
    lstrcpynW(prev, g_ui_font ? g_ui_font : L"", COUNTOF(prev));
    WCHAR clean[LF_FACESIZE];
    if (lang_face_sanitize(face, clean) && lang_font_installed(clean)) {
        lstrcpynW(g_ui_font_buf, clean, COUNTOF(g_ui_font_buf));
        g_ui_font_custom = true;
        g_ui_font = g_ui_font_buf;
    } else {
        g_ui_font_buf[0] = 0;
        g_ui_font_custom = false;
        g_ui_font = T(FONT);
    }
    if (!lang_face_eq_ci(prev, g_ui_font))
        g_ui_font_gen++;
}

static void lang_read_utf8_key(const WCHAR *path, const char *key, WCHAR *out, int cap)
{
    out[0] = 0;
    if (!path || !path[0])
        return;
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return;
    DWORD size = GetFileSize(f, NULL), n = 0;
    char *text = size < (1u << 20) ? mem_alloc(size + 1) : NULL;
    if (text && !ReadFile(f, text, size, &n, NULL))
        text[0] = 0;
    CloseHandle(f);
    if (!text)
        return;
    const char *p = text;
    if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF)
        p += 3;
    int klen = lstrlenA(key);
    while (*p) {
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
    mem_free(text);
}
#endif

/* The table of a language. Made once and kept: a window may still hold a text of
 * the language that was in use before. */
static const WCHAR *const *table(int lang)
{
    static const WCHAR *const *made[LG_COUNT];
    if (!kLang[lang].block)
        return kChinese;
    if (!made[lang]) {
        int bytes = kLang[lang].bytes;
        bool utf8 = kLang[lang].utf8;
        /* the table, then (UTF-8) room for the texts: never more characters than bytes */
        const WCHAR **t = mem_alloc(S_COUNT * sizeof *t + (utf8 ? (size_t)bytes * sizeof(WCHAR) : 0));
        if (!t)
            return kChinese;
        const WCHAR *w = kLang[lang].block;
        if (utf8) {
            MultiByteToWideChar(CP_UTF8, 0, kLang[lang].block, bytes, (WCHAR *)(t + S_COUNT), bytes);
            w = (const WCHAR *)(t + S_COUNT);
        }
        for (int s = 0; s < S_COUNT; s++, w += lstrlenW(w) + 1)
            t[s] = w;
        made[lang] = t;
    }
    return made[lang];
}

int lang_system(void)
{
    LANGID id = GetUserDefaultUILanguage();
    switch (PRIMARYLANGID(id)) {
    case LANG_CHINESE:
        switch (SUBLANGID(id)) {
        case SUBLANG_CHINESE_TRADITIONAL:
        case SUBLANG_CHINESE_HONGKONG:
        case SUBLANG_CHINESE_MACAU:
            return LG_ZH_TW;
        }
        return LG_ZH_CN;
    case LANG_JAPANESE:
        return LG_JA;
    case LANG_KOREAN:
        return LG_KO;
    case LANG_FRENCH:
        return LG_FR;
    case LANG_GERMAN:
        return LG_DE;
    case LANG_SPANISH:
        return LG_ES;
    }
    return LG_EN;
}

void lang_choose(int lang)
{
    g_choice = lang >= 0 && lang < LG_COUNT ? lang : LG_AUTO;
    g_tr = table(g_choice == LG_AUTO ? lang_system() : g_choice);
#if !defined(CONSOLE) && !defined(SETUP)
    if (!g_ui_font_custom) {
        const WCHAR *prev = g_ui_font;
        g_ui_font = T(FONT);
        if (!prev || !lang_face_eq_ci(prev, g_ui_font))
            g_ui_font_gen++;
    }
#endif
}

int lang_choice(void) { return g_choice; }
const WCHAR *lang_name(int lang) { return kLang[lang].name; }
const WCHAR *lang_code(int lang) { return kLang[lang].code; }
const WCHAR *lang_text(int lang, int s) { return table(lang)[s]; }

void ini_path(WCHAR *out, int cap)
{
    DWORD n = GetModuleFileNameW(NULL, out, (DWORD)cap);
    WCHAR *sl = n && n < (DWORD)cap ? wcsrchr(out, L'\\') : NULL;
    /* Also reserve room for the 8.3 temporary name used by config_save. */
    if (sl && (sl - out) + 13 < cap)
        lstrcpyW(sl + 1, L"Mica.ini");
    else
        out[0] = 0;
}

void lang_init(const WCHAR *ini)
{
    WCHAR own[MAX_PATH], v[16];
    if (!ini) {
        ini_path(own, MAX_PATH);
        ini = own;
    }
    int lang = LG_AUTO; /* also for a code this version does not know */
    if (ini[0] && GetPrivateProfileStringW(L"Mica", L"lang", L"", v, COUNTOF(v), ini))
        for (int i = 0; i < LG_COUNT; i++)
            if (arg_eq(v, kLang[i].code))
                lang = i;
    lang_choose(lang);
#if !defined(CONSOLE) && !defined(SETUP)
    WCHAR font[LF_FACESIZE];
    lang_read_utf8_key(ini, "ui_font", font, COUNTOF(font));
    ui_font_choose(font);
#endif
}

#if !defined(CONSOLE) && !defined(SETUP)
const WCHAR *lang_save_filter(void)
{
    static WCHAR filter[160]; /* the longest is under 90 */
    int n = lstrlenW(lstrcpynW(filter, T(SAVE_FILTER), COUNTOF(filter) - 1));
    for (int i = 0; i < n; i++)
        if (filter[i] == L'|')
            filter[i] = 0;
    return filter;
}
#endif

#ifndef CONSOLE
/* ---- dialogs ------------------------------------------------------------------------
 * A dialog takes its font, and from the font its size on screen, out of its template.
 * The templates in the .rc name one font, so each is copied with the font of the
 * language in use written in its place.
 *
 * DLGTEMPLATEEX: a fixed head of 26 bytes; menu, class and title, each a string (the
 * first two may instead be 0xFFFF and a number); point size, weight, italic and
 * character set; the font name; then, on the next multiple of 4 bytes, the controls. */
static DLGTEMPLATE *dialog(HINSTANCE inst, int id)
{
    HRSRC r = FindResourceW(inst, MAKEINTRESOURCEW(id), (LPCWSTR)RT_DIALOG);
    HGLOBAL g = r ? LoadResource(inst, r) : NULL;
    const WORD *src = g ? LockResource(g) : NULL;
    size_t size = r ? SizeofResource(inst, r) : 0;
    if (!src || size < 32 || src[0] != 1 || src[1] != 0xFFFF || !(*(const DWORD *)(src + 6) & DS_SETFONT))
        return NULL;
    const WORD *p = src + 13;
    for (int k = 0; k < 2; k++) { /* menu, class */
        if (*p == 0xFFFF)
            p += 2;
        else
            while (*p++) {
            }
    }
    while (*p++) { /* title */
    }
    p += 3;
    size_t head = (size_t)((const BYTE *)p - (const BYTE *)src); /* everything before the font name */
    while (*p++) {
    }
    size_t ctl = ((size_t)((const BYTE *)p - (const BYTE *)src) + 3) & ~(size_t)3;
    size_t rest = size > ctl ? size - ctl : 0;

#if !defined(CONSOLE) && !defined(SETUP)
    const WCHAR *face = (id == IDD_SETTINGS) ? T(FONT) : ui_font_face();
#else
    const WCHAR *face = T(FONT);
#endif
    size_t name = ((size_t)lstrlenW(face) + 1) * sizeof(WCHAR);
    size_t ctl2 = (head + name + 3) & ~(size_t)3;
    BYTE *out = mem_alloc(ctl2 + rest);
    if (!out)
        return NULL;
    memcpy(out, src, head);
    out[head - 1] = DEFAULT_CHARSET; /* the template asks for the Chinese one */
    memcpy(out + head, face, name);
    memcpy(out + ctl2, (const BYTE *)src + ctl, rest);
    return (DLGTEMPLATE *)out;
}

INT_PTR lang_dialog_box(HINSTANCE inst, int id, HWND owner, DLGPROC proc)
{
    DLGTEMPLATE *t = dialog(inst, id);
    INT_PTR r = t ? DialogBoxIndirectParamW(inst, t, owner, proc, 0)
                  : DialogBoxParamW(inst, MAKEINTRESOURCEW(id), owner, proc, 0);
    mem_free(t);
    return r;
}

HWND lang_dialog_create(HINSTANCE inst, int id, HWND owner, DLGPROC proc)
{
    DLGTEMPLATE *t = dialog(inst, id);
    HWND h = t ? CreateDialogIndirectParamW(inst, t, owner, proc, 0)
               : CreateDialogParamW(inst, MAKEINTRESOURCEW(id), owner, proc, 0);
    mem_free(t);
    return h;
}
#endif
