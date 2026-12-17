/* Service ordering, switch-retry helpers, and local C11 language detection. */
#include "translate/translate.h"
#include "core/lang.h"

int tr_service_order(int *ids, int cap)
{
    static const int builtins[] = {TR_INDEX_ID, 0, TR_YOUDAO_ID, TR_BAIDU_ID, TR_MICROSOFT_ID, TR_OFFLINE_ID};
    int n = 0;
    for (int i = 0; i < COUNTOF(builtins) && n < cap; i++)
        ids[n++] = builtins[i];
    for (int id = 1; id <= TR_SERVICES && n < cap; id++)
        ids[n++] = id;
    return n;
}

int tr_fallback_service(int id)
{
    if (id == TR_INDEX_ID)
        return 0;
    if (id == 0)
        return TR_INDEX_ID;
    return -1;
}

bool tr_can_switch_retry(int service_id, int code)
{
    return tr_fallback_service(service_id) >= 0 &&
           (code == TR_NETWORK || code == TR_STATUS || code == TR_JSON || code == TR_EMPTY ||
            (service_id == 0 && code == TR_LIMIT));
}

void tr_retry_label(int target_id, WCHAR *out, int cap)
{
    if (!out || cap <= 0)
        return;
    out[0] = 0;
    if (target_id < 0)
        return;
    const WCHAR *name = target_id == 0 ? L"Google" : T(TR_INDEX_SHORT);
    Str s = {0};
    str_addf(&s, T(TR_RETRY_WITH), name);
    if (s.p)
        lstrcpynW(out, s.p, cap);
    str_free(&s);
}

const WCHAR *tr_zh_lang_name(const WCHAR *code)
{
    static const struct {
        const WCHAR *code, *zh;
    } map[] = {
        {L"zh-CN", L"简体中文"},
        {L"zh-TW", L"繁体中文"},
        {L"en", L"英语"},
        {L"ja", L"日语"},
        {L"ko", L"韩语"},
        {L"fr", L"法语"},
        {L"de", L"德语"},
        {L"es", L"西班牙语"},
        {L"ru", L"俄语"},
    };
    if (!code)
        return L"";
    for (int i = 0; i < COUNTOF(map); i++)
        if (arg_eq(code, map[i].code))
            return map[i].zh;
    return code;
}

static bool is_han(WCHAR c)
{
    return (c >= 0x4E00 && c <= 0x9FFF) || (c >= 0x3400 && c <= 0x4DBF) || (c >= 0xF900 && c <= 0xFAFF);
}

static bool is_kana(WCHAR c)
{
    return (c >= 0x3041 && c <= 0x3096) || (c >= 0x30A1 && c <= 0x30FA);
}

static bool is_hangul(WCHAR c)
{
    return (c >= 0xAC00 && c <= 0xD7A3) || (c >= 0x1100 && c <= 0x11FF) || (c >= 0x3131 && c <= 0x318E);
}

static bool is_cyrillic(WCHAR c)
{
    return c >= 0x0400 && c <= 0x04FF;
}

static bool is_latin_letter(WCHAR c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= 0x00C0 && c <= 0x024F && c != 0x00D7 && c != 0x00F7) || c == 0x1E9E;
}

static WCHAR latin_lower(WCHAR c)
{
    if ((c >= 'A' && c <= 'Z') || (c >= 0x00C0 && c <= 0x00D6) || (c >= 0x00D8 && c <= 0x00DE))
        return (WCHAR)(c + 32);
    if (c == 0x0152)
        return 0x0153;
    if (c == 0x0178)
        return 0x00FF;
    if (c == 0x1E9E)
        return 0x00DF;
    return c;
}

static bool wcs_eq_exact(const WCHAR *a, const WCHAR *b)
{
    return !lstrcmpW(a, b);
}

typedef struct {
    const WCHAR *word;
    int score;
} WordScore;

