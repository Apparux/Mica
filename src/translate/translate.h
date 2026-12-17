/* Translation runs in GUI helpers or the CLI, never on the daemon's message loop. */
#pragma once
#include "core/common.h"
enum { TR_GOOGLE, TR_CHAT, TR_HTTP, TR_OFFLINE, TR_AZURE, TR_YOUDAO, TR_BAIDU };
enum { TR_AUTH_NONE, TR_AUTH_BEARER, TR_AUTH_HEADER };
enum { TR_OK, TR_CANCEL, TR_NETWORK, TR_STATUS, TR_JSON, TR_CONFIG, TR_EMPTY, TR_LIMIT, TR_SECRET, TR_LAYOUT, TR_OFFLINE_MISSING, TR_OFFLINE_LANGUAGE, TR_OFFLINE_FAILED, TR_OFFLINE_INSTALL, TR_PARAGRAPH };
#define TR_SERVICES 16
#define TR_OFFLINE_ID (TR_SERVICES + 1)
#define TR_INDEX_ID (TR_OFFLINE_ID + 1)
#define TR_YOUDAO_ID (TR_INDEX_ID + 1)
#define TR_BAIDU_ID (TR_INDEX_ID + 2)
#define TR_MICROSOFT_ID (TR_INDEX_ID + 3)
#define TR_LAST_ID TR_MICROSOFT_ID
#define TR_DEFAULT_ID TR_INDEX_ID
#define TR_TEXT_LIMIT 16000
#define TRANSLATE_CLASS L"Mica.translate"
typedef struct {
    int id, type, auth, timeout;
    WCHAR account[128]; /* Azure region, or provider application ID */
    WCHAR name[96], url[2048], model[128], header[128];
    WCHAR options[8192]; /* JSON: prompt, body, result, error, headers, languages */
    WCHAR secret[8192]; /* DPAPI ciphertext encoded in hex, never plaintext */
} TrService;
typedef struct {
    int code;
    DWORD status, error;
    Str text;
    double ms;
    WCHAR detected[16]; /* resolved source language when source was "auto", or "" */
    WCHAR target[16];   /* effective target language (may differ when auto-flipped), or "" */
    bool flipped;       /* true when target was auto-flipped from requested target */
} TrResult;
void tr_run(const TrService *service, const WCHAR *text, const WCHAR *source, const WCHAR *target,
            HANDLE cancel, TrResult *result);
void tr_run_direct(const TrService *service, const WCHAR *text, const WCHAR *source, const WCHAR *target,
                   HANDLE cancel, TrResult *result);
int tr_service_order(int *ids, int cap);
int tr_fallback_service(int id);
bool tr_can_switch_retry(int service_id, int code);
void tr_retry_label(int target_id, WCHAR *out, int cap);
const WCHAR *tr_zh_lang_name(const WCHAR *code);
const WCHAR *tr_detect_language(const WCHAR *text);
void tr_resolve_languages(const WCHAR *text, const WCHAR *source, const WCHAR *target, bool allow_flip,
                          WCHAR *eff_source, WCHAR *eff_target, const WCHAR **detected_out, bool *flipped_out);
void tr_encode_url(Str *out, const WCHAR *text);
const WCHAR *tr_provider_url(int type);
const WCHAR *tr_provider_name(int type);
void tr_picture_batch(const TrService *service, const WCHAR **texts, int count, const WCHAR *source,
                      const WCHAR *target, HANDLE cancel, TrResult *results);
const WCHAR *tr_official_invalid_field(const TrService *s);
bool tr_validate(const TrService *s);
void tr_endpoint(const TrService *s, Str *url); /* effective endpoint, without text or credentials */
const WCHAR *tr_error(int code);
bool tr_load(int id, TrService *s);
bool tr_save(TrService *s); /* id -1 allocates a new slot; atomic under a named mutex */
bool tr_delete(int id);
bool tr_preferences(int *id, WCHAR *source, WCHAR *target, bool save);
bool tr_set_secret(TrService *s, const WCHAR *plain);
bool tr_get_secret(const TrService *s, Str *plain);
void tr_defaults(TrService *s, int type);
int tr_clipboard(Str *text); /* bounded Unicode snapshot; EXIT_* */
int translate_cli(int argc, WCHAR **argv, bool json, Str *out);
/* UI hosted by the calling helper. */
#define TR_CODES 10
extern const WCHAR *const tr_codes[TR_CODES]; /* "auto" first, then the targets */
const WCHAR *tr_code_name(int i);              /* in the language itself; 0 is "detect" */
int tr_code_index(const WCHAR *code);          /* index in tr_codes, or 0 */
HWND translate_window(HWND owner, const WCHAR *text);
HWND translate_text(HWND owner, const WCHAR *text); /* opens and starts an explicit translation */
bool translate_busy(void);
bool translate_message(MSG *msg);
void translate_manage(HWND owner);
bool translate_launch(bool clipboard);
int translate_main(HINSTANCE inst, bool clipboard);
