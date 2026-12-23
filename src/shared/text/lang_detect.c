/* See lang_detect.h. */
#include "lang_detect.h"
#include "../platform.h"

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

static bool same(const WCHAR *a, const WCHAR *b)
{
    return !u16_cmp(a, b);
}

typedef struct {
    const WCHAR *word;
    int score;
} WordScore;

static const WordScore kEnWords[] = {
    {u"the", 3},     {u"and", 3},    {u"that", 3},  {u"with", 3},  {u"you", 3},   {u"this", 3},
    {u"but", 3},     {u"his", 3},    {u"from", 3},  {u"they", 3},  {u"we", 3},    {u"she", 3},
    {u"will", 3},    {u"would", 3},  {u"there", 3}, {u"their", 3}, {u"what", 3},  {u"about", 3},
    {u"which", 3},   {u"when", 3},   {u"can", 3},   {u"hello", 3}, {u"world", 3}, {u"please", 3},
    {u"thank", 3},   {u"thanks", 3}, {u"how", 3},   {u"are", 3},   {u"is", 2},    {u"was", 2},
    {u"were", 3},    {u"been", 3},   {u"have", 3},  {u"has", 3},   {u"had", 3},   {u"not", 3},
    {u"your", 3},    {u"our", 3},    {u"out", 3},   {u"for", 3},
};

static const WordScore kFrWords[] = {
    {u"le", 3},      {u"les", 3},    {u"des", 3},   {u"une", 3},   {u"dans", 3},  {u"pour", 3},
    {u"pas", 3},     {u"que", 2},    {u"qui", 3},   {u"avec", 3},  {u"est", 2},   {u"sont", 3},
    {u"sur", 3},     {u"vous", 3},   {u"nous", 3},  {u"mais", 3},  {u"cette", 3}, {u"cet", 3},
    {u"ces", 3},     {u"tout", 3},   {u"tous", 3},  {u"plus", 3},  {u"comme", 3}, {u"faire", 3},
    {u"bien", 3},    {u"être", 3},   {u"avoir", 3}, {u"très", 3},  {u"bonjour", 3}, {u"merci", 3},
    {u"monde", 3},   {u"comment", 3}, {u"allez", 3}, {u"oui", 3},  {u"aux", 3},   {u"elle", 3},
    {u"ils", 3},     {u"elles", 3},  {u"je", 3},    {u"où", 3},
};

static const WordScore kDeWords[] = {
    {u"der", 3},     {u"die", 2},    {u"das", 3},   {u"und", 3},   {u"ist", 3},   {u"nicht", 3},
    {u"ich", 3},     {u"sie", 3},    {u"wir", 3},   {u"ihr", 3},   {u"ein", 3},   {u"eine", 3},
    {u"einen", 3},   {u"einem", 3},  {u"einer", 3}, {u"mit", 3},   {u"für", 3},   {u"auf", 3},
    {u"aus", 3},     {u"von", 3},    {u"zu", 3},    {u"zum", 3},   {u"zur", 3},   {u"bei", 3},
    {u"nach", 3},    {u"wie", 3},    {u"sind", 3},  {u"haben", 3}, {u"hat", 3},   {u"werden", 3},
    {u"wird", 3},    {u"kann", 3},   {u"auch", 3},  {u"noch", 3},  {u"nur", 3},   {u"aber", 3},
    {u"oder", 3},    {u"wenn", 3},   {u"dass", 3},  {u"sehr", 3},  {u"gut", 3},   {u"hallo", 3},
    {u"welt", 3},    {u"bitte", 3},  {u"danke", 3}, {u"ihnen", 3}, {u"geht", 3},  {u"schön", 3},
};

static const WordScore kEsWords[] = {
    {u"el", 3},      {u"los", 3},    {u"las", 3},   {u"una", 3},   {u"unos", 3},  {u"unas", 3},
    {u"por", 3},     {u"para", 3},   {u"con", 3},   {u"sin", 3},   {u"pero", 3},  {u"como", 3},
    {u"cómo", 3},    {u"más", 3},    {u"muy", 3},   {u"qué", 3},   {u"quién", 3}, {u"donde", 3},
    {u"dónde", 3},   {u"cuando", 3}, {u"cuándo", 3}, {u"hola", 3}, {u"mundo", 3}, {u"gracias", 3},
    {u"favor", 3},   {u"buenos", 3}, {u"buenas", 3}, {u"días", 3}, {u"está", 3},  {u"están", 3},
    {u"estás", 3},   {u"soy", 3},    {u"eres", 3},  {u"estoy", 3}, {u"hay", 3},   {u"tiene", 3},
    {u"tengo", 3},   {u"hacer", 3},  {u"puede", 3}, {u"todo", 3},  {u"todos", 3}, {u"esta", 3},
    {u"este", 3},    {u"esto", 3},   {u"hoy", 3},   {u"sí", 3},    {u"también", 3}, {u"porque", 3},
};