static const WordScore kEnWords[] = {
    {L"the", 3},     {L"and", 3},    {L"that", 3},  {L"with", 3},  {L"you", 3},   {L"this", 3},
    {L"but", 3},     {L"his", 3},    {L"from", 3},  {L"they", 3},  {L"we", 3},    {L"she", 3},
    {L"will", 3},    {L"would", 3},  {L"there", 3}, {L"their", 3}, {L"what", 3},  {L"about", 3},
    {L"which", 3},   {L"when", 3},   {L"can", 3},   {L"hello", 3}, {L"world", 3}, {L"please", 3},
    {L"thank", 3},   {L"thanks", 3}, {L"how", 3},   {L"are", 3},   {L"is", 2},    {L"was", 2},
    {L"were", 3},    {L"been", 3},   {L"have", 3},  {L"has", 3},   {L"had", 3},   {L"not", 3},
    {L"your", 3},    {L"our", 3},    {L"out", 3},   {L"for", 3},
};

static const WordScore kFrWords[] = {
    {L"le", 3},      {L"les", 3},    {L"des", 3},   {L"une", 3},   {L"dans", 3},  {L"pour", 3},
    {L"pas", 3},     {L"que", 2},    {L"qui", 3},   {L"avec", 3},  {L"est", 2},   {L"sont", 3},
    {L"sur", 3},     {L"vous", 3},   {L"nous", 3},  {L"mais", 3},  {L"cette", 3}, {L"cet", 3},
    {L"ces", 3},     {L"tout", 3},   {L"tous", 3},  {L"plus", 3},  {L"comme", 3}, {L"faire", 3},
    {L"bien", 3},    {L"être", 3},   {L"avoir", 3}, {L"très", 3},  {L"bonjour", 3}, {L"merci", 3},
    {L"monde", 3},   {L"comment", 3}, {L"allez", 3}, {L"oui", 3},  {L"aux", 3},   {L"elle", 3},
    {L"ils", 3},     {L"elles", 3},  {L"je", 3},    {L"où", 3},
};

static const WordScore kDeWords[] = {
    {L"der", 3},     {L"die", 2},    {L"das", 3},   {L"und", 3},   {L"ist", 3},   {L"nicht", 3},
    {L"ich", 3},     {L"sie", 3},    {L"wir", 3},   {L"ihr", 3},   {L"ein", 3},   {L"eine", 3},
    {L"einen", 3},   {L"einem", 3},  {L"einer", 3}, {L"mit", 3},   {L"für", 3},   {L"auf", 3},
    {L"aus", 3},     {L"von", 3},    {L"zu", 3},    {L"zum", 3},   {L"zur", 3},   {L"bei", 3},
    {L"nach", 3},    {L"wie", 3},    {L"sind", 3},  {L"haben", 3}, {L"hat", 3},   {L"werden", 3},
    {L"wird", 3},    {L"kann", 3},   {L"auch", 3},  {L"noch", 3},  {L"nur", 3},   {L"aber", 3},
    {L"oder", 3},    {L"wenn", 3},   {L"dass", 3},  {L"sehr", 3},  {L"gut", 3},   {L"hallo", 3},
    {L"welt", 3},    {L"bitte", 3},  {L"danke", 3}, {L"ihnen", 3}, {L"geht", 3},  {L"schön", 3},
};

static const WordScore kEsWords[] = {
    {L"el", 3},      {L"los", 3},    {L"las", 3},   {L"una", 3},   {L"unos", 3},  {L"unas", 3},
    {L"por", 3},     {L"para", 3},   {L"con", 3},   {L"sin", 3},   {L"pero", 3},  {L"como", 3},
    {L"cómo", 3},    {L"más", 3},    {L"muy", 3},   {L"qué", 3},   {L"quién", 3}, {L"donde", 3},
    {L"dónde", 3},   {L"cuando", 3}, {L"cuándo", 3}, {L"hola", 3}, {L"mundo", 3}, {L"gracias", 3},
    {L"favor", 3},   {L"buenos", 3}, {L"buenas", 3}, {L"días", 3}, {L"está", 3},  {L"están", 3},
    {L"estás", 3},   {L"soy", 3},    {L"eres", 3},  {L"estoy", 3}, {L"hay", 3},   {L"tiene", 3},
    {L"tengo", 3},   {L"hacer", 3},  {L"puede", 3}, {L"todo", 3},  {L"todos", 3}, {L"esta", 3},
    {L"este", 3},    {L"esto", 3},   {L"hoy", 3},   {L"sí", 3},    {L"también", 3}, {L"porque", 3},
};

