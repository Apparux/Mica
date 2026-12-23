/* Service ordering, switch-retry helpers, and the languages of a translation. */
#include "translate/translate.h"
#include "core/lang.h"
#include "shared/text/lang_detect.h"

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

static const WCHAR *ui_code(void)
{
    return lang_code(lang_choice() == LG_AUTO ? lang_system() : lang_choice());
}

const WCHAR *tr_detect_language(const WCHAR *text)
{
    return lang_detect(text, ui_code());
}

void tr_resolve_languages(const WCHAR *text, const WCHAR *source, const WCHAR *target, bool allow_flip,
                          WCHAR *eff_source, WCHAR *eff_target, const WCHAR **detected_out, bool *flipped_out)
{
    lang_resolve(text, source, target, allow_flip, ui_code(), eff_source, eff_target, detected_out, flipped_out);
}