static int lookup_word(const WCHAR *tok, const WordScore *table, int count)
{
    for (int i = 0; i < count; i++)
        if (same(tok, table[i].word))
            return table[i].score;
    return 0;
}

static bool is_en_neg_prefix(const WCHAR *tok)
{
    static const WCHAR *const list[] = {
        u"don", u"can", u"won", u"isn", u"aren", u"wasn", u"weren", u"didn", u"doesn", u"haven",
        u"hasn", u"hadn", u"shouldn", u"wouldn", u"couldn",
    };
    for (int i = 0; i < COUNTOF(list); i++)
        if (same(tok, list[i]))
            return true;
    return false;
}

static bool is_en_s_prefix(const WCHAR *tok)
{
    static const WCHAR *const list[] = {u"it", u"he", u"she", u"that", u"what", u"there", u"here", u"who", u"let"};
    for (int i = 0; i < COUNTOF(list); i++)
        if (same(tok, list[i]))
            return true;
    return false;
}

static bool is_fr_apos_prefix(const WCHAR *tok)
{
    static const WCHAR *const list[] = {u"l", u"d", u"qu", u"n", u"c", u"j"};
    for (int i = 0; i < COUNTOF(list); i++)
        if (same(tok, list[i]))
            return true;
    return false;
}

const WCHAR *lang_detect(const WCHAR *text, const WCHAR *ui)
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
        return u"ja";
    if (hangul >= 1 && hangul * 3 >= latin)
        return u"ko";
    if (cyrillic >= 2 && (cyrillic >= latin || !latin))
        return u"ru";
    if (cyrillic >= 1 && !latin && !han && !kana && !hangul)
        return u"ru";
    if (han >= 1 && han * 3 >= latin)
    {
        int script = text_han_script(han_buf, n_han);
        return script > 0 || (!script && u16_name_is(ui, u"zh-TW")) ? u"zh-TW" : u"zh-CN";
    }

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
            if ((same(suf, u"t") && is_en_neg_prefix(tok)) ||
                same(suf, u"re") || same(suf, u"ve") || same(suf, u"ll") ||
                (same(tok, u"i") && same(suf, u"m")) ||
                (same(suf, u"s") && is_en_s_prefix(tok))) {
                en += 4;
            } else if (is_fr_apos_prefix(tok)) {
                fr += 4;
                fr += lookup_word(suf, kFrWords, COUNTOF(kFrWords));
            }
        }
    }

    const WCHAR *lang[4] = {u"en", u"fr", u"de", u"es"};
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

void lang_resolve(const WCHAR *text, const WCHAR *source, const WCHAR *target, bool allow_flip, const WCHAR *ui,
                  WCHAR *eff_source, WCHAR *eff_target, const WCHAR **detected_out, bool *flipped_out)
{
    u16_copy(eff_source, source ? source : u"", 32);
    u16_copy(eff_target, target ? target : u"", 32);
    if (detected_out)
        *detected_out = NULL;
    if (flipped_out)
        *flipped_out = false;
    if (!source || !u16_name_is(source, u"auto") || !text || !*text)
        return;
    const WCHAR *det = lang_detect(text, ui);
    if (!det)
        return;
    if (detected_out)
        *detected_out = det;
    u16_copy(eff_source, det, 32);
    if (allow_flip && target && u16_name_is(det, target)) {
        if (!u16_name_is(target, u"en")) {
            u16_copy(eff_target, u"en", 32);
            if (flipped_out)
                *flipped_out = true;
        } else if (!u16_name_is(ui, u"en")) {
            u16_copy(eff_target, ui, 32);
            if (flipped_out)
                *flipped_out = true;
        }
    }
}