static int lookup_word(const WCHAR *tok, const WordScore *table, int count)
{
    for (int i = 0; i < count; i++)
        if (wcs_eq_exact(tok, table[i].word))
            return table[i].score;
    return 0;
}

static bool is_en_neg_prefix(const WCHAR *tok)
{
    static const WCHAR *const list[] = {
        L"don", L"can", L"won", L"isn", L"aren", L"wasn", L"weren", L"didn", L"doesn", L"haven",
        L"hasn", L"hadn", L"shouldn", L"wouldn", L"couldn",
    };
    for (int i = 0; i < COUNTOF(list); i++)
        if (wcs_eq_exact(tok, list[i]))
            return true;
    return false;
}

static bool is_en_s_prefix(const WCHAR *tok)
{
    static const WCHAR *const list[] = {L"it", L"he", L"she", L"that", L"what", L"there", L"here", L"who", L"let"};
    for (int i = 0; i < COUNTOF(list); i++)
        if (wcs_eq_exact(tok, list[i]))
            return true;
    return false;
}

static bool is_fr_apos_prefix(const WCHAR *tok)
{
    static const WCHAR *const list[] = {L"l", L"d", L"qu", L"n", L"c", L"j"};
    for (int i = 0; i < COUNTOF(list); i++)
        if (wcs_eq_exact(tok, list[i]))
            return true;
    return false;
}

static const WCHAR *detect_han_variant(const WCHAR *han, int n_han)
{
    WCHAR simp[256], trad[256];
    int ns = LCMapStringEx(L"zh-CN", LCMAP_SIMPLIFIED_CHINESE, han, n_han, simp, COUNTOF(simp), NULL, NULL, 0);
    int nt = LCMapStringEx(L"zh-CN", LCMAP_TRADITIONAL_CHINESE, han, n_han, trad, COUNTOF(trad), NULL, NULL, 0);
    int to_simp_diff = 0, to_trad_diff = 0;
    if (ns == n_han) {
        for (int i = 0; i < n_han; i++)
            if (simp[i] != han[i])
                to_simp_diff++;
    }
    if (nt == n_han) {
        for (int i = 0; i < n_han; i++)
            if (trad[i] != han[i])
                to_trad_diff++;
    }
    if (to_simp_diff > to_trad_diff)
        return L"zh-TW";
    if (to_trad_diff > to_simp_diff)
        return L"zh-CN";
    int ui = lang_choice() == LG_AUTO ? lang_system() : lang_choice();
    return ui == LG_ZH_TW ? L"zh-TW" : L"zh-CN";
}

const WCHAR *tr_detect_language(const WCHAR *text)
{
    if (!text || !*text)
        return NULL;
    int kana = 0, hangul = 0, cyrillic = 0, han = 0, latin = 0;
    WCHAR han_buf[256];
    int n_han = 0;
    int de = 0, es = 0, fr = 0, en = 0;

    int limit = 4096;
    for (int i = 0; text[i] && i < limit; i++) {
        WCHAR c = text[i];
        if (is_kana(c))
            kana++;
        else if (is_hangul(c))
            hangul++;
        else if (is_cyrillic(c))
            cyrillic++;
        else if (is_han(c)) {
            han++;
            if (n_han < COUNTOF(han_buf))
                han_buf[n_han++] = c;
        } else if (is_latin_letter(c)) {
            latin++;
            WCHAR lc = latin_lower(c);
            if (lc == 0x00DF)
                de += 6;
            else if (lc == 0x00E4 || lc == 0x00F6)
                de += 3;
            else if (lc == 0x00FC)
                de += 2;
            else if (lc == 0x00F1)
                es += 6;
            else if (lc == 0x00E1 || lc == 0x00ED || lc == 0x00F3 || lc == 0x00FA)
                es += 2;
            else if (lc == 0x00E7 || lc == 0x0153)
                fr += 5;
            else if (lc == 0x00EA || lc == 0x00F9)
                fr += 4;
            else if (lc == 0x00E0 || lc == 0x00E8 || lc == 0x00EE || lc == 0x00F4 ||
                     lc == 0x00E2 || lc == 0x00EB || lc == 0x00EF)
                fr += 3;
            else if (lc == 0x00E9)
                fr += 2;
        } else if (c == 0x00BF || c == 0x00A1) {
            es += 6;
        }
    }

    if (kana >= 2 || (kana >= 1 && (kana + han) * 3 >= latin))
        return L"ja";
    if (hangul >= 1 && hangul * 3 >= latin)
        return L"ko";
    if (cyrillic >= 2 && (cyrillic >= latin || !latin))
        return L"ru";
    if (cyrillic >= 1 && !latin && !han && !kana && !hangul)
        return L"ru";
    if (han >= 1 && han * 3 >= latin)
        return detect_han_variant(han_buf, n_han);

    if (latin < 2)
        return NULL;

    int words = 0;
    for (int i = 0; text[i] && i < limit && words < 80;) {
        if (!is_latin_letter(text[i])) {
            i++;
            continue;
        }
        WCHAR tok[24];
        int len = 0;
        while (text[i] && i < limit && is_latin_letter(text[i])) {
            if (len < COUNTOF(tok) - 1)
                tok[len++] = latin_lower(text[i]);
            i++;
        }
        tok[len] = 0;
        words++;
        en += lookup_word(tok, kEnWords, COUNTOF(kEnWords));
        fr += lookup_word(tok, kFrWords, COUNTOF(kFrWords));
        de += lookup_word(tok, kDeWords, COUNTOF(kDeWords));
        es += lookup_word(tok, kEsWords, COUNTOF(kEsWords));

        if ((text[i] == '\'' || text[i] == 0x2019) && text[i + 1] && is_latin_letter(text[i + 1])) {
            i++;
            WCHAR suf[24];
            int slen = 0;
            while (text[i] && i < limit && is_latin_letter(text[i])) {
                if (slen < COUNTOF(suf) - 1)
                    suf[slen++] = latin_lower(text[i]);
                i++;
            }
            suf[slen] = 0;
            words++;
            if ((wcs_eq_exact(suf, L"t") && is_en_neg_prefix(tok)) ||
                wcs_eq_exact(suf, L"re") || wcs_eq_exact(suf, L"ve") || wcs_eq_exact(suf, L"ll") ||
                (wcs_eq_exact(tok, L"i") && wcs_eq_exact(suf, L"m")) ||
                (wcs_eq_exact(suf, L"s") && is_en_s_prefix(tok))) {
                en += 4;
            } else if (is_fr_apos_prefix(tok)) {
                fr += 4;
                fr += lookup_word(suf, kFrWords, COUNTOF(kFrWords));
            }
        }
    }

    const WCHAR *lang[4] = {L"en", L"fr", L"de", L"es"};
    int score[4] = {en, fr, de, es};
    int best_i = 0, second = 0;
    for (int i = 1; i < 4; i++) {
        if (score[i] > score[best_i]) {
            second = score[best_i];
            best_i = i;
        } else if (score[i] > second) {
            second = score[i];
        }
    }
    if (score[best_i] >= 3 && score[best_i] > second)
        return lang[best_i];
    return NULL;
}

void tr_resolve_languages(const WCHAR *text, const WCHAR *source, const WCHAR *target, bool allow_flip,
                          WCHAR *eff_source, WCHAR *eff_target, const WCHAR **detected_out, bool *flipped_out)
{
    lstrcpynW(eff_source, source ? source : L"", 32);
    lstrcpynW(eff_target, target ? target : L"", 32);
    if (detected_out)
        *detected_out = NULL;
    if (flipped_out)
        *flipped_out = false;
    if (!source || !arg_eq(source, L"auto") || !text || !*text)
        return;
    const WCHAR *det = tr_detect_language(text);
    if (!det)
        return;
    if (detected_out)
        *detected_out = det;
    lstrcpynW(eff_source, det, 32);
    if (allow_flip && target && arg_eq(det, target)) {
        if (!arg_eq(target, L"en")) {
            lstrcpynW(eff_target, L"en", 32);
            if (flipped_out)
                *flipped_out = true;
        } else {
            const WCHAR *ui = lang_code(lang_choice() == LG_AUTO ? lang_system() : lang_choice());
            if (ui && !arg_eq(ui, L"en")) {
                lstrcpynW(eff_target, ui, 32);
                if (flipped_out)
                    *flipped_out = true;
            }
        }
    }
}
